package protocol

import (
	"encoding/binary"
	"errors"
	"fmt"
	"strings"
	"unicode/utf8"
)

// Core 7.69 opcodes verified against Servidor/Source/Code/Basedef.h.
const (
	OpAccountLogin      uint16 = 0x020D // 13 | FLAG_CLIENT2GAME
	OpDBAccountLogin    uint16 = 0x0803 // 3  | FLAG_GAME2DB
	OpDBCNFAccountLogin uint16 = 0x0416 // 22 | FLAG_DB2GAME
	OpDBCreateCharacter uint16 = 0x0802 // 2  | FLAG_GAME2DB
	OpDBCharacterLogin  uint16 = 0x0804 // 4  | FLAG_GAME2DB
	OpDBSaveMob         uint16 = 0x0807 // 7  | FLAG_GAME2DB
	OpSavingQuit        uint16 = 0x0806 // 6  | FLAG_GAME2DB
	OpGuildInfo         uint16 = 0x0E13 // 19 | FLAG_CLIENT2GAME | FLAG_DB2GAME | FLAG_GAME2DB
)

// Exact C++ struct byte sizes verified against layout_asserts.cpp and Basedef.h.
const (
	ItemSize        = 8
	ScoreSize       = 48
	MobSize         = 1040
	MobExtraSize    = 552
	AffectSize      = 8
	QuestSize       = 56
	SelCharSize     = 904
	GuildInfoSize   = 60
	AccountInfoSize = 216
	AccountFileSize = 8792

	AccountLoginPacketSize      = 116
	DBCNFAccountLoginPacketSize = 1992
	CreateCharacterPacketSize   = 48
	CharacterLoginPacketSize    = 20
	DBSaveMobPacketSize         = 2936
	SavingQuitPacketSize        = 2960
	GuildInfoPacketSize         = 76
)

// Fixed array lengths from Servidor/Source/Code/Basedef.h.
const (
	AccountNameLength = 16
	AccountPassLength = 12
	RealNameLength    = 24
	EmailLength       = 48
	AddressLength     = 78
	TelephoneLength   = 16
	NameLength        = 16
	MobPerAccount     = 4
	MaxEquip          = 18
	MaxCarry          = 64
	MaxCargo          = 120
	CNFCargoSlots     = 128 // MSG_DBCNFAccountLogin::Cargo[128]
	MaxAffect         = 32
	ShortSkillLength  = 16
	PartyPassLength   = 6
	NumericTokenLen   = 6
)

var (
	ErrPacketSize   = errors.New("protocol: unexpected packet size")
	ErrPacketOpcode = errors.New("protocol: unexpected packet opcode")
)

// Windows-1252 decode table for 0x80..0x9F. Unassigned slots (0x81, 0x8D, 0x8F,
// 0x90, 0x9D) map 1:1 to U+0081..U+009D so arbitrary non-null bytes round-trip.
var win1252HighToRune = [32]rune{
	0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
	0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
	0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
	0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
}

var runeToWin1252High = func() map[rune]byte {
	m := make(map[rune]byte, 32)
	for i, r := range win1252HighToRune {
		m[r] = byte(0x80 + i)
	}
	return m
}()

// DecodeWin1252CString decodes a fixed-size C buffer, preserving valid 3/4-byte
// UTF-8 strings (e.g. Simplified Chinese character names) while decoding legacy
// single-byte WINDOWS-1252 strings verbatim, truncating at the first 0x00 byte.
func DecodeWin1252CString(b []byte) string {
	end := len(b)
	for i, c := range b {
		if c == 0 {
			end = i
			break
		}
	}
	if end == 0 {
		return ""
	}
	raw := b[:end]
	hasHigh := false
	for _, c := range raw {
		if c >= 0x80 {
			hasHigh = true
			break
		}
	}
	if hasHigh && utf8.Valid(raw) {
		hasWideUtf8 := false
		for i := 0; i < len(raw); {
			r, size := utf8.DecodeRune(raw[i:])
			if size >= 3 && r >= 0x0800 {
				hasWideUtf8 = true
				break
			}
			i += size
		}
		if hasWideUtf8 {
			return string(raw)
		}
	}
	var sb strings.Builder
	sb.Grow(end)
	for _, c := range raw {
		if c >= 0x80 && c <= 0x9F {
			sb.WriteRune(win1252HighToRune[c-0x80])
		} else {
			sb.WriteRune(rune(c))
		}
	}
	return sb.String()
}

// EncodeWin1252CString encodes s into dst using WINDOWS-1252 for single-byte
// Latin characters and UTF-8 for non-Latin Unicode runes (e.g. CJK) without
// splitting multi-byte sequences, zero-padding the remaining bytes of dst.
func EncodeWin1252CString(dst []byte, s string) {
	clear(dst)
	n := 0
	for _, r := range s {
		if r == 0 || n >= len(dst) {
			break
		}
		if r < 0x80 || (r >= 0xA0 && r <= 0xFF) {
			dst[n] = byte(r)
			n++
		} else if b, ok := runeToWin1252High[r]; ok {
			dst[n] = b
			n++
		} else {
			var buf [utf8.UTFMax]byte
			k := utf8.EncodeRune(buf[:], r)
			if n+k > len(dst) {
				break
			}
			copy(dst[n:n+k], buf[:k])
			n += k
		}
	}
}

// ItemEffect mirrors the 2-byte effect pair inside STRUCT_ITEM.
type ItemEffect struct {
	Effect byte
	Value  byte
}

// Item mirrors the 8-byte C++ STRUCT_ITEM.
type Item struct {
	Index   int16
	Effects [3]ItemEffect
}

func DecodeItem(b []byte) Item {
	return Item{
		Index: int16(binary.LittleEndian.Uint16(b[0:2])),
		Effects: [3]ItemEffect{
			{Effect: b[2], Value: b[3]},
			{Effect: b[4], Value: b[5]},
			{Effect: b[6], Value: b[7]},
		},
	}
}

func EncodeItem(dst []byte, it Item) {
	binary.LittleEndian.PutUint16(dst[0:2], uint16(it.Index))
	dst[2], dst[3] = it.Effects[0].Effect, it.Effects[0].Value
	dst[4], dst[5] = it.Effects[1].Effect, it.Effects[1].Value
	dst[6], dst[7] = it.Effects[2].Effect, it.Effects[2].Value
}

// Score mirrors the 48-byte C++ STRUCT_SCORE (including 2-byte pads at offsets 2 and 14).
type Score struct {
	Level     int16
	Ac        int32
	Damage    int32
	Merchant  byte
	AttackRun byte
	MaxHp     int32
	MaxMp     int32
	Hp        int32
	Mp        int32
	Str       int16
	Int       int16
	Dex       int16
	Con       int16
	Special   [4]uint16
}

func DecodeScore(b []byte) Score {
	return Score{
		Level:     int16(binary.LittleEndian.Uint16(b[0:2])),
		Ac:        int32(binary.LittleEndian.Uint32(b[4:8])),
		Damage:    int32(binary.LittleEndian.Uint32(b[8:12])),
		Merchant:  b[12],
		AttackRun: b[13],
		MaxHp:     int32(binary.LittleEndian.Uint32(b[16:20])),
		MaxMp:     int32(binary.LittleEndian.Uint32(b[20:24])),
		Hp:        int32(binary.LittleEndian.Uint32(b[24:28])),
		Mp:        int32(binary.LittleEndian.Uint32(b[28:32])),
		Str:       int16(binary.LittleEndian.Uint16(b[32:34])),
		Int:       int16(binary.LittleEndian.Uint16(b[34:36])),
		Dex:       int16(binary.LittleEndian.Uint16(b[36:38])),
		Con:       int16(binary.LittleEndian.Uint16(b[38:40])),
		Special: [4]uint16{
			binary.LittleEndian.Uint16(b[40:42]),
			binary.LittleEndian.Uint16(b[42:44]),
			binary.LittleEndian.Uint16(b[44:46]),
			binary.LittleEndian.Uint16(b[46:48]),
		},
	}
}

func EncodeScore(dst []byte, s Score) {
	clear(dst[:ScoreSize])
	binary.LittleEndian.PutUint16(dst[0:2], uint16(s.Level))
	binary.LittleEndian.PutUint32(dst[4:8], uint32(s.Ac))
	binary.LittleEndian.PutUint32(dst[8:12], uint32(s.Damage))
	dst[12] = s.Merchant
	dst[13] = s.AttackRun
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

// Mob mirrors the 1,040-byte C++ STRUCT_MOB.
type Mob struct {
	MobName      string
	Clan         int8
	Merchant     int8
	Guild        uint16
	Class        int8
	Rsv          int8
	Quest        uint16
	Coin         int32
	Exp          int64
	SPX          uint16
	SPY          uint16
	BaseScore    Score
	CurrentScore Score
	Equip        [MaxEquip]Item
	Carry        [MaxCarry]Item
	Learned      [2]uint32
	ScoreBonus   int16
	SpecialBonus int16
	SkillBonus   int16
	Critical     int8
	SaveMana     int8
	SkillBar     [4]int8
	GuildLevel   int8
	Magic        int8
	RegenHP      int8
	RegenMP      int8
	Resist       [4]int8
	Dummy        [212]byte
	CurrentKill  uint16
	TotalKill    uint16
}

func DecodeMob(b []byte) Mob {
	var m Mob
	m.MobName = DecodeWin1252CString(b[0:16])
	m.Clan = int8(b[16])
	m.Merchant = int8(b[17])
	m.Guild = binary.LittleEndian.Uint16(b[18:20])
	m.Class = int8(b[20])
	m.Rsv = int8(b[21])
	m.Quest = binary.LittleEndian.Uint16(b[22:24])
	m.Coin = int32(binary.LittleEndian.Uint32(b[24:28]))
	// 4 bytes alignment padding at 28..32 before int64 Exp.
	m.Exp = int64(binary.LittleEndian.Uint64(b[32:40]))
	m.SPX = binary.LittleEndian.Uint16(b[40:42])
	m.SPY = binary.LittleEndian.Uint16(b[42:44])
	m.BaseScore = DecodeScore(b[44:92])
	m.CurrentScore = DecodeScore(b[92:140])
	for i := 0; i < MaxEquip; i++ {
		off := 140 + i*ItemSize
		m.Equip[i] = DecodeItem(b[off : off+ItemSize])
	}
	for i := 0; i < MaxCarry; i++ {
		off := 284 + i*ItemSize
		m.Carry[i] = DecodeItem(b[off : off+ItemSize])
	}
	m.Learned[0] = binary.LittleEndian.Uint32(b[796:800])
	m.Learned[1] = binary.LittleEndian.Uint32(b[800:804])
	m.ScoreBonus = int16(binary.LittleEndian.Uint16(b[804:806]))
	m.SpecialBonus = int16(binary.LittleEndian.Uint16(b[806:808]))
	m.SkillBonus = int16(binary.LittleEndian.Uint16(b[808:810]))
	m.Critical = int8(b[810])
	m.SaveMana = int8(b[811])
	for i := 0; i < 4; i++ {
		m.SkillBar[i] = int8(b[812+i])
	}
	m.GuildLevel = int8(b[816])
	m.Magic = int8(b[817])
	m.RegenHP = int8(b[818])
	m.RegenMP = int8(b[819])
	for i := 0; i < 4; i++ {
		m.Resist[i] = int8(b[820+i])
	}
	copy(m.Dummy[:], b[824:1036])
	m.CurrentKill = binary.LittleEndian.Uint16(b[1036:1038])
	m.TotalKill = binary.LittleEndian.Uint16(b[1038:1040])
	return m
}

func EncodeMob(dst []byte, m Mob) {
	clear(dst[:MobSize])
	EncodeWin1252CString(dst[0:16], m.MobName)
	dst[16] = byte(m.Clan)
	dst[17] = byte(m.Merchant)
	binary.LittleEndian.PutUint16(dst[18:20], m.Guild)
	dst[20] = byte(m.Class)
	dst[21] = byte(m.Rsv)
	binary.LittleEndian.PutUint16(dst[22:24], m.Quest)
	binary.LittleEndian.PutUint32(dst[24:28], uint32(m.Coin))
	binary.LittleEndian.PutUint64(dst[32:40], uint64(m.Exp))
	binary.LittleEndian.PutUint16(dst[40:42], m.SPX)
	binary.LittleEndian.PutUint16(dst[42:44], m.SPY)
	EncodeScore(dst[44:92], m.BaseScore)
	EncodeScore(dst[92:140], m.CurrentScore)
	for i := 0; i < MaxEquip; i++ {
		off := 140 + i*ItemSize
		EncodeItem(dst[off:off+ItemSize], m.Equip[i])
	}
	for i := 0; i < MaxCarry; i++ {
		off := 284 + i*ItemSize
		EncodeItem(dst[off:off+ItemSize], m.Carry[i])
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

// Affect mirrors the 8-byte C++ STRUCT_AFFECT.
type Affect struct {
	Type  byte
	Value byte
	Level uint16
	Time  uint32
}

func DecodeAffect(b []byte) Affect {
	return Affect{
		Type:  b[0],
		Value: b[1],
		Level: binary.LittleEndian.Uint16(b[2:4]),
		Time:  binary.LittleEndian.Uint32(b[4:8]),
	}
}

func EncodeAffect(dst []byte, a Affect) {
	dst[0] = a.Type
	dst[1] = a.Value
	binary.LittleEndian.PutUint16(dst[2:4], a.Level)
	binary.LittleEndian.PutUint32(dst[4:8], a.Time)
}

// Quest mirrors the 56-byte C++ STRUCT_QUEST.
type Quest struct {
	IndexQuest    int16
	Nivel         int16
	IdMob1        int16
	QtdMob1       int16
	IdMob2        int16
	QtdMob2       int16
	IdMob3        int16
	QtdMob3       int16
	ExpReward     int32
	GoldReward    int32
	Item          [2]Item
	LastTimeQuest int64
	MobCount1     int16
	MobCount2     int16
	MobCount3     int16
}

func DecodeQuest(b []byte) Quest {
	return Quest{
		IndexQuest:    int16(binary.LittleEndian.Uint16(b[0:2])),
		Nivel:         int16(binary.LittleEndian.Uint16(b[2:4])),
		IdMob1:        int16(binary.LittleEndian.Uint16(b[4:6])),
		QtdMob1:       int16(binary.LittleEndian.Uint16(b[6:8])),
		IdMob2:        int16(binary.LittleEndian.Uint16(b[8:10])),
		QtdMob2:       int16(binary.LittleEndian.Uint16(b[10:12])),
		IdMob3:        int16(binary.LittleEndian.Uint16(b[12:14])),
		QtdMob3:       int16(binary.LittleEndian.Uint16(b[14:16])),
		ExpReward:     int32(binary.LittleEndian.Uint32(b[16:20])),
		GoldReward:    int32(binary.LittleEndian.Uint32(b[20:24])),
		Item:          [2]Item{DecodeItem(b[24:32]), DecodeItem(b[32:40])},
		LastTimeQuest: int64(binary.LittleEndian.Uint64(b[40:48])),
		MobCount1:     int16(binary.LittleEndian.Uint16(b[48:50])),
		MobCount2:     int16(binary.LittleEndian.Uint16(b[50:52])),
		MobCount3:     int16(binary.LittleEndian.Uint16(b[52:54])),
	}
}

func EncodeQuest(dst []byte, q Quest) {
	clear(dst[:QuestSize])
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
	EncodeItem(dst[24:32], q.Item[0])
	EncodeItem(dst[32:40], q.Item[1])
	binary.LittleEndian.PutUint64(dst[40:48], uint64(q.LastTimeQuest))
	binary.LittleEndian.PutUint16(dst[48:50], uint16(q.MobCount1))
	binary.LittleEndian.PutUint16(dst[50:52], uint16(q.MobCount2))
	binary.LittleEndian.PutUint16(dst[52:54], uint16(q.MobCount3))
}

// SelChar mirrors the 904-byte C++ STRUCT_SELCHAR.
type SelChar struct {
	SPX     [MobPerAccount]uint16
	SPY     [MobPerAccount]uint16
	MobName [MobPerAccount]string
	Score   [MobPerAccount]Score
	Equip   [MobPerAccount][MaxEquip]Item
	Guild   [MobPerAccount]uint16
	Coin    [MobPerAccount]int32
	Exp     [MobPerAccount]int64
}

func DecodeSelChar(b []byte) SelChar {
	var sc SelChar
	for i := 0; i < MobPerAccount; i++ {
		sc.SPX[i] = binary.LittleEndian.Uint16(b[i*2 : i*2+2])
		sc.SPY[i] = binary.LittleEndian.Uint16(b[8+i*2 : 10+i*2])
		sc.MobName[i] = DecodeWin1252CString(b[16+i*NameLength : 16+(i+1)*NameLength])
		sc.Score[i] = DecodeScore(b[80+i*ScoreSize : 80+(i+1)*ScoreSize])
		for eq := 0; eq < MaxEquip; eq++ {
			off := 272 + (i*MaxEquip+eq)*ItemSize
			sc.Equip[i][eq] = DecodeItem(b[off : off+ItemSize])
		}
		sc.Guild[i] = binary.LittleEndian.Uint16(b[848+i*2 : 850+i*2])
		sc.Coin[i] = int32(binary.LittleEndian.Uint32(b[856+i*4 : 860+i*4]))
		sc.Exp[i] = int64(binary.LittleEndian.Uint64(b[872+i*8 : 880+i*8]))
	}
	return sc
}

func EncodeSelChar(dst []byte, sc SelChar) {
	clear(dst[:SelCharSize])
	for i := 0; i < MobPerAccount; i++ {
		binary.LittleEndian.PutUint16(dst[i*2:i*2+2], sc.SPX[i])
		binary.LittleEndian.PutUint16(dst[8+i*2:10+i*2], sc.SPY[i])
		EncodeWin1252CString(dst[16+i*NameLength:16+(i+1)*NameLength], sc.MobName[i])
		EncodeScore(dst[80+i*ScoreSize:80+(i+1)*ScoreSize], sc.Score[i])
		for eq := 0; eq < MaxEquip; eq++ {
			off := 272 + (i*MaxEquip+eq)*ItemSize
			EncodeItem(dst[off:off+ItemSize], sc.Equip[i][eq])
		}
		binary.LittleEndian.PutUint16(dst[848+i*2:850+i*2], sc.Guild[i])
		binary.LittleEndian.PutUint32(dst[856+i*4:860+i*4], uint32(sc.Coin[i]))
		binary.LittleEndian.PutUint64(dst[872+i*8:880+i*8], uint64(sc.Exp[i]))
	}
}

// GuildInfo mirrors the 60-byte C++ STRUCT_GUILDINFO.
type GuildInfo struct {
	Fame          int16
	SubLeaderName [3]string
	Clan          int8
	Citizen       int8
	Sub1          int8
	Sub2          int8
	Sub3          int8
	Nivel         int32
}

func DecodeGuildInfoStruct(b []byte) GuildInfo {
	var g GuildInfo
	g.Fame = int16(binary.LittleEndian.Uint16(b[0:2]))
	for i := 0; i < 3; i++ {
		g.SubLeaderName[i] = DecodeWin1252CString(b[2+i*NameLength : 2+(i+1)*NameLength])
	}
	g.Clan = int8(b[50])
	g.Citizen = int8(b[51])
	g.Sub1 = int8(b[52])
	g.Sub2 = int8(b[53])
	g.Sub3 = int8(b[54])
	// 1 byte padding at offset 55.
	g.Nivel = int32(binary.LittleEndian.Uint32(b[56:60]))
	return g
}

func EncodeGuildInfoStruct(dst []byte, g GuildInfo) {
	clear(dst[:GuildInfoSize])
	binary.LittleEndian.PutUint16(dst[0:2], uint16(g.Fame))
	for i := 0; i < 3; i++ {
		EncodeWin1252CString(dst[2+i*NameLength:2+(i+1)*NameLength], g.SubLeaderName[i])
	}
	dst[50] = byte(g.Clan)
	dst[51] = byte(g.Citizen)
	dst[52] = byte(g.Sub1)
	dst[53] = byte(g.Sub2)
	dst[54] = byte(g.Sub3)
	binary.LittleEndian.PutUint32(dst[56:60], uint32(g.Nivel))
}

// AccountInfo mirrors the 216-byte C++ STRUCT_ACCOUNTINFO.
type AccountInfo struct {
	AccountName  string
	AccountPass  string
	RealName     string
	SSN1         int32
	SSN2         int32
	Email        string
	Telephone    string
	Address      string
	NumericToken string
	Year         int32
	YearDay      int32
}

func DecodeAccountInfo(b []byte) AccountInfo {
	return AccountInfo{
		AccountName:  DecodeWin1252CString(b[0:16]),
		AccountPass:  DecodeWin1252CString(b[16:28]),
		RealName:     DecodeWin1252CString(b[28:52]),
		SSN1:         int32(binary.LittleEndian.Uint32(b[52:56])),
		SSN2:         int32(binary.LittleEndian.Uint32(b[56:60])),
		Email:        DecodeWin1252CString(b[60:108]),
		Telephone:    DecodeWin1252CString(b[108:124]),
		Address:      DecodeWin1252CString(b[124:202]),
		NumericToken: DecodeWin1252CString(b[202:208]),
		Year:         int32(binary.LittleEndian.Uint32(b[208:212])),
		YearDay:      int32(binary.LittleEndian.Uint32(b[212:216])),
	}
}

func EncodeAccountInfo(dst []byte, a AccountInfo) {
	clear(dst[:AccountInfoSize])
	EncodeWin1252CString(dst[0:16], a.AccountName)
	EncodeWin1252CString(dst[16:28], a.AccountPass)
	EncodeWin1252CString(dst[28:52], a.RealName)
	binary.LittleEndian.PutUint32(dst[52:56], uint32(a.SSN1))
	binary.LittleEndian.PutUint32(dst[56:60], uint32(a.SSN2))
	EncodeWin1252CString(dst[60:108], a.Email)
	EncodeWin1252CString(dst[108:124], a.Telephone)
	EncodeWin1252CString(dst[124:202], a.Address)
	EncodeWin1252CString(dst[202:208], a.NumericToken)
	binary.LittleEndian.PutUint32(dst[208:212], uint32(a.Year))
	binary.LittleEndian.PutUint32(dst[212:216], uint32(a.YearDay))
}

// AccountLoginPacket mirrors the 116-byte packed C++ MSG_AccountLogin
// (used for both OpAccountLogin 0x020D and OpDBAccountLogin 0x0803).
type AccountLoginPacket struct {
	Header          Header
	AccountPassword string
	AccountName     string
	Zero            [52]byte
	ClientVersion   int32
	DBNeedSave      int32
	AdapterName     [4]int32
}

// DecodeAccountLogin decodes an OpAccountLogin (0x020D) or OpDBAccountLogin (0x0803) packet.
func DecodeAccountLogin(raw []byte) (AccountLoginPacket, error) {
	if len(raw) != AccountLoginPacketSize {
		return AccountLoginPacket{}, fmt.Errorf("%w: AccountLogin got %d, want %d", ErrPacketSize, len(raw), AccountLoginPacketSize)
	}
	hdr, err := DecodeHeader(raw)
	if err != nil {
		return AccountLoginPacket{}, err
	}
	if hdr.Type != OpAccountLogin && hdr.Type != OpDBAccountLogin {
		return AccountLoginPacket{}, fmt.Errorf("%w: got 0x%04x, want 0x%04x or 0x%04x", ErrPacketOpcode, hdr.Type, OpAccountLogin, OpDBAccountLogin)
	}
	var p AccountLoginPacket
	p.Header = hdr
	p.AccountPassword = DecodeWin1252CString(raw[12:24])
	p.AccountName = DecodeWin1252CString(raw[24:40])
	copy(p.Zero[:], raw[40:92])
	p.ClientVersion = int32(binary.LittleEndian.Uint32(raw[92:96]))
	p.DBNeedSave = int32(binary.LittleEndian.Uint32(raw[96:100]))
	for i := 0; i < 4; i++ {
		p.AdapterName[i] = int32(binary.LittleEndian.Uint32(raw[100+i*4 : 104+i*4]))
	}
	return p, nil
}

// DecodeDBAccountLogin decodes an OpDBAccountLogin (0x0803) packet specifically.
func DecodeDBAccountLogin(raw []byte) (AccountLoginPacket, error) {
	p, err := DecodeAccountLogin(raw)
	if err != nil {
		return AccountLoginPacket{}, err
	}
	if p.Header.Type != OpDBAccountLogin {
		return AccountLoginPacket{}, fmt.Errorf("%w: got 0x%04x, want 0x%04x", ErrPacketOpcode, p.Header.Type, OpDBAccountLogin)
	}
	return p, nil
}

// EncodeAccountLogin serializes AccountLoginPacket into a 116-byte plaintext packet.
func EncodeAccountLogin(p AccountLoginPacket) ([]byte, error) {
	hdr := p.Header
	hdr.Size = AccountLoginPacketSize
	if hdr.Type == 0 {
		hdr.Type = OpAccountLogin
	}
	if hdr.Type != OpAccountLogin && hdr.Type != OpDBAccountLogin {
		return nil, fmt.Errorf("%w: got 0x%04x, want 0x%04x or 0x%04x", ErrPacketOpcode, hdr.Type, OpAccountLogin, OpDBAccountLogin)
	}
	buf := make([]byte, AccountLoginPacketSize)
	_ = EncodeHeader(buf, hdr)
	EncodeWin1252CString(buf[12:24], p.AccountPassword)
	EncodeWin1252CString(buf[24:40], p.AccountName)
	copy(buf[40:92], p.Zero[:])
	binary.LittleEndian.PutUint32(buf[92:96], uint32(p.ClientVersion))
	binary.LittleEndian.PutUint32(buf[96:100], uint32(p.DBNeedSave))
	for i := 0; i < 4; i++ {
		binary.LittleEndian.PutUint32(buf[100+i*4:104+i*4], uint32(p.AdapterName[i]))
	}
	return buf, nil
}

// DBCNFAccountLoginPacket mirrors the 1,992-byte C++ MSG_DBCNFAccountLogin (0x0416).
type DBCNFAccountLoginPacket struct {
	Header      Header
	SecretCode  string
	SelChar     SelChar
	Cargo       [CNFCargoSlots]Item
	Coin        int32
	AccountName string
	SSN1        int32
	SSN2        int32
}

func DecodeDBCNFAccountLogin(raw []byte) (DBCNFAccountLoginPacket, error) {
	if len(raw) != DBCNFAccountLoginPacketSize {
		return DBCNFAccountLoginPacket{}, fmt.Errorf("%w: DBCNFAccountLogin got %d, want %d", ErrPacketSize, len(raw), DBCNFAccountLoginPacketSize)
	}
	hdr, err := DecodeHeader(raw)
	if err != nil {
		return DBCNFAccountLoginPacket{}, err
	}
	if hdr.Type != OpDBCNFAccountLogin {
		return DBCNFAccountLoginPacket{}, fmt.Errorf("%w: got 0x%04x, want 0x%04x", ErrPacketOpcode, hdr.Type, OpDBCNFAccountLogin)
	}
	var p DBCNFAccountLoginPacket
	p.Header = hdr
	p.SecretCode = DecodeWin1252CString(raw[12:28])
	// 4 bytes alignment padding at 28..32 before SelChar.
	p.SelChar = DecodeSelChar(raw[32 : 32+SelCharSize])
	for i := 0; i < CNFCargoSlots; i++ {
		off := 936 + i*ItemSize
		p.Cargo[i] = DecodeItem(raw[off : off+ItemSize])
	}
	p.Coin = int32(binary.LittleEndian.Uint32(raw[1960:1964]))
	p.AccountName = DecodeWin1252CString(raw[1964:1980])
	p.SSN1 = int32(binary.LittleEndian.Uint32(raw[1980:1984]))
	p.SSN2 = int32(binary.LittleEndian.Uint32(raw[1984:1988]))
	return p, nil
}

func EncodeDBCNFAccountLogin(p DBCNFAccountLoginPacket) ([]byte, error) {
	hdr := p.Header
	hdr.Size = DBCNFAccountLoginPacketSize
	if hdr.Type == 0 {
		hdr.Type = OpDBCNFAccountLogin
	}
	if hdr.Type != OpDBCNFAccountLogin {
		return nil, fmt.Errorf("%w: got 0x%04x, want 0x%04x", ErrPacketOpcode, hdr.Type, OpDBCNFAccountLogin)
	}
	buf := make([]byte, DBCNFAccountLoginPacketSize)
	_ = EncodeHeader(buf, hdr)
	EncodeWin1252CString(buf[12:28], p.SecretCode)
	EncodeSelChar(buf[32:32+SelCharSize], p.SelChar)
	for i := 0; i < CNFCargoSlots; i++ {
		off := 936 + i*ItemSize
		EncodeItem(buf[off:off+ItemSize], p.Cargo[i])
	}
	binary.LittleEndian.PutUint32(buf[1960:1964], uint32(p.Coin))
	EncodeWin1252CString(buf[1964:1980], p.AccountName)
	binary.LittleEndian.PutUint32(buf[1980:1984], uint32(p.SSN1))
	binary.LittleEndian.PutUint32(buf[1984:1988], uint32(p.SSN2))
	return buf, nil
}

// DBCreateCharacterPacket mirrors the 48-byte C++ MSG_CreateCharacter (0x0802).
type DBCreateCharacterPacket struct {
	Header         Header
	Slot           int32
	MobName        string
	MobClass       int32
	IsDivina       bool
	DivinaTimer    int32
	DivinaEndTimer int32
}

func DecodeDBCreateCharacter(raw []byte) (DBCreateCharacterPacket, error) {
	if len(raw) != CreateCharacterPacketSize {
		return DBCreateCharacterPacket{}, fmt.Errorf("%w: DBCreateCharacter got %d, want %d", ErrPacketSize, len(raw), CreateCharacterPacketSize)
	}
	hdr, err := DecodeHeader(raw)
	if err != nil {
		return DBCreateCharacterPacket{}, err
	}
	if hdr.Type != OpDBCreateCharacter {
		return DBCreateCharacterPacket{}, fmt.Errorf("%w: got 0x%04x, want 0x%04x", ErrPacketOpcode, hdr.Type, OpDBCreateCharacter)
	}
	return DBCreateCharacterPacket{
		Header:         hdr,
		Slot:           int32(binary.LittleEndian.Uint32(raw[12:16])),
		MobName:        DecodeWin1252CString(raw[16:32]),
		MobClass:       int32(binary.LittleEndian.Uint32(raw[32:36])),
		IsDivina:       raw[36] != 0,
		DivinaTimer:    int32(binary.LittleEndian.Uint32(raw[40:44])),
		DivinaEndTimer: int32(binary.LittleEndian.Uint32(raw[44:48])),
	}, nil
}

func EncodeDBCreateCharacter(p DBCreateCharacterPacket) ([]byte, error) {
	hdr := p.Header
	hdr.Size = CreateCharacterPacketSize
	if hdr.Type == 0 {
		hdr.Type = OpDBCreateCharacter
	}
	if hdr.Type != OpDBCreateCharacter {
		return nil, fmt.Errorf("%w: got 0x%04x, want 0x%04x", ErrPacketOpcode, hdr.Type, OpDBCreateCharacter)
	}
	buf := make([]byte, CreateCharacterPacketSize)
	_ = EncodeHeader(buf, hdr)
	binary.LittleEndian.PutUint32(buf[12:16], uint32(p.Slot))
	EncodeWin1252CString(buf[16:32], p.MobName)
	binary.LittleEndian.PutUint32(buf[32:36], uint32(p.MobClass))
	if p.IsDivina {
		buf[36] = 1
	}
	binary.LittleEndian.PutUint32(buf[40:44], uint32(p.DivinaTimer))
	binary.LittleEndian.PutUint32(buf[44:48], uint32(p.DivinaEndTimer))
	return buf, nil
}

// DBCharacterLoginPacket mirrors the 20-byte C++ MSG_CharacterLogin (0x0804).
type DBCharacterLoginPacket struct {
	Header Header
	Slot   int32
	Force  int32
}

func DecodeDBCharacterLogin(raw []byte) (DBCharacterLoginPacket, error) {
	if len(raw) != CharacterLoginPacketSize {
		return DBCharacterLoginPacket{}, fmt.Errorf("%w: DBCharacterLogin got %d, want %d", ErrPacketSize, len(raw), CharacterLoginPacketSize)
	}
	hdr, err := DecodeHeader(raw)
	if err != nil {
		return DBCharacterLoginPacket{}, err
	}
	if hdr.Type != OpDBCharacterLogin {
		return DBCharacterLoginPacket{}, fmt.Errorf("%w: got 0x%04x, want 0x%04x", ErrPacketOpcode, hdr.Type, OpDBCharacterLogin)
	}
	return DBCharacterLoginPacket{
		Header: hdr,
		Slot:   int32(binary.LittleEndian.Uint32(raw[12:16])),
		Force:  int32(binary.LittleEndian.Uint32(raw[16:20])),
	}, nil
}

func EncodeDBCharacterLogin(p DBCharacterLoginPacket) ([]byte, error) {
	hdr := p.Header
	hdr.Size = CharacterLoginPacketSize
	if hdr.Type == 0 {
		hdr.Type = OpDBCharacterLogin
	}
	if hdr.Type != OpDBCharacterLogin {
		return nil, fmt.Errorf("%w: got 0x%04x, want 0x%04x", ErrPacketOpcode, hdr.Type, OpDBCharacterLogin)
	}
	buf := make([]byte, CharacterLoginPacketSize)
	_ = EncodeHeader(buf, hdr)
	binary.LittleEndian.PutUint32(buf[12:16], uint32(p.Slot))
	binary.LittleEndian.PutUint32(buf[16:20], uint32(p.Force))
	return buf, nil
}

// DBSaveMobPacket mirrors the 2,936-byte C++ MSG_DBSaveMob (0x0807).
type DBSaveMobPacket struct {
	Header        Header
	Slot          int32
	Mob           Mob
	Cargo         [MaxCargo]Item
	Coin          int32
	ShortSkill    [ShortSkillLength]byte
	AccountName   string
	Export        int32
	Extra         [MobExtraSize]byte
	Affect        [MaxAffect]Affect
	Donate        int32
	VemProEternal int16
	PartyPassword string
	QuestDiaria   Quest
}

func DecodeDBSaveMob(raw []byte) (DBSaveMobPacket, error) {
	if len(raw) != DBSaveMobPacketSize {
		return DBSaveMobPacket{}, fmt.Errorf("%w: DBSaveMob got %d, want %d", ErrPacketSize, len(raw), DBSaveMobPacketSize)
	}
	hdr, err := DecodeHeader(raw)
	if err != nil {
		return DBSaveMobPacket{}, err
	}
	if hdr.Type != OpDBSaveMob {
		return DBSaveMobPacket{}, fmt.Errorf("%w: got 0x%04x, want 0x%04x", ErrPacketOpcode, hdr.Type, OpDBSaveMob)
	}
	var p DBSaveMobPacket
	p.Header = hdr
	p.Slot = int32(binary.LittleEndian.Uint32(raw[12:16]))
	p.Mob = DecodeMob(raw[16 : 16+MobSize])
	for i := 0; i < MaxCargo; i++ {
		off := 1056 + i*ItemSize
		p.Cargo[i] = DecodeItem(raw[off : off+ItemSize])
	}
	p.Coin = int32(binary.LittleEndian.Uint32(raw[2016:2020]))
	copy(p.ShortSkill[:], raw[2020:2036])
	p.AccountName = DecodeWin1252CString(raw[2036:2052])
	p.Export = int32(binary.LittleEndian.Uint32(raw[2052:2056]))
	copy(p.Extra[:], raw[2056:2056+MobExtraSize])
	for i := 0; i < MaxAffect; i++ {
		off := 2608 + i*AffectSize
		p.Affect[i] = DecodeAffect(raw[off : off+AffectSize])
	}
	p.Donate = int32(binary.LittleEndian.Uint32(raw[2864:2868]))
	p.VemProEternal = int16(binary.LittleEndian.Uint16(raw[2868:2870]))
	p.PartyPassword = DecodeWin1252CString(raw[2870:2876])
	// 4 bytes alignment padding at 2876..2880 before QuestDiaria.
	p.QuestDiaria = DecodeQuest(raw[2880 : 2880+QuestSize])
	return p, nil
}

func EncodeDBSaveMob(p DBSaveMobPacket) ([]byte, error) {
	hdr := p.Header
	hdr.Size = DBSaveMobPacketSize
	if hdr.Type == 0 {
		hdr.Type = OpDBSaveMob
	}
	if hdr.Type != OpDBSaveMob {
		return nil, fmt.Errorf("%w: got 0x%04x, want 0x%04x", ErrPacketOpcode, hdr.Type, OpDBSaveMob)
	}
	buf := make([]byte, DBSaveMobPacketSize)
	_ = EncodeHeader(buf, hdr)
	binary.LittleEndian.PutUint32(buf[12:16], uint32(p.Slot))
	EncodeMob(buf[16:16+MobSize], p.Mob)
	for i := 0; i < MaxCargo; i++ {
		off := 1056 + i*ItemSize
		EncodeItem(buf[off:off+ItemSize], p.Cargo[i])
	}
	binary.LittleEndian.PutUint32(buf[2016:2020], uint32(p.Coin))
	copy(buf[2020:2036], p.ShortSkill[:])
	EncodeWin1252CString(buf[2036:2052], p.AccountName)
	binary.LittleEndian.PutUint32(buf[2052:2056], uint32(p.Export))
	copy(buf[2056:2056+MobExtraSize], p.Extra[:])
	for i := 0; i < MaxAffect; i++ {
		off := 2608 + i*AffectSize
		EncodeAffect(buf[off:off+AffectSize], p.Affect[i])
	}
	binary.LittleEndian.PutUint32(buf[2864:2868], uint32(p.Donate))
	binary.LittleEndian.PutUint16(buf[2868:2870], uint16(p.VemProEternal))
	EncodeWin1252CString(buf[2870:2876], p.PartyPassword)
	EncodeQuest(buf[2880:2880+QuestSize], p.QuestDiaria)
	return buf, nil
}

// SavingQuitPacket mirrors the 2,960-byte C++ MSG_SavingQuit (0x0806).
type SavingQuitPacket struct {
	Header        Header
	Slot          int32
	Mob           Mob
	Cargo         [MaxCargo]Item
	Coin          int32
	ShortSkill    [ShortSkillLength]byte
	AccountName   string
	Extra         [MobExtraSize]byte
	Affect        [MaxAffect]Affect
	Donate        int32
	VemProEternal int16
	PartyPassword string
	IsNewbieRe    int32
	QuestDiaria   Quest
	BlockPass     string
	IsBlocked     bool
}

func DecodeSavingQuit(raw []byte) (SavingQuitPacket, error) {
	if len(raw) != SavingQuitPacketSize {
		return SavingQuitPacket{}, fmt.Errorf("%w: SavingQuit got %d, want %d", ErrPacketSize, len(raw), SavingQuitPacketSize)
	}
	hdr, err := DecodeHeader(raw)
	if err != nil {
		return SavingQuitPacket{}, err
	}
	if hdr.Type != OpSavingQuit {
		return SavingQuitPacket{}, fmt.Errorf("%w: got 0x%04x, want 0x%04x", ErrPacketOpcode, hdr.Type, OpSavingQuit)
	}
	var p SavingQuitPacket
	p.Header = hdr
	p.Slot = int32(binary.LittleEndian.Uint32(raw[12:16]))
	p.Mob = DecodeMob(raw[16 : 16+MobSize])
	for i := 0; i < MaxCargo; i++ {
		off := 1056 + i*ItemSize
		p.Cargo[i] = DecodeItem(raw[off : off+ItemSize])
	}
	p.Coin = int32(binary.LittleEndian.Uint32(raw[2016:2020]))
	copy(p.ShortSkill[:], raw[2020:2036])
	p.AccountName = DecodeWin1252CString(raw[2036:2052])
	// 4 bytes alignment padding at 2052..2056 before Extra.
	copy(p.Extra[:], raw[2056:2056+MobExtraSize])
	for i := 0; i < MaxAffect; i++ {
		off := 2608 + i*AffectSize
		p.Affect[i] = DecodeAffect(raw[off : off+AffectSize])
	}
	p.Donate = int32(binary.LittleEndian.Uint32(raw[2864:2868]))
	p.VemProEternal = int16(binary.LittleEndian.Uint16(raw[2868:2870]))
	p.PartyPassword = DecodeWin1252CString(raw[2870:2876])
	p.IsNewbieRe = int32(binary.LittleEndian.Uint32(raw[2876:2880]))
	p.QuestDiaria = DecodeQuest(raw[2880 : 2880+QuestSize])
	p.BlockPass = DecodeWin1252CString(raw[2936:2952])
	p.IsBlocked = raw[2952] != 0
	return p, nil
}

func EncodeSavingQuit(p SavingQuitPacket) ([]byte, error) {
	hdr := p.Header
	hdr.Size = SavingQuitPacketSize
	if hdr.Type == 0 {
		hdr.Type = OpSavingQuit
	}
	if hdr.Type != OpSavingQuit {
		return nil, fmt.Errorf("%w: got 0x%04x, want 0x%04x", ErrPacketOpcode, hdr.Type, OpSavingQuit)
	}
	buf := make([]byte, SavingQuitPacketSize)
	_ = EncodeHeader(buf, hdr)
	binary.LittleEndian.PutUint32(buf[12:16], uint32(p.Slot))
	EncodeMob(buf[16:16+MobSize], p.Mob)
	for i := 0; i < MaxCargo; i++ {
		off := 1056 + i*ItemSize
		EncodeItem(buf[off:off+ItemSize], p.Cargo[i])
	}
	binary.LittleEndian.PutUint32(buf[2016:2020], uint32(p.Coin))
	copy(buf[2020:2036], p.ShortSkill[:])
	EncodeWin1252CString(buf[2036:2052], p.AccountName)
	copy(buf[2056:2056+MobExtraSize], p.Extra[:])
	for i := 0; i < MaxAffect; i++ {
		off := 2608 + i*AffectSize
		EncodeAffect(buf[off:off+AffectSize], p.Affect[i])
	}
	binary.LittleEndian.PutUint32(buf[2864:2868], uint32(p.Donate))
	binary.LittleEndian.PutUint16(buf[2868:2870], uint16(p.VemProEternal))
	EncodeWin1252CString(buf[2870:2876], p.PartyPassword)
	binary.LittleEndian.PutUint32(buf[2876:2880], uint32(p.IsNewbieRe))
	EncodeQuest(buf[2880:2880+QuestSize], p.QuestDiaria)
	EncodeWin1252CString(buf[2936:2952], p.BlockPass)
	if p.IsBlocked {
		buf[2952] = 1
	}
	return buf, nil
}

// GuildInfoPacket mirrors the 76-byte C++ MSG_GuildInfo (0x0E13).
type GuildInfoPacket struct {
	Header    Header
	Guild     int32
	GuildInfo GuildInfo
}

func DecodeGuildInfo(raw []byte) (GuildInfoPacket, error) {
	if len(raw) != GuildInfoPacketSize {
		return GuildInfoPacket{}, fmt.Errorf("%w: GuildInfo got %d, want %d", ErrPacketSize, len(raw), GuildInfoPacketSize)
	}
	hdr, err := DecodeHeader(raw)
	if err != nil {
		return GuildInfoPacket{}, err
	}
	if hdr.Type != OpGuildInfo {
		return GuildInfoPacket{}, fmt.Errorf("%w: got 0x%04x, want 0x%04x", ErrPacketOpcode, hdr.Type, OpGuildInfo)
	}
	return GuildInfoPacket{
		Header:    hdr,
		Guild:     int32(binary.LittleEndian.Uint32(raw[12:16])),
		GuildInfo: DecodeGuildInfoStruct(raw[16 : 16+GuildInfoSize]),
	}, nil
}

func EncodeGuildInfo(p GuildInfoPacket) ([]byte, error) {
	hdr := p.Header
	hdr.Size = GuildInfoPacketSize
	if hdr.Type == 0 {
		hdr.Type = OpGuildInfo
	}
	if hdr.Type != OpGuildInfo {
		return nil, fmt.Errorf("%w: got 0x%04x, want 0x%04x", ErrPacketOpcode, hdr.Type, OpGuildInfo)
	}
	buf := make([]byte, GuildInfoPacketSize)
	_ = EncodeHeader(buf, hdr)
	binary.LittleEndian.PutUint32(buf[12:16], uint32(p.Guild))
	EncodeGuildInfoStruct(buf[16:16+GuildInfoSize], p.GuildInfo)
	return buf, nil
}
