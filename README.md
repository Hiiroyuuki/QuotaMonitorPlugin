# AI Quota Monitor — TrafficMonitor V1.86 Plugin

Displays API quota, balance, and usage for **Claude Code**, **OpenAI Codex**, and **DeepSeek** in the Windows taskbar via [TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor).

## Installation

1. Copy `QuotaMonitorPlugin.dll` to the TrafficMonitor `plugins\` folder (e.g. `C:\Program Files\TrafficMonitor\plugins\`).
2. **Do NOT copy `libwinpthread-1.dll`** — it is not needed (statically linked).
3. Restart TrafficMonitor.
4. Right-click the TrafficMonitor taskbar window → **Display Settings** → check the slots you want (AI Quota Slot 01 through AI Quota Slot 08).
5. Right-click any "AI Quota" item → **AI Quota Monitor Options…** to configure.

## Quick Start

| To monitor | Set Provider to | Requires |
|---|---|---|
| Claude Code (OAuth) | Claude Code | `claude login` completed once |
| OpenAI Codex (OAuth) | OpenAI Codex | `codex login` completed once |
| DeepSeek (API Key) | DeepSeek | API key from [platform.deepseek.com](https://platform.deepseek.com) |

The plugin **never** stores your OAuth tokens or API keys in plaintext. DeepSeek API keys are encrypted with Windows DPAPI. OAuth tokens are read from the CLI's own credential files at query time and never persisted.

## Build

| Arch | Script | Toolchain | Output |
|---|---|---|---|
| x86 (32-bit) | `bash build32-quota.sh` | MSYS2 mingw32 | `QuotaMonitorPlugin.dll` |
| x64 (64-bit) | `bash build64-quota.sh` | MSYS2 mingw64 | `QuotaMonitorPlugin_x64.dll` |

Or via CMake:
```bash
mkdir build && cd build
cmake .. -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build .
```

## Slot Configuration

Each of the 8 slots is independently configurable via the settings dialog:

- **Enable/Disable** — disabled slots show "not configured"
- **Display name** — used in the settings list only
- **Provider** — Claude Code, OpenAI Codex, or DeepSeek
- **Metric** — which value to display (auto, short window, long window, CNY/USD balance, granted, topped-up)
- **Refresh interval** — 0, 1, 5, 15, 30, 60, 120, 360, 720, or 1440 minutes (0 = manual only)

Click any slot item in the taskbar to force an immediate refresh.

## Display Format

| Provider | Example Value | Kind |
|---|---|---|
| Claude | `5h 62% reset 14:30` | Subscription quota |
| OpenAI | `5h 23%` | Subscription quota |
| DeepSeek | `¥110.00` | Account balance |

Hover for full details in the tooltip: provider, window/currency, reset time, last update, cache status.

### Error States

| Value Shown | Status Color | Status |
|---|---|---|
| `refreshing` | Gray | Loading (first query) |
| `stale` | Amber | Cache expired, last value kept |
| `unauthorized` | Red | 401/403 — needs re-login or key fix |
| `expired` | Red | OAuth session expired |
| `rate-limited` | Orange | 429 — wait |
| `net-error` | Red | Network unreachable |
| `api-error` | Red | Response format changed |

## Security

- **OAuth tokens**: read from `%USERPROFILE%\.claude\.credentials.json` / `%USERPROFILE%\.codex\auth.json` at query time only. Never stored, logged, or displayed.
- **DeepSeek API key**: encrypted with Windows DPAPI (`CryptProtectData`, machine-scoped), base64-encoded, stored in `AIQuotaMonitor.ini` under `[SecureKeys]`.
- **Logs**: only provider name, HTTP status code, timestamp, and sanitized error category. No tokens, headers, email addresses, or response bodies.
- **Settings dialog**: DeepSeek key field is password-masked. "Clear Key" removes the DPAPI entry.
- **Reset/delete**: clears only plugin slot config; never touches Codex or Claude CLI credential files.

## Compatibility

- **Target**: TrafficMonitor V1.86 / Plugin API Version 7
- **Windows**: 7 SP1+ (32-bit DLL) or 64-bit Windows (x64 DLL)
- **Compilers**: MSYS2 mingw32-g++ 15.2.0+ (i686) / mingw64-g++ (x86_64), C++17
- **Dependencies**: Windows system DLLs only (KERNEL32, USER32, GDI32, WINHTTP, CRYPT32)

## Completed / Not Yet Completed

### ✅ Completed

- 8 fixed-slot architecture with stable alphanumeric IDs
- Three providers: Claude (OAuth), OpenAI Codex (OAuth), DeepSeek (API Key)
- Native TrafficMonitor rendering (label + value columns, no custom draw)
- Background RefreshScheduler with provider-level deduplication
- Per-slot metric selection (auto, short window, long window, CNY/USD/granted/topped)
- Full settings dialog (slot list, enable, provider, metric, interval, status, key management)
- DeepSeek API key DPAPI encryption
- Left-click = manual refresh, right-click = host menu passthrough
- No OAuth tokens, API keys, or Authorization headers in config, tooltip, or logs
- Comprehensive test harness (38 assertions covering enumeration, states, mouse, dedup, security)
- x86 (32-bit) and x64 build scripts

### ❌ Requires Verification

- **OpenAI Codex `wham/usage` exact JSON field names** — based on CodexBar docs (UNVERIFIED-CODEBAR). Run: `curl -H "Authorization: Bearer $(jq -r .tokens.access_token ~/.codex/auth.json)" https://chatgpt.com/backend-api/wham/usage` and update `OpenAICodexQuotaProvider::ParseWindow()`.
- **Claude OAuth `api/oauth/usage` live response** — schema from PR #203 (cross-verified). Run: `curl -H "Authorization: Bearer $(jq -r .claudeAiOauth.accessToken ~/.claude/.credentials.json)" -H "anthropic-beta: oauth-2025-04-20" https://api.anthropic.com/api/oauth/usage`

### Manual Acceptance Steps

1. Build with `bash build32-quota.sh` (or `build64-quota.sh` for x64 TrafficMonitor).
2. Copy DLL → TrafficMonitor `plugins\`.
3. Restart TrafficMonitor, enable slots in Display Settings.
4. Right-click → Options → configure a Claude slot (if `claude login` done).
5. Verify taskbar shows `Claude 5h XX%`.
6. Click the slot → verify it refreshes.
7. Hover → verify tooltip has full detail.
8. Verify no tokens in `AIQuotaMonitor.ini` (open with Notepad).
9. Run `test_harness.exe` → verify all 38 tests pass.
