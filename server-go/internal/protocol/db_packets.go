package protocol

import (
	"encoding/binary"
	"fmt"
)

// Additional 7.69 DBServer <-> GameServer opcodes verified against Servidor/Source/Code/Basedef.h.
const (
	OpDBNoNeedSave              uint16 = 0x0805 // 5  | FLAG_GAME2DB
	OpDBDeleteCharacter         uint16 = 0x0809 // 9  | FLAG_GAME2DB
	OpGuildZoneReport           uint16 = 0x080D // 13 | FLAG_GAME2DB

	OpDBSavingQuit              uint16 = 0x040A // 10 | FLAG_DB2GAME
	OpDBCNFAccountLogOut        uint16 = 0x040B // 11 | FLAG_DB2GAME
	OpDBClientMessage           uint16 = 0x0413 // 19 | FLAG_DB2GAME
	OpDBCheckPrimaryAccount     uint16 = 0x0414 // 20 | FLAG_DB2GAME
	OpDBCNFCharacterLogin       uint16 = 0x0417 // 23 | FLAG_DB2GAME
	OpDBCNFNewCharacter         uint16 = 0x0418 // 24 | FLAG_DB2GAME
	OpDBCNFDeleteCharacter      uint16 = 0x0419 // 25 | FLAG_DB2GAME
	OpDBNewAccountFail          uint16 = 0x041A // 26 | FLAG_DB2GAME
	OpDBCharacterLoginFail      uint16 = 0x041C // 28 | FLAG_DB2GAME
	OpDBNewCharacterFail        uint16 = 0x041D // 29 | FLAG_DB2GAME
	OpDBDeleteCharacterFail     uint16 = 0x041E // 30 | FLAG_DB2GAME
	OpDBAlreadyPlaying          uint16 = 0x041F // 31 | FLAG_DB2GAME
	OpDBStillPlaying            uint16 = 0x0420 // 32 | FLAG_DB2GAME
	OpDBAccountLoginFailAccount uint16 = 0x0421 // 33 | FLAG_DB2GAME
	OpDBAccountLoginFailPass    uint16 = 0x0422 // 34 | FLAG_DB2GAME
	OpDBSetIndex                uint16 = 0x0423 // 35 | FLAG_DB2GAME
	OpDBAccountLoginFailBlock   uint16 = 0x0424 // 36 | FLAG_DB2GAME
	OpDBAccountLoginFailDisable uint16 = 0x0425 // 37 | FLAG_DB2GAME
	OpGuildReport               uint16 = 0x0427 // 39 | FLAG_DB2GAME

	OpWar                       uint16 = 0x0E0E // 14 | FLAG_CLIENT2GAME | FLAG_DB2GAME | FLAG_GAME2DB
	OpGuildAlly                 uint16 = 0x0E12 // 18 | FLAG_CLIENT2GAME | FLAG_DB2GAME | FLAG_GAME2DB
	OpAccountSecure             uint16 = 0x0FDE // 222 | all 4 flags
	OpAccountSecureFail         uint16 = 0x0FDF // 223 | all 4 flags

	OpGrindRankingData          uint16 = 0x4501 // 1 | FLAG_NEW | FLAG_DB2GAME | FLAG_GAME2CLIENT
	OpUpdateExpRanking          uint16 = 0x4D02 // 2 | FLAG_NEW | FLAG_DB2GAME | FLAG_GAME2DB | FLAG_GAME2CLIENT
)

// Exact C++ struct byte sizes on Linux LP64 verified via g++ against Servidor/Source/Code/Basedef.h.
const (
	StandardPacketSize              = 12
	StandardParmPacketSize          = 16
	StandardParm2PacketSize         = 20
	StandardParm3PacketSize         = 24
	StandardParm4PacketSize         = 28
	DeleteCharacterPacketSize       = 44
	DBCNFSelCharPacketSize          = 920 // MSG_CNFNewCharacter / MSG_CNFDeleteCharacter
	DBCNFCharacterLoginPacketSize   = 1728
	DBSavingQuitPacketSize          = 32
	DBClientMessagePacketSize       = 108
	DBCheckPrimaryAccountPacketSize = 44
	AccountSecurePacketSize         = 32
	GuildAllyPacketSize             = 20
	GuildZoneReportPacketSize       = 32
	GuildReportPacketSize           = 212
	RankingStructSize               = 60
	UpdateExpRankingPacketSize      = 72
	SendExpRankingPacketSize        = 196

	MessageLength    = 96
	MaxGuildZone     = 5
	MaxServer        = 10
	Ext2Size         = 360
	RankingNameLen   = 32
)

// EncodeWin1252CStringNULSafe encodes s into dst using WINDOWS-1252 and guarantees
// at least one trailing 0x00 terminator when len(dst) > 0.
func EncodeWin1252CStringNULSafe(dst []byte, s string) {
	if len(dst) == 0 {
		return
	}
	clear(dst)
	EncodeWin1252CString(dst[:len(dst)-1], s)
}

// StandardPacket mirrors the 12-byte C++ MSG_STANDARD.
type StandardPacket struct {
	Header Header
}

func EncodeStandard(h Header) []byte {
	h.Size = StandardPacketSize
	buf := make([]byte, StandardPacketSize)
	_ = EncodeHeader(buf, h)
	return buf
}

// StandardParmPacket mirrors the 16-byte C++ MSG_STANDARDPARM.
type StandardParmPacket struct {
	Header Header
	Parm   int32
}

func EncodeStandardParm(h Header, parm int32) []byte {
	h.Size = StandardParmPacketSize
	buf := make([]byte, StandardParmPacketSize)
	_ = EncodeHeader(buf, h)
	binary.LittleEndian.PutUint32(buf[12:16], uint32(parm))
	return buf
}

func DecodeStandardParm(raw []byte) (StandardParmPacket, error) {
	if len(raw) != StandardParmPacketSize {
		return StandardParmPacket{}, fmt.Errorf("%w: StandardParm got %d, want %d", ErrPacketSize, len(raw), StandardParmPacketSize)
	}
	hdr, err := DecodeHeader(raw)
	if err != nil {
		return StandardParmPacket{}, err
	}
	return StandardParmPacket{
		Header: hdr,
		Parm:   int32(binary.LittleEndian.Uint32(raw[12:16])),
	}, nil
}

// StandardParm2Packet mirrors the 20-byte C++ MSG_STANDARDPARM2 (used by _MSG_War, _MSG_GuildAlly).
type StandardParm2Packet struct {
	Header Header
	Parm1  int32
	Parm2  int32
}

func EncodeStandardParm2(h Header, parm1, parm2 int32) []byte {
	h.Size = StandardParm2PacketSize
	buf := make([]byte, StandardParm2PacketSize)
	_ = EncodeHeader(buf, h)
	binary.LittleEndian.PutUint32(buf[12:16], uint32(parm1))
	binary.LittleEndian.PutUint32(buf[16:20], uint32(parm2))
	return buf
}

func DecodeStandardParm2(raw []byte) (StandardParm2Packet, error) {
	if len(raw) != StandardParm2PacketSize {
		return StandardParm2Packet{}, fmt.Errorf("%w: StandardParm2 got %d, want %d", ErrPacketSize, len(raw), StandardParm2PacketSize)
	}
	hdr, err := DecodeHeader(raw)
	if err != nil {
		return StandardParm2Packet{}, err
	}
	return StandardParm2Packet{
		Header: hdr,
		Parm1:  int32(binary.LittleEndian.Uint32(raw[12:16])),
		Parm2:  int32(binary.LittleEndian.Uint32(raw[16:20])),
	}, nil
}

// StandardParm3Packet mirrors the 24-byte C++ MSG_STANDARDPARM3 (used by _MSG_DBSetIndex).
type StandardParm3Packet struct {
	Header Header
	Parm1  int32
	Parm2  int32
	Parm3  int32
}

func EncodeStandardParm3(h Header, parm1, parm2, parm3 int32) []byte {
	h.Size = StandardParm3PacketSize
	buf := make([]byte, StandardParm3PacketSize)
	_ = EncodeHeader(buf, h)
	binary.LittleEndian.PutUint32(buf[12:16], uint32(parm1))
	binary.LittleEndian.PutUint32(buf[16:20], uint32(parm2))
	binary.LittleEndian.PutUint32(buf[20:24], uint32(parm3))
	return buf
}

func DecodeStandardParm3(raw []byte) (StandardParm3Packet, error) {
	if len(raw) != StandardParm3PacketSize {
		return StandardParm3Packet{}, fmt.Errorf("%w: StandardParm3 got %d, want %d", ErrPacketSize, len(raw), StandardParm3PacketSize)
	}
	hdr, err := DecodeHeader(raw)
	if err != nil {
		return StandardParm3Packet{}, err
	}
	return StandardParm3Packet{
		Header: hdr,
		Parm1:  int32(binary.LittleEndian.Uint32(raw[12:16])),
		Parm2:  int32(binary.LittleEndian.Uint32(raw[16:20])),
		Parm3:  int32(binary.LittleEndian.Uint32(raw[20:24])),
	}, nil
}

// DBDeleteCharacterPacket mirrors the 44-byte C++ MSG_DeleteCharacter (0x0809).
type DBDeleteCharacterPacket struct {
	Header   Header
	Slot     int32
	MobName  string
	Password string
}

func DecodeDBDeleteCharacter(raw []byte) (DBDeleteCharacterPacket, error) {
	if len(raw) != DeleteCharacterPacketSize {
		return DBDeleteCharacterPacket{}, fmt.Errorf("%w: DBDeleteCharacter got %d, want %d", ErrPacketSize, len(raw), DeleteCharacterPacketSize)
	}
	hdr, err := DecodeHeader(raw)
	if err != nil {
		return DBDeleteCharacterPacket{}, err
	}
	if hdr.Type != OpDBDeleteCharacter {
		return DBDeleteCharacterPacket{}, fmt.Errorf("%w: got 0x%04x, want 0x%04x", ErrPacketOpcode, hdr.Type, OpDBDeleteCharacter)
	}
	return DBDeleteCharacterPacket{
		Header:   hdr,
		Slot:     int32(binary.LittleEndian.Uint32(raw[12:16])),
		MobName:  DecodeWin1252CString(raw[16:32]),
		Password: DecodeWin1252CString(raw[32:44]),
	}, nil
}

func EncodeDBDeleteCharacter(p DBDeleteCharacterPacket) ([]byte, error) {
	hdr := p.Header
	hdr.Size = DeleteCharacterPacketSize
	if hdr.Type == 0 {
		hdr.Type = OpDBDeleteCharacter
	}
	if hdr.Type != OpDBDeleteCharacter {
		return nil, fmt.Errorf("%w: got 0x%04x, want 0x%04x", ErrPacketOpcode, hdr.Type, OpDBDeleteCharacter)
	}
	buf := make([]byte, DeleteCharacterPacketSize)
	_ = EncodeHeader(buf, hdr)
	binary.LittleEndian.PutUint32(buf[12:16], uint32(p.Slot))
	EncodeWin1252CStringNULSafe(buf[16:32], p.MobName)
	EncodeWin1252CStringNULSafe(buf[32:44], p.Password)
	return buf, nil
}

// DBCNFSelCharPacket mirrors the 920-byte C++ MSG_CNFNewCharacter / MSG_CNFDeleteCharacter
// (OpDBCNFNewCharacter 0x0418 or OpDBCNFDeleteCharacter 0x0419).
type DBCNFSelCharPacket struct {
	Header  Header
	SelChar SelChar
}

func EncodeDBCNFSelChar(p DBCNFSelCharPacket) ([]byte, error) {
	hdr := p.Header
	hdr.Size = DBCNFSelCharPacketSize
	if hdr.Type != OpDBCNFNewCharacter && hdr.Type != OpDBCNFDeleteCharacter {
		return nil, fmt.Errorf("%w: got 0x%04x, want 0x%04x or 0x%04x", ErrPacketOpcode, hdr.Type, OpDBCNFNewCharacter, OpDBCNFDeleteCharacter)
	}
	buf := make([]byte, DBCNFSelCharPacketSize)
	_ = EncodeHeader(buf, hdr)
	// Bytes 12..16 are 4-byte alignment padding before STRUCT_SELCHAR.
	EncodeSelChar(buf[16:16+SelCharSize], p.SelChar)
	return buf, nil
}

func DecodeDBCNFSelChar(raw []byte) (DBCNFSelCharPacket, error) {
	if len(raw) != DBCNFSelCharPacketSize {
		return DBCNFSelCharPacket{}, fmt.Errorf("%w: DBCNFSelChar got %d, want %d", ErrPacketSize, len(raw), DBCNFSelCharPacketSize)
	}
	hdr, err := DecodeHeader(raw)
	if err != nil {
		return DBCNFSelCharPacket{}, err
	}
	if hdr.Type != OpDBCNFNewCharacter && hdr.Type != OpDBCNFDeleteCharacter {
		return DBCNFSelCharPacket{}, fmt.Errorf("%w: got 0x%04x, want 0x%04x or 0x%04x", ErrPacketOpcode, hdr.Type, OpDBCNFNewCharacter, OpDBCNFDeleteCharacter)
	}
	return DBCNFSelCharPacket{
		Header:  hdr,
		SelChar: DecodeSelChar(raw[16 : 16+SelCharSize]),
	}, nil
}

// DBCNFCharacterLoginPacket mirrors the 1,728-byte C++ MSG_CNFCharacterLogin (0x0417).
type DBCNFCharacterLoginPacket struct {
	Header     Header
	PosX       int16
	PosY       int16
	Mob        Mob
	Slot       uint16
	ClientID   uint16
	Weather    uint16
	ShortSkill [ShortSkillLength]byte
	Ext1Data   [8]int32
	Affect     [MaxAffect]Affect
	Ext2       [Ext2Size]byte
}

func EncodeDBCNFCharacterLogin(p DBCNFCharacterLoginPacket) ([]byte, error) {
	hdr := p.Header
	hdr.Size = DBCNFCharacterLoginPacketSize
	if hdr.Type == 0 {
		hdr.Type = OpDBCNFCharacterLogin
	}
	if hdr.Type != OpDBCNFCharacterLogin {
		return nil, fmt.Errorf("%w: got 0x%04x, want 0x%04x", ErrPacketOpcode, hdr.Type, OpDBCNFCharacterLogin)
	}
	buf := make([]byte, DBCNFCharacterLoginPacketSize)
	_ = EncodeHeader(buf, hdr)
	binary.LittleEndian.PutUint16(buf[12:14], uint16(p.PosX))
	binary.LittleEndian.PutUint16(buf[14:16], uint16(p.PosY))
	EncodeMob(buf[16:16+MobSize], p.Mob)
	binary.LittleEndian.PutUint16(buf[1056:1058], p.Slot)
	binary.LittleEndian.PutUint16(buf[1058:1060], p.ClientID)
	binary.LittleEndian.PutUint16(buf[1060:1062], p.Weather)
	copy(buf[1062:1078], p.ShortSkill[:])
	// Bytes 1078..1080 are 2-byte alignment padding before Ext1.
	for i := 0; i < 8; i++ {
		binary.LittleEndian.PutUint32(buf[1080+i*4:1084+i*4], uint32(p.Ext1Data[i]))
	}
	for i := 0; i < MaxAffect; i++ {
		off := 1112 + i*AffectSize
		EncodeAffect(buf[off:off+AffectSize], p.Affect[i])
	}
	copy(buf[1368:1368+Ext2Size], p.Ext2[:])
	return buf, nil
}

func DecodeDBCNFCharacterLogin(raw []byte) (DBCNFCharacterLoginPacket, error) {
	if len(raw) != DBCNFCharacterLoginPacketSize {
		return DBCNFCharacterLoginPacket{}, fmt.Errorf("%w: DBCNFCharacterLogin got %d, want %d", ErrPacketSize, len(raw), DBCNFCharacterLoginPacketSize)
	}
	hdr, err := DecodeHeader(raw)
	if err != nil {
		return DBCNFCharacterLoginPacket{}, err
	}
	if hdr.Type != OpDBCNFCharacterLogin {
		return DBCNFCharacterLoginPacket{}, fmt.Errorf("%w: got 0x%04x, want 0x%04x", ErrPacketOpcode, hdr.Type, OpDBCNFCharacterLogin)
	}
	var p DBCNFCharacterLoginPacket
	p.Header = hdr
	p.PosX = int16(binary.LittleEndian.Uint16(raw[12:14]))
	p.PosY = int16(binary.LittleEndian.Uint16(raw[14:16]))
	p.Mob = DecodeMob(raw[16 : 16+MobSize])
	p.Slot = binary.LittleEndian.Uint16(raw[1056:1058])
	p.ClientID = binary.LittleEndian.Uint16(raw[1058:1060])
	p.Weather = binary.LittleEndian.Uint16(raw[1060:1062])
	copy(p.ShortSkill[:], raw[1062:1078])
	for i := 0; i < 8; i++ {
		p.Ext1Data[i] = int32(binary.LittleEndian.Uint32(raw[1080+i*4 : 1084+i*4]))
	}
	for i := 0; i < MaxAffect; i++ {
		off := 1112 + i*AffectSize
		p.Affect[i] = DecodeAffect(raw[off : off+AffectSize])
	}
	copy(p.Ext2[:], raw[1368:1368+Ext2Size])
	return p, nil
}

const (
	ext2WydeOffset = Ext2Size - 8 // 352 == Dummy[118..125]
)

// SetExt2WydeExtra embeds a backwards-compatible 8-byte 'WYDE' trailer at the end of Ext2.Dummy
// carrying ClassMaster, Citizen, and MortalFace without changing the 1,728-byte packet size.
func (p *DBCNFCharacterLoginPacket) SetExt2WydeExtra(classMaster, citizen, mortalFace uint8) {
	p.Ext2[ext2WydeOffset+0] = 'W'
	p.Ext2[ext2WydeOffset+1] = 'Y'
	p.Ext2[ext2WydeOffset+2] = 'D'
	p.Ext2[ext2WydeOffset+3] = 'E'
	p.Ext2[ext2WydeOffset+4] = classMaster
	p.Ext2[ext2WydeOffset+5] = citizen
	p.Ext2[ext2WydeOffset+6] = mortalFace
	p.Ext2[ext2WydeOffset+7] = 0
}

// ParseExt2WydeExtra decodes the 'WYDE' trailer from Ext2.Dummy if present.
func (p DBCNFCharacterLoginPacket) ParseExt2WydeExtra() (classMaster, citizen, mortalFace uint8, ok bool) {
	if p.Ext2[ext2WydeOffset+0] != 'W' ||
		p.Ext2[ext2WydeOffset+1] != 'Y' ||
		p.Ext2[ext2WydeOffset+2] != 'D' ||
		p.Ext2[ext2WydeOffset+3] != 'E' {
		return 0, 0, 0, false
	}
	return p.Ext2[ext2WydeOffset+4], p.Ext2[ext2WydeOffset+5], p.Ext2[ext2WydeOffset+6], true
}

// DBSavingQuitPacket mirrors the 32-byte C++ MSG_DBSavingQuit (0x040A, DB -> Game).
type DBSavingQuitPacket struct {
	Header      Header
	AccountName string
	Mode        int32
}

func EncodeDBSavingQuit(p DBSavingQuitPacket) []byte {
	hdr := p.Header
	hdr.Size = DBSavingQuitPacketSize
	if hdr.Type == 0 {
		hdr.Type = OpDBSavingQuit
	}
	buf := make([]byte, DBSavingQuitPacketSize)
	_ = EncodeHeader(buf, hdr)
	EncodeWin1252CStringNULSafe(buf[12:28], p.AccountName)
	binary.LittleEndian.PutUint32(buf[28:32], uint32(p.Mode))
	return buf
}

func DecodeDBSavingQuit(raw []byte) (DBSavingQuitPacket, error) {
	if len(raw) != DBSavingQuitPacketSize {
		return DBSavingQuitPacket{}, fmt.Errorf("%w: DBSavingQuit got %d, want %d", ErrPacketSize, len(raw), DBSavingQuitPacketSize)
	}
	hdr, err := DecodeHeader(raw)
	if err != nil {
		return DBSavingQuitPacket{}, err
	}
	if hdr.Type != OpDBSavingQuit {
		return DBSavingQuitPacket{}, fmt.Errorf("%w: got 0x%04x, want 0x%04x", ErrPacketOpcode, hdr.Type, OpDBSavingQuit)
	}
	return DBSavingQuitPacket{
		Header:      hdr,
		AccountName: DecodeWin1252CString(raw[12:28]),
		Mode:        int32(binary.LittleEndian.Uint32(raw[28:32])),
	}, nil
}

// DBClientMessagePacket mirrors the 108-byte C++ MSG_DBClientMessage (0x0413).
type DBClientMessagePacket struct {
	Header Header
	String string
}

// EncodeUTF8CStringNULSafe writes s as UTF-8 into dst without splitting a
// multi-byte rune and guarantees a trailing NUL byte.
func EncodeUTF8CStringNULSafe(dst []byte, s string) {
	clear(dst)
	if len(dst) <= 1 || s == "" {
		return
	}
	limit := len(dst) - 1
	if len(s) <= limit {
		copy(dst, s)
		return
	}
	n := 0
	for i := range s {
		if i > limit {
			break
		}
		n = i
	}
	copy(dst[:n], s[:n])
}

func EncodeDBClientMessage(p DBClientMessagePacket) []byte {
	hdr := p.Header
	hdr.Size = DBClientMessagePacketSize
	if hdr.Type == 0 {
		hdr.Type = OpDBClientMessage
	}
	buf := make([]byte, DBClientMessagePacketSize)
	_ = EncodeHeader(buf, hdr)
	EncodeUTF8CStringNULSafe(buf[12:12+MessageLength], p.String)
	return buf
}

// DBCheckPrimaryAccountPacket mirrors the 44-byte C++ MSG_DBCheckPrimaryAccount (0x0414).
type DBCheckPrimaryAccountPacket struct {
	Header      Header
	AccountName string
	Mac         [4]uint32
}

func EncodeDBCheckPrimaryAccount(p DBCheckPrimaryAccountPacket) []byte {
	hdr := p.Header
	hdr.Size = DBCheckPrimaryAccountPacketSize
	if hdr.Type == 0 {
		hdr.Type = OpDBCheckPrimaryAccount
	}
	buf := make([]byte, DBCheckPrimaryAccountPacketSize)
	_ = EncodeHeader(buf, hdr)
	EncodeWin1252CStringNULSafe(buf[12:28], p.AccountName)
	for i := 0; i < 4; i++ {
		binary.LittleEndian.PutUint32(buf[28+i*4:32+i*4], p.Mac[i])
	}
	return buf
}

// AccountSecurePacket mirrors the 32-byte C++ MSG_AccountSecure (0x0FDE).
type AccountSecurePacket struct {
	Header        Header
	NumericToken  string
	Unknown       [10]byte
	ChangeNumeric int32
}

func DecodeAccountSecure(raw []byte) (AccountSecurePacket, error) {
	if len(raw) != AccountSecurePacketSize {
		return AccountSecurePacket{}, fmt.Errorf("%w: AccountSecure got %d, want %d", ErrPacketSize, len(raw), AccountSecurePacketSize)
	}
	hdr, err := DecodeHeader(raw)
	if err != nil {
		return AccountSecurePacket{}, err
	}
	var p AccountSecurePacket
	p.Header = hdr
	p.NumericToken = DecodeWin1252CString(raw[12:18])
	copy(p.Unknown[:], raw[18:28])
	p.ChangeNumeric = int32(binary.LittleEndian.Uint32(raw[28:32]))
	return p, nil
}

// GuildZoneReportPacket mirrors the 32-byte C++ MSG_GuildZoneReport (0x080D).
type GuildZoneReportPacket struct {
	Header Header
	Guild  [MaxGuildZone]int32
}

func DecodeGuildZoneReport(raw []byte) (GuildZoneReportPacket, error) {
	if len(raw) != GuildZoneReportPacketSize {
		return GuildZoneReportPacket{}, fmt.Errorf("%w: GuildZoneReport got %d, want %d", ErrPacketSize, len(raw), GuildZoneReportPacketSize)
	}
	hdr, err := DecodeHeader(raw)
	if err != nil {
		return GuildZoneReportPacket{}, err
	}
	var p GuildZoneReportPacket
	p.Header = hdr
	for i := 0; i < MaxGuildZone; i++ {
		p.Guild[i] = int32(binary.LittleEndian.Uint32(raw[12+i*4 : 16+i*4]))
	}
	return p, nil
}

// GuildReportPacket mirrors the 212-byte C++ MSG_GuildReport (0x0427).
type GuildReportPacket struct {
	Header           Header
	ChargedGuildList [MaxServer][MaxGuildZone]int32
}

func EncodeGuildReport(p GuildReportPacket) []byte {
	hdr := p.Header
	hdr.Size = GuildReportPacketSize
	if hdr.Type == 0 {
		hdr.Type = OpGuildReport
	}
	buf := make([]byte, GuildReportPacketSize)
	_ = EncodeHeader(buf, hdr)
	off := 12
	for s := 0; s < MaxServer; s++ {
		for z := 0; z < MaxGuildZone; z++ {
			binary.LittleEndian.PutUint32(buf[off:off+4], uint32(p.ChargedGuildList[s][z]))
			off += 4
		}
	}
	return buf
}

// Ranking mirrors the 60-byte packed C++ STRUCT_RANKING.
type Ranking struct {
	Name        string
	Value       int64
	ClassMaster int32
	Level       int32
	Class       int32
	GuildIndex  int32
	Clan        int32
}

func DecodeRanking(b []byte) Ranking {
	return Ranking{
		Name:        DecodeWin1252CString(b[0:RankingNameLen]),
		Value:       int64(binary.LittleEndian.Uint64(b[32:40])),
		ClassMaster: int32(binary.LittleEndian.Uint32(b[40:44])),
		Level:       int32(binary.LittleEndian.Uint32(b[44:48])),
		Class:       int32(binary.LittleEndian.Uint32(b[48:52])),
		GuildIndex:  int32(binary.LittleEndian.Uint32(b[52:56])),
		Clan:        int32(binary.LittleEndian.Uint32(b[56:60])),
	}
}

func EncodeRanking(dst []byte, r Ranking) {
	clear(dst[:RankingStructSize])
	EncodeWin1252CStringNULSafe(dst[0:RankingNameLen], r.Name)
	binary.LittleEndian.PutUint64(dst[32:40], uint64(r.Value))
	binary.LittleEndian.PutUint32(dst[40:44], uint32(r.ClassMaster))
	binary.LittleEndian.PutUint32(dst[44:48], uint32(r.Level))
	binary.LittleEndian.PutUint32(dst[48:52], uint32(r.Class))
	binary.LittleEndian.PutUint32(dst[52:56], uint32(r.GuildIndex))
	binary.LittleEndian.PutUint32(dst[56:60], uint32(r.Clan))
}

// UpdateExpRankingPacket mirrors the 72-byte C++ MSG_UpdateExpRanking (0x4D02).
type UpdateExpRankingPacket struct {
	Header   Header
	RankInfo Ranking
}

func DecodeUpdateExpRanking(raw []byte) (UpdateExpRankingPacket, error) {
	if len(raw) != UpdateExpRankingPacketSize {
		return UpdateExpRankingPacket{}, fmt.Errorf("%w: UpdateExpRanking got %d, want %d", ErrPacketSize, len(raw), UpdateExpRankingPacketSize)
	}
	hdr, err := DecodeHeader(raw)
	if err != nil {
		return UpdateExpRankingPacket{}, err
	}
	if hdr.Type != OpUpdateExpRanking {
		return UpdateExpRankingPacket{}, fmt.Errorf("%w: got 0x%04x, want 0x%04x", ErrPacketOpcode, hdr.Type, OpUpdateExpRanking)
	}
	return UpdateExpRankingPacket{
		Header:   hdr,
		RankInfo: DecodeRanking(raw[12 : 12+RankingStructSize]),
	}, nil
}

func EncodeUpdateExpRanking(p UpdateExpRankingPacket) ([]byte, error) {
	hdr := p.Header
	hdr.Size = UpdateExpRankingPacketSize
	if hdr.Type == 0 {
		hdr.Type = OpUpdateExpRanking
	}
	if hdr.Type != OpUpdateExpRanking {
		return nil, fmt.Errorf("%w: got 0x%04x, want 0x%04x", ErrPacketOpcode, hdr.Type, OpUpdateExpRanking)
	}
	buf := make([]byte, UpdateExpRankingPacketSize)
	_ = EncodeHeader(buf, hdr)
	EncodeRanking(buf[12:12+RankingStructSize], p.RankInfo)
	return buf, nil
}
