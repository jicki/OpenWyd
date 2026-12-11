package world

import (
	"context"
	"errors"
	"fmt"
	"strings"

	"openwyd/server-go/internal/store"
)

const (
	// MaxGridX and MaxGridY mirror the 4096x4096 WYD 7.69 world grid bounds.
	MaxGridX uint16 = 4096
	MaxGridY uint16 = 4096
)

var (
	// ErrInvalidRequest indicates missing or invalid world domain parameters.
	ErrInvalidRequest = errors.New("world: invalid request")
	// ErrOutOfBounds indicates a movement target outside the 7.69 4096x4096 grid.
	ErrOutOfBounds = errors.New("world: coordinates out of bounds")
)

// Store is the persistence contract required by the world domain.
// *store.Repository satisfies this interface.
type Store interface {
	GetCharacterByID(ctx context.Context, charID int64) (*store.CharacterRecord, error)
	GetCharacterByName(ctx context.Context, name string) (*store.CharacterRecord, error)
	ListCharactersByAccount(ctx context.Context, accountID int64) ([]store.CharacterRecord, error)
	UpsertSkillPreset(ctx context.Context, charID int64, preset store.SkillPreset) error
	ListSkillPresets(ctx context.Context, charID int64) ([]store.SkillPreset, error)
	UpsertSeasonProgress(ctx context.Context, prog store.SeasonProgress) error
	GetSeasonProgress(ctx context.Context, seasonID string, accountID int64) (*store.SeasonProgress, error)
}

var _ Store = (*store.Repository)(nil)

// Position represents a 2D tile coordinate on the 7.69 world map.
type Position struct {
	X uint16
	Y uint16
}

// MoveCommand represents a character movement/action request.
type MoveCommand struct {
	CharacterID   int64
	CharacterName string
	From          Position
	To            Position
	Effect        int32
	Speed         int32
	Route         string
}

// MoveResult describes the validated outcome of a movement command.
type MoveResult struct {
	CharacterID int64
	Position    Position
	Speed       int32
	Accepted    bool
}

// CharacterState aggregates a character record with its WYD M skill presets.
type CharacterState struct {
	Character    *store.CharacterRecord
	SkillPresets []store.SkillPreset
}

// Service defines the modular world domain boundary.
type Service interface {
	LoadCharacterState(ctx context.Context, charID int64) (*CharacterState, error)
	ListAccountCharacters(ctx context.Context, accountID int64) ([]store.CharacterRecord, error)
	ValidateMove(ctx context.Context, cmd MoveCommand) (*MoveResult, error)
	SaveSkillPreset(ctx context.Context, charID int64, preset store.SkillPreset) error
	GetSeasonProgress(ctx context.Context, seasonID string, accountID int64) (*store.SeasonProgress, error)
	UpdateSeasonProgress(ctx context.Context, prog store.SeasonProgress) error
}

// DefaultService implements Service on top of Store.
type DefaultService struct {
	store Store
}

var _ Service = (*DefaultService)(nil)

// NewService constructs a DefaultService backed by st.
func NewService(st Store) *DefaultService {
	return &DefaultService{store: st}
}

// LoadCharacterState fetches a character and its saved skill hotbar presets.
func (s *DefaultService) LoadCharacterState(ctx context.Context, charID int64) (*CharacterState, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: world store is nil", ErrInvalidRequest)
	}
	if charID <= 0 {
		return nil, fmt.Errorf("%w: invalid character_id %d", ErrInvalidRequest, charID)
	}
	ch, err := s.store.GetCharacterByID(ctx, charID)
	if err != nil {
		return nil, err
	}
	presets, err := s.store.ListSkillPresets(ctx, charID)
	if err != nil {
		return nil, err
	}
	return &CharacterState{
		Character:    ch,
		SkillPresets: presets,
	}, nil
}

// ListAccountCharacters returns all active characters belonging to accountID.
func (s *DefaultService) ListAccountCharacters(ctx context.Context, accountID int64) ([]store.CharacterRecord, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: world store is nil", ErrInvalidRequest)
	}
	if accountID <= 0 {
		return nil, fmt.Errorf("%w: invalid account_id %d", ErrInvalidRequest, accountID)
	}
	return s.store.ListCharactersByAccount(ctx, accountID)
}

// ValidateMove validates a 7.69 movement action against world grid bounds and character existence.
func (s *DefaultService) ValidateMove(ctx context.Context, cmd MoveCommand) (*MoveResult, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: world store is nil", ErrInvalidRequest)
	}
	if cmd.Speed < 0 {
		return nil, fmt.Errorf("%w: negative speed %d", ErrInvalidRequest, cmd.Speed)
	}
	if cmd.From.X >= MaxGridX || cmd.From.Y >= MaxGridY || cmd.To.X >= MaxGridX || cmd.To.Y >= MaxGridY {
		return nil, fmt.Errorf("%w: from=(%d,%d) to=(%d,%d)", ErrOutOfBounds, cmd.From.X, cmd.From.Y, cmd.To.X, cmd.To.Y)
	}
	if cmd.CharacterID > 0 {
		if _, err := s.store.GetCharacterByID(ctx, cmd.CharacterID); err != nil {
			return nil, err
		}
	} else if strings.TrimSpace(cmd.CharacterName) != "" {
		ch, err := s.store.GetCharacterByName(ctx, cmd.CharacterName)
		if err != nil {
			return nil, err
		}
		cmd.CharacterID = ch.ID
	}
	return &MoveResult{
		CharacterID: cmd.CharacterID,
		Position:    cmd.To,
		Speed:       cmd.Speed,
		Accepted:    true,
	}, nil
}

// SaveSkillPreset upserts a WYD M skill hotbar preset for charID.
func (s *DefaultService) SaveSkillPreset(ctx context.Context, charID int64, preset store.SkillPreset) error {
	if s == nil || s.store == nil {
		return fmt.Errorf("%w: world store is nil", ErrInvalidRequest)
	}
	return s.store.UpsertSkillPreset(ctx, charID, preset)
}

// GetSeasonProgress retrieves seasonal progression for an account.
func (s *DefaultService) GetSeasonProgress(ctx context.Context, seasonID string, accountID int64) (*store.SeasonProgress, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: world store is nil", ErrInvalidRequest)
	}
	return s.store.GetSeasonProgress(ctx, seasonID, accountID)
}

// UpdateSeasonProgress persists seasonal progression for an account.
func (s *DefaultService) UpdateSeasonProgress(ctx context.Context, prog store.SeasonProgress) error {
	if s == nil || s.store == nil {
		return fmt.Errorf("%w: world store is nil", ErrInvalidRequest)
	}
	return s.store.UpsertSeasonProgress(ctx, prog)
}
