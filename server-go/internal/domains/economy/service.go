package economy

import (
	"context"
	"errors"
	"fmt"
	"strings"

	"openwyd/server-go/internal/protocol"
	"openwyd/server-go/internal/store"
)

var (
	// ErrInvalidRequest indicates missing or malformed economy domain parameters.
	ErrInvalidRequest = errors.New("economy: invalid request")
	// ErrInvalidSlot indicates an equipment or inventory slot outside 7.69 bounds.
	ErrInvalidSlot = errors.New("economy: invalid item slot")
)

// Store is the persistence contract required by the economy domain.
// *store.Repository satisfies this interface.
type Store interface {
	GetItem(ctx context.Context, ownerType string, ownerID int64, slot int16) (*store.ItemRecord, error)
	PutItem(ctx context.Context, item store.ItemRecord) (int64, error)
	ListItemsByOwner(ctx context.Context, ownerType string, ownerID int64) ([]store.ItemRecord, error)
	TransferItemAtomic(ctx context.Context, req store.ItemTransferRequest) error
	RecordEnhanceTransfer(ctx context.Context, rec store.EnhanceTransferRecord) error
	ListEnhanceTransfers(ctx context.Context, charID int64, limit int) ([]store.EnhanceTransferRecord, error)
}

var _ Store = (*store.Repository)(nil)

// EquipSlotUpdate describes an update to one of the 18 equipment slots on a character.
type EquipSlotUpdate struct {
	CharacterID  int64
	Slot         int16
	Item         protocol.Item
	EnhanceLevel int16
	ExtraAttrs   map[string]any
}

// ItemTransferCommand describes an atomic, idempotent item transfer across containers.
type ItemTransferCommand struct {
	IdempotencyKey string
	ActorID        int64
	Action         string
	FromOwnerType  string
	FromOwnerID    int64
	FromSlot       int16
	ToOwnerType    string
	ToOwnerID      int64
	ToSlot         int16
}

// InventorySnapshot captures all items currently held by an owner container.
type InventorySnapshot struct {
	OwnerType string
	OwnerID   int64
	Items     []store.ItemRecord
}

// Service defines the modular economy domain boundary.
type Service interface {
	GetInventory(ctx context.Context, ownerType string, ownerID int64) (*InventorySnapshot, error)
	EquipItem(ctx context.Context, update EquipSlotUpdate) (int64, error)
	TransferItem(ctx context.Context, cmd ItemTransferCommand) error
	RecordEnhanceTransfer(ctx context.Context, rec store.EnhanceTransferRecord) error
	ListEnhanceTransfers(ctx context.Context, charID int64, limit int) ([]store.EnhanceTransferRecord, error)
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

// GetInventory returns all items persisted for (ownerType, ownerID).
func (s *DefaultService) GetInventory(ctx context.Context, ownerType string, ownerID int64) (*InventorySnapshot, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: economy store is nil", ErrInvalidRequest)
	}
	if ownerID <= 0 {
		return nil, fmt.Errorf("%w: invalid owner_id %d", ErrInvalidRequest, ownerID)
	}
	items, err := s.store.ListItemsByOwner(ctx, ownerType, ownerID)
	if err != nil {
		return nil, err
	}
	return &InventorySnapshot{
		OwnerType: ownerType,
		OwnerID:   ownerID,
		Items:     items,
	}, nil
}

// EquipItem validates the 7.69 equipment slot range [0, 18) and persists the item.
func (s *DefaultService) EquipItem(ctx context.Context, update EquipSlotUpdate) (int64, error) {
	if s == nil || s.store == nil {
		return 0, fmt.Errorf("%w: economy store is nil", ErrInvalidRequest)
	}
	if update.CharacterID <= 0 {
		return 0, fmt.Errorf("%w: invalid character_id %d", ErrInvalidRequest, update.CharacterID)
	}
	if update.Slot < 0 || int(update.Slot) >= protocol.MaxEquip {
		return 0, fmt.Errorf("%w: equip slot %d out of range [0, %d)", ErrInvalidSlot, update.Slot, protocol.MaxEquip)
	}
	return s.store.PutItem(ctx, store.ItemRecord{
		OwnerType:    store.OwnerTypeEquip,
		OwnerID:      update.CharacterID,
		Slot:         update.Slot,
		Item:         update.Item,
		EnhanceLevel: update.EnhanceLevel,
		ExtraAttrs:   update.ExtraAttrs,
	})
}

// TransferItem executes an atomic, idempotent item move between slots.
func (s *DefaultService) TransferItem(ctx context.Context, cmd ItemTransferCommand) error {
	if s == nil || s.store == nil {
		return fmt.Errorf("%w: economy store is nil", ErrInvalidRequest)
	}
	if strings.TrimSpace(cmd.IdempotencyKey) == "" {
		return fmt.Errorf("%w: idempotency_key is required", ErrInvalidRequest)
	}
	return s.store.TransferItemAtomic(ctx, store.ItemTransferRequest{
		IdempotencyKey: cmd.IdempotencyKey,
		ActorID:        cmd.ActorID,
		Action:         cmd.Action,
		FromOwnerType:  cmd.FromOwnerType,
		FromOwnerID:    cmd.FromOwnerID,
		FromSlot:       cmd.FromSlot,
		ToOwnerType:    cmd.ToOwnerType,
		ToOwnerID:      cmd.ToOwnerID,
		ToSlot:         cmd.ToSlot,
	})
}

// RecordEnhanceTransfer records an idempotent WYD M enhancement pity/attribute transfer.
func (s *DefaultService) RecordEnhanceTransfer(ctx context.Context, rec store.EnhanceTransferRecord) error {
	if s == nil || s.store == nil {
		return fmt.Errorf("%w: economy store is nil", ErrInvalidRequest)
	}
	if strings.TrimSpace(rec.IdempotencyKey) == "" {
		return fmt.Errorf("%w: idempotency_key is required", ErrInvalidRequest)
	}
	return s.store.RecordEnhanceTransfer(ctx, rec)
}

// ListEnhanceTransfers returns recent enhancement transfers for charID.
func (s *DefaultService) ListEnhanceTransfers(ctx context.Context, charID int64, limit int) ([]store.EnhanceTransferRecord, error) {
	if s == nil || s.store == nil {
		return nil, fmt.Errorf("%w: economy store is nil", ErrInvalidRequest)
	}
	return s.store.ListEnhanceTransfers(ctx, charID, limit)
}
