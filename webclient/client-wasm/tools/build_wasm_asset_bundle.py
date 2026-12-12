#!/usr/bin/env python3
"""Build the large OpenWyd asset package independently from the WASM link."""

from __future__ import annotations

import argparse
import gzip
import hashlib
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from typing import Any, Sequence

TOOLS_DIRECTORY = Path(__file__).resolve().parent
if str(TOOLS_DIRECTORY) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIRECTORY))

from build_gdi_font_atlas import (  # noqa: E402
    ATLAS_NAME,
    MANIFEST_NAME,
    build_gdi_font_atlas,
)
from preload_manifest import read_preload_entries  # noqa: E402
from split_asset_tiers import (  # noqa: E402
    REQUIRED_TIER0_PATHS,
    normalize_wasm_path,
    split_manifest_into_tiers,
)


ASSET_STATE_SCHEMA_VERSION = 4
BOOTSTRAP_NAME = "openwyd_assets.js"
STATE_NAME = "openwyd_assets.state.json"
TIERED_MANIFEST_NAME = "tiered_asset_manifest.json"
TIERED_MANIFEST_SCHEMA_VERSION = 1
TIER_ORDER = ("tier0_boot", "tier1_armia", "tier2_ondemand")
HASH_CACHE_SCHEMA_VERSION = 1


def _use_single_buffer_streaming_loader(loader_path: Path) -> None:
    """Avoid file_packager's two-copy peak for very large monolithic data.

    Emscripten 6 collects every response chunk and then allocates a second
    contiguous buffer. The OpenWyd package is over 500 MB, so that transiently
    requires more than 1 GB before the WASM heap and WebGL allocations. Fill
    the final, exactly-sized package buffer as chunks arrive instead. The
    package is still fetched and mounted in full before the client boots.
    """

    source = loader_path.read_text(encoding="utf-8")
    original = """        const chunks = [];
        const headers = response.headers;
        const total = Number(headers.get('Content-Length') || packageSize);
        let loaded = 0;

        Module['setStatus'] && Module['setStatus']('Downloading data...');
        const reader = response.body.getReader();

        while (1) {
          var {done, value} = await reader.read();
          if (done) break;
          chunks.push(value);
          loaded += value.length;
          Module['dataFileDownloads'][packageName] = {loaded, total};

          let totalLoaded = 0;
          let totalSize = 0;

          for (const download of Object.values(Module['dataFileDownloads'])) {
            totalLoaded += download.loaded;
            totalSize += download.total;
          }

          Module['setStatus'] && Module['setStatus'](`Downloading data... (${totalLoaded}/${totalSize})`);
        }

        const packageData = new Uint8Array(chunks.map((c) => c.length).reduce((a, b) => a + b, 0));
        let offset = 0;
        for (const chunk of chunks) {
          packageData.set(chunk, offset);
          offset += chunk.length;
        }
        return packageData.buffer;
"""
    replacement = """        const headers = response.headers;
        const total = Number(headers.get('Content-Length') || packageSize);
        let loaded = 0;

        Module['setStatus'] && Module['setStatus']('Downloading data...');
        if (!response.body) return response.arrayBuffer();
        const reader = response.body.getReader();
        const packageData = new Uint8Array(packageSize);

        while (1) {
          var {done, value} = await reader.read();
          if (done) break;
          if (loaded + value.length > packageData.length) {
            throw new Error(`Asset package exceeded declared size: ${packageName}`);
          }
          packageData.set(value, loaded);
          loaded += value.length;
          Module['dataFileDownloads'][packageName] = {loaded, total};

          let totalLoaded = 0;
          let totalSize = 0;

          for (const download of Object.values(Module['dataFileDownloads'])) {
            totalLoaded += download.loaded;
            totalSize += download.total;
          }

          Module['setStatus'] && Module['setStatus'](`Downloading data... (${totalLoaded}/${totalSize})`);
        }

        if (loaded !== packageData.length) {
          throw new Error(`Asset package size mismatch: ${loaded}/${packageData.length}`);
        }
        return packageData.buffer;
"""
    if source.count(original) != 1:
        raise RuntimeError(
            "unsupported Emscripten file_packager streaming loader; "
            "expected exactly one chunk-concatenation block"
        )
    loader_path.write_text(
        source.replace(original, replacement),
        encoding="utf-8",
        newline="\n",
    )


def _use_bounded_memory_indexeddb_cache(loader_path: Path) -> None:
    """Keep the monolithic package in IndexedDB without full-size copies.

    Emscripten's default cache starts every 64 MB write/read concurrently.  On
    a 500+ MB package that retains all chunk copies and, on reads, allocates a
    second complete buffer for concatenation.  Process one chunk at a time and
    copy it directly into the final buffer.  The package remains monolithic:
    it is still completely restored and mounted before the client starts.
    """

    source = loader_path.read_text(encoding="utf-8")
    cache_pattern = re.compile(
        r"^        async function cacheRemotePackage\([\s\S]*?"
        r"^        \}\r?\n\r?\n",
        re.MULTILINE,
    )
    fetch_pattern = re.compile(
        r"^        async function fetchCachedPackage\([\s\S]*?"
        r"^        \}\r?\n\r?\n",
        re.MULTILINE,
    )
    fallback_pattern = re.compile(
        r"^        async function preloadFallback\(error\) \{[\s\S]*?"
        r"^        \}\r?\n\r?\n",
        re.MULTILINE,
    )
    cache_replacement = """        async function cacheRemotePackage(db, packageName, packageData, packageMeta) {
          var chunkCount = Math.ceil(packageData.byteLength / CHUNK_SIZE);

          for (var chunkId = 0; chunkId < chunkCount; chunkId++) {
            var chunkStart = chunkId * CHUNK_SIZE;
            var chunkEnd = Math.min(packageData.byteLength, chunkStart + CHUNK_SIZE);
            var chunk = packageData.slice(chunkStart, chunkEnd);
            await new Promise((resolve, reject) => {
              var transaction = db.transaction([PACKAGE_STORE_NAME], IDB_RW);
              var packages = transaction.objectStore(PACKAGE_STORE_NAME);
              var request = packages.put(chunk, `package/${packageName}/${chunkId}`);
              request.onerror = reject;
              transaction.oncomplete = resolve;
              transaction.onerror = reject;
              transaction.onabort = reject;
            });
            chunk = undefined;
          }

          await new Promise((resolve, reject) => {
            var transaction = db.transaction([METADATA_STORE_NAME], IDB_RW);
            var metadata = transaction.objectStore(METADATA_STORE_NAME);
            var request = metadata.put(
              {'uuid': packageMeta.uuid, 'chunkCount': chunkCount},
              `metadata/${packageName}`
            );
            request.onerror = reject;
            transaction.oncomplete = resolve;
            transaction.onerror = reject;
            transaction.onabort = reject;
          });
          return packageData;
        }

        async function deleteCachedPackage(db, packageName, packageMeta) {
          await new Promise((resolve, reject) => {
            var transaction = db.transaction(
              [PACKAGE_STORE_NAME, METADATA_STORE_NAME],
              IDB_RW
            );
            var packages = transaction.objectStore(PACKAGE_STORE_NAME);
            var metadata = transaction.objectStore(METADATA_STORE_NAME);
            var chunkCount = Number(packageMeta && packageMeta['chunkCount']) || 0;
            for (var chunkId = 0; chunkId < chunkCount; chunkId++) {
              packages.delete(`package/${packageName}/${chunkId}`);
            }
            metadata.delete(`metadata/${packageName}`);
            transaction.oncomplete = resolve;
            transaction.onerror = reject;
            transaction.onabort = reject;
          });
        }

"""
    fetch_replacement = """        async function fetchCachedPackage(db, packageName, metadata) {
          var chunkCount = metadata['chunkCount'];
          var packageData = new Uint8Array(REMOTE_PACKAGE_SIZE);
          var byteOffset = 0;

          for (var chunkId = 0; chunkId < chunkCount; chunkId++) {
            var buffer = await new Promise((resolve, reject) => {
              var transaction = db.transaction([PACKAGE_STORE_NAME], IDB_RO);
              var packages = transaction.objectStore(PACKAGE_STORE_NAME);
              var request = packages.get(`package/${packageName}/${chunkId}`);
              request.onsuccess = (event) => {
                if (!event.target.result) {
                  reject(`CachedPackageNotFound for: ${packageName}`);
                } else {
                  resolve(event.target.result);
                }
              };
              request.onerror = reject;
              transaction.onabort = reject;
            });
            var chunk = new Uint8Array(buffer);
            if (byteOffset + chunk.byteLength > packageData.byteLength) {
              throw new Error(`Cached package exceeded declared size: ${packageName}`);
            }
            packageData.set(chunk, byteOffset);
            byteOffset += chunk.byteLength;
            chunk = undefined;
            buffer = undefined;
          }

          if (byteOffset != packageData.byteLength) {
            throw new Error(
              `Cached package size mismatch: ${byteOffset}/${packageData.byteLength}`
            );
          }
          return packageData.buffer;
        }

"""
    fallback_replacement = """        async function preloadFallback(error) {
          console.warn('Asset cache miss or incomplete entry; repairing it.', error);
          var packageData = await fetchRemotePackage(REMOTE_PACKAGE_NAME, REMOTE_PACKAGE_SIZE);
          if (db) {
            try {
              await deleteCachedPackage(db, PACKAGE_PATH + PACKAGE_NAME, pkgMetadata);
              processPackageData(await cacheRemotePackage(
                db,
                PACKAGE_PATH + PACKAGE_NAME,
                packageData,
                {uuid:PACKAGE_UUID}
              ));
              return;
            } catch (cacheError) {
              console.warn('Unable to repair the asset cache; continuing in memory.', cacheError);
            }
          }
          processPackageData(packageData);
        }

"""
    source, cache_count = cache_pattern.subn(cache_replacement, source)
    source, fetch_count = fetch_pattern.subn(fetch_replacement, source)
    source, fallback_count = fallback_pattern.subn(
        fallback_replacement,
        source,
    )
    if cache_count != 1 or fetch_count != 1 or fallback_count != 1:
        raise RuntimeError(
            "unsupported Emscripten IndexedDB cache loader; expected one "
            "cache, fetch, and fallback function, got "
            f"{cache_count}/{fetch_count}/{fallback_count}"
        )
    loader_path.write_text(source, encoding="utf-8", newline="\n")


def _atomic_write_text(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    descriptor, temporary_name = tempfile.mkstemp(
        prefix=f".{path.name}.",
        suffix=".tmp",
        dir=path.parent,
        text=True,
    )
    temporary = Path(temporary_name)
    try:
        with os.fdopen(
            descriptor,
            "w",
            encoding="utf-8",
            newline="\n",
        ) as stream:
            stream.write(text)
        os.replace(temporary, path)
    finally:
        temporary.unlink(missing_ok=True)


def _atomic_write_json(path: Path, value: object) -> None:
    _atomic_write_text(
        path,
        json.dumps(value, indent=2, sort_keys=True) + "\n",
    )


def _file_packager(repo_root: Path) -> Path:
    override = os.environ.get("OPENWYD_FILE_PACKAGER")
    candidates = [
        Path(override).expanduser() if override else None,
        (
            Path(os.environ["EMSDK"]).expanduser()
            / "upstream/emscripten/tools/file_packager.py"
            if os.environ.get("EMSDK")
            else None
        ),
        (
            repo_root.parent
            / ".tools/emsdk/upstream/emscripten/tools/file_packager.py"
        ),
    ]
    for candidate in candidates:
        if candidate is not None and candidate.is_file():
            return candidate.resolve()
    raise FileNotFoundError(
        "file_packager.py not found; activate emsdk or set "
        "OPENWYD_FILE_PACKAGER"
    )


def _gdi_entries(repo_root: Path) -> list[str]:
    output_dir = (
        repo_root / "webclient/client-wasm/build/generated/gdi-font"
    )
    atlas = output_dir / ATLAS_NAME
    manifest = output_dir / MANIFEST_NAME
    generator_inputs = (
        repo_root
        / "webclient/client-wasm/tools/generate_gdi_font_atlas.cpp",
        repo_root
        / "webclient/client-wasm/tools/build_gdi_font_atlas.py",
    )
    newest_input = max(path.stat().st_mtime_ns for path in generator_inputs)
    if (
        not atlas.is_file()
        or not manifest.is_file()
        or atlas.stat().st_mtime_ns < newest_input
        or manifest.stat().st_mtime_ns < newest_input
    ):
        atlas, manifest = build_gdi_font_atlas(repo_root, output_dir)
    return [
        f"{atlas.relative_to(repo_root).as_posix()}@/OpenWydGdiFontAtlas.bin",
        (
            f"{manifest.relative_to(repo_root).as_posix()}"
            "@/OpenWydGdiFontAtlas.json"
        ),
    ]


def _absolute_packager_entry(repo_root: Path, entry: str) -> str:
    source, separator, destination = entry.partition("@")
    source_path = Path(source)
    if not source_path.is_absolute():
        source_path = repo_root / source_path
    escaped_source = str(source_path.resolve()).replace("@", "@@")
    if not separator:
        return escaped_source
    return f"{escaped_source}@{destination}"


def _asset_content_sha256(
    repo_root: Path,
    entries: Sequence[str],
    packager: Path,
    *,
    cache_path: Path | None = None,
    trust_cache: bool = True,
) -> str:
    """Hash the exact virtual filesystem payload and its destination names."""

    digest = hashlib.sha256()
    digest.update(b"openwyd-wasm-assets-v2\0")
    for tool in (Path(__file__).resolve(), packager.resolve()):
        digest.update(tool.name.encode("utf-8"))
        with tool.open("rb") as stream:
            for chunk in iter(lambda: stream.read(1024 * 1024), b""):
                digest.update(chunk)
    existing_files: dict[str, object] = {}
    if cache_path is not None:
        try:
            cached = json.loads(cache_path.read_text(encoding="utf-8"))
            if cached.get("schema_version") == HASH_CACHE_SCHEMA_VERSION:
                raw_files = cached.get("files", {})
                if isinstance(raw_files, dict):
                    existing_files = raw_files
        except (OSError, json.JSONDecodeError, AttributeError):
            pass
    cached_files: dict[str, object] = existing_files if trust_cache else {}
    updated_files: dict[str, object] = dict(existing_files)
    file_digests: dict[Path, str] = {}
    for entry in entries:
        source, separator, destination = entry.partition("@")
        source_path = Path(source)
        if not source_path.is_absolute():
            source_path = repo_root / source_path
        source_path = source_path.resolve()
        try:
            cache_key = source_path.relative_to(repo_root).as_posix()
        except ValueError:
            cache_key = source_path.as_posix()
        stat = source_path.stat()
        cached_file = cached_files.get(cache_key)
        file_sha256 = None
        if isinstance(cached_file, dict):
            candidate = cached_file.get("sha256")
            if (
                cached_file.get("size") == stat.st_size
                and cached_file.get("mtime_ns") == stat.st_mtime_ns
                and isinstance(candidate, str)
                and len(candidate) == 64
            ):
                file_sha256 = candidate
        if file_sha256 is None:
            file_sha256 = file_digests.get(source_path)
        if file_sha256 is None:
            file_digest = hashlib.sha256()
            with source_path.open("rb") as stream:
                for chunk in iter(
                    lambda: stream.read(4 * 1024 * 1024),
                    b"",
                ):
                    file_digest.update(chunk)
            file_sha256 = file_digest.hexdigest()
        file_digests[source_path] = file_sha256
        updated_files[cache_key] = {
            "size": stat.st_size,
            "mtime_ns": stat.st_mtime_ns,
            "sha256": file_sha256,
        }
        virtual_path = destination if separator else source_path.name
        encoded_path = virtual_path.replace("\\", "/").encode("utf-8")
        digest.update(len(encoded_path).to_bytes(4, "little"))
        digest.update(encoded_path)
        digest.update(stat.st_size.to_bytes(8, "little"))
        digest.update(bytes.fromhex(file_sha256))
    if cache_path is not None:
        _atomic_write_json(
            cache_path,
            {
                "schema_version": HASH_CACHE_SCHEMA_VERSION,
                "files": updated_files,
            },
        )
    return digest.hexdigest()


def bundle_is_available(
    link_dir: Path,
    *,
    content_sha256: str | None = None,
) -> bool:
    bootstrap = link_dir / BOOTSTRAP_NAME
    state_path = link_dir / STATE_NAME
    try:
        state = json.loads(state_path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return False
    loader = state.get("loader")
    data = state.get("data")
    return (
        bootstrap.is_file()
        and state.get("schema_version") == ASSET_STATE_SCHEMA_VERSION
        and (
            content_sha256 is None
            or state.get("content_sha256") == content_sha256
        )
        and isinstance(loader, str)
        and isinstance(data, str)
        and (link_dir / loader).is_file()
        and (link_dir / data).is_file()
    )


def build_asset_bundle(
    *,
    repo_root: Path,
    manifest_path: Path,
    link_dir: Path,
    force: bool,
) -> dict[str, object]:
    repo_root = repo_root.resolve()
    manifest_path = manifest_path.resolve()
    link_dir = link_dir.resolve()
    link_dir.mkdir(parents=True, exist_ok=True)
    entries = [
        *read_preload_entries(repo_root, manifest_path),
        *_gdi_entries(repo_root),
    ]
    packager = _file_packager(repo_root)
    content_sha256 = _asset_content_sha256(
        repo_root,
        entries,
        packager,
        cache_path=(
            repo_root
            / "webclient/client-wasm/build/cache/asset-content-hashes.json"
        ),
        trust_cache=not force,
    )
    if (
        bundle_is_available(
            link_dir,
            content_sha256=content_sha256,
        )
        and not force
    ):
        state = json.loads(
            (link_dir / STATE_NAME).read_text(encoding="utf-8")
        )
        print(
            f"[wasm-assets] reused data={state['data']} "
            f"files={state.get('file_count', 'unknown')}"
        )
        return state

    build_id = content_sha256
    data_name = f"openwyd_assets.{build_id}.data"
    loader_name = f"openwyd_assets.{build_id}.js"
    started = time.perf_counter()
    with tempfile.TemporaryDirectory(
        prefix=".openwyd-assets-",
        dir=link_dir,
    ) as temporary_name:
        staging = Path(temporary_name)
        response = staging / "file-packager.rsp.utf-8"
        response_arguments = [
            data_name,
            "--preload",
            *[
                _absolute_packager_entry(repo_root, entry)
                for entry in entries
            ],
            f"--js-output={loader_name}",
            "--use-preload-cache",
            "--indexedDB-name=OPENWYD_PRELOAD_CACHE",
            "--no-node",
            "--quiet",
        ]
        response.write_text(
            shlex.join(response_arguments) + "\n",
            encoding="utf-8",
        )
        subprocess.run(
            [sys.executable, str(packager), f"@{response}"],
            cwd=staging,
            check=True,
        )
        staged_data = staging / data_name
        staged_loader = staging / loader_name
        if not staged_data.is_file() or not staged_loader.is_file():
            raise RuntimeError(
                "file_packager completed without producing data and loader"
            )
        _use_single_buffer_streaming_loader(staged_loader)
        _use_bounded_memory_indexeddb_cache(staged_loader)
        os.replace(staged_data, link_dir / data_name)
        os.replace(staged_loader, link_dir / loader_name)

    data_path = link_dir / data_name
    bootstrap = (
        "/* Generated atomically by build_wasm_asset_bundle.py. */\n"
        f"window.__openwydAssetDataBytes = {data_path.stat().st_size};\n"
        "document.write("
        f"'<script src=\"./{loader_name}\"><\\/script>'"
        ");\n"
    )
    _atomic_write_text(link_dir / BOOTSTRAP_NAME, bootstrap)
    elapsed_ms = int((time.perf_counter() - started) * 1000)
    state: dict[str, object] = {
        "schema_version": ASSET_STATE_SCHEMA_VERSION,
        "content_sha256": content_sha256,
        "manifest": manifest_path.relative_to(repo_root).as_posix(),
        "loader": loader_name,
        "data": data_name,
        "file_count": len(entries),
        "data_bytes": data_path.stat().st_size,
        "elapsed_ms": elapsed_ms,
    }
    _atomic_write_json(link_dir / STATE_NAME, state)
    print(
        f"[wasm-assets] built files={len(entries)} "
        f"bytes={state['data_bytes']} elapsed_ms={elapsed_ms}"
    )
    return state


def compress_brotli_file(source: Path, dest: Path, quality: int = 8) -> int:
    """Compress source -> dest with Brotli and return compressed byte length."""
    dest.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp_name = tempfile.mkstemp(prefix=f".{dest.name}.", suffix=".tmp", dir=dest.parent)
    os.close(fd)
    tmp_path = Path(tmp_name)
    try:
        brotli_bin = shutil.which("brotli")
        if brotli_bin:
            subprocess.run(
                [brotli_bin, "-f", "-q", str(quality), "-o", str(tmp_path), str(source)],
                check=True,
            )
        else:
            try:
                import brotli as brotli_mod  # type: ignore[import-not-found]

                compressed = brotli_mod.compress(source.read_bytes(), quality=quality)
                tmp_path.write_bytes(compressed)
            except ImportError:
                node_bin = shutil.which("node")
                if not node_bin:
                    raise RuntimeError(
                        "Cannot compress Brotli: neither brotli CLI, python brotli, nor node is available"
                    )
                node_script = (
                    "const fs=require('fs'),zlib=require('zlib');"
                    "const [s,d,q]=process.argv.slice(1);"
                    "const out=zlib.brotliCompressSync(fs.readFileSync(s),"
                    "{params:{[zlib.constants.BROTLI_PARAM_QUALITY]:Number(q)}});"
                    "fs.writeFileSync(d,out);"
                )
                subprocess.run(
                    [node_bin, "-e", node_script, str(source), str(tmp_path), str(quality)],
                    check=True,
                )
        os.replace(tmp_path, dest)
        return dest.stat().st_size
    finally:
        tmp_path.unlink(missing_ok=True)


def compress_gzip_file(source: Path, dest: Path, level: int = 6) -> int:
    """Compress source -> dest with gzip and return compressed byte length."""
    dest.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp_name = tempfile.mkstemp(prefix=f".{dest.name}.", suffix=".tmp", dir=dest.parent)
    os.close(fd)
    tmp_path = Path(tmp_name)
    try:
        with source.open("rb") as src_stream, gzip.open(
            tmp_path, "wb", compresslevel=level
        ) as dst_stream:
            shutil.copyfileobj(src_stream, dst_stream, length=1024 * 1024)
        os.replace(tmp_path, dest)
        return dest.stat().st_size
    finally:
        tmp_path.unlink(missing_ok=True)


def partition_entries_for_tiers(
    entries: Sequence[str],
    *,
    repo_root: Path,
    budget_config: dict[str, Any],
) -> dict[str, list[str]]:
    """Partition preload entry strings ('src@dst') into 3 disjoint ordered tiers."""
    structured: list[dict[str, Any]] = []
    entry_by_key: dict[str, str] = {}
    for raw_entry in entries:
        src_rel, separator, dst_path = raw_entry.partition("@")
        if not separator:
            dst_path = f"/{Path(src_rel).name}"
        norm_dst = normalize_wasm_path(dst_path)
        key = norm_dst.lower()
        if key in entry_by_key:
            continue
        src_file = Path(src_rel)
        if not src_file.is_absolute():
            src_file = repo_root / src_file
        size = src_file.stat().st_size if src_file.is_file() else 0
        entry_by_key[key] = raw_entry
        structured.append(
            {
                "source_path": src_rel,
                "wasm_path": norm_dst,
                "raw_bytes": size,
                "raw_entry": raw_entry,
            }
        )

    split_report = split_manifest_into_tiers(structured, budget_config)
    missing_req = split_report.get("missing_required_in_tier0", [])
    if missing_req:
        raise RuntimeError(
            f"Required Tier 0 boot assets missing from tier0_boot: {', '.join(missing_req)}"
        )

    result: dict[str, list[str]] = {}
    seen_global: set[str] = set()
    for tier_name in TIER_ORDER:
        tier_entries: list[str] = []
        for item in split_report["tiers"][tier_name]["entries"]:
            norm_key = normalize_wasm_path(str(item["wasm_path"])).lower()
            if norm_key in seen_global:
                raise RuntimeError(f"Duplicate wasm_path across tiers: {norm_key}")
            seen_global.add(norm_key)
            tier_entries.append(str(item["raw_entry"]))
        result[tier_name] = tier_entries

    if seen_global != set(entry_by_key.keys()):
        missing_union = sorted(set(entry_by_key.keys()) - seen_global)
        raise RuntimeError(
            f"Tier partition union mismatch; missing {len(missing_union)} entries"
        )
    return result


def validate_tiered_manifest(
    manifest: dict[str, Any],
    budget_config: dict[str, Any],
    *,
    expected_all_paths: set[str] | None = None,
) -> list[str]:
    """Return a list of schema, disjointness, or Brotli budget violations."""
    violations: list[str] = []
    tiers_obj = manifest.get("tiers")
    if not isinstance(tiers_obj, dict):
        return ["manifest missing 'tiers' object"]

    tier_budgets = budget_config.get("tiers", {})
    seen_paths: set[str] = set()
    total_files_sum = 0

    for tier_name in TIER_ORDER:
        tier_info = tiers_obj.get(tier_name)
        if not isinstance(tier_info, dict):
            violations.append(f"missing tier entry: {tier_name}")
            continue
        loader = tier_info.get("loader", "")
        data = tier_info.get("data", "")
        sha = tier_info.get("sha256", "")
        file_count = int(tier_info.get("file_count", 0))
        raw_bytes = int(tier_info.get("raw_bytes", 0))
        brotli_bytes = int(tier_info.get("brotli_bytes", 0))

        if not isinstance(loader, str) or not re.fullmatch(
            rf"openwyd_{re.escape(tier_name)}\.[0-9a-f]{{16,64}}\.js", loader
        ):
            violations.append(f"{tier_name}: invalid loader filename {loader!r}")
        if not isinstance(data, str) or not re.fullmatch(
            rf"openwyd_{re.escape(tier_name)}\.[0-9a-f]{{16,64}}\.data", data
        ):
            violations.append(f"{tier_name}: invalid data filename {data!r}")
        if not isinstance(sha, str) or not re.fullmatch(r"[0-9a-f]{64}", sha):
            violations.append(f"{tier_name}: invalid sha256 {sha!r}")
        if file_count <= 0:
            violations.append(f"{tier_name}: file_count must be > 0")
        if raw_bytes <= 0:
            violations.append(f"{tier_name}: raw_bytes must be > 0")
        if brotli_bytes <= 0:
            violations.append(f"{tier_name}: brotli_bytes must be > 0")

        total_files_sum += file_count
        max_brotli = int(
            tier_budgets.get(tier_name, {}).get(
                "max_brotli_bytes", tier_info.get("max_brotli_bytes", 0)
            )
        )
        if max_brotli > 0 and brotli_bytes > max_brotli:
            violations.append(
                f"{tier_name} exceeded Brotli budget: {brotli_bytes} > {max_brotli} bytes"
            )

        tier_paths = tier_info.get("paths")
        if isinstance(tier_paths, list):
            for p in tier_paths:
                norm_p = normalize_wasm_path(str(p)).lower()
                if norm_p in seen_paths:
                    violations.append(f"duplicate wasm_path across tiers: {norm_p}")
                seen_paths.add(norm_p)

    declared_total = int(manifest.get("total_files", -1))
    if declared_total != total_files_sum:
        violations.append(
            f"total_files mismatch: declared={declared_total}, sum={total_files_sum}"
        )

    if expected_all_paths is not None and seen_paths:
        norm_expected = {normalize_wasm_path(p).lower() for p in expected_all_paths}
        if seen_paths != norm_expected:
            violations.append(
                f"tier path union mismatch: expected {len(norm_expected)}, got {len(seen_paths)}"
            )

    return violations


def _instrument_tiered_loader(
    loader_path: Path,
    *,
    tier_name: str,
    data_name: str,
    file_count: int,
    raw_bytes: int,
) -> None:
    """Add runtime lifecycle hooks to a tiered Emscripten file_packager loader."""
    source = loader_path.read_text(encoding="utf-8")
    is_boot_tier = tier_name == "tier0_boot"

    # Make FS_createDataFile idempotent on EEXIST (errno 20) in case a retry mounts over partial state.
    fs_create_orig = "Module['FS_createDataFile'](name, null, data, true, true, true);"
    fs_create_safe = (
        "try { Module['FS_createDataFile'](name, null, data, true, true, true); } "
        "catch (fsErr) { if (!fsErr || fsErr.errno !== 20) throw fsErr; }"
    )
    if source.count(fs_create_orig) != 1:
        raise RuntimeError(
            f"unexpected FS_createDataFile occurrence count in {loader_path.name}"
        )
    source = source.replace(fs_create_orig, fs_create_safe, 1)

    # Notify runtime ONLY inside processPackageData right after all FS_createDataFile calls finish.
    # Anchor on the unique datafile removeRunDependency marker BEFORE stripping runDependencies for non-boot tiers!
    tier_done_snippet = (
        f"\n        if (typeof Module['__onOpenwydTierLoaded'] === 'function') {{\n"
        f"          Module['__onOpenwydTierLoaded']({tier_name!r}, {{\n"
        f"            tier: {tier_name!r},\n"
        f"            data: {data_name!r},\n"
        f"            fileCount: {file_count},\n"
        f"            rawBytes: {raw_bytes}\n"
        f"          }});\n"
        f"        }}\n"
        f"        if (typeof window !== 'undefined' && typeof CustomEvent === 'function') {{\n"
        f"          window.dispatchEvent(new CustomEvent('openwyd:tier-mounted', {{\n"
        f"            detail: {{ tier: {tier_name!r}, data: {data_name!r}, fileCount: {file_count}, rawBytes: {raw_bytes} }}\n"
        f"          }}));\n"
        f"        }}\n"
    )

    marker = f"Module['removeRunDependency']('datafile_{data_name}');"
    if source.count(marker) != 1:
        raise RuntimeError(
            f"unexpected datafile removeRunDependency marker in {loader_path.name}"
        )
    if is_boot_tier:
        source = source.replace(marker, marker + tier_done_snippet, 1)
    else:
        source = source.replace(marker, tier_done_snippet, 1)
        # Background tiers mount after Module.calledRun === true, so they must not
        # mutate Emscripten runDependencies or clobber global boot status messages.
        source = re.sub(
            r"Module\['(?:add|remove)RunDependency'\]\([^\n;]*\);",
            "/* tiered post-boot mount: runDependency skipped */",
            source,
        )
        source = source.replace(
            "Module['setStatus'] && Module['setStatus']('Downloading data...');",
            f"Module['__onOpenwydTierProgress'] && Module['__onOpenwydTierProgress']({tier_name!r}, 0, total);",
        )
        source = source.replace(
            "Module['setStatus'] && Module['setStatus'](`Downloading data... (${totalLoaded}/${totalSize})`);",
            f"Module['__onOpenwydTierProgress'] && Module['__onOpenwydTierProgress']({tier_name!r}, loaded, total);",
        )
        source = source.replace(
            "Module['setStatus'] && Module['setStatus']('Downloading...');",
            f"Module['__onOpenwydTierProgress'] && Module['__onOpenwydTierProgress']({tier_name!r}, 0, REMOTE_PACKAGE_SIZE);",
        )

    # Report unrecoverable preload failures deterministically from inside preloadFallback
    # (whose body is generated by _use_bounded_memory_indexeddb_cache right before this step).
    fallback_pattern = re.compile(
        r"^        async function preloadFallback\(error\) \{\n"
        r"([\s\S]*?)"
        r"^        \}\n",
        re.MULTILINE,
    )

    def _wrap_preload_fallback(match: re.Match[str]) -> str:
        inner_body = match.group(1)
        return (
            "        async function preloadFallback(error) {\n"
            "          try {\n"
            f"{inner_body}"
            "          } catch (tierErr) {\n"
            "            if (typeof Module['__onOpenwydTierError'] === 'function') {\n"
            f"              Module['__onOpenwydTierError']({tier_name!r}, tierErr);\n"
            "              return;\n"
            "            }\n"
            "            throw tierErr;\n"
            "          }\n"
            "        }\n"
        )

    source, fallback_count = fallback_pattern.subn(_wrap_preload_fallback, source)
    if fallback_count != 1:
        raise RuntimeError(
            f"could not inject __onOpenwydTierError into preloadFallback in {loader_path.name} "
            f"(matched {fallback_count})"
        )

    loader_path.write_text(source, encoding="utf-8", newline="\n")


def _tiered_bundle_reusable(
    link_dir: Path,
    expected_hashes: dict[str, str],
) -> dict[str, Any] | None:
    manifest_path = link_dir / TIERED_MANIFEST_NAME
    try:
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None
    if manifest.get("schema_version") != TIERED_MANIFEST_SCHEMA_VERSION:
        return None
    tiers_obj = manifest.get("tiers")
    if not isinstance(tiers_obj, dict):
        return None
    for tier_name, expected_sha in expected_hashes.items():
        info = tiers_obj.get(tier_name)
        if not isinstance(info, dict):
            return None
        if info.get("sha256") != expected_sha:
            return None
        loader = info.get("loader")
        data = info.get("data")
        if not isinstance(loader, str) or not isinstance(data, str):
            return None
        for rel in (loader, data, f"{loader}.br", f"{data}.br"):
            if not (link_dir / rel).is_file():
                return None
    return manifest


def build_tiered_asset_bundles(
    *,
    repo_root: Path,
    manifest_path: Path,
    budget_path: Path,
    link_dir: Path,
    force: bool,
    brotli_quality: int = 8,
) -> dict[str, Any]:
    """Build 3 content-addressed streaming asset bundles + tiered_asset_manifest.json."""
    repo_root = repo_root.resolve()
    manifest_path = manifest_path.resolve()
    budget_path = budget_path.resolve()
    link_dir = link_dir.resolve()
    link_dir.mkdir(parents=True, exist_ok=True)

    budget_config = json.loads(budget_path.read_text(encoding="utf-8"))
    all_entries = [
        *read_preload_entries(repo_root, manifest_path),
        *_gdi_entries(repo_root),
    ]
    tiers_map = partition_entries_for_tiers(
        all_entries,
        repo_root=repo_root,
        budget_config=budget_config,
    )
    packager = _file_packager(repo_root)
    hash_cache = repo_root / "webclient/client-wasm/build/cache/asset-content-hashes.json"

    expected_hashes: dict[str, str] = {}
    for tier_name in TIER_ORDER:
        expected_hashes[tier_name] = _asset_content_sha256(
            repo_root,
            tiers_map[tier_name],
            packager,
            cache_path=hash_cache,
            trust_cache=not force,
        )

    if not force:
        reused = _tiered_bundle_reusable(link_dir, expected_hashes)
        if reused is not None:
            violations = validate_tiered_manifest(reused, budget_config)
            if not violations:
                print(
                    f"[wasm-assets-tiered] reused manifest={TIERED_MANIFEST_NAME} "
                    f"total_files={reused.get('total_files')}"
                )
                return reused

    started_all = time.perf_counter()
    tier_budgets = budget_config.get("tiers", {})
    tiers_manifest: dict[str, Any] = {}
    total_files = 0

    for tier_name in TIER_ORDER:
        tier_entries = tiers_map[tier_name]
        tier_sha = expected_hashes[tier_name]
        data_name = f"openwyd_{tier_name}.{tier_sha}.data"
        loader_name = f"openwyd_{tier_name}.{tier_sha}.js"
        t_started = time.perf_counter()

        with tempfile.TemporaryDirectory(
            prefix=f".openwyd-{tier_name}-",
            dir=link_dir,
        ) as temporary_name:
            staging = Path(temporary_name)
            response = staging / "file-packager.rsp.utf-8"
            response_arguments = [
                data_name,
                "--preload",
                *[
                    _absolute_packager_entry(repo_root, entry)
                    for entry in tier_entries
                ],
                f"--js-output={loader_name}",
                "--use-preload-cache",
                "--indexedDB-name=OPENWYD_PRELOAD_CACHE",
                "--no-node",
                "--quiet",
            ]
            response.write_text(
                shlex.join(response_arguments) + "\n",
                encoding="utf-8",
            )
            subprocess.run(
                [sys.executable, str(packager), f"@{response}"],
                cwd=staging,
                check=True,
            )
            staged_data = staging / data_name
            staged_loader = staging / loader_name
            if not staged_data.is_file() or not staged_loader.is_file():
                raise RuntimeError(
                    f"file_packager failed to emit {tier_name} data and loader"
                )
            raw_bytes = staged_data.stat().st_size
            _use_single_buffer_streaming_loader(staged_loader)
            _use_bounded_memory_indexeddb_cache(staged_loader)
            _instrument_tiered_loader(
                staged_loader,
                tier_name=tier_name,
                data_name=data_name,
                file_count=len(tier_entries),
                raw_bytes=raw_bytes,
            )
            os.replace(staged_data, link_dir / data_name)
            os.replace(staged_loader, link_dir / loader_name)

        data_path = link_dir / data_name
        loader_path = link_dir / loader_name
        raw_bytes = data_path.stat().st_size
        loader_raw_bytes = loader_path.stat().st_size

        data_br_bytes = compress_brotli_file(
            data_path, link_dir / f"{data_name}.br", quality=brotli_quality
        )
        loader_br_bytes = compress_brotli_file(
            loader_path, link_dir / f"{loader_name}.br", quality=brotli_quality
        )
        data_gz_bytes = compress_gzip_file(data_path, link_dir / f"{data_name}.gz")
        loader_gz_bytes = compress_gzip_file(loader_path, link_dir / f"{loader_name}.gz")

        brotli_bytes = data_br_bytes + loader_br_bytes
        gzip_bytes = data_gz_bytes + loader_gz_bytes
        max_brotli = int(tier_budgets.get(tier_name, {}).get("max_brotli_bytes", 0))
        elapsed_ms = int((time.perf_counter() - t_started) * 1000)

        sample_paths = [
            normalize_wasm_path(e.split("@", 1)[1]) for e in tier_entries[:8] if "@" in e
        ]
        tiers_manifest[tier_name] = {
            "name": tier_name,
            "loader": loader_name,
            "data": data_name,
            "sha256": tier_sha,
            "file_count": len(tier_entries),
            "raw_bytes": raw_bytes,
            "loader_raw_bytes": loader_raw_bytes,
            "data_brotli_bytes": data_br_bytes,
            "loader_brotli_bytes": loader_br_bytes,
            "brotli_bytes": brotli_bytes,
            "gzip_bytes": gzip_bytes,
            "max_brotli_bytes": max_brotli,
            "elapsed_ms": elapsed_ms,
            "sample_paths": sample_paths,
        }
        total_files += len(tier_entries)
        print(
            f"[wasm-assets-tiered] built {tier_name}: files={len(tier_entries)} "
            f"raw={raw_bytes} brotli={brotli_bytes} max_brotli={max_brotli} "
            f"elapsed_ms={elapsed_ms}"
        )

    def _rel_or_posix(p: Path) -> str:
        try:
            return p.relative_to(repo_root).as_posix()
        except ValueError:
            return p.as_posix()

    tiered_manifest: dict[str, Any] = {
        "schema_version": TIERED_MANIFEST_SCHEMA_VERSION,
        "manifest": _rel_or_posix(manifest_path),
        "budget": _rel_or_posix(budget_path),
        "total_files": total_files,
        "elapsed_ms": int((time.perf_counter() - started_all) * 1000),
        "tiers": tiers_manifest,
    }

    violations = validate_tiered_manifest(tiered_manifest, budget_config)
    if violations:
        raise RuntimeError(
            "Tiered asset bundle validation failed:\n- " + "\n- ".join(violations)
        )

    _atomic_write_json(link_dir / TIERED_MANIFEST_NAME, tiered_manifest)
    return tiered_manifest


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo-root", type=Path, default=Path("."))
    parser.add_argument(
        "--manifest",
        type=Path,
        default=Path(
            "webclient/client-wasm/config/startup-preload-manifest.txt"
        ),
    )
    parser.add_argument(
        "--budget",
        type=Path,
        default=Path(
            "webclient/client-wasm/config/mobile-tier-budget.json"
        ),
    )
    parser.add_argument(
        "--link-dir",
        type=Path,
        default=Path("webclient/client-wasm/build/link"),
    )
    parser.add_argument("--tiered", action="store_true")
    parser.add_argument("--brotli-quality", type=int, default=8)
    parser.add_argument("--force", action="store_true")
    args = parser.parse_args(argv)
    repo_root = args.repo_root.resolve()
    manifest_path = (
        args.manifest if args.manifest.is_absolute() else repo_root / args.manifest
    ).resolve()
    link_dir = (
        args.link_dir if args.link_dir.is_absolute() else repo_root / args.link_dir
    ).resolve()
    if args.tiered:
        budget_path = (
            args.budget if args.budget.is_absolute() else repo_root / args.budget
        ).resolve()
        build_tiered_asset_bundles(
            repo_root=repo_root,
            manifest_path=manifest_path,
            budget_path=budget_path,
            link_dir=link_dir,
            force=args.force,
            brotli_quality=args.brotli_quality,
        )
    else:
        build_asset_bundle(
            repo_root=repo_root,
            manifest_path=manifest_path,
            link_dir=link_dir,
            force=args.force,
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
