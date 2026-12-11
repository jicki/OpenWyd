package savefmt_test

import (
	"bytes"
	"crypto/sha256"
	"encoding/binary"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"testing"

	"openwyd/server-go/internal/protocol"
	"openwyd/server-go/internal/savefmt"
)

func repoRootPath(t *testing.T, rel ...string) string {
	t.Helper()
	parts := append([]string{"..", "..", ".."}, rel...)
	return filepath.Join(parts...)
}

func TestParseAndMarshalRealAdminAccountFileByteExact(t *testing.T) {
	adminPath := repoRootPath(t, "Servidor", "Data", "DBSrv", "account", "A", "admin")
	orig, err := os.ReadFile(adminPath)
	if err != nil {
		t.Fatalf("read real admin account file %q: %v", adminPath, err)
	}
	if len(orig) != savefmt.AccountFileSize {
		t.Fatalf("unexpected admin file size: got %d, want %d", len(orig), savefmt.AccountFileSize)
	}

	af, err := savefmt.ParseAccountFile(orig)
	if err != nil {
		t.Fatalf("ParseAccountFile failed: %v", err)
	}

	if !strings.EqualFold(af.Info.AccountName, "ADMIN") {
		t.Errorf("AccountName = %q, want case-insensitive match for ADMIN", af.Info.AccountName)
	}
	if af.Info.AccountPass != "admin" {
		t.Errorf("AccountPass = %q, want %q", af.Info.AccountPass, "admin")
	}
	if af.Info.NumericToken != "0000" {
		t.Errorf("NumericToken = %q, want %q", af.Info.NumericToken, "0000")
	}

	wantChars := [4]string{"TKTeste", "FMTeste", "BMTeste", "HTTeste"}
	for i, wantName := range wantChars {
		if af.Char[i].MobName != wantName {
			t.Errorf("Char[%d].MobName = %q, want %q", i, af.Char[i].MobName, wantName)
		}
		if len(af.Char[i].Equip) != 18 {
			t.Errorf("len(Char[%d].Equip) = %d, want 18", i, len(af.Char[i].Equip))
		}
		if len(af.Char[i].Carry) != 64 {
			t.Errorf("len(Char[%d].Carry) = %d, want 64", i, len(af.Char[i].Carry))
		}
	}
	if !af.ReceivedItem {
		t.Errorf("ReceivedItem = false, want true")
	}
	if af.QuestDiaria.IndexQuest != 1 {
		t.Errorf("QuestDiaria.IndexQuest = %d, want 1", af.QuestDiaria.IndexQuest)
	}

	roundtrip, err := af.MarshalBinary()
	if err != nil {
		t.Fatalf("MarshalBinary failed: %v", err)
	}
	if len(roundtrip) != savefmt.AccountFileSize {
		t.Fatalf("roundtrip length = %d, want %d", len(roundtrip), savefmt.AccountFileSize)
	}
	if !bytes.Equal(orig, roundtrip) {
		for i := range orig {
			if orig[i] != roundtrip[i] {
				t.Fatalf("roundtrip mismatch at byte offset %d: got 0x%02x, want 0x%02x", i, roundtrip[i], orig[i])
			}
		}
	}
	if sha256.Sum256(orig) != sha256.Sum256(roundtrip) {
		t.Fatalf("SHA-256 mismatch after roundtrip")
	}
}

func TestParseAccountFileRejectsTruncatedInput(t *testing.T) {
	cases := []struct {
		name string
		size int
	}{
		{"empty", 0},
		{"header_only", 216},
		{"one_byte_short", savefmt.AccountFileSize - 1},
		{"one_byte_over", savefmt.AccountFileSize + 1},
	}

	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			raw := make([]byte, tc.size)
			if _, err := savefmt.ParseAccountFile(raw); err == nil {
				t.Fatalf("ParseAccountFile(len=%d) succeeded, want error", tc.size)
			}
		})
	}
}

func TestParseAccountFilePreservesWindows1252Characters(t *testing.T) {
	raw := make([]byte, savefmt.AccountFileSize)

	// Raw WINDOWS-1252 byte sequences:
	// "João" -> 0x4A 0x6F 0xE3 0x6F
	// "€uro" -> 0x80 0x75 0x72 0x6F
	// "São Paulo" -> 'S', 0xE3, 'o', ' ', 'P', 'a', 'u', 'l', 'o'
	// "Açúcar" -> 'A', 0xE7, 0xFA, 'c', 'a', 'r'
	// "“Ç€”" -> 0x93, 0xC7, 0x80, 0x94
	accBytes := []byte{'J', 'o', 0xE3, 'o'}
	realNameBytes := []byte{'S', 0xE3, 'o', ' ', 'P', 'a', 'u', 'l', 'o'}
	mobNameBytes := []byte{0x80, 'u', 'r', 'o', '_', 0xE9, 0xFC}
	partyPassBytes := []byte{'A', 0xE7, 0xFA, 'c', 'a', 'r'} // full 6-byte non-NUL-terminated buffer
	blockPassBytes := []byte{0x93, 0xC7, 0x80, 0x94}

	copy(raw[0:16], accBytes)
	copy(raw[28:52], realNameBytes)
	copy(raw[216:232], mobNameBytes)
	copy(raw[8644:8650], partyPassBytes)
	copy(raw[8768:8784], blockPassBytes)

	af, err := savefmt.ParseAccountFile(raw)
	if err != nil {
		t.Fatalf("ParseAccountFile failed: %v", err)
	}

	if af.Info.AccountName != "João" {
		t.Errorf("AccountName = %q, want %q", af.Info.AccountName, "João")
	}
	if af.Info.RealName != "São Paulo" {
		t.Errorf("RealName = %q, want %q", af.Info.RealName, "São Paulo")
	}
	if af.Char[0].MobName != "€uro_éü" {
		t.Errorf("Char[0].MobName = %q, want %q", af.Char[0].MobName, "€uro_éü")
	}
	if af.PartyPassword != "Açúcar" {
		t.Errorf("PartyPassword = %q, want %q", af.PartyPassword, "Açúcar")
	}
	if af.BlockPass != "“Ç€”" {
		t.Errorf("BlockPass = %q, want %q", af.BlockPass, "“Ç€”")
	}

	// Unmodified round-trip must be byte-exact.
	out, err := af.MarshalBinary()
	if err != nil {
		t.Fatalf("MarshalBinary failed: %v", err)
	}
	if !bytes.Equal(raw, out) {
		t.Fatalf("WINDOWS-1252 roundtrip mismatch")
	}

	// Mutating string fields with WINDOWS-1252 UTF-8 must encode to exact CP1252 bytes.
	af.Info.AccountName = "Café€"
	af.Char[1].MobName = "Guimarães"
	mutated, err := af.MarshalBinary()
	if err != nil {
		t.Fatalf("MarshalBinary after mutation failed: %v", err)
	}
	wantAcc := []byte{'C', 'a', 'f', 0xE9, 0x80, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}
	if !bytes.Equal(mutated[0:16], wantAcc) {
		t.Errorf("mutated AccountName bytes = %x, want %x", mutated[0:16], wantAcc)
	}
	char1Off := 216 + protocol.MobSize
	wantChar1 := []byte{'G', 'u', 'i', 'm', 'a', 'r', 0xE3, 'e', 's', 0, 0, 0, 0, 0, 0, 0}
	if !bytes.Equal(mutated[char1Off:char1Off+16], wantChar1) {
		t.Errorf("mutated Char[1].MobName bytes = %x, want %x", mutated[char1Off:char1Off+16], wantChar1)
	}
}

func TestAccountFilePreservesPaddingPostNulAndSupportsMutation(t *testing.T) {
	raw := make([]byte, savefmt.AccountFileSize)

	// AccountName with post-NUL garbage bytes.
	copy(raw[0:16], []byte{'T', 'E', 'S', 'T', 0x00, 0xAA, 0xBB, 0xCC})
	// Char[0] alignment pad (28..32) and BaseScore/CurrentScore pads (2..4, 14..16).
	copy(raw[216+28:216+32], []byte{0x11, 0x22, 0x33, 0x44})
	copy(raw[216+44+2:216+44+4], []byte{0x55, 0x66})
	copy(raw[216+44+14:216+44+16], []byte{0x77, 0x88})
	copy(raw[216+92+2:216+92+4], []byte{0x99, 0xAA})
	copy(raw[216+92+14:216+92+16], []byte{0xBB, 0xCC})
	// PadAfterAffect (6428..6432).
	copy(raw[6428:6432], []byte{0xDE, 0xAD, 0xBE, 0xEF})
	// PadBeforeQuest (8705..8712).
	copy(raw[8705:8712], []byte{1, 2, 3, 4, 5, 6, 7})
	// QuestDiaria trailing pad (8712+54..8712+56).
	copy(raw[8766:8768], []byte{0xFE, 0xED})
	// RawTail (8785..8792).
	copy(raw[8785:8792], []byte{0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7})

	origCopy := append([]byte(nil), raw...)
	af, err := savefmt.ParseAccountFile(raw)
	if err != nil {
		t.Fatalf("ParseAccountFile failed: %v", err)
	}
	// Mutating caller's input buffer must not affect parsed AccountFile.
	raw[0] = 'X'
	raw[8785] = 0x00

	out, err := af.MarshalBinary()
	if err != nil {
		t.Fatalf("MarshalBinary failed: %v", err)
	}
	if !bytes.Equal(origCopy, out) {
		t.Fatalf("expected byte-exact roundtrip with non-zero padding and post-NUL bytes")
	}

	// Mutate structured fields and verify they serialize at exact LP64 offsets while padding remains intact.
	af.Info.AccountName = "NEWACC"
	af.Char[0].BaseScore.Level = 399
	af.Cargo[0] = protocol.Item{Index: 413, Effects: [3]protocol.ItemEffect{{Effect: 43, Value: 9}}}
	af.Coin = 123456789
	af.Donate = 4200
	af.IsBlocked = true
	af.BlockPass = "LOCK99"

	mut, err := af.MarshalBinary()
	if err != nil {
		t.Fatalf("MarshalBinary after mutation failed: %v", err)
	}
	if got := protocol.DecodeWin1252CString(mut[0:16]); got != "NEWACC" {
		t.Errorf("mutated AccountName = %q, want NEWACC", got)
	}
	if got := int16(binary.LittleEndian.Uint16(mut[216+44 : 216+46])); got != 399 {
		t.Errorf("mutated Char[0].BaseScore.Level = %d, want 399", got)
	}
	if got := protocol.DecodeItem(mut[4376:4384]); got != af.Cargo[0] {
		t.Errorf("mutated Cargo[0] = %+v, want %+v", got, af.Cargo[0])
	}
	if got := int32(binary.LittleEndian.Uint32(mut[5336:5340])); got != 123456789 {
		t.Errorf("mutated Coin = %d, want 123456789", got)
	}
	if got := int32(binary.LittleEndian.Uint32(mut[8640:8644])); got != 4200 {
		t.Errorf("mutated Donate = %d, want 4200", got)
	}
	if mut[8784] != 1 {
		t.Errorf("mutated IsBlocked byte = %d, want 1", mut[8784])
	}
	if got := protocol.DecodeWin1252CString(mut[8768:8784]); got != "LOCK99" {
		t.Errorf("mutated BlockPass = %q, want LOCK99", got)
	}
	// Untouched padding bytes must still be preserved.
	if !bytes.Equal(mut[6428:6432], []byte{0xDE, 0xAD, 0xBE, 0xEF}) {
		t.Errorf("PadAfterAffect corrupted: %x", mut[6428:6432])
	}
	if !bytes.Equal(mut[8785:8792], []byte{0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7}) {
		t.Errorf("RawTail corrupted: %x", mut[8785:8792])
	}
}

func TestParseAndMarshalRealGuildInfoTableByteExact(t *testing.T) {
	guildPath := repoRootPath(t, "Servidor", "Data", "Common", "GuildInfo")
	orig, err := os.ReadFile(guildPath)
	if err != nil {
		t.Fatalf("read real GuildInfo file %q: %v", guildPath, err)
	}
	wantSize := 65536 * savefmt.GuildInfoRecordSize
	if len(orig) != wantSize {
		t.Fatalf("unexpected GuildInfo size: got %d, want %d", len(orig), wantSize)
	}

	entries, err := savefmt.ParseGuildInfoTable(orig)
	if err != nil {
		t.Fatalf("ParseGuildInfoTable failed: %v", err)
	}
	if len(entries) != 65536 {
		t.Fatalf("len(entries) = %d, want 65536", len(entries))
	}

	// Spot-check real guild records observed in Servidor/Data/Common/GuildInfo.
	if entries[3].Fame != 300 {
		t.Errorf("Guild[3].Fame = %d, want 300", entries[3].Fame)
	}
	if entries[5].SubLeaderName[0] != "TheKING" {
		t.Errorf("Guild[5].SubLeaderName[0] = %q, want %q", entries[5].SubLeaderName[0], "TheKING")
	}
	if entries[6].Fame != 200 || entries[6].SubLeaderName[0] != "DEV" {
		t.Errorf("Guild[6] = {Fame:%d Sub0:%q}, want {Fame:200 Sub0:\"DEV\"}", entries[6].Fame, entries[6].SubLeaderName[0])
	}
	if entries[17].Pad != 1 {
		t.Errorf("Guild[17].Pad = %d, want 1", entries[17].Pad)
	}

	roundtrip, err := savefmt.MarshalGuildInfoTable(entries)
	if err != nil {
		t.Fatalf("MarshalGuildInfoTable failed: %v", err)
	}
	if len(roundtrip) != len(orig) {
		t.Fatalf("roundtrip length = %d, want %d", len(roundtrip), len(orig))
	}
	if !bytes.Equal(orig, roundtrip) {
		for i := range orig {
			if orig[i] != roundtrip[i] {
				t.Fatalf("GuildInfo roundtrip mismatch at offset %d (guild %d, field off %d): got 0x%02x, want 0x%02x",
					i, i/savefmt.GuildInfoRecordSize, i%savefmt.GuildInfoRecordSize, roundtrip[i], orig[i])
			}
		}
	}
	if sha256.Sum256(orig) != sha256.Sum256(roundtrip) {
		t.Fatalf("GuildInfo SHA-256 mismatch after roundtrip")
	}
}

func TestGuildInfoTableValidationAndMutation(t *testing.T) {
	for _, badSize := range []int{1, 59, 61, 119} {
		if _, err := savefmt.ParseGuildInfoTable(make([]byte, badSize)); err == nil {
			t.Errorf("ParseGuildInfoTable(len=%d) succeeded, want error", badSize)
		}
	}

	entries := []savefmt.GuildInfoEntry{
		{
			GuildID:       0,
			Fame:          150,
			SubLeaderName: [3]string{"João", "Mária", "€lfo"},
			Clan:          7,
			Citizen:       1,
			Sub1:          1,
			Sub2:          0,
			Sub3:          1,
			Nivel:         12,
		},
	}
	raw, err := savefmt.MarshalGuildInfoTable(entries)
	if err != nil {
		t.Fatalf("MarshalGuildInfoTable failed: %v", err)
	}
	if len(raw) != savefmt.GuildInfoRecordSize {
		t.Fatalf("len(raw) = %d, want %d", len(raw), savefmt.GuildInfoRecordSize)
	}

	parsed, err := savefmt.ParseGuildInfoTable(raw)
	if err != nil {
		t.Fatalf("ParseGuildInfoTable failed: %v", err)
	}
	if len(parsed) != 1 {
		t.Fatalf("len(parsed) = %d, want 1", len(parsed))
	}
	got := parsed[0]
	if got.Fame != 150 || got.SubLeaderName != entries[0].SubLeaderName ||
		got.Clan != 7 || got.Citizen != 1 || got.Sub1 != 1 || got.Sub2 != 0 || got.Sub3 != 1 || got.Nivel != 12 {
		t.Errorf("parsed guild mismatch: got %+v, want %+v", got, entries[0])
	}

	// Mutate parsed entry and confirm clean re-serialization.
	parsed[0].Fame = 999
	parsed[0].SubLeaderName[1] = "Álvaro"
	parsed[0].Nivel = 42
	raw2, err := savefmt.MarshalGuildInfoTable(parsed)
	if err != nil {
		t.Fatalf("MarshalGuildInfoTable after mutation failed: %v", err)
	}
	parsed2, err := savefmt.ParseGuildInfoTable(raw2)
	if err != nil {
		t.Fatalf("ParseGuildInfoTable after mutation failed: %v", err)
	}
	if parsed2[0].Fame != 999 || parsed2[0].SubLeaderName[1] != "Álvaro" || parsed2[0].Nivel != 42 {
		t.Errorf("mutated guild mismatch: %+v", parsed2[0])
	}

	// Verify Protocol()/SetProtocol(), ParseGuildInfoRecord, and single-record MarshalBinary.
	pView := parsed2[0].Protocol()
	if pView.Fame != 999 || pView.SubLeaderName[1] != "Álvaro" || pView.Nivel != 42 {
		t.Errorf("Protocol() view mismatch: %+v", pView)
	}
	pView.Fame = 555
	parsed2[0].SetProtocol(pView)
	recBytes, err := parsed2[0].MarshalBinary()
	if err != nil {
		t.Fatalf("GuildInfoEntry.MarshalBinary failed: %v", err)
	}
	recParsed, err := savefmt.ParseGuildInfoRecord(recBytes, 7)
	if err != nil {
		t.Fatalf("ParseGuildInfoRecord failed: %v", err)
	}
	if recParsed.GuildID != 7 || recParsed.Fame != 555 {
		t.Errorf("ParseGuildInfoRecord mismatch: %+v", recParsed)
	}
	if _, err := savefmt.ParseGuildInfoRecord(recBytes[:59], 7); err == nil {
		t.Errorf("ParseGuildInfoRecord(len=59) succeeded, want error")
	}

	// Empty table is valid and round-trips to 0 bytes; oversized table is rejected.
	emptyEntries, err := savefmt.ParseGuildInfoTable(nil)
	if err != nil || len(emptyEntries) != 0 {
		t.Errorf("ParseGuildInfoTable(nil) = (%d, %v), want (0, nil)", len(emptyEntries), err)
	}
	overBuf := make([]byte, (savefmt.GuildInfoTableCount+1)*savefmt.GuildInfoRecordSize)
	if _, err := savefmt.ParseGuildInfoTable(overBuf); err == nil {
		t.Errorf("ParseGuildInfoTable(oversized) succeeded, want error")
	}
}

func TestAccountFileFreshConstructionNilAndConcurrency(t *testing.T) {
	var nilAF *savefmt.AccountFile
	if _, err := nilAF.MarshalBinary(); err == nil {
		t.Fatalf("(*AccountFile)(nil).MarshalBinary() succeeded, want error")
	}

	af := &savefmt.AccountFile{
		Info: protocol.AccountInfo{
			AccountName:  "FRESH01",
			AccountPass:  "s3cr3t",
			NumericToken: "123456",
			Year:         2026,
			YearDay:      345,
		},
		Coin:          77777,
		Donate:        888,
		PartyPassword: "PT99",
		VemProEternal: 12,
		ReceivedItem:  true,
		QuestDiaria: protocol.Quest{
			IndexQuest:    5,
			ExpReward:     10000,
			GoldReward:    5000,
			LastTimeQuest: 1700000000,
			MobCount3:     9,
		},
		BlockPass: "BLK1",
		IsBlocked: true,
	}
	af.ShortSkill[2][15] = 0x7A
	af.Affect[3][31] = protocol.Affect{Type: 4, Value: 2, Level: 10, Time: 3600}
	af.MobExtra[1][0] = 0x02
	af.MobExtra[1][protocol.MobExtraSize-1] = 0xFE
	af.TempKey[0] = 0x5A
	af.TempKey[savefmt.TempKeyLength-1] = 0xA5

	raw, err := af.MarshalBinary()
	if err != nil {
		t.Fatalf("MarshalBinary on fresh AccountFile failed: %v", err)
	}
	parsed, err := savefmt.ParseAccountFile(raw)
	if err != nil {
		t.Fatalf("ParseAccountFile on fresh image failed: %v", err)
	}
	if parsed.Info.AccountName != "FRESH01" || parsed.Coin != 77777 || parsed.Donate != 888 ||
		parsed.PartyPassword != "PT99" || parsed.VemProEternal != 12 || !parsed.ReceivedItem ||
		parsed.QuestDiaria != af.QuestDiaria || parsed.BlockPass != "BLK1" || !parsed.IsBlocked ||
		parsed.ShortSkill[2][15] != 0x7A || parsed.Affect[3][31] != af.Affect[3][31] ||
		parsed.MobExtra[1] != af.MobExtra[1] || parsed.TempKey != af.TempKey {
		t.Fatalf("fresh AccountFile roundtrip mismatch")
	}

	// Concurrent read-only MarshalBinary calls must be data-race free.
	var wg sync.WaitGroup
	for i := 0; i < 8; i++ {
		wg.Add(1)
		go func() {
			defer wg.Done()
			out, err := parsed.MarshalBinary()
			if err != nil {
				t.Errorf("concurrent MarshalBinary error: %v", err)
				return
			}
			if !bytes.Equal(raw, out) {
				t.Errorf("concurrent MarshalBinary mismatch")
			}
		}()
	}
	wg.Wait()
}
