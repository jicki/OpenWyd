package store

import (
	"context"
	"errors"
	"strings"
	"testing"

	"github.com/jackc/pgx/v5/pgconn"
)

func TestIsValidSeasonIDBoundaries(t *testing.T) {
	cases := []struct {
		id   string
		want bool
	}{
		{"", false},
		{"1", true},
		{"S1", true},
		{"season-1", true},
		{"season_2026-Q1", true},
		{strings.Repeat("a", 64), true},
		{strings.Repeat("a", 65), false},
		{"_leading_underscore", false},
		{"-leading-dash", false},
		{"../../etc/passwd", false},
		{"1; DROP TABLE accounts;--", false},
		{"season 1", false},
		{"season\x001", false},
	}

	for _, tc := range cases {
		if got := IsValidSeasonID(tc.id); got != tc.want {
			t.Fatalf("IsValidSeasonID(%q) = %v, want %v", tc.id, got, tc.want)
		}
	}
}

func TestUpsertSeasonProgressValidation(t *testing.T) {
	var repo Repository // nil pool is fine: validation must fail before any DB call
	zero := int64(0)
	neg := int64(-5)

	invalidCases := []struct {
		name string
		prog SeasonProgress
	}{
		{
			name: "empty_season_id",
			prog: SeasonProgress{SeasonID: "", AccountID: 1, Points: 10, Tier: 1},
		},
		{
			name: "leading_underscore_season_id",
			prog: SeasonProgress{SeasonID: "_bad", AccountID: 1, Points: 10, Tier: 1},
		},
		{
			name: "oversized_season_id",
			prog: SeasonProgress{SeasonID: strings.Repeat("a", 65), AccountID: 1, Points: 10, Tier: 1},
		},
		{
			name: "non_positive_account_id",
			prog: SeasonProgress{SeasonID: "season-1", AccountID: 0, Points: 10, Tier: 1},
		},
		{
			name: "negative_points",
			prog: SeasonProgress{SeasonID: "season-1", AccountID: 1, Points: -1, Tier: 0},
		},
		{
			name: "negative_tier",
			prog: SeasonProgress{SeasonID: "season-1", AccountID: 1, Points: 0, Tier: -1},
		},
		{
			name: "zero_character_id",
			prog: SeasonProgress{SeasonID: "season-1", AccountID: 1, CharacterID: &zero, Points: 100, Tier: 1},
		},
		{
			name: "negative_character_id",
			prog: SeasonProgress{SeasonID: "season-1", AccountID: 1, CharacterID: &neg, Points: 100, Tier: 1},
		},
	}

	for _, tc := range invalidCases {
		err := repo.UpsertSeasonProgress(context.Background(), tc.prog)
		if !errors.Is(err, ErrInvalidArgument) {
			t.Fatalf("%s: got err=%v, want ErrInvalidArgument", tc.name, err)
		}
	}
}

func TestClassifySeasonProgressFKError(t *testing.T) {
	charID := int64(777)

	acctErr := classifySeasonProgressFKError(
		&pgconn.PgError{Code: pgForeignKeyViolationCode, ConstraintName: "season_progress_account_id_fkey"},
		42,
		&charID,
	)
	if !errors.Is(acctErr, ErrNotFound) || !strings.Contains(acctErr.Error(), "account 42") {
		t.Fatalf("account FK error = %v, want ErrNotFound referencing account 42", acctErr)
	}

	charErr := classifySeasonProgressFKError(
		&pgconn.PgError{Code: pgForeignKeyViolationCode, ConstraintName: "season_progress_character_id_fkey"},
		42,
		&charID,
	)
	if !errors.Is(charErr, ErrNotFound) || !strings.Contains(charErr.Error(), "character 777") || strings.Contains(charErr.Error(), "account 42") {
		t.Fatalf("character FK error = %v, want ErrNotFound referencing character 777 (not account)", charErr)
	}

	otherErr := classifySeasonProgressFKError(
		&pgconn.PgError{Code: pgForeignKeyViolationCode, ConstraintName: "season_progress_other_fkey"},
		42,
		&charID,
	)
	if !errors.Is(otherErr, ErrNotFound) || !strings.Contains(otherErr.Error(), "account 42") || !strings.Contains(otherErr.Error(), "character 777") {
		t.Fatalf("unknown FK error = %v, want ErrNotFound referencing both account 42 and character 777", otherErr)
	}

	nonFKErr := classifySeasonProgressFKError(
		&pgconn.PgError{Code: pgUniqueViolationCode, ConstraintName: "uq_season_progress_season_account"},
		42,
		&charID,
	)
	if nonFKErr != nil {
		t.Fatalf("non-FK error should return nil, got %v", nonFKErr)
	}
}
