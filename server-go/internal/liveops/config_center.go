package liveops

import (
	"context"
	"errors"
	"fmt"
	"strings"
	"sync"
	"sync/atomic"

	"openwyd/server-go/internal/store"
)

// QuestConfigKey is the liveops_configs key storing the hot-reloadable quests.json payload.
const QuestConfigKey = "quests"

// ConfigCenter manages hot-reloadable live-ops runtime state (quest catalog and config version)
// using lock-free atomic reads for high-frequency TMSrv and sidecar consumers.
type ConfigCenter struct {
	store   Store
	writeMu sync.Mutex
	quests  atomic.Pointer[store.QuestCatalog]
	version atomic.Int64
}

// NewConfigCenter initializes a ConfigCenter with the embedded default quest catalog
// and an initial config version of 1.
func NewConfigCenter(st Store) (*ConfigCenter, error) {
	defaultCatalog, err := store.LoadDefaultQuestCatalog()
	if err != nil {
		return nil, fmt.Errorf("liveops: load default quest catalog: %w", err)
	}
	cc := &ConfigCenter{store: st}
	cc.quests.Store(defaultCatalog)
	cc.version.Store(1)
	return cc, nil
}

// LoadFromStore hydrates the quest catalog and version from liveops_configs if present.
// Missing rows are treated as a non-fatal no-op, retaining the embedded default catalog.
func (cc *ConfigCenter) LoadFromStore(ctx context.Context) error {
	if cc == nil || cc.store == nil {
		return nil
	}
	cc.writeMu.Lock()
	defer cc.writeMu.Unlock()
	rec, err := cc.store.GetLiveOpsConfig(ctx, QuestConfigKey)
	if errors.Is(err, store.ErrNotFound) {
		return nil
	}
	if err != nil {
		return err
	}
	cat, err := store.LoadQuestCatalog(rec.PayloadJSON)
	if err != nil {
		return fmt.Errorf("%w: invalid persisted quests config: %v", store.ErrInvalidArgument, err)
	}
	cc.quests.Store(cat)
	for {
		cur := cc.version.Load()
		if rec.Version <= cur {
			break
		}
		if cc.version.CompareAndSwap(cur, rec.Version) {
			break
		}
	}
	return nil
}

// QuestCatalog returns the active quest catalog snapshot.
func (cc *ConfigCenter) QuestCatalog() *store.QuestCatalog {
	if cc == nil {
		return nil
	}
	return cc.quests.Load()
}

// Version returns the current monotonic runtime configuration version.
func (cc *ConfigCenter) Version() int64 {
	if cc == nil {
		return 0
	}
	return cc.version.Load()
}

// BumpVersion atomically increments and returns the runtime configuration version.
func (cc *ConfigCenter) BumpVersion() int64 {
	if cc == nil {
		return 0
	}
	return cc.version.Add(1)
}

// UpdateQuestCatalog validates rawJSON, persists it to liveops_configs, writes an admin audit log,
// swaps the in-memory quest catalog atomically, and increments the runtime config version.
// Malformed or invalid quest payloads return store.ErrInvalidArgument without mutating state.
func (cc *ConfigCenter) UpdateQuestCatalog(ctx context.Context, rawJSON []byte, actor string) (*store.QuestCatalog, int64, error) {
	if cc == nil {
		return nil, 0, fmt.Errorf("%w: config center is nil", store.ErrInvalidArgument)
	}
	cat, err := store.LoadQuestCatalog(rawJSON)
	if err != nil {
		return nil, 0, fmt.Errorf("%w: %v", store.ErrInvalidArgument, err)
	}
	actor = strings.TrimSpace(actor)
	if actor == "" {
		actor = "admin"
	}

	cc.writeMu.Lock()
	defer cc.writeMu.Unlock()

	var storedVersion int64
	if cc.store != nil {
		rec, err := cc.store.UpsertLiveOpsConfig(ctx, QuestConfigKey, rawJSON, actor)
		if err != nil {
			return nil, 0, err
		}
		if rec != nil {
			storedVersion = rec.Version
		}
	}

	cc.quests.Store(cat)
	newVer := cc.BumpVersion()
	if storedVersion > newVer {
		for {
			cur := cc.version.Load()
			if storedVersion <= cur {
				newVer = cur
				break
			}
			if cc.version.CompareAndSwap(cur, storedVersion) {
				newVer = storedVersion
				break
			}
		}
	}

	if cc.store != nil {
		if err := cc.store.InsertAdminAuditLog(ctx, store.AdminAuditLog{
			Actor:  actor,
			Action: "liveops_config_update",
			Target: QuestConfigKey,
			Details: map[string]any{
				"config_key":  QuestConfigKey,
				"version":     newVer,
				"quest_count": len(cat.Quests),
			},
		}); err != nil {
			return cat, newVer, err
		}
	}

	return cat, newVer, nil
}
