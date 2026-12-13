package gateway

import (
	"net/http"
	"net/http/httptest"
	"testing"

	"openwyd/server-go/internal/protocol"
)

func TestClassifyOpcodeWydMExtensions(t *testing.T) {
	tests := []struct {
		name   string
		opcode uint16
		want   DomainRoute
	}{
		{name: "SkillPresetSync", opcode: 0x4101, want: RouteWorld},
		{name: "TranscendenceCast", opcode: 0x4102, want: RouteWorld},
		{name: "EquipEnhanceV2", opcode: 0x4103, want: RouteEconomy},
		{name: "EquipTransfer", opcode: 0x4104, want: RouteEconomy},
		{name: "SeasonProgress", opcode: 0x4105, want: RouteWorld},
		{name: "SeasonClaim", opcode: 0x4106, want: RouteWorld},
		{name: "RoyalArenaQueue", opcode: 0x4107, want: RouteWorld},
		{name: "AutoHuntConfig", opcode: 0x4108, want: RouteWorld},
		{name: "QuestProgress", opcode: 0x4109, want: RouteWorld},
		{name: "MailAction", opcode: 0x410A, want: RouteWorld},
		{name: "AccountLogin", opcode: protocol.OpAccountLogin, want: RouteAuth},
		{name: "GuildInfo", opcode: protocol.OpGuildInfo, want: RouteGuild},
		{name: "UnknownPassthrough", opcode: 0x4199, want: RoutePassthrough},
	}

	for _, tc := range tests {
		t.Run(tc.name, func(t *testing.T) {
			got := ClassifyOpcode(tc.opcode)
			if got != tc.want {
				t.Fatalf("ClassifyOpcode(0x%04x) = %q, want %q", tc.opcode, got, tc.want)
			}
		})
	}
}

func TestStreamInspectorClassifiesWydMFrames(t *testing.T) {
	hdr := protocol.Header{
		Size: protocol.HeaderSize,
		Type: 0x4103,
		ID:   7,
	}
	plain := make([]byte, protocol.HeaderSize)
	if err := protocol.EncodeHeader(plain, hdr); err != nil {
		t.Fatalf("EncodeHeader: %v", err)
	}
	wire, err := protocol.EncodeFrame(plain, 1)
	if err != nil {
		t.Fatalf("EncodeFrame: %v", err)
	}

	insp := newStreamInspector(DirectionC2S, false)
	pkts := insp.Feed(wire)
	if len(pkts) != 1 {
		t.Fatalf("Feed returned %d packets, want 1", len(pkts))
	}
	if pkts[0].meta.Opcode != 0x4103 {
		t.Fatalf("Opcode = 0x%04x, want 0x4103", pkts[0].meta.Opcode)
	}
	if pkts[0].meta.Route != RouteEconomy {
		t.Fatalf("Route = %q, want %q", pkts[0].meta.Route, RouteEconomy)
	}
	if pkts[0].meta.OpcodeLabel() != "0x4103" {
		t.Fatalf("OpcodeLabel = %q, want 0x4103", pkts[0].meta.OpcodeLabel())
	}
}

func TestClientIPBehindTrustedProxy(t *testing.T) {
	t.Run("honors rightmost untrusted XFF from private proxy", func(t *testing.T) {
		req := httptest.NewRequest(http.MethodGet, "/ws", nil)
		req.RemoteAddr = "172.18.0.5:54321"
		req.Header.Set("X-Forwarded-For", "1.2.3.4, 203.0.113.10, 10.0.0.2")
		if got := clientIP(req); got != "203.0.113.10" {
			t.Fatalf("clientIP = %q, want 203.0.113.10", got)
		}
	})

	t.Run("ignores spoofed XFF from public peer", func(t *testing.T) {
		req := httptest.NewRequest(http.MethodGet, "/ws", nil)
		req.RemoteAddr = "198.51.100.7:54321"
		req.Header.Set("X-Forwarded-For", "203.0.113.99")
		if got := clientIP(req); got != "198.51.100.7" {
			t.Fatalf("clientIP = %q, want 198.51.100.7", got)
		}
	})

	t.Run("falls back to X-Real-IP from loopback proxy", func(t *testing.T) {
		req := httptest.NewRequest(http.MethodGet, "/ws", nil)
		req.RemoteAddr = "127.0.0.1:40000"
		req.Header.Set("X-Real-IP", "203.0.113.42")
		if got := clientIP(req); got != "203.0.113.42" {
			t.Fatalf("clientIP = %q, want 203.0.113.42", got)
		}
	})
}
