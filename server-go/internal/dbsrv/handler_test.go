package dbsrv_test

import (
	"context"
	"fmt"
	"net"
	"sort"
	"strings"
	"sync"
	"testing"
	"time"

	"openwyd/server-go/internal/dbsrv"
	"openwyd/server-go/internal/protocol"
	"openwyd/server-go/internal/savefmt"
	"openwyd/server-go/internal/store"
)

type memCharSlotKey struct {
	accountKey string
	slot       int16
}

// memStore is an in-memory implementation of dbsrv.Store for fast deterministic unit tests.
type memStore struct {
	mu             sync.Mutex
	accounts       map[string]*savefmt.AccountFile
	accountIDs     map[string]int64
	charIDs        map[memCharSlotKey]int64
	passwords      map[string]string
	locks          map[string]int
	charOwners     map[string]string // lower(charName) -> lower(accountName)
	guilds         map[uint16]savefmt.GuildInfoEntry
	guildRelations []store.GuildRelation
	rankings       map[string]store.RankingEntry
	skillPresets   map[int64][]store.SkillPreset
	enhanceKeys       map[string]bool
	enhanceRecords    []store.EnhanceTransferRecord
	seasonProgress    map[string]store.SeasonProgress
	kefraState        store.KefraState
	royalArenaKeys    map[string]bool
	royalArenaResults []store.RoyalArenaResult
	seasonConfigs     map[int32]store.SeasonConfig
	itemAuditLogs     []store.ItemAuditLog
	adminAuditLogs    []store.AdminAuditLog
	questProgress     map[int64]map[int32]*store.CharacterQuestProgress
	funnelEvents      []store.FunnelEvent
	nextID            int64
}

func newMemStore() *memStore {
	return &memStore{
		accounts:       make(map[string]*savefmt.AccountFile),
		accountIDs:     make(map[string]int64),
		charIDs:        make(map[memCharSlotKey]int64),
		passwords:      make(map[string]string),
		locks:          make(map[string]int),
		charOwners:     make(map[string]string),
		guilds:         make(map[uint16]savefmt.GuildInfoEntry),
		rankings:       make(map[string]store.RankingEntry),
		skillPresets:   make(map[int64][]store.SkillPreset),
		enhanceKeys:    make(map[string]bool),
		seasonProgress: make(map[string]store.SeasonProgress),
		royalArenaKeys: make(map[string]bool),
		seasonConfigs:  make(map[int32]store.SeasonConfig),
		questProgress:  make(map[int64]map[int32]*store.CharacterQuestProgress),
		nextID:         1,
	}
}

func (m *memStore) ensureAccountIDLocked(key string) int64 {
	if id, ok := m.accountIDs[key]; ok && id > 0 {
		return id
	}
	id := m.nextID
	m.nextID++
	m.accountIDs[key] = id
	return id
}

func (m *memStore) ensureCharIDLocked(key string, slot int16) int64 {
	ck := memCharSlotKey{accountKey: key, slot: slot}
	if id, ok := m.charIDs[ck]; ok && id > 0 {
		return id
	}
	id := m.nextID
	m.nextID++
	m.charIDs[ck] = id
	return id
}

func (m *memStore) seedAccount(username, password string) {
	m.mu.Lock()
	defer m.mu.Unlock()
	key := strings.ToLower(username)
	acc := &savefmt.AccountFile{
		Info: protocol.AccountInfo{
			AccountName: strings.ToUpper(username),
			AccountPass: password,
		},
	}
	m.ensureAccountIDLocked(key)
	m.accounts[key] = acc
	m.passwords[key] = password
}

func (m *memStore) isLocked(username string) bool {
	m.mu.Lock()
	defer m.mu.Unlock()
	_, ok := m.locks[strings.ToLower(username)]
	return ok
}

func (m *memStore) GetAccountByUsername(_ context.Context, username string) (*store.AccountRecord, error) {
	m.mu.Lock()
	defer m.mu.Unlock()
	key := strings.ToLower(username)
	acc, ok := m.accounts[key]
	if !ok {
		return nil, store.ErrNotFound
	}
	pwHash := m.passwords[key]
	rec := &store.AccountRecord{
		ID:               m.ensureAccountIDLocked(key),
		Username:         acc.Info.AccountName,
		PasswordHash:     pwHash,
		PasswordIsLegacy: !store.IsArgon2idHash(pwHash),
		NumericTokenHash: acc.Info.NumericToken,
		Year:             acc.Info.Year,
		YearDay:          acc.Info.YearDay,
		StorageCoin:      int64(acc.Coin),
		DonateBalance:    acc.Donate,
		IsBlocked:        acc.IsBlocked,
	}
	if srvID, locked := m.locks[key]; locked {
		s := srvID
		rec.LockedByServerID = &s
	}
	return rec, nil
}

func (m *memStore) RegisterAccount(_ context.Context, username, password, numericPassword string) (int64, error) {
	username = strings.TrimSpace(username)
	if username == "" || password == "" {
		return 0, store.ErrInvalidArgument
	}
	pwHash, err := store.HashPasswordArgon2id(password)
	if err != nil {
		return 0, err
	}
	var numericHash string
	if numericPassword != "" {
		numericHash, err = store.HashPasswordArgon2id(numericPassword)
		if err != nil {
			return 0, err
		}
	}

	m.mu.Lock()
	defer m.mu.Unlock()
	key := strings.ToLower(username)
	if _, exists := m.accounts[key]; exists {
		return 0, store.ErrAccountExists
	}
	id := m.ensureAccountIDLocked(key)
	m.accounts[key] = &savefmt.AccountFile{
		Info: protocol.AccountInfo{
			AccountName:  username,
			NumericToken: numericHash,
		},
	}
	m.passwords[key] = pwHash
	return id, nil
}

func (m *memStore) ChangePassword(_ context.Context, username, oldPassword, newPassword, numericPassword string) error {
	username = strings.TrimSpace(username)
	if username == "" || oldPassword == "" || newPassword == "" {
		return store.ErrInvalidArgument
	}

	m.mu.Lock()
	defer m.mu.Unlock()
	key := strings.ToLower(username)
	acc, exists := m.accounts[key]
	if !exists {
		return store.ErrInvalidCredentials
	}
	stored := m.passwords[key]
	var matched bool
	if store.IsArgon2idHash(stored) {
		ok, err := store.VerifyPasswordArgon2id(stored, oldPassword)
		if err != nil {
			return err
		}
		matched = ok
	} else {
		matched = stored == oldPassword
	}
	if !matched {
		return store.ErrInvalidCredentials
	}

	newHash, err := store.HashPasswordArgon2id(newPassword)
	if err != nil {
		return err
	}
	m.passwords[key] = newHash
	acc.Info.AccountPass = ""
	if numericPassword != "" {
		numericHash, err := store.HashPasswordArgon2id(numericPassword)
		if err != nil {
			return err
		}
		acc.Info.NumericToken = numericHash
	}
	return nil
}

func (m *memStore) UpdateNumericTokenHash(_ context.Context, username, numericPassword string) (string, error) {
	username = strings.TrimSpace(username)
	if username == "" || numericPassword == "" {
		return "", store.ErrInvalidArgument
	}
	numericHash, err := store.HashPasswordArgon2id(numericPassword)
	if err != nil {
		return "", err
	}

	m.mu.Lock()
	defer m.mu.Unlock()
	key := strings.ToLower(username)
	acc, exists := m.accounts[key]
	if !exists {
		return "", store.ErrNotFound
	}
	acc.Info.NumericToken = numericHash
	return numericHash, nil
}

func (m *memStore) AcquireLoginLock(_ context.Context, username string, serverID int) (bool, error) {
	m.mu.Lock()
	defer m.mu.Unlock()
	key := strings.ToLower(username)
	if _, ok := m.accounts[key]; !ok {
		return false, store.ErrNotFound
	}
	if _, locked := m.locks[key]; locked {
		return false, nil
	}
	m.locks[key] = serverID
	return true, nil
}

func (m *memStore) ReleaseLoginLock(_ context.Context, username string) error {
	m.mu.Lock()
	defer m.mu.Unlock()
	key := strings.ToLower(username)
	if _, ok := m.accounts[key]; !ok {
		return store.ErrNotFound
	}
	delete(m.locks, key)
	return nil
}

func (m *memStore) VerifyAndUpgradePassword(_ context.Context, username, plain string) (bool, error) {
	m.mu.Lock()
	defer m.mu.Unlock()
	key := strings.ToLower(username)
	pw, ok := m.passwords[key]
	if !ok {
		return false, store.ErrNotFound
	}
	if store.IsArgon2idHash(pw) {
		return store.VerifyPasswordArgon2id(pw, plain)
	}
	return pw == plain, nil
}

func (m *memStore) SaveAccountSnapshot(_ context.Context, acc *savefmt.AccountFile) error {
	m.mu.Lock()
	defer m.mu.Unlock()
	raw, err := acc.MarshalBinary()
	if err != nil {
		return err
	}
	cloned, err := savefmt.ParseAccountFile(raw)
	if err != nil {
		return err
	}
	key := strings.ToLower(acc.Info.AccountName)
	// Rebuild character name ownership for this account.
	for cname, owner := range m.charOwners {
		if owner == key {
			delete(m.charOwners, cname)
		}
	}
	for i := 0; i < protocol.MobPerAccount; i++ {
		name := strings.TrimSpace(cloned.Char[i].MobName)
		if name == "" {
			delete(m.charIDs, memCharSlotKey{accountKey: key, slot: int16(i)})
			continue
		}
		lname := strings.ToLower(name)
		if owner, exists := m.charOwners[lname]; exists && owner != key {
			return store.ErrAlreadyExists
		}
		m.charOwners[lname] = key
		m.ensureCharIDLocked(key, int16(i))
	}
	m.ensureAccountIDLocked(key)
	// Mirror PostgreSQL SaveAccountSnapshot protection: never let a general gameplay
	// snapshot overwrite or downgrade an existing Argon2id numeric_token_hash or unban an account.
	if prev, ok := m.accounts[key]; ok {
		if prev.IsBlocked {
			cloned.IsBlocked = true
		}
		if store.IsArgon2idHash(prev.Info.NumericToken) {
			cloned.Info.NumericToken = prev.Info.NumericToken
		} else if store.IsArgon2idHash(acc.Info.NumericToken) {
			cloned.Info.NumericToken = acc.Info.NumericToken
		} else if acc.Info.NumericToken == "" {
			cloned.Info.NumericToken = prev.Info.NumericToken
		}
	} else if store.IsArgon2idHash(acc.Info.NumericToken) {
		cloned.Info.NumericToken = acc.Info.NumericToken
	}
	m.accounts[key] = cloned
	if _, exists := m.passwords[key]; !exists || acc.Info.AccountPass != "" {
		m.passwords[key] = acc.Info.AccountPass
	}
	return nil
}

func (m *memStore) LoadAccountSnapshot(_ context.Context, username string) (*savefmt.AccountFile, error) {
	m.mu.Lock()
	defer m.mu.Unlock()
	acc, ok := m.accounts[strings.ToLower(username)]
	if !ok {
		return nil, store.ErrNotFound
	}
	raw, err := acc.MarshalBinary()
	if err != nil {
		return nil, err
	}
	parsed, err := savefmt.ParseAccountFile(raw)
	if err != nil {
		return nil, err
	}
	if acc.Info.NumericToken != "" {
		parsed.Info.NumericToken = acc.Info.NumericToken
	}
	return parsed, nil
}

func (m *memStore) GetCharacterByName(_ context.Context, name string) (*store.CharacterRecord, error) {
	m.mu.Lock()
	defer m.mu.Unlock()
	if _, ok := m.charOwners[strings.ToLower(name)]; !ok {
		return nil, store.ErrNotFound
	}
	return &store.CharacterRecord{ID: 1, Name: name}, nil
}

func (m *memStore) SoftDeleteCharacter(_ context.Context, _ int64, _ int16) error {
	return nil
}

func (m *memStore) UpsertGuild(_ context.Context, entry savefmt.GuildInfoEntry, _ string) error {
	m.mu.Lock()
	defer m.mu.Unlock()
	m.guilds[entry.GuildID] = entry
	return nil
}

func (m *memStore) LoadGuildTable(_ context.Context) ([]savefmt.GuildInfoEntry, error) {
	m.mu.Lock()
	defer m.mu.Unlock()
	out := make([]savefmt.GuildInfoEntry, savefmt.GuildInfoTableCount)
	for i := range out {
		out[i].GuildID = uint16(i)
	}
	for id, g := range m.guilds {
		out[id] = g
	}
	return out, nil
}

func (m *memStore) UpsertGuildRelation(_ context.Context, guildID, targetGuildID uint16, relationType string, metadata map[string]any) error {
	m.mu.Lock()
	defer m.mu.Unlock()
	m.guildRelations = append(m.guildRelations, store.GuildRelation{
		GuildID:       guildID,
		TargetGuildID: targetGuildID,
		RelationType:  relationType,
		Metadata:      metadata,
	})
	return nil
}

func (m *memStore) UpsertRanking(_ context.Context, entry store.RankingEntry) error {
	m.mu.Lock()
	defer m.mu.Unlock()
	m.rankings[strings.ToLower(entry.CharacterName)] = entry
	return nil
}

func (m *memStore) UpsertSkillPreset(_ context.Context, charID int64, preset store.SkillPreset) error {
	m.mu.Lock()
	defer m.mu.Unlock()
	list := m.skillPresets[charID]
	if preset.IsActive {
		for i := range list {
			list[i].IsActive = false
		}
	}
	preset.CharacterID = charID
	found := false
	for i := range list {
		if list[i].PresetIndex == preset.PresetIndex {
			list[i] = preset
			found = true
			break
		}
	}
	if !found {
		preset.ID = m.nextID
		m.nextID++
		list = append(list, preset)
	}
	m.skillPresets[charID] = list
	return nil
}

func (m *memStore) ListSkillPresets(_ context.Context, charID int64) ([]store.SkillPreset, error) {
	m.mu.Lock()
	defer m.mu.Unlock()
	src := m.skillPresets[charID]
	out := make([]store.SkillPreset, len(src))
	copy(out, src)
	return out, nil
}

func (m *memStore) RecordEnhanceTransfer(_ context.Context, rec store.EnhanceTransferRecord) error {
	m.mu.Lock()
	defer m.mu.Unlock()
	if m.enhanceKeys[rec.IdempotencyKey] {
		return store.ErrDuplicateIdempotencyKey
	}
	m.enhanceKeys[rec.IdempotencyKey] = true
	rec.ID = m.nextID
	m.nextID++
	m.enhanceRecords = append(m.enhanceRecords, rec)
	auditID := m.nextID
	m.nextID++
	status := strings.TrimSpace(rec.Status)
	if status == "" {
		status = "completed"
	}
	m.itemAuditLogs = append(m.itemAuditLogs, store.ItemAuditLog{
		ID:             auditID,
		EventID:        fmt.Sprintf("evt-%d", auditID),
		IdempotencyKey: "enhance:" + rec.IdempotencyKey,
		ActorID:        rec.CharacterID,
		Action:         "enhance_transfer",
		FromSlot:       -1,
		ToSlot:         -1,
		ItemSnapshot: map[string]any{
			"enhance_transfer_id":  rec.ID,
			"character_id":         rec.CharacterID,
			"source_enhance_level": rec.SourceEnhanceLevel,
			"target_enhance_level": rec.TargetEnhanceLevel,
			"pity_counter":         rec.PityCounter,
			"transferred_attrs":    rec.TransferredAttrs,
			"status":               status,
		},
		CreatedAt: time.Now().UTC(),
	})
	return nil
}

func (m *memStore) ListEnhanceTransfers(_ context.Context, charID int64, limit int) ([]store.EnhanceTransferRecord, error) {
	m.mu.Lock()
	defer m.mu.Unlock()
	var out []store.EnhanceTransferRecord
	for _, r := range m.enhanceRecords {
		if r.CharacterID == charID {
			out = append(out, r)
			if limit > 0 && len(out) >= limit {
				break
			}
		}
	}
	return out, nil
}

func (m *memStore) UpsertSeasonProgress(_ context.Context, prog store.SeasonProgress) error {
	m.mu.Lock()
	defer m.mu.Unlock()
	key := fmt.Sprintf("%s:%d", prog.SeasonID, prog.AccountID)
	m.seasonProgress[key] = prog
	return nil
}

func (m *memStore) GetSeasonProgress(_ context.Context, seasonID string, accountID int64) (*store.SeasonProgress, error) {
	m.mu.Lock()
	defer m.mu.Unlock()
	key := fmt.Sprintf("%s:%d", seasonID, accountID)
	p, ok := m.seasonProgress[key]
	if !ok {
		return nil, store.ErrNotFound
	}
	cp := p
	return &cp, nil
}

func (m *memStore) ResolveSession(_ context.Context, username string, slot int16, seasonID string) (*store.ResolvedSession, error) {
	m.mu.Lock()
	defer m.mu.Unlock()
	username = strings.TrimSpace(username)
	if username == "" {
		return nil, fmt.Errorf("%w: empty username", store.ErrInvalidArgument)
	}
	if slot < 0 || slot >= protocol.MobPerAccount {
		return nil, fmt.Errorf("%w: slot %d out of range [0, 3]", store.ErrInvalidArgument, slot)
	}
	key := strings.ToLower(username)
	acc, ok := m.accounts[key]
	if !ok {
		return nil, store.ErrNotFound
	}
	if strings.TrimSpace(acc.Char[slot].MobName) == "" {
		return nil, store.ErrNotFound
	}
	accountID := m.ensureAccountIDLocked(key)
	charID := m.ensureCharIDLocked(key, slot)

	presets := append([]store.SkillPreset(nil), m.skillPresets[charID]...)
	sort.Slice(presets, func(i, j int) bool {
		return presets[i].PresetIndex < presets[j].PresetIndex
	})

	var pity int32
	for i := len(m.enhanceRecords) - 1; i >= 0; i-- {
		if m.enhanceRecords[i].CharacterID == charID && strings.HasPrefix(m.enhanceRecords[i].Status, "enhance_") {
			pity = m.enhanceRecords[i].PityCounter
			break
		}
	}

	var seasonProg *store.SeasonProgress
	if s := strings.TrimSpace(seasonID); s != "" {
		if p, exists := m.seasonProgress[fmt.Sprintf("%s:%d", s, accountID)]; exists {
			cp := p
			seasonProg = &cp
		}
	}

	return &store.ResolvedSession{
		AccountID:      accountID,
		CharacterID:    charID,
		Presets:        presets,
		PityCounter:    pity,
		SeasonProgress: seasonProg,
	}, nil
}

func (m *memStore) GetKefraState(_ context.Context) (*store.KefraState, error) {
	m.mu.Lock()
	defer m.mu.Unlock()
	cp := m.kefraState
	return &cp, nil
}

func (m *memStore) UpsertKefraState(_ context.Context, state store.KefraState) error {
	if state.KilledAtEpoch < 0 || state.ResetAtEpoch < 0 || state.BuffExpiresEpoch < 0 || state.KillerGuildID < 0 {
		return fmt.Errorf("%w: negative kefra field", store.ErrInvalidArgument)
	}
	m.mu.Lock()
	defer m.mu.Unlock()
	state.UpdatedAt = time.Now().UTC()
	m.kefraState = state
	return nil
}

func (m *memStore) RecordRoyalArenaResult(_ context.Context, rec store.RoyalArenaResult) (int64, error) {
	matchID := strings.TrimSpace(rec.MatchID)
	if matchID == "" {
		return 0, fmt.Errorf("%w: match_id is required", store.ErrInvalidArgument)
	}
	if rec.WinnerCharacterID < 0 || rec.ParticipantCount < 0 || rec.DurationSec < 0 {
		return 0, fmt.Errorf("%w: negative royal arena field", store.ErrInvalidArgument)
	}
	m.mu.Lock()
	defer m.mu.Unlock()
	if m.royalArenaKeys[matchID] {
		return 0, store.ErrDuplicateIdempotencyKey
	}
	m.royalArenaKeys[matchID] = true
	rec.ID = m.nextID
	m.nextID++
	rec.MatchID = matchID
	rec.CompletedAt = time.Now().UTC()
	m.royalArenaResults = append(m.royalArenaResults, rec)
	return rec.ID, nil
}

func (m *memStore) ListRoyalArenaResults(_ context.Context, limit int) ([]store.RoyalArenaResult, error) {
	if limit <= 0 {
		limit = 50
	}
	m.mu.Lock()
	defer m.mu.Unlock()
	var out []store.RoyalArenaResult
	for i := len(m.royalArenaResults) - 1; i >= 0; i-- {
		out = append(out, m.royalArenaResults[i])
		if len(out) >= limit {
			break
		}
	}
	return out, nil
}

func (m *memStore) GetActiveSeasonConfig(_ context.Context) (*store.SeasonConfig, error) {
	m.mu.Lock()
	defer m.mu.Unlock()
	var best *store.SeasonConfig
	for _, cfg := range m.seasonConfigs {
		if !cfg.Active {
			continue
		}
		if best == nil || cfg.SeasonID > best.SeasonID {
			cp := cfg
			best = &cp
		}
	}
	if best == nil {
		return nil, store.ErrNotFound
	}
	return best, nil
}

func (m *memStore) GetAdminSummaryCounts(_ context.Context) (store.AdminSummaryCounts, error) {
	m.mu.Lock()
	defer m.mu.Unlock()
	return store.AdminSummaryCounts{
		TotalAccounts:   int64(len(m.accounts)),
		TotalCharacters: int64(len(m.charOwners)),
	}, nil
}

func (m *memStore) SetAccountBlocked(_ context.Context, username string, blocked bool, reason, actor string) (*store.AccountRecord, error) {
	username = strings.TrimSpace(username)
	if username == "" {
		return nil, store.ErrInvalidArgument
	}
	actor = strings.TrimSpace(actor)
	if actor == "" {
		actor = "admin"
	}
	reason = strings.TrimSpace(reason)

	m.mu.Lock()
	defer m.mu.Unlock()
	key := strings.ToLower(username)
	acc, ok := m.accounts[key]
	if !ok {
		return nil, store.ErrNotFound
	}
	acc.IsBlocked = blocked
	accID := m.ensureAccountIDLocked(key)
	now := time.Now().UTC()

	action := "account_unban"
	if blocked {
		action = "account_ban"
	}
	auditID := m.nextID
	m.nextID++
	m.adminAuditLogs = append(m.adminAuditLogs, store.AdminAuditLog{
		ID:     auditID,
		Actor:  actor,
		Action: action,
		Target: acc.Info.AccountName,
		Reason: reason,
		Details: map[string]any{
			"account_id": accID,
			"is_blocked": blocked,
		},
		CreatedAt: now,
	})
	return &store.AccountRecord{
		ID:        accID,
		Username:  acc.Info.AccountName,
		IsBlocked: acc.IsBlocked,
		UpdatedAt: now,
	}, nil
}

func (m *memStore) ListItemAuditLogs(_ context.Context, characterID int64, limit int) ([]store.ItemAuditLog, error) {
	if characterID < 0 {
		return nil, store.ErrInvalidArgument
	}
	if limit <= 0 {
		limit = 50
	}
	if limit > 200 {
		limit = 200
	}
	m.mu.Lock()
	defer m.mu.Unlock()
	var out []store.ItemAuditLog
	for i := len(m.itemAuditLogs) - 1; i >= 0; i-- {
		entry := m.itemAuditLogs[i]
		if characterID > 0 {
			matches := entry.ActorID == characterID ||
				((entry.FromOwnerType == store.OwnerTypeEquip || entry.FromOwnerType == store.OwnerTypeCarry) && entry.FromOwnerID == characterID) ||
				((entry.ToOwnerType == store.OwnerTypeEquip || entry.ToOwnerType == store.OwnerTypeCarry) && entry.ToOwnerID == characterID)
			if !matches {
				continue
			}
		}
		out = append(out, entry)
		if len(out) >= limit {
			break
		}
	}
	return out, nil
}

func (m *memStore) ListAdminAuditLogs(_ context.Context, limit int) ([]store.AdminAuditLog, error) {
	if limit <= 0 {
		limit = 50
	}
	if limit > 200 {
		limit = 200
	}
	m.mu.Lock()
	defer m.mu.Unlock()
	var out []store.AdminAuditLog
	for i := len(m.adminAuditLogs) - 1; i >= 0; i-- {
		out = append(out, m.adminAuditLogs[i])
		if len(out) >= limit {
			break
		}
	}
	return out, nil
}

func (m *memStore) SetActiveSeasonConfig(_ context.Context, cfg store.SeasonConfig, actor, reason string) (*store.SeasonConfig, error) {
	if cfg.SeasonID <= 0 || strings.TrimSpace(cfg.Name) == "" {
		return nil, store.ErrInvalidArgument
	}
	actor = strings.TrimSpace(actor)
	if actor == "" {
		actor = "admin"
	}
	reason = strings.TrimSpace(reason)

	startsAt := cfg.StartsAt.UTC()
	if startsAt.IsZero() {
		startsAt = time.Now().UTC()
	}
	endsAt := cfg.EndsAt.UTC()
	if endsAt.IsZero() {
		endsAt = startsAt.Add(90 * 24 * time.Hour)
	}
	if !endsAt.After(startsAt) {
		return nil, store.ErrInvalidArgument
	}

	m.mu.Lock()
	defer m.mu.Unlock()
	for id, existing := range m.seasonConfigs {
		if existing.Active && id != cfg.SeasonID {
			existing.Active = false
			m.seasonConfigs[id] = existing
		}
	}
	cfgCopy := make(map[string]any, len(cfg.Config))
	for k, v := range cfg.Config {
		cfgCopy[k] = v
	}
	now := time.Now().UTC()
	saved := store.SeasonConfig{
		SeasonID:  cfg.SeasonID,
		Name:      strings.TrimSpace(cfg.Name),
		StartsAt:  startsAt,
		EndsAt:    endsAt,
		Active:    true,
		Config:    cfgCopy,
		UpdatedAt: now,
	}
	m.seasonConfigs[saved.SeasonID] = saved

	auditID := m.nextID
	m.nextID++
	m.adminAuditLogs = append(m.adminAuditLogs, store.AdminAuditLog{
		ID:     auditID,
		Actor:  actor,
		Action: "season_activate",
		Target: fmt.Sprintf("%d", saved.SeasonID),
		Reason: reason,
		Details: map[string]any{
			"season_id":   saved.SeasonID,
			"name":        saved.Name,
			"starts_at":   saved.StartsAt.Format(time.RFC3339),
			"ends_at":     saved.EndsAt.Format(time.RFC3339),
			"config_json": cfgCopy,
		},
		CreatedAt: now,
	})
	return &saved, nil
}

func (m *memStore) ensureQuestStateLocked(catalog *store.QuestCatalog, characterID int64) (*store.QuestStateView, int) {
	if m.questProgress == nil {
		m.questProgress = make(map[int64]map[int32]*store.CharacterQuestProgress)
	}
	charMap, ok := m.questProgress[characterID]
	if !ok || len(charMap) == 0 {
		charMap = make(map[int32]*store.CharacterQuestProgress)
		first := catalog.ByID[catalog.FirstQuestID]
		charMap[first.ID] = &store.CharacterQuestProgress{
			CharacterID:   characterID,
			QuestID:       first.ID,
			Status:        store.QuestStatusInProgress,
			ProgressCount: 0,
			UpdatedAt:     time.Now().UTC(),
		}
		m.questProgress[characterID] = charMap
	}
	completed := 0
	var active *store.CharacterQuestProgress
	for _, q := range catalog.Quests {
		p, exists := charMap[q.ID]
		if !exists {
			continue
		}
		if p.Status == store.QuestStatusClaimed {
			completed++
		} else if active == nil {
			cp := *p
			active = &cp
		}
	}
	if active == nil {
		return nil, completed
	}
	return store.BuildQuestStateView(catalog.ByID[active.QuestID], *active), completed
}

func (m *memStore) GetActiveQuestState(_ context.Context, catalog *store.QuestCatalog, characterID int64) (*store.QuestStateView, int, error) {
	m.mu.Lock()
	defer m.mu.Unlock()
	active, completed := m.ensureQuestStateLocked(catalog, characterID)
	return active, completed, nil
}

func (m *memStore) ApplyQuestEvent(_ context.Context, catalog *store.QuestCatalog, characterID int64, eventType string, delta, absoluteValue int32) (*store.QuestStateView, int, bool, error) {
	m.mu.Lock()
	defer m.mu.Unlock()
	active, completed := m.ensureQuestStateLocked(catalog, characterID)
	if active == nil || active.Status != store.QuestStatusInProgress {
		return active, completed, false, nil
	}
	if !store.EventMatchesObjective(eventType, active.ObjectiveType) {
		return active, completed, false, nil
	}
	row := m.questProgress[characterID][active.QuestID]
	next := row.ProgressCount
	if active.ObjectiveType == "reach_level" {
		if absoluteValue > next {
			next = absoluteValue
		}
	} else {
		inc := delta
		if inc <= 0 {
			inc = 1
		}
		next += inc
	}
	if next > active.TargetCount {
		next = active.TargetCount
	}
	nextStatus := store.QuestStatusInProgress
	if next >= active.TargetCount {
		nextStatus = store.QuestStatusCompleted
	}
	if next == row.ProgressCount && nextStatus == row.Status {
		return active, completed, false, nil
	}
	row.ProgressCount = next
	row.Status = nextStatus
	row.UpdatedAt = time.Now().UTC()
	return store.BuildQuestStateView(catalog.ByID[row.QuestID], *row), completed, true, nil
}

func (m *memStore) ClaimQuestReward(_ context.Context, catalog *store.QuestCatalog, characterID int64, questID int32) (*store.QuestClaimResult, error) {
	def, ok := catalog.ByID[questID]
	if !ok {
		return nil, store.ErrNotFound
	}
	m.mu.Lock()
	defer m.mu.Unlock()
	m.ensureQuestStateLocked(catalog, characterID)
	row, exists := m.questProgress[characterID][questID]
	if !exists {
		return nil, store.ErrQuestNotActive
	}
	if row.Status == store.QuestStatusClaimed {
		return nil, store.ErrQuestAlreadyClaimed
	}
	if row.Status != store.QuestStatusCompleted {
		return nil, store.ErrQuestNotCompleted
	}
	now := time.Now().UTC()
	row.Status = store.QuestStatusClaimed
	row.ClaimedAt = &now
	row.UpdatedAt = now

	var nextView *store.QuestStateView
	if def.NextQuestID > 0 {
		if nextDef, ok := catalog.ByID[def.NextQuestID]; ok {
			nextRow := &store.CharacterQuestProgress{
				CharacterID:   characterID,
				QuestID:       nextDef.ID,
				Status:        store.QuestStatusInProgress,
				ProgressCount: 0,
				UpdatedAt:     now,
			}
			m.questProgress[characterID][nextDef.ID] = nextRow
			nextView = store.BuildQuestStateView(nextDef, *nextRow)
		}
	}
	cid := characterID
	m.funnelEvents = append(m.funnelEvents, store.FunnelEvent{
		CharacterID: &cid,
		EventName:   "quest_claimed",
		Payload:     map[string]any{"quest_id": def.ID},
	})
	return &store.QuestClaimResult{
		QuestID:       def.ID,
		RewardExp:     def.RewardExp,
		RewardGold:    def.RewardGold,
		RewardItemID:  def.RewardItemID,
		RewardItemQty: def.RewardItemQty,
		NextQuest:     nextView,
	}, nil
}

func (m *memStore) ValidateQuestWarp(_ context.Context, catalog *store.QuestCatalog, characterID int64, questID int32) (int32, int32, error) {
	m.mu.Lock()
	defer m.mu.Unlock()
	active, _ := m.ensureQuestStateLocked(catalog, characterID)
	if active == nil || active.QuestID != questID || !active.WarpAllowed {
		return 0, 0, store.ErrQuestWarpForbidden
	}
	return active.TargetX, active.TargetY, nil
}

func (m *memStore) RecordFunnelEvent(_ context.Context, ev store.FunnelEvent) error {
	m.mu.Lock()
	defer m.mu.Unlock()
	m.funnelEvents = append(m.funnelEvents, ev)
	return nil
}

func startTestDBServer(t *testing.T, st dbsrv.Store, cfg dbsrv.Config) (string, *dbsrv.Server) {
	t.Helper()
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatalf("net.Listen: %v", err)
	}
	srv := dbsrv.NewServer(st, cfg)
	go func() {
		_ = srv.Serve(ln)
	}()
	t.Cleanup(func() {
		_ = srv.Close()
		_ = ln.Close()
	})
	return ln.Addr().String(), srv
}

func sendCPSockPacket(t *testing.T, conn net.Conn, raw []byte, keyIdx byte) {
	t.Helper()
	frame, err := protocol.EncodeFrame(raw, keyIdx)
	if err != nil {
		t.Fatalf("EncodeFrame: %v", err)
	}
	if _, err := conn.Write(frame); err != nil {
		t.Fatalf("conn.Write: %v", err)
	}
}

func readPacketOfType(t *testing.T, conn net.Conn, sr *protocol.StreamReader, wantType uint16) []byte {
	t.Helper()
	_ = conn.SetReadDeadline(time.Now().Add(3 * time.Second))
	for i := 0; i < 10; i++ {
		raw, err := sr.ReadPacket(conn)
		if err != nil {
			t.Fatalf("ReadPacket (waiting for 0x%04x): %v", wantType, err)
		}
		hdr, err := protocol.DecodeHeader(raw)
		if err != nil {
			t.Fatalf("DecodeHeader: %v", err)
		}
		if hdr.Type == wantType {
			return raw
		}
	}
	t.Fatalf("did not receive opcode 0x%04x", wantType)
	return nil
}

func TestLoginCreateCharSaveQuitFlowOverCPSock(t *testing.T) {
	st := newMemStore()
	st.seedAccount("ADMIN", "admin")

	addr, _ := startTestDBServer(t, st, dbsrv.Config{})

	conn, err := net.DialTimeout("tcp", addr, 2*time.Second)
	if err != nil {
		t.Fatalf("net.Dial: %v", err)
	}
	defer conn.Close()

	// 1. Handshake: send INITCODE and receive initial _MSG_DBSetIndex from dbsrv.
	if err := protocol.WriteInitCode(conn); err != nil {
		t.Fatalf("WriteInitCode: %v", err)
	}
	sr := protocol.NewInitializedStreamReader()
	setIdxRaw := readPacketOfType(t, conn, sr, protocol.OpDBSetIndex)
	setIdx, err := protocol.DecodeStandardParm3(setIdxRaw)
	if err != nil {
		t.Fatalf("DecodeStandardParm3: %v", err)
	}
	if setIdx.Parm2 <= 0 {
		t.Fatalf("expected positive Sapphire parm, got %+v", setIdx)
	}

	const clientID uint16 = 7

	// 2. Account login.
	loginRaw, err := protocol.EncodeAccountLogin(protocol.AccountLoginPacket{
		Header:          protocol.Header{Type: protocol.OpDBAccountLogin, ID: clientID},
		AccountName:     "ADMIN",
		AccountPassword: "admin",
	})
	if err != nil {
		t.Fatalf("EncodeAccountLogin: %v", err)
	}
	sendCPSockPacket(t, conn, loginRaw, 0x2A)

	cnfLoginRaw := readPacketOfType(t, conn, sr, protocol.OpDBCNFAccountLogin)
	cnfLogin, err := protocol.DecodeDBCNFAccountLogin(cnfLoginRaw)
	if err != nil {
		t.Fatalf("DecodeDBCNFAccountLogin: %v", err)
	}
	if cnfLogin.AccountName != "ADMIN" || cnfLogin.Header.ID != clientID {
		t.Fatalf("unexpected DBCNFAccountLogin: account=%q id=%d", cnfLogin.AccountName, cnfLogin.Header.ID)
	}
	if !st.isLocked("ADMIN") {
		t.Fatalf("expected ADMIN account lock to be held after login")
	}

	// 3. Double-login rejection while locked.
	dupLoginRaw, _ := protocol.EncodeAccountLogin(protocol.AccountLoginPacket{
		Header:          protocol.Header{Type: protocol.OpDBAccountLogin, ID: clientID + 1},
		AccountName:     "ADMIN",
		AccountPassword: "admin",
		DBNeedSave:      0,
	})
	sendCPSockPacket(t, conn, dupLoginRaw, 0x2B)
	_ = readPacketOfType(t, conn, sr, protocol.OpDBAlreadyPlaying)

	// 4. Create character in slot 0.
	createRaw, err := protocol.EncodeDBCreateCharacter(protocol.DBCreateCharacterPacket{
		Header:   protocol.Header{Type: protocol.OpDBCreateCharacter, ID: clientID},
		Slot:     0,
		MobName:  "KnightOne",
		MobClass: 0,
	})
	if err != nil {
		t.Fatalf("EncodeDBCreateCharacter: %v", err)
	}
	sendCPSockPacket(t, conn, createRaw, 0x2C)

	cnfNewRaw := readPacketOfType(t, conn, sr, protocol.OpDBCNFNewCharacter)
	cnfNew, err := protocol.DecodeDBCNFSelChar(cnfNewRaw)
	if err != nil {
		t.Fatalf("DecodeDBCNFSelChar: %v", err)
	}
	if cnfNew.SelChar.MobName[0] != "KnightOne" {
		t.Fatalf("expected created char KnightOne in slot 0, got %q", cnfNew.SelChar.MobName[0])
	}

	// 4b. Create 5th class Warrior (MobClass=4) in slot 1, and reject invalid class 5.
	createWrRaw, err := protocol.EncodeDBCreateCharacter(protocol.DBCreateCharacterPacket{
		Header:   protocol.Header{Type: protocol.OpDBCreateCharacter, ID: clientID},
		Slot:     1,
		MobName:  "WarriorOne",
		MobClass: 4,
	})
	if err != nil {
		t.Fatalf("EncodeDBCreateCharacter(WR): %v", err)
	}
	sendCPSockPacket(t, conn, createWrRaw, 0x31)
	cnfWrRaw := readPacketOfType(t, conn, sr, protocol.OpDBCNFNewCharacter)
	cnfWr, err := protocol.DecodeDBCNFSelChar(cnfWrRaw)
	if err != nil {
		t.Fatalf("DecodeDBCNFSelChar(WR): %v", err)
	}
	if cnfWr.SelChar.MobName[1] != "WarriorOne" || cnfWr.SelChar.Score[1].MaxHp != 95 || cnfWr.SelChar.Score[1].Str != 10 || cnfWr.SelChar.Equip[1][0].Index != 45 {
		t.Fatalf("unexpected Warrior selchar: name=%q hp=%d str=%d face=%d", cnfWr.SelChar.MobName[1], cnfWr.SelChar.Score[1].MaxHp, cnfWr.SelChar.Score[1].Str, cnfWr.SelChar.Equip[1][0].Index)
	}
	badClassRaw, err := protocol.EncodeDBCreateCharacter(protocol.DBCreateCharacterPacket{
		Header:   protocol.Header{Type: protocol.OpDBCreateCharacter, ID: clientID},
		Slot:     2,
		MobName:  "BadClass",
		MobClass: 5,
	})
	if err != nil {
		t.Fatalf("EncodeDBCreateCharacter(invalid): %v", err)
	}
	sendCPSockPacket(t, conn, badClassRaw, 0x32)
	_ = readPacketOfType(t, conn, sr, protocol.OpDBNewCharacterFail)

	// 5. Select character (CharacterLogin).
	charLoginRaw, err := protocol.EncodeDBCharacterLogin(protocol.DBCharacterLoginPacket{
		Header: protocol.Header{Type: protocol.OpDBCharacterLogin, ID: clientID},
		Slot:   0,
	})
	if err != nil {
		t.Fatalf("EncodeDBCharacterLogin: %v", err)
	}
	sendCPSockPacket(t, conn, charLoginRaw, 0x2D)

	cnfCharRaw := readPacketOfType(t, conn, sr, protocol.OpDBCNFCharacterLogin)
	cnfChar, err := protocol.DecodeDBCNFCharacterLogin(cnfCharRaw)
	if err != nil {
		t.Fatalf("DecodeDBCNFCharacterLogin: %v", err)
	}
	if cnfChar.Header.Size != 1728 || cnfChar.Mob.MobName != "KnightOne" || cnfChar.Slot != 0 {
		t.Fatalf("unexpected DBCNFCharacterLogin: size=%d name=%q slot=%d", cnfChar.Header.Size, cnfChar.Mob.MobName, cnfChar.Slot)
	}

	// 6. SaveMob with updated Coin and Exp.
	updatedMob := cnfChar.Mob
	updatedMob.Coin = 77777
	updatedMob.Exp = 543210
	saveRaw, err := protocol.EncodeDBSaveMob(protocol.DBSaveMobPacket{
		Header:      protocol.Header{Type: protocol.OpDBSaveMob, ID: clientID},
		Slot:        0,
		Mob:         updatedMob,
		Coin:        88888,
		AccountName: "ADMIN",
	})
	if err != nil {
		t.Fatalf("EncodeDBSaveMob: %v", err)
	}
	sendCPSockPacket(t, conn, saveRaw, 0x2E)

	// 7. SavingQuit persists final state and releases login lock.
	updatedMob.Exp = 999999
	quitRaw, err := protocol.EncodeSavingQuit(protocol.SavingQuitPacket{
		Header:      protocol.Header{Type: protocol.OpSavingQuit, ID: clientID},
		Slot:        0,
		Mob:         updatedMob,
		Coin:        99999,
		AccountName: "ADMIN",
	})
	if err != nil {
		t.Fatalf("EncodeSavingQuit: %v", err)
	}
	sendCPSockPacket(t, conn, quitRaw, 0x2F)

	_ = readPacketOfType(t, conn, sr, protocol.OpDBCNFAccountLogOut)

	if st.isLocked("ADMIN") {
		t.Fatalf("expected ADMIN login lock to be released after SavingQuit")
	}
	saved, err := st.LoadAccountSnapshot(context.Background(), "ADMIN")
	if err != nil {
		t.Fatalf("LoadAccountSnapshot: %v", err)
	}
	if saved.Coin != 99999 || saved.Char[0].Exp != 999999 || saved.Char[0].Coin != 77777 {
		t.Fatalf("persisted snapshot mismatch: coin=%d charExp=%d charCoin=%d", saved.Coin, saved.Char[0].Exp, saved.Char[0].Coin)
	}
}

func TestPublicDemoModeAutoCreatesAccount(t *testing.T) {
	st := newMemStore()
	addr, _ := startTestDBServer(t, st, dbsrv.Config{PublicDemo: true})

	conn, err := net.DialTimeout("tcp", addr, 2*time.Second)
	if err != nil {
		t.Fatalf("net.Dial: %v", err)
	}
	defer conn.Close()

	if err := protocol.WriteInitCode(conn); err != nil {
		t.Fatalf("WriteInitCode: %v", err)
	}
	sr := protocol.NewInitializedStreamReader()
	_ = readPacketOfType(t, conn, sr, protocol.OpDBSetIndex)

	loginRaw, err := protocol.EncodeAccountLogin(protocol.AccountLoginPacket{
		Header:          protocol.Header{Type: protocol.OpDBAccountLogin, ID: 3},
		AccountName:     "DEMOABCD1234",
		AccountPassword: "demo123",
	})
	if err != nil {
		t.Fatalf("EncodeAccountLogin: %v", err)
	}
	sendCPSockPacket(t, conn, loginRaw, 0x11)

	cnfRaw := readPacketOfType(t, conn, sr, protocol.OpDBCNFAccountLogin)
	cnf, err := protocol.DecodeDBCNFAccountLogin(cnfRaw)
	if err != nil {
		t.Fatalf("DecodeDBCNFAccountLogin: %v", err)
	}
	if cnf.AccountName != "DEMOABCD1234" {
		t.Fatalf("expected auto-created account DEMOABCD1234, got %q", cnf.AccountName)
	}

	// Verify account was persisted to store.
	acc, err := st.GetAccountByUsername(context.Background(), "DEMOABCD1234")
	if err != nil {
		t.Fatalf("expected DEMOABCD1234 in store, got err=%v", err)
	}
	if acc.Username != "DEMOABCD1234" {
		t.Fatalf("unexpected stored username %q", acc.Username)
	}

	// Verify NoNeedSave releases lock cleanly.
	noSaveRaw := protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBNoNeedSave, ID: 3})
	sendCPSockPacket(t, conn, noSaveRaw, 0x12)

	// Wait briefly for server goroutine to process NoNeedSave.
	deadline := time.Now().Add(2 * time.Second)
	for time.Now().Before(deadline) && st.isLocked("DEMOABCD1234") {
		time.Sleep(10 * time.Millisecond)
	}
	if st.isLocked("DEMOABCD1234") {
		t.Fatalf("expected DEMOABCD1234 lock to be released after DBNoNeedSave")
	}
}

func TestAccountLoginClientIDReuseReleasesPreviousLock(t *testing.T) {
	st := newMemStore()
	st.seedAccount("ALICE", "pass1")
	st.seedAccount("BOB", "pass2")

	addr, _ := startTestDBServer(t, st, dbsrv.Config{})

	conn, err := net.DialTimeout("tcp", addr, 2*time.Second)
	if err != nil {
		t.Fatalf("net.Dial: %v", err)
	}
	defer conn.Close()

	if err := protocol.WriteInitCode(conn); err != nil {
		t.Fatalf("WriteInitCode: %v", err)
	}
	sr := protocol.NewInitializedStreamReader()
	_ = readPacketOfType(t, conn, sr, protocol.OpDBSetIndex)

	const reusedClientID uint16 = 12

	// Login ALICE on clientID=12.
	loginAlice, _ := protocol.EncodeAccountLogin(protocol.AccountLoginPacket{
		Header:          protocol.Header{Type: protocol.OpDBAccountLogin, ID: reusedClientID},
		AccountName:     "ALICE",
		AccountPassword: "pass1",
	})
	sendCPSockPacket(t, conn, loginAlice, 0x21)
	_ = readPacketOfType(t, conn, sr, protocol.OpDBCNFAccountLogin)
	if !st.isLocked("ALICE") {
		t.Fatalf("expected ALICE to be locked")
	}

	// Reuse clientID=12 to login BOB without sending DBNoNeedSave for ALICE.
	loginBob, _ := protocol.EncodeAccountLogin(protocol.AccountLoginPacket{
		Header:          protocol.Header{Type: protocol.OpDBAccountLogin, ID: reusedClientID},
		AccountName:     "BOB",
		AccountPassword: "pass2",
	})
	sendCPSockPacket(t, conn, loginBob, 0x22)
	cnfBobRaw := readPacketOfType(t, conn, sr, protocol.OpDBCNFAccountLogin)
	cnfBob, err := protocol.DecodeDBCNFAccountLogin(cnfBobRaw)
	if err != nil {
		t.Fatalf("DecodeDBCNFAccountLogin: %v", err)
	}
	if cnfBob.AccountName != "BOB" {
		t.Fatalf("expected BOB login confirmation, got %q", cnfBob.AccountName)
	}
	if st.isLocked("ALICE") {
		t.Fatalf("expected ALICE login lock to be released on clientID reuse")
	}
	if !st.isLocked("BOB") {
		t.Fatalf("expected BOB login lock to be held")
	}
}

func TestHandleDBCharacterLoginDefaultsZeroClassMasterToMortal(t *testing.T) {
	st := newMemStore()
	st.seedAccount("LEGACY", "pass")
	st.mu.Lock()
	st.accounts["legacy"].Char[0] = protocol.Mob{
		MobName: "LegacyWr",
		Class:   4,
		SPX:     2100,
		SPY:     2100,
	}
	st.accounts["legacy"].Char[0].Equip[0].Index = 45
	// Leave MobExtra[0] completely zeroed (simulating legacy pre-M0 DB row with class_master=0).
	st.mu.Unlock()

	addr, _ := startTestDBServer(t, st, dbsrv.Config{})

	conn, err := net.DialTimeout("tcp", addr, 2*time.Second)
	if err != nil {
		t.Fatalf("net.Dial: %v", err)
	}
	defer conn.Close()

	if err := protocol.WriteInitCode(conn); err != nil {
		t.Fatalf("WriteInitCode: %v", err)
	}
	sr := protocol.NewInitializedStreamReader()
	_ = readPacketOfType(t, conn, sr, protocol.OpDBSetIndex)

	const clientID uint16 = 21
	loginRaw, err := protocol.EncodeAccountLogin(protocol.AccountLoginPacket{
		Header:          protocol.Header{Type: protocol.OpDBAccountLogin, ID: clientID},
		AccountName:     "LEGACY",
		AccountPassword: "pass",
	})
	if err != nil {
		t.Fatalf("EncodeAccountLogin: %v", err)
	}
	sendCPSockPacket(t, conn, loginRaw, 0x41)
	_ = readPacketOfType(t, conn, sr, protocol.OpDBCNFAccountLogin)

	charLoginRaw, err := protocol.EncodeDBCharacterLogin(protocol.DBCharacterLoginPacket{
		Header: protocol.Header{Type: protocol.OpDBCharacterLogin, ID: clientID},
		Slot:   0,
	})
	if err != nil {
		t.Fatalf("EncodeDBCharacterLogin: %v", err)
	}
	sendCPSockPacket(t, conn, charLoginRaw, 0x42)

	cnfCharRaw := readPacketOfType(t, conn, sr, protocol.OpDBCNFCharacterLogin)
	cnfChar, err := protocol.DecodeDBCNFCharacterLogin(cnfCharRaw)
	if err != nil {
		t.Fatalf("DecodeDBCNFCharacterLogin: %v", err)
	}
	cm, _, _, ok := cnfChar.ParseExt2WydeExtra()
	if !ok || cm != 2 {
		t.Fatalf("expected WYDE trailer with ClassMaster=2 (MORTAL), got cm=%d ok=%v", cm, ok)
	}
}
