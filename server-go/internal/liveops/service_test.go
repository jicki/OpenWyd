package liveops_test

import (
	"context"
	"errors"
	"fmt"
	"sort"
	"strings"
	"sync"
	"testing"
	"time"

	"openwyd/server-go/internal/liveops"
	"openwyd/server-go/internal/store"
)

type fakeCharacter struct {
	id        int64
	accountID int64
	serverID  int
	name      string
	classID   int16
	level     int16
	exp       int64
	guildID   uint16
	createdAt time.Time
}

type fakeReceipt struct {
	mailID      int64
	characterID int64
	accountID   int64
	mailScope   string
	readAt      *time.Time
	claimedAt   *time.Time
	deletedAt   *time.Time
}

type fakeLiveOpsStore struct {
	mu sync.Mutex

	configs       map[string]store.LiveOpsConfigRecord
	announcements map[int64]store.LiveOpsAnnouncement
	nextAnnID     int64
	events        map[int64]store.LiveOpsEvent
	nextEventID   int64
	mails         map[int64]store.LiveOpsMail
	mailByKey     map[string]int64
	nextMailID    int64
	receipts      map[[2]int64]*fakeReceipt
	settlements   map[string]store.LiveOpsSettlement
	nextSettleID  int64

	characters     map[int64]fakeCharacter
	guildLeaders   map[uint16]int64
	guildStandings []store.GuildStanding
	guildRelations []store.GuildRelation
	arenaStandings []store.ArenaWinStanding
	rankings       map[string][]store.RankingEntry
	activeSeason           *store.SeasonConfig
	auditLogs              []store.AdminAuditLog
	upsertGuildRelationErr error
	afterUpsertConfig      func(version int64)
}

func newFakeStore() *fakeLiveOpsStore {
	return &fakeLiveOpsStore{
		configs:       make(map[string]store.LiveOpsConfigRecord),
		announcements: make(map[int64]store.LiveOpsAnnouncement),
		events:        make(map[int64]store.LiveOpsEvent),
		mails:         make(map[int64]store.LiveOpsMail),
		mailByKey:     make(map[string]int64),
		receipts:      make(map[[2]int64]*fakeReceipt),
		settlements:   make(map[string]store.LiveOpsSettlement),
		characters:    make(map[int64]fakeCharacter),
		guildLeaders:  make(map[uint16]int64),
		rankings:      make(map[string][]store.RankingEntry),
	}
}

var _ liveops.Store = (*fakeLiveOpsStore)(nil)

func (f *fakeLiveOpsStore) GetLiveOpsConfig(_ context.Context, configKey string) (*store.LiveOpsConfigRecord, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	rec, ok := f.configs[configKey]
	if !ok {
		return nil, store.ErrNotFound
	}
	cp := rec
	cp.PayloadJSON = append([]byte(nil), rec.PayloadJSON...)
	return &cp, nil
}

func (f *fakeLiveOpsStore) UpsertLiveOpsConfig(_ context.Context, configKey string, payloadJSON []byte, updatedBy string) (*store.LiveOpsConfigRecord, error) {
	f.mu.Lock()
	prev := f.configs[configKey]
	rec := store.LiveOpsConfigRecord{
		ConfigKey:   configKey,
		Version:     prev.Version + 1,
		PayloadJSON: append([]byte(nil), payloadJSON...),
		UpdatedBy:   updatedBy,
		UpdatedAt:   time.Now().UTC(),
	}
	f.configs[configKey] = rec
	hook := f.afterUpsertConfig
	cp := rec
	f.mu.Unlock()
	if hook != nil {
		hook(cp.Version)
	}
	return &cp, nil
}

func (f *fakeLiveOpsStore) CreateAnnouncement(_ context.Context, ann store.LiveOpsAnnouncement) (*store.LiveOpsAnnouncement, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	f.nextAnnID++
	ann.ID = f.nextAnnID
	ann.UpdatedAt = time.Now().UTC()
	f.announcements[ann.ID] = ann
	cp := ann
	return &cp, nil
}

func (f *fakeLiveOpsStore) UpdateAnnouncement(_ context.Context, ann store.LiveOpsAnnouncement) (*store.LiveOpsAnnouncement, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	if _, ok := f.announcements[ann.ID]; !ok {
		return nil, store.ErrNotFound
	}
	ann.UpdatedAt = time.Now().UTC()
	f.announcements[ann.ID] = ann
	cp := ann
	return &cp, nil
}

func (f *fakeLiveOpsStore) DeleteAnnouncement(_ context.Context, id int64) error {
	f.mu.Lock()
	defer f.mu.Unlock()
	if _, ok := f.announcements[id]; !ok {
		return store.ErrNotFound
	}
	delete(f.announcements, id)
	return nil
}

func (f *fakeLiveOpsStore) ListAnnouncements(_ context.Context, includeInactive bool, limit int) ([]store.LiveOpsAnnouncement, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	var out []store.LiveOpsAnnouncement
	for _, a := range f.announcements {
		if !includeInactive && !a.Active {
			continue
		}
		out = append(out, a)
	}
	sort.Slice(out, func(i, j int) bool {
		if out[i].Priority != out[j].Priority {
			return out[i].Priority > out[j].Priority
		}
		return out[i].ID > out[j].ID
	})
	if limit > 0 && len(out) > limit {
		out = out[:limit]
	}
	return out, nil
}

func (f *fakeLiveOpsStore) ListActiveAnnouncements(_ context.Context, now time.Time, serverID int) ([]store.LiveOpsAnnouncement, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	var out []store.LiveOpsAnnouncement
	for _, a := range f.announcements {
		if a.ServerID != serverID || !a.Active {
			continue
		}
		if !now.Before(a.StartsAt) && now.Before(a.EndsAt) {
			out = append(out, a)
		}
	}
	sort.Slice(out, func(i, j int) bool {
		if out[i].Priority != out[j].Priority {
			return out[i].Priority > out[j].Priority
		}
		return out[i].ID > out[j].ID
	})
	return out, nil
}

func (f *fakeLiveOpsStore) CreateLiveOpsEvent(_ context.Context, ev store.LiveOpsEvent) (*store.LiveOpsEvent, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	for _, existing := range f.events {
		if existing.EventKey == ev.EventKey {
			return nil, store.ErrAlreadyExists
		}
	}
	f.nextEventID++
	ev.ID = f.nextEventID
	ev.UpdatedAt = time.Now().UTC()
	f.events[ev.ID] = ev
	cp := ev
	return &cp, nil
}

func (f *fakeLiveOpsStore) UpdateLiveOpsEvent(_ context.Context, ev store.LiveOpsEvent) (*store.LiveOpsEvent, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	if _, ok := f.events[ev.ID]; !ok {
		return nil, store.ErrNotFound
	}
	ev.UpdatedAt = time.Now().UTC()
	f.events[ev.ID] = ev
	cp := ev
	return &cp, nil
}

func (f *fakeLiveOpsStore) DeleteLiveOpsEvent(_ context.Context, id int64) error {
	f.mu.Lock()
	defer f.mu.Unlock()
	if _, ok := f.events[id]; !ok {
		return store.ErrNotFound
	}
	delete(f.events, id)
	return nil
}

func (f *fakeLiveOpsStore) ListLiveOpsEvents(_ context.Context, includeInactive bool, limit int) ([]store.LiveOpsEvent, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	var out []store.LiveOpsEvent
	for _, ev := range f.events {
		if !includeInactive && !ev.Active {
			continue
		}
		out = append(out, ev)
	}
	if limit > 0 && len(out) > limit {
		out = out[:limit]
	}
	return out, nil
}

func (f *fakeLiveOpsStore) ListActiveLiveOpsEvents(_ context.Context, now time.Time, serverID int) ([]store.LiveOpsEvent, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	var out []store.LiveOpsEvent
	for _, ev := range f.events {
		if ev.ServerID != serverID || !ev.Active {
			continue
		}
		if !now.Before(ev.StartsAt) && now.Before(ev.EndsAt) {
			out = append(out, ev)
		}
	}
	return out, nil
}

func (f *fakeLiveOpsStore) CreateLiveOpsMail(_ context.Context, mail store.LiveOpsMail) (*store.LiveOpsMail, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	if _, dup := f.mailByKey[mail.IdempotencyKey]; dup {
		return nil, store.ErrDuplicateIdempotencyKey
	}
	f.nextMailID++
	mail.ID = f.nextMailID
	mail.CreatedAt = time.Now().UTC()
	f.mails[mail.ID] = mail
	f.mailByKey[mail.IdempotencyKey] = mail.ID
	cp := mail
	return &cp, nil
}

func (f *fakeLiveOpsStore) mailEligibleLocked(ch fakeCharacter, m store.LiveOpsMail, now time.Time) bool {
	if m.ServerID != ch.serverID {
		return false
	}
	switch m.Scope {
	case "character":
		if m.TargetCharacterID == nil || *m.TargetCharacterID != ch.id {
			return false
		}
	case "account":
		if m.TargetAccountID == nil || *m.TargetAccountID != ch.accountID {
			return false
		}
	case "global":
	default:
		return false
	}
	if now.Before(m.StartsAt) || !now.Before(m.ExpiresAt) {
		return false
	}
	if m.EligibleCreatedBefore != nil && ch.createdAt.After(*m.EligibleCreatedBefore) {
		return false
	}
	return true
}

func (f *fakeLiveOpsStore) accountClaimedLocked(mailID, accountID int64) bool {
	for _, r := range f.receipts {
		if r.mailID == mailID && r.accountID == accountID && r.mailScope == "account" && r.claimedAt != nil {
			return true
		}
	}
	return false
}

func (f *fakeLiveOpsStore) ListCharacterMails(_ context.Context, charID int64, now time.Time, limit int) ([]store.MailView, int, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	ch, ok := f.characters[charID]
	if !ok {
		return nil, 0, store.ErrNotFound
	}
	var out []store.MailView
	unread := 0
	for _, m := range f.mails {
		if !f.mailEligibleLocked(ch, m, now) {
			continue
		}
		rec := f.receipts[[2]int64{m.ID, charID}]
		if rec != nil && rec.deletedAt != nil {
			continue
		}
		isRead := rec != nil && rec.readAt != nil
		isClaimed := (rec != nil && rec.claimedAt != nil) || (m.Scope == "account" && f.accountClaimedLocked(m.ID, ch.accountID))
		if !isRead {
			unread++
		}
		out = append(out, store.MailView{
			MailID:        m.ID,
			Scope:         m.Scope,
			SenderName:    m.SenderName,
			Title:         m.Title,
			Body:          m.Body,
			Attachment:    m.Attachment,
			HasAttachment: m.Attachment.HasAttachment(),
			Read:          isRead,
			Claimed:       isClaimed,
			StartsAt:      m.StartsAt,
			ExpiresAt:     m.ExpiresAt,
			CreatedAt:     m.CreatedAt,
		})
	}
	if limit > 0 && len(out) > limit {
		out = out[:limit]
	}
	return out, unread, nil
}

func (f *fakeLiveOpsStore) MarkMailRead(_ context.Context, charID, mailID int64) error {
	f.mu.Lock()
	defer f.mu.Unlock()
	ch, ok := f.characters[charID]
	if !ok {
		return store.ErrNotFound
	}
	m, ok := f.mails[mailID]
	if !ok {
		return store.ErrNotFound
	}
	now := time.Now().UTC()
	if !f.mailEligibleLocked(ch, m, now) {
		return store.ErrMailIneligible
	}
	key := [2]int64{mailID, charID}
	rec := f.receipts[key]
	if rec == nil {
		rec = &fakeReceipt{mailID: mailID, characterID: charID, accountID: ch.accountID, mailScope: m.Scope}
		f.receipts[key] = rec
	}
	if rec.readAt == nil {
		rec.readAt = &now
	}
	return nil
}

func (f *fakeLiveOpsStore) ClaimCharacterMail(_ context.Context, charID, mailID int64, freeCarrySlots int) (*store.MailClaimResult, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	ch, ok := f.characters[charID]
	if !ok {
		return nil, store.ErrNotFound
	}
	m, ok := f.mails[mailID]
	if !ok {
		return nil, store.ErrNotFound
	}
	now := time.Now().UTC()
	if !f.mailEligibleLocked(ch, m, now) {
		return nil, store.ErrMailIneligible
	}
	key := [2]int64{mailID, charID}
	rec := f.receipts[key]
	if rec != nil {
		if rec.deletedAt != nil {
			return nil, store.ErrNotFound
		}
		if rec.claimedAt != nil {
			return nil, store.ErrMailAlreadyClaimed
		}
	}
	if m.Scope == "account" && f.accountClaimedLocked(mailID, ch.accountID) {
		return nil, store.ErrMailAlreadyClaimed
	}
	if m.Attachment.HasItem() && freeCarrySlots < 1 {
		return nil, store.ErrInventoryFull
	}
	if rec == nil {
		rec = &fakeReceipt{mailID: mailID, characterID: charID, accountID: ch.accountID, mailScope: m.Scope}
		f.receipts[key] = rec
	}
	if rec.readAt == nil {
		rec.readAt = &now
	}
	rec.claimedAt = &now
	return &store.MailClaimResult{
		MailID:         mailID,
		AlreadyClaimed: false,
		Attachment:     m.Attachment,
		ClaimedAt:      now,
	}, nil
}

func (f *fakeLiveOpsStore) DeleteCharacterMail(_ context.Context, charID, mailID int64) error {
	f.mu.Lock()
	defer f.mu.Unlock()
	ch, ok := f.characters[charID]
	if !ok {
		return store.ErrNotFound
	}
	m, ok := f.mails[mailID]
	if !ok {
		return store.ErrNotFound
	}
	now := time.Now().UTC()
	if !f.mailEligibleLocked(ch, m, now) {
		return store.ErrMailIneligible
	}
	key := [2]int64{mailID, charID}
	rec := f.receipts[key]
	if rec == nil {
		rec = &fakeReceipt{mailID: mailID, characterID: charID, accountID: ch.accountID, mailScope: m.Scope}
		f.receipts[key] = rec
	}
	if rec.deletedAt == nil {
		rec.deletedAt = &now
	}
	return nil
}

func (f *fakeLiveOpsStore) GetSettlementByKey(_ context.Context, settlementKey string) (*store.LiveOpsSettlement, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	rec, ok := f.settlements[settlementKey]
	if !ok {
		return nil, store.ErrNotFound
	}
	cp := rec
	return &cp, nil
}

func (f *fakeLiveOpsStore) ListSettlements(_ context.Context, limit int) ([]store.LiveOpsSettlement, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	var out []store.LiveOpsSettlement
	for _, rec := range f.settlements {
		out = append(out, rec)
	}
	sort.Slice(out, func(i, j int) bool {
		return out[i].ID > out[j].ID
	})
	if limit > 0 && len(out) > limit {
		out = out[:limit]
	}
	return out, nil
}

func (f *fakeLiveOpsStore) RecordSettlement(_ context.Context, rec store.LiveOpsSettlement) (*store.LiveOpsSettlement, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	if _, exists := f.settlements[rec.SettlementKey]; exists {
		return nil, store.ErrSettlementAlreadyExists
	}
	f.nextSettleID++
	rec.ID = f.nextSettleID
	rec.SettledAt = time.Now().UTC()
	f.settlements[rec.SettlementKey] = rec
	cp := rec
	return &cp, nil
}

func (f *fakeLiveOpsStore) ListGuildMemberCharacterIDs(_ context.Context, guildID uint16) ([]int64, *int64, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	var ids []int64
	for _, ch := range f.characters {
		if ch.guildID == guildID {
			ids = append(ids, ch.id)
		}
	}
	sort.Slice(ids, func(i, j int) bool { return ids[i] < ids[j] })
	var leader *int64
	if lid, ok := f.guildLeaders[guildID]; ok {
		v := lid
		leader = &v
	}
	return ids, leader, nil
}

func (f *fakeLiveOpsStore) ListTopCharactersByLevel(_ context.Context, serverID int, limit int) ([]store.RankingEntry, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	var chars []fakeCharacter
	for _, ch := range f.characters {
		if ch.serverID == serverID {
			chars = append(chars, ch)
		}
	}
	sort.Slice(chars, func(i, j int) bool {
		if chars[i].level != chars[j].level {
			return chars[i].level > chars[j].level
		}
		if chars[i].exp != chars[j].exp {
			return chars[i].exp > chars[j].exp
		}
		return chars[i].id < chars[j].id
	})
	if limit > 0 && len(chars) > limit {
		chars = chars[:limit]
	}
	out := make([]store.RankingEntry, 0, len(chars))
	for i, ch := range chars {
		idCopy := ch.id
		out = append(out, store.RankingEntry{
			Category:      "level",
			ServerID:      serverID,
			CharacterID:   &idCopy,
			CharacterName: ch.name,
			ClassID:       ch.classID,
			Level:         ch.level,
			Score:         ch.exp,
			RankPosition:  int32(i + 1),
		})
	}
	return out, nil
}

func (f *fakeLiveOpsStore) ListArenaWinStandings(_ context.Context, _, _ time.Time, limit int) ([]store.ArenaWinStanding, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	out := append([]store.ArenaWinStanding(nil), f.arenaStandings...)
	if limit > 0 && len(out) > limit {
		out = out[:limit]
	}
	return out, nil
}

func (f *fakeLiveOpsStore) ListGuildStandings(_ context.Context, limit int) ([]store.GuildStanding, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	out := append([]store.GuildStanding(nil), f.guildStandings...)
	if limit > 0 && len(out) > limit {
		out = out[:limit]
	}
	return out, nil
}

func (f *fakeLiveOpsStore) ReplaceRankingsCategory(_ context.Context, category string, serverID int, entries []store.RankingEntry) error {
	f.mu.Lock()
	defer f.mu.Unlock()
	key := fmt.Sprintf("%s:%d", category, serverID)
	cp := make([]store.RankingEntry, len(entries))
	copy(cp, entries)
	f.rankings[key] = cp
	return nil
}

func (f *fakeLiveOpsStore) ListRankings(_ context.Context, category string, serverID int, limit int) ([]store.RankingEntry, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	key := fmt.Sprintf("%s:%d", category, serverID)
	rows := f.rankings[key]
	if limit > 0 && len(rows) > limit {
		rows = rows[:limit]
	}
	out := make([]store.RankingEntry, len(rows))
	copy(out, rows)
	return out, nil
}

func (f *fakeLiveOpsStore) UpsertGuildRelation(_ context.Context, guildID, targetGuildID uint16, relationType string, metadata map[string]any) error {
	f.mu.Lock()
	defer f.mu.Unlock()
	if f.upsertGuildRelationErr != nil {
		return f.upsertGuildRelationErr
	}
	f.guildRelations = append(f.guildRelations, store.GuildRelation{
		GuildID:       guildID,
		TargetGuildID: targetGuildID,
		RelationType:  relationType,
		Metadata:      metadata,
		UpdatedAt:     time.Now().UTC(),
	})
	return nil
}

func (f *fakeLiveOpsStore) GetActiveSeasonConfig(_ context.Context) (*store.SeasonConfig, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	if f.activeSeason == nil {
		return nil, store.ErrNotFound
	}
	cp := *f.activeSeason
	return &cp, nil
}

func (f *fakeLiveOpsStore) InsertAdminAuditLog(_ context.Context, entry store.AdminAuditLog) error {
	f.mu.Lock()
	defer f.mu.Unlock()
	entry.ID = int64(len(f.auditLogs) + 1)
	entry.CreatedAt = time.Now().UTC()
	f.auditLogs = append(f.auditLogs, entry)
	return nil
}

func TestConfigCenterQuestHotReloadAndMalformedRejection(t *testing.T) {
	ctx := context.Background()
	f := newFakeStore()
	cc, err := liveops.NewConfigCenter(f)
	if err != nil {
		t.Fatalf("NewConfigCenter: %v", err)
	}

	origCatalog := cc.QuestCatalog()
	if origCatalog == nil || len(origCatalog.Quests) == 0 {
		t.Fatalf("expected embedded default quest catalog to load")
	}
	origVer := cc.Version()

	// 1. Valid quests JSON updates QuestCatalog atomically and increments Version.
	validJSON := []byte(`{
		"quests": [
			{
				"id": 101,
				"titleZh": "热更新测试任务一",
				"objectiveType": "talk_npc",
				"targetCount": 1,
				"targetX": 2100,
				"targetY": 2100,
				"warpAllowed": false,
				"rewardExp": 999,
				"rewardGold": 5000,
				"nextQuestId": 0
			}
		]
	}`)
	updatedCat, newVer, err := cc.UpdateQuestCatalog(ctx, validJSON, "gm_alice")
	if err != nil {
		t.Fatalf("UpdateQuestCatalog valid: %v", err)
	}
	if updatedCat == nil || updatedCat.FirstQuestID != 101 || len(updatedCat.Quests) != 1 {
		t.Fatalf("unexpected updated catalog: %+v", updatedCat)
	}
	if newVer <= origVer || cc.Version() != newVer {
		t.Fatalf("expected version to increment from %d, got newVer=%d cc.Version=%d", origVer, newVer, cc.Version())
	}
	if cc.QuestCatalog().FirstQuestID != 101 {
		t.Fatalf("expected QuestCatalog() to reflect hot-reloaded quest 101, got %d", cc.QuestCatalog().FirstQuestID)
	}
	if len(f.auditLogs) != 1 {
		t.Fatalf("expected 1 audit log entry after quest update, got %d", len(f.auditLogs))
	}

	// 2. Malformed JSON returns store.ErrInvalidArgument while keeping prior catalog and version unchanged.
	badPayloads := [][]byte{
		[]byte(`{not valid json`),
		[]byte(`{"quests":[]}`),
		[]byte(`{"quests":[{"id":1,"titleZh":"bad","objectiveType":"unknown_op","targetCount":1}]}`),
	}
	for _, bad := range badPayloads {
		if _, _, err := cc.UpdateQuestCatalog(ctx, bad, "gm_bob"); !errors.Is(err, store.ErrInvalidArgument) {
			t.Fatalf("expected ErrInvalidArgument for bad payload %q, got %v", string(bad), err)
		}
	}
	if cc.Version() != newVer {
		t.Fatalf("malformed update must not change version: got %d want %d", cc.Version(), newVer)
	}
	if cc.QuestCatalog().FirstQuestID != 101 {
		t.Fatalf("malformed update must preserve prior catalog: got FirstQuestID=%d", cc.QuestCatalog().FirstQuestID)
	}
}

func TestRuntimeConfigMultiplierMaxAndClamp(t *testing.T) {
	ctx := context.Background()
	f := newFakeStore()
	cc, err := liveops.NewConfigCenter(f)
	if err != nil {
		t.Fatalf("NewConfigCenter: %v", err)
	}
	svc := liveops.NewService(f, cc)

	now := time.Now().UTC()
	_, err = svc.CreateEvent(ctx, store.LiveOpsEvent{
		ServerID:  0,
		EventKey:  "evt-exp-2x",
		Title:     "2x EXP",
		EventType: "double_exp",
		StartsAt:  now.Add(-1 * time.Hour),
		EndsAt:    now.Add(2 * time.Hour),
		Active:    true,
		Config:    map[string]any{"exp_multiplier": 2.0},
	}, "gm_ops")
	if err != nil {
		t.Fatalf("CreateEvent 1: %v", err)
	}
	_, err = svc.CreateEvent(ctx, store.LiveOpsEvent{
		ServerID:  0,
		EventKey:  "evt-exp-35x-drop-9x",
		Title:     "3.5x EXP & 9x Drop",
		EventType: "double_drop",
		StartsAt:  now.Add(-30 * time.Minute),
		EndsAt:    now.Add(1 * time.Hour),
		Active:    true,
		Config:    map[string]any{"exp_multiplier": 3.5, "drop_multiplier": 9.0},
	}, "gm_ops")
	if err != nil {
		t.Fatalf("CreateEvent 2: %v", err)
	}
	_, err = svc.CreateAnnouncement(ctx, store.LiveOpsAnnouncement{
		ServerID: 0,
		Title:    "Marquee 1",
		Body:     "Welcome to OpenWyd",
		Category: "marquee",
		Priority: 10,
		StartsAt: now.Add(-10 * time.Minute),
		EndsAt:   now.Add(1 * time.Hour),
		Active:   true,
	}, "gm_ops")
	if err != nil {
		t.Fatalf("CreateAnnouncement marquee: %v", err)
	}
	_, err = svc.CreateAnnouncement(ctx, store.LiveOpsAnnouncement{
		ServerID: 0,
		Title:    "Banner 1",
		Body:     "Banner only",
		Category: "banner",
		Priority: 5,
		StartsAt: now.Add(-10 * time.Minute),
		EndsAt:   now.Add(1 * time.Hour),
		Active:   true,
	}, "gm_ops")
	if err != nil {
		t.Fatalf("CreateAnnouncement banner: %v", err)
	}

	rc, err := svc.GetRuntimeConfig(ctx)
	if err != nil {
		t.Fatalf("GetRuntimeConfig: %v", err)
	}
	if rc.ExpMultiplier != 3.5 {
		t.Fatalf("ExpMultiplier = %v, want 3.5 (max, not product 7.0)", rc.ExpMultiplier)
	}
	if rc.DropMultiplier != 5.0 {
		t.Fatalf("DropMultiplier = %v, want 5.0 (clamped)", rc.DropMultiplier)
	}
	if len(rc.MarqueeAnnouncements) != 1 || rc.MarqueeAnnouncements[0].Title != "Marquee 1" {
		t.Fatalf("expected only marquee announcement, got %+v", rc.MarqueeAnnouncements)
	}
	if rc.ConfigVersion != cc.Version() {
		t.Fatalf("ConfigVersion = %d, want %d", rc.ConfigVersion, cc.Version())
	}
}

func TestMailAccountScopeSingleClaimAndCutoff(t *testing.T) {
	ctx := context.Background()
	f := newFakeStore()
	cc, err := liveops.NewConfigCenter(f)
	if err != nil {
		t.Fatalf("NewConfigCenter: %v", err)
	}
	svc := liveops.NewService(f, cc)

	now := time.Now().UTC()
	f.characters[10] = fakeCharacter{id: 10, accountID: 100, serverID: 0, name: "CharA", createdAt: now.Add(-2 * time.Hour)}
	f.characters[11] = fakeCharacter{id: 11, accountID: 100, serverID: 0, name: "CharB", createdAt: now.Add(-1 * time.Hour)}
	f.characters[12] = fakeCharacter{id: 12, accountID: 100, serverID: 0, name: "NewAlt", createdAt: now.Add(10 * time.Minute)}

	accID := int64(100)
	mailStarts := now.Add(-5 * time.Minute)
	mail, err := svc.SendMail(ctx, liveops.SendMailRequest{
		IdempotencyKey:  "acct-comp-1",
		ServerID:        0,
		Scope:           "account",
		TargetAccountID: &accID,
		Title:           "Account Compensation",
		Body:            "Claim once per account",
		Attachments:     store.MailAttachment{Gold: 5000},
		StartsAt:        mailStarts,
		ExpiresAt:       now.Add(24 * time.Hour),
	}, "gm_ops")
	if err != nil {
		t.Fatalf("SendMail account scope: %v", err)
	}
	if mail.EligibleCreatedBefore == nil {
		t.Fatalf("expected EligibleCreatedBefore default cutoff when AllowNewCharacters=false")
	}

	// NewAlt created after starts_at is rejected with ErrMailIneligible.
	if _, err := svc.ClaimMail(ctx, 12, mail.ID, 1); !errors.Is(err, store.ErrMailIneligible) {
		t.Fatalf("expected ErrMailIneligible for NewAlt created after starts_at, got %v", err)
	}

	// CharA claims successfully.
	res, err := svc.ClaimMail(ctx, 10, mail.ID, 1)
	if err != nil {
		t.Fatalf("ClaimMail CharA: %v", err)
	}
	if res.Attachment.Gold != 5000 {
		t.Fatalf("unexpected claim attachment: %+v", res.Attachment)
	}

	// CharB on the same account must be rejected with ErrMailAlreadyClaimed.
	if _, err := svc.ClaimMail(ctx, 11, mail.ID, 1); !errors.Is(err, store.ErrMailAlreadyClaimed) {
		t.Fatalf("expected ErrMailAlreadyClaimed for CharB on same account, got %v", err)
	}

	// Mail with AllowNewCharacters: true allows NewAlt to claim.
	newbieMail, err := svc.SendMail(ctx, liveops.SendMailRequest{
		IdempotencyKey:     "global-newbie-1",
		ServerID:           0,
		Scope:              "global",
		Title:              "Welcome Gift",
		Body:               "Open to new characters",
		Attachments:        store.MailAttachment{Exp: 1000},
		StartsAt:           mailStarts,
		ExpiresAt:          now.Add(24 * time.Hour),
		AllowNewCharacters: true,
	}, "gm_ops")
	if err != nil {
		t.Fatalf("SendMail AllowNewCharacters: %v", err)
	}
	if newbieMail.EligibleCreatedBefore != nil {
		t.Fatalf("expected nil EligibleCreatedBefore when AllowNewCharacters=true")
	}
	if _, err := svc.ClaimMail(ctx, 12, newbieMail.ID, 1); err != nil {
		t.Fatalf("expected NewAlt to claim AllowNewCharacters mail, got %v", err)
	}
}

func TestMailClaimInventoryFullPreservesUnclaimed(t *testing.T) {
	ctx := context.Background()
	f := newFakeStore()
	cc, err := liveops.NewConfigCenter(f)
	if err != nil {
		t.Fatalf("NewConfigCenter: %v", err)
	}
	svc := liveops.NewService(f, cc)

	now := time.Now().UTC()
	f.characters[20] = fakeCharacter{id: 20, accountID: 200, serverID: 0, name: "PackFull", createdAt: now.Add(-1 * time.Hour)}
	charID := int64(20)
	mail, err := svc.SendMail(ctx, liveops.SendMailRequest{
		IdempotencyKey:    "item-mail-1",
		ServerID:          0,
		Scope:             "character",
		TargetCharacterID: &charID,
		Title:             "Item Drop",
		Body:              "Needs 1 free slot",
		Attachments:       store.MailAttachment{Gold: 100, ItemID: 412, ItemQty: 2},
		StartsAt:          now.Add(-1 * time.Minute),
		ExpiresAt:         now.Add(24 * time.Hour),
	}, "gm_ops")
	if err != nil {
		t.Fatalf("SendMail item: %v", err)
	}

	// Claim with 0 free carry slots returns ErrInventoryFull.
	if _, err := svc.ClaimMail(ctx, 20, mail.ID, 0); !errors.Is(err, store.ErrInventoryFull) {
		t.Fatalf("expected ErrInventoryFull with freeCarrySlots=0, got %v", err)
	}

	// Mail remains unclaimed and succeeds on retry with freeCarrySlots=1.
	mails, _, err := svc.ListMails(ctx, 20)
	if err != nil || len(mails) != 1 || mails[0].Claimed {
		t.Fatalf("expected mail to remain unclaimed after ErrInventoryFull: mails=%+v err=%v", mails, err)
	}
	res, err := svc.ClaimMail(ctx, 20, mail.ID, 1)
	if err != nil {
		t.Fatalf("ClaimMail retry with freeCarrySlots=1: %v", err)
	}
	if res.Attachment.ItemID != 412 || res.Attachment.ItemQty != 2 {
		t.Fatalf("unexpected claimed attachment: %+v", res.Attachment)
	}
}

func TestSettlementsIdempotentAndGuildRelationGuard(t *testing.T) {
	ctx := context.Background()
	f := newFakeStore()
	cc, err := liveops.NewConfigCenter(f)
	if err != nil {
		t.Fatalf("NewConfigCenter: %v", err)
	}
	svc := liveops.NewService(f, cc)

	now := time.Now().UTC()
	f.characters[101] = fakeCharacter{id: 101, accountID: 1, serverID: 0, name: "Leader", classID: 0, level: 300, exp: 900000, guildID: 7, createdAt: now.Add(-24 * time.Hour)}
	f.characters[102] = fakeCharacter{id: 102, accountID: 2, serverID: 0, name: "Member1", classID: 1, level: 250, exp: 700000, guildID: 7, createdAt: now.Add(-24 * time.Hour)}
	f.characters[103] = fakeCharacter{id: 103, accountID: 3, serverID: 0, name: "Member2", classID: 2, level: 200, exp: 500000, guildID: 7, createdAt: now.Add(-24 * time.Hour)}
	f.guildLeaders[7] = 101

	// 1a. Siege settlement with PreviousOwnerGuildID == 0 skips UpsertGuildRelation.
	s1, err := svc.SettleGuildSiege(ctx, liveops.GuildSiegeSettlementRequest{
		SettlementKey:        "siege-w1",
		ServerID:             0,
		SeasonID:             1,
		WinnerGuildID:        7,
		PreviousOwnerGuildID: 0,
	}, "gm_siege")
	if err != nil {
		t.Fatalf("SettleGuildSiege w1: %v", err)
	}
	if len(f.guildRelations) != 0 {
		t.Fatalf("expected 0 guild_relations when PreviousOwnerGuildID==0, got %d", len(f.guildRelations))
	}
	// 3 members + 1 leader bonus = 4 reward mails with deterministic keys.
	if len(s1.RewardMailIDs) != 4 {
		t.Fatalf("expected 4 reward mail IDs (3 members + 1 leader), got %d", len(s1.RewardMailIDs))
	}
	for _, wantKey := range []string{
		"settle:siege-w1:char:101",
		"settle:siege-w1:char:102",
		"settle:siege-w1:char:103",
		"settle:siege-w1:leader:101",
	} {
		if _, ok := f.mailByKey[wantKey]; !ok {
			t.Fatalf("missing expected deterministic mail idempotency key %q", wantKey)
		}
	}

	// Duplicate settlement_key returns ErrSettlementAlreadyExists.
	if _, err := svc.SettleGuildSiege(ctx, liveops.GuildSiegeSettlementRequest{
		SettlementKey: "siege-w1",
		WinnerGuildID: 7,
	}, "gm_siege"); !errors.Is(err, store.ErrSettlementAlreadyExists) {
		t.Fatalf("expected ErrSettlementAlreadyExists on duplicate key, got %v", err)
	}

	// 1b. Siege settlement with PreviousOwnerGuildID == WinnerGuildID also skips UpsertGuildRelation.
	if _, err := svc.SettleGuildSiege(ctx, liveops.GuildSiegeSettlementRequest{
		SettlementKey:        "siege-w2",
		WinnerGuildID:        7,
		PreviousOwnerGuildID: 7,
	}, "gm_siege"); err != nil {
		t.Fatalf("SettleGuildSiege w2: %v", err)
	}
	if len(f.guildRelations) != 0 {
		t.Fatalf("expected 0 guild_relations when PreviousOwnerGuildID==WinnerGuildID, got %d", len(f.guildRelations))
	}

	// 1c. Siege settlement with distinct PreviousOwnerGuildID writes guild_relations('siege_owner').
	if _, err := svc.SettleGuildSiege(ctx, liveops.GuildSiegeSettlementRequest{
		SettlementKey:        "siege-w3",
		WinnerGuildID:        7,
		PreviousOwnerGuildID: 9,
	}, "gm_siege"); err != nil {
		t.Fatalf("SettleGuildSiege w3: %v", err)
	}
	if len(f.guildRelations) != 1 || f.guildRelations[0].GuildID != 7 || f.guildRelations[0].TargetGuildID != 9 || f.guildRelations[0].RelationType != "siege_owner" {
		t.Fatalf("unexpected guild_relations after distinct owner: %+v", f.guildRelations)
	}

	// 2. Royal Arena season settlement snapshots rankings('arena') and emits tiered mails idempotently.
	f.arenaStandings = []store.ArenaWinStanding{
		{CharacterID: 101, CharacterName: "Leader", ClassID: 0, Level: 300, Wins: 15, LastWinAt: now},
		{CharacterID: 102, CharacterName: "Member1", ClassID: 1, Level: 250, Wins: 10, LastWinAt: now},
	}
	arenaSettle, err := svc.SettleRoyalArenaSeason(ctx, liveops.ArenaSettlementRequest{
		SettlementKey: "arena-s1",
		ServerID:      0,
		SeasonID:      1,
		StartsAt:      now.Add(-7 * 24 * time.Hour),
		EndsAt:        now,
	}, "gm_arena")
	if err != nil {
		t.Fatalf("SettleRoyalArenaSeason: %v", err)
	}
	if len(arenaSettle.RewardMailIDs) != 2 {
		t.Fatalf("expected 2 arena reward mails, got %d", len(arenaSettle.RewardMailIDs))
	}
	if len(f.rankings["arena:0"]) != 2 {
		t.Fatalf("expected arena rankings snapshot of 2 rows, got %d", len(f.rankings["arena:0"]))
	}
	if _, err := svc.SettleRoyalArenaSeason(ctx, liveops.ArenaSettlementRequest{
		SettlementKey: "arena-s1",
		ServerID:      0,
		SeasonID:      1,
		StartsAt:      now.Add(-7 * 24 * time.Hour),
		EndsAt:        now,
	}, "gm_arena"); !errors.Is(err, store.ErrSettlementAlreadyExists) {
		t.Fatalf("expected ErrSettlementAlreadyExists on duplicate arena settlement, got %v", err)
	}

	// 3. Level ranking settlement snapshots rankings('level') and emits tiered mails idempotently.
	levelSettle, err := svc.SettleLevelRanking(ctx, liveops.LevelRankingSettlementRequest{
		SettlementKey: "level-s1",
		ServerID:      0,
		SeasonID:      1,
	}, "gm_level")
	if err != nil {
		t.Fatalf("SettleLevelRanking: %v", err)
	}
	if len(levelSettle.RewardMailIDs) != 3 {
		t.Fatalf("expected 3 level reward mails, got %d", len(levelSettle.RewardMailIDs))
	}
	if len(f.rankings["level:0"]) != 3 {
		t.Fatalf("expected level rankings snapshot of 3 rows, got %d", len(f.rankings["level:0"]))
	}
	if _, err := svc.SettleLevelRanking(ctx, liveops.LevelRankingSettlementRequest{
		SettlementKey: "level-s1",
		ServerID:      0,
		SeasonID:      1,
	}, "gm_level"); !errors.Is(err, store.ErrSettlementAlreadyExists) {
		t.Fatalf("expected ErrSettlementAlreadyExists on duplicate level settlement, got %v", err)
	}

	// Verify settlements listing & audit logs.
	settled, err := svc.ListSettlements(ctx, 20)
	if err != nil || len(settled) != 5 {
		t.Fatalf("expected 5 settlements listed, got %d err=%v", len(settled), err)
	}
	if len(f.auditLogs) < 5 {
		t.Fatalf("expected audit logs for all settlements, got %d", len(f.auditLogs))
	}
}

func TestPublicRankingsLevelFallbackAndGuild(t *testing.T) {
	ctx := context.Background()
	f := newFakeStore()
	cc, err := liveops.NewConfigCenter(f)
	if err != nil {
		t.Fatalf("NewConfigCenter: %v", err)
	}
	svc := liveops.NewService(f, cc)

	f.characters[1] = fakeCharacter{id: 1, accountID: 1, serverID: 0, name: "TopHero", classID: 0, level: 400, exp: 500000}
	f.guildStandings = []store.GuildStanding{{GuildID: 3, Name: "Knights", Fame: 1200, Level: 5, MemberCount: 18}}

	// Empty rankings('level') falls back live to ListTopCharactersByLevel.
	levelRows, err := svc.GetPublicRankings(ctx, "level", 10)
	if err != nil || len(levelRows) != 1 || levelRows[0].Name != "TopHero" {
		t.Fatalf("unexpected level fallback rankings: rows=%+v err=%v", levelRows, err)
	}

	// Guild rankings read ListGuildStandings.
	guildRows, err := svc.GetPublicRankings(ctx, "guild", 10)
	if err != nil || len(guildRows) != 1 || guildRows[0].Name != "Knights" || guildRows[0].Score != 1200 {
		t.Fatalf("unexpected guild rankings: rows=%+v err=%v", guildRows, err)
	}

	// Invalid category returns ErrInvalidArgument.
	if _, err := svc.GetPublicRankings(ctx, "invalid_cat", 10); !errors.Is(err, store.ErrInvalidArgument) {
		t.Fatalf("expected ErrInvalidArgument for invalid category, got %v", err)
	}

	// Audit log action sanity check on announcement delete.
	ann, err := svc.CreateAnnouncement(ctx, store.LiveOpsAnnouncement{
		Title:    "Temp",
		Body:     "Body",
		Category: "banner",
		StartsAt: time.Now().UTC().Add(-time.Minute),
		EndsAt:   time.Now().UTC().Add(time.Hour),
		Active:   true,
	}, "gm_ops")
	if err != nil {
		t.Fatalf("CreateAnnouncement: %v", err)
	}
	verBefore := cc.Version()
	if err := svc.DeleteAnnouncement(ctx, ann.ID, "gm_ops"); err != nil {
		t.Fatalf("DeleteAnnouncement: %v", err)
	}
	if cc.Version() <= verBefore {
		t.Fatalf("expected DeleteAnnouncement to bump ConfigCenter version")
	}
	lastAudit := f.auditLogs[len(f.auditLogs)-1]
	if !strings.Contains(lastAudit.Action, "announcement") {
		t.Fatalf("expected announcement audit action, got %q", lastAudit.Action)
	}
}

func TestConfigCenterConcurrentUpdateQuestCatalogConsistency(t *testing.T) {
	ctx := context.Background()
	f := newFakeStore()
	f.afterUpsertConfig = func(version int64) {
		if version%2 == 1 {
			time.Sleep(5 * time.Millisecond)
		}
	}
	cc, err := liveops.NewConfigCenter(f)
	if err != nil {
		t.Fatalf("NewConfigCenter: %v", err)
	}

	const workers = 12
	start := make(chan struct{})
	errCh := make(chan error, workers)
	var wg sync.WaitGroup

	// Concurrent lock-free readers.
	stopReaders := make(chan struct{})
	var readerWG sync.WaitGroup
	for r := 0; r < 4; r++ {
		readerWG.Add(1)
		go func() {
			defer readerWG.Done()
			for {
				select {
				case <-stopReaders:
					return
				default:
					cat := cc.QuestCatalog()
					if cat == nil || len(cat.Quests) == 0 {
						return
					}
					_ = cc.Version()
				}
			}
		}()
	}

	for i := 0; i < workers; i++ {
		id := 2001 + i
		payload := []byte(fmt.Sprintf(`{
			"quests": [
				{
					"id": %d,
					"titleZh": "并发热更新任务-%d",
					"objectiveType": "talk_npc",
					"targetCount": 1,
					"targetX": 2100,
					"targetY": 2100,
					"warpAllowed": false,
					"rewardExp": 100,
					"rewardGold": 200,
					"nextQuestId": 0
				}
			]
		}`, id, id))
		wg.Add(1)
		go func(raw []byte, actor string) {
			defer wg.Done()
			<-start
			_, _, err := cc.UpdateQuestCatalog(ctx, raw, actor)
			if err != nil {
				errCh <- err
			}
		}(payload, fmt.Sprintf("gm_%d", i))
	}

	close(start)
	wg.Wait()
	close(stopReaders)
	readerWG.Wait()
	close(errCh)

	for err := range errCh {
		t.Fatalf("concurrent UpdateQuestCatalog failed: %v", err)
	}

	persisted, err := f.GetLiveOpsConfig(ctx, liveops.QuestConfigKey)
	if err != nil {
		t.Fatalf("GetLiveOpsConfig: %v", err)
	}
	persistedCat, err := store.LoadQuestCatalog(persisted.PayloadJSON)
	if err != nil {
		t.Fatalf("LoadQuestCatalog persisted: %v", err)
	}
	inMemCat := cc.QuestCatalog()
	if inMemCat == nil || inMemCat.FirstQuestID != persistedCat.FirstQuestID {
		t.Fatalf("in-memory catalog FirstQuestID=%v does not match last persisted FirstQuestID=%d", inMemCat, persistedCat.FirstQuestID)
	}
}

func TestSettleGuildSiegeConcurrentDuplicateSingleWinner(t *testing.T) {
	ctx := context.Background()
	f := newFakeStore()
	cc, err := liveops.NewConfigCenter(f)
	if err != nil {
		t.Fatalf("NewConfigCenter: %v", err)
	}
	svc := liveops.NewService(f, cc)

	now := time.Now().UTC()
	f.characters[101] = fakeCharacter{id: 101, accountID: 1, serverID: 0, name: "Leader", classID: 0, level: 300, exp: 900000, guildID: 7, createdAt: now.Add(-24 * time.Hour)}
	f.characters[102] = fakeCharacter{id: 102, accountID: 2, serverID: 0, name: "Member1", classID: 1, level: 250, exp: 700000, guildID: 7, createdAt: now.Add(-24 * time.Hour)}
	f.characters[103] = fakeCharacter{id: 103, accountID: 3, serverID: 0, name: "Member2", classID: 2, level: 200, exp: 500000, guildID: 7, createdAt: now.Add(-24 * time.Hour)}
	f.guildLeaders[7] = 101

	const workers = 8
	start := make(chan struct{})
	type result struct {
		rec *store.LiveOpsSettlement
		err error
	}
	results := make(chan result, workers)
	var wg sync.WaitGroup

	for i := 0; i < workers; i++ {
		wg.Add(1)
		go func(idx int) {
			defer wg.Done()
			<-start
			rec, err := svc.SettleGuildSiege(ctx, liveops.GuildSiegeSettlementRequest{
				SettlementKey:        "siege-concurrent-1",
				ServerID:             0,
				SeasonID:             1,
				WinnerGuildID:        7,
				PreviousOwnerGuildID: 9,
			}, fmt.Sprintf("gm_%d", idx))
			results <- result{rec: rec, err: err}
		}(i)
	}

	close(start)
	wg.Wait()
	close(results)

	var winners []*store.LiveOpsSettlement
	var dupErrors int
	for res := range results {
		if res.err == nil {
			winners = append(winners, res.rec)
		} else if errors.Is(res.err, store.ErrSettlementAlreadyExists) {
			dupErrors++
		} else {
			t.Fatalf("unexpected error from concurrent SettleGuildSiege: %v", res.err)
		}
	}

	if len(winners) != 1 {
		t.Fatalf("expected exactly 1 winning settlement, got %d", len(winners))
	}
	if dupErrors != workers-1 {
		t.Fatalf("expected %d ErrSettlementAlreadyExists errors, got %d", workers-1, dupErrors)
	}
	if len(winners[0].RewardMailIDs) != 4 {
		t.Fatalf("expected complete RewardMailIDs of 4 (3 members + 1 leader bonus), got %d", len(winners[0].RewardMailIDs))
	}
	if len(f.mails) != 4 {
		t.Fatalf("expected 4 total mails (zero duplicates), got %d", len(f.mails))
	}
	if len(f.settlements) != 1 {
		t.Fatalf("expected 1 settlement record, got %d", len(f.settlements))
	}
	if len(f.guildRelations) != 1 {
		t.Fatalf("expected 1 guild_relations update, got %d", len(f.guildRelations))
	}
}

func TestSettleGuildSiegeRelationErrorFailsFastWithoutOrphanMails(t *testing.T) {
	ctx := context.Background()
	f := newFakeStore()
	cc, err := liveops.NewConfigCenter(f)
	if err != nil {
		t.Fatalf("NewConfigCenter: %v", err)
	}
	svc := liveops.NewService(f, cc)

	now := time.Now().UTC()
	f.characters[101] = fakeCharacter{id: 101, accountID: 1, serverID: 0, name: "Leader", classID: 0, level: 300, exp: 900000, guildID: 7, createdAt: now.Add(-24 * time.Hour)}
	f.characters[102] = fakeCharacter{id: 102, accountID: 2, serverID: 0, name: "Member1", classID: 1, level: 250, exp: 700000, guildID: 7, createdAt: now.Add(-24 * time.Hour)}
	f.guildLeaders[7] = 101
	relationErr := errors.New("foreign key violation: previous_owner_guild_id not found")
	f.upsertGuildRelationErr = relationErr

	rec, err := svc.SettleGuildSiege(ctx, liveops.GuildSiegeSettlementRequest{
		SettlementKey:        "siege-bad-prev-owner",
		ServerID:             0,
		SeasonID:             1,
		WinnerGuildID:        7,
		PreviousOwnerGuildID: 999,
	}, "gm_siege")
	if !errors.Is(err, relationErr) {
		t.Fatalf("expected relation error %v, got %v", relationErr, err)
	}
	if rec != nil {
		t.Fatalf("expected nil settlement on error, got %+v", rec)
	}
	if len(f.mails) != 0 {
		t.Fatalf("expected 0 orphan reward mails, got %d", len(f.mails))
	}
	if len(f.settlements) != 0 {
		t.Fatalf("expected 0 settlement records, got %d", len(f.settlements))
	}
	if len(f.auditLogs) != 0 {
		t.Fatalf("expected 0 audit logs on failed settlement, got %d", len(f.auditLogs))
	}
}
