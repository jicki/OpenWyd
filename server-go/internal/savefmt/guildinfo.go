package savefmt

import (
	"encoding/binary"
	"errors"
	"fmt"

	"openwyd/server-go/internal/protocol"
)

const (
	// GuildInfoRecordSize is sizeof(STRUCT_GUILDINFO) verified against Basedef.h.
	GuildInfoRecordSize = protocol.GuildInfoSize // 60

	// GuildInfoTableCount is the fixed slot count of CFileDB GuildInfo[65536].
	GuildInfoTableCount = 65536

	// GuildInfoTableSize is sizeof(STRUCT_GUILDINFO[65536]) = 3,932,160 bytes.
	GuildInfoTableSize = GuildInfoTableCount * GuildInfoRecordSize
)

var (
	// ErrInvalidGuildInfoSize is returned when a GuildInfo record or table has an invalid length.
	ErrInvalidGuildInfoSize = errors.New("savefmt: invalid guild info size")
)

// GuildInfoEntry mirrors one 60-byte STRUCT_GUILDINFO slot in Common/GuildInfo.
//
// Exact LP64 field offsets verified against Servidor/Source/Code/Basedef.h:
//   - Fame:          0..2   (int16)
//   - SubLeaderName: 2..50  (3 * char[16], WINDOWS-1252)
//   - Clan:          50..51 (int8)
//   - Citizen:       51..52 (int8)
//   - Sub1:          52..53 (int8)
//   - Sub2:          53..54 (int8)
//   - Sub3:          54..55 (int8)
//   - Pad:           55..56 (1-byte alignment padding; may be non-zero in legacy data)
//   - Nivel:         56..60 (int32)
type GuildInfoEntry struct {
	GuildID       uint16
	Fame          int16
	SubLeaderName [3]string
	Clan          int8
	Citizen       int8
	Sub1          int8
	Sub2          int8
	Sub3          int8
	Pad           byte
	Nivel         int32

	rawBase    [GuildInfoRecordSize]byte
	hasRawBase bool
}

// Protocol returns the wire-level protocol.GuildInfo view of this entry.
func (g GuildInfoEntry) Protocol() protocol.GuildInfo {
	return protocol.GuildInfo{
		Fame:          g.Fame,
		SubLeaderName: g.SubLeaderName,
		Clan:          g.Clan,
		Citizen:       g.Citizen,
		Sub1:          g.Sub1,
		Sub2:          g.Sub2,
		Sub3:          g.Sub3,
		Nivel:         g.Nivel,
	}
}

// SetProtocol updates all wire-level fields from a protocol.GuildInfo value.
func (g *GuildInfoEntry) SetProtocol(p protocol.GuildInfo) {
	g.Fame = p.Fame
	g.SubLeaderName = p.SubLeaderName
	g.Clan = p.Clan
	g.Citizen = p.Citizen
	g.Sub1 = p.Sub1
	g.Sub2 = p.Sub2
	g.Sub3 = p.Sub3
	g.Nivel = p.Nivel
}

// MarshalBinary serializes a single GuildInfoEntry into a 60-byte STRUCT_GUILDINFO slice.
func (g GuildInfoEntry) MarshalBinary() ([]byte, error) {
	buf := make([]byte, GuildInfoRecordSize)
	encodeGuildInfoEntry(buf, g)
	return buf, nil
}

// ParseGuildInfoRecord decodes one 60-byte STRUCT_GUILDINFO record.
func ParseGuildInfoRecord(raw []byte, guildID uint16) (GuildInfoEntry, error) {
	if len(raw) != GuildInfoRecordSize {
		return GuildInfoEntry{}, fmt.Errorf("%w: record got %d bytes, want %d", ErrInvalidGuildInfoSize, len(raw), GuildInfoRecordSize)
	}
	return decodeGuildInfoEntry(raw, guildID), nil
}

// ParseGuildInfoTable decodes a contiguous table of 60-byte STRUCT_GUILDINFO
// records (such as Servidor/Data/Common/GuildInfo with 65,536 entries).
func ParseGuildInfoTable(raw []byte) ([]GuildInfoEntry, error) {
	if len(raw)%GuildInfoRecordSize != 0 {
		return nil, fmt.Errorf("%w: table length %d is not a multiple of %d", ErrInvalidGuildInfoSize, len(raw), GuildInfoRecordSize)
	}
	count := len(raw) / GuildInfoRecordSize
	if count > GuildInfoTableCount {
		return nil, fmt.Errorf("%w: table has %d entries, max %d", ErrInvalidGuildInfoSize, count, GuildInfoTableCount)
	}

	entries := make([]GuildInfoEntry, count)
	for i := 0; i < count; i++ {
		off := i * GuildInfoRecordSize
		entries[i] = decodeGuildInfoEntry(raw[off:off+GuildInfoRecordSize], uint16(i))
	}
	return entries, nil
}

// MarshalGuildInfoTable serializes a slice of GuildInfoEntry values into a
// contiguous 60*len(entries)-byte binary table.
func MarshalGuildInfoTable(entries []GuildInfoEntry) ([]byte, error) {
	if len(entries) > GuildInfoTableCount {
		return nil, fmt.Errorf("%w: got %d entries, max %d", ErrInvalidGuildInfoSize, len(entries), GuildInfoTableCount)
	}
	buf := make([]byte, len(entries)*GuildInfoRecordSize)
	for i, e := range entries {
		off := i * GuildInfoRecordSize
		encodeGuildInfoEntry(buf[off:off+GuildInfoRecordSize], e)
	}
	return buf, nil
}

func decodeGuildInfoEntry(rec []byte, guildID uint16) GuildInfoEntry {
	p := protocol.DecodeGuildInfoStruct(rec)
	e := GuildInfoEntry{
		GuildID:       guildID,
		Fame:          p.Fame,
		SubLeaderName: p.SubLeaderName,
		Clan:          p.Clan,
		Citizen:       p.Citizen,
		Sub1:          p.Sub1,
		Sub2:          p.Sub2,
		Sub3:          p.Sub3,
		Pad:           rec[55],
		Nivel:         p.Nivel,
		hasRawBase:    true,
	}
	copy(e.rawBase[:], rec)
	return e
}

func encodeGuildInfoEntry(dst []byte, g GuildInfoEntry) {
	if g.hasRawBase {
		copy(dst, g.rawBase[:])
	}
	binary.LittleEndian.PutUint16(dst[0:2], uint16(g.Fame))
	for i := 0; i < 3; i++ {
		off := 2 + i*protocol.NameLength
		writeWin1252CStringPreserving(dst[off:off+protocol.NameLength], g.SubLeaderName[i], g.hasRawBase)
	}
	dst[50] = byte(g.Clan)
	dst[51] = byte(g.Citizen)
	dst[52] = byte(g.Sub1)
	dst[53] = byte(g.Sub2)
	dst[54] = byte(g.Sub3)
	dst[55] = g.Pad
	binary.LittleEndian.PutUint32(dst[56:60], uint32(g.Nivel))
}
