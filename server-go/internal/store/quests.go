package store

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"strings"
	"time"

	"github.com/jackc/pgx/v5"

	"openwyd/server-go/config"
)

const (
	QuestStatusInProgress = "in_progress"
	QuestStatusCompleted  = "completed"
	QuestStatusClaimed    = "claimed"
)

var (
	ErrQuestAlreadyClaimed = errors.New("quest already claimed")
	ErrQuestNotCompleted   = errors.New("quest not completed")
	ErrQuestWarpForbidden  = errors.New("quest warp forbidden")
	ErrQuestNotActive      = errors.New("quest not active")
)

// QuestDefinition is one entry in server-go/config/quests.json.
type QuestDefinition struct {
	ID            int32  `json:"id"`
	TitleZh       string `json:"titleZh"`
	ObjectiveType string `json:"objectiveType"`
	TargetCount   int32  `json:"targetCount"`
	TargetX       int32  `json:"targetX"`
	TargetY       int32  `json:"targetY"`
	WarpAllowed   bool   `json:"warpAllowed"`
	RewardExp     uint32 `json:"rewardExp"`
	RewardGold    uint32 `json:"rewardGold"`
	RewardItemID  uint16 `json:"rewardItemId"`
	RewardItemQty uint16 `json:"rewardItemQty"`
	NextQuestID   int32  `json:"nextQuestId"`
}

// QuestCatalog holds the validated WYD M main quest chain.
type QuestCatalog struct {
	Quests       []QuestDefinition
	ByID         map[int32]QuestDefinition
	FirstQuestID int32
}

// CharacterQuestProgress mirrors the character_quest_progress table.
type CharacterQuestProgress struct {
	CharacterID   int64
	QuestID       int32
	Status        string
	ProgressCount int32
	UpdatedAt     time.Time
	ClaimedAt     *time.Time
}

// QuestStateView merges persisted character progress with static catalog metadata.
type QuestStateView struct {
	CharacterID       int64  `json:"character_id"`
	QuestID           int32  `json:"quest_id"`
	TitleZh           string `json:"title_zh"`
	ObjectiveType     string `json:"objective_type"`
	ObjectiveTypeCode uint8  `json:"objective_type_code"`
	Status            string `json:"status"`
	StatusCode        uint8  `json:"status_code"`
	ProgressCount     int32  `json:"progress_count"`
	TargetCount       int32  `json:"target_count"`
	TargetX           int32  `json:"target_x"`
	TargetY           int32  `json:"target_y"`
	WarpAllowed       bool   `json:"warp_allowed"`
	RewardExp         uint32 `json:"reward_exp"`
	RewardGold        uint32 `json:"reward_gold"`
	RewardItemID      uint16 `json:"reward_item_id"`
	RewardItemQty     uint16 `json:"reward_item_qty"`
	NextQuestID       int32  `json:"next_quest_id"`
}

// QuestClaimResult is returned by ClaimQuestReward.
type QuestClaimResult struct {
	QuestID        int32           `json:"quest_id"`
	AlreadyClaimed bool            `json:"already_claimed"`
	RewardExp      uint32          `json:"reward_exp"`
	RewardGold     uint32          `json:"reward_gold"`
	RewardItemID   uint16          `json:"reward_item_id"`
	RewardItemQty  uint16          `json:"reward_item_qty"`
	NextQuest      *QuestStateView `json:"next_quest,omitempty"`
}

// FunnelEvent records a server-authoritative milestone in client_funnel_events.
type FunnelEvent struct {
	AccountID   *int64
	CharacterID *int64
	EventName   string
	Payload     map[string]any
}

var validObjectiveTypes = map[string]uint8{
	"talk_npc":        0,
	"kill_mob":        1,
	"learn_skill":     2,
	"enhance_item":    3,
	"enable_autohunt": 4,
	"reach_level":     5,
	"transfer_item":   6,
	"enter_activity":  7,
}

// ObjectiveTypeCode maps objectiveType string to the 0x4109 wire enum.
func ObjectiveTypeCode(objectiveType string) uint8 {
	if code, ok := validObjectiveTypes[strings.TrimSpace(objectiveType)]; ok {
		return code
	}
	return 0
}

// QuestStatusCode maps status string to the 0x4109 wire enum.
func QuestStatusCode(status string) uint8 {
	switch status {
	case QuestStatusInProgress:
		return 0
	case QuestStatusCompleted:
		return 1
	case QuestStatusClaimed:
		return 2
	default:
		return 3
	}
}

// EventMatchesObjective returns true iff a TMSrv event_type advances the given objectiveType.
func EventMatchesObjective(eventType, objectiveType string) bool {
	switch strings.TrimSpace(eventType) {
	case "npc_interact":
		return objectiveType == "talk_npc"
	case "mob_kill":
		return objectiveType == "kill_mob"
	case "skill_learn":
		return objectiveType == "learn_skill"
	case "item_enhance":
		return objectiveType == "enhance_item"
	case "autohunt_enable":
		return objectiveType == "enable_autohunt"
	case "level_up":
		return objectiveType == "reach_level"
	case "item_transfer":
		return objectiveType == "transfer_item"
	case "activity_enter":
		return objectiveType == "enter_activity"
	default:
		return false
	}
}

// BuildQuestStateView combines a catalog definition and character progress row.
func BuildQuestStateView(def QuestDefinition, prog CharacterQuestProgress) *QuestStateView {
	return &QuestStateView{
		CharacterID:       prog.CharacterID,
		QuestID:           def.ID,
		TitleZh:           def.TitleZh,
		ObjectiveType:     def.ObjectiveType,
		ObjectiveTypeCode: ObjectiveTypeCode(def.ObjectiveType),
		Status:            prog.Status,
		StatusCode:        QuestStatusCode(prog.Status),
		ProgressCount:     prog.ProgressCount,
		TargetCount:       def.TargetCount,
		TargetX:           def.TargetX,
		TargetY:           def.TargetY,
		WarpAllowed:       def.WarpAllowed,
		RewardExp:         def.RewardExp,
		RewardGold:        def.RewardGold,
		RewardItemID:      def.RewardItemID,
		RewardItemQty:     def.RewardItemQty,
		NextQuestID:       def.NextQuestID,
	}
}

// LoadQuestCatalog parses and validates a quests.json payload.
func LoadQuestCatalog(data []byte) (*QuestCatalog, error) {
	var raw struct {
		Quests []QuestDefinition `json:"quests"`
	}
	if err := json.Unmarshal(data, &raw); err != nil {
		return nil, fmt.Errorf("parse quests.json: %w", err)
	}
	if len(raw.Quests) == 0 {
		return nil, errors.New("quests.json contains no quests")
	}
	cat := &QuestCatalog{
		Quests: make([]QuestDefinition, 0, len(raw.Quests)),
		ByID:   make(map[int32]QuestDefinition, len(raw.Quests)),
	}
	for i, q := range raw.Quests {
		if q.ID <= 0 {
			return nil, fmt.Errorf("quest[%d]: id must be > 0", i)
		}
		if _, dup := cat.ByID[q.ID]; dup {
			return nil, fmt.Errorf("duplicate quest id %d", q.ID)
		}
		if strings.TrimSpace(q.TitleZh) == "" {
			return nil, fmt.Errorf("quest %d: titleZh is required", q.ID)
		}
		if _, ok := validObjectiveTypes[q.ObjectiveType]; !ok {
			return nil, fmt.Errorf("quest %d: invalid objectiveType %q", q.ID, q.ObjectiveType)
		}
		if q.TargetCount <= 0 {
			return nil, fmt.Errorf("quest %d: targetCount must be > 0", q.ID)
		}
		if i == 0 {
			cat.FirstQuestID = q.ID
		}
		cat.Quests = append(cat.Quests, q)
		cat.ByID[q.ID] = q
	}
	for _, q := range cat.Quests {
		if q.NextQuestID != 0 {
			if _, ok := cat.ByID[q.NextQuestID]; !ok {
				return nil, fmt.Errorf("quest %d: nextQuestId %d does not exist", q.ID, q.NextQuestID)
			}
		}
	}
	return cat, nil
}

// LoadDefaultQuestCatalog loads the embedded server-go/config/quests.json.
func LoadDefaultQuestCatalog() (*QuestCatalog, error) {
	return LoadQuestCatalog(config.DefaultQuestsJSON)
}

// LoadQuestCatalogFromFile loads and validates a quests.json file from disk.
func LoadQuestCatalogFromFile(path string) (*QuestCatalog, error) {
	data, err := os.ReadFile(path)
	if err != nil {
		return nil, err
	}
	return LoadQuestCatalog(data)
}

// GetActiveQuestState returns the character's active quest (auto-starting FirstQuestID if none exist)
// and the count of claimed quests.
func (r *Repository) GetActiveQuestState(ctx context.Context, catalog *QuestCatalog, characterID int64) (*QuestStateView, int, error) {
	if catalog == nil {
		return nil, 0, errors.New("quest catalog is nil")
	}
	rows, err := r.pool.Query(ctx, `
		SELECT quest_id, status, progress_count, updated_at, claimed_at
		FROM character_quest_progress
		WHERE character_id = $1
		ORDER BY quest_id ASC
	`, characterID)
	if err != nil {
		return nil, 0, err
	}
	defer rows.Close()

	var all []CharacterQuestProgress
	completedCount := 0
	var active *CharacterQuestProgress
	for rows.Next() {
		var p CharacterQuestProgress
		p.CharacterID = characterID
		if err := rows.Scan(&p.QuestID, &p.Status, &p.ProgressCount, &p.UpdatedAt, &p.ClaimedAt); err != nil {
			return nil, 0, err
		}
		all = append(all, p)
		if p.Status == QuestStatusClaimed {
			completedCount++
		} else if active == nil {
			cp := p
			active = &cp
		}
	}
	if err := rows.Err(); err != nil {
		return nil, 0, err
	}

	if len(all) == 0 {
		firstDef := catalog.ByID[catalog.FirstQuestID]
		_, err := r.pool.Exec(ctx, `
			INSERT INTO character_quest_progress (character_id, quest_id, status, progress_count)
			VALUES ($1, $2, 'in_progress', 0)
			ON CONFLICT (character_id, quest_id) DO NOTHING
		`, characterID, firstDef.ID)
		if err != nil {
			return nil, 0, err
		}
		return BuildQuestStateView(firstDef, CharacterQuestProgress{
			CharacterID:   characterID,
			QuestID:       firstDef.ID,
			Status:        QuestStatusInProgress,
			ProgressCount: 0,
		}), 0, nil
	}

	if active == nil {
		return nil, completedCount, nil
	}
	def, ok := catalog.ByID[active.QuestID]
	if !ok {
		return nil, completedCount, nil
	}
	return BuildQuestStateView(def, *active), completedCount, nil
}

// ApplyQuestEvent advances the character's active quest if eventType matches its objective.
func (r *Repository) ApplyQuestEvent(ctx context.Context, catalog *QuestCatalog, characterID int64, eventType string, delta, absoluteValue int32) (*QuestStateView, int, bool, error) {
	active, completedCount, err := r.GetActiveQuestState(ctx, catalog, characterID)
	if err != nil {
		return nil, 0, false, err
	}
	if active == nil || active.Status != QuestStatusInProgress {
		return active, completedCount, false, nil
	}
	if !EventMatchesObjective(eventType, active.ObjectiveType) {
		return active, completedCount, false, nil
	}

	nextProgress := active.ProgressCount
	if active.ObjectiveType == "reach_level" {
		if absoluteValue > nextProgress {
			nextProgress = absoluteValue
		}
	} else {
		inc := delta
		if inc <= 0 {
			inc = 1
		}
		nextProgress += inc
	}
	if nextProgress > active.TargetCount {
		nextProgress = active.TargetCount
	}
	nextStatus := QuestStatusInProgress
	if nextProgress >= active.TargetCount {
		nextStatus = QuestStatusCompleted
	}
	if nextProgress == active.ProgressCount && nextStatus == active.Status {
		return active, completedCount, false, nil
	}

	_, err = r.pool.Exec(ctx, `
		UPDATE character_quest_progress
		SET progress_count = $1, status = $2, updated_at = NOW()
		WHERE character_id = $3 AND quest_id = $4 AND status = 'in_progress'
	`, nextProgress, nextStatus, characterID, active.QuestID)
	if err != nil {
		return nil, completedCount, false, err
	}
	active.ProgressCount = nextProgress
	active.Status = nextStatus
	active.StatusCode = QuestStatusCode(nextStatus)
	return active, completedCount, true, nil
}

// ClaimQuestReward idempotently transitions completed -> claimed in a single DB transaction,
// unlocks nextQuestId if present, and records a server-authoritative quest_claimed funnel event.
func (r *Repository) ClaimQuestReward(ctx context.Context, catalog *QuestCatalog, characterID int64, questID int32) (*QuestClaimResult, error) {
	if catalog == nil {
		return nil, errors.New("quest catalog is nil")
	}
	def, ok := catalog.ByID[questID]
	if !ok {
		return nil, ErrNotFound
	}

	tx, err := r.pool.BeginTx(ctx, pgx.TxOptions{})
	if err != nil {
		return nil, err
	}
	defer func() {
		_ = tx.Rollback(ctx)
	}()

	var status string
	var progressCount int32
	err = tx.QueryRow(ctx, `
		SELECT status, progress_count
		FROM character_quest_progress
		WHERE character_id = $1 AND quest_id = $2
		FOR UPDATE
	`, characterID, questID).Scan(&status, &progressCount)
	if errors.Is(err, pgx.ErrNoRows) {
		return nil, ErrQuestNotActive
	}
	if err != nil {
		return nil, err
	}

	if status == QuestStatusClaimed {
		return nil, ErrQuestAlreadyClaimed
	}
	if status != QuestStatusCompleted {
		return nil, ErrQuestNotCompleted
	}

	_, err = tx.Exec(ctx, `
		UPDATE character_quest_progress
		SET status = 'claimed', claimed_at = NOW(), updated_at = NOW()
		WHERE character_id = $1 AND quest_id = $2 AND status = 'completed'
	`, characterID, questID)
	if err != nil {
		return nil, err
	}

	var nextView *QuestStateView
	if def.NextQuestID > 0 {
		if nextDef, exists := catalog.ByID[def.NextQuestID]; exists {
			_, err = tx.Exec(ctx, `
				INSERT INTO character_quest_progress (character_id, quest_id, status, progress_count)
				VALUES ($1, $2, 'in_progress', 0)
				ON CONFLICT (character_id, quest_id) DO NOTHING
			`, characterID, nextDef.ID)
			if err != nil {
				return nil, err
			}
			nextView = BuildQuestStateView(nextDef, CharacterQuestProgress{
				CharacterID:   characterID,
				QuestID:       nextDef.ID,
				Status:        QuestStatusInProgress,
				ProgressCount: 0,
			})
		}
	}

	payloadBytes, _ := json.Marshal(map[string]any{
		"quest_id":        def.ID,
		"reward_exp":      def.RewardExp,
		"reward_gold":     def.RewardGold,
		"reward_item_id":  def.RewardItemID,
		"reward_item_qty": def.RewardItemQty,
	})
	_, err = tx.Exec(ctx, `
		INSERT INTO client_funnel_events (character_id, event_name, payload_json)
		VALUES ($1, 'quest_claimed', $2::jsonb)
	`, characterID, string(payloadBytes))
	if err != nil {
		return nil, err
	}

	if err := tx.Commit(ctx); err != nil {
		return nil, err
	}

	return &QuestClaimResult{
		QuestID:       def.ID,
		RewardExp:     def.RewardExp,
		RewardGold:    def.RewardGold,
		RewardItemID:  def.RewardItemID,
		RewardItemQty: def.RewardItemQty,
		NextQuest:     nextView,
	}, nil
}

// ValidateQuestWarp authorizes a quest warp only if questID is the active quest and warpAllowed is true.
func (r *Repository) ValidateQuestWarp(ctx context.Context, catalog *QuestCatalog, characterID int64, questID int32) (int32, int32, error) {
	active, _, err := r.GetActiveQuestState(ctx, catalog, characterID)
	if err != nil {
		return 0, 0, err
	}
	if active == nil || active.QuestID != questID || !active.WarpAllowed {
		return 0, 0, ErrQuestWarpForbidden
	}
	return active.TargetX, active.TargetY, nil
}

// RecordFunnelEvent writes a server-authoritative milestone to client_funnel_events.
func (r *Repository) RecordFunnelEvent(ctx context.Context, ev FunnelEvent) error {
	if strings.TrimSpace(ev.EventName) == "" {
		return errors.New("funnel event name is empty")
	}
	payload := ev.Payload
	if payload == nil {
		payload = map[string]any{}
	}
	raw, err := json.Marshal(payload)
	if err != nil {
		return err
	}
	_, err = r.pool.Exec(ctx, `
		INSERT INTO client_funnel_events (account_id, character_id, event_name, payload_json)
		VALUES ($1, $2, $3, $4::jsonb)
	`, ev.AccountID, ev.CharacterID, ev.EventName, string(raw))
	return err
}
