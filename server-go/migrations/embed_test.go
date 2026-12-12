package migrations

import (
	"strings"
	"testing"
)

func TestEmbeddedMigrationsInclude0004WorldEventsAndSeasonConfig(t *testing.T) {
	list, err := loadMigrations()
	if err != nil {
		t.Fatalf("loadMigrations() failed: %v", err)
	}
	if len(list) != 5 {
		t.Fatalf("expected 5 embedded migrations, got %d", len(list))
	}
	for i, m := range list {
		if m.version != i+1 {
			t.Fatalf("migration[%d] version=%d want %d (%s)", i, m.version, i+1, m.name)
		}
	}
	m4 := list[3]
	for _, want := range []string{"kefra_state", "royal_arena_results", "season_configs"} {
		if !strings.Contains(m4.upSQL, want) {
			t.Fatalf("0004 up SQL missing table %q", want)
		}
		if !strings.Contains(m4.downSQL, want) {
			t.Fatalf("0004 down SQL missing drop for %q", want)
		}
	}
	m5 := list[4]
	if !strings.Contains(m5.upSQL, "admin_audit_logs") {
		t.Fatalf("0005 up SQL missing table admin_audit_logs")
	}
	if !strings.Contains(m5.downSQL, "admin_audit_logs") {
		t.Fatalf("0005 down SQL missing drop for admin_audit_logs")
	}
}
