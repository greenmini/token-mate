param(
  [ValidateSet('Discover','Verify','PairingHelp','InstallSync','RestartSync','Status','Test','Ota')]
  [string] $Action = 'Discover',
  [string] $DeviceIp,
  [string] $FirmwareRoot,
  [string] $CodexHome = "$env:USERPROFILE\.codex"
)

$ErrorActionPreference = 'Stop'
$DisplayMac = '88-56-a6-5c-f4-6c'
$SkillRoot = Split-Path -Parent (Split-Path -Parent $PSCommandPath)

function Get-DeviceIp {
  param([string] $ProvidedIp)
  if ($ProvidedIp) { return $ProvidedIp }
  try {
    $line = (arp -a | Select-String $DisplayMac | Select-Object -First 1).Line
    if ($line -match '\b(\d{1,3}(?:\.\d{1,3}){3})\b') { return $Matches[1] }
  } catch {}
  return $null
}

function Get-BaseUrl {
  param([string] $ProvidedIp)
  $ip = Get-DeviceIp $ProvidedIp
  $candidates = @()
  if ($ip) { $candidates += "http://$ip" }
  $candidates += 'http://ai-status.local'
  foreach ($base in $candidates | Select-Object -Unique) {
    try {
      Invoke-RestMethod -Uri "$base/health" -TimeoutSec 5 | Out-Null
      return $base
    } catch {}
  }
  return $null
}

function Show-PairingHelp {
  [PSCustomObject]@{
    hotspot = 'token mate'
    password = '88888888'
    setup_url = 'http://192.168.4.1/'
    note = 'Connect to the setup hotspot, open the setup URL, scan Wi-Fi, and choose a 2.4 GHz network.'
  } | ConvertTo-Json -Depth 3
}

function Install-Sync {
  New-Item -ItemType Directory -Force -Path $CodexHome | Out-Null
  Copy-Item -LiteralPath (Join-Path $SkillRoot 'assets\ai-status-epaper-quota-service.mjs') -Destination (Join-Path $CodexHome 'ai-status-epaper-quota-service.mjs') -Force
  Copy-Item -LiteralPath (Join-Path $SkillRoot 'assets\ai-status-epaper-hook.ps1') -Destination (Join-Path $CodexHome 'ai-status-epaper-hook.ps1') -Force
  [PSCustomObject]@{
    installed = $true
    quota_service = Join-Path $CodexHome 'ai-status-epaper-quota-service.mjs'
    hook = Join-Path $CodexHome 'ai-status-epaper-hook.ps1'
    next = 'Run Action RestartSync. Then run /hooks in Codex CLI and trust ai-status-epaper-hook.ps1 if hooks are not already trusted.'
  } | ConvertTo-Json -Depth 3
}

function Restart-Sync {
  $service = Join-Path $CodexHome 'ai-status-epaper-quota-service.mjs'
  if (-not (Test-Path -LiteralPath $service)) { throw "Missing $service. Run InstallSync first." }
  Get-CimInstance Win32_Process |
    Where-Object { $_.Name -eq 'node.exe' -and $_.CommandLine -like '*ai-status-epaper-quota-service.mjs*' } |
    ForEach-Object { Stop-Process -Id $_.ProcessId -Force }
  Start-Process -FilePath 'C:\Program Files\nodejs\node.exe' -ArgumentList @($service) -WindowStyle Hidden
  [PSCustomObject]@{ restarted = $true; service = $service } | ConvertTo-Json -Depth 3
}

if ($Action -eq 'PairingHelp') { Show-PairingHelp; exit 0 }
if ($Action -eq 'InstallSync') { Install-Sync; exit 0 }
if ($Action -eq 'RestartSync') { Restart-Sync; exit 0 }

$base = Get-BaseUrl $DeviceIp
if (-not $base) {
  if ($Action -eq 'Discover') { Show-PairingHelp; exit 0 }
  throw 'TOKEN MATE not found on LAN.'
}

if ($Action -in @('Discover','Verify','Status')) {
  [PSCustomObject]@{
    base_url = $base
    health = Invoke-RestMethod -Uri "$base/health" -TimeoutSec 10
    status = Invoke-RestMethod -Uri "$base/status" -TimeoutSec 10
  } | ConvertTo-Json -Depth 5
  exit 0
}

if ($Action -eq 'Test') {
  $body = @{
    name = 'CODEX'
    quota = '95'
    weekly_quota = '?'
    quota_label = '7D'
    weekly_quota_label = 'RST'
    reset_count = '3'
    reset_5h = '13:18'
    state = 'IDLE'
    detail = 'skill test'
  } | ConvertTo-Json -Compress
  Invoke-RestMethod -Uri "$base/status" -Method Post -ContentType 'application/json' -Body $body -TimeoutSec 10
  exit 0
}

if ($Action -eq 'Ota') {
  if (-not $FirmwareRoot) { $FirmwareRoot = (Get-Location).Path }
  $ota = Join-Path $FirmwareRoot 'tools\flash-token-mate-ota.ps1'
  if (-not (Test-Path -LiteralPath $ota)) { throw "Missing OTA script: $ota" }
  $ip = ([Uri]$base).Host
  & $ota -DeviceIp $ip
  exit $LASTEXITCODE
}
