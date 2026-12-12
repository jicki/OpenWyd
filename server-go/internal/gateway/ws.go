package gateway

import (
	"bufio"
	"context"
	"crypto/rand"
	"crypto/sha1"
	"encoding/base64"
	"encoding/binary"
	"errors"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/url"
	"strings"
	"sync"
	"time"
)

const (
	wsGUID          = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
	maxWSFrameBytes = 1 << 20 // 1 MiB

	wsOpContinuation = 0x0
	wsOpText         = 0x1
	wsOpBinary       = 0x2
	wsOpClose        = 0x8
	wsOpPing         = 0x9
	wsOpPong         = 0xA
)

var (
	// ErrHandshakeFailed is returned when an RFC 6455 WebSocket upgrade fails.
	ErrHandshakeFailed = errors.New("gateway: websocket handshake failed")
	// ErrFrameTooLarge is returned when a WebSocket frame exceeds maxWSFrameBytes.
	ErrFrameTooLarge = errors.New("gateway: websocket frame too large")
)

// WSConn is a lightweight RFC 6455 WebSocket connection supporting binary frames,
// ping/pong control frames, deadlines, and clean close handshakes using only Go stdlib.
type WSConn struct {
	conn            net.Conn
	r               *bufio.Reader
	w               *bufio.Writer
	writeMu         sync.Mutex
	isClient        bool
	readIdleTimeout time.Duration
	writeTimeout    time.Duration
}

func computeAcceptKey(key string) string {
	sum := sha1.Sum([]byte(key + wsGUID))
	return base64.StdEncoding.EncodeToString(sum[:])
}

// upgradeWebSocket hijacks an HTTP request and completes the RFC 6455 server handshake.
func upgradeWebSocket(w http.ResponseWriter, r *http.Request) (*WSConn, error) {
	if r.Method != http.MethodGet {
		http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
		return nil, fmt.Errorf("%w: method %s", ErrHandshakeFailed, r.Method)
	}
	if !strings.EqualFold(strings.TrimSpace(r.Header.Get("Upgrade")), "websocket") {
		http.Error(w, "upgrade required", http.StatusUpgradeRequired)
		return nil, fmt.Errorf("%w: missing Upgrade: websocket", ErrHandshakeFailed)
	}
	key := strings.TrimSpace(r.Header.Get("Sec-WebSocket-Key"))
	if key == "" {
		http.Error(w, "missing Sec-WebSocket-Key", http.StatusBadRequest)
		return nil, fmt.Errorf("%w: missing Sec-WebSocket-Key", ErrHandshakeFailed)
	}

	hijacker, ok := w.(http.Hijacker)
	if !ok {
		http.Error(w, "websocket hijack unsupported", http.StatusInternalServerError)
		return nil, fmt.Errorf("%w: response writer does not implement http.Hijacker", ErrHandshakeFailed)
	}

	conn, brw, err := hijacker.Hijack()
	if err != nil {
		return nil, fmt.Errorf("%w: hijack: %v", ErrHandshakeFailed, err)
	}

	accept := computeAcceptKey(key)
	resp := "HTTP/1.1 101 Switching Protocols\r\n" +
		"Upgrade: websocket\r\n" +
		"Connection: Upgrade\r\n" +
		"Sec-WebSocket-Accept: " + accept + "\r\n\r\n"
	if _, err := brw.WriteString(resp); err != nil {
		_ = conn.Close()
		return nil, err
	}
	if err := brw.Flush(); err != nil {
		_ = conn.Close()
		return nil, err
	}

	return &WSConn{
		conn:     conn,
		r:        brw.Reader,
		w:        brw.Writer,
		isClient: false,
	}, nil
}

// DialWebSocket opens a client RFC 6455 WebSocket connection to rawURL (ws://host:port/path).
func DialWebSocket(ctx context.Context, rawURL string) (*WSConn, error) {
	return DialWebSocketWithHeaders(ctx, rawURL, nil)
}

// DialWebSocketWithHeaders opens a client RFC 6455 WebSocket connection to rawURL
// while including optional extra HTTP headers (such as Origin) in the upgrade request.
func DialWebSocketWithHeaders(ctx context.Context, rawURL string, headers http.Header) (*WSConn, error) {
	u, err := url.Parse(rawURL)
	if err != nil {
		return nil, fmt.Errorf("%w: parse url: %v", ErrHandshakeFailed, err)
	}
	host := u.Host
	if !strings.Contains(host, ":") {
		if u.Scheme == "wss" || u.Scheme == "https" {
			host += ":443"
		} else {
			host += ":80"
		}
	}

	var dialer net.Dialer
	conn, err := dialer.DialContext(ctx, "tcp", host)
	if err != nil {
		return nil, err
	}

	var keyBytes [16]byte
	if _, err := rand.Read(keyBytes[:]); err != nil {
		_ = conn.Close()
		return nil, err
	}
	key := base64.StdEncoding.EncodeToString(keyBytes[:])

	path := u.RequestURI()
	if path == "" {
		path = "/"
	}
	var reqBuilder strings.Builder
	fmt.Fprintf(
		&reqBuilder,
		"GET %s HTTP/1.1\r\nHost: %s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\n",
		path, u.Host, key,
	)
	for k, vals := range headers {
		for _, v := range vals {
			fmt.Fprintf(&reqBuilder, "%s: %s\r\n", k, v)
		}
	}
	reqBuilder.WriteString("\r\n")
	if _, err := io.WriteString(conn, reqBuilder.String()); err != nil {
		_ = conn.Close()
		return nil, err
	}

	br := bufio.NewReader(conn)
	req, _ := http.NewRequestWithContext(ctx, http.MethodGet, rawURL, nil)
	resp, err := http.ReadResponse(br, req)
	if err != nil {
		_ = conn.Close()
		return nil, fmt.Errorf("%w: read response: %v", ErrHandshakeFailed, err)
	}
	_ = resp.Body.Close()
	if resp.StatusCode != http.StatusSwitchingProtocols {
		_ = conn.Close()
		return nil, fmt.Errorf("%w: HTTP status %d", ErrHandshakeFailed, resp.StatusCode)
	}
	if resp.Header.Get("Sec-WebSocket-Accept") != computeAcceptKey(key) {
		_ = conn.Close()
		return nil, fmt.Errorf("%w: invalid Sec-WebSocket-Accept", ErrHandshakeFailed)
	}

	return &WSConn{
		conn:     conn,
		r:        br,
		w:        bufio.NewWriter(conn),
		isClient: true,
	}, nil
}

// SetReadDeadline sets the read deadline on the underlying connection.
func (c *WSConn) SetReadDeadline(t time.Time) error {
	return c.conn.SetReadDeadline(t)
}

// SetWriteDeadline sets the write deadline on the underlying connection in a thread-safe manner.
func (c *WSConn) SetWriteDeadline(t time.Time) error {
	c.writeMu.Lock()
	defer c.writeMu.Unlock()
	return c.conn.SetWriteDeadline(t)
}

// setTimeouts configures automatic per-frame read idle and write deadlines prior to starting I/O loops.
func (c *WSConn) setTimeouts(readIdleTimeout, writeTimeout time.Duration) {
	c.readIdleTimeout = readIdleTimeout
	c.writeTimeout = writeTimeout
}

// ReadBinary reads the next data message payload (binary or text), transparently
// answering Ping frames with Pong and returning io.EOF on Close frames.
// When an idle timeout is configured, every received frame (including Pong/Ping)
// extends the underlying read deadline.
func (c *WSConn) ReadBinary() ([]byte, error) {
	var assembled []byte
	for {
		if c.readIdleTimeout > 0 {
			if err := c.conn.SetReadDeadline(time.Now().Add(c.readIdleTimeout)); err != nil {
				return nil, err
			}
		}
		fin, opcode, payload, err := c.readFrame()
		if err != nil {
			return nil, err
		}
		switch opcode {
		case wsOpClose:
			_ = c.WriteClose()
			return nil, io.EOF
		case wsOpPing:
			_ = c.writeFrame(wsOpPong, payload)
			continue
		case wsOpPong:
			continue
		case wsOpBinary, wsOpText, wsOpContinuation:
			if assembled == nil && fin {
				return payload, nil
			}
			assembled = append(assembled, payload...)
			if len(assembled) > maxWSFrameBytes {
				return nil, ErrFrameTooLarge
			}
			if fin {
				return assembled, nil
			}
		default:
			continue
		}
	}
}

// WriteBinary writes payload as a single RFC 6455 binary frame.
func (c *WSConn) WriteBinary(payload []byte) error {
	return c.writeFrame(wsOpBinary, payload)
}

// WritePing sends an RFC 6455 Ping control frame.
func (c *WSConn) WritePing(payload []byte) error {
	return c.writeFrame(wsOpPing, payload)
}

// WriteClose sends an RFC 6455 Close control frame.
func (c *WSConn) WriteClose() error {
	return c.writeFrame(wsOpClose, nil)
}

// Close closes the underlying TCP connection.
func (c *WSConn) Close() error {
	return c.conn.Close()
}

func (c *WSConn) readFrame() (bool, byte, []byte, error) {
	var hdr [2]byte
	if _, err := io.ReadFull(c.r, hdr[:]); err != nil {
		return false, 0, nil, err
	}
	fin := (hdr[0] & 0x80) != 0
	opcode := hdr[0] & 0x0F
	masked := (hdr[1] & 0x80) != 0
	length := uint64(hdr[1] & 0x7F)

	switch length {
	case 126:
		var ext [2]byte
		if _, err := io.ReadFull(c.r, ext[:]); err != nil {
			return false, 0, nil, err
		}
		length = uint64(binary.BigEndian.Uint16(ext[:]))
	case 127:
		var ext [8]byte
		if _, err := io.ReadFull(c.r, ext[:]); err != nil {
			return false, 0, nil, err
		}
		length = binary.BigEndian.Uint64(ext[:])
	}
	if length > maxWSFrameBytes {
		return false, 0, nil, ErrFrameTooLarge
	}

	var maskKey [4]byte
	if masked {
		if _, err := io.ReadFull(c.r, maskKey[:]); err != nil {
			return false, 0, nil, err
		}
	}

	payload := make([]byte, int(length))
	if length > 0 {
		if _, err := io.ReadFull(c.r, payload); err != nil {
			return false, 0, nil, err
		}
		if masked {
			for i := range payload {
				payload[i] ^= maskKey[i%4]
			}
		}
	}
	return fin, opcode, payload, nil
}

func (c *WSConn) writeFrame(opcode byte, payload []byte) error {
	c.writeMu.Lock()
	defer c.writeMu.Unlock()

	if c.writeTimeout > 0 {
		if err := c.conn.SetWriteDeadline(time.Now().Add(c.writeTimeout)); err != nil {
			return err
		}
	}

	var hdr [14]byte
	hdr[0] = 0x80 | (opcode & 0x0F)
	maskBit := byte(0)
	if c.isClient {
		maskBit = 0x80
	}

	n := len(payload)
	hdrLen := 2
	switch {
	case n < 126:
		hdr[1] = maskBit | byte(n)
	case n <= 0xFFFF:
		hdr[1] = maskBit | 126
		binary.BigEndian.PutUint16(hdr[2:4], uint16(n))
		hdrLen = 4
	default:
		hdr[1] = maskBit | 127
		binary.BigEndian.PutUint64(hdr[2:10], uint64(n))
		hdrLen = 10
	}

	var maskKey [4]byte
	if c.isClient {
		if _, err := rand.Read(maskKey[:]); err != nil {
			return err
		}
		copy(hdr[hdrLen:hdrLen+4], maskKey[:])
		hdrLen += 4
	}

	if _, err := c.w.Write(hdr[:hdrLen]); err != nil {
		return err
	}
	if n > 0 {
		if c.isClient {
			masked := make([]byte, n)
			for i, b := range payload {
				masked[i] = b ^ maskKey[i%4]
			}
			if _, err := c.w.Write(masked); err != nil {
				return err
			}
		} else {
			if _, err := c.w.Write(payload); err != nil {
				return err
			}
		}
	}
	return c.w.Flush()
}
