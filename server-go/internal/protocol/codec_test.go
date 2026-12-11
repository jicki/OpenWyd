package protocol

import (
	"bytes"
	"encoding/binary"
	"errors"
	"io"
	"testing"
	"testing/iotest"
)

// Golden vectors generated directly by compiling and running the real C++
// Servidor/Source/Code/CPSock.cpp (CPSock::AddMessage with rand()%256 == 0x2A
// and verified via CPSock::ReadMessage).
var (
	// 20-byte MSG_CharacterLogin:
	// Size=20, KeyWord=0x2A, CheckSum=0xF2, Type=0x0804 (_MSG_DBCharacterLogin),
	// ID=7, ClientTick=0x12345678, Slot=2, Force=1
	goldenCharLoginRaw = []byte{
		0x14, 0x00, 0x2a, 0xf2, 0x04, 0x08, 0x07, 0x00, 0x78, 0x56, 0x34, 0x12, 0x02, 0x00, 0x00, 0x00,
		0x01, 0x00, 0x00, 0x00,
	}
	goldenCharLoginEncKey2A = []byte{
		0x14, 0x00, 0x2a, 0xf2, 0x10, 0x04, 0x47, 0xfa, 0xc2, 0x47, 0xc0, 0x0f, 0x32, 0xf1, 0xf4, 0xfd,
		0xfb, 0xf1, 0xf4, 0xfb,
	}

	// 116-byte MSG_AccountLogin:
	// Size=116, KeyWord=0x2A, CheckSum=0xDC, Type=0x020D (_MSG_AccountLogin),
	// ID=0x0042, ClientTick=0xCAFEBABE, AccountPassword="secret123",
	// AccountName="HEROTEST", ClientVersion=7690, DBNeedSave=1,
	// AdapterName={0x11223344, 0x55667788, 0x01020304, 0x05060708}
	goldenAccountLoginRaw = []byte{
		0x74, 0x00, 0x2a, 0xdc, 0x0d, 0x02, 0x42, 0x00, 0xbe, 0xba, 0xfe, 0xca, 0x73, 0x65, 0x63, 0x72,
		0x65, 0x74, 0x31, 0x32, 0x33, 0x00, 0x00, 0x00, 0x48, 0x45, 0x52, 0x4f, 0x54, 0x45, 0x53, 0x54,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0a, 0x1e, 0x00, 0x00,
		0x01, 0x00, 0x00, 0x00, 0x44, 0x33, 0x22, 0x11, 0x88, 0x77, 0x66, 0x55, 0x04, 0x03, 0x02, 0x01,
		0x08, 0x07, 0x06, 0x05,
	}
	goldenAccountLoginEncKey2A = []byte{
		0x74, 0x00, 0x2a, 0xdc, 0x19, 0xfe, 0x82, 0xfa, 0x08, 0xab, 0x8a, 0xc7, 0xa3, 0x56, 0x57, 0x6f,
		0x5f, 0x65, 0x25, 0x2d, 0xa1, 0xf1, 0xe4, 0xfd, 0x2e, 0x36, 0x46, 0x4c, 0x50, 0x36, 0x07, 0x51,
		0xf2, 0xf1, 0x68, 0x00, 0xf6, 0xf1, 0xf4, 0xfc, 0xfa, 0xfa, 0xf4, 0xfc, 0xf8, 0xf0, 0xe4, 0xfa,
		0x4a, 0xf3, 0xd0, 0xfd, 0x2e, 0xfa, 0x64, 0xfc, 0xae, 0xf1, 0xf4, 0xfe, 0xfa, 0xf0, 0xf0, 0xfd,
		0x22, 0xf1, 0xf4, 0xfc, 0x1e, 0xe5, 0xf4, 0xfd, 0x06, 0xed, 0xcc, 0xf9, 0x32, 0xf1, 0x18, 0xfd,
		0xba, 0xf1, 0xf4, 0xfd, 0xfa, 0xe4, 0xf8, 0xfc, 0xf2, 0xe4, 0x0c, 0xfb, 0x26, 0x0f, 0xf8, 0xfd,
		0x5f, 0xf1, 0x94, 0xfd, 0x3e, 0x24, 0x66, 0x0e, 0x80, 0x68, 0x82, 0x52, 0xfe, 0xf3, 0xe6, 0xfd,
		0x52, 0xf6, 0x42, 0x02,
	}
)

func TestEncodeDecodeRoundTripMatchesCppKeyWord(t *testing.T) {
	t.Run("golden char login key 0x2A", func(t *testing.T) {
		rawIn := append([]byte(nil), goldenCharLoginRaw...)
		rawIn[2] = 0
		rawIn[3] = 0

		gotEnc, err := EncodeFrame(rawIn, 0x2A)
		if err != nil {
			t.Fatalf("EncodeFrame failed: %v", err)
		}
		if !bytes.Equal(gotEnc, goldenCharLoginEncKey2A) {
			t.Fatalf("encoded ciphertext mismatch:\n got: %x\nwant: %x", gotEnc, goldenCharLoginEncKey2A)
		}

		// Ensure caller buffer was not mutated.
		if rawIn[2] != 0 || rawIn[3] != 0 {
			t.Fatalf("EncodeFrame mutated input slice header bytes")
		}

		gotDec, err := DecodeFrame(gotEnc)
		if err != nil {
			t.Fatalf("DecodeFrame failed: %v", err)
		}
		if !bytes.Equal(gotDec, goldenCharLoginRaw) {
			t.Fatalf("decoded plaintext mismatch:\n got: %x\nwant: %x", gotDec, goldenCharLoginRaw)
		}
	})

	t.Run("golden account login key 0x2A", func(t *testing.T) {
		rawIn := append([]byte(nil), goldenAccountLoginRaw...)
		rawIn[2] = 0
		rawIn[3] = 0

		gotEnc, err := EncodeFrame(rawIn, 0x2A)
		if err != nil {
			t.Fatalf("EncodeFrame failed: %v", err)
		}
		if !bytes.Equal(gotEnc, goldenAccountLoginEncKey2A) {
			t.Fatalf("encoded ciphertext mismatch:\n got: %x\nwant: %x", gotEnc, goldenAccountLoginEncKey2A)
		}

		gotDec, err := DecodeFrame(gotEnc)
		if err != nil {
			t.Fatalf("DecodeFrame failed: %v", err)
		}
		if !bytes.Equal(gotDec, goldenAccountLoginRaw) {
			t.Fatalf("decoded plaintext mismatch:\n got: %x\nwant: %x", gotDec, goldenAccountLoginRaw)
		}
	})

	t.Run("all 256 key indices round-trip across max frame size", func(t *testing.T) {
		// Verify pos wrap-around past 256 bytes and all 256 key indices.
		payload := make([]byte, 300)
		binary.LittleEndian.PutUint16(payload[0:2], uint16(len(payload)))
		binary.LittleEndian.PutUint16(payload[4:6], OpDBSaveMob)
		binary.LittleEndian.PutUint16(payload[6:8], 99)
		binary.LittleEndian.PutUint32(payload[8:12], 0xAABBCCDD)
		for i := 12; i < len(payload); i++ {
			payload[i] = byte((i*37 + 13) & 0xFF)
		}

		for k := 0; k < 256; k++ {
			enc, err := EncodeFrame(payload, byte(k))
			if err != nil {
				t.Fatalf("keyIdx=%d EncodeFrame failed: %v", k, err)
			}
			dec, err := DecodeFrame(enc)
			if err != nil {
				t.Fatalf("keyIdx=%d DecodeFrame failed: %v", k, err)
			}
			if !bytes.Equal(dec[4:], payload[4:]) {
				t.Fatalf("keyIdx=%d payload mismatch after round-trip", k)
			}
			if dec[2] != byte(k) {
				t.Fatalf("keyIdx=%d decoded header KeyWord=%d", k, dec[2])
			}
		}
	})
}

func TestDecodeRejectsChecksumMismatch(t *testing.T) {
	corrupted := append([]byte(nil), goldenCharLoginEncKey2A...)
	corrupted[3] ^= 0x01 // flip checksum byte

	_, err := DecodeFrame(corrupted)
	if !errors.Is(err, ErrChecksumMismatch) {
		t.Fatalf("expected ErrChecksumMismatch for flipped checksum, got %v", err)
	}

	corruptedKey := append([]byte(nil), goldenCharLoginEncKey2A...)
	corruptedKey[2] ^= 0x01 // flip KeyWord index -> changes keystream sum (Sum2 - Sum1)

	_, err = DecodeFrame(corruptedKey)
	if !errors.Is(err, ErrChecksumMismatch) {
		t.Fatalf("expected ErrChecksumMismatch for flipped KeyWord index, got %v", err)
	}

	// Reject declared size mismatch with slice length.
	badLen := append([]byte(nil), goldenCharLoginEncKey2A...)
	binary.LittleEndian.PutUint16(badLen[0:2], uint16(len(badLen)+4))
	if _, err := DecodeFrame(badLen); !errors.Is(err, ErrFrameSizeMismatch) {
		t.Fatalf("expected ErrFrameSizeMismatch, got %v", err)
	}

	// Reject undersize and oversize in EncodeFrame / DecodeFrame.
	if _, err := EncodeFrame(make([]byte, HeaderSize-1), 0x2A); !errors.Is(err, ErrFrameTooSmall) {
		t.Fatalf("expected ErrFrameTooSmall from EncodeFrame, got %v", err)
	}
	if _, err := EncodeFrame(make([]byte, MaxMessageSize+1), 0x2A); !errors.Is(err, ErrFrameTooLarge) {
		t.Fatalf("expected ErrFrameTooLarge from EncodeFrame, got %v", err)
	}
	if _, err := DecodeFrame(make([]byte, HeaderSize-1)); !errors.Is(err, ErrFrameTooSmall) {
		t.Fatalf("expected ErrFrameTooSmall from DecodeFrame, got %v", err)
	}
	if _, err := DecodeFrame(make([]byte, MaxMessageSize+1)); !errors.Is(err, ErrFrameTooLarge) {
		t.Fatalf("expected ErrFrameTooLarge from DecodeFrame, got %v", err)
	}
}

func TestStreamReaderHandlesFragmentedAndCoalescedFrames(t *testing.T) {
	// Build a single stream containing INITCODE + 3 coalesced frames.
	var stream bytes.Buffer
	if err := WriteInitCode(&stream); err != nil {
		t.Fatalf("WriteInitCode failed: %v", err)
	}

	frame1 := goldenCharLoginEncKey2A
	frame2 := goldenAccountLoginEncKey2A

	raw3 := make([]byte, MaxMessageSize)
	binary.LittleEndian.PutUint16(raw3[0:2], MaxMessageSize)
	binary.LittleEndian.PutUint16(raw3[4:6], OpGuildInfo)
	binary.LittleEndian.PutUint16(raw3[6:8], 5)
	binary.LittleEndian.PutUint32(raw3[8:12], 0x01020304)
	for i := 12; i < len(raw3); i++ {
		raw3[i] = byte(i & 0xFF)
	}
	frame3, err := EncodeFrame(raw3, 0xFE)
	if err != nil {
		t.Fatalf("EncodeFrame max size failed: %v", err)
	}

	stream.Write(frame1)
	stream.Write(frame2)
	stream.Write(frame3)

	// Case 1: Coalesced stream read directly from bytes.Reader.
	t.Run("coalesced", func(t *testing.T) {
		r := bytes.NewReader(stream.Bytes())
		sr := NewStreamReader()

		p1, err := sr.ReadPacket(r)
		if err != nil {
			t.Fatalf("ReadPacket 1 failed: %v", err)
		}
		if !bytes.Equal(p1, goldenCharLoginRaw) {
			t.Fatalf("packet 1 mismatch")
		}

		p2, err := sr.ReadPacket(r)
		if err != nil {
			t.Fatalf("ReadPacket 2 failed: %v", err)
		}
		if !bytes.Equal(p2, goldenAccountLoginRaw) {
			t.Fatalf("packet 2 mismatch")
		}

		p3, err := sr.ReadPacket(r)
		if err != nil {
			t.Fatalf("ReadPacket 3 failed: %v", err)
		}
		if !bytes.Equal(p3[4:], raw3[4:]) {
			t.Fatalf("packet 3 payload mismatch")
		}

		if _, err := sr.ReadPacket(r); !errors.Is(err, io.EOF) {
			t.Fatalf("expected io.EOF after draining stream, got %v", err)
		}
	})

	// Case 2: Extreme fragmentation (1 byte per Read call).
	t.Run("fragmented one byte at a time", func(t *testing.T) {
		r := iotest.OneByteReader(bytes.NewReader(stream.Bytes()))
		var sr StreamReader // zero-value must work identically to NewStreamReader()

		p1, err := sr.ReadPacket(r)
		if err != nil {
			t.Fatalf("ReadPacket 1 failed: %v", err)
		}
		if !bytes.Equal(p1, goldenCharLoginRaw) {
			t.Fatalf("packet 1 mismatch")
		}

		p2, err := sr.ReadPacket(r)
		if err != nil {
			t.Fatalf("ReadPacket 2 failed: %v", err)
		}
		if !bytes.Equal(p2, goldenAccountLoginRaw) {
			t.Fatalf("packet 2 mismatch")
		}

		p3, err := sr.ReadPacket(r)
		if err != nil {
			t.Fatalf("ReadPacket 3 failed: %v", err)
		}
		if !bytes.Equal(p3[4:], raw3[4:]) {
			t.Fatalf("packet 3 payload mismatch")
		}

		if _, err := sr.ReadPacket(r); !errors.Is(err, io.EOF) {
			t.Fatalf("expected io.EOF after draining fragmented stream, got %v", err)
		}
	})
}

func TestStreamReaderRejectsInvalidInitCodeAndOversizeFrame(t *testing.T) {
	t.Run("invalid initcode", func(t *testing.T) {
		var buf bytes.Buffer
		_ = binary.Write(&buf, binary.LittleEndian, uint32(0xDEADBEEF))
		buf.Write(goldenCharLoginEncKey2A)

		sr := NewStreamReader()
		_, err := sr.ReadPacket(&buf)
		if !errors.Is(err, ErrInvalidInitCode) {
			t.Fatalf("expected ErrInvalidInitCode, got %v", err)
		}
		if sr.Initialized() {
			t.Fatalf("StreamReader must not be marked initialized after invalid INITCODE")
		}
	})

	t.Run("oversize frame (> 8192)", func(t *testing.T) {
		var buf bytes.Buffer
		_ = WriteInitCode(&buf)
		_ = binary.Write(&buf, binary.LittleEndian, uint16(MaxMessageSize+1))
		buf.Write(make([]byte, 10)) // remaining header bytes only

		sr := NewStreamReader()
		_, err := sr.ReadPacket(&buf)
		if !errors.Is(err, ErrFrameTooLarge) {
			t.Fatalf("expected ErrFrameTooLarge, got %v", err)
		}
	})

	t.Run("undersize frame (< 12)", func(t *testing.T) {
		var buf bytes.Buffer
		_ = WriteInitCode(&buf)
		_ = binary.Write(&buf, binary.LittleEndian, uint16(HeaderSize-1))
		buf.Write(make([]byte, 10))

		sr := NewStreamReader()
		_, err := sr.ReadPacket(&buf)
		if !errors.Is(err, ErrFrameTooSmall) {
			t.Fatalf("expected ErrFrameTooSmall, got %v", err)
		}
	})

	t.Run("truncated frame returns unexpected EOF", func(t *testing.T) {
		var buf bytes.Buffer
		_ = WriteInitCode(&buf)
		buf.Write(goldenCharLoginEncKey2A[:15]) // truncated 20-byte frame

		sr := NewStreamReader()
		_, err := sr.ReadPacket(&buf)
		if !errors.Is(err, io.ErrUnexpectedEOF) {
			t.Fatalf("expected io.ErrUnexpectedEOF, got %v", err)
		}
	})
}
