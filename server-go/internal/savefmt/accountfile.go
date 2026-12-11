package savefmt

import (
	"encoding/binary"
	"errors"
	"fmt"

	"openwyd/server-go/internal/protocol"
)

const (
	// AccountFileSize is sizeof(STRUCT_ACCOUNTFILE) verified by layout_asserts.cpp.
	AccountFileSize = protocol.AccountFileSize // 8792

	// TempKeyLength is sizeof(STRUCT_ACCOUNTFILE::TempKey).
	TempKeyLength = 52

	// Exact STRUCT_ACCOUNTFILE byte offsets on Linux LP64 verified via g++ offsetof
	// against Servidor/Source/Code/Basedef.h.
	offsetAccountInfo    = 0    // STRUCT_ACCOUNTINFO (216 B)
	offsetChars          = 216  // STRUCT_MOB[4] (4 * 1040 = 4160 B)
	offsetCargo          = 4376 // STRUCT_ITEM[120] (120 * 8 = 960 B)
	offsetCoin           = 5336 // int32 (4 B)
	offsetShortSkill     = 5340 // uint8[4][16] (64 B)
	offsetAffect         = 5404 // STRUCT_AFFECT[4][32] (1024 B)
	offsetPadAfterAffect = 6428 // 4 B alignment padding before 8-byte aligned mobExtra
	offsetMobExtra       = 6432 // STRUCT_MOBExtra[4] (4 * 552 = 2208 B)
	offsetDonate         = 8640 // int32 (4 B)
	offsetPartyPassword  = 8644 // char[6] (6 B)
	offsetVemProEternal  = 8650 // int16 (2 B)
	offsetTempKey        = 8652 // char[52] (52 B)
	offsetReceivedItem   = 8704 // bool (1 B)
	offsetPadBeforeQuest = 8705 // 7 B alignment padding before 8-byte aligned QuestDiaria
	offsetQuestDiaria    = 8712 // STRUCT_QUEST (56 B)
	offsetBlockPass      = 8768 // char[16] (16 B)
	offsetIsBlocked      = 8784 // bool (1 B)
	offsetRawTail        = 8785 // 7 B trailing struct alignment padding (total 8792 B)
)

var (
	// ErrInvalidAccountFileSize is returned when an account file buffer is not 8,792 bytes.
	ErrInvalidAccountFileSize = errors.New("savefmt: invalid account file size")
	// ErrNilAccountFile is returned when MarshalBinary is called on a nil AccountFile.
	ErrNilAccountFile = errors.New("savefmt: nil account file")
)

// AccountFile mirrors the 8,792-byte C++ STRUCT_ACCOUNTFILE persisted by DBSrv CFileDB.
//
// When parsed via ParseAccountFile, all unparsed alignment padding bytes, trailing
// struct padding, and post-NUL bytes inside fixed WINDOWS-1252 C-string buffers are
// preserved so MarshalBinary produces byte-exact output while still serializing any
// mutations made to structured fields.
type AccountFile struct {
	Info           protocol.AccountInfo
	Char           [protocol.MobPerAccount]protocol.Mob
	Cargo          [protocol.MaxCargo]protocol.Item
	Coin           int32
	ShortSkill     [protocol.MobPerAccount][protocol.ShortSkillLength]byte
	Affect         [protocol.MobPerAccount][protocol.MaxAffect]protocol.Affect
	PadAfterAffect [4]byte
	MobExtra       [protocol.MobPerAccount][protocol.MobExtraSize]byte
	Donate         int32
	PartyPassword  string
	VemProEternal  int16
	TempKey        [TempKeyLength]byte
	ReceivedItem   bool
	PadBeforeQuest [7]byte
	QuestDiaria    protocol.Quest
	BlockPass      string
	IsBlocked      bool
	RawTail        [7]byte

	rawBase    [AccountFileSize]byte
	hasRawBase bool
}

// ParseAccountFile decodes an exact 8,792-byte STRUCT_ACCOUNTFILE image.
// The caller may safely mutate raw after ParseAccountFile returns.
func ParseAccountFile(raw []byte) (*AccountFile, error) {
	if len(raw) != AccountFileSize {
		return nil, fmt.Errorf("%w: got %d bytes, want %d", ErrInvalidAccountFileSize, len(raw), AccountFileSize)
	}

	af := &AccountFile{hasRawBase: true}
	copy(af.rawBase[:], raw)

	af.Info = protocol.DecodeAccountInfo(raw[offsetAccountInfo : offsetAccountInfo+protocol.AccountInfoSize])

	for i := 0; i < protocol.MobPerAccount; i++ {
		off := offsetChars + i*protocol.MobSize
		af.Char[i] = protocol.DecodeMob(raw[off : off+protocol.MobSize])
	}

	for i := 0; i < protocol.MaxCargo; i++ {
		off := offsetCargo + i*protocol.ItemSize
		af.Cargo[i] = protocol.DecodeItem(raw[off : off+protocol.ItemSize])
	}

	af.Coin = int32(binary.LittleEndian.Uint32(raw[offsetCoin : offsetCoin+4]))

	for i := 0; i < protocol.MobPerAccount; i++ {
		off := offsetShortSkill + i*protocol.ShortSkillLength
		copy(af.ShortSkill[i][:], raw[off:off+protocol.ShortSkillLength])
	}

	for s := 0; s < protocol.MobPerAccount; s++ {
		for j := 0; j < protocol.MaxAffect; j++ {
			off := offsetAffect + (s*protocol.MaxAffect+j)*protocol.AffectSize
			af.Affect[s][j] = protocol.DecodeAffect(raw[off : off+protocol.AffectSize])
		}
	}

	copy(af.PadAfterAffect[:], raw[offsetPadAfterAffect:offsetMobExtra])

	for i := 0; i < protocol.MobPerAccount; i++ {
		off := offsetMobExtra + i*protocol.MobExtraSize
		copy(af.MobExtra[i][:], raw[off:off+protocol.MobExtraSize])
	}

	af.Donate = int32(binary.LittleEndian.Uint32(raw[offsetDonate : offsetDonate+4]))
	af.PartyPassword = protocol.DecodeWin1252CString(raw[offsetPartyPassword : offsetPartyPassword+protocol.PartyPassLength])
	af.VemProEternal = int16(binary.LittleEndian.Uint16(raw[offsetVemProEternal : offsetVemProEternal+2]))
	copy(af.TempKey[:], raw[offsetTempKey:offsetTempKey+TempKeyLength])
	af.ReceivedItem = raw[offsetReceivedItem] != 0
	copy(af.PadBeforeQuest[:], raw[offsetPadBeforeQuest:offsetQuestDiaria])
	af.QuestDiaria = protocol.DecodeQuest(raw[offsetQuestDiaria : offsetQuestDiaria+protocol.QuestSize])
	af.BlockPass = protocol.DecodeWin1252CString(raw[offsetBlockPass : offsetBlockPass+protocol.AccountNameLength])
	af.IsBlocked = raw[offsetIsBlocked] != 0
	copy(af.RawTail[:], raw[offsetRawTail:AccountFileSize])

	return af, nil
}

// MarshalBinary serializes AccountFile into an exact 8,792-byte STRUCT_ACCOUNTFILE image.
// It does not mutate the receiver and is safe for concurrent read-only calls.
func (a *AccountFile) MarshalBinary() ([]byte, error) {
	if a == nil {
		return nil, ErrNilAccountFile
	}

	buf := make([]byte, AccountFileSize)
	if a.hasRawBase {
		copy(buf, a.rawBase[:])
	}

	encodeAccountInfoPreserving(buf[offsetAccountInfo:offsetAccountInfo+protocol.AccountInfoSize], a.Info, a.hasRawBase)

	for i := 0; i < protocol.MobPerAccount; i++ {
		off := offsetChars + i*protocol.MobSize
		encodeMobPreserving(buf[off:off+protocol.MobSize], a.Char[i], a.hasRawBase)
	}

	for i := 0; i < protocol.MaxCargo; i++ {
		off := offsetCargo + i*protocol.ItemSize
		protocol.EncodeItem(buf[off:off+protocol.ItemSize], a.Cargo[i])
	}

	binary.LittleEndian.PutUint32(buf[offsetCoin:offsetCoin+4], uint32(a.Coin))

	for i := 0; i < protocol.MobPerAccount; i++ {
		off := offsetShortSkill + i*protocol.ShortSkillLength
		copy(buf[off:off+protocol.ShortSkillLength], a.ShortSkill[i][:])
	}

	for s := 0; s < protocol.MobPerAccount; s++ {
		for j := 0; j < protocol.MaxAffect; j++ {
			off := offsetAffect + (s*protocol.MaxAffect+j)*protocol.AffectSize
			protocol.EncodeAffect(buf[off:off+protocol.AffectSize], a.Affect[s][j])
		}
	}

	copy(buf[offsetPadAfterAffect:offsetMobExtra], a.PadAfterAffect[:])

	for i := 0; i < protocol.MobPerAccount; i++ {
		off := offsetMobExtra + i*protocol.MobExtraSize
		copy(buf[off:off+protocol.MobExtraSize], a.MobExtra[i][:])
	}

	binary.LittleEndian.PutUint32(buf[offsetDonate:offsetDonate+4], uint32(a.Donate))
	writeWin1252CStringPreserving(buf[offsetPartyPassword:offsetPartyPassword+protocol.PartyPassLength], a.PartyPassword, a.hasRawBase)
	binary.LittleEndian.PutUint16(buf[offsetVemProEternal:offsetVemProEternal+2], uint16(a.VemProEternal))
	copy(buf[offsetTempKey:offsetTempKey+TempKeyLength], a.TempKey[:])
	writeBoolPreserving(&buf[offsetReceivedItem], a.ReceivedItem, a.hasRawBase)
	copy(buf[offsetPadBeforeQuest:offsetQuestDiaria], a.PadBeforeQuest[:])
	encodeQuestPreserving(buf[offsetQuestDiaria:offsetQuestDiaria+protocol.QuestSize], a.QuestDiaria)
	writeWin1252CStringPreserving(buf[offsetBlockPass:offsetBlockPass+protocol.AccountNameLength], a.BlockPass, a.hasRawBase)
	writeBoolPreserving(&buf[offsetIsBlocked], a.IsBlocked, a.hasRawBase)
	copy(buf[offsetRawTail:AccountFileSize], a.RawTail[:])

	return buf, nil
}

// writeWin1252CStringPreserving writes s into dst using WINDOWS-1252. When hasBase
// is true and dst already decodes to s, dst is left untouched to preserve any
// legacy post-NUL bytes present in the original CFileDB buffer.
func writeWin1252CStringPreserving(dst []byte, s string, hasBase bool) {
	if hasBase && protocol.DecodeWin1252CString(dst) == s {
		return
	}
	protocol.EncodeWin1252CString(dst, s)
}

func writeBoolPreserving(dst *byte, v bool, hasBase bool) {
	if hasBase && (*dst != 0) == v {
		return
	}
	if v {
		*dst = 1
	} else {
		*dst = 0
	}
}

func encodeAccountInfoPreserving(dst []byte, a protocol.AccountInfo, hasBase bool) {
	writeWin1252CStringPreserving(dst[0:16], a.AccountName, hasBase)
	writeWin1252CStringPreserving(dst[16:28], a.AccountPass, hasBase)
	writeWin1252CStringPreserving(dst[28:52], a.RealName, hasBase)
	binary.LittleEndian.PutUint32(dst[52:56], uint32(a.SSN1))
	binary.LittleEndian.PutUint32(dst[56:60], uint32(a.SSN2))
	writeWin1252CStringPreserving(dst[60:108], a.Email, hasBase)
	writeWin1252CStringPreserving(dst[108:124], a.Telephone, hasBase)
	writeWin1252CStringPreserving(dst[124:202], a.Address, hasBase)
	writeWin1252CStringPreserving(dst[202:208], a.NumericToken, hasBase)
	binary.LittleEndian.PutUint32(dst[208:212], uint32(a.Year))
	binary.LittleEndian.PutUint32(dst[212:216], uint32(a.YearDay))
}

func encodeScorePreserving(dst []byte, s protocol.Score) {
	binary.LittleEndian.PutUint16(dst[0:2], uint16(s.Level))
	// Bytes 2..4 are alignment padding; leave seeded value untouched.
	binary.LittleEndian.PutUint32(dst[4:8], uint32(s.Ac))
	binary.LittleEndian.PutUint32(dst[8:12], uint32(s.Damage))
	dst[12] = s.Merchant
	dst[13] = s.AttackRun
	// Bytes 14..16 are alignment padding; leave seeded value untouched.
	binary.LittleEndian.PutUint32(dst[16:20], uint32(s.MaxHp))
	binary.LittleEndian.PutUint32(dst[20:24], uint32(s.MaxMp))
	binary.LittleEndian.PutUint32(dst[24:28], uint32(s.Hp))
	binary.LittleEndian.PutUint32(dst[28:32], uint32(s.Mp))
	binary.LittleEndian.PutUint16(dst[32:34], uint16(s.Str))
	binary.LittleEndian.PutUint16(dst[34:36], uint16(s.Int))
	binary.LittleEndian.PutUint16(dst[36:38], uint16(s.Dex))
	binary.LittleEndian.PutUint16(dst[38:40], uint16(s.Con))
	for i := 0; i < 4; i++ {
		binary.LittleEndian.PutUint16(dst[40+i*2:42+i*2], s.Special[i])
	}
}

func encodeMobPreserving(dst []byte, m protocol.Mob, hasBase bool) {
	writeWin1252CStringPreserving(dst[0:16], m.MobName, hasBase)
	dst[16] = byte(m.Clan)
	dst[17] = byte(m.Merchant)
	binary.LittleEndian.PutUint16(dst[18:20], m.Guild)
	dst[20] = byte(m.Class)
	dst[21] = byte(m.Rsv)
	binary.LittleEndian.PutUint16(dst[22:24], m.Quest)
	binary.LittleEndian.PutUint32(dst[24:28], uint32(m.Coin))
	// Bytes 28..32 are alignment padding before int64 Exp; leave seeded value untouched.
	binary.LittleEndian.PutUint64(dst[32:40], uint64(m.Exp))
	binary.LittleEndian.PutUint16(dst[40:42], m.SPX)
	binary.LittleEndian.PutUint16(dst[42:44], m.SPY)
	encodeScorePreserving(dst[44:92], m.BaseScore)
	encodeScorePreserving(dst[92:140], m.CurrentScore)
	for i := 0; i < protocol.MaxEquip; i++ {
		off := 140 + i*protocol.ItemSize
		protocol.EncodeItem(dst[off:off+protocol.ItemSize], m.Equip[i])
	}
	for i := 0; i < protocol.MaxCarry; i++ {
		off := 284 + i*protocol.ItemSize
		protocol.EncodeItem(dst[off:off+protocol.ItemSize], m.Carry[i])
	}
	binary.LittleEndian.PutUint32(dst[796:800], m.Learned[0])
	binary.LittleEndian.PutUint32(dst[800:804], m.Learned[1])
	binary.LittleEndian.PutUint16(dst[804:806], uint16(m.ScoreBonus))
	binary.LittleEndian.PutUint16(dst[806:808], uint16(m.SpecialBonus))
	binary.LittleEndian.PutUint16(dst[808:810], uint16(m.SkillBonus))
	dst[810] = byte(m.Critical)
	dst[811] = byte(m.SaveMana)
	for i := 0; i < 4; i++ {
		dst[812+i] = byte(m.SkillBar[i])
	}
	dst[816] = byte(m.GuildLevel)
	dst[817] = byte(m.Magic)
	dst[818] = byte(m.RegenHP)
	dst[819] = byte(m.RegenMP)
	for i := 0; i < 4; i++ {
		dst[820+i] = byte(m.Resist[i])
	}
	copy(dst[824:1036], m.Dummy[:])
	binary.LittleEndian.PutUint16(dst[1036:1038], m.CurrentKill)
	binary.LittleEndian.PutUint16(dst[1038:1040], m.TotalKill)
}

func encodeQuestPreserving(dst []byte, q protocol.Quest) {
	binary.LittleEndian.PutUint16(dst[0:2], uint16(q.IndexQuest))
	binary.LittleEndian.PutUint16(dst[2:4], uint16(q.Nivel))
	binary.LittleEndian.PutUint16(dst[4:6], uint16(q.IdMob1))
	binary.LittleEndian.PutUint16(dst[6:8], uint16(q.QtdMob1))
	binary.LittleEndian.PutUint16(dst[8:10], uint16(q.IdMob2))
	binary.LittleEndian.PutUint16(dst[10:12], uint16(q.QtdMob2))
	binary.LittleEndian.PutUint16(dst[12:14], uint16(q.IdMob3))
	binary.LittleEndian.PutUint16(dst[14:16], uint16(q.QtdMob3))
	binary.LittleEndian.PutUint32(dst[16:20], uint32(q.ExpReward))
	binary.LittleEndian.PutUint32(dst[20:24], uint32(q.GoldReward))
	protocol.EncodeItem(dst[24:32], q.Item[0])
	protocol.EncodeItem(dst[32:40], q.Item[1])
	binary.LittleEndian.PutUint64(dst[40:48], uint64(q.LastTimeQuest))
	binary.LittleEndian.PutUint16(dst[48:50], uint16(q.MobCount1))
	binary.LittleEndian.PutUint16(dst[50:52], uint16(q.MobCount2))
	binary.LittleEndian.PutUint16(dst[52:54], uint16(q.MobCount3))
	// Bytes 54..56 are trailing alignment padding; leave seeded value untouched.
}
