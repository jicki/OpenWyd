package store_test

import (
	"bytes"
	"context"
	"crypto/sha256"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"sync/atomic"
	"testing"
	"time"

	"openwyd/server-go/internal/protocol"
	"openwyd/server-go/internal/savefmt"
	"openwyd/server-go/internal/store"
	"openwyd/server-go/migrations"
)

const testPGEnvVar = "OPENWYD_TEST_PG_DSN"

func openTestRepo(t *testing.T) *store.Repository {
	t.Helper()
	dsn := strings.TrimSpace(os.Getenv(testPGEnvVar))
	if dsn == "" {
		t.Skipf("skipping PostgreSQL integration test: %s is not set", testPGEnvVar)
	}

	ctx, cancel := context.WithTimeout(context.Background(), 15*time.Second)
	defer cancel()

	repo, err := store.Connect(ctx, dsn)
	if err != nil {
		t.Fatalf("store.Connect(%q): %v", dsn, err)
	}
	t.Cleanup(func() {
		repo.Close()
	})

	// Reset schema cleanly before each test for deterministic isolation.
	if err := migrations.ApplyDown(ctx, repo.Pool()); err != nil {
		t.Fatalf("migrations.ApplyDown (pre-reset): %v", err)
	}
	if err := migrations.ApplyUp(ctx, repo.Pool()); err != nil {
		t.Fatalf("migrations.ApplyUp (pre-setup): %v", err)
	}

	return repo
}

func makeSampleAccount(username, password string) *savefmt.AccountFile {
	acc := &savefmt.AccountFile{
		Info: protocol.AccountInfo{
			AccountName:  username,
			AccountPass:  password,
			RealName:     "Test Player",
			Email:        "player@openwyd.local",
			NumericToken: "123456",
		},
		Coin:   50000,
		Donate: 250,
	}
	acc.Char[0] = protocol.Mob{
		MobName: "HeroOne",
		Class:   0,
		Coin:    12345,
		Exp:     999999,
		SPX:     2100,
		SPY:     2100,
		BaseScore: protocol.Score{
			Level: 100,
			MaxHp: 2000,
			Hp:    2000,
			MaxMp: 1000,
			Mp:    1000,
			Str:   300,
			Int:   100,
			Dex:   200,
			Con:   150,
		},
		CurrentScore: protocol.Score{
			Level: 100,
			MaxHp: 2200,
			Hp:    2200,
			MaxMp: 1000,
			Mp:    1000,
		},
	}
	acc.Char[0].Equip[0] = protocol.Item{
		Index: 400,
		Effects: [3]protocol.ItemEffect{
			{Effect: 43, Value: 9},
			{Effect: 2, Value: 45},
			{Effect: 0, Value: 0},
		},
	}
	acc.Char[0].Carry[0] = protocol.Item{
		Index: 412,
		Effects: [3]protocol.ItemEffect{
			{Effect: 61, Value: 10},
		},
	}
	acc.Cargo[0] = protocol.Item{
		Index: 747,
		Effects: [3]protocol.ItemEffect{
			{Effect: 43, Value: 7},
		},
	}
	acc.Affect[0][0] = protocol.Affect{
		Type:  4,
		Value: 1,
		Level: 200,
		Time:  3600,
	}
	return acc
}

func TestMigrationsUpDownIdempotent(t *testing.T) {
	dsn := strings.TrimSpace(os.Getenv(testPGEnvVar))
	if dsn == "" {
		t.Skipf("skipping PostgreSQL integration test: %s is not set", testPGEnvVar)
	}

	ctx, cancel := context.WithTimeout(context.Background(), 20*time.Second)
	defer cancel()

	repo, err := store.Connect(ctx, dsn)
	if err != nil {
		t.Fatalf("store.Connect: %v", err)
	}
	defer repo.Close()

	// Clean slate -> Up -> Up (idempotent) -> Down -> Down (idempotent) -> Up.
	if err := migrations.ApplyDown(ctx, repo.Pool()); err != nil {
		t.Fatalf("initial ApplyDown: %v", err)
	}
	if err := migrations.ApplyUp(ctx, repo.Pool()); err != nil {
		t.Fatalf("first ApplyUp: %v", err)
	}
	if err := migrations.ApplyUp(ctx, repo.Pool()); err != nil {
		t.Fatalf("second ApplyUp (idempotency): %v", err)
	}

	versions, err := migrations.AppliedVersions(ctx, repo.Pool())
	if err != nil {
		t.Fatalf("AppliedVersions after Up: %v", err)
	}
	if len(versions) != 4 || versions[0] != 1 || versions[1] != 2 || versions[2] != 3 || versions[3] != 4 {
		t.Fatalf("unexpected applied versions: %v, want [1 2 3 4]", versions)
	}

	if err := migrations.ApplyDown(ctx, repo.Pool()); err != nil {
		t.Fatalf("ApplyDown: %v", err)
	}
	if err := migrations.ApplyDown(ctx, repo.Pool()); err != nil {
		t.Fatalf("second ApplyDown (idempotency): %v", err)
	}

	// Verify core table dropped after Down.
	var regclass *string
	if err := repo.Pool().QueryRow(ctx, `SELECT to_regclass('public.accounts')::text`).Scan(&regclass); err != nil {
		t.Fatalf("query to_regclass after Down: %v", err)
	}
	if regclass != nil {
		t.Fatalf("expected public.accounts to be dropped after ApplyDown, got %q", *regclass)
	}

	// Re-apply Up and confirm all required tables exist.
	if err := migrations.ApplyUp(ctx, repo.Pool()); err != nil {
		t.Fatalf("re-ApplyUp: %v", err)
	}

	expectedTables := []string{
		"accounts",
		"characters",
		"character_items",
		"character_affects",
		"guilds",
		"guild_members",
		"guild_relations",
		"rankings",
		"item_audit_logs",
		"character_skill_presets",
		"enhance_transfer_records",
		"season_progress",
		"kefra_state",
		"royal_arena_results",
		"season_configs",
	}
	for _, tbl := range expectedTables {
		var rc *string
		if err := repo.Pool().QueryRow(ctx, `SELECT to_regclass($1)::text`, "public."+tbl).Scan(&rc); err != nil {
			t.Fatalf("check table %s: %v", tbl, err)
		}
		if rc == nil {
			t.Errorf("expected table %q to exist after ApplyUp", tbl)
		}
	}
}

func TestConcurrentLoginLockPreventsDoubleLogin(t *testing.T) {
	repo := openTestRepo(t)
	ctx := context.Background()

	acc := makeSampleAccount("LockUser", "secret123")
	if err := repo.SaveAccountSnapshot(ctx, acc); err != nil {
		t.Fatalf("SaveAccountSnapshot: %v", err)
	}

	const contenders = 8
	start := make(chan struct{})
	var wg sync.WaitGroup
	var winners atomic.Int32
	errs := make(chan error, contenders)

	for i := 0; i < contenders; i++ {
		wg.Add(1)
		serverID := i + 1
		// Mix case to also verify case-insensitive lock matching.
		uname := "LockUser"
		if i%2 == 1 {
			uname = "lockuser"
		}
		go func(u string, sid int) {
			defer wg.Done()
			<-start
			ok, err := repo.AcquireLoginLock(ctx, u, sid)
			if err != nil {
				errs <- err
				return
			}
			if ok {
				winners.Add(1)
			}
		}(uname, serverID)
	}

	close(start)
	wg.Wait()
	close(errs)

	for err := range errs {
		t.Fatalf("AcquireLoginLock returned unexpected error: %v", err)
	}
	if got := winners.Load(); got != 1 {
		t.Fatalf("expected exactly 1 goroutine to acquire login lock, got %d", got)
	}

	// Releasing lock must allow subsequent acquisition.
	if err := repo.ReleaseLoginLock(ctx, "LOCKUSER"); err != nil {
		t.Fatalf("ReleaseLoginLock: %v", err)
	}
	ok, err := repo.AcquireLoginLock(ctx, "lockuser", 99)
	if err != nil {
		t.Fatalf("AcquireLoginLock after release: %v", err)
	}
	if !ok {
		t.Fatalf("expected AcquireLoginLock to succeed after ReleaseLoginLock")
	}
}

func TestLegacyPlaintextPasswordUpgradesToArgon2idOnLogin(t *testing.T) {
	repo := openTestRepo(t)
	ctx := context.Background()

	acc := makeSampleAccount("ADMIN", "admin")
	if err := repo.SaveAccountSnapshot(ctx, acc); err != nil {
		t.Fatalf("SaveAccountSnapshot: %v", err)
	}

	// Before login, password should be stored as legacy plaintext.
	rec, err := repo.GetAccountByUsername(ctx, "admin")
	if err != nil {
		t.Fatalf("GetAccountByUsername before login: %v", err)
	}
	if !rec.PasswordIsLegacy {
		t.Fatalf("expected PasswordIsLegacy=true before first login")
	}
	if strings.HasPrefix(rec.PasswordHash, "$argon2id$") {
		t.Fatalf("expected legacy password before upgrade, got argon2id hash")
	}

	// Wrong password must fail and must NOT upgrade.
	ok, err := repo.VerifyAndUpgradePassword(ctx, "admin", "wrongpass")
	if err != nil {
		t.Fatalf("VerifyAndUpgradePassword(wrong): %v", err)
	}
	if ok {
		t.Fatalf("expected wrong password to be rejected")
	}
	rec, err = repo.GetAccountByUsername(ctx, "ADMIN")
	if err != nil {
		t.Fatalf("GetAccountByUsername after wrong password: %v", err)
	}
	if !rec.PasswordIsLegacy {
		t.Fatalf("expected PasswordIsLegacy to remain true after failed login")
	}

	// First correct login succeeds and transparently upgrades to Argon2id.
	ok, err = repo.VerifyAndUpgradePassword(ctx, "admin", "admin")
	if err != nil {
		t.Fatalf("VerifyAndUpgradePassword(correct): %v", err)
	}
	if !ok {
		t.Fatalf("expected legacy plaintext password login to succeed")
	}

	rec, err = repo.GetAccountByUsername(ctx, "ADMIN")
	if err != nil {
		t.Fatalf("GetAccountByUsername after upgrade: %v", err)
	}
	if rec.PasswordIsLegacy {
		t.Fatalf("expected PasswordIsLegacy=false after upgrade")
	}
	if !strings.HasPrefix(rec.PasswordHash, "$argon2id$") {
		t.Fatalf("expected Argon2id hash after upgrade, got %q", rec.PasswordHash)
	}

	// Subsequent snapshot save must NOT downgrade Argon2id back to plaintext.
	if err := repo.SaveAccountSnapshot(ctx, acc); err != nil {
		t.Fatalf("SaveAccountSnapshot post-upgrade: %v", err)
	}
	recAfterSave, err := repo.GetAccountByUsername(ctx, "ADMIN")
	if err != nil {
		t.Fatalf("GetAccountByUsername post-save: %v", err)
	}
	if recAfterSave.PasswordIsLegacy || !strings.HasPrefix(recAfterSave.PasswordHash, "$argon2id$") {
		t.Fatalf("SaveAccountSnapshot downgraded Argon2id password: legacy=%v hash=%q", recAfterSave.PasswordIsLegacy, recAfterSave.PasswordHash)
	}

	// Subsequent login verifies against Argon2id hash.
	ok, err = repo.VerifyAndUpgradePassword(ctx, "ADMIN", "admin")
	if err != nil || !ok {
		t.Fatalf("post-upgrade login with correct password: ok=%v err=%v", ok, err)
	}
	ok, err = repo.VerifyAndUpgradePassword(ctx, "ADMIN", "badpass")
	if err != nil || ok {
		t.Fatalf("post-upgrade login with bad password: ok=%v err=%v", ok, err)
	}
}

func TestTransferItemAtomicAndIdempotencyKey(t *testing.T) {
	repo := openTestRepo(t)
	ctx := context.Background()

	// Seed two accounts with one character each.
	accA := makeSampleAccount("TraderA", "passA")
	accA.Char[0].MobName = "SellerOne"
	accB := makeSampleAccount("TraderB", "passB")
	accB.Char[0].MobName = "BuyerOne"
	accB.Char[0].Carry[0] = protocol.Item{} // clear target slot 0

	if err := repo.SaveAccountSnapshot(ctx, accA); err != nil {
		t.Fatalf("SaveAccountSnapshot(A): %v", err)
	}
	if err := repo.SaveAccountSnapshot(ctx, accB); err != nil {
		t.Fatalf("SaveAccountSnapshot(B): %v", err)
	}

	charA, err := repo.GetCharacterByName(ctx, "SellerOne")
	if err != nil {
		t.Fatalf("GetCharacterByName(SellerOne): %v", err)
	}
	charB, err := repo.GetCharacterByName(ctx, "BuyerOne")
	if err != nil {
		t.Fatalf("GetCharacterByName(BuyerOne): %v", err)
	}

	// Put a distinct valuable item in SellerOne carry slot 5.
	sword := store.ItemRecord{
		OwnerType: store.OwnerTypeCarry,
		OwnerID:   charA.ID,
		Slot:      5,
		Item: protocol.Item{
			Index: 915,
			Effects: [3]protocol.ItemEffect{
				{Effect: 43, Value: 15},
				{Effect: 2, Value: 63},
				{Effect: 71, Value: 20},
			},
		},
		EnhanceLevel: 15,
	}
	if _, err := repo.PutItem(ctx, sword); err != nil {
		t.Fatalf("PutItem(sword): %v", err)
	}

	// Sub-case 1: Concurrent replay with the SAME idempotency_key.
	const replayWorkers = 6
	start := make(chan struct{})
	var wg sync.WaitGroup
	var successCount atomic.Int32
	var dupCount atomic.Int32
	otherErrs := make(chan error, replayWorkers)

	for i := 0; i < replayWorkers; i++ {
		wg.Add(1)
		go func() {
			defer wg.Done()
			<-start
			err := repo.TransferItemAtomic(ctx, store.ItemTransferRequest{
				IdempotencyKey: "trade-idem-001",
				ActorID:        charA.ID,
				Action:         "trade",
				FromOwnerType:  store.OwnerTypeCarry,
				FromOwnerID:    charA.ID,
				FromSlot:       5,
				ToOwnerType:    store.OwnerTypeCarry,
				ToOwnerID:      charB.ID,
				ToSlot:         7,
			})
			switch {
			case err == nil:
				successCount.Add(1)
			case errors.Is(err, store.ErrDuplicateIdempotencyKey):
				dupCount.Add(1)
			default:
				otherErrs <- err
			}
		}()
	}

	close(start)
	wg.Wait()
	close(otherErrs)

	for err := range otherErrs {
		t.Fatalf("unexpected error in idempotency replay test: %v", err)
	}
	if successCount.Load() != 1 || dupCount.Load() != replayWorkers-1 {
		t.Fatalf("replay counts: success=%d dup=%d, want success=1 dup=%d", successCount.Load(), dupCount.Load(), replayWorkers-1)
	}

	// Verify conservation: source slot 5 empty, target slot 7 has exact sword.
	if _, err := repo.GetItem(ctx, store.OwnerTypeCarry, charA.ID, 5); !errors.Is(err, store.ErrNotFound) {
		t.Fatalf("expected SellerOne slot 5 empty (ErrNotFound), got %v", err)
	}
	gotItem, err := repo.GetItem(ctx, store.OwnerTypeCarry, charB.ID, 7)
	if err != nil {
		t.Fatalf("GetItem(BuyerOne slot 7): %v", err)
	}
	if gotItem.Item != sword.Item || gotItem.EnhanceLevel != 15 {
		t.Fatalf("transferred item mismatch: got %+v, want item=%+v enhance=15", gotItem, sword.Item)
	}

	// Sub-case 2: Concurrent double-spend with DIFFERENT idempotency keys from BuyerOne slot 7
	// into two different slots on SellerOne. Exactly 1 must succeed and total items with index 915 == 1.
	const doubleSpendWorkers = 6
	start2 := make(chan struct{})
	var wg2 sync.WaitGroup
	var dsSuccess atomic.Int32
	var dsEmpty atomic.Int32
	dsErrs := make(chan error, doubleSpendWorkers)

	for i := 0; i < doubleSpendWorkers; i++ {
		wg2.Add(1)
		targetSlot := int16(10 + i)
		idemKey := fmt.Sprintf("double-spend-attempt-%d", i)
		go func(slot int16, key string) {
			defer wg2.Done()
			<-start2
			err := repo.TransferItemAtomic(ctx, store.ItemTransferRequest{
				IdempotencyKey: key,
				ActorID:        charB.ID,
				Action:         "trade",
				FromOwnerType:  store.OwnerTypeCarry,
				FromOwnerID:    charB.ID,
				FromSlot:       7,
				ToOwnerType:    store.OwnerTypeCarry,
				ToOwnerID:      charA.ID,
				ToSlot:         slot,
			})
			switch {
			case err == nil:
				dsSuccess.Add(1)
			case errors.Is(err, store.ErrSourceSlotEmpty):
				dsEmpty.Add(1)
			default:
				dsErrs <- err
			}
		}(targetSlot, idemKey)
	}

	close(start2)
	wg2.Wait()
	close(dsErrs)

	for err := range dsErrs {
		t.Fatalf("unexpected error in double-spend test: %v", err)
	}
	if dsSuccess.Load() != 1 || dsEmpty.Load() != doubleSpendWorkers-1 {
		t.Fatalf("double-spend counts: success=%d empty=%d, want success=1 empty=%d", dsSuccess.Load(), dsEmpty.Load(), doubleSpendWorkers-1)
	}

	// Confirm item count conservation in DB: exactly 1 row with item_index = 915.
	var totalCopies int
	if err := repo.Pool().QueryRow(ctx, `SELECT COUNT(*) FROM character_items WHERE item_index = 915`).Scan(&totalCopies); err != nil {
		t.Fatalf("count item copies: %v", err)
	}
	if totalCopies != 1 {
		t.Fatalf("item duplication detected! total copies of item 915 = %d, want 1", totalCopies)
	}

	// Confirm audit log count: exactly 2 successful transfers logged.
	var auditCount int
	if err := repo.Pool().QueryRow(ctx, `SELECT COUNT(*) FROM item_audit_logs WHERE action = 'trade'`).Scan(&auditCount); err != nil {
		t.Fatalf("count audit logs: %v", err)
	}
	if auditCount != 2 {
		t.Fatalf("expected 2 trade audit log rows, got %d", auditCount)
	}
}

func TestCharacterClassIDAllowsFifthClassWarriorAndSkillPresets(t *testing.T) {
	repo := openTestRepo(t)
	ctx := context.Background()

	acc := makeSampleAccount("WydmHeroAcc", "wydmpass")
	if err := repo.SaveAccountSnapshot(ctx, acc); err != nil {
		t.Fatalf("SaveAccountSnapshot: %v", err)
	}
	accRec, err := repo.GetAccountByUsername(ctx, "wydmheroacc")
	if err != nil {
		t.Fatalf("GetAccountByUsername: %v", err)
	}

	// Create 5th class Warrior (class_id = 4) in slot 1.
	warrior := &store.CharacterRecord{
		AccountID: accRec.ID,
		ServerID:  1,
		Slot:      1,
		Name:      "GreatswordKai",
		ClassID:   4, // 5th class: Warrior (unlocks MAX_CLASS=4 limit)
		Level:     1,
		BaseScore: protocol.Score{
			Level: 1,
			MaxHp: 450,
			Hp:    450,
			Str:   40,
			Con:   30,
		},
		CurrentScore: protocol.Score{
			Level: 1,
			MaxHp: 450,
			Hp:    450,
		},
	}
	charID, err := repo.CreateCharacter(ctx, warrior)
	if err != nil {
		t.Fatalf("CreateCharacter(class_id=4 Warrior): %v", err)
	}

	loaded, err := repo.GetCharacterByID(ctx, charID)
	if err != nil {
		t.Fatalf("GetCharacterByID: %v", err)
	}
	if loaded.ClassID != 4 || loaded.Name != "GreatswordKai" {
		t.Fatalf("loaded warrior mismatch: class_id=%d name=%q", loaded.ClassID, loaded.Name)
	}

	// Case-insensitive character name uniqueness must reject "greatswordkai".
	dupChar := *warrior
	dupChar.Slot = 2
	dupChar.Name = "greatswordkai"
	if _, err := repo.CreateCharacter(ctx, &dupChar); !errors.Is(err, store.ErrAlreadyExists) {
		t.Fatalf("expected ErrAlreadyExists for case-insensitive duplicate name, got %v", err)
	}

	// Persist multiple skill presets for Warrior and read back.
	preset0 := store.SkillPreset{
		PresetIndex: 0,
		Name:        "PvE Cleave",
		HotbarSlots: []int32{101, 102, 103, 104, -1, -1, -1, -1},
		IsActive:    true,
	}
	preset1 := store.SkillPreset{
		PresetIndex: 1,
		Name:        "PvP Burst",
		HotbarSlots: []int32{105, 106, 101, 108, 109, -1, -1, -1},
		IsActive:    false,
	}
	if err := repo.UpsertSkillPreset(ctx, charID, preset0); err != nil {
		t.Fatalf("UpsertSkillPreset(0): %v", err)
	}
	if err := repo.UpsertSkillPreset(ctx, charID, preset1); err != nil {
		t.Fatalf("UpsertSkillPreset(1): %v", err)
	}
	// Update preset 1 and switch active preset to 1.
	preset1.IsActive = true
	preset1.Name = "PvP Burst v2"
	if err := repo.UpsertSkillPreset(ctx, charID, preset1); err != nil {
		t.Fatalf("UpsertSkillPreset(1 update): %v", err)
	}

	presets, err := repo.ListSkillPresets(ctx, charID)
	if err != nil {
		t.Fatalf("ListSkillPresets: %v", err)
	}
	if len(presets) != 2 {
		t.Fatalf("expected 2 skill presets, got %d", len(presets))
	}
	if presets[0].PresetIndex != 0 || presets[0].Name != "PvE Cleave" || presets[0].IsActive {
		t.Fatalf("unexpected preset[0]: %+v (expected IsActive=false after preset 1 activated)", presets[0])
	}
	if presets[1].PresetIndex != 1 || presets[1].Name != "PvP Burst v2" || !presets[1].IsActive || len(presets[1].HotbarSlots) != 8 || presets[1].HotbarSlots[0] != 105 {
		t.Fatalf("unexpected preset[1]: %+v", presets[1])
	}

	// Verify WYD M enhance transfer recording & idempotency.
	enhRec := store.EnhanceTransferRecord{
		IdempotencyKey:     "enh-transfer-001",
		CharacterID:        charID,
		SourceEnhanceLevel: 12,
		TargetEnhanceLevel: 11,
		PityCounter:        3,
		TransferredAttrs:   map[string]any{"bonus_dmg": 45, "crit": 5},
		Status:             "completed",
	}
	if err := repo.RecordEnhanceTransfer(ctx, enhRec); err != nil {
		t.Fatalf("RecordEnhanceTransfer: %v", err)
	}
	if err := repo.RecordEnhanceTransfer(ctx, enhRec); !errors.Is(err, store.ErrDuplicateIdempotencyKey) {
		t.Fatalf("expected ErrDuplicateIdempotencyKey on duplicate enhance transfer, got %v", err)
	}

	// Verify WYD M season progress upsert & readback.
	prog := store.SeasonProgress{
		SeasonID:       "S1-2026",
		AccountID:      accRec.ID,
		CharacterID:    &charID,
		Points:         1500,
		Tier:           12,
		ClaimedRewards: []string{"tier_1", "tier_5", "tier_10"},
		ExtraData:      map[string]any{"pass_premium": true},
	}
	if err := repo.UpsertSeasonProgress(ctx, prog); err != nil {
		t.Fatalf("UpsertSeasonProgress: %v", err)
	}
	gotProg, err := repo.GetSeasonProgress(ctx, "S1-2026", accRec.ID)
	if err != nil {
		t.Fatalf("GetSeasonProgress: %v", err)
	}
	if gotProg.Points != 1500 || gotProg.Tier != 12 || len(gotProg.ClaimedRewards) != 3 {
		t.Fatalf("unexpected season progress: %+v", gotProg)
	}

	// Verify guilds, guild_relations, and rankings persistence.
	g1 := savefmt.GuildInfoEntry{GuildID: 10, Fame: 500, Clan: 7, Nivel: 3, SubLeaderName: [3]string{"SubA", "", ""}}
	g2 := savefmt.GuildInfoEntry{GuildID: 11, Fame: 300, Clan: 8, Nivel: 2}
	if err := repo.UpsertGuild(ctx, g1, "RedKnights"); err != nil {
		t.Fatalf("UpsertGuild(10): %v", err)
	}
	if err := repo.UpsertGuild(ctx, g2, "BlueOrder"); err != nil {
		t.Fatalf("UpsertGuild(11): %v", err)
	}
	if err := repo.UpsertGuildRelation(ctx, 10, 11, "war", map[string]any{"declared_by": "GreatswordKai"}); err != nil {
		t.Fatalf("UpsertGuildRelation: %v", err)
	}
	rels, err := repo.ListGuildRelations(ctx, 10)
	if err != nil || len(rels) != 1 || rels[0].TargetGuildID != 11 || rels[0].RelationType != "war" {
		t.Fatalf("ListGuildRelations: rels=%+v err=%v", rels, err)
	}

	if err := repo.UpsertRanking(ctx, store.RankingEntry{
		Category:      "exp",
		ServerID:      1,
		CharacterID:   &charID,
		CharacterName: "GreatswordKai",
		ClassID:       4,
		Level:         400,
		Score:         987654321,
		RankPosition:  1,
	}); err != nil {
		t.Fatalf("UpsertRanking: %v", err)
	}
	// Verify nullable CharacterID ranking upserts deduplicate case-insensitively by character_name.
	if err := repo.UpsertRanking(ctx, store.RankingEntry{
		Category:      "exp",
		ServerID:      1,
		CharacterID:   nil,
		CharacterName: "LegacyHero",
		ClassID:       0,
		Level:         355,
		Score:         500000,
		RankPosition:  2,
	}); err != nil {
		t.Fatalf("UpsertRanking(nil charID #1): %v", err)
	}
	if err := repo.UpsertRanking(ctx, store.RankingEntry{
		Category:      "exp",
		ServerID:      1,
		CharacterID:   nil,
		CharacterName: "legacyhero",
		ClassID:       0,
		Level:         360,
		Score:         750000,
		RankPosition:  2,
	}); err != nil {
		t.Fatalf("UpsertRanking(nil charID #2): %v", err)
	}
	board, err := repo.ListRankings(ctx, "exp", 1, 10)
	if err != nil || len(board) != 2 || board[0].CharacterName != "GreatswordKai" || board[0].ClassID != 4 {
		t.Fatalf("ListRankings: board=%+v err=%v", board, err)
	}
	if board[1].Score != 750000 || board[1].Level != 360 {
		t.Fatalf("expected updated nil-charID ranking row, got %+v", board[1])
	}
}

func TestAccountSnapshotAndGuildTableByteExactRoundTrip(t *testing.T) {
	repo := openTestRepo(t)
	ctx := context.Background()

	// Locate real Servidor/Data samples relative to server-go/internal/store.
	adminPath := filepath.Join("..", "..", "..", "Servidor", "Data", "DBSrv", "account", "A", "admin")
	origAdminBytes, err := os.ReadFile(adminPath)
	if err != nil {
		t.Skipf("real admin account fixture not found at %s: %v", adminPath, err)
	}

	acc, err := savefmt.ParseAccountFile(origAdminBytes)
	if err != nil {
		t.Fatalf("ParseAccountFile(admin): %v", err)
	}
	if err := repo.SaveAccountSnapshot(ctx, acc); err != nil {
		t.Fatalf("SaveAccountSnapshot(admin): %v", err)
	}

	loadedAcc, err := repo.LoadAccountSnapshot(ctx, acc.Info.AccountName)
	if err != nil {
		t.Fatalf("LoadAccountSnapshot(admin): %v", err)
	}
	rtAdminBytes, err := loadedAcc.MarshalBinary()
	if err != nil {
		t.Fatalf("MarshalBinary(loaded admin): %v", err)
	}
	if !bytes.Equal(origAdminBytes, rtAdminBytes) {
		t.Fatalf("admin account round-trip SHA-256 mismatch: orig=%x got=%x", sha256.Sum256(origAdminBytes), sha256.Sum256(rtAdminBytes))
	}

	// Verify real GuildInfo table round-trip if present.
	guildPath := filepath.Join("..", "..", "..", "Servidor", "Data", "Common", "GuildInfo")
	origGuildBytes, err := os.ReadFile(guildPath)
	if err != nil {
		t.Skipf("real GuildInfo fixture not found at %s: %v", guildPath, err)
	}
	entries, err := savefmt.ParseGuildInfoTable(origGuildBytes)
	if err != nil {
		t.Fatalf("ParseGuildInfoTable: %v", err)
	}
	if err := repo.SaveGuildTable(ctx, entries); err != nil {
		t.Fatalf("SaveGuildTable: %v", err)
	}
	loadedEntries, err := repo.LoadGuildTable(ctx)
	if err != nil {
		t.Fatalf("LoadGuildTable: %v", err)
	}
	rtGuildBytes, err := savefmt.MarshalGuildInfoTable(loadedEntries)
	if err != nil {
		t.Fatalf("MarshalGuildInfoTable: %v", err)
	}
	if !bytes.Equal(origGuildBytes, rtGuildBytes) {
		t.Fatalf("GuildInfo table round-trip SHA-256 mismatch: orig=%x got=%x", sha256.Sum256(origGuildBytes), sha256.Sum256(rtGuildBytes))
	}
}

func TestVerifyArgon2idHashRejectsEmptySaltOrHash(t *testing.T) {
	for _, bad := range []string{
		"$argon2id$v=19$m=65536,t=1,p=4$$AAAA",
		"$argon2id$v=19$m=65536,t=1,p=4$AAAA$",
	} {
		ok, err := store.VerifyArgon2idHash(bad, "secret")
		if ok || !errors.Is(err, store.ErrInvalidArgument) {
			t.Fatalf("VerifyArgon2idHash(%q) = (%v, %v), want (false, ErrInvalidArgument)", bad, ok, err)
		}
	}
}

func TestHashAndVerifyPasswordArgon2id(t *testing.T) {
	hash, err := store.HashPasswordArgon2id("StrongPass123!")
	if err != nil {
		t.Fatalf("HashPasswordArgon2id: %v", err)
	}
	if !store.IsArgon2idHash(hash) {
		t.Fatalf("expected Argon2id hash prefix, got %q", hash)
	}
	ok, err := store.VerifyPasswordArgon2id(hash, "StrongPass123!")
	if err != nil || !ok {
		t.Fatalf("VerifyPasswordArgon2id(match) = (%v, %v), want (true, nil)", ok, err)
	}
	ok, err = store.VerifyPasswordArgon2id(hash, "WrongPass123!")
	if err != nil || ok {
		t.Fatalf("VerifyPasswordArgon2id(mismatch) = (%v, %v), want (false, nil)", ok, err)
	}
}

func TestRegisterAccountAndChangePasswordPG(t *testing.T) {
	repo := openTestRepo(t)
	ctx := context.Background()

	id, err := repo.RegisterAccount(ctx, "Hero_01", "InitialPass1", "123456")
	if err != nil {
		t.Fatalf("RegisterAccount: %v", err)
	}
	if id <= 0 {
		t.Fatalf("expected positive account id, got %d", id)
	}

	// Duplicate registration (case-insensitive) -> ErrAccountExists.
	if _, err := repo.RegisterAccount(ctx, "hero_01", "AnotherPass2", ""); !errors.Is(err, store.ErrAccountExists) {
		t.Fatalf("duplicate RegisterAccount err=%v want ErrAccountExists", err)
	}

	// Wrong old password or missing account -> uniform ErrInvalidCredentials.
	if err := repo.ChangePassword(ctx, "Hero_01", "WrongPass999", "UpdatedPass2", ""); !errors.Is(err, store.ErrInvalidCredentials) {
		t.Fatalf("ChangePassword(wrong old) err=%v want ErrInvalidCredentials", err)
	}
	if err := repo.ChangePassword(ctx, "MissingUser", "InitialPass1", "UpdatedPass2", ""); !errors.Is(err, store.ErrInvalidCredentials) {
		t.Fatalf("ChangePassword(missing) err=%v want ErrInvalidCredentials", err)
	}

	// Valid password + numeric password change.
	if err := repo.ChangePassword(ctx, "Hero_01", "InitialPass1", "UpdatedPass2", "654321"); err != nil {
		t.Fatalf("ChangePassword(valid): %v", err)
	}

	ok, err := repo.VerifyAndUpgradePassword(ctx, "Hero_01", "InitialPass1")
	if err != nil || ok {
		t.Fatalf("old password must fail: (%v, %v)", ok, err)
	}
	ok, err = repo.VerifyAndUpgradePassword(ctx, "Hero_01", "UpdatedPass2")
	if err != nil || !ok {
		t.Fatalf("new password must succeed: (%v, %v)", ok, err)
	}

	rec, err := repo.GetAccountByUsername(ctx, "Hero_01")
	if err != nil {
		t.Fatalf("GetAccountByUsername: %v", err)
	}
	ok, err = store.VerifyPasswordArgon2id(rec.NumericTokenHash, "654321")
	if err != nil || !ok {
		t.Fatalf("updated numeric_token_hash verify = (%v, %v), want (true, nil)", ok, err)
	}

	// UpdateNumericTokenHash updates numeric_token_hash atomically and survives stale SaveAccountSnapshot.
	staleSnap, err := repo.LoadAccountSnapshot(ctx, "Hero_01")
	if err != nil {
		t.Fatalf("LoadAccountSnapshot: %v", err)
	}
	newNumHash, err := repo.UpdateNumericTokenHash(ctx, "Hero_01", "989898")
	if err != nil {
		t.Fatalf("UpdateNumericTokenHash: %v", err)
	}
	if !store.IsArgon2idHash(newNumHash) {
		t.Fatalf("expected Argon2id hash from UpdateNumericTokenHash, got %q", newNumHash)
	}
	if err := repo.SaveAccountSnapshot(ctx, staleSnap); err != nil {
		t.Fatalf("SaveAccountSnapshot(stale): %v", err)
	}
	rec, err = repo.GetAccountByUsername(ctx, "Hero_01")
	if err != nil {
		t.Fatalf("GetAccountByUsername after stale save: %v", err)
	}
	if ok, err := store.VerifyPasswordArgon2id(rec.NumericTokenHash, "989898"); err != nil || !ok {
		t.Fatalf("numeric_token_hash reverted by stale save: (%v, %v)", ok, err)
	}
}

func TestAdminOpsAndAuditPG(t *testing.T) {
	repo := openTestRepo(t)
	ctx := context.Background()

	// 1. Verify migration 0005_admin_audit_logs and supporting item_audit_logs indexes applied.
	versions, err := migrations.AppliedVersions(ctx, repo.Pool())
	if err != nil {
		t.Fatalf("AppliedVersions: %v", err)
	}
	hasV5 := false
	for _, v := range versions {
		if v == 5 {
			hasV5 = true
		}
	}
	if !hasV5 {
		t.Fatalf("expected migration 5 to be applied, got versions=%v", versions)
	}
	for _, idxName := range []string{
		"ix_admin_audit_logs_created",
		"ix_admin_audit_logs_action_target",
		"ix_item_audit_logs_created_id",
		"ix_item_audit_logs_from_owner",
		"ix_item_audit_logs_to_owner",
	} {
		var regclass *string
		if err := repo.Pool().QueryRow(ctx, `SELECT to_regclass($1)::text`, "public."+idxName).Scan(&regclass); err != nil {
			t.Fatalf("check index %s: %v", idxName, err)
		}
		if regclass == nil {
			t.Fatalf("expected index %s to exist after migration 0005", idxName)
		}
	}

	// 2. Seed two accounts with characters, soft-delete one character, and check GetAdminSummaryCounts.
	acc1 := makeSampleAccount("ADMIN_PG1", "secret123")
	acc1.Char[1] = protocol.Mob{MobName: "HeroTwo", Class: 1}
	if err := repo.SaveAccountSnapshot(ctx, acc1); err != nil {
		t.Fatalf("SaveAccountSnapshot(acc1): %v", err)
	}
	acc2 := makeSampleAccount("ADMIN_PG2", "secret456")
	acc2.Char[0].MobName = "HeroThree"
	if err := repo.SaveAccountSnapshot(ctx, acc2); err != nil {
		t.Fatalf("SaveAccountSnapshot(acc2): %v", err)
	}

	rec1, err := repo.GetAccountByUsername(ctx, "ADMIN_PG1")
	if err != nil {
		t.Fatalf("GetAccountByUsername(ADMIN_PG1): %v", err)
	}
	if err := repo.SoftDeleteCharacter(ctx, rec1.ID, 1); err != nil {
		t.Fatalf("SoftDeleteCharacter: %v", err)
	}

	counts, err := repo.GetAdminSummaryCounts(ctx)
	if err != nil {
		t.Fatalf("GetAdminSummaryCounts: %v", err)
	}
	if counts.TotalAccounts != 2 || counts.TotalCharacters != 2 {
		t.Fatalf("GetAdminSummaryCounts = %+v, want {TotalAccounts:2 TotalCharacters:2}", counts)
	}

	// 3. SetAccountBlocked: unknown -> ErrNotFound; ban -> persists and survives stale SaveAccountSnapshot; unban -> clears.
	if _, err := repo.SetAccountBlocked(ctx, "NO_SUCH_USER", true, "test", "gm_pg"); !errors.Is(err, store.ErrNotFound) {
		t.Fatalf("SetAccountBlocked(unknown) err=%v want ErrNotFound", err)
	}

	staleSnap, err := repo.LoadAccountSnapshot(ctx, "ADMIN_PG1")
	if err != nil {
		t.Fatalf("LoadAccountSnapshot(ADMIN_PG1): %v", err)
	}

	banRec, err := repo.SetAccountBlocked(ctx, "admin_pg1", true, "macro abuse", "gm_pg")
	if err != nil {
		t.Fatalf("SetAccountBlocked(ban): %v", err)
	}
	if !banRec.IsBlocked || banRec.Username != "ADMIN_PG1" {
		t.Fatalf("unexpected ban record: %+v", banRec)
	}

	// Stale gameplay save with IsBlocked=false must NOT revert an admin ban.
	staleSnap.IsBlocked = false
	if err := repo.SaveAccountSnapshot(ctx, staleSnap); err != nil {
		t.Fatalf("SaveAccountSnapshot(stale): %v", err)
	}
	afterStale, err := repo.GetAccountByUsername(ctx, "ADMIN_PG1")
	if err != nil {
		t.Fatalf("GetAccountByUsername after stale save: %v", err)
	}
	if !afterStale.IsBlocked {
		t.Fatalf("stale SaveAccountSnapshot reverted admin ban on ADMIN_PG1")
	}

	unbanRec, err := repo.SetAccountBlocked(ctx, "ADMIN_PG1", false, "appeal accepted", "gm_lead")
	if err != nil {
		t.Fatalf("SetAccountBlocked(unban): %v", err)
	}
	if unbanRec.IsBlocked {
		t.Fatalf("expected IsBlocked=false after unban, got %+v", unbanRec)
	}

	// 4. ListItemAuditLogs: verify both enhance transfers and atomic item transfers are queryable by character_id.
	char1, err := repo.GetCharacterByName(ctx, "HeroOne")
	if err != nil {
		t.Fatalf("GetCharacterByName(HeroOne): %v", err)
	}
	char3, err := repo.GetCharacterByName(ctx, "HeroThree")
	if err != nil {
		t.Fatalf("GetCharacterByName(HeroThree): %v", err)
	}

	if err := repo.RecordEnhanceTransfer(ctx, store.EnhanceTransferRecord{
		IdempotencyKey:     "pg-enh-1",
		CharacterID:        char1.ID,
		SourceEnhanceLevel: 10,
		TargetEnhanceLevel: 11,
		PityCounter:        2,
		Status:             "completed",
	}); err != nil {
		t.Fatalf("RecordEnhanceTransfer: %v", err)
	}
	if _, err := repo.PutItem(ctx, store.ItemRecord{
		OwnerType: store.OwnerTypeCarry,
		OwnerID:   char3.ID,
		Slot:      5,
		Item:      protocol.Item{Index: 777},
	}); err != nil {
		t.Fatalf("PutItem(char3): %v", err)
	}
	if err := repo.TransferItemAtomic(ctx, store.ItemTransferRequest{
		IdempotencyKey: "pg-xfer-1",
		ActorID:        char3.ID,
		Action:         "trade",
		FromOwnerType:  store.OwnerTypeCarry,
		FromOwnerID:    char3.ID,
		FromSlot:       5,
		ToOwnerType:    store.OwnerTypeCarry,
		ToOwnerID:      char1.ID,
		ToSlot:         6,
	}); err != nil {
		t.Fatalf("TransferItemAtomic: %v", err)
	}

	char1Logs, err := repo.ListItemAuditLogs(ctx, char1.ID, 50)
	if err != nil {
		t.Fatalf("ListItemAuditLogs(char1): %v", err)
	}
	if len(char1Logs) != 2 {
		t.Fatalf("expected 2 item audit logs for char1 (enhance + inbound trade), got %d: %+v", len(char1Logs), char1Logs)
	}
	allItemLogs, err := repo.ListItemAuditLogs(ctx, 0, 50)
	if err != nil {
		t.Fatalf("ListItemAuditLogs(all): %v", err)
	}
	if len(allItemLogs) != 2 {
		t.Fatalf("expected 2 total item audit logs, got %d", len(allItemLogs))
	}

	// 5. SetActiveSeasonConfig: atomically switches active season and leaves only one active row.
	s2, err := repo.SetActiveSeasonConfig(ctx, store.SeasonConfig{
		SeasonID: 2,
		Name:     "Season 2: Eclipse",
		Config:   map[string]any{"points_per_tier": 150, "max_tier": 50},
	}, "gm_pg", "start s2")
	if err != nil {
		t.Fatalf("SetActiveSeasonConfig(2): %v", err)
	}
	if s2.SeasonID != 2 || !s2.Active {
		t.Fatalf("unexpected S2 config: %+v", s2)
	}

	s3, err := repo.SetActiveSeasonConfig(ctx, store.SeasonConfig{
		SeasonID: 3,
		Name:     "Season 3: Dawn",
		Config:   map[string]any{"points_per_tier": 200, "max_tier": 60},
	}, "gm_lead", "start s3")
	if err != nil {
		t.Fatalf("SetActiveSeasonConfig(3): %v", err)
	}
	if s3.SeasonID != 3 || !s3.Active {
		t.Fatalf("unexpected S3 config: %+v", s3)
	}

	activeCfg, err := repo.GetActiveSeasonConfig(ctx)
	if err != nil {
		t.Fatalf("GetActiveSeasonConfig: %v", err)
	}
	if activeCfg.SeasonID != 3 || activeCfg.Name != "Season 3: Dawn" {
		t.Fatalf("unexpected active season config: %+v", activeCfg)
	}

	var activeCount int
	if err := repo.Pool().QueryRow(ctx, `SELECT COUNT(*) FROM season_configs WHERE active = TRUE`).Scan(&activeCount); err != nil {
		t.Fatalf("count active seasons: %v", err)
	}
	if activeCount != 1 {
		t.Fatalf("expected exactly 1 active season row, got %d", activeCount)
	}

	// 6. ListAdminAuditLogs: verify all 4 write actions recorded newest-first.
	adminLogs, err := repo.ListAdminAuditLogs(ctx, 20)
	if err != nil {
		t.Fatalf("ListAdminAuditLogs: %v", err)
	}
	if len(adminLogs) != 4 {
		t.Fatalf("expected 4 admin audit logs, got %d: %+v", len(adminLogs), adminLogs)
	}
	wantActions := []string{"season_activate", "season_activate", "account_unban", "account_ban"}
	for i, want := range wantActions {
		if adminLogs[i].Action != want {
			t.Fatalf("adminLogs[%d].Action = %q, want %q (all=%+v)", i, adminLogs[i].Action, want, adminLogs)
		}
	}
	if adminLogs[3].Reason != "macro abuse" || adminLogs[3].Actor != "gm_pg" || adminLogs[3].Target != "ADMIN_PG1" {
		t.Fatalf("unexpected ban admin audit entry: %+v", adminLogs[3])
	}
}
