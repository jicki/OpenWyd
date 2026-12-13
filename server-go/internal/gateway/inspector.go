package gateway

import (
	"context"
	"encoding/binary"
	"fmt"

	"openwyd/server-go/internal/protocol"
)

// Direction identifies the traffic direction of a proxied 7.69 packet.
type Direction string

const (
	DirectionC2S Direction = "c2s"
	DirectionS2C Direction = "s2c"
)

// DomainRoute identifies the target modular domain for a 7.69 opcode.
type DomainRoute string

const (
	RouteAuth        DomainRoute = "auth"
	RouteWorld       DomainRoute = "world"
	RouteEconomy     DomainRoute = "economy"
	RouteGuild       DomainRoute = "guild"
	RoutePassthrough DomainRoute = "passthrough"
)

// PacketMeta describes a non-destructively inspected 7.69 wire packet.
type PacketMeta struct {
	Opcode    uint16
	Size      uint16
	ClientID  uint16
	Direction Direction
	Route     DomainRoute
}

// OpcodeLabel returns the canonical lowercase 4-digit hex Prometheus label for Opcode.
func (m PacketMeta) OpcodeLabel() string {
	return fmt.Sprintf("0x%04x", m.Opcode)
}

// OpcodeHook is a non-destructive observer invoked when a complete 7.69 frame
// matching a registered opcode is observed on the wire.
type OpcodeHook func(ctx context.Context, meta PacketMeta, plaintext []byte)

// ClassifyOpcode maps known 7.69 opcodes to their modular domain boundary.
func ClassifyOpcode(opcode uint16) DomainRoute {
	switch opcode {
	case protocol.OpAccountLogin,
		protocol.OpDBAccountLogin,
		protocol.OpDBCNFAccountLogin,
		protocol.OpDBCreateCharacter,
		protocol.OpDBCharacterLogin,
		protocol.OpDBCNFCharacterLogin,
		protocol.OpDBDeleteCharacter,
		protocol.OpDBSavingQuit,
		protocol.OpDBCNFAccountLogOut,
		protocol.OpAccountSecure,
		protocol.OpAccountSecureFail:
		return RouteAuth
	case 0x036C, // _MSG_Action
		0x0366, // _MSG_Action2
		0x0368, // _MSG_Action3
		0x036A, // _MSG_Motion
		0x4101, // _MSG_SkillPresetSync
		0x4102, // _MSG_TranscendenceCast
		0x4105, // _MSG_SeasonProgress
		0x4106, // _MSG_SeasonClaim
		0x4107, // _MSG_RoyalArenaQueue
		0x4108, // _MSG_AutoHuntConfig
		0x4109, // _MSG_QuestProgress
		0x410A, // _MSG_MailAction
		protocol.OpDBSaveMob,
		protocol.OpSavingQuit:
		return RouteWorld
	case 0x036B, // _MSG_UpdateEquip
		0x0376, // _MSG_TradingItem
		0x4103, // _MSG_EquipEnhanceV2
		0x4104: // _MSG_EquipTransfer
		return RouteEconomy
	case protocol.OpGuildInfo,
		protocol.OpWar,
		protocol.OpGuildAlly,
		protocol.OpGuildZoneReport,
		protocol.OpGuildReport,
		protocol.OpUpdateExpRanking,
		protocol.OpGrindRankingData:
		return RouteGuild
	default:
		return RoutePassthrough
	}
}

type inspectedPacket struct {
	meta      PacketMeta
	plaintext []byte
}

// streamInspector non-destructively frames and decodes copies of a 7.69 CPSock
// byte stream to extract opcodes for metrics and routing hooks without ever
// mutating the forwarded wire bytes.
type streamInspector struct {
	direction Direction
	initDone  bool
	buf       []byte
}

func newStreamInspector(dir Direction, expectInitCode bool) *streamInspector {
	return &streamInspector{
		direction: dir,
		initDone:  !expectInitCode,
	}
}

// Feed appends a copy of chunk to the inspection buffer and returns every
// complete 7.69 packet decoded from the stream so far.
func (s *streamInspector) Feed(chunk []byte) []inspectedPacket {
	if len(chunk) == 0 {
		return nil
	}
	s.buf = append(s.buf, chunk...)

	if !s.initDone {
		if len(s.buf) < 4 {
			return nil
		}
		if binary.LittleEndian.Uint32(s.buf[:4]) == protocol.InitCode {
			s.buf = s.buf[4:]
		}
		s.initDone = true
	}

	var out []inspectedPacket
	for len(s.buf) >= 2 {
		size := int(binary.LittleEndian.Uint16(s.buf[:2]))
		if size < protocol.HeaderSize || size > protocol.MaxMessageSize {
			// Stream is not valid CPSock framing; reset inspector buffer without affecting proxy stream.
			s.buf = s.buf[:0]
			break
		}
		if len(s.buf) < size {
			break
		}

		frame := make([]byte, size)
		copy(frame, s.buf[:size])
		s.buf = s.buf[size:]

		plain, err := protocol.DecodeFrame(frame)
		if err != nil {
			continue
		}
		hdr, err := protocol.DecodeHeader(plain)
		if err != nil {
			continue
		}
		out = append(out, inspectedPacket{
			meta: PacketMeta{
				Opcode:    hdr.Type,
				Size:      hdr.Size,
				ClientID:  hdr.ID,
				Direction: s.direction,
				Route:     ClassifyOpcode(hdr.Type),
			},
			plaintext: plain,
		})
	}
	return out
}
