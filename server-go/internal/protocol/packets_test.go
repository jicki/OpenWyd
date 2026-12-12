package protocol

import (
	"bytes"
	"encoding/binary"
	"errors"
	"testing"
)

func TestLayoutConstantsMatchCppBasedef(t *testing.T) {
	checks := []struct {
		name string
		got  int
		want int
	}{
		{"HeaderSize", HeaderSize, 12},
		{"ItemSize", ItemSize, 8},
		{"ScoreSize", ScoreSize, 48},
		{"MobSize", MobSize, 1040},
		{"MobExtraSize", MobExtraSize, 552},
		{"AffectSize", AffectSize, 8},
		{"QuestSize", QuestSize, 56},
		{"SelCharSize", SelCharSize, 904},
		{"GuildInfoSize", GuildInfoSize, 60},
		{"AccountInfoSize", AccountInfoSize, 216},
		{"AccountFileSize", AccountFileSize, 8792},
		{"MaxMessageSize", MaxMessageSize, 8192},
		{"AccountLoginPacketSize", AccountLoginPacketSize, 116},
		{"DBCNFAccountLoginPacketSize", DBCNFAccountLoginPacketSize, 1992},
		{"CreateCharacterPacketSize", CreateCharacterPacketSize, 48},
		{"CharacterLoginPacketSize", CharacterLoginPacketSize, 20},
		{"DBSaveMobPacketSize", DBSaveMobPacketSize, 2936},
		{"SavingQuitPacketSize", SavingQuitPacketSize, 2960},
		{"GuildInfoPacketSize", GuildInfoPacketSize, 76},
	}
	for _, tc := range checks {
		if tc.got != tc.want {
			t.Errorf("%s = %d, want %d", tc.name, tc.got, tc.want)
		}
	}

	if InitCode != 0x1F11F311 {
		t.Errorf("InitCode = 0x%08X, want 0x1F11F311", InitCode)
	}

	opcodes := []struct {
		name string
		got  uint16
		want uint16
	}{
		{"OpAccountLogin", OpAccountLogin, 0x020D},
		{"OpDBAccountLogin", OpDBAccountLogin, 0x0803},
		{"OpDBCNFAccountLogin", OpDBCNFAccountLogin, 0x0416},
		{"OpDBCreateCharacter", OpDBCreateCharacter, 0x0802},
		{"OpDBCharacterLogin", OpDBCharacterLogin, 0x0804},
		{"OpDBSaveMob", OpDBSaveMob, 0x0807},
		{"OpSavingQuit", OpSavingQuit, 0x0806},
		{"OpGuildInfo", OpGuildInfo, 0x0E13},
	}
	for _, tc := range opcodes {
		if tc.got != tc.want {
			t.Errorf("%s = 0x%04X, want 0x%04X", tc.name, tc.got, tc.want)
		}
	}
}

func TestWin1252CStringPreservationAndNullTruncation(t *testing.T) {
	// Windows-1252 bytes: "Ação€" = 0x41, 0xE7, 0xE3, 0x6F, 0x80
	// Followed by NUL and dirty trailing bytes that must be ignored on decode.
	raw := []byte{0x41, 0xE7, 0xE3, 0x6F, 0x80, 0x00, 0x58, 0x59, 0x5A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}
	decoded := DecodeWin1252CString(raw)
	if decoded != "Ação€" {
		t.Fatalf("DecodeWin1252CString = %q, want %q", decoded, "Ação€")
	}

	var encoded [16]byte
	EncodeWin1252CString(encoded[:], decoded)
	want := []byte{0x41, 0xE7, 0xE3, 0x6F, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}
	if !bytes.Equal(encoded[:], want) {
		t.Fatalf("EncodeWin1252CString = %x, want %x", encoded[:], want)
	}

	// Verify every non-null single byte 0x01..0xFF round-trips losslessly.
	for b := 1; b <= 0xFF; b++ {
		in := []byte{byte(b), 0x00}
		s := DecodeWin1252CString(in)
		var out [2]byte
		EncodeWin1252CString(out[:], s)
		if out[0] != byte(b) || out[1] != 0x00 {
			t.Fatalf("byte 0x%02X did not round-trip: got 0x%02X 0x%02X", b, out[0], out[1])
		}
	}

	// Embedded NUL in Go string truncates output.
	var trunc [8]byte
	EncodeWin1252CString(trunc[:], "AB\x00CD")
	if !bytes.Equal(trunc[:], []byte{'A', 'B', 0, 0, 0, 0, 0, 0}) {
		t.Fatalf("embedded NUL did not truncate: %x", trunc[:])
	}
}

func TestAccountLoginPacketEncodeDecode(t *testing.T) {
	// Decode directly from the C++ golden plaintext vector.
	pkt, err := DecodeAccountLogin(goldenAccountLoginRaw)
	if err != nil {
		t.Fatalf("DecodeAccountLogin failed: %v", err)
	}
	if pkt.Header.Size != AccountLoginPacketSize {
		t.Fatalf("Size = %d, want %d", pkt.Header.Size, AccountLoginPacketSize)
	}
	if pkt.Header.Type != OpAccountLogin {
		t.Fatalf("Type = 0x%04X, want 0x%04X", pkt.Header.Type, OpAccountLogin)
	}
	if pkt.Header.ID != 0x0042 || pkt.Header.ClientTick != 0xCAFEBABE {
		t.Fatalf("Header ID/Tick mismatch: %+v", pkt.Header)
	}
	if pkt.AccountPassword != "secret123" || pkt.AccountName != "HEROTEST" {
		t.Fatalf("credentials mismatch: user=%q pass=%q", pkt.AccountName, pkt.AccountPassword)
	}
	if pkt.ClientVersion != 7690 || pkt.DBNeedSave != 1 {
		t.Fatalf("version/save mismatch: ver=%d save=%d", pkt.ClientVersion, pkt.DBNeedSave)
	}
	wantAdapter := [4]int32{0x11223344, 0x55667788, 0x01020304, 0x05060708}
	if pkt.AdapterName != wantAdapter {
		t.Fatalf("AdapterName = %x, want %x", pkt.AdapterName, wantAdapter)
	}

	// Re-encode and compare payload bytes [4:] against C++ golden vector.
	raw, err := EncodeAccountLogin(pkt)
	if err != nil {
		t.Fatalf("EncodeAccountLogin failed: %v", err)
	}
	if len(raw) != AccountLoginPacketSize {
		t.Fatalf("encoded len = %d, want %d", len(raw), AccountLoginPacketSize)
	}
	if !bytes.Equal(raw[4:], goldenAccountLoginRaw[4:]) {
		t.Fatalf("re-encoded AccountLogin payload differs from C++ golden bytes")
	}

	// Also verify OpDBAccountLogin (0x0803) is accepted.
	pkt.Header.Type = OpDBAccountLogin
	dbRaw, err := EncodeAccountLogin(pkt)
	if err != nil {
		t.Fatalf("EncodeAccountLogin(DB) failed: %v", err)
	}
	dbPkt, err := DecodeDBAccountLogin(dbRaw)
	if err != nil {
		t.Fatalf("DecodeDBAccountLogin failed: %v", err)
	}
	if dbPkt.Header.Type != OpDBAccountLogin || dbPkt.AccountName != "HEROTEST" {
		t.Fatalf("unexpected DBAccountLogin decoded: %+v", dbPkt)
	}

	// Reject wrong size and wrong opcode.
	if _, err := DecodeAccountLogin(dbRaw[:100]); !errors.Is(err, ErrPacketSize) {
		t.Fatalf("expected ErrPacketSize, got %v", err)
	}
	badOp := append([]byte(nil), dbRaw...)
	binary.LittleEndian.PutUint16(badOp[4:6], OpGuildInfo)
	if _, err := DecodeAccountLogin(badOp); !errors.Is(err, ErrPacketOpcode) {
		t.Fatalf("expected ErrPacketOpcode, got %v", err)
	}
}

func TestDBCNFAccountLoginEncodeDecode(t *testing.T) {
	in := DBCNFAccountLoginPacket{
		Header:      Header{Type: OpDBCNFAccountLogin, ID: 12, ClientTick: 42},
		SecretCode:  "SEC01",
		Coin:        1234567,
		AccountName: "DEMO01",
		SSN1:        111,
		SSN2:        222,
	}
	in.SelChar.SPX[0] = 2100
	in.SelChar.SPY[0] = 2100
	in.SelChar.MobName[0] = "João"
	in.SelChar.Score[0] = Score{
		Level: 399, Ac: 500, Damage: 320, Merchant: 1, AttackRun: 0x26,
		MaxHp: 9000, MaxMp: 4500, Hp: 8800, Mp: 4400,
		Str: 100, Int: 200, Dex: 300, Con: 400,
		Special: [4]uint16{10, 20, 30, 40},
	}
	in.SelChar.Equip[0][6] = Item{Index: 811, Effects: [3]ItemEffect{{Effect: 43, Value: 9}}}
	in.SelChar.Guild[0] = 77
	in.SelChar.Coin[0] = 50000
	in.SelChar.Exp[0] = 4000000000
	in.Cargo[0] = Item{Index: 413, Effects: [3]ItemEffect{{Effect: 61, Value: 10}}}
	in.Cargo[127] = Item{Index: 412, Effects: [3]ItemEffect{{Effect: 61, Value: 5}}}

	raw, err := EncodeDBCNFAccountLogin(in)
	if err != nil {
		t.Fatalf("EncodeDBCNFAccountLogin failed: %v", err)
	}
	if len(raw) != DBCNFAccountLoginPacketSize {
		t.Fatalf("len = %d, want %d", len(raw), DBCNFAccountLoginPacketSize)
	}

	// Verify exact C++ field offsets (including 4B alignment pad before SelChar).
	if got := binary.LittleEndian.Uint16(raw[32:34]); got != 2100 {
		t.Fatalf("SelChar.SPX[0] at offset 32 = %d, want 2100", got)
	}
	if got := int32(binary.LittleEndian.Uint32(raw[1960:1964])); got != 1234567 {
		t.Fatalf("Coin at offset 1960 = %d, want 1234567", got)
	}
	if got := int32(binary.LittleEndian.Uint32(raw[1984:1988])); got != 222 {
		t.Fatalf("SSN2 at offset 1984 = %d, want 222", got)
	}

	out, err := DecodeDBCNFAccountLogin(raw)
	if err != nil {
		t.Fatalf("DecodeDBCNFAccountLogin failed: %v", err)
	}
	if out.SelChar.MobName[0] != "João" || out.SelChar.Exp[0] != 4000000000 || out.Cargo[127].Index != 412 {
		t.Fatalf("round-trip mismatch: %+v", out)
	}
	if out.AccountName != "DEMO01" || out.Coin != 1234567 || out.SSN1 != 111 || out.SSN2 != 222 {
		t.Fatalf("account fields mismatch: %+v", out)
	}
}

func TestCreateAndLoginCharacterPackets(t *testing.T) {
	ccIn := DBCreateCharacterPacket{
		Header:         Header{Type: OpDBCreateCharacter, ID: 9, ClientTick: 777},
		Slot:           1,
		MobName:        "Héroi",
		MobClass:       2,
		IsDivina:       true,
		DivinaTimer:    3600,
		DivinaEndTimer: 7200,
	}
	ccRaw, err := EncodeDBCreateCharacter(ccIn)
	if err != nil {
		t.Fatalf("EncodeDBCreateCharacter failed: %v", err)
	}
	if len(ccRaw) != CreateCharacterPacketSize {
		t.Fatalf("len = %d, want %d", len(ccRaw), CreateCharacterPacketSize)
	}
	if ccRaw[36] != 1 {
		t.Fatalf("isDivina at offset 36 = %d, want 1", ccRaw[36])
	}
	if got := int32(binary.LittleEndian.Uint32(ccRaw[40:44])); got != 3600 {
		t.Fatalf("DivinaTimer at offset 40 = %d, want 3600", got)
	}
	ccOut, err := DecodeDBCreateCharacter(ccRaw)
	if err != nil {
		t.Fatalf("DecodeDBCreateCharacter failed: %v", err)
	}
	if ccOut.MobName != "Héroi" || ccOut.Slot != 1 || ccOut.MobClass != 2 || !ccOut.IsDivina || ccOut.DivinaEndTimer != 7200 {
		t.Fatalf("CreateCharacter round-trip mismatch: %+v", ccOut)
	}

	// CharacterLogin: verify against C++ golden bytes.
	clOut, err := DecodeDBCharacterLogin(goldenCharLoginRaw)
	if err != nil {
		t.Fatalf("DecodeDBCharacterLogin failed: %v", err)
	}
	if clOut.Header.ID != 7 || clOut.Slot != 2 || clOut.Force != 1 {
		t.Fatalf("CharacterLogin mismatch: %+v", clOut)
	}
	clRaw, err := EncodeDBCharacterLogin(clOut)
	if err != nil {
		t.Fatalf("EncodeDBCharacterLogin failed: %v", err)
	}
	if !bytes.Equal(clRaw[4:], goldenCharLoginRaw[4:]) {
		t.Fatalf("CharacterLogin re-encode differs from C++ golden bytes")
	}
}

func TestDBSaveMobSavingQuitAndGuildInfoPackets(t *testing.T) {
	// DBSaveMob (2936 B)
	saveIn := DBSaveMobPacket{
		Header:        Header{Type: OpDBSaveMob, ID: 3, ClientTick: 999},
		Slot:          2,
		Coin:          987654,
		AccountName:   "SAVETEST",
		Export:        1,
		Donate:        500,
		VemProEternal: 1,
		PartyPassword: "123456",
		QuestDiaria: Quest{
			IndexQuest: 4, Nivel: 200, IdMob1: 101, QtdMob1: 50,
			ExpReward: 100000, GoldReward: 50000,
			LastTimeQuest: 1700000000, MobCount1: 25,
		},
	}
	saveIn.Mob.MobName = "Guerrã"
	saveIn.Mob.Exp = 1234567890123
	saveIn.Mob.CurrentScore.Level = 355
	saveIn.Mob.CurrentKill = 11
	saveIn.Mob.TotalKill = 222
	saveIn.Cargo[119] = Item{Index: 3172, Effects: [3]ItemEffect{{Effect: 43, Value: 7}}}
	saveIn.ShortSkill[0] = 5
	saveIn.Extra[0] = 0xAA
	saveIn.Extra[MobExtraSize-1] = 0x55
	saveIn.Affect[31] = Affect{Type: 12, Value: 3, Level: 100, Time: 600}

	saveRaw, err := EncodeDBSaveMob(saveIn)
	if err != nil {
		t.Fatalf("EncodeDBSaveMob failed: %v", err)
	}
	if len(saveRaw) != DBSaveMobPacketSize {
		t.Fatalf("DBSaveMob len = %d, want %d", len(saveRaw), DBSaveMobPacketSize)
	}
	// Spot-check critical C++ offsets.
	if got := int32(binary.LittleEndian.Uint32(saveRaw[2052:2056])); got != 1 {
		t.Fatalf("Export at offset 2052 = %d, want 1", got)
	}
	if got := int64(binary.LittleEndian.Uint64(saveRaw[2880+40 : 2880+48])); got != 1700000000 {
		t.Fatalf("QuestDiaria.LastTimeQuest at offset 2920 = %d, want 1700000000", got)
	}
	saveOut, err := DecodeDBSaveMob(saveRaw)
	if err != nil {
		t.Fatalf("DecodeDBSaveMob failed: %v", err)
	}
	if saveOut.Mob.MobName != "Guerrã" || saveOut.Mob.Exp != 1234567890123 || saveOut.PartyPassword != "123456" || saveOut.Extra[MobExtraSize-1] != 0x55 {
		t.Fatalf("DBSaveMob round-trip mismatch")
	}

	// SavingQuit (2960 B)
	quitIn := SavingQuitPacket{
		Header:        Header{Type: OpSavingQuit, ID: 4, ClientTick: 1001},
		Slot:          3,
		Mob:           saveIn.Mob,
		Cargo:         saveIn.Cargo,
		Coin:          111222,
		ShortSkill:    saveIn.ShortSkill,
		AccountName:   "QUITTEST",
		Extra:         saveIn.Extra,
		Affect:        saveIn.Affect,
		Donate:        777,
		VemProEternal: 2,
		PartyPassword: "ABCDEF",
		IsNewbieRe:    1,
		QuestDiaria:   saveIn.QuestDiaria,
		BlockPass:     "LOCKED",
		IsBlocked:     true,
	}
	quitRaw, err := EncodeSavingQuit(quitIn)
	if err != nil {
		t.Fatalf("EncodeSavingQuit failed: %v", err)
	}
	if len(quitRaw) != SavingQuitPacketSize {
		t.Fatalf("SavingQuit len = %d, want %d", len(quitRaw), SavingQuitPacketSize)
	}
	if quitRaw[2952] != 1 {
		t.Fatalf("IsBlocked at offset 2952 = %d, want 1", quitRaw[2952])
	}
	quitOut, err := DecodeSavingQuit(quitRaw)
	if err != nil {
		t.Fatalf("DecodeSavingQuit failed: %v", err)
	}
	if quitOut.AccountName != "QUITTEST" || quitOut.IsNewbieRe != 1 || quitOut.BlockPass != "LOCKED" || !quitOut.IsBlocked {
		t.Fatalf("SavingQuit round-trip mismatch: %+v", quitOut)
	}

	// DBSavingQuit (32 B, DB -> Game)
	dbQuitIn := DBSavingQuitPacket{
		Header:      Header{Type: OpDBSavingQuit, ID: 17, ClientTick: 0},
		AccountName: "BANNEDUSER",
		Mode:        1,
	}
	dbQuitRaw := EncodeDBSavingQuit(dbQuitIn)
	if len(dbQuitRaw) != DBSavingQuitPacketSize {
		t.Fatalf("DBSavingQuit len = %d, want %d", len(dbQuitRaw), DBSavingQuitPacketSize)
	}
	dbQuitOut, err := DecodeDBSavingQuit(dbQuitRaw)
	if err != nil {
		t.Fatalf("DecodeDBSavingQuit failed: %v", err)
	}
	if dbQuitOut.Header.Type != OpDBSavingQuit || dbQuitOut.Header.ID != 17 || dbQuitOut.AccountName != "BANNEDUSER" || dbQuitOut.Mode != 1 {
		t.Fatalf("DBSavingQuit round-trip mismatch: %+v", dbQuitOut)
	}

	// GuildInfo (76 B)
	guildIn := GuildInfoPacket{
		Header: Header{Size: GuildInfoPacketSize, Type: OpGuildInfo, ID: 0, ClientTick: 55},
		Guild:  1024,
		GuildInfo: GuildInfo{
			Fame:          350,
			SubLeaderName: [3]string{"SubUm", "SubDois", "SubTrês"},
			Clan:          7,
			Citizen:       1,
			Sub1:          1,
			Sub2:          1,
			Sub3:          0,
			Nivel:         5,
		},
	}
	guildRaw, err := EncodeGuildInfo(guildIn)
	if err != nil {
		t.Fatalf("EncodeGuildInfo failed: %v", err)
	}
	if len(guildRaw) != GuildInfoPacketSize {
		t.Fatalf("GuildInfo len = %d, want %d", len(guildRaw), GuildInfoPacketSize)
	}
	if got := int32(binary.LittleEndian.Uint32(guildRaw[72:76])); got != 5 {
		t.Fatalf("GuildInfo.Nivel at offset 72 = %d, want 5", got)
	}
	guildOut, err := DecodeGuildInfo(guildRaw)
	if err != nil {
		t.Fatalf("DecodeGuildInfo failed: %v", err)
	}
	if guildOut != guildIn {
		t.Fatalf("GuildInfo round-trip mismatch:\n got: %+v\nwant: %+v", guildOut, guildIn)
	}

	// AccountInfo (216 B) round-trip
	accIn := AccountInfo{
		AccountName:  "TESTACC",
		AccountPass:  "PASS123",
		RealName:     "José Silva",
		SSN1:         12345,
		SSN2:         67890,
		Email:        "jose@example.com",
		Telephone:    "555-0100",
		Address:      "Rua São Paulo, 100",
		NumericToken: "987654",
		Year:         126,
		YearDay:      200,
	}
	var accBuf [AccountInfoSize]byte
	EncodeAccountInfo(accBuf[:], accIn)
	accOut := DecodeAccountInfo(accBuf[:])
	if accOut != accIn {
		t.Fatalf("AccountInfo round-trip mismatch:\n got: %+v\nwant: %+v", accOut, accIn)
	}
}

func TestUTF8ChineseCharacterNameRoundTrip(t *testing.T) {
	for _, name := range []string{"龙战神", "测试战士", "剑圣1", "五字中文名"} {
		raw, err := EncodeDBCreateCharacter(DBCreateCharacterPacket{
			Header:   Header{Type: OpDBCreateCharacter, ID: 7, ClientTick: 100},
			Slot:     0,
			MobName:  name,
			MobClass: 4,
		})
		if err != nil {
			t.Fatalf("EncodeDBCreateCharacter(%q): %v", name, err)
		}
		out, err := DecodeDBCreateCharacter(raw)
		if err != nil {
			t.Fatalf("DecodeDBCreateCharacter(%q): %v", name, err)
		}
		if out.MobName != name {
			t.Fatalf("Chinese MobName round-trip got %q, want %q", out.MobName, name)
		}
	}
}
