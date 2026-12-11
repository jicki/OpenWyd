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
	if len(rawCL) != protocol.DBCNFCharacterLoginPacketSize {
		t.Fatalf("size=%d want %d", len(rawCL), protocol.DBCNFCharacterLoginPacketSize)
	}
	gotCL, err := protocol.DecodeDBCNFCharacterLogin(rawCL)
	if err != nil {
		t.Fatalf("DecodeDBCNFCharacterLogin: %v", err)
	}
	if gotCL.Mob.MobName != "HeroOne" || gotCL.Slot != 1 || gotCL.ShortSkill[0] != 5 || gotCL.Affect[0].Type != 34 {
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
	if len(rawRank) != protocol.UpdateExpRankingPacketSize {
		t.Fatalf("size=%d want %d", len(rawRank), protocol.UpdateExpRankingPacketSize)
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
