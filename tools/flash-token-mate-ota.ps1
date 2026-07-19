param(
    [Parameter(Mandatory = $true)]
    [string]$DeviceIp,

    [string]$Password = ''
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$sketch = Join-Path $root 'ai_status_epd'
$secretFile = Join-Path $sketch 'secrets.h'
$arduinoCli = 'C:\Program Files\Arduino CLI\arduino-cli.exe'
$espOta = "$env:LOCALAPPDATA\Arduino15\packages\esp32\hardware\esp32\3.2.0\tools\espota.exe"

if (-not $Password) {
    if (-not (Test-Path -LiteralPath $secretFile)) {
        throw 'Missing ai_status_epd\secrets.h. Copy secrets.example.h and set the OTA password first.'
    }
    $match = [regex]::Match((Get-Content -LiteralPath $secretFile -Raw),
        'TOKEN_MATE_OTA_PASSWORD\s+"([^"]+)"')
    if (-not $match.Success) { throw 'Could not read TOKEN_MATE_OTA_PASSWORD from secrets.h.' }
    $Password = $match.Groups[1].Value
}

if (-not (Test-Path -LiteralPath $arduinoCli)) { throw 'Arduino CLI was not found.' }
if (-not (Test-Path -LiteralPath $espOta)) { throw 'ESP32 OTA uploader was not found.' }

$buildPath = Join-Path $env:TEMP 'token-mate-ota-build'
& $arduinoCli compile --fqbn esp32:esp32:esp32c3 --build-path $buildPath $sketch
if ($LASTEXITCODE -ne 0) { throw 'Firmware compilation failed.' }

$image = Join-Path $buildPath 'ai_status_epd.ino.bin'
if (-not (Test-Path -LiteralPath $image)) { throw 'OTA image was not produced.' }
& $espOta -i $DeviceIp -a $Password -f $image -r -t 30
if ($LASTEXITCODE -ne 0) { throw 'Wi-Fi upload failed.' }

Write-Host "OTA complete: $DeviceIp"
