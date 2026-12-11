package store

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"strings"
	"time"

	"github.com/jackc/pgx/v5"

	"openwyd/server-go/internal/protocol"
)

const (
	OwnerTypeEquip = "equip"
	OwnerTypeCarry = "carry"
	OwnerTypeCargo = "cargo"
	OwnerTypeMail  = "mail"
)

func isValidOwnerType(t string) bool {
	switch t {
	case OwnerTypeEquip, OwnerTypeCarry, OwnerTypeCargo, OwnerTypeMail:
		return true
	default:
		return false
	}
}

// ItemRecord represents a single persisted item row in character_items.
type ItemRecord struct {
	ID           int64
	OwnerType    string
	OwnerID      int64
	Slot         int16
	Item         protocol.Item
	EnhanceLevel int16
	ExpiresAt    *time.Time
	ExtraAttrs   map[string]any
	CreatedAt    time.Time
	UpdatedAt    time.Time
}

// ItemTransferRequest describes an atomic, idempotent item transfer between two
// owner/slot coordinates.
type ItemTransferRequest struct {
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

// PutItem upserts an item at (OwnerType, OwnerID, Slot).
func (r *Repository) PutItem(ctx context.Context, item ItemRecord) (int64, error) {
	if !isValidOwnerType(item.OwnerType) {
		return 0, fmt.Errorf("%w: invalid owner_type %q", ErrInvalidArgument, item.OwnerType)
	}
	if item.Slot < 0 {
		return 0, fmt.Errorf("%w: negative slot %d", ErrInvalidArgument, item.Slot)
	}

	extraJSON := []byte("{}")
	if len(item.ExtraAttrs) > 0 {
		var err error
		extraJSON, err = json.Marshal(item.ExtraAttrs)
		if err != nil {
			return 0, fmt.Errorf("store: marshal item extra_attrs: %w", err)
		}
	}

	var id int64
	err := r.pool.QueryRow(ctx, `
		INSERT INTO character_items (
			owner_type, owner_id, slot, item_index,
			ef1, efv1, ef2, efv2, ef3, efv3,
			enhance_level, expires_at, extra_attrs
		) VALUES (
			$1, $2, $3, $4,
			$5, $6, $7, $8, $9, $10,
			$11, $12, $13
		)
		ON CONFLICT (owner_type, owner_id, slot) DO UPDATE SET
			item_index    = EXCLUDED.item_index,
			ef1           = EXCLUDED.ef1,
			efv1          = EXCLUDED.efv1,
			ef2           = EXCLUDED.ef2,
			efv2          = EXCLUDED.efv2,
			ef3           = EXCLUDED.ef3,
			efv3          = EXCLUDED.efv3,
			enhance_level = EXCLUDED.enhance_level,
			expires_at    = EXCLUDED.expires_at,
			extra_attrs   = EXCLUDED.extra_attrs,
			updated_at    = NOW()
		RETURNING id
	`,
		item.OwnerType, item.OwnerID, item.Slot, item.Item.Index,
		int16(item.Item.Effects[0].Effect), int16(item.Item.Effects[0].Value),
		int16(item.Item.Effects[1].Effect), int16(item.Item.Effects[1].Value),
		int16(item.Item.Effects[2].Effect), int16(item.Item.Effects[2].Value),
		item.EnhanceLevel, item.ExpiresAt, extraJSON,
	).Scan(&id)
	if err != nil {
		return 0, fmt.Errorf("store: put item (%s, %d, %d): %w", item.OwnerType, item.OwnerID, item.Slot, err)
	}
	return id, nil
}

func scanItemRow(row pgx.Row) (*ItemRecord, error) {
	var (
		rec                             ItemRecord
		ef1, efv1, ef2, efv2, ef3, efv3 int16
		extraRaw                        []byte
	)
	err := row.Scan(
		&rec.ID, &rec.OwnerType, &rec.OwnerID, &rec.Slot, &rec.Item.Index,
		&ef1, &efv1, &ef2, &efv2, &ef3, &efv3,
		&rec.EnhanceLevel, &rec.ExpiresAt, &extraRaw, &rec.CreatedAt, &rec.UpdatedAt,
	)
	if errors.Is(err, pgx.ErrNoRows) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, err
	}
	rec.Item.Effects[0] = protocol.ItemEffect{Effect: byte(ef1), Value: byte(efv1)}
	rec.Item.Effects[1] = protocol.ItemEffect{Effect: byte(ef2), Value: byte(efv2)}
	rec.Item.Effects[2] = protocol.ItemEffect{Effect: byte(ef3), Value: byte(efv3)}
	if len(extraRaw) > 0 && string(extraRaw) != "{}" {
		_ = json.Unmarshal(extraRaw, &rec.ExtraAttrs)
	}
	return &rec, nil
}

// GetItem fetches the item occupying (ownerType, ownerID, slot).
func (r *Repository) GetItem(ctx context.Context, ownerType string, ownerID int64, slot int16) (*ItemRecord, error) {
	if !isValidOwnerType(ownerType) || slot < 0 {
		return nil, fmt.Errorf("%w: invalid owner/slot", ErrInvalidArgument)
	}
	rec, err := scanItemRow(r.pool.QueryRow(ctx, `
		SELECT id, owner_type, owner_id, slot, item_index,
		       ef1, efv1, ef2, efv2, ef3, efv3,
		       enhance_level, expires_at, extra_attrs, created_at, updated_at
		FROM character_items
		WHERE owner_type = $1 AND owner_id = $2 AND slot = $3
	`, ownerType, ownerID, slot))
	if err != nil {
		if errors.Is(err, ErrNotFound) {
			return nil, ErrNotFound
		}
		return nil, fmt.Errorf("store: get item (%s, %d, %d): %w", ownerType, ownerID, slot, err)
	}
	return rec, nil
}

// ListItemsByOwner returns all items owned by (ownerType, ownerID) ordered by slot.
func (r *Repository) ListItemsByOwner(ctx context.Context, ownerType string, ownerID int64) ([]ItemRecord, error) {
	return listItemsByOwner(ctx, r.pool, ownerType, ownerID)
}

func listItemsByOwner(ctx context.Context, q rowQuerier, ownerType string, ownerID int64) ([]ItemRecord, error) {
	if !isValidOwnerType(ownerType) {
		return nil, fmt.Errorf("%w: invalid owner_type %q", ErrInvalidArgument, ownerType)
	}
	rows, err := q.Query(ctx, `
		SELECT id, owner_type, owner_id, slot, item_index,
		       ef1, efv1, ef2, efv2, ef3, efv3,
		       enhance_level, expires_at, extra_attrs, created_at, updated_at
		FROM character_items
		WHERE owner_type = $1 AND owner_id = $2
		ORDER BY slot ASC
	`, ownerType, ownerID)
	if err != nil {
		return nil, fmt.Errorf("store: list items (%s, %d): %w", ownerType, ownerID, err)
	}
	defer rows.Close()

	var items []ItemRecord
	for rows.Next() {
		rec, err := scanItemRow(rows)
		if err != nil {
			return nil, fmt.Errorf("store: scan item: %w", err)
		}
		items = append(items, *rec)
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("store: iterate items: %w", err)
	}
	return items, nil
}

// TransferItemAtomic atomically moves an item from source slot to target slot
// inside a single ACID transaction with:
//  1. Idempotency enforcement via UNIQUE(idempotency_key) in item_audit_logs.
//  2. Canonical-order row-level locking (FOR UPDATE) to prevent double-spends,
//     item duplication, and A<->B deadlocks.
//  3. Full audit snapshot recorded in item_audit_logs.
func (r *Repository) TransferItemAtomic(ctx context.Context, req ItemTransferRequest) error {
	if strings.TrimSpace(req.IdempotencyKey) == "" {
		return fmt.Errorf("%w: idempotency_key is required", ErrInvalidArgument)
	}
	if !isValidOwnerType(req.FromOwnerType) || !isValidOwnerType(req.ToOwnerType) {
		return fmt.Errorf("%w: invalid owner_type", ErrInvalidArgument)
	}
	if req.FromSlot < 0 || req.ToSlot < 0 {
		return fmt.Errorf("%w: negative slot", ErrInvalidArgument)
	}
	if req.FromOwnerType == req.ToOwnerType && req.FromOwnerID == req.ToOwnerID && req.FromSlot == req.ToSlot {
		return fmt.Errorf("%w: source and target slots are identical", ErrInvalidArgument)
	}

	action := strings.TrimSpace(req.Action)
	if action == "" {
		action = "transfer"
	}
	eventID, err := newUUIDv4()
	if err != nil {
		return err
	}

	return r.withTx(ctx, func(tx pgx.Tx) error {
		// Step 1: Reserve idempotency key in item_audit_logs. Concurrent callers
		// with the same key block on the unique index until this transaction
		// commits or rolls back.
		var auditID int64
		err := tx.QueryRow(ctx, `
			INSERT INTO item_audit_logs (
				event_id, idempotency_key, actor_id, action,
				from_owner_type, from_owner_id, from_slot,
				to_owner_type, to_owner_id, to_slot, item_snapshot
			) VALUES (
				$1, $2, $3, $4,
				$5, $6, $7,
				$8, $9, $10, '{}'::jsonb
			)
			ON CONFLICT (idempotency_key) DO NOTHING
			RETURNING id
		`,
			eventID, req.IdempotencyKey, req.ActorID, action,
			req.FromOwnerType, req.FromOwnerID, req.FromSlot,
			req.ToOwnerType, req.ToOwnerID, req.ToSlot,
		).Scan(&auditID)
		if errors.Is(err, pgx.ErrNoRows) {
			return ErrDuplicateIdempotencyKey
		}
		if err != nil {
			return fmt.Errorf("store: reserve audit idempotency key: %w", err)
		}

		// Step 2: Lock source and target rows in canonical order to prevent
		// double-spend races and cross-transfer deadlocks.
		rows, err := tx.Query(ctx, `
			SELECT id, owner_type, owner_id, slot, item_index,
			       ef1, efv1, ef2, efv2, ef3, efv3,
			       enhance_level, expires_at, extra_attrs, created_at, updated_at
			FROM character_items
			WHERE (owner_type = $1 AND owner_id = $2 AND slot = $3)
			   OR (owner_type = $4 AND owner_id = $5 AND slot = $6)
			ORDER BY owner_type, owner_id, slot
			FOR UPDATE
		`,
			req.FromOwnerType, req.FromOwnerID, req.FromSlot,
			req.ToOwnerType, req.ToOwnerID, req.ToSlot,
		)
		if err != nil {
			return fmt.Errorf("store: lock transfer item slots: %w", err)
		}

		var srcItem, dstItem *ItemRecord
		for rows.Next() {
			rec, scanErr := scanItemRow(rows)
			if scanErr != nil {
				rows.Close()
				return fmt.Errorf("store: scan locked transfer item: %w", scanErr)
			}
			if rec.OwnerType == req.FromOwnerType && rec.OwnerID == req.FromOwnerID && rec.Slot == req.FromSlot {
				srcItem = rec
			}
			if rec.OwnerType == req.ToOwnerType && rec.OwnerID == req.ToOwnerID && rec.Slot == req.ToSlot {
				dstItem = rec
			}
		}
		rows.Close()
		if err := rows.Err(); err != nil {
			return fmt.Errorf("store: iterate locked transfer items: %w", err)
		}

		if srcItem == nil {
			return ErrSourceSlotEmpty
		}
		if dstItem != nil {
			return ErrTargetSlotOccupied
		}

		// Step 3: Move the item atomically (conserves row identity and metadata).
		if _, err := tx.Exec(ctx, `
			UPDATE character_items
			SET owner_type = $1, owner_id = $2, slot = $3, updated_at = NOW()
			WHERE id = $4
		`, req.ToOwnerType, req.ToOwnerID, req.ToSlot, srcItem.ID); err != nil {
			if isUniqueViolation(err) {
				return ErrTargetSlotOccupied
			}
			return fmt.Errorf("store: update transferred item %d: %w", srcItem.ID, err)
		}

		// Step 4: Persist the item snapshot into the audit log row.
		snapshotJSON, err := json.Marshal(map[string]any{
			"item_id":       srcItem.ID,
			"item_index":    srcItem.Item.Index,
			"effects":       srcItem.Item.Effects,
			"enhance_level": srcItem.EnhanceLevel,
			"extra_attrs":   srcItem.ExtraAttrs,
		})
		if err != nil {
			return fmt.Errorf("store: marshal transfer snapshot: %w", err)
		}
		if _, err := tx.Exec(ctx, `
			UPDATE item_audit_logs
			SET item_snapshot = $1
			WHERE id = $2
		`, snapshotJSON, auditID); err != nil {
			return fmt.Errorf("store: finalize audit snapshot: %w", err)
		}

		return nil
	})
}
