# TOKEN MATE

TOKEN MATE is an ESP32-C3 e-paper Codex status display. It shows Codex task state, current usage-window balance, reset credits, Wi-Fi state, and quota exhaustion status on a small 2.13-inch e-paper screen.

This repository contains:

- `ai_status_epd/` - Arduino firmware for the ESP32-C3 e-paper display.
- `tools/` - local helper scripts for reporting status and OTA flashing.
- `skills/token-mate-setup/` - a distributable Codex skill for pairing, diagnosing, installing sync, testing, and OTA updating TOKEN MATE.

## Install the Codex skill

Clone or download this repository, then copy the skill folder into your Codex skills directory:

```powershell
$target = "$env:USERPROFILE\.codex\skills\token-mate-setup"
New-Item -ItemType Directory -Force -Path (Split-Path $target) | Out-Null
Copy-Item -Recurse -Force ".\skills\token-mate-setup" $target
```

Restart Codex so the skill is discovered.

## First-time Wi-Fi pairing

Power on the display. If it is not already paired, connect your phone or computer to:

```text
Wi-Fi: token mate
Password: 88888888
Setup page: http://192.168.4.1/
```

Open the setup page, scan for nearby 2.4 GHz Wi-Fi networks, choose your network, enter its password, and save.

If a paired device is moved away from its saved Wi-Fi, it automatically reopens the `token mate` setup hotspot after one minute offline while continuing to retry the saved network.

## Connected device admin

After pairing succeeds, open the device LAN address, for example:

```text
http://192.168.0.59/
```

The connected admin page shows device health, Wi-Fi RSSI, current display state, quota labels, and reset credits.

It also supports uploading a sleep background. Choose any ordinary image file in the browser; the page converts it locally to a 1-bit `122x250` controller bitmap before uploading it to the ESP32. The tested hardware exposes a reliable top-left `104x212` visible area, which the built-in status layouts use as their safe region. The image is stored on the device and appears after 10 minutes of idle state. Use "Preview on screen" to test it immediately, or "Delete background" to restore the built-in sleep screen.

## Use the skill

From the skill folder:

```powershell
.\scripts\token-mate.ps1 -Action Discover
.\scripts\token-mate.ps1 -Action Verify
.\scripts\token-mate.ps1 -Action InstallSync
.\scripts\token-mate.ps1 -Action RestartSync
```

Use `-Action Test` only when you are okay with temporarily changing the screen.

Use `-Action Ota -FirmwareRoot <path-to-this-repo>` when the device is online and `ai_status_epd\secrets.h` exists locally.

## Current Codex usage display

Codex usage rules are dynamic. TOKEN MATE does not hard-code `5H + WEEK`.

It maps the current Usage API like this:

- `rate_limit.primary_window` -> main row, with labels such as `5H`, `7D`, or `1MO`.
- `rate_limit.secondary_window` -> second row when available.
- If there is no secondary window, the second row shows reset credits as `RST <count>`.
- Flexible credits are read from `credits`, but the display does not imply credits are available unless the API says `has_credits`.

Example:

```text
7D 95%
RST 3
```

## Privacy

The sync service reads only the OAuth fields needed from local `auth.json` to call the Codex usage endpoint. It does not read or upload prompts, replies, API keys, Wi-Fi passwords, or session text.

Hooks send only status enums such as `RUN`, `IDLE`, `ASK`, and `ERROR` to the LAN display.

Do not expose the device HTTP or OTA ports directly to the internet.
