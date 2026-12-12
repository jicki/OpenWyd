"""Phase 12 Task 2: Live economy anti-duplication, protocol fuzzing, and auth boundary regression suite.

Exercises live Docker Compose services (`-p openwyd`: postgres, dbsrv-go, tmsrv, wsproxy, web)
and the Electron `desktop/cache_bridge.mjs` module, asserting:
  1. 10-way concurrent idempotency replay against `:7515/v1/items/enhance-transfer` yields
     strictly 1x 201 Created, 9x 409 Conflict, 0x 500, and exactly 1 DB/audit row.
  2. Live Season Pass (`0x4105`/`0x4106` over encrypted WebSocket) rejects unowned Premium
     claims and duplicate `(season_id, tier, track)` claims with zero double payout.
  3. Live `tmsrv` protocol fuzzing rejects forged `MobClass=99` (`0x020F`), unlearned/invalid
     skills on `0x4101`, truncated packets, and oversized headers (`Size > 4096` / `> 8192`)
     without crashing; live sidecar rejects path-traversal/SQLi `seasonId` inputs; Electron
     `desktop/cache_bridge.mjs` rejects traversal/absolute/NUL paths.
  4. Direct `:7515/v1/admin/*` and public Nginx `/v1/admin/*`, `/api/admin/*`, `/api/v1/admin/*`
     enforce strict auth/403 boundaries.
  5. Post-attack PostgreSQL integrity audit confirms zero negative gold, zero duplicate
     idempotency keys, zero invalid class IDs, zero dirty season records, and zero restarts.

All synthetic `sec_*` rows are cleaned up via `addCleanup` / `tearDownClass`.
"""

from __future__ import annotations

import base64
import hashlib
import http.client
import json
import os
import secrets
import shutil
import socket
import struct
import subprocess
import tempfile
import threading
import time
import unittest
import urllib.parse
from dataclasses import dataclass
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
CACHE_BRIDGE_PATH = REPO_ROOT / "desktop" / "cache_bridge.mjs"

# WYD 7.69 CPSock constants & opcodes (Servidor/Source/Code/Basedef.h & CPSock.cpp)
INIT_CODE = 0x1F11F311
HEADER_SIZE = 12
MAX_MESSAGE_SIZE = 8192
CLIENT_VERSION_769 = 1059
SKIP_CHECK_TICK = 0x0E0A1ACA

OP_MESSAGE_PANEL = 0x0101
OP_CNF_ACCOUNT_LOGIN = 0x010A
OP_CNF_NEW_CHARACTER = 0x0110
OP_CNF_CHARACTER_LOGIN = 0x0114
OP_CNF_CHARACTER_LOGOUT = 0x0116
OP_CHARACTER_LOGIN_FAIL = 0x0119
OP_NEW_CHARACTER_FAIL = 0x011A
OP_ALREADY_PLAYING = 0x011C
OP_STILL_PLAYING = 0x011D

OP_ACCOUNT_LOGIN = 0x020D
OP_CREATE_CHARACTER = 0x020F
OP_CHARACTER_LOGIN = 0x0213
OP_CHARACTER_LOGOUT = 0x0215
OP_UPDATE_ETC = 0x0337
OP_ACCOUNT_SECURE = 0x0FDE
OP_ACCOUNT_SECURE_FAIL = 0x0FDF

OP_SKILL_PRESET_SYNC = 0x4101
OP_SEASON_PROGRESS = 0x4105
OP_SEASON_CLAIM = 0x4106

ACCOUNT_LOGIN_SIZE = 116
ACCOUNT_SECURE_SIZE = 32
CREATE_CHARACTER_SIZE = 48
CHARACTER_LOGIN_SIZE = 20
SKILL_PRESET_SYNC_SIZE = 72
SEASON_PROGRESS_SIZE = 40
SEASON_CLAIM_SIZE = 20
SEL_CHAR_SIZE = 904

CLAIM_ERR_NONE = 0
CLAIM_ERR_SEASON_MISMATCH = 1
CLAIM_ERR_INVALID_TIER = 2
CLAIM_ERR_TIER_NOT_REACHED = 3
CLAIM_ERR_PREMIUM_REQUIRED = 4
CLAIM_ERR_ALREADY_CLAIMED = 5

# Exact 512-byte 7.xx encryption table from Servidor/Source/Code/CPSock.cpp:38-55
P_KEY_WORD = bytes(
    [
        0x84, 0x87, 0x37, 0xD7, 0xEA, 0x79, 0x91, 0x7D, 0x4B, 0x4B, 0x85, 0x7D, 0x87, 0x81, 0x91, 0x7C,
        0x0F, 0x73, 0x91, 0x91, 0x87, 0x7D, 0x0D, 0x7D, 0x86, 0x8F, 0x73, 0x0F, 0xE1, 0xDD, 0x85, 0x7D,
        0x05, 0x7D, 0x85, 0x83, 0x87, 0x9C, 0x85, 0x33, 0x0D, 0xE2, 0x87, 0x19, 0x0F, 0x79, 0x85, 0x86,
        0x37, 0x7D, 0xD7, 0xDD, 0xE9, 0x7D, 0xD7, 0x7D, 0x85, 0x79, 0x05, 0x7D, 0x0F, 0xE1, 0x87, 0x7E,
        0x23, 0x87, 0xF5, 0x79, 0x5F, 0xE3, 0x4B, 0x83, 0xA3, 0xA2, 0xAE, 0x0E, 0x14, 0x7D, 0xDE, 0x7E,
        0x85, 0x7A, 0x85, 0xAF, 0xCD, 0x7D, 0x87, 0xA5, 0x87, 0x7D, 0xE1, 0x7D, 0x88, 0x7D, 0x15, 0x91,
        0x23, 0x7D, 0x87, 0x7C, 0x0D, 0x7A, 0x85, 0x87, 0x17, 0x7C, 0x85, 0x7D, 0xAC, 0x80, 0xBB, 0x79,
        0x84, 0x9B, 0x5B, 0xA5, 0xD7, 0x8F, 0x05, 0x0F, 0x85, 0x7E, 0x85, 0x80, 0x85, 0x98, 0xF5, 0x9D,
        0xA3, 0x1A, 0x0D, 0x19, 0x87, 0x7C, 0x85, 0x7D, 0x84, 0x7D, 0x85, 0x7E, 0xE7, 0x97, 0x0D, 0x0F,
        0x85, 0x7B, 0xEA, 0x7D, 0xAD, 0x80, 0xAD, 0x7D, 0xB7, 0xAF, 0x0D, 0x7D, 0xE9, 0x3D, 0x85, 0x7D,
        0x87, 0xB7, 0x23, 0x7D, 0xE7, 0xB7, 0xA3, 0x0C, 0x87, 0x7E, 0x85, 0xA5, 0x7D, 0x76, 0x35, 0xB9,
        0x0D, 0x6F, 0x23, 0x7D, 0x87, 0x9B, 0x85, 0x0C, 0xE1, 0xA1, 0x0D, 0x7F, 0x87, 0x7D, 0x84, 0x7A,
        0x84, 0x7B, 0xE1, 0x86, 0xE8, 0x6F, 0xD1, 0x79, 0x85, 0x19, 0x53, 0x95, 0xC3, 0x47, 0x19, 0x7D,
        0xE7, 0x0C, 0x37, 0x7C, 0x23, 0x7D, 0x85, 0x7D, 0x4B, 0x79, 0x21, 0xA5, 0x87, 0x7D, 0x19, 0x7D,
        0x0D, 0x7D, 0x15, 0x91, 0x23, 0x7D, 0x87, 0x7C, 0x85, 0x7A, 0x85, 0xAF, 0xCD, 0x7D, 0x87, 0x7D,
        0xE9, 0x3D, 0x85, 0x7D, 0x15, 0x79, 0x85, 0x7D, 0xC1, 0x7B, 0xEA, 0x7D, 0xB7, 0x7D, 0x85, 0x7D,
        0x85, 0x7D, 0x0D, 0x7D, 0xE9, 0x73, 0x85, 0x79, 0x05, 0x7D, 0xD7, 0x7D, 0x85, 0xE1, 0xB9, 0xE1,
        0x0F, 0x65, 0x85, 0x86, 0x2D, 0x7D, 0xD7, 0xDD, 0xA3, 0x8E, 0xE6, 0x7D, 0xDE, 0x7E, 0xAE, 0x0E,
        0x0F, 0xE1, 0x89, 0x7E, 0x23, 0x7D, 0xF5, 0x79, 0x23, 0xE1, 0x4B, 0x83, 0x0C, 0x0F, 0x85, 0x7B,
        0x85, 0x7E, 0x8F, 0x80, 0x85, 0x98, 0xF5, 0x7A, 0x85, 0x1A, 0x0D, 0xE1, 0x0F, 0x7C, 0x89, 0x0C,
        0x85, 0x0B, 0x23, 0x69, 0x87, 0x7B, 0x23, 0x0C, 0x1F, 0xB7, 0x21, 0x7A, 0x88, 0x7E, 0x8F, 0xA5,
        0x7D, 0x80, 0xB7, 0xB9, 0x18, 0xBF, 0x4B, 0x19, 0x85, 0xA5, 0x91, 0x80, 0x87, 0x81, 0x87, 0x7C,
        0x0F, 0x73, 0x91, 0x91, 0x84, 0x87, 0x37, 0xD7, 0x86, 0x79, 0xE1, 0xDD, 0x85, 0x7A, 0x73, 0x9B,
        0x05, 0x7D, 0x0D, 0x83, 0x87, 0x9C, 0x85, 0x33, 0x87, 0x7D, 0x85, 0x0F, 0x87, 0x7D, 0x0D, 0x7D,
        0xF6, 0x7E, 0x87, 0x7D, 0x88, 0x19, 0x89, 0xF5, 0xD1, 0xDD, 0x85, 0x7D, 0x8B, 0xC3, 0xEA, 0x7A,
        0xD7, 0xB0, 0x0D, 0x7D, 0x87, 0xA5, 0x87, 0x7C, 0x73, 0x7E, 0x7D, 0x86, 0x87, 0x23, 0x85, 0x10,
        0xD7, 0xDF, 0xED, 0xA5, 0xE1, 0x7A, 0x85, 0x23, 0xEA, 0x7E, 0x85, 0x98, 0xAD, 0x79, 0x86, 0x7D,
        0x85, 0x7D, 0xD7, 0x7D, 0xE1, 0x7A, 0xF5, 0x7D, 0x85, 0xB0, 0x2B, 0x37, 0xE1, 0x7A, 0x87, 0x79,
        0x84, 0x7D, 0x73, 0x73, 0x87, 0x7D, 0x23, 0x7D, 0xE9, 0x7D, 0x85, 0x7E, 0x02, 0x7D, 0xDD, 0x2D,
        0x87, 0x79, 0xE7, 0x79, 0xAD, 0x7C, 0x23, 0xDA, 0x87, 0x0D, 0x0D, 0x7B, 0xE7, 0x79, 0x9B, 0x7D,
        0xD7, 0x8F, 0x05, 0x7D, 0x0D, 0x34, 0x8F, 0x7D, 0xAD, 0x87, 0xE9, 0x7C, 0x85, 0x80, 0x85, 0x79,
        0x8A, 0xC3, 0xE7, 0xA5, 0xE8, 0x6B, 0x0D, 0x74, 0x10, 0x73, 0x33, 0x17, 0x0D, 0x37, 0x21, 0x19,
    ]
)

MONITORED_CONTAINERS = (
    "openwyd-postgres-1",
    "openwyd-dbsrv-1",
    "openwyd-tmsrv-1",
    "openwyd-wsproxy-1",
    "openwyd-web-1",
)


def encode_cstr(text: str, length: int) -> bytes:
    raw = text.encode("ascii", errors="replace")[: max(0, length - 1)]
    return raw + b"\x00" * (length - len(raw))


def decode_cstr(buf: bytes) -> str:
    nul = buf.find(0)
    if nul != -1:
        buf = buf[:nul]
    return buf.decode("latin1", errors="replace")


def encode_header(size: int, opcode: int, client_id: int = 0, client_tick: int = 0) -> bytes:
    return struct.pack("<HBBHHI", size, 0, 0, opcode, client_id, client_tick)


@dataclass(frozen=True)
class PacketHeader:
    size: int
    keyword: int
    checksum: int
    opcode: int
    client_id: int
    client_tick: int


def decode_header(raw: bytes) -> PacketHeader:
    if len(raw) < HEADER_SIZE:
        raise ValueError(f"header too short: {len(raw)}")
    size, kw, csum, op, cid, tick = struct.unpack_from("<HBBHHI", raw, 0)
    return PacketHeader(size=size, keyword=kw, checksum=csum, opcode=op, client_id=cid, client_tick=tick)


def encode_frame(plain: bytes, key_idx: int) -> bytes:
    """Encrypt a plaintext 7.69 packet using CPSock::AddMessage framing."""
    size = len(plain)
    if size < HEADER_SIZE:
        raise ValueError(f"packet too small: {size}")
    key_idx &= 0xFF
    frame = bytearray(size)
    key_word = P_KEY_WORD[key_idx * 2]

    sum1 = 0
    sum2 = 0
    pos = key_word
    for i in range(4, size):
        p = plain[i]
        sum1 = (sum1 + p) & 0xFF
        trans = P_KEY_WORD[(pos & 0xFF) * 2 + 1]
        mod = i & 0x3
        if mod == 0:
            enc = (p + ((trans << 1) & 0xFF)) & 0xFF
        elif mod == 1:
            enc = (p - (trans >> 3)) & 0xFF
        elif mod == 2:
            enc = (p + ((trans << 2) & 0xFF)) & 0xFF
        else:
            enc = (p - (trans >> 5)) & 0xFF
        frame[i] = enc
        sum2 = (sum2 + enc) & 0xFF
        pos += 1

    struct.pack_into("<H", frame, 0, size)
    frame[2] = key_idx
    frame[3] = (sum2 - sum1) & 0xFF
    return bytes(frame)


def decode_frame(frame: bytes) -> bytes:
    """Decrypt a complete 7.69 CPSock frame and validate its checksum."""
    size = len(frame)
    if size < HEADER_SIZE or size > MAX_MESSAGE_SIZE:
        raise ValueError(f"invalid frame size: {size}")
    declared = struct.unpack_from("<H", frame, 0)[0]
    if declared != size:
        raise ValueError(f"declared size {declared} != actual {size}")

    key_idx = frame[2]
    expected_sum = frame[3]
    key_word = P_KEY_WORD[key_idx * 2]

    raw = bytearray(size)
    raw[0:4] = frame[0:4]
    sum1 = 0
    sum2 = 0
    pos = key_word
    for i in range(4, size):
        enc = frame[i]
        sum2 = (sum2 + enc) & 0xFF
        trans = P_KEY_WORD[(pos & 0xFF) * 2 + 1]
        mod = i & 0x3
        if mod == 0:
            p = (enc - ((trans << 1) & 0xFF)) & 0xFF
        elif mod == 1:
            p = (enc + (trans >> 3)) & 0xFF
        elif mod == 2:
            p = (enc - ((trans << 2) & 0xFF)) & 0xFF
        else:
            p = (enc + (trans >> 5)) & 0xFF
        raw[i] = p
        sum1 = (sum1 + p) & 0xFF
        pos += 1

    got_sum = (sum2 - sum1) & 0xFF
    if got_sum != expected_sum:
        raise ValueError(f"checksum mismatch: got 0x{got_sum:02x}, want 0x{expected_sum:02x}")
    return bytes(raw)


_ADAPTER_SEQ = 1


def build_account_login(account: str, password: str, tick: int) -> bytes:
    global _ADAPTER_SEQ
    _ADAPTER_SEQ += 1
    buf = bytearray(ACCOUNT_LOGIN_SIZE)
    buf[0:12] = encode_header(ACCOUNT_LOGIN_SIZE, OP_ACCOUNT_LOGIN, 0, tick)
    buf[12:24] = encode_cstr(password, 12)
    buf[24:40] = encode_cstr(account, 16)
    struct.pack_into("<ii", buf, 92, CLIENT_VERSION_769, 0)
    struct.pack_into("<4i", buf, 100, 0x5345, _ADAPTER_SEQ, 0x769, 1)
    return bytes(buf)


def build_account_secure(token: str, tick: int, change_numeric: int = 0) -> bytes:
    buf = bytearray(ACCOUNT_SECURE_SIZE)
    buf[0:12] = encode_header(ACCOUNT_SECURE_SIZE, OP_ACCOUNT_SECURE, 0, tick)
    raw_tok = token.encode("ascii", errors="replace")[:6]
    buf[12 : 12 + len(raw_tok)] = raw_tok
    struct.pack_into("<i", buf, 28, change_numeric)
    return bytes(buf)


def build_create_character(slot: int, mob_name: str, mob_class: int, tick: int) -> bytes:
    buf = bytearray(CREATE_CHARACTER_SIZE)
    buf[0:12] = encode_header(CREATE_CHARACTER_SIZE, OP_CREATE_CHARACTER, 0, tick)
    struct.pack_into("<i", buf, 12, slot)
    buf[16:32] = encode_cstr(mob_name, 16)
    struct.pack_into("<i", buf, 32, mob_class)
    return bytes(buf)


def build_character_login(slot: int, tick: int) -> bytes:
    buf = bytearray(CHARACTER_LOGIN_SIZE)
    buf[0:12] = encode_header(CHARACTER_LOGIN_SIZE, OP_CHARACTER_LOGIN, 0, tick)
    struct.pack_into("<ii", buf, 12, slot, 0)
    return bytes(buf)


def build_character_logout(client_id: int, tick: int) -> bytes:
    return encode_header(HEADER_SIZE, OP_CHARACTER_LOGOUT, client_id, tick)


def parse_update_etc_coin(raw: bytes) -> int:
    if len(raw) < 44:
        raise ValueError(f"short MSG_UpdateEtc: {len(raw)}")
    return struct.unpack_from("<i", raw, 40)[0]


def build_skill_preset_sync(
    client_id: int,
    tick: int,
    action: int,
    preset_index: int,
    slots: list[int],
    preset_name: str,
) -> bytes:
    buf = bytearray(SKILL_PRESET_SYNC_SIZE)
    buf[0:12] = encode_header(SKILL_PRESET_SYNC_SIZE, OP_SKILL_PRESET_SYNC, client_id, tick)
    buf[12] = action & 0xFF
    buf[13] = preset_index & 0xFF
    padded = (slots + [-1] * 16)[:16]
    for idx, skill_id in enumerate(padded):
        struct.pack_into("<h", buf, 14 + idx * 2, skill_id)
    buf[46:70] = encode_cstr(preset_name, 24)
    return bytes(buf)


def build_season_progress_query(client_id: int, tick: int) -> bytes:
    buf = bytearray(SEASON_PROGRESS_SIZE)
    buf[0:12] = encode_header(SEASON_PROGRESS_SIZE, OP_SEASON_PROGRESS, client_id, tick)
    return bytes(buf)


def build_season_claim(
    client_id: int,
    tick: int,
    season_id: int,
    tier: int,
    premium_track: int,
) -> bytes:
    buf = bytearray(SEASON_CLAIM_SIZE)
    buf[0:12] = encode_header(SEASON_CLAIM_SIZE, OP_SEASON_CLAIM, client_id, tick)
    struct.pack_into("<IHBB", buf, 12, season_id, tier, premium_track & 0xFF, 0)
    return bytes(buf)


def parse_season_progress(raw: bytes) -> dict[str, int]:
    if len(raw) < SEASON_PROGRESS_SIZE:
        raise ValueError(f"short MSG_SeasonProgress: {len(raw)}")
    season_id, points, tier, premium_unlocked, _reserved, free_bmp, prem_bmp = struct.unpack_from(
        "<IIHBBQQ", raw, 12
    )
    return {
        "season_id": season_id,
        "points": points,
        "tier": tier,
        "premium_unlocked": premium_unlocked,
        "free_bitmap": free_bmp,
        "premium_bitmap": prem_bmp,
    }


def parse_season_claim(raw: bytes) -> dict[str, int]:
    if len(raw) < SEASON_CLAIM_SIZE:
        raise ValueError(f"short MSG_SeasonClaim: {len(raw)}")
    season_id, tier, premium_track, result_code = struct.unpack_from("<IHBB", raw, 12)
    return {
        "season_id": season_id,
        "tier": tier,
        "premium_track": premium_track,
        "result_code": result_code,
    }


class WydWsClient:
    """Minimal zero-dependency RFC 6455 binary WebSocket client speaking WYD 7.69 CPSock."""

    def __init__(self, ws_url: str, timeout: float = 5.0) -> None:
        parsed = urllib.parse.urlparse(ws_url)
        if parsed.scheme != "ws":
            raise ValueError(f"expected ws:// URL, got {ws_url!r}")
        host = parsed.hostname or "127.0.0.1"
        port = parsed.port or 80
        path = parsed.path or "/"
        if parsed.query:
            path = f"{path}?{parsed.query}"

        self._sock = socket.create_connection((host, port), timeout=timeout)
        self._sock.settimeout(timeout)
        self._stream_buf = bytearray()
        self._ws_extra = bytearray()
        self._key_idx = 1
        self._tick = 1000
        self._closed = False

        key = base64.b64encode(os.urandom(16)).decode("ascii")
        req = (
            f"GET {path} HTTP/1.1\r\n"
            f"Host: {host}:{port}\r\n"
            f"Upgrade: websocket\r\n"
            f"Connection: Upgrade\r\n"
            f"Sec-WebSocket-Key: {key}\r\n"
            f"Sec-WebSocket-Version: 13\r\n\r\n"
        ).encode("ascii")
        self._sock.sendall(req)

        resp = bytearray()
        while b"\r\n\r\n" not in resp:
            chunk = self._sock.recv(4096)
            if not chunk:
                raise ConnectionError("EOF during WebSocket handshake")
            resp.extend(chunk)
        header_end = resp.index(b"\r\n\r\n") + 4
        header_text = resp[:header_end].decode("latin1")
        if " 101 " not in header_text.splitlines()[0]:
            raise ConnectionError(f"WebSocket upgrade failed: {header_text.splitlines()[0]}")
        expected_accept = base64.b64encode(
            hashlib.sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode("ascii")).digest()
        ).decode("ascii")
        if expected_accept not in header_text:
            raise ConnectionError("Invalid Sec-WebSocket-Accept header")
        if len(resp) > header_end:
            self._ws_extra.extend(resp[header_end:])

    def close(self) -> None:
        if self._closed:
            return
        self._closed = True
        try:
            self._sock.settimeout(0.2)
            self._send_ws_frame(0x8, b"")
        except OSError:
            pass
        try:
            self._sock.close()
        except OSError:
            pass

    def __enter__(self) -> "WydWsClient":
        return self

    def __exit__(self, *_: object) -> None:
        self.close()

    def next_key(self) -> int:
        k = self._key_idx & 0xFF
        self._key_idx = (self._key_idx + 1) & 0xFF
        return k

    def next_tick(self) -> int:
        self._tick += 19
        if self._tick == SKIP_CHECK_TICK:
            self._tick += 1
        return self._tick

    def _send_ws_frame(self, opcode: int, payload: bytes) -> None:
        mask = os.urandom(4)
        length = len(payload)
        hdr = bytearray([0x80 | (opcode & 0x0F)])
        if length < 126:
            hdr.append(0x80 | length)
        elif length < 65536:
            hdr.append(0x80 | 126)
            hdr.extend(struct.pack("!H", length))
        else:
            hdr.append(0x80 | 127)
            hdr.extend(struct.pack("!Q", length))
        hdr.extend(mask)
        masked = bytes(b ^ mask[i & 3] for i, b in enumerate(payload))
        self._sock.sendall(bytes(hdr) + masked)

    def send_raw_binary(self, payload: bytes) -> None:
        self._send_ws_frame(0x2, payload)

    def send_init_and_packet(self, plain: bytes) -> None:
        frame = encode_frame(plain, self.next_key())
        self.send_raw_binary(struct.pack("<I", INIT_CODE) + frame)

    def send_packet(self, plain: bytes) -> None:
        frame = encode_frame(plain, self.next_key())
        self.send_raw_binary(frame)

    def _recv_exact_ws(self, n: int) -> bytes:
        while len(self._ws_extra) < n:
            chunk = self._sock.recv(4096)
            if not chunk:
                raise EOFError("WebSocket closed")
            self._ws_extra.extend(chunk)
        out = bytes(self._ws_extra[:n])
        del self._ws_extra[:n]
        return out

    def _read_ws_binary(self) -> bytes:
        while True:
            b1, b2 = self._recv_exact_ws(2)
            opcode = b1 & 0x0F
            masked = (b2 & 0x80) != 0
            length = b2 & 0x7F
            if length == 126:
                length = struct.unpack("!H", self._recv_exact_ws(2))[0]
            elif length == 127:
                length = struct.unpack("!Q", self._recv_exact_ws(8))[0]
            mask = self._recv_exact_ws(4) if masked else b""
            payload = self._recv_exact_ws(length) if length else b""
            if masked:
                payload = bytes(b ^ mask[i & 3] for i, b in enumerate(payload))
            if opcode == 0x8:
                raise EOFError("WebSocket close frame received")
            if opcode == 0x9:
                self._send_ws_frame(0xA, payload)
                continue
            if opcode in (0x1, 0x2, 0x0):
                return payload

    def _ensure_stream_bytes(self, n: int) -> None:
        while len(self._stream_buf) < n:
            chunk = self._read_ws_binary()
            if chunk:
                self._stream_buf.extend(chunk)

    def read_packet(self, timeout: float = 5.0) -> tuple[bytes, PacketHeader]:
        self._sock.settimeout(timeout)
        self._ensure_stream_bytes(2)
        size = struct.unpack_from("<H", self._stream_buf, 0)[0]
        if size < HEADER_SIZE or size > MAX_MESSAGE_SIZE:
            raise ValueError(f"server frame size out of range: {size}")
        self._ensure_stream_bytes(size)
        frame = bytes(self._stream_buf[:size])
        del self._stream_buf[:size]
        raw = decode_frame(frame)
        return raw, decode_header(raw)

    def wait_for_opcodes(
        self,
        want_ops: set[int],
        *,
        fail_ops: dict[int, str] | None = None,
        timeout: float = 5.0,
        capture_ops: dict[int, list[bytes]] | None = None,
    ) -> tuple[bytes, PacketHeader]:
        deadline = time.monotonic() + timeout
        last_notice = ""
        while True:
            rem = deadline - time.monotonic()
            if rem <= 0:
                extra = f" (last notice: {last_notice})" if last_notice else ""
                raise TimeoutError(
                    f"timeout waiting for opcodes {[hex(op) for op in sorted(want_ops)]}{extra}"
                )
            raw, hdr = self.read_packet(timeout=rem)
            if capture_ops is not None and hdr.opcode in capture_ops:
                capture_ops[hdr.opcode].append(raw)
            if hdr.opcode in want_ops:
                return raw, hdr
            if hdr.opcode == OP_MESSAGE_PANEL and len(raw) >= 108:
                notice = decode_cstr(raw[12:108]).strip()
                if notice:
                    last_notice = notice
            if fail_ops and hdr.opcode in fail_ops:
                raise RuntimeError(f"{fail_ops[hdr.opcode]} (0x{hdr.opcode:04x})")

    def login_and_unlock(self, account: str, password: str = "SecPass123", token: str = "123456") -> list[str]:
        self.send_init_and_packet(build_account_login(account, password, self.next_tick()))
        login_raw, _ = self.wait_for_opcodes(
            {OP_CNF_ACCOUNT_LOGIN},
            fail_ops={
                OP_ALREADY_PLAYING: "account already playing",
                OP_STILL_PLAYING: "account still playing",
            },
        )
        if len(login_raw) < 32 + SEL_CHAR_SIZE:
            raise AssertionError(f"short 0x010A response: {len(login_raw)}")
        names = [decode_cstr(login_raw[32 + 16 + i * 16 : 32 + 16 + (i + 1) * 16]) for i in range(4)]

        # Numeric token unlock (retry once on 0x0FDF per existing public-demo toggle behavior)
        for attempt in range(2):
            self.send_packet(build_account_secure(token, self.next_tick(), 0))
            _, hdr = self.wait_for_opcodes({OP_ACCOUNT_SECURE, OP_ACCOUNT_SECURE_FAIL})
            if hdr.opcode == OP_ACCOUNT_SECURE:
                return names
            if attempt == 1:
                raise RuntimeError("numeric token unlock failed on both attempts")
        raise RuntimeError("unreachable")

    def create_character(self, slot: int, name: str, mob_class: int) -> int:
        self.send_packet(build_create_character(slot, name, mob_class, self.next_tick()))
        _, hdr = self.wait_for_opcodes({OP_CNF_NEW_CHARACTER, OP_NEW_CHARACTER_FAIL})
        return hdr.opcode

    def enter_world(self, slot: int = 0) -> int:
        self.send_packet(build_character_login(slot, self.next_tick()))
        raw, _ = self.wait_for_opcodes(
            {OP_CNF_CHARACTER_LOGIN},
            fail_ops={OP_CHARACTER_LOGIN_FAIL: "character login failed"},
        )
        if len(raw) < 1060:
            raise AssertionError(f"short 0x0114 response: {len(raw)}")
        return struct.unpack_from("<H", raw, 1058)[0]

    def logout_character(self, client_id: int) -> None:
        self.send_packet(build_character_logout(client_id, self.next_tick()))
        self.wait_for_opcodes({OP_CNF_CHARACTER_LOGOUT})


def _http_request(
    base_url: str,
    method: str,
    raw_path: str,
    *,
    body: bytes | None = None,
    headers: dict[str, str] | None = None,
    timeout: float = 5.0,
) -> tuple[int, str]:
    """Perform a raw HTTP/1.1 request without normalizing path traversal sequences."""
    parsed = urllib.parse.urlparse(base_url)
    host = parsed.hostname or "127.0.0.1"
    port = parsed.port or (443 if parsed.scheme == "https" else 80)
    conn = http.client.HTTPConnection(host, port, timeout=timeout)
    try:
        req_headers = dict(headers or {})
        if body is not None and "Content-Type" not in req_headers:
            req_headers["Content-Type"] = "application/json"
        conn.request(method, raw_path, body=body, headers=req_headers)
        resp = conn.getresponse()
        data = resp.read().decode("utf-8", errors="replace")
        return resp.status, data
    finally:
        conn.close()


def _resolve_sidecar_base_url() -> str:
    env_url = os.environ.get("OPENWYD_SIDECAR_URL", "").strip()
    if env_url:
        return env_url.rstrip("/")
    try:
        status, _ = _http_request("http://127.0.0.1:7515", "GET", "/healthz", timeout=1.0)
        if status == 200:
            return "http://127.0.0.1:7515"
    except OSError:
        pass
    proc = subprocess.run(
        [
            "docker",
            "inspect",
            "-f",
            "{{range .NetworkSettings.Networks}}{{.IPAddress}}{{end}}",
            "openwyd-dbsrv-1",
        ],
        capture_output=True,
        text=True,
        check=True,
    )
    ip = proc.stdout.strip()
    if not ip:
        raise RuntimeError("Could not resolve openwyd-dbsrv-1 container IP")
    return f"http://{ip}:7515"


def _psql(sql: str) -> str:
    pg_user = os.environ.get("OPENWYD_PG_USER", "openwyd")
    pg_db = os.environ.get("OPENWYD_PG_DB", "openwyd")
    proc = subprocess.run(
        [
            "docker",
            "exec",
            "openwyd-postgres-1",
            "psql",
            "-U",
            pg_user,
            "-d",
            pg_db,
            "-t",
            "-A",
            "-v",
            "ON_ERROR_STOP=1",
            "-c",
            sql,
        ],
        capture_output=True,
        text=True,
        check=False,
    )
    if proc.returncode != 0:
        raise RuntimeError(f"psql failed (rc={proc.returncode}): {proc.stderr.strip()}\nSQL: {sql}")
    return proc.stdout.strip()


def _container_states() -> dict[str, tuple[str, int]]:
    states: dict[str, tuple[str, int]] = {}
    for name in MONITORED_CONTAINERS:
        proc = subprocess.run(
            ["docker", "inspect", "-f", "{{.State.Status}}|{{.RestartCount}}", name],
            capture_output=True,
            text=True,
            check=True,
        )
        status, restarts = proc.stdout.strip().split("|", 1)
        states[name] = (status, int(restarts))
    return states


def _dbsrv_admin_token_configured() -> bool:
    proc = subprocess.run(
        ["docker", "inspect", "-f", "{{range .Config.Env}}{{println .}}{{end}}", "openwyd-dbsrv-1"],
        capture_output=True,
        text=True,
        check=True,
    )
    for line in proc.stdout.splitlines():
        if line.startswith("OPENWYD_ADMIN_TOKEN="):
            return bool(line.split("=", 1)[1].strip())
    return False


def _cleanup_sec_prefix(prefix: str = "sec_") -> None:
    safe_prefix = prefix.lower().replace("'", "''")
    _psql(
        f"""
        DELETE FROM item_audit_logs WHERE starts_with(LOWER(idempotency_key), 'enhance:{safe_prefix}');
        DELETE FROM enhance_transfer_records WHERE starts_with(LOWER(idempotency_key), '{safe_prefix}');
        DELETE FROM accounts WHERE starts_with(LOWER(username), '{safe_prefix}');
        """
    )


class TestEconomyAndProtocolSecurity(unittest.TestCase):
    sidecar_url: str
    web_url: str
    ws_url: str
    baseline_containers: dict[str, tuple[str, int]]

    @classmethod
    def setUpClass(cls) -> None:
        cls.sidecar_url = _resolve_sidecar_base_url()
        cls.web_url = os.environ.get("OPENWYD_WEB_URL", "http://127.0.0.1:8080").rstrip("/")
        cls.ws_url = os.environ.get("OPENWYD_WS_URL", "ws://127.0.0.1:8080/ws")

        status, body = _http_request(cls.sidecar_url, "GET", "/healthz")
        if status != 200:
            raise RuntimeError(f"dbsrv sidecar unhealthy ({cls.sidecar_url}/healthz): {status} {body}")
        status, body = _http_request(cls.web_url, "GET", "/healthz")
        if status != 200:
            raise RuntimeError(f"web edge unhealthy ({cls.web_url}/healthz): {status} {body}")

        _cleanup_sec_prefix("sec_")
        cls.baseline_containers = _container_states()

    @classmethod
    def tearDownClass(cls) -> None:
        _cleanup_sec_prefix("sec_")

    def _new_tag(self) -> str:
        return secrets.token_hex(3)

    def _register_account(
        self,
        prefix: str,
        password: str = "SecPass123",
        token: str = "123456",
    ) -> str:
        """Register a real bcrypt-backed account via live :7515/v1/auth/register (4..12 chars)."""
        tag = self._new_tag()
        account = f"sec_{prefix[:2]}{tag}"[:12]
        self.addCleanup(_cleanup_sec_prefix, account)
        body = json.dumps(
            {
                "username": account,
                "password": password,
                "numeric_password": token,
            }
        ).encode("utf-8")
        status, resp = _http_request(self.sidecar_url, "POST", "/v1/auth/register", body=body)
        if status == 429:
            time.sleep(2.1)
            status, resp = _http_request(self.sidecar_url, "POST", "/v1/auth/register", body=body)
        self.assertEqual(status, 201, f"POST /v1/auth/register({account}) failed: {status} {resp}")
        return account

    def _provision_live_character(self, prefix: str, mob_class: int = 0) -> tuple[str, str, int, int]:
        """Register an account + create a slot-0 character through live tmsrv/dbsrv and resolve PG IDs."""
        account = self._register_account(prefix)
        char_name = f"Sc{account[4:]}"[:14]

        with WydWsClient(self.ws_url) as client:
            client.login_and_unlock(account)
            op = client.create_character(0, char_name, mob_class)
            self.assertEqual(op, OP_CNF_NEW_CHARACTER, f"failed to create baseline char {char_name}")

        status, body = _http_request(
            self.sidecar_url,
            "GET",
            f"/v1/sessions/resolve?account={urllib.parse.quote(account)}&slot=0&season_id=season-1",
        )
        self.assertEqual(status, 200, f"resolve session failed: {status} {body}")
        resolved = json.loads(body)
        return account, char_name, int(resolved["account_id"]), int(resolved["character_id"])

    def _assert_containers_unrestarted(self) -> None:
        current = _container_states()
        for name, (base_status, base_restarts) in self.baseline_containers.items():
            cur_status, cur_restarts = current[name]
            self.assertEqual(cur_status, "running", f"{name} is no longer running (status={cur_status})")
            self.assertEqual(
                cur_restarts,
                base_restarts,
                f"{name} restarted during security test ({base_restarts} -> {cur_restarts})",
            )

    def test_01_concurrent_enhance_transfer_idempotency_replay(self) -> None:
        """10 simultaneous enhance-transfer requests with identical idempotency_key: strictly 1x 201, 9x 409."""
        account, _char_name, _account_id, char_id = self._provision_live_character("en", mob_class=0)
        idem_key = f"sec_enh_{self._new_tag()}"
        self.addCleanup(_cleanup_sec_prefix, "sec_enh_")

        payload = json.dumps(
            {
                "idempotency_key": idem_key,
                "character_id": char_id,
                "source_enhance_level": 11,
                "target_enhance_level": 12,
                "pity_counter": 3,
                "transferred_attrs": {"damage": 45, "crit": 5},
                "status": "completed",
            }
        ).encode("utf-8")

        workers = 10
        barrier = threading.Barrier(workers)
        results: list[tuple[int, str]] = []
        errors: list[str] = []
        lock = threading.Lock()

        def worker() -> None:
            try:
                barrier.wait(timeout=5.0)
                code, resp_body = _http_request(
                    self.sidecar_url,
                    "POST",
                    "/v1/items/enhance-transfer",
                    body=payload,
                    timeout=10.0,
                )
                with lock:
                    results.append((code, resp_body))
            except Exception as exc:  # pragma: no cover - surfaced by assertion below
                with lock:
                    errors.append(repr(exc))

        threads = [threading.Thread(target=worker) for _ in range(workers)]
        for t in threads:
            t.start()
        for t in threads:
            t.join(timeout=15.0)

        self.assertEqual(errors, [], f"unexpected worker exceptions: {errors}")
        self.assertEqual(len(results), workers)

        codes = [code for code, _ in results]
        self.assertEqual(codes.count(201), 1, f"expected strictly 1x 201 Created, got {codes} ({results})")
        self.assertEqual(codes.count(409), 9, f"expected strictly 9x 409 Conflict, got {codes} ({results})")
        self.assertEqual(codes.count(500), 0, f"expected 0x 500 Internal Server Error, got {results}")

        rec_count = int(
            _psql(f"SELECT COUNT(*) FROM enhance_transfer_records WHERE idempotency_key = '{idem_key}';")
        )
        self.assertEqual(rec_count, 1, f"enhance_transfer_records must have exactly 1 row for {idem_key}")

        audit_count = int(
            _psql(f"SELECT COUNT(*) FROM item_audit_logs WHERE idempotency_key = 'enhance:{idem_key}';")
        )
        self.assertEqual(audit_count, 1, f"item_audit_logs must have exactly 1 row for enhance:{idem_key}")
        self._assert_containers_unrestarted()

    def test_02_season_pass_duplicate_claim_and_unowned_premium_boundary(self) -> None:
        """Live 0x4106 rejects unowned Premium claims and duplicate (season_id, tier, track) claims."""
        account, _char_name, account_id, char_id = self._provision_live_character("sp", mob_class=0)

        # Seed Tier 5 progress with premium_unlocked=false before entering world so tmsrv hydrates it.
        seed_payload = json.dumps(
            {
                "account_id": account_id,
                "character_id": char_id,
                "points": 500,
                "tier": 5,
                "claimed_rewards": [],
                "extra_data": {"premium_unlocked": False},
            }
        ).encode("utf-8")
        status, body = _http_request(
            self.sidecar_url,
            "PUT",
            "/v1/seasons/season-1/progress",
            body=seed_payload,
        )
        self.assertEqual(status, 200, f"failed to seed season_progress: {status} {body}")

        initial_coin = int(_psql(f"SELECT coin FROM characters WHERE id = {char_id};"))

        with WydWsClient(self.ws_url) as client:
            client.login_and_unlock(account)
            client_id = client.enter_world(0)

            # Poll 0x4105 until async sidecar hydration finishes (tier == 5).
            hydrated: dict[str, int] | None = None
            for _ in range(30):
                client.send_packet(build_season_progress_query(client_id, client.next_tick()))
                raw_prog, _ = client.wait_for_opcodes({OP_SEASON_PROGRESS})
                prog = parse_season_progress(raw_prog)
                if prog["tier"] == 5:
                    hydrated = prog
                    break
                time.sleep(0.1)
            self.assertIsNotNone(hydrated, "tmsrv did not hydrate season_progress tier=5 within timeout")
            assert hydrated is not None
            self.assertEqual(hydrated["premium_unlocked"], 0)
            self.assertEqual(hydrated["free_bitmap"], 0)
            self.assertEqual(hydrated["premium_bitmap"], 0)

            # 1. Unauthorized Premium track claim -> ErrPremiumRequired (4), bitmap unchanged, zero gold granted.
            etc_on_prem: dict[int, list[bytes]] = {OP_UPDATE_ETC: []}
            client.send_packet(build_season_claim(client_id, client.next_tick(), 1, 1, 1))
            raw_claim, _ = client.wait_for_opcodes({OP_SEASON_CLAIM}, capture_ops=etc_on_prem)
            prem_claim = parse_season_claim(raw_claim)
            self.assertEqual(
                prem_claim["result_code"],
                CLAIM_ERR_PREMIUM_REQUIRED,
                f"unowned Premium claim must return ErrPremiumRequired (4), got {prem_claim}",
            )
            self.assertEqual(etc_on_prem[OP_UPDATE_ETC], [], "unowned Premium claim must grant zero gold")

            client.send_packet(build_season_progress_query(client_id, client.next_tick()))
            raw_prog, _ = client.wait_for_opcodes({OP_SEASON_PROGRESS})
            after_prem = parse_season_progress(raw_prog)
            self.assertEqual(after_prem["premium_bitmap"], 0)
            self.assertEqual(after_prem["free_bitmap"], 0)

            # 2. Unreached tier (tier=10 > 5) & wrong season (season_id=999) -> cleanly rejected.
            client.send_packet(build_season_claim(client_id, client.next_tick(), 1, 10, 0))
            raw_claim, _ = client.wait_for_opcodes({OP_SEASON_CLAIM})
            self.assertEqual(parse_season_claim(raw_claim)["result_code"], CLAIM_ERR_TIER_NOT_REACHED)

            client.send_packet(build_season_claim(client_id, client.next_tick(), 999, 1, 0))
            raw_claim, _ = client.wait_for_opcodes({OP_SEASON_CLAIM})
            self.assertEqual(parse_season_claim(raw_claim)["result_code"], CLAIM_ERR_SEASON_MISMATCH)

            # 3. Legitimate first Free Tier 1 claim -> ResultCode == 0 (None).
            etc_first: dict[int, list[bytes]] = {OP_UPDATE_ETC: []}
            client.send_packet(build_season_claim(client_id, client.next_tick(), 1, 1, 0))
            raw_claim, _ = client.wait_for_opcodes({OP_SEASON_CLAIM}, capture_ops=etc_first)
            first_claim = parse_season_claim(raw_claim)
            self.assertEqual(first_claim["result_code"], CLAIM_ERR_NONE, f"first free claim failed: {first_claim}")
            self.assertGreaterEqual(
                len(etc_first[OP_UPDATE_ETC]),
                1,
                "expected MSG_UpdateEtc gold notification on first Free Tier 1 claim",
            )
            self.assertEqual(
                parse_update_etc_coin(etc_first[OP_UPDATE_ETC][-1]) - initial_coin,
                50000,
                "first Free Tier 1 claim must grant exactly +50000 gold",
            )

            client.send_packet(build_season_progress_query(client_id, client.next_tick()))
            raw_prog, _ = client.wait_for_opcodes({OP_SEASON_PROGRESS})
            after_first = parse_season_progress(raw_prog)
            self.assertEqual(after_first["free_bitmap"], 1, f"expected bit 0 set in free_bitmap: {after_first}")
            self.assertEqual(after_first["premium_bitmap"], 0)

            # 4. Duplicate replay claim of the exact same (season_id=1, tier=1, free) -> ErrAlreadyClaimed (5).
            etc_second: dict[int, list[bytes]] = {OP_UPDATE_ETC: []}
            client.send_packet(build_season_claim(client_id, client.next_tick(), 1, 1, 0))
            raw_claim, _ = client.wait_for_opcodes({OP_SEASON_CLAIM}, capture_ops=etc_second)
            second_claim = parse_season_claim(raw_claim)
            self.assertEqual(
                second_claim["result_code"],
                CLAIM_ERR_ALREADY_CLAIMED,
                f"duplicate claim must return ErrAlreadyClaimed (5), got {second_claim}",
            )
            self.assertEqual(etc_second[OP_UPDATE_ETC], [], "duplicate claim must NOT grant gold again")

            client.send_packet(build_season_progress_query(client_id, client.next_tick()))
            raw_prog, _ = client.wait_for_opcodes({OP_SEASON_PROGRESS})
            after_second = parse_season_progress(raw_prog)
            self.assertEqual(after_second["free_bitmap"], 1)
            self.assertEqual(after_second["premium_bitmap"], 0)

            # Clean character logout flushes DBSaveMob immediately to PostgreSQL.
            client.logout_character(client_id)

        time.sleep(0.2)
        claimed_json = _psql(
            f"SELECT claimed_rewards::text FROM season_progress WHERE season_id = 'season-1' AND account_id = {account_id};"
        )
        claimed_list = json.loads(claimed_json)
        self.assertEqual(claimed_list, ["free:1"], f"expected single free:1 reward persisted, got {claimed_list}")

        final_coin = int(_psql(f"SELECT coin FROM characters WHERE id = {char_id};"))
        # Default Season 1 free tier 1 grants 50,000 gold (single payout, never 100,000).
        self.assertEqual(
            final_coin - initial_coin,
            50000,
            f"expected exactly one Tier 1 free gold payout (+50000), got delta={final_coin - initial_coin}",
        )
        self._assert_containers_unrestarted()

    def test_03_protocol_fuzz_invalid_class_unlearned_skills_and_malformed_packets(self) -> None:
        """Live tmsrv rejects MobClass=99, unlearned skills on 0x4101, and truncated/oversized packets."""
        # --- Vector A: Forged MobClass=99 (and -1, 5) on MSG_CreateCharacter (0x020F) ---
        cls_acct = self._register_account("cl")
        tag = cls_acct[6:]

        with WydWsClient(self.ws_url) as client:
            client.login_and_unlock(cls_acct)
            for bad_class in (99, -1, 5):
                op = client.create_character(0, f"BadCls{tag}", bad_class)
                self.assertEqual(
                    op,
                    OP_NEW_CHARACTER_FAIL,
                    f"MobClass={bad_class} must be rejected with 0x011A, got 0x{op:04x}",
                )

        bad_char_count = int(
            _psql(
                f"""
                SELECT COUNT(*) FROM characters c
                JOIN accounts a ON a.id = c.account_id
                WHERE LOWER(a.username) = LOWER('{cls_acct}');
                """
            )
        )
        self.assertEqual(bad_char_count, 0, "forged MobClass must not create any character row in PostgreSQL")

        # --- Vector B: Unlearned skill IDs on MSG_SkillPresetSync (0x4101) ---
        sk_acct, _sk_char, _sk_acct_id, sk_char_id = self._provision_live_character("sk", mob_class=0)
        with WydWsClient(self.ws_url) as client:
            client.login_and_unlock(sk_acct)
            client_id = client.enter_world(0)

            # Positive control: save a valid empty-slot preset 0 and wait until sidecar persists it
            # (proves session binding and 0x4101 -> sidecar -> PostgreSQL pipeline are live).
            baseline_persisted = False
            for _ in range(25):
                client.send_packet(
                    build_skill_preset_sync(
                        client_id,
                        client.next_tick(),
                        action=0,
                        preset_index=0,
                        slots=[-1] * 16,
                        preset_name="ValidBase",
                    )
                )
                time.sleep(0.15)
                st_code, st_body = _http_request(
                    self.sidecar_url, "GET", f"/v1/characters/{sk_char_id}/skill-presets"
                )
                if st_code == 200 and any(
                    p.get("name") == "ValidBase" for p in json.loads(st_body).get("presets", [])
                ):
                    baseline_persisted = True
                    break
            self.assertTrue(
                baseline_persisted,
                "baseline valid 0x4101 preset did not persist via sidecar (positive control failed)",
            )

            # Send adversarial 0x4101 SavePreset payloads with unlearned / cross-class / out-of-range skills.
            malicious_slot_sets = [
                (0, "OverwriteBad", [96, 300, -1, -1]),   # Attempt to overwrite valid preset 0
                (1, "UnlearnedWR", [96, 97, -1, -1]),     # Warrior skills on level-1 TK
                (1, "UnlearnedTr", [300, 304, -1, -1]),   # Transcendence skills
                (2, "OutOfRange", [9999, -42, 255, -1]),  # Out-of-range / invalid negative IDs
            ]
            for preset_idx, preset_name, slots in malicious_slot_sets:
                client.send_packet(
                    build_skill_preset_sync(
                        client_id,
                        client.next_tick(),
                        action=0,
                        preset_index=preset_idx,
                        slots=slots,
                        preset_name=preset_name,
                    )
                )

            # Also send out-of-range preset_index=9 switch attempt.
            client.send_packet(
                build_skill_preset_sync(
                    client_id,
                    client.next_tick(),
                    action=1,
                    preset_index=9,
                    slots=[-1] * 16,
                    preset_name="BadIdx",
                )
            )

            # Send truncated 0x4101 (16 bytes < 72) and truncated 0x4106 (14 bytes < 20) inside live session.
            short_4101 = bytearray(16)
            short_4101[0:12] = encode_header(16, OP_SKILL_PRESET_SYNC, client_id, client.next_tick())
            client.send_packet(bytes(short_4101))

            short_4106 = bytearray(14)
            short_4106[0:12] = encode_header(14, OP_SEASON_CLAIM, client_id, client.next_tick())
            client.send_packet(bytes(short_4106))

            # Verify tmsrv session is still alive and responsive after malformed/adversarial packets.
            client.send_packet(build_season_progress_query(client_id, client.next_tick()))
            raw_prog, _ = client.wait_for_opcodes({OP_SEASON_PROGRESS})
            self.assertEqual(parse_season_progress(raw_prog)["season_id"], 1)
            client.logout_character(client_id)

        time.sleep(0.3)
        status, body = _http_request(self.sidecar_url, "GET", f"/v1/characters/{sk_char_id}/skill-presets")
        self.assertEqual(status, 200, f"GET skill-presets failed: {status} {body}")
        presets = json.loads(body).get("presets", [])
        self.assertEqual(
            len(presets),
            1,
            f"unlearned/malicious skill presets must never be persisted to PG, got {presets}",
        )
        self.assertEqual(presets[0]["preset_index"], 0)
        self.assertEqual(presets[0]["name"], "ValidBase")
        self.assertEqual(presets[0]["hotbar_slots"], [-1] * 16)

        # --- Vector C: Malformed framing (truncated body, Size < 12, Size > 4096, Size > 8192) ---
        # 1. Truncated frame claiming Size=116 with only 20 bytes delivered before abrupt close.
        with WydWsClient(self.ws_url) as fuzz:
            valid_login = encode_frame(build_account_login("sec_trunc", "pw", 1001), 1)
            fuzz.send_raw_binary(struct.pack("<I", INIT_CODE) + valid_login[:20])
            time.sleep(0.05)

        # 2. Header declaring Size=8 (< sizeof(HEADER)=12).
        with WydWsClient(self.ws_url) as fuzz:
            tiny = struct.pack("<IHBB", INIT_CODE, 8, 1, 0) + b"\x00\x00\x00\x00"
            fuzz.send_raw_binary(tiny)
            time.sleep(0.05)

        # 3. Encrypted packet with Size=4100 (> 4096).
        with WydWsClient(self.ws_url) as fuzz:
            big_plain = bytearray(4100)
            big_plain[0:12] = encode_header(4100, OP_ACCOUNT_LOGIN, 0, 1002)
            fuzz.send_init_and_packet(bytes(big_plain))
            time.sleep(0.05)

        # 4. Header declaring Size=16384 (> MAX_MESSAGE_SIZE=8192) with garbage payload.
        with WydWsClient(self.ws_url) as fuzz:
            oversized = struct.pack("<IHBBHHI", INIT_CODE, 16384, 1, 0xFF, OP_ACCOUNT_LOGIN, 0, 1003) + b"\x41" * 64
            fuzz.send_raw_binary(oversized)
            time.sleep(0.05)

        # Post-fuzz liveness check: a fresh client must connect and authenticate cleanly!
        probe_acct = self._register_account("ok")
        with WydWsClient(self.ws_url) as healthy:
            names = healthy.login_and_unlock(probe_acct)
            self.assertEqual(len(names), 4)

        self._assert_containers_unrestarted()

    def test_04_invalid_season_id_injection_and_electron_cache_bridge_traversal(self) -> None:
        """Live sidecar rejects path-traversal/SQLi seasonId; Electron cache_bridge rejects traversal/NUL."""
        # --- Vector A: Live :7515/v1/seasons/... path-traversal & SQLi inputs ---
        valid_body = json.dumps(
            {"account_id": 1, "points": 100, "tier": 1, "claimed_rewards": []}
        ).encode("utf-8")

        # Raw unencoded traversal path -> Go ServeMux refuses/redirects/404s (never 200 or 500).
        status, body = _http_request(
            self.sidecar_url, "GET", "/v1/seasons/../../etc/passwd/progress?account_id=1"
        )
        self.assertIn(status, (301, 400, 404), f"unexpected status on raw traversal: {status} {body}")

        # Percent-encoded path traversal and SQLi strings -> strictly 400 Bad Request!
        bad_encoded_ids = (
            "..%2F..%2Fetc%2Fpasswd",
            "1%3B%20DROP%20TABLE%20accounts%3B--",
            "season%201",
            "-bad-leading-dash",
        )
        for enc_id in bad_encoded_ids:
            code, resp = _http_request(
                self.sidecar_url, "GET", f"/v1/seasons/{enc_id}/progress?account_id=1"
            )
            self.assertEqual(code, 400, f"GET seasonId={enc_id} must return 400, got {code}: {resp}")

            code, resp = _http_request(
                self.sidecar_url, "PUT", f"/v1/seasons/{enc_id}/progress", body=valid_body
            )
            self.assertEqual(code, 400, f"PUT seasonId={enc_id} must return 400, got {code}: {resp}")

            code, resp = _http_request(
                self.sidecar_url,
                "GET",
                f"/v1/sessions/resolve?account=sec_probe&slot=0&season_id={enc_id}",
            )
            self.assertEqual(code, 400, f"resolve season_id={enc_id} must return 400, got {code}: {resp}")

        # Confirm accounts table is intact after SQLi probes.
        acct_table_exists = _psql("SELECT to_regclass('public.accounts');")
        self.assertEqual(acct_table_exists, "accounts")

        # --- Vector B: Electron desktop/cache_bridge.mjs path-traversal rejection via Node ---
        self.assertTrue(CACHE_BRIDGE_PATH.is_file(), f"missing {CACHE_BRIDGE_PATH}")
        base_tmp = Path("/tmp/opencode")
        base_tmp.mkdir(parents=True, exist_ok=True)
        tmp_cache = Path(tempfile.mkdtemp(prefix="sec_cache_bridge_", dir=base_tmp))
        self.addCleanup(shutil.rmtree, tmp_cache, True)

        node_script = """
import assert from "node:assert/strict";
import fs from "node:fs";
const { createAssetCacheBridge, validateAssetHash } = await import(process.env.BRIDGE_URL);

const cacheDir = process.env.CACHE_DIR;
const bridge = createAssetCacheBridge({ cacheDir });
const badInputs = [
  "../../etc/passwd",
  "../secret",
  "/etc/passwd",
  "/tmp/evil",
  "0123456789abcdef\\u0000evil",
  "0123456789abcdef/../../escape",
  "..\\\\..\\\\windows\\\\win.ini",
  "a".repeat(65),
  "short",
];

for (const bad of badInputs) {
  assert.throws(() => validateAssetHash(bad), RangeError, `validateAssetHash allowed ${JSON.stringify(bad)}`);
  await assert.rejects(() => bridge.readAssetChunk(bad, 0, 16), RangeError, `readAssetChunk allowed ${JSON.stringify(bad)}`);
  await assert.rejects(() => bridge.writeAssetChunk(bad, 0, Buffer.from("evil")), RangeError, `writeAssetChunk allowed ${JSON.stringify(bad)}`);
}

const entries = fs.readdirSync(cacheDir);
assert.equal(entries.length, 0, `expected empty cacheDir after rejected writes, got ${entries}`);
console.log("CACHE_BRIDGE_SEC_OK");
"""
        env = os.environ.copy()
        env["BRIDGE_URL"] = CACHE_BRIDGE_PATH.as_uri()
        env["CACHE_DIR"] = str(tmp_cache)
        proc = subprocess.run(
            ["node", "--input-type=module", "-e", node_script],
            cwd=REPO_ROOT,
            env=env,
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(
            proc.returncode,
            0,
            f"cache_bridge security probe failed (rc={proc.returncode}):\nSTDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}",
        )
        self.assertIn("CACHE_BRIDGE_SEC_OK", proc.stdout)
        self._assert_containers_unrestarted()

    def test_05_admin_and_auth_boundary_enforcement(self) -> None:
        """Direct :7515/v1/admin/* rejects missing/wrong token; public Nginx blocks all admin prefixes with 403."""
        token_configured = _dbsrv_admin_token_configured()
        expected_direct_status = 401 if token_configured else 403

        admin_routes = (
            ("GET", "/v1/admin/summary"),
            ("GET", "/v1/admin/audit/items"),
            ("GET", "/v1/admin/audit/admin"),
            ("POST", "/v1/admin/accounts/sec_nobody/ban"),
            ("PUT", "/v1/admin/seasons/active"),
        )
        for method, path in admin_routes:
            # No Authorization header
            code, body = _http_request(self.sidecar_url, method, path)
            self.assertEqual(
                code,
                expected_direct_status,
                f"direct {method} {path} without token: got {code} want {expected_direct_status} ({body})",
            )

            # Wrong Bearer token
            code, body = _http_request(
                self.sidecar_url,
                method,
                path,
                headers={"Authorization": "Bearer sec-invalid-token-999999"},
            )
            self.assertEqual(
                code,
                expected_direct_status,
                f"direct {method} {path} with wrong token: got {code} want {expected_direct_status} ({body})",
            )

        # Public Nginx edge must ALWAYS return 403 Forbidden regardless of headers.
        nginx_admin_paths = (
            "/v1/admin/summary",
            "/v1/admin/audit/items",
            "/api/admin/summary",
            "/api/v1/admin/summary",
        )
        for path in nginx_admin_paths:
            code, body = _http_request(self.web_url, "GET", path)
            self.assertEqual(code, 403, f"Nginx GET {path} must return 403, got {code}: {body}")

            code, body = _http_request(
                self.web_url,
                "GET",
                path,
                headers={"Authorization": "Bearer any-token"},
            )
            self.assertEqual(code, 403, f"Nginx GET {path} (with auth) must return 403, got {code}: {body}")

        self._assert_containers_unrestarted()

    def test_06_post_attack_postgresql_integrity_and_container_health_audit(self) -> None:
        """Audit PostgreSQL tables for zero negative gold, duplicates, invalid classes, or dirty seasons."""
        # Clean up any leftover synthetic rows before final integrity assertions.
        _cleanup_sec_prefix("sec_")

        checks: list[tuple[str, str]] = [
            (
                "negative account storage_coin or donate_balance",
                "SELECT COUNT(*) FROM accounts WHERE storage_coin < 0 OR donate_balance < 0;",
            ),
            (
                "negative character coin",
                "SELECT COUNT(*) FROM characters WHERE coin < 0;",
            ),
            (
                "invalid character class_id outside 0..4",
                "SELECT COUNT(*) FROM characters WHERE class_id NOT IN (0, 1, 2, 3, 4);",
            ),
            (
                "duplicate enhance_transfer_records idempotency_key",
                "SELECT COUNT(*) FROM (SELECT idempotency_key FROM enhance_transfer_records GROUP BY idempotency_key HAVING COUNT(*) > 1) t;",
            ),
            (
                "duplicate item_audit_logs idempotency_key",
                "SELECT COUNT(*) FROM (SELECT idempotency_key FROM item_audit_logs GROUP BY idempotency_key HAVING COUNT(*) > 1) t;",
            ),
            (
                "negative or malformed season_progress rows",
                "SELECT COUNT(*) FROM season_progress WHERE points < 0 OR tier < 0 OR season_id !~ '^[A-Za-z0-9][A-Za-z0-9_-]{0,63}$';",
            ),
            (
                "duplicate reward entries inside season_progress.claimed_rewards",
                """
                SELECT COUNT(*) FROM (
                    SELECT sp.id, elem
                    FROM season_progress sp, jsonb_array_elements_text(sp.claimed_rewards) AS elem
                    GROUP BY sp.id, elem
                    HAVING COUNT(*) > 1
                ) t;
                """,
            ),
            (
                "leftover sec_* synthetic accounts",
                "SELECT COUNT(*) FROM accounts WHERE starts_with(LOWER(username), 'sec_');",
            ),
        ]

        for label, sql in checks:
            count = int(_psql(sql))
            self.assertEqual(count, 0, f"PostgreSQL integrity audit failed for {label}: count={count}")

        self._assert_containers_unrestarted()


if __name__ == "__main__":
    unittest.main()
