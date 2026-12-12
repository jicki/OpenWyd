import test from "node:test";
import assert from "node:assert/strict";
import crypto from "node:crypto";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";

import {
  createAssetCacheBridge,
  validateAssetHash,
} from "../cache_bridge.mjs";
import {
  buildMainWindowOptions,
  DEFAULT_CLIENT_URL,
  validateClientUrl,
} from "../main.mjs";

test("cache_bridge writes and reads 64KB chunks with matching SHA-256", async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), "openwyd-desktop-cache-"));
  try {
    const bridge = createAssetCacheBridge({ cacheDir: tmpDir });
    const payload = crypto.randomBytes(64 * 1024);
    const hash = crypto.createHash("sha256").update(payload).digest("hex");

    const half = 32 * 1024;
    await bridge.writeAssetChunk(hash, 0, payload.subarray(0, half));
    await bridge.writeAssetChunk(hash, half, payload.subarray(half));

    const chunkA = await bridge.readAssetChunk(hash, 0, half);
    const chunkB = await bridge.readAssetChunk(hash, half, half);
    const reconstructed = Buffer.concat([chunkA, chunkB]);

    assert.equal(reconstructed.length, payload.length);
    assert.equal(
      crypto.createHash("sha256").update(reconstructed).digest("hex"),
      hash,
    );

    const stats = await bridge.getCacheStats();
    assert.equal(stats.fileCount, 1);
    assert.equal(stats.totalBytes, payload.length);
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test("cache_bridge rejects path traversal and malformed asset hashes with RangeError", async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), "openwyd-desktop-sec-"));
  try {
    const bridge = createAssetCacheBridge({ cacheDir: tmpDir });
    const badHashes = [
      "../../etc/passwd",
      "../secret",
      "short123",
      "g".repeat(32),
      "a".repeat(65),
      "0123456789abcdef/evil",
    ];
    for (const bad of badHashes) {
      assert.throws(() => validateAssetHash(bad), RangeError);
      await assert.rejects(() => bridge.readAssetChunk(bad, 0, 16), RangeError);
      await assert.rejects(
        () => bridge.writeAssetChunk(bad, 0, Buffer.from("x")),
        RangeError,
      );
    }
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test("BrowserWindow options enforce strict Electron sandbox isolation and CommonJS preload", () => {
  const opts = buildMainWindowOptions({
    width: 1280,
    height: 720,
  });
  assert.equal(opts.webPreferences.contextIsolation, true);
  assert.equal(opts.webPreferences.nodeIntegration, false);
  assert.equal(opts.webPreferences.sandbox, true);
  assert.equal(opts.webPreferences.webSecurity, true);
  assert.ok(opts.webPreferences.preload.endsWith("preload.cjs"));
  const preloadSrc = fs.readFileSync(opts.webPreferences.preload, "utf-8");
  assert.ok(preloadSrc.includes('require("electron")') || preloadSrc.includes("require('electron')"));
  assert.ok(!/^\s*import\s+/m.test(preloadSrc));

  assert.equal(validateClientUrl("http://127.0.0.1:8080/").protocol, "http:");
  assert.equal(validateClientUrl("https://play.openwyd.org/").protocol, "https:");
  assert.throws(() => validateClientUrl("file:///etc/passwd"), RangeError);
  assert.throws(() => validateClientUrl("javascript:alert(1)"), RangeError);

  const defaultUrl = validateClientUrl(DEFAULT_CLIENT_URL);
  assert.equal(defaultUrl.origin, "http://127.0.0.1:8080");
  assert.equal(defaultUrl.pathname, "/");
  assert.equal(defaultUrl.searchParams.get("assetMode"), "tiered");
});

test("cache_bridge handles concurrent writes without truncation and rejects huge sparse offsets", async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), "openwyd-desktop-conc-"));
  try {
    const bridge = createAssetCacheBridge({ cacheDir: tmpDir });
    const a = Buffer.alloc(16 * 1024, 0xaa);
    const b = Buffer.alloc(16 * 1024, 0xbb);
    const hash = "0123456789abcdef0123456789abcdef";

    await Promise.all([
      bridge.writeAssetChunk(hash, 0, a),
      bridge.writeAssetChunk(hash, 16 * 1024, b),
    ]);
    const readA = await bridge.readAssetChunk(hash, 0, 16 * 1024);
    const readB = await bridge.readAssetChunk(hash, 16 * 1024, 16 * 1024);
    assert.deepEqual(readA, a);
    assert.deepEqual(readB, b);

    await assert.rejects(
      () => bridge.writeAssetChunk(hash, 2 * 1024 * 1024 * 1024, Buffer.from("x")),
      RangeError,
    );
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});
