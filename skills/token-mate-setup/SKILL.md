---
name: token-mate-setup
description: Install, pair, diagnose, sync, and update a TOKEN MATE ESP32 e-paper Codex status display. Use when setting up the hardware, Wi-Fi pairing, finding the device on LAN, installing the local Codex quota/status background service and hooks, testing the screen, or flashing firmware over OTA.
---

# TOKEN MATE setup

Use `scripts/token-mate.ps1` as the deterministic entry point. Never print OAuth tokens, API keys, Wi-Fi passwords, or OTA passwords.

## Quick workflow

1. Run discovery:

   ```powershell
   .\scripts\token-mate.ps1 -Action Discover
   ```

2. If no device is found, tell the user to connect to the setup hotspot:

   - Wi-Fi: `token mate`
   - Password: `88888888`
   - Browser: `http://192.168.4.1/`
   - Choose the user's 2.4 GHz Wi-Fi from the scan list.

3. Verify after pairing:

   ```powershell
   .\scripts\token-mate.ps1 -Action Verify
   ```

4. Install local Codex sync only when the user asks:

   ```powershell
   .\scripts\token-mate.ps1 -Action InstallSync
   ```

   This copies the local quota service and hook scripts into `$HOME\.codex`. It reads only authorized OAuth fields from `auth.json` to call the Codex usage endpoint and posts only state/quota enums to the LAN display.

5. Restart the sync service:

   ```powershell
   .\scripts\token-mate.ps1 -Action RestartSync
   ```

6. Use screen tests only with user approval because they temporarily change the e-paper display:

   ```powershell
   .\scripts\token-mate.ps1 -Action Test
   ```

7. Use OTA only when the firmware project exists locally and `ai_status_epd\secrets.h` is present:

   ```powershell
   .\scripts\token-mate.ps1 -Action Ota -FirmwareRoot <project-root>
   ```

## Current usage rule mapping

Codex usage rules are dynamic. Prefer the Usage API fields over hard-coded assumptions:

- `rate_limit.primary_window` -> main quota row. Label from `limit_window_seconds`, such as `5H`, `7D`, or `1MO`.
- `rate_limit.secondary_window` -> second quota row when present.
- If no secondary window is present, show reset credits instead: label `RST`, value from `rate_limit_reset_credits.available_count`.
- `credits` may exist for flexible overage credits. Do not infer paid availability when `credits.has_credits` is false.

## Privacy guardrails

- Do not read prompts, replies, API keys, or session text.
- Do not upload local auth files or Wi-Fi credentials.
- Hooks must send only state enums (`RUN`, `IDLE`, `ASK`, `ERROR`) and preserve quota fields from the device.
- The background service must keep all errors local and silent so display outages never interrupt Codex work.
