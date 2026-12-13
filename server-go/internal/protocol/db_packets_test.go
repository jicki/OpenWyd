package protocol_test

import (
	"testing"

	"openwyd/server-go/internal/protocol"
)

func TestDBPacketRoundTrips(t *testing.T) {
	delReq := protocol.DBDeleteCharacterPacket{
		Header:   protocol.Header{Type: protocol.OpDBDeleteCharacter, ID: 7},
		Slot:     2,
		MobName:  "OldHero",
		Password: "secret",
	}
	raw, err := protocol.EncodeDBDeleteCharacter(delReq)
	if err != nil {
		t.Fatalf("EncodeDBDeleteCharacter: %v", err)
	}
	if len(raw) != protocol.DeleteCharacterPacketSize {
		t.Fatalf("size=%d want %d", len(raw), protocol.DeleteCharacterPacketSize)
	}
	gotDel, err := protocol.DecodeDBDeleteCharacter(raw)
	if err != nil {
		t.Fatalf("DecodeDBDeleteCharacter: %v", err)
	}
	if gotDel.Slot != 2 || gotDel.MobName != "OldHero" || gotDel.Password != "secret" {
		t.Fatalf("unexpected delete packet: %+v", gotDel)
	}

	var sel protocol.SelChar
	sel.MobName[0] = "HeroOne"
	sel.SPX[0] = 2096
	sel.SPY[0] = 2096
	sel.Exp[0] = 123456
	cnfNew, err := protocol.EncodeDBCNFSelChar(protocol.DBCNFSelCharPacket{
		Header:  protocol.Header{Type: protocol.OpDBCNFNewCharacter, ID: 7},
		SelChar: sel,
	})
	if err != nil {
		t.Fatalf("EncodeDBCNFSelChar: %v", err)
	}
	if len(cnfNew) != protocol.DBCNFSelCharPacketSize {
		t.Fatalf("size=%d want %d", len(cnfNew), protocol.DBCNFSelCharPacketSize)
	}
	gotNew, err := protocol.DecodeDBCNFSelChar(cnfNew)
	if err != nil {
		t.Fatalf("DecodeDBCNFSelChar: %v", err)
	}
	if gotNew.SelChar.MobName[0] != "HeroOne" || gotNew.SelChar.Exp[0] != 123456 {
		t.Fatalf("unexpected selchar: %+v", gotNew.SelChar)
	}

	charLogin := protocol.DBCNFCharacterLoginPacket{
		Header:   protocol.Header{Type: protocol.OpDBCNFCharacterLogin, ID: 7},
		PosX:     2096,
		PosY:     2096,
		Slot:     1,
		ClientID: 7,
		Mob:      protocol.Mob{MobName: "HeroOne", Class: 0, Exp: 9999},
	}
	charLogin.ShortSkill[0] = 5
	charLogin.Affect[0] = protocol.Affect{Type: 34, Value: 2, Level: 1, Time: 600}
	rawCL, err := protocol.EncodeDBCNFCharacterLogin(charLogin)
	if err != nil {
		t.Fatalf("EncodeDBCNFCharacterLogin: %v", err)
	}
	if len(rawCL) != 1728 || protocol.DBCNFCharacterLoginPacketSize != 1728 || protocol.Ext2Size != 360 {
		t.Fatalf("MSG_CNFCharacterLogin LP64 parity mismatch: len=%d const=%d Ext2Size=%d (want 1728/1728/360)",
			len(rawCL), protocol.DBCNFCharacterLoginPacketSize, protocol.Ext2Size)
	}
	gotCL, err := protocol.DecodeDBCNFCharacterLogin(rawCL)
	if err != nil {
		t.Fatalf("DecodeDBCNFCharacterLogin: %v", err)
	}
	if gotCL.Header.Size != 1728 || gotCL.Mob.MobName != "HeroOne" || gotCL.Slot != 1 || gotCL.ShortSkill[0] != 5 || gotCL.Affect[0].Type != 34 {
		t.Fatalf("unexpected charLogin: %+v", gotCL)
	}

	rankReq := protocol.UpdateExpRankingPacket{
		Header: protocol.Header{Type: protocol.OpUpdateExpRanking, ID: 3},
		RankInfo: protocol.Ranking{
			Name:        "TopHero",
			Value:       987654321,
			ClassMaster: 2,
			Level:       400,
			Class:       1,
			GuildIndex:  10,
			Clan:        7,
		},
	}
	rawRank, err := protocol.EncodeUpdateExpRanking(rankReq)
	if err != nil {
		t.Fatalf("EncodeUpdateExpRanking: %v", err)
	}
	if len(rawRank) != 72 || protocol.UpdateExpRankingPacketSize != 72 || protocol.RankingStructSize != 60 || protocol.SendExpRankingPacketSize != 196 {
		t.Fatalf("Ranking LP64 parity mismatch: len=%d UpdateExpRanking=%d Ranking=%d SendExpRanking=%d (want 72/72/60/196)",
			len(rawRank), protocol.UpdateExpRankingPacketSize, protocol.RankingStructSize, protocol.SendExpRankingPacketSize)
	}
	// Verify RankInfo starts at offset 12 (packed STRUCT_RANKING, no 4-byte gap after 12-byte header).
	if gotName := protocol.DecodeWin1252CString(rawRank[12 : 12+protocol.RankingNameLen]); gotName != "TopHero" {
		t.Fatalf("RankInfo.Name at offset 12 = %q, want %q", gotName, "TopHero")
	}
	gotRank, err := protocol.DecodeUpdateExpRanking(rawRank)
	if err != nil {
		t.Fatalf("DecodeUpdateExpRanking: %v", err)
	}
	if gotRank.RankInfo.Name != "TopHero" || gotRank.RankInfo.Value != 987654321 || gotRank.RankInfo.Level != 400 {
		t.Fatalf("unexpected ranking: %+v", gotRank.RankInfo)
	}

	var buf [16]byte
	protocol.EncodeWin1252CStringNULSafe(buf[:], "ABCDEFGHIJKLMNOPQR")
	if buf[15] != 0 {
		t.Fatalf("expected trailing NUL in buf[15], got 0x%02x", buf[15])
	}
}

func TestDBCNFCharacterLoginWydeTrailer(t *testing.T) {
	pkt := protocol.DBCNFCharacterLoginPacket{
		Header:   protocol.Header{Type: protocol.OpDBCNFCharacterLogin, ID: 9},
		PosX:     2100,
		PosY:     2100,
		Slot:     0,
		ClientID: 9,
		Mob:      protocol.Mob{MobName: "WarriorOne", Class: 4},
	}
	pkt.SetExt2WydeExtra(2, 1, 45)

	raw, err := protocol.EncodeDBCNFCharacterLogin(pkt)
	if err != nil {
		t.Fatalf("EncodeDBCNFCharacterLogin: %v", err)
	}
	if len(raw) != 1728 {
		t.Fatalf("len(raw) = %d, want 1728", len(raw))
	}

	got, err := protocol.DecodeDBCNFCharacterLogin(raw)
	if err != nil {
		t.Fatalf("DecodeDBCNFCharacterLogin: %v", err)
	}
	cm, citizen, mortalFace, ok := got.ParseExt2WydeExtra()
	if !ok || cm != 2 || citizen != 1 || mortalFace != 45 {
		t.Fatalf("ParseExt2WydeExtra = (%d, %d, %d, %v), want (2, 1, 45, true)", cm, citizen, mortalFace, ok)
	}

	legacy := protocol.DBCNFCharacterLoginPacket{
		Header: protocol.Header{Type: protocol.OpDBCNFCharacterLogin, ID: 9},
	}
	cm, citizen, mortalFace, ok = legacy.ParseExt2WydeExtra()
	if ok || cm != 0 || citizen != 0 || mortalFace != 0 {
		t.Fatalf("legacy zeroed Ext2 ParseExt2WydeExtra = (%d, %d, %d, %v), want (0, 0, 0, false)", cm, citizen, mortalFace, ok)
	}
}
