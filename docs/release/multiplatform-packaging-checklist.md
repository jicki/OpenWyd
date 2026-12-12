# OpenWyd (WYD M) Multi-Platform Packaging & Release Checklist

This checklist defines the standardized build, signing, TLS/WSS verification, and release procedure for all three OpenWyd (WYD M) distribution targets:

1. **Web (Docker / `docker compose` + Nginx HTTPS/WSS + `gateway-go` + Tiered WASM Assets)**
2. **Desktop (Electron — `desktop/` for Windows, macOS, and Linux)**
3. **Mobile (Capacitor — `mobile/` for Android and iOS)**

All commands below match actual scripts and configuration files in this repository. Do **not** deploy any build that has not passed the Common Pre-Flight Gate.

---

## 0. Common Release Pre-Flight Gate (All Platforms)

Before cutting a release tag or producing installers, run and verify all mandatory suites on a clean checkout:

- [ ] **Git cleanliness & commit identity**
  ```bash
  git status --short
  git rev-parse --short HEAD
  ```
- [ ] **C++17 ASan+UBSan gameplay & protocol tests (includes `layout_asserts.cpp` 34 `static_assert` invariants: 11 base 7.69 structs + 23 WYD M `0x4101..0x4108` size/offset checks)**
  ```bash
  cmake --build build/linux-asan --parallel
  ctest --test-dir build/linux-asan --output-on-failure
  ./build/linux-asan/Servidor/openwyd_gameplay_tests
  ```
- [ ] **Go `-race` suite (`dbsrv-go`, `gateway-go`, `loadgen`, storage & protocol)**
  ```bash
  cd server-go && go vet ./... && go test -race -count=1 ./...
  ```
- [ ] **Node.js desktop, mobile-sync, mobile-UI, and WYD M UI suites**
  ```bash
  node --test desktop/test/bridge.test.mjs \
    webclient/mobile-ui/test/*.test.mjs \
    webclient/wydm-ui/test/*.test.mjs \
    mobile/test/*.test.mjs
  ```
- [ ] **Python WASM toolchain, game tables, Docker ops, and live security regression suites**
  ```bash
  python3 -m unittest discover -s webclient/client-wasm/tools -p 'test_*.py'
  python3 -m unittest discover -s tools/data -p 'test_*.py'
  python3 -m unittest discover -s tools/deploy -p 'test_*.py'
  python3 -m unittest discover -s tools/openwyd_lab/tests -p 'test_*.py'
  python3 -m unittest discover -s tools/security -p 'test_*.py'
  ```
- [ ] **WASM Tiered Asset Budget Gate**
  - `tier0_boot` Brotli size `<= 45 MiB` (`47,185,920 B`)
  - `tier1_armia` Brotli size `<= 65 MiB` (`68,157,440 B`)
  - `tier2_ondemand` Brotli size `<= 400 MiB` (`419,430,400 B`)
  - Disjoint full partition across `tiered_asset_manifest.json` (verified by `test_wasm_tiered_loader.py` & `phase10_ui_tiered_utf8_smoke.mjs`)
- [ ] **Live Playwright E2E + Visual Regression (`glErrorTotal == 0`, `consoleErrors == []`)**
  ```bash
  PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH=/usr/bin/google-chrome node webclient/client-wasm/tools/e2e_phase08_protocol_smoke.mjs --url http://127.0.0.1:8080/
  PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH=/usr/bin/google-chrome node webclient/client-wasm/tools/phase10_ui_tiered_utf8_smoke.mjs --url http://127.0.0.1:8080/
  PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH=/usr/bin/google-chrome node webclient/client-wasm/tools/warrior_visual_regression_smoke.mjs --url http://127.0.0.1:8080/
  PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH=/usr/bin/google-chrome node webclient/client-wasm/tools/playwright_live_login_smoke.mjs --url http://127.0.0.1:8080/startup_harness.html
  PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH=/usr/bin/google-chrome node webclient/client-wasm/tools/mobile_and_desktop_e2e_smoke.mjs --url http://127.0.0.1:8080/startup_harness.html
  PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH=/usr/bin/google-chrome node webclient/client-wasm/tools/keyboard_audio_parity_smoke.mjs --url http://127.0.0.1:8080/startup_harness.html
  ```

---

## 1. Web Target (Docker Compose + Nginx HTTPS/WSS + `gateway-go`)

Production architecture is strictly Docker / `docker compose` (`compose.yaml` + `compose.postgres.yaml` + `compose.prod.yaml`, optionally `+ compose.backup.yaml`). Detailed day-2 ops are documented in `docs/linux-docker.md`.

### 1.1 Secrets, TLS Certificates & `.env` Hardening

- [ ] Copy `.env.example` to `.env` (`chmod 600 .env`) and confirm `.env` is **never** committed to Git.
- [ ] Set mandatory production variables:
  - `OPENWYD_ENV=production`
  - `OPENWYD_PUBLIC_DEMO=0` (disables automatic `DEMO*` account provisioning)
  - `OPENWYD_PG_PASSWORD=<>=32-byte random secret from openssl rand -base64 32>`
  - `OPENWYD_GATEWAY_ALLOWED_ORIGINS=https://<prod-domain>` (comma-separated allowed browser origins; empty enforces strict same-origin matching)
  - `OPENWYD_TLS_CERT_DIR=<host directory containing fullchain.pem and privkey.pem>`
  - `OPENWYD_ADMIN_TOKEN=<random hex token from openssl rand -hex 32>` (leave empty to keep `/v1/admin/*` disabled with `403`)
- [ ] Verify TLS certificate files on host:
  - `${OPENWYD_TLS_CERT_DIR}/fullchain.pem` (`chmod 644`, valid CA chain, not expired)
  - `${OPENWYD_TLS_CERT_DIR}/privkey.pem` (`chmod 600`, matches `fullchain.pem`)

### 1.2 Build, Config Validation & Startup

- [ ] Validate merged production Compose config before touching containers:
  ```bash
  docker compose -f compose.yaml -f compose.postgres.yaml -f compose.prod.yaml -f compose.backup.yaml config >/dev/null
  ```
  Confirm:
  - Only `web` publishes host ports (`80`, `443`); `postgres`, `dbsrv`, `tmsrv`, and `gateway` have `ports: !reset []`.
  - `gateway` runs non-root (`UID 10001` via `docker/gateway-go.Dockerfile`), connects to `tmsrv:8281`, and sets `OPENWYD_GATEWAY_ALLOW_CLIENT_TARGET=false`.
  - `web` mounts `./docker/nginx.prod.conf:/etc/nginx/conf.d/default.conf:ro` and `${OPENWYD_TLS_CERT_DIR}:/etc/nginx/certs:ro`.
- [ ] Note on `docker/web.Dockerfile` WASM + Tiered Asset Pipeline (executed automatically during image build):
  1. `python3 webclient/client-wasm/tools/build_wasm_asset_bundle.py --repo-root /src`
  2. `python3 webclient/client-wasm/tools/build_wasm_asset_bundle.py --repo-root /src --tiered`
  3. `python3 webclient/client-wasm/tools/link_tmproject_wasm_startup.py --repo-root /src --dev --jobs "${OPENWYD_BUILD_JOBS}" --link-opt-level O2`
  4. `python3 webclient/client-wasm/tools/prepare_pages_site.py --link-dir /src/webclient/client-wasm/build/link --out-dir /src/webclient/client-wasm/build/site --max-bytes 2800000000 --loading-art /src/webclient/client-wasm/build/generated/openwyd_loading.png`
  5. Pre-compresses hashed `.data`, `.js`, and `.wasm` bundles with `gzip -6` and `brotli -q 8`.
- [ ] Launch production stack + automatic backup sidecar and run health gate:
  ```bash
  bash deploy/scripts/compose_ops.sh --mode prod --with-backup up --build
  bash deploy/scripts/compose_ops.sh --mode prod --with-backup health
  ```

### 1.3 Live HTTPS/WSS & Security Edge Verification

- [ ] **HTTP -> HTTPS redirect**: `curl -sI http://<prod-domain>/` returns `301 Moved Permanently` to `https://<prod-domain>/`.
- [ ] **TLS 1.2/1.3 & HSTS**: `curl -sI https://<prod-domain>/` returns `Strict-Transport-Security: max-age=31536000; includeSubDomains`, `X-Content-Type-Options: nosniff`, `X-Frame-Options: SAMEORIGIN`.
- [ ] **Admin endpoints blocked at public edge**: `/v1/admin/summary`, `/api/admin/summary`, `/api/v1/admin/summary` all return `403 Forbidden` on `https://<prod-domain>`.
- [ ] **Brotli immutable asset delivery**: `curl -sI -H "Accept-Encoding: br" https://<prod-domain>/openwyd_tier0_boot.<hash>.data` returns `Content-Encoding: br` and `Cache-Control: public, max-age=31536000, immutable`.
- [ ] **WSS upgrade & Origin enforcement**:
  - Browser connecting from `https://<prod-domain>` upgrades `wss://<prod-domain>/ws` to `101 Switching Protocols` via `gateway-go`.
  - Forged `Origin: https://evil.example` on `wss://<prod-domain>/ws` is rejected by `gateway-go`.
- [ ] **Auth API**: `POST https://<prod-domain>/api/auth/register` and `/api/auth/change-password` work cleanly and enforce `client_max_body_size 32k`.
- [ ] **Backup & isolated restore drill on production volume**:
  ```bash
  bash deploy/scripts/compose_ops.sh --mode prod backup --out-dir /var/backups/openwyd --retain 14
  ```
  Verify `.dump` + `.sha256` creation and isolated temp-DB restore pass with exit code `0`.

---

## 2. Desktop Target (Electron — `desktop/`)

Desktop packaging wraps the hosted HTTPS/WSS client with a hardened local content-addressed asset cache (`desktop/cache_bridge.mjs`). Configuration is defined in `desktop/package.json` (`appId: org.openwyd.desktop`, `productName: OpenWyd`).

### 2.1 Security & Sandbox Verification (Mandatory Before Packaging)

Verify `desktop/main.mjs`, `desktop/preload.cjs`, and `desktop/cache_bridge.mjs` via automated test suite:

```bash
cd desktop && npm test
# or from repo root:
node --test desktop/test/bridge.test.mjs
```

Confirm all security invariants pass:
- [ ] `BrowserWindow.webPreferences`: `contextIsolation: true`, `nodeIntegration: false`, `sandbox: true`, `webSecurity: true`, `backgroundThrottling: false`.
- [ ] Preload script is CommonJS (`desktop/preload.cjs`) and only exposes frozen `window.openwydDesktop` methods (`getCacheStats`, `readAssetChunk`, `writeAssetChunk`, `setBackgroundThrottle`).
- [ ] `validateClientUrl` allows only `http:` / `https:` (rejects `file:`, `javascript:`, etc.); production builds **must** point `OPENWYD_CLIENT_URL` to `https://<prod-domain>/startup_harness.html?mode=play&displayMode=optimized&assetMode=tiered&autoboot=1&autostart=1`.
- [ ] `assertAllowedSender` checks `event.senderFrame.url` origin matches `targetUrl.origin` on every `ipcMain.handle`.
- [ ] `setWindowOpenHandler` denies popups; `will-navigate` blocks cross-origin navigation.
- [ ] `desktop/cache_bridge.mjs` enforces `ASSET_HASH_RE = /^[0-9a-f]{16,64}$/`, max chunk `16 MiB`, max file `1 GiB`, atomic `O_CREAT | O_RDWR` (`0o600`), and rejects traversal/NUL payloads with `RangeError`.

### 2.2 Install Dependencies & Build Platform Artifacts

Run on the respective target OS (or CI matrix runner with platform toolchains):

```bash
cd desktop
npm install   # use `npm ci` only when a package-lock.json is committed in release CI
```

| Platform | Script (`desktop/package.json`) | Exact `electron-builder` Output Targets | Signing & Notarization Requirements |
| --- | --- | --- | --- |
| **Windows (x64)** | `npm run dist:win` | `nsis` installer (`.exe`) + `portable` (`.exe`) | Set `CSC_LINK` (PFX/EV cert) and `CSC_KEY_PASSWORD` (or HSM/Azure Trusted Signing). Verify Authenticode signature via `signtool verify /pa /v dist/*.exe` and check SmartScreen reputation. |
| **macOS (arm64/x64)** | `npm run dist:mac` | `dmg` + `zip` | Set `CSC_LINK` + `CSC_KEY_PASSWORD` (Developer ID Application), plus `APPLE_ID`, `APPLE_APP_SPECIFIC_PASSWORD`, `APPLE_TEAM_ID` for notarization. Verify with `codesign --verify --deep --strict` and `spctl --assess --type exec`. |
| **Linux (x64/arm64)** | `npm run dist:linux` | `AppImage` + `tar.gz` *(optional distro `.deb`: `npx electron-builder --linux deb`)* | Generate `SHA256SUMS` and optional GPG detached signatures (`gpg --armor --detach-sign`) for every artifact in `desktop/dist/`. |

### 2.3 Desktop Smoke & WSS Runtime Verification

Run from inside `desktop/`:

- [ ] Launch packaged binary with production URL:
  ```bash
  OPENWYD_CLIENT_URL="https://<prod-domain>/startup_harness.html?mode=play&displayMode=optimized&assetMode=tiered&autoboot=1&autostart=1" ./dist/OpenWyd*.AppImage
  ```
- [ ] Verify `window.openwydDesktop.getCacheStats()` resolves and writes cached asset chunks under `app.getPath("userData")/asset-cache`.
- [ ] Confirm WebGL2 renders at 60 FPS (`glErrorTotal == 0`), WSS connects over TLS 1.2/1.3 without certificate errors, CJK/PT/EN keyboard & IME input work cleanly, and closing all windows exits cleanly on Windows/Linux.
- [ ] Publish checksums:
  ```bash
  sha256sum dist/* > dist/SHA256SUMS.txt
  ```

---

## 3. Mobile Target (Capacitor — `mobile/`)

Mobile packaging bundles the prepared WASM web site plus `webclient/mobile-ui/` into `mobile/www` via `mobile/scripts/sync_web_assets.mjs` and wraps it with Capacitor (`mobile/capacitor.config.json`: `appId: org.openwyd.client`, `appName: OpenWyd`, `webDir: www`).

### 3.1 Prepare Web Site & Sync into `mobile/www`

1. Ensure the prepared web site exists at `webclient/client-wasm/build/site` (containing `index.html`, `startup_harness.html`, tiered bundles, `tiered_asset_manifest.json`, and `wydm-ui/`). Omitting `--loading-art` lets `prepare_pages_site.py` convert `v769ClientRelease/UI/newtitle.wyt` automatically:
   ```bash
   python3 webclient/client-wasm/tools/prepare_pages_site.py \
     --link-dir webclient/client-wasm/build/link \
     --out-dir webclient/client-wasm/build/site \
     --max-bytes 2800000000
   ```
   *(Or extract `/usr/share/nginx/html` from the verified `openwyd-web` release image.)*
2. Verify sync guard test:
   ```bash
   node --test mobile/test/sync.test.mjs
   ```
3. Install Capacitor dependencies and sync web + mobile UI assets:
   ```bash
   cd mobile
   npm install   # use `npm ci` only when a package-lock.json is committed in release CI
   npm run sync:web   # copies prepared site + webclient/mobile-ui -> mobile/www
   ```
4. Initialize native project directories (first time on a build host) and sync plugins/assets:
   ```bash
   # Android (Linux/macOS/Windows with JDK 17 + Android SDK)
   npx cap add android   # only once if mobile/android does not yet exist
   npm run cap:sync

   # iOS (macOS with Xcode + CocoaPods/SPM)
   npx cap add ios       # only once if mobile/ios does not yet exist
   npm run cap:sync
   ```

### 3.2 Capacitor Hardening Verification (`mobile/capacitor.config.json`)

Confirm before release signing:
- [ ] `server.androidScheme == "https"` and `server.cleartext == false` (no plaintext HTTP/WS allowed).
- [ ] `android.allowMixedContent == false` and `android.webContentsDebuggingEnabled == false` (WebView DevTools disabled in release).
- [ ] `ios.contentInset == "never"`, `ios.preferredContentMode == "mobile"`, `ios.limitsNavigationsToAppBoundDomains == true`.
- [ ] `plugins.ScreenOrientation.defaultOrientation == "landscape"`.
- [ ] `backgroundColor == "#000000"` on both Android and iOS (prevents white flash on launch).

### 3.3 Android Build & Release Signing (APK / AAB)

- [ ] Open in Android Studio (`npm run android:open`) or build headless via Gradle:
  ```bash
  cd mobile/android
  ./gradlew bundleRelease    # Play Store AAB: app/build/outputs/bundle/release/app-release.aab
  ./gradlew assembleRelease  # Direct APK:     app/build/outputs/apk/release/app-release.apk
  ```
- [ ] Configure release signing with a hardware-backed or CI-vaulted keystore (`OPENWYD_ANDROID_KEYSTORE`, `KEY_ALIAS`, `KEYSTORE_PASSWORD`, `KEY_PASSWORD`) — **never** ship a debug-signed APK/AAB.
- [ ] Verify APK/AAB signature:
  ```bash
  apksigner verify --verbose app/build/outputs/apk/release/app-release.apk
  jarsigner -verify -verbose -certs app/build/outputs/bundle/release/app-release.aab
  ```
- [ ] Confirm `OPENWYD_GATEWAY_ALLOWED_ORIGINS` on production server includes `https://localhost` (Capacitor Android default origin when `androidScheme: "https"`) or configure `server.hostname` to your production domain.

### 3.4 iOS Build & Release Signing (IPA / Xcode)

- [ ] On macOS with Xcode installed, run `npm run ios:open`.
- [ ] Configure `Info.plist`:
  - Add production game domain (and `capacitor://localhost` if local bundle) to `WKAppBoundDomains` (required because `limitsNavigationsToAppBoundDomains: true`).
  - Lock supported interface orientations to `UIInterfaceOrientationLandscapeLeft` and `UIInterfaceOrientationLandscapeRight`.
  - Verify App Transport Security (`NSAppTransportSecurity`) has **no** `NSAllowsArbitraryLoads: true` exception.
- [ ] Select Team, Apple Distribution certificate, and App Store / Ad-Hoc provisioning profile for bundle ID `org.openwyd.client`.
- [ ] Product -> Archive -> Validate App -> Distribute App (App Store Connect / TestFlight) or `xcodebuild archive` + `xcodebuild -exportArchive`.
- [ ] Confirm `OPENWYD_GATEWAY_ALLOWED_ORIGINS` on production server includes `capacitor://localhost` (or your configured Capacitor iOS scheme/hostname).

### 3.5 Physical Device Runtime Verification (Android + iOS)

- [ ] **Tiered cold boot**: `?assetMode=tiered` downloads `tier0_boot` (`<= 45 MiB` Br) first, enters Login/SelectChar without requesting monolithic bundle, then streams `tier1_armia` and `tier2_ondemand` with zero GL errors.
- [ ] **WSS certificate validation**: Connects over `wss://<prod-domain>/ws` with CA-trusted cert (no self-signed bypass); reconnect banner triggers exponential backoff (`500ms -> 1000ms -> ...`) when toggling Airplane Mode and clears automatically on recovery.
- [ ] **Safe-area & landscape layout**: Notch/Dynamic Island and home-indicator safe-area insets do not clip the WYD M top dock, HP/MP frame, virtual joystick, or skill wheel.
- [ ] **Multi-touch & HUD isolation**: Simultaneous joystick movement + skill wheel cast + preset switch (`0 -> 1 -> 2`) produces zero click-through to the 3D canvas (`hudMouseLeak == 0`).
- [ ] **Soft keyboard & CJK/PT/EN IME**: Focusing chat or WYD M panel inputs brings up the OS soft keyboard cleanly without clobbering mid-composition text or locking canvas controls on dismiss.

---

## 4. Release Sign-Off & Rollback Reference

- [ ] Tag release in Git (`git tag -a vX.Y.Z -m "Release vX.Y.Z"`).
- [ ] Archive build artifacts + `SHA256SUMS.txt` + Go-Live Readiness Report (`docs/research/12-launch-readiness-report.md`).
- [ ] Take a verified pre-release PostgreSQL backup (`bash deploy/scripts/compose_ops.sh --mode prod backup`) before rolling out any server update.
- [ ] If any post-deploy health check or live smoke fails, follow the rollback procedure in `docs/linux-docker.md` §6.2 (sequential `stop -t 30 tmsrv` -> `stop -t 30 dbsrv` -> revert tag -> rebuild/restore if schema changed -> `compose_ops.sh --mode prod health`).
