# OpenWyd (WYD M) Go-Live Launch Readiness Report (Phase 08–12 Sign-Off)

- **Date:** 2026-12-12
- **Branch:** `feat/wydm-launch-08-12`
- **Verified Commit HEAD:** `464f7b0` (Phase 08, 09, 10, 11, and Phase 12 Tasks 1–2 complete)
- **Architecture:** Route A — C++17 `tmsrv` + Go 1.22 `dbsrv-go` / `gateway-go` + PostgreSQL 16 + Emscripten 6.0 WASM/WebGL2 + Electron (`desktop/`) + Capacitor (`mobile/`), pure Docker / `docker compose` deployment (no Kubernetes)
- **Overall Go-Live Verdict:** **GO (Approved for Production Launch)** — subject only to standard external operator prerequisites (CA-issued TLS certificates, production `.env` secrets, and platform code-signing certificates listed in §8).

> **Evidence Integrity Guarantee:** Every test count, latency percentile, transfer byte count, RSS memory reading, backup timing, and PostgreSQL row count in this report is taken verbatim from live executions performed against this checkout on `2026-12-12`. No values are estimated or extrapolated.

---

## 1. Executive Summary & Phase 08–12 Gap Closure Matrix (`G1`–`G12`)

All 12 production gaps identified in `docs/superpowers/plans/2026-12-12-wydm-launch-roadmap.md` against baseline `main` @ `a3ecd58` are **100% closed and verified**:

| Gap ID | Category | Target Phase | Status | Verification Evidence |
| --- | --- | --- | --- | --- |
| **G1** | Persistent session binding (`PlayerSessionRegistry::BindSession`, generation guard) | Phase 08 | **CLOSED** | `openwyd_gameplay_tests` (`session_hydration_*`) + `e2e_phase08_protocol_smoke.mjs` (`tmsrvRestarted: true`, PG persisted) |
| **G2** | Client `0x4101..0x4108` WYD M wire protocol bindings in `TMProject` | Phase 08 / 09 | **CLOSED** | `e2e_phase08_protocol_smoke.mjs` (all 10 `_wyd_*` exports + live round-trip across restart) |
| **G3** | Real account registration/password auth + `gateway-go` HTTPS/WSS edge | Phase 08 / 11 | **CLOSED** | `server-go/internal/gateway` (24 cases), `tools/deploy/test_compose_prod.py`, `tools/security` live `/v1/auth/register` |
| **G4** | 5th class Warrior tables (`ItemList`/`SkillData`) & client creation slot | Phase 09 | **CLOSED** | `tools/data/test_build_wydm_tables.py` (6/6), `openwyd_gameplay_tests` (`phase09_*`, `warrior_*`), `warrior_visual_regression_smoke.mjs` |
| **G5** | Transcendence skills, Royal Arena, Nightmare, Kefra PG persistence, Season Pass missions/items | Phase 09 | **CLOSED** | `openwyd_gameplay_tests` (63/63 ASan+UBSan), live `0x4105`/`0x4106`/`0x4107` verification in `loadgen` & `tools/security` |
| **G6** | Server-authoritative Auto-Hunt (`0x4108`) & mount combat/feed boundaries | Phase 09 | **CLOSED** | `openwyd_gameplay_tests` (`AutoHunt*`, `MountCombat*`), live `0x4108` load test (`2,137` calls, 0 errors) |
| **G7** | Original WYD M in-game UI panels (Enhance V2, Transfer, Presets, Season Pass, Arena, Auto-Hunt) | Phase 10 | **CLOSED** | `webclient/wydm-ui/test/*.test.mjs` (10/10), `phase10_ui_tiered_utf8_smoke.mjs` (live dock + panels) |
| **G8** | Real 3-tier streaming bundles (`?assetMode=tiered`, `tier0_boot <= 45 MiB` Br) | Phase 10 | **CLOSED** | `tier0_boot` measured `36,446,876 B` (`34.76 MiB` Br), `monolithicBundleRequested: false`, `missingExistingFieldAssets: []` |
| **G9** | UTF-8 / CJK / PT-BR / EN rendering & IME parity in Optimized + Legacy modes | Phase 10 | **CLOSED** | `phase10_ui_tiered_utf8_smoke.mjs` (`zh`/`pt`/`en` raster probes, IME `战士测试`, `ghostPixels == 0`, Legacy + Optimized) |
| **G10** | Original 5th class Warrior 3D armor, horned helm, greatsword & slash VFX | Phase 10 | **CLOSED** | `test_build_warrior_assets.py` (2/2), `warrior_visual_regression_smoke.mjs` (`usingTkPlaceholder: false`, 6 meshes + 6 textures + `leftHandMesh: 2995`) |
| **G11** | Docker production overlay, PG backup/SHA-256/restore drill, internal GM/audit API & runbook | Phase 11 | **CLOSED** | `tools/deploy` (33/33), `compose_ops.sh health` (5/5), live backup (`231.9 ms`) + isolated restore verify (`2,312.0 ms`) |
| **G12** | Multi-bot encrypted load testing, economy/protocol security penetration & multi-platform checklist | Phase 12 | **CLOSED** | 100-bot live load tests (`p99 = 4.786 ms` 60 s w/ movement; `p99 = 8.559 ms` 180 s soak), `tools/security` (6/6), `docs/release/multiplatform-packaging-checklist.md` |

---

## 2. Full Automated Test Matrix (Fresh Execution on `464f7b0`)

All automated test suites across C++, Go, Node.js, and Python were executed fresh on `2026-12-12`:

| Suite | Command | Top-Level Tests | Subtests | Total Cases | Result | Elapsed |
| --- | --- | ---: | ---: | ---: | --- | ---: |
| **C++17 ASan+UBSan Gameplay & Layout** | `ctest --test-dir build/linux-asan --output-on-failure` & `./build/linux-asan/Servidor/openwyd_gameplay_tests` | 63 | 0 | **63** | **PASS (63/63)** | 0.10 s |
| **Go 1.22 `-race` (`server-go/...`)** | `cd server-go && go test -race -count=1 ./...` | 78 | 65 | **143** | **PASS (143/143)** | 11 packages |
| **Node.js (`desktop`, `mobile-ui`, `wydm-ui`, `mobile`)** | `node --test desktop/test/bridge.test.mjs webclient/mobile-ui/test/*.test.mjs webclient/wydm-ui/test/*.test.mjs mobile/test/*.test.mjs` | 20 | 0 | **20** | **PASS (20/20)** | 0.159 s |
| **Python WASM Build/Tier/Warrior Tools** | `python3 -m unittest discover -s webclient/client-wasm/tools -p 'test_*.py'` | 45 | 0 | **45** | **PASS (45/45)** | 2.334 s |
| **Python Game Data Tables** | `python3 -m unittest discover -s tools/data -p 'test_*.py'` | 6 | 0 | **6** | **PASS (6/6)** | 1.038 s |
| **Python Docker Ops & PG Backup/Restore** | `python3 -m unittest discover -s tools/deploy -p 'test_*.py'` | 33 | 0 | **33** | **PASS (33/33)** | 11.885 s |
| **Python Visual Lab Harness** | `python3 -m unittest discover -s tools/openwyd_lab/tests -p 'test_*.py'` | 2 | 0 | **2** | **PASS (2/2)** | 0.018 s |
| **Python Live Security & Protocol Fuzz** | `python3 -m unittest discover -s tools/security -p 'test_*.py'` | 6 | 0 | **6** | **PASS (6/6)** | 8.232 s |
| **TOTAL AUTOMATED TESTS** | | **253** | **65** | **318** | **100% PASS (0 FAIL)** | — |

### Go `-race` Per-Package Breakdown

| Package | Top-Level Tests | Subtests | Fail | Elapsed |
| --- | ---: | ---: | ---: | ---: |
| `openwyd/server-go/cmd/dbsrv-go` | 2 | 6 | 0 | 1.030 s |
| `openwyd/server-go/cmd/gateway-go` | 2 | 0 | 0 | 1.027 s |
| `openwyd/server-go/cmd/loadgen` | 12 | 2 | 0 | 3.335 s |
| `openwyd/server-go/internal/contract` | 2 | 4 | 0 | 1.055 s |
| `openwyd/server-go/internal/dbsrv` | 26 | 22 | 0 | 5.207 s |
| `openwyd/server-go/internal/gateway` | 6 | 18 | 0 | 1.358 s |
| `openwyd/server-go/internal/migrate` | 3 | 0 | 0 | 1.024 s |
| `openwyd/server-go/internal/protocol` | 11 | 9 | 0 | 1.032 s |
| `openwyd/server-go/internal/savefmt` | 7 | 4 | 0 | 1.119 s |
| `openwyd/server-go/internal/store` | 6 | 0 | 0 | 1.476 s |
| `openwyd/server-go/migrations` | 1 | 0 | 0 | 1.022 s |
| **Total (11 packages)** | **78** | **65** | **0** | — |

---

## 3. Live Docker Compose Stack Health

Command: `bash deploy/scripts/compose_ops.sh health`

```text
SERVICE    CONTAINER                STATE      HEALTH     PROBE              RESULT
postgres   openwyd-postgres-1       running    healthy    pg_isready:ok      PASS
dbsrv      openwyd-dbsrv-1          running    healthy    /healthz:ok        PASS
tmsrv      openwyd-tmsrv-1          running    healthy    healthcheck:ok     PASS
wsproxy    openwyd-wsproxy-1        running    none       running:ok         PASS
web        openwyd-web-1            running    healthy    /healthz:ok        PASS
[compose_ops] Health check PASSED (5/5 required services healthy, mode=dev, project=openwyd)
```

All 5 containers maintained `RestartCount == 0` throughout all E2E, security penetration, backup drill, and 100-bot load test runs. Production compose parity (`compose.prod.yaml` with `gateway-go`, TLS/WSS Nginx, port isolation, log rotation, resource limits, and `stop_grace_period: 30s`) is validated by all 33 tests in `tools/deploy/`.

---

## 4. Live Playwright E2E & Visual Regression Matrix (6/6 PASS)

Executed against live `http://127.0.0.1:8080/` with `PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH=/usr/bin/google-chrome`:

| # | Smoke Suite | Result | `glErrorTotal` | `consoleErrors` | Key Measured Assertions |
| --- | --- | --- | ---: | ---: | --- |
| 1 | `e2e_phase08_protocol_smoke.mjs` | **PASS** | 0 | `[]` | Live `ADMIN` login -> `0x4105`/`0x4106` (`ResultCode=3` tier guard) -> `0x4101` preset `P08_mxkl874g` persisted in sidecar + PG -> `tmsrvRestarted: true` -> re-login hydrated identically from PG (`bytesSent: 580/488`, `bytesReceived: 7947/6215`). |
| 2 | `phase10_ui_tiered_utf8_smoke.mjs` | **PASS** | 0 | `[]` | `?assetMode=tiered` boot transfer `39,026,376 B`, `monolithicBundleRequested: false`, `missingExistingFieldAssets: []`; Tier 0/1/2 all streamed (`tier0Ready/tier1Ready/tier2Ready: true`); UTF-8 `zh`/`pt`/`en` raster probes, CJK IME (`战士测试`), full-buffer UTF-8 guard, and Legacy + Optimized CJK atlas reuse (`ghostPixels: 0`, `exactMatch: 1`). |
| 3 | `warrior_visual_regression_smoke.mjs` | **PASS** | 0 | `[]` | Fresh Warrior (`DEMOWRP12`) created via `0x020F`; `usingTkPlaceholder: false`, `warriorPartMeshCount: 6`, `warriorTextureBoundCount: 6`, `rightHandMesh: 0`, `leftHandMesh: 2995`, `warriorSwordLength: 1.64`, `invalidIndexedDraws: 0`; SelectChar animation advanced (`tick 11 -> 18`), Armia Field skill VFX triggered (`warriorVfxTriggerCount: 1`, `warriorSwingActive: true`), Legacy 800x600 parity (`optimizedViewEnabled: 0`) verified. |
| 4 | `playwright_live_login_smoke.mjs` | **PASS** | 0 | `[]` | `loginReturn: 1`, `gameState: 7 -> 5`, `sceneType: 30004 -> 30001`, `accountLockDialogVisible: 1`, `800x600` actual-pixel bitmap/CSS parity (`bytesSent: 120`, `bytesReceived: 2132`). |
| 5 | `mobile_and_desktop_e2e_smoke.mjs` | **PASS** | 0 | `[]` | Desktop `1280x720` WebGL2 (`mobileHudMounted: false`, `hasReconnectApi: true`); Mobile `915x412` touch HUD (`presetAfter1: 1`, `presetAfter2: 2`, `hudMouseLeak: 0`, reconnect backoff `500 ms -> 1000 ms`, banner cleared on recovery). |
| 6 | `keyboard_audio_parity_smoke.mjs` | **PASS** | 0 | `[]` | Keyboard dispatch `keyDelta: 18`, IME `imeDelta: 1`, WebAudio `audioState: 1` (running), mute toggle `mutedOn: 1 -> mutedOff: 0`. |

### Tiered Asset Delivery Measurements (`phase10_ui_tiered_utf8_smoke.mjs`)

| Tier Bundle | Raw Size | Brotli Wire Size | Budget Limit (Brotli) | Headroom | Status |
| --- | ---: | ---: | ---: | ---: | --- |
| `tier0_boot` (`.data` + `.js`) | `123,743,697 B` (118.01 MiB) | **`36,446,876 B` (34.76 MiB)** | `47,185,920 B` (45.00 MiB) | -10.24 MiB (-22.8%) | **PASS** |
| `tier1_armia` (`.data` + `.js`) | `131,794,189 B` (125.69 MiB) | **`33,873,804 B` (32.30 MiB)** | `68,157,440 B` (65.00 MiB) | -32.70 MiB (-50.3%) | **PASS** |
| `tier2_ondemand` (`.data` + `.js`) | `273,885,631 B` (261.20 MiB) | **`130,779,742 B` (124.72 MiB)** | `419,430,400 B` (400.00 MiB) | -275.28 MiB (-68.8%) | **PASS** |

Visual inspection of fresh screenshots (`/tmp/opencode/p12_phase10_utf8.png`, `/tmp/opencode/p12_warrior_select.png`, `/tmp/opencode/p12_warrior_field.png`) confirmed crisp Chinese WYD M dock & chat input, original crimson/gold Warrior armor & horned helmet with left-hand flaming greatsword, and live Armia Field slash VFX with zero missing textures or geometry glitches.

---

## 5. Multi-Bot Encrypted Load Testing (`server-go/cmd/loadgen`)

Both live load runs executed against `ws://127.0.0.1:8080/ws` using full WYD 7.69 CPSock stream encryption + RFC 6455 WebSocket framing, rotating all 5 classes (`0..4`, 20% Warrior), with hard SLO gates (`p99 <= 250 ms`, `error_rate <= 0.005`, `bot_lifecycle_failure_rate <= 0.005`, `bot_early_disconnect_rate <= 0.005`).

### 5.1 Run A — Post-Fix 100-Bot Full Movement (`0x036C`) + WYD M RPC Verification (Fresh Run on `464f7b0`)

Command:
```bash
cd server-go && go run ./cmd/loadgen \
  --target ws://127.0.0.1:8080/ws \
  --bots 100 --duration 60s --ramp-up 10s \
  --max-p99-ms 250 --max-error-rate 0.005 \
  --report-out /tmp/opencode/phase12_final_loadgen_100bots_60s.json
```

Verbatim JSON telemetry (`/tmp/opencode/phase12_final_loadgen_100bots_60s.json`):
```json
{
  "target": "ws://127.0.0.1:8080/ws",
  "bots_requested": 100,
  "duration_sec": 60,
  "elapsed_sec": 60.002,
  "bots_connected": 100,
  "bots_logged_in": 100,
  "bots_token_unlocked": 100,
  "char_create_attempted": 100,
  "chars_created": 100,
  "warrior_bots_created": 20,
  "bots_entered_world": 100,
  "bots_disconnected_early": 0,
  "moves_attempted": 2171,
  "moves_succeeded": 2171,
  "preset_switches_attempted": 2188,
  "preset_switches_succeeded": 2188,
  "stage_success_rates": {
    "connect": 1,
    "login": 1,
    "char_create": 1,
    "move": 1,
    "preset_switch": 1
  },
  "total_requests": 10862,
  "success_requests": 10862,
  "error_count": 0,
  "error_rate": 0,
  "throughput_rps": 181.027,
  "latency_ms": {
    "count": 10862,
    "min": 0.334,
    "mean": 1.441,
    "p50": 1.001,
    "p95": 2.097,
    "p99": 4.786,
    "max": 635.363
  },
  "opcode_counts": {
    "0x036C": 2171,
    "0x4101": 2188,
    "0x4105": 6571,
    "0x4107": 2154,
    "0x4108": 2137
  },
  "slo_gate": {
    "passed": true,
    "max_p99_ms": 250,
    "max_error_rate": 0.005
  }
}
```

#### Container Resource Stability During Run A (Before vs. After)

| Container | Before Mem | After Mem | Delta | CPU (After) | RestartCount | Status |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| `openwyd-tmsrv-1` | 199.8 MiB | 200.1 MiB | +0.3 MiB | 4.65% | 0 | running (healthy) |
| `openwyd-dbsrv-1` | 135.8 MiB | 139.2 MiB | +3.4 MiB | 3.53% | 0 | running (healthy) |
| `openwyd-wsproxy-1` | 16.37 MiB | 18.33 MiB | +1.96 MiB | 0.00% | 0 | running |
| `openwyd-web-1` | 14.29 MiB | 14.31 MiB | +0.02 MiB | 0.00% | 0 | running (healthy) |
| `openwyd-postgres-1` | 72.28 MiB | 72.84 MiB | +0.56 MiB | 0.01% | 0 | running (healthy) |

End-to-end PostgreSQL persistence verified immediately after Run A (before cleanup):
- `lgb_accounts`: **100**
- `lgb_chars`: **100** (including `lgb_warriors`: **20**, `class_id = 4`)
- `lgb_presets`: **300** (all 3 preset slots persisted asynchronously via `tmsrv` -> `dbsrv-go` -> PostgreSQL)

### 5.2 Run B — 100-Bot 3-Minute Soak Test (Phase 12 Task 1 Baseline `f182e13` / `c26230f`)

| Metric | Run A (100 Bots, 60 s, Movement + WYD M) | Run B (100 Bots, 180 s Soak) | SLO Gate |
| --- | ---: | ---: | --- |
| Bots Entered World | 100 / 100 (20 Warriors) | 100 / 100 (20 Warriors) | `>= 99.5%` |
| Total Requests / Errors | 10,862 / **0** | 33,948 / **0** | `error_rate <= 0.005` |
| Throughput | **181.027 req/s** | **188.599 req/s** | — |
| Latency `p50` | **1.001 ms** | **1.499 ms** | — |
| Latency `p95` | **2.097 ms** | **4.834 ms** | — |
| Latency `p99` | **4.786 ms** (52x under SLO) | **8.559 ms** (29x under SLO) | `<= 250 ms` |
| `tmsrv` RSS Delta | **+0.3 MiB** (199.8 -> 200.1 MiB) | **+0.4 MiB** (199.9 -> 200.3 MiB) | No leak |
| Container Restarts | **0** | **0** | `== 0` |

### 5.3 Production Bugs Caught & Fixed During Phase 12 Load Testing

1. **`c26230f` — ~500 ms `tmsrv` response latency bug**: `MainWndProc` `WSA_READ` and WYD M handlers (`0x4105..0x4108`) queued outgoing packets via `AddMessage` without immediate `SendMessageA()` flush, stalling every reply until the 500 ms `TIMER_SEC` tick. Fixing flush semantics dropped `p99` from `501.9 ms` to `4.786–8.559 ms`.
2. **`302ead0` — Linux `SIGPIPE` guard & `_MSG_Action.cpp` `sizeof(m)` 8-byte truncation**: Stepping onto an occupied tile sent `sizeof(m)` (pointer size = 8 bytes on LP64) instead of `sizeof(MSG_Action)` (52 bytes), corrupting frames on collision. Fixed both call sites and added `SIGPIPE` ignore + `MSG_NOSIGNAL`.

---

## 6. Live Security Penetration & PostgreSQL Integrity Audit

Command: `python3 -m unittest discover -s tools/security -p 'test_*.py' -v` — **6/6 PASS in 8.232 s**.

| Vector | Live Attack Simulated | Verified Outcome |
| --- | --- | --- |
| **1. Concurrent Enhance-Transfer Replay** | 10 simultaneous threads (`threading.Barrier(10)`) hitting `:7515/v1/items/enhance-transfer` with identical `idempotency_key` | Strictly **1x `201 Created` + 9x `409 Conflict` + 0x `500`**; exactly 1 row in `enhance_transfer_records` & `item_audit_logs`. |
| **2. Season Pass Boundary & Double Claim (`0x4106`)** | Unowned Premium track, unreached tier 10, wrong season 999, valid Free Tier 1, then duplicate Free Tier 1 over live encrypted WSS | Unowned Premium -> `ResultCode=4`; unreached -> `3`; wrong season -> `1`; 1st claim -> `0` (`+50,000` coin); duplicate -> `5` (`+0` coin). PG verified `claimed_rewards == ["free:1"]` and exact `+50,000` coin delta. |
| **3. Protocol Fuzzing (`tmsrv`)** | Forged `MobClass = 99, -1, 5` on `0x020F`; unlearned/cross-class/OOB skills & `preset_index=9` on `0x4101`; truncated (`Size=8, 14, 16`) & oversized (`Size=4100, 16384`) frames | All invalid classes rejected (`0x011A`, 0 PG rows); unlearned skills rejected (PG retained positive-control baseline preset); `tmsrv` survived all malformed frames with 0 restarts and accepted fresh logins. |
| **4. Injection & Cache Traversal** | Percent-encoded traversal (`..%2F..%2Fetc%2Fpasswd`), SQLi (`1%3B%20DROP%20TABLE%20accounts%3B--`), negative `tier`/`points`, `character_id <= 0` on `:7515/v1/seasons/...`; path traversal/NUL payloads on `desktop/cache_bridge.mjs` | Sidecar returns `400 Bad Request` (`9467b1e`, `464f7b0` hardened fixes); `cache_bridge.mjs` throws/rejects `RangeError` with 0 files created. |
| **5. Admin & Edge Auth Boundary** | Direct `:7515/v1/admin/*` without/with bad Bearer token; public Nginx `/v1/admin/*`, `/api/admin/*`, `/api/v1/admin/*` | All blocked with `403 Forbidden` (or `401` on direct sidecar when `OPENWYD_ADMIN_TOKEN` is configured). |
| **6. Post-Attack PG Integrity Audit** | Full relational consistency SQL after cleanup | 0 anomalies across all checks (see below). |

### Final PostgreSQL Integrity SQL Verification (Post-Security + Post-LoadTest Cleanup)

```text
      check_name       | count
-----------------------+-------
 neg_account_gold      |     0
 neg_char_coin         |     0
 invalid_class_id      |     0
 dup_enhance_idem      |     0
 dup_audit_idem        |     0
 dirty_season_rows     |     0
 leftover_lgb_accounts |     0
 leftover_sec_accounts |     0
(8 rows)
```

Remaining accounts verified clean: `ADMIN`, `DEMOWAXYT4ZQ`, `DEMOWR82934` (0 leftover `DEMOLGB*`, `DEMOWRP12`, or `sec_*` test rows).

---

## 7. PostgreSQL Backup, SHA-256 & Isolated Restore Drill

Executed live against `openwyd-postgres-1` via `deploy/scripts/pg_backup_restore.sh`:

| Step | Measured Duration | Artifact / Verification Output |
| --- | ---: | --- |
| `pg_backup_restore.sh backup` | **231.9 ms** | `openwyd_20261212T154619Z_1772858.dump` (**68,755 B**), SHA-256 `73f8a977f5dd8926c419b8849a919fd0e7b2289f33818e564ed3e739bbbe9517` |
| `pg_backup_restore.sh verify` (SHA-256 + temp DB create + `pg_restore` + 6-table row check + temp DB drop) | **2,312.0 ms** | `accounts=3`, `characters=5`, `season_progress=0`, `kefra_state=1`, `royal_arena_results=0`, `season_configs=0` — **PASS** |

Additional negative cases (1-byte tamper rejection, missing `.sha256` rejection, zero-byte dump rejection, `--confirm` guard, single-transaction `--single-transaction` restore, `SIGTERM` loop exit) all passed in `tools/deploy/test_pg_backup_restore.py`.

---

## 8. Non-Blocking External Launch Prerequisites

All code, protocol, UI, asset, security, and operational automation requirements are complete in this repository. The following environment-specific items are intentionally external to Git and must be supplied by the release operator before opening public traffic (step-by-step instructions in `docs/release/multiplatform-packaging-checklist.md` and `docs/linux-docker.md`):

1. **Production Domain & CA TLS Certificates**: Provision `fullchain.pem` and `privkey.pem` (e.g., Let's Encrypt) and mount via `OPENWYD_TLS_CERT_DIR`.
2. **Production `.env` Secrets**: Populate unique strong `OPENWYD_PG_PASSWORD`, `OPENWYD_ADMIN_TOKEN` (if enabling internal GM API over SSH tunnel), and `OPENWYD_GATEWAY_ALLOWED_ORIGINS` (including `https://<prod-domain>` plus mobile Capacitor origins if mobile apps connect directly).
3. **Desktop Native Code-Signing Credentials**: Windows Authenticode certificate (`CSC_LINK`), macOS Developer ID Application certificate + Apple Notarization credentials (`APPLE_ID`, `APPLE_APP_SPECIFIC_PASSWORD`, `APPLE_TEAM_ID`) to run `desktop` `dist:win` / `dist:mac` / `dist:linux` on release runners.
4. **Mobile Store Signing & Target-Host Builds**: Android release keystore for `./gradlew bundleRelease` (Play Store AAB) and macOS Xcode + Apple Distribution certificate + `WKAppBoundDomains` configuration for iOS App Store / TestFlight IPA.
5. **Optional Target-Hardware 300-Bot Extended Soak**: Local dev verification confirmed 100 bots (3-minute soak + 60-second movement+RPC soak) at ~4.65% `tmsrv` CPU and `4.786–8.559 ms` p99. Before opening a large-capacity public realm, operators may run `go run ./cmd/loadgen --bots 300 --duration 30m` against staging hardware (where `OPENWYD_ENV != production`) to size host CPU/RAM and tune `OPENWYD_GATEWAY_MAX_CONNECTIONS`.

---

## 9. Sign-Off

| Area | Gate Criterion | Measured Result | Verdict |
| --- | --- | --- | --- |
| Automated Quality (C++/Go/Node/Py) | 100% pass, zero ASan/UBSan/race errors | **318/318 PASS (0 FAIL)** | **APPROVED** |
| Browser E2E & Visual Regression | All 6 Playwright smokes, `glErrorTotal == 0` | **6/6 PASS, 0 GL errors, 0 console errors** | **APPROVED** |
| Tiered Streaming & UTF-8/Warrior | `tier0 <= 45 MiB` Br, CJK/PT/EN + Warrior 3D | **34.76 MiB Br, all probes & visuals PASS** | **APPROVED** |
| Load & Stability | 100 bots, `p99 <= 250 ms`, `err <= 0.5%`, 0 restarts | **`p99 = 4.786 ms` (60 s) / `8.559 ms` (180 s), 0% err, 0 restarts** | **APPROVED** |
| Security & DB Integrity | Concurrent replay, fuzzing, auth, PG SQL = 0 | **6/6 security vectors PASS, 8/8 PG checks = 0** | **APPROVED** |
| Backup & Recovery | SHA-256 + isolated restore verify | **Backup `231.9 ms`, Verify `2,312.0 ms`, 6/6 tables OK** | **APPROVED** |
| Multi-Platform Packaging Docs | Actionable Web/Electron/Capacitor checklist | `docs/release/multiplatform-packaging-checklist.md` verified against repo | **APPROVED** |

---

## 10. Post-Launch Enhancements (Item 0, Batch 2A & Batch 2B) & 300-Bot High-Concurrency Verification (2026-12-13)

Following the Phase 08–12 sign-off, three targeted hardening & polish batches were implemented on `main` and verified live against the `-p openwyd` Docker Compose stack:

### 10.1 Item 0 & Batch 2A Summary (`a8f139d`, `8d497ac`)

- **WebGL1/WebGL2 Rendering & Touch HUD Hygiene (`a8f139d`)**: Fixed WebGL1 NPOT black-texture fallback, added resilient WebGL2 context retry + diagnostic no-WebGL banner in `startup_harness.html`, and auto-hid mobile touch HUD controls off-field (`sceneType !== 30000`).
- **Immediate GM Ban Kick (`OpDBSavingQuit`), Transcendence Skill Books, & Dev Auth Proxy (`8d497ac`)**: Wired immediate online disconnect on GM ban via `OpDBSavingQuit` (`0x080A`), added Transcendence skill books `6130..6134` to `ItemList.csv`/`ItemList.bin` (server + client), and mounted `/api/auth/` -> `http://dbsrv:7515/v1/auth/` in `docker/nginx.conf`.

### 10.2 Batch 2B — In-Page Account Auth Panel, HD Warrior 3D Upgrade, & `CPSock` Partial-Send Fix

1. **Original In-Page Account Registration & Change-Password Panel (`webclient/wydm-ui/auth_panel.mjs`)**:
   - Added zero-dependency `auth_panel.mjs` (EN / ZH / PT parity in `i18n.mjs`, mounted as `Account` / `账号` / `Conta` in `panel_host.mjs`) with Register (`POST /api/auth/register`) and Change Password (`POST /api/auth/change-password`) subtabs, client-side validation (`^[A-Za-z0-9_]{4,12}$`, 8–11 byte 7.69 password window, optional 6-digit secondary PIN), IME isolation, and live status handling (`201`/`200`/`400`/`401`/`409`/`429`).
   - Live Playwright verification against `http://127.0.0.1:8080/?lang=zh` confirmed `POST /api/auth/register` -> `201 Created`, `POST /api/auth/change-password` -> `200 OK`, clean dock fit at both `1280x720` (`578x40 px`) and `915x412` (`515x37 px`), and zero console/network errors (visual check `/tmp/opencode/verify_auth_panel.png`).
2. **High-Detail Procedural Warrior 3D Mesh & Texture Upgrade (`webclient/client-wasm/tools/build_warrior_assets.py`)**:
   - Upgraded Warrior geometry from 2,596 -> **7,952 armor triangles** (3.06x) and greatsword from 204 -> **1,080 triangles** (5.29x) with 3-tier beveled shoulder pauldrons, sculpted gothic breastplate + crimson mantle collar, crowned/horned battle helm with glowing eye-slit visor, winged elbow couters/knee poleyns, heavier gauntlets/greaves, and 8-facet rune-etched greatsword with recessed glowing fuller channel.
   - Upgraded all 6 `.wyt` textures (including multi-layer incandescent crimson-gold `wr01_slash_vfx.wyt`) to **256×256**, strictly preserving `bone_id <= 36`, `palette <= 10`, and `tier0_boot` Brotli budget (`36,670,672 B` = **34.97 MiB**, **10.03 MiB under the 45 MiB budget**).
   - Live Playwright `warrior_visual_regression_smoke.mjs`, `phase10_ui_tiered_utf8_smoke.mjs`, and `e2e_phase08_protocol_smoke.mjs` all passed with `glErrorTotal == 0`, `invalidIndexedDraws == 0`, `consoleErrors == []`, and visual verification of `/tmp/opencode/phase10_task4_warrior_select.png` & `/tmp/opencode/phase10_task4_warrior_field.png`.
3. **Production Concurrency Bug Caught & Fixed During 300-Bot Load Test (`Servidor/Source/Code/CPSock.cpp`)**:
   - Initial 300-bot run exposed a latent legacy WYD 7.69 bug in `CPSock::RefreshSendBuffer()` and `CPSock::RefreshRecvBuffer()`: on any partial non-blocking `send()` (triggered when 200+ bots entered Armia simultaneously and triggered >32 KB `MSG_CreateMob` bursts), `RefreshSendBuffer()` performed an overlapping `memcpy` and computed `nSendPosition -= left` instead of `nSendPosition = left`, emitting stale trailing bytes into the encrypted stream (23/300 early disconnects, `p99 = 326.386 ms`).
   - Replaced overlapping `memcpy` with `memmove`, fixed `nSendPosition = left` / `nRecvPosition = left`, reclaimed sent space in `AddMessage()`, and drained up to 4 non-blocking chunks in `SendMessageA()`. Re-running 300 bots eliminated **100%** of disconnects and dropped `p99` by **23.4x** (`326.386 ms -> 13.938 ms`).

### 10.3 Live 300-Bot High-Concurrency Load Verification (`ws://127.0.0.1:8080/ws`)

Command:
```bash
(cd server-go && go run ./cmd/loadgen \
  --target ws://127.0.0.1:8080/ws \
  --bots 300 --duration 60s --ramp-up 20s \
  --max-p99-ms 250 --max-error-rate 0.005 \
  --report-out /tmp/opencode/phase12_loadgen_300bots.json)
```

Verbatim JSON telemetry (`/tmp/opencode/phase12_loadgen_300bots.json`):
```json
{
  "target": "ws://127.0.0.1:8080/ws",
  "bots_requested": 300,
  "duration_sec": 60,
  "elapsed_sec": 60.005,
  "bots_connected": 300,
  "bots_logged_in": 300,
  "bots_token_unlocked": 300,
  "char_create_attempted": 300,
  "chars_created": 300,
  "warrior_bots_created": 60,
  "bots_entered_world": 300,
  "bots_disconnected_early": 0,
  "moves_attempted": 5865,
  "moves_succeeded": 5865,
  "preset_switches_attempted": 5924,
  "preset_switches_succeeded": 5924,
  "stage_success_rates": {
    "connect": 1,
    "login": 1,
    "char_create": 1,
    "move": 1,
    "preset_switch": 1
  },
  "total_requests": 29304,
  "success_requests": 29304,
  "error_count": 0,
  "error_rate": 0,
  "throughput_rps": 488.356,
  "latency_ms": {
    "count": 29304,
    "min": 0.205,
    "mean": 1.623,
    "p50": 0.854,
    "p95": 3.746,
    "p99": 13.938,
    "max": 121.911
  },
  "opcode_counts": {
    "0x036C": 5865,
    "0x4101": 5924,
    "0x4105": 17762,
    "0x4107": 5798,
    "0x4108": 5744
  },
  "slo_gate": {
    "passed": true,
    "max_p99_ms": 250,
    "max_error_rate": 0.005
  }
}
```

#### Container Resource Stability During 300-Bot Run (Before vs. After)

| Container | Before Mem | After Mem | Delta | CPU (After) | RestartCount | Status |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| `openwyd-tmsrv-1` | 199.7 MiB | 202.4 MiB | +2.7 MiB | 3.39% | 0 | running (healthy) |
| `openwyd-dbsrv-1` | 164.1 MiB | 26.9 MiB | -137.2 MiB (GC) | 2.62% | 0 | running (healthy) |
| `openwyd-wsproxy-1` | 21.79 MiB | 22.79 MiB | +1.00 MiB | 0.00% | 0 | running |
| `openwyd-web-1` | 13.69 MiB | 13.70 MiB | +0.01 MiB | 0.00% | 0 | running (healthy) |
| `openwyd-postgres-1` | 53.23 MiB | 53.70 MiB | +0.47 MiB | 0.02% | 0 | running (healthy) |

End-to-end PostgreSQL persistence verified immediately after the 300-bot run (before cleanup):
- `lgb_accounts`: **300**, `lgb_chars`: **300** (including **60 Warriors**, `class_id = 4`), `lgb_presets`: **900** (all 300 synthetic `DEMOLGB*` accounts cleaned up cleanly afterward).

### 10.4 Fresh Automated Test Suite Totals (Post-Batch 2B)

- C++17 ASan+UBSan (`ctest --test-dir build/linux-asan`): **63/63 PASS**
- Go `-race` (`server-go/...`): **11/11 packages PASS**
- Node.js (`desktop`, `mobile-ui`, `wydm-ui`, `mobile`): **26/26 PASS**
- Python WASM Build/Tier/Warrior Tools (`webclient/client-wasm/tools`): **45/45 PASS**
- Python Game Data Tables (`tools/data`): **7/7 PASS**
- Python Docker Ops & PG Backup/Restore (`tools/deploy`): **33/33 PASS**
- Python Live Security & Protocol Fuzz (`tools/security`): **6/6 PASS**

---

## 11. WYD M All-Platform Mobile UI, Controls, & Server-Authoritative Progression (`Phase M0–M4` / `R1`, 2026-12-13)

Following the Batch 2B sign-off, Approach A (`Phase M0–M4`, including `R1`) was implemented on `main` to make the WYD M mobile UI, 360° touch/keyboard/mouse controls, and Go-owned server-authoritative main quests (`0x4109`) the default experience across all platforms while keeping the C++/WASM WebGL2 3D world renderer and preserving `?ui=classic` fallback.

### 11.1 WYD M Parity Matrix (`Phase M0–M4` + `R1`)

| Pillar | Scope Delivered | Key Commits / Modules | Status |
| --- | --- | --- | --- |
| **M0 — Data & ClassMaster Integrity** | `'W','Y','D','E'` 8-byte trailer in `MSG_CNFCharacterLogin.Ext2.Dummy[118..125]` (1,728 B fixed), `MORTAL (2)` fallback preventing Lv0 HP/MP inflation, `class_master` PG persistence, Warrior skill shop (`5460..5483`), and Warrior HUD portrait (`69636`) | `4078d41` (`server-go/internal/protocol`, `dbsrv`, `Servidor/Source/Code/TMSrv`, `TMFieldScene.cpp`) | **PASS** |
| **M1 / R1 — Chrome Toggle & `IGameBridge v1`** | `TMScene` chrome-mode toggle (`g_wyd_ui_chrome_mode`), `SControlContainer::OnMouseEvent` guard, `NewApp::RenderScene` 15-FPS power-save throttle, 26 `_wyd_*` C ABI exports, and strict `IGameBridge v1` (`1.0.0`) isolation (`game_bridge.mjs`, `wasm_bridge_adapter.mjs`, `mock_bridge.mjs`) | `26eef7f`, `68de5a4` (`webclient/wydm-mobile/bridge/`, `wyd_client_entry.cpp`) | **PASS** |
| **M2 — Mobile UI & Controls (Default)** | Default `?ui=mobile` across desktop & mobile (`?ui=classic` / settings toggle fallback), 360° virtual joystick, unified WASD/Tab/Space/1–6 keyboard/mouse mapper with CJK IME isolation, Field HUD, 15-FPS power-save overlay, zh-CN Login & 5-class Select/CreateChar scenes with tiered PIN modal | `287bb33`, `42eadb3` (`webclient/wydm-mobile/{input,scenes,styles,index.mjs}`) | **PASS** |
| **M3 — Server-Authoritative Main Quests (`0x4109`)** | PostgreSQL migration `0006` (`character_quest_progress`, `client_funnel_events`), embedded `server-go/config/quests.json` (`Q01..Q10`), idempotent `dbsrv-go` Sidecar HTTP `/internal/wydm/quest/*`, `_MSG_QuestProgress` (`0x4109`, 100 B), `TMSrv` event hooks + Sidecar-authorized `DoTeleport`, `gateway` `0x4109` routing, and client one-tap auto-quest loop | `70cb6c4`, `ff0252b` (`server-go/`, `Servidor/Source/Code/TMSrv`, `WydMProtocol.{h,cpp}`) | **PASS** |
| **M4 — Unified Drawers & Live `:9090` E2E** | Unified `drawer_host.mjs` (`character`, `inventory`, `skills` with Warrior 3 masteries & 3 presets, `shop`, `enhance`, `season`/`liveops`, `settings` with classic UI switch), `normalizeSnapshot` WASM field parity, and automated Playwright E2E smoke (`wydm_mobile_e2e_smoke.mjs`) | `642fd3a` (`webclient/wydm-mobile/drawers/`, `webclient/client-wasm/tools/wydm_mobile_e2e_smoke.mjs`) | **PASS** |

### 11.2 Live `:9090` Docker Compose Playwright Verification (`openwyd-wydm-9090`)

Command executed against the rebuilt 5-service `openwyd-wydm-9090` stack (`postgres`, `dbsrv`, `tmsrv`, `wsproxy`, `web` on `0.0.0.0:9090`):

```bash
PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH=/usr/bin/google-chrome \
  node webclient/client-wasm/tools/wydm_mobile_e2e_smoke.mjs --url http://127.0.0.1:9090/
```

| Check | Viewport / Mode | Measured Result | GL Errors | Console Errors | Verdict |
| --- | --- | --- | ---: | ---: | --- |
| Primary E2E Flow (Register -> Login -> Create Warrior -> Armia Spawn -> WASD Move -> Quest Q01 -> Skills Drawer) | `1280×720` (`?demo=0`, default mobile) | `chromeMode=1`, Warrior created (`Lv.0`), `lv0MaxHp=99`, `lv0MaxMp=36` (no inflation), `movedDelta=7.81`, Quest `Q01` (`阿米亚启程：拜见新兵训练官`) synced & clickable, Warrior 3 masteries (`狂战士 / 先锋卫 / 战神统帅`) + 24 skills rendered | **0** | **0** | **PASS** |
| Compact Desktop Viewport | `800×600` (`?demo=0`, mobile) | `mobileRootPresent=true`, `chromeMode=1`, clean card over 3D world | **0** | **0** | **PASS** |
| Mobile Landscape Viewport | `915×412` (`?demo=0`, mobile) | `mobileRootPresent=true`, `chromeMode=1`, responsive layout without clipping | **0** | **0** | **PASS** |
| Legacy Classic UI Fallback | `1280×720` (`?ui=classic`) | `mobileRootPresent=false`, `chromeMode=0`, classic top dock + legacy 2D UI intact | **0** | **0** | **PASS** |

### 11.3 Fresh Automated Verification Gate Totals (Post-Phase M4)

- **C++17 ASan+UBSan (`openwyd_gameplay_tests`)**: **71/71 PASS** (0 failures, 0 sanitizer errors)
- **Go `-race` (`cd server-go && go test -race -count=1 ./...`)**: **11/11 packages PASS**
- **Node.js (`wydm-mobile` + `wydm-ui` + `mobile-ui`)**: **41/41 PASS**
- **Python WASM Tool Suite (`webclient/client-wasm/tools`)**: **46/46 PASS**
- **Playwright Live `:9090` E2E (`wydm_mobile_e2e_smoke.mjs`)**: **4/4 checks PASS**, `glErrorTotal = 0`, `consoleErrors = []`

---

## 12. R2 (L3): Live-Ops Go Service Split & Zero-Restart Verification (2026-12-13)

Following the Phase M0–M4 sign-off, **R2 / L3 (Approach A — independent `server-go/internal/liveops` domain module mounted on `dbsrv-go` `:7515`)** was implemented on `main` and verified live on the 5-container `openwyd-wydm-9090` Docker Compose stack (`0.0.0.0:9090`, `--pull never`) with zero server restarts.

### 12.1 R2 Architecture & Delivery Matrix (Tasks 1–6)

| Task | Scope Delivered | Key Commits / Modules | Status |
| --- | --- | --- | --- |
| **Task 1 — Migration `0007` & PG Live-Ops Repo** | PostgreSQL migration `0007_liveops_tables.up.sql` (6 tables: `liveops_configs`, `liveops_announcements`, `liveops_events`, `liveops_mails`, `liveops_mail_receipts`, `liveops_settlements` with `ux_liveops_mail_receipts_account_claim` partial unique index), `*store.Repository` transactional mail claim (`INVENTORY_FULL` pre-check + account-scope enforcement + creation cutoff), and `InsertAdminAuditLog` | `74ec3d9`, `482db1c` (`server-go/migrations`, `server-go/internal/store/liveops.go`) | **PASS** |
| **Task 2 — `internal/liveops` Domain & Hot-Reload** | `ConfigCenter` (`atomic.Pointer[store.QuestCatalog]`, `writeMu`-serialized config updates), `Service` (announcements/events/mails/public feed/level+arena+guild rankings, idempotent `guild_siege`/`royal_arena_season`/`level_ranking` settlements), `RegisterQuestRoutesWithProvider`, and `WithOnSeasonUpdated` version bump hook | `cdc4c98`, `7ecbfc6` (`server-go/internal/liveops/`) | **PASS** |
| **Task 3 — Live-Ops HTTP API, `0x410A` Gateway & Nginx Rules** | Bearer-token GM Admin API (`/v1/admin/liveops/*`), internal Sidecar routes (`/internal/wydm/liveops/runtime-config`, `/internal/wydm/liveops/mail/{id}[/read\|claim\|delete]`), IP-rate-limited public read-only routes (`/v1/liveops/public/{feed,rankings}`), `gateway` `0x410A` metrics/routing, and Nginx `GET`/`HEAD`-only `/api/liveops/` proxy + `403` on `/v1/admin`, `/api/admin`, `/internal` | `4c48a43` (`server-go/internal/liveops/http.go`, `cmd/dbsrv-go`, `internal/gateway`, `docker/nginx*.conf`) | **PASS** |
| **Task 4 — C++ `0x410A` Mail Protocol & TMSrv Hot-Reload** | Fixed 180-byte `_MSG_MailAction` (`0x410A`, `static_assert` verified), `LiveOpsRuntime` (`ScaleExp` / `ScaleDropRate` clamped `[1.0, 10.0]` + outage fallback), `SidecarClient` async 15 s runtime-config poll & mail HTTP clients, main-thread drain + UTF-8-safe marquee `SendNotice` + online `ActiveSeasonConfig` hot-swap, and `Exec_MSG_MailAction` atomic reward grant | `dfc08b3` (`Servidor/Source/Code/Basedef.h`, `WydM/LiveOpsRuntime.{h,cpp}`, `WydM/SidecarClient.{h,cpp}`, `TMSrv/`) | **PASS** |
| **Task 5 — Client WASM `0x410A`, Marquee HUD & Live-Ops Drawer** | Client `MSG_MailAction` (`0x410A`, 180 B) in `WydMProtocol.{h,cpp}` & `TMFieldScene.cpp`, `_wyd_bridge_get_mail_json` / `_wyd_mobile_mail_action` exports, `IGameBridge v1` `mail` snapshot & `sendMailAction` (strict `R1` isolation), `.wydm-marquee-bar` + unread mail badge in `field_hud.mjs`, and 3-tab `liveops_drawer.mjs` (`邮件箱` / `活动日历` / `排行榜`) | `63733bc` (`Projects/TMProject/`, `webclient/client-wasm/`, `webclient/wydm-mobile/`) | **PASS** |
| **Task 6 — Live `:9090` Zero-Restart Drill, E2E & Sign-Off** | Fixed `store.SeasonConfig` snake_case JSON tags (caught during live drill) + `compose.postgres.yaml` `OPENWYD_ADMIN_TOKEN` passthrough, executed zero-restart live-ops drill, extended `wydm_mobile_e2e_smoke.mjs`, inspected all screenshots, and passed full 4-suite gate | `149477a` (`server-go/internal/store/wydm_ext.go`, `compose.postgres.yaml`, `wydm_mobile_e2e_smoke.mjs`) | **PASS** |

### 12.2 Live `:9090` Zero-Restart Operational Drill (`openwyd-wydm-9090`)

Executed live via `docker exec` against internal `http://dbsrv:7515` (with Bearer `OPENWYD_ADMIN_TOKEN`) while all 5 containers (`postgres`, `dbsrv`, `tmsrv`, `wsproxy`, `web`) remained continuously running and healthy:

| Drill Operation | Endpoint & Result | Observed Runtime Effect |
| --- | --- | --- |
| Baseline Container State | `tmsrv` `pid=840398`, `started=2026-12-13T11:43:17.52192687Z`; `dbsrv` `pid=840214`, `started=2026-12-13T11:43:17.049589104Z` | `GET /internal/wydm/liveops/runtime-config` -> `config_version=1` |
| Create Marquee Announcement | `POST /v1/admin/liveops/announcements` (`category="marquee"`) -> **`201 Created`** (`id=2`) | Immediately served by `/api/liveops/feed` & rendered on Field HUD `.wydm-marquee-bar` |
| Create 2.0x EXP Campaign | `POST /v1/admin/liveops/events` (`event_type="double_exp"`, `exp_multiplier=2.0`) -> **`201 Created`** (`id=2`) | `runtime-config` reports `exp_multiplier=2`, `drop_multiplier=1` |
| Broadcast Global Mail | `POST /v1/admin/liveops/mail` (`scope="global"`, `allow_new_characters=true`, `exp=120`, `gold=5000`, `item_id=400 x3`) -> **`201 Created`** (`id=11`) | Delivered automatically to newly created Playwright Warrior character via `0x410A` |
| Hot-Reload `quests` Config | `PUT /v1/admin/liveops/configs/quests` -> **`200 OK`** (`quest_count=10`, `version=4`) | Live Q01 synced with updated `rewardGold=2000` without restart |
| Switch Active Season | `PUT /v1/admin/seasons/active` (`season_id=3`, `name="S3 战神降临"`, `points_per_tier=1000`, `max_tier=30`) -> **`200 OK`** | `runtime-config` & `public/feed` updated to `config_version=5`, `active_season.season_id=3` |
| Idempotent Ranking Settlement | `POST /v1/admin/liveops/settlements/level_ranking` twice with identical `settlement_key` | 1st -> **`201 Created`** (`ranked_count=9`, `reward_mail_count=9`); 2nd -> **`409 Conflict`** |
| Post-Drill Container State | `tmsrv` `pid=840398`, `started=2026-12-13T11:43:17.52192687Z`; `dbsrv` `pid=840214`, `started=2026-12-13T11:43:17.049589104Z` | **0 restarts across all 5 containers** |

### 12.3 Live `:9090` Playwright E2E & Security Verification (`wydm_mobile_e2e_smoke.mjs`)

| Check | Target / Viewport | Measured Result | GL Errors | Console Errors | Verdict |
| --- | --- | --- | ---: | ---: | --- |
| Nginx Security Boundary | Public `:9090` HTTP | `/v1/admin/liveops/announcements` = **`403`**, `/api/admin/liveops/announcements` = **`403`**, `/internal/wydm/liveops/runtime-config` = **`403`**, `POST /api/liveops/feed` = **`403`** | — | — | **PASS** |
| Public Live-Ops Read APIs | Public `:9090` HTTP | `GET /api/liveops/feed` = **`200`** (`config_version=5`, 2 announcements, 2 events); `GET /api/liveops/rankings?category=level` = **`200`** (9 rows) | — | — | **PASS** |
| Primary Gameplay + Live-Ops Flow | `1280×720` (`?demo=0`, mobile) | `chromeMode=1`, `lv0MaxHp=99`, `lv0MaxMp=36`, `movedDelta=7.07`, hot-reloaded Q01 (`rewardGold=2000`), marquee visible & non-overlapping, Live-Ops drawer 3 tabs rendered (`邮件箱`/`活动日历`/`排行榜`, `当前赛季：S3 战神降临 · 配置 v5`), `0x410A` mail #11 claimed once (`gold: 0 -> 5000`, `红药: 0 -> 3`), duplicate claim blocked (`status=1`, `gold=5000` unchanged) | **0** | **0** | **PASS** |
| Responsive & Classic Fallback | `800×600`, `915×412`, `1280×720 (?ui=classic)` | Mobile viewports mounted cleanly (`chromeMode=1`); `?ui=classic` disables mobile root (`chromeMode=0`) with legacy 2D UI intact | **0** | **0** | **PASS** |

Inspected screenshots in `/tmp/opencode/wydm_mobile_e2e/`: `04_field_armia_1280x720.png`, `05b_liveops_mail_1280x720.png`, `05c_liveops_mail_claimed_1280x720.png`, `05d_liveops_events_1280x720.png`, `05e_liveops_rankings_1280x720.png`, `08_classic_fallback_1280x720.png`.

### 12.4 Fresh Automated Verification Gate Totals (Post-R2)

- **C++17 ASan+UBSan (`openwyd_gameplay_tests`)**: **76/76 PASS** (0 failures, 0 sanitizer errors)
- **Go `-race` (`cd server-go && go test -race -count=1 ./...`)**: **12/12 packages PASS**
- **Node.js (`wydm-mobile` + `wydm-ui` + `mobile-ui`)**: **44/44 PASS** (`R1_ISOLATION_CLEAN`)
- **Python WASM Tool Suite (`webclient/client-wasm/tools`)**: **48/48 PASS**
- **Playwright Live `:9090` E2E (`wydm_mobile_e2e_smoke.mjs`)**: **ALL PASS**, `glErrorTotal = 0`, `consoleErrors = []`

