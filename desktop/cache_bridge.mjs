import fs from "node:fs/promises";
import path from "node:path";

const ASSET_HASH_RE = /^[0-9a-f]{16,64}$/;
const MAX_CHUNK_BYTES = 16 * 1024 * 1024; // 16 MiB per IPC chunk

export function validateAssetHash(hash) {
  if (typeof hash !== "string" || !ASSET_HASH_RE.test(hash)) {
    throw new RangeError(
      `Invalid asset hash: expected 16-64 lowercase hex characters`,
    );
  }
  return hash;
}

function validateOffsetAndLength(offset, length) {
  if (!Number.isSafeInteger(offset) || offset < 0) {
    throw new RangeError(`Invalid chunk offset: ${offset}`);
  }
  if (
    !Number.isSafeInteger(length) ||
    length < 0 ||
    length > MAX_CHUNK_BYTES
  ) {
    throw new RangeError(`Invalid chunk length: ${length}`);
  }
}

export function createAssetCacheBridge({ cacheDir }) {
  if (!cacheDir || typeof cacheDir !== "string") {
    throw new TypeError("cacheDir must be a non-empty string");
  }
  const rootDir = path.resolve(cacheDir);

  function resolveEntryPath(hash) {
    const safeHash = validateAssetHash(hash);
    const entryPath = path.resolve(rootDir, `${safeHash}.bin`);
    if (path.dirname(entryPath) !== rootDir) {
      throw new RangeError("Resolved asset path escapes cache directory");
    }
    return entryPath;
  }

  async function ensureDir() {
    await fs.mkdir(rootDir, { recursive: true });
  }

  async function getCacheStats() {
    await ensureDir();
    const entries = await fs.readdir(rootDir, { withFileTypes: true });
    let fileCount = 0;
    let totalBytes = 0;
    for (const entry of entries) {
      if (!entry.isFile() || !entry.name.endsWith(".bin")) continue;
      const st = await fs.stat(path.join(rootDir, entry.name));
      fileCount += 1;
      totalBytes += st.size;
    }
    return { cacheDir: rootDir, fileCount, totalBytes };
  }

  async function writeAssetChunk(hash, offset, bytes) {
    const entryPath = resolveEntryPath(hash);
    const buffer = Buffer.isBuffer(bytes)
      ? bytes
      : bytes instanceof Uint8Array
        ? Buffer.from(bytes.buffer, bytes.byteOffset, bytes.byteLength)
        : null;
    if (!buffer) {
      throw new TypeError("bytes must be a Buffer or Uint8Array");
    }
    validateOffsetAndLength(offset, buffer.length);
    await ensureDir();

    const flag = await fs
      .access(entryPath)
      .then(() => "r+")
      .catch(() => "w+");
    const handle = await fs.open(entryPath, flag);
    try {
      const { bytesWritten } = await handle.write(
        buffer,
        0,
        buffer.length,
        offset,
      );
      return { hash, offset, bytesWritten };
    } finally {
      await handle.close();
    }
  }

  async function readAssetChunk(hash, offset, length) {
    const entryPath = resolveEntryPath(hash);
    validateOffsetAndLength(offset, length);
    const handle = await fs.open(entryPath, "r");
    try {
      const buf = Buffer.alloc(length);
      const { bytesRead } = await handle.read(buf, 0, length, offset);
      return buf.subarray(0, bytesRead);
    } finally {
      await handle.close();
    }
  }

  return {
    getCacheStats,
    readAssetChunk,
    writeAssetChunk,
  };
}
