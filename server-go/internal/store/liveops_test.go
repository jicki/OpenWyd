package store_test

import (
	"context"
	"encoding/json"
	"errors"
	"math"
	"testing"
	"time"

	"openwyd/server-go/internal/store"
)

func TestValidateMailAttachment(t *testing.T) {
	validCases := []struct {
		name string
		att  store.MailAttachment
	}{
		{name: "empty", att: store.MailAttachment{}},
		{name: "exp_and_gold", att: store.MailAttachment{Exp: 5000, Gold: 10000}},
		{name: "with_item", att: store.MailAttachment{Exp: 1000, Gold: 500, ItemID: 412, ItemQty: 5}},
		{name: "max_bounds", att: store.MailAttachment{Exp: 2000000000, Gold: 2000000000, ItemID: 32767, ItemQty: 999}},
	}
	for _, tc := range validCases {
		if err := store.ValidateMailAttachment(tc.att); err != nil {
			t.Fatalf("%s: ValidateMailAttachment(%+v) unexpected error: %v", tc.name, tc.att, err)
		}
	}

	invalidCases := []struct {
		name string
		att  store.MailAttachment
	}{
		{name: "exp_overflow", att: store.MailAttachment{Exp: math.MaxUint32}},
		{name: "gold_overflow", att: store.MailAttachment{Gold: 2000000001}},
		{name: "item_id_overflow", att: store.MailAttachment{ItemID: 40000, ItemQty: 1}},
		{name: "item_qty_overflow", att: store.MailAttachment{ItemID: 412, ItemQty: 1000}},
		{name: "item_id_without_qty", att: store.MailAttachment{ItemID: 412, ItemQty: 0}},
		{name: "item_qty_without_id", att: store.MailAttachment{ItemID: 0, ItemQty: 2}},
	}
	for _, tc := range invalidCases {
		if err := store.ValidateMailAttachment(tc.att); !errors.Is(err, store.ErrInvalidArgument) {
			t.Fatalf("%s: ValidateMailAttachment(%+v) = %v, want ErrInvalidArgument", tc.name, tc.att, err)
		}
	}

	// Negative values in JSON must be rejected when decoding into MailAttachment.
	for _, raw := range []string{
		`{"exp":-1}`,
		`{"gold":-50}`,
		`{"item_id":-1,"item_qty":1}`,
		`{"item_id":412,"item_qty":-1}`,
	} {
		var att store.MailAttachment
		if err := json.Unmarshal([]byte(raw), &att); err == nil {
			t.Fatalf("json.Unmarshal(%s) succeeded (%+v), want error", raw, att)
		}
	}
}

func TestNormalizeMultiplier(t *testing.T) {
	cases := []struct {
		in   float64
		want float64
	}{
		{-3.0, 1.0},
		{0.0, 1.0},
		{0.5, 1.0},
		{1.0, 1.0},
		{2.5, 2.5},
		{5.0, 5.0},
		{5.1, 5.0},
		{99.0, 5.0},
		{math.NaN(), 1.0},
		{math.Inf(1), 1.0},
		{math.Inf(-1), 1.0},
	}
	for _, tc := range cases {
		if got := store.NormalizeMultiplier(tc.in); got != tc.want {
			t.Fatalf("NormalizeMultiplier(%v) = %v, want %v", tc.in, got, tc.want)
		}
	}
}

func TestDefaultEligibleCutoff(t *testing.T) {
	startsAt := time.Date(2026, 12, 13, 10, 0, 0, 0, time.UTC)

	if got := store.DefaultEligibleCutoff("global", startsAt, false); got == nil || !got.Equal(startsAt) {
		t.Fatalf("global/allowNew=false = %v, want %v", got, startsAt)
	}
	if got := store.DefaultEligibleCutoff("account", startsAt, false); got == nil || !got.Equal(startsAt) {
		t.Fatalf("account/allowNew=false = %v, want %v", got, startsAt)
	}
	if got := store.DefaultEligibleCutoff("global", startsAt, true); got != nil {
		t.Fatalf("global/allowNew=true = %v, want nil", got)
	}
	if got := store.DefaultEligibleCutoff("account", startsAt, true); got != nil {
		t.Fatalf("account/allowNew=true = %v, want nil", got)
	}
	if got := store.DefaultEligibleCutoff("character", startsAt, false); got != nil {
		t.Fatalf("character/allowNew=false = %v, want nil", got)
	}
	if got := store.DefaultEligibleCutoff("character", startsAt, true); got != nil {
		t.Fatalf("character/allowNew=true = %v, want nil", got)
	}
}

func TestUnmarshalJSONB(t *testing.T) {
	// Empty, whitespace, and null payloads should succeed as no-ops.
	for _, raw := range [][]byte{nil, []byte(""), []byte("   "), []byte("null"), []byte(" null ")} {
		var att store.MailAttachment
		if err := store.UnmarshalJSONB(raw, &att, "mail attachments_json"); err != nil {
			t.Fatalf("UnmarshalJSONB(%q) unexpected error: %v", string(raw), err)
		}
		if att != (store.MailAttachment{}) {
			t.Fatalf("UnmarshalJSONB(%q) mutated attachment to %+v", string(raw), att)
		}

		var cfg map[string]any
		if err := store.UnmarshalJSONB(raw, &cfg, "event config_json"); err != nil {
			t.Fatalf("UnmarshalJSONB(%q) map unexpected error: %v", string(raw), err)
		}
		if cfg != nil {
			t.Fatalf("UnmarshalJSONB(%q) map = %v, want nil", string(raw), cfg)
		}
	}

	// Empty object "{}" leaves map[string]any nil and MailAttachment zero.
	var emptyCfg map[string]any
	if err := store.UnmarshalJSONB([]byte("{}"), &emptyCfg, "event config_json"); err != nil {
		t.Fatalf("UnmarshalJSONB({}) map unexpected error: %v", err)
	}
	if emptyCfg != nil {
		t.Fatalf("UnmarshalJSONB({}) map = %v, want nil", emptyCfg)
	}

	// Valid payloads decode accurately.
	var att store.MailAttachment
	if err := store.UnmarshalJSONB([]byte(`{"exp":500,"gold":1000,"item_id":412,"item_qty":3}`), &att, "mail attachments_json"); err != nil {
		t.Fatalf("UnmarshalJSONB valid attachment failed: %v", err)
	}
	if att.Exp != 500 || att.Gold != 1000 || att.ItemID != 412 || att.ItemQty != 3 {
		t.Fatalf("decoded attachment = %+v, want {500 1000 412 3}", att)
	}

	var cfg map[string]any
	if err := store.UnmarshalJSONB([]byte(`{"exp_multiplier":2.5}`), &cfg, "event config_json"); err != nil {
		t.Fatalf("UnmarshalJSONB valid config failed: %v", err)
	}
	if cfg["exp_multiplier"] != 2.5 {
		t.Fatalf("decoded config = %v, want exp_multiplier=2.5", cfg)
	}

	var mailIDs []int64
	if err := store.UnmarshalJSONB([]byte(`[101,202]`), &mailIDs, "settlement reward_mail_ids"); err != nil {
		t.Fatalf("UnmarshalJSONB valid mailIDs failed: %v", err)
	}
	if len(mailIDs) != 2 || mailIDs[0] != 101 || mailIDs[1] != 202 {
		t.Fatalf("decoded mailIDs = %v, want [101 202]", mailIDs)
	}

	// Malformed or invalid-typed payloads must return a wrapped error.
	for _, raw := range []string{
		`{"exp":-1}`,
		`{"gold":"not_a_number"}`,
		`{"item_id":-5,"item_qty":1}`,
		`{truncated`,
		`[]`,
	} {
		var badAtt store.MailAttachment
		if err := store.UnmarshalJSONB([]byte(raw), &badAtt, "mail attachments_json"); err == nil {
			t.Fatalf("UnmarshalJSONB(%s) into MailAttachment succeeded (%+v), want error", raw, badAtt)
		}
	}
	for _, raw := range []string{`{bad`, `[1,2,3]`} {
		var badCfg map[string]any
		if err := store.UnmarshalJSONB([]byte(raw), &badCfg, "event config_json"); err == nil {
			t.Fatalf("UnmarshalJSONB(%s) into map succeeded (%+v), want error", raw, badCfg)
		}
	}
	for _, raw := range []string{`["bad"]`, `{}`} {
		var badIDs []int64
		if err := store.UnmarshalJSONB([]byte(raw), &badIDs, "settlement reward_mail_ids"); err == nil {
			t.Fatalf("UnmarshalJSONB(%s) into []int64 succeeded (%+v), want error", raw, badIDs)
		}
	}
}

func TestLiveOpsMailClaimInventoryFullAndAccountScopePG(t *testing.T) {
	repo := openTestRepo(t)
	ctx := context.Background()

	accID, err := repo.RegisterAccount(ctx, "liveops_user", "secret123", "123456")
	if err != nil {
		t.Fatalf("RegisterAccount: %v", err)
	}
	charA, err := repo.CreateCharacter(ctx, &store.CharacterRecord{
		AccountID: accID,
		Slot:      0,
		Name:      "LiveOpsCharA",
		ClassID:   0,
		Level:     10,
	})
	if err != nil {
		t.Fatalf("CreateCharacter A: %v", err)
	}
	charB, err := repo.CreateCharacter(ctx, &store.CharacterRecord{
		AccountID: accID,
		Slot:      1,
		Name:      "LiveOpsCharB",
		ClassID:   1,
		Level:     10,
	})
	if err != nil {
		t.Fatalf("CreateCharacter B: %v", err)
	}

	now := time.Now().UTC()
	mail, err := repo.CreateLiveOpsMail(ctx, store.LiveOpsMail{
		IdempotencyKey:  "pg-test-acct-mail-1",
		Scope:           "account",
		TargetAccountID: &accID,
		SenderName:      "系统管理员",
		Title:           "维护补偿",
		Body:            "感谢支持",
		Attachment: store.MailAttachment{
			Exp:     500,
			Gold:    1000,
			ItemID:  412,
			ItemQty: 1,
		},
		StartsAt:              now.Add(-time.Minute),
		ExpiresAt:             now.Add(24 * time.Hour),
		EligibleCreatedBefore: nil,
		CreatedBy:             "gm",
	})
	if err != nil {
		t.Fatalf("CreateLiveOpsMail: %v", err)
	}

	// Review Focus #2: freeCarrySlots == 0 must return ErrInventoryFull without marking claimed.
	if _, err := repo.ClaimCharacterMail(ctx, charA, mail.ID, 0); !errors.Is(err, store.ErrInventoryFull) {
		t.Fatalf("ClaimCharacterMail(freeCarrySlots=0) = %v, want ErrInventoryFull", err)
	}

	// Retry with freeCarrySlots == 1 must succeed.
	claimRes, err := repo.ClaimCharacterMail(ctx, charA, mail.ID, 1)
	if err != nil {
		t.Fatalf("ClaimCharacterMail(freeCarrySlots=1) failed: %v", err)
	}
	if claimRes.Attachment.ItemID != 412 || claimRes.Attachment.ItemQty != 1 || claimRes.Attachment.Gold != 1000 {
		t.Fatalf("unexpected claim attachment: %+v", claimRes.Attachment)
	}

	// Review Focus #1: second character on the same account must get ErrMailAlreadyClaimed.
	if _, err := repo.ClaimCharacterMail(ctx, charB, mail.ID, 5); !errors.Is(err, store.ErrMailAlreadyClaimed) {
		t.Fatalf("second char ClaimCharacterMail = %v, want ErrMailAlreadyClaimed", err)
	}

	// ListCharacterMails for charB must reflect account-level claimed state.
	mailsB, _, err := repo.ListCharacterMails(ctx, charB, now, 20)
	if err != nil {
		t.Fatalf("ListCharacterMails(charB): %v", err)
	}
	if len(mailsB) != 1 || !mailsB[0].Claimed {
		t.Fatalf("expected charB to see mail as claimed=true, got %+v", mailsB)
	}
}
