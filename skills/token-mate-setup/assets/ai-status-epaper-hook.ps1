param(
  [Parameter(Mandatory = $true)]
  [ValidateSet('SessionStart', 'UserPromptSubmit', 'PreToolUse', 'PermissionRequest', 'Stop')]
  [string] $Event
)

# This hook intentionally ignores stdin: Codex may provide hook metadata there,
# but the display needs only an activity state, never prompt or reply content.
$state = switch ($Event) {
  'UserPromptSubmit' { 'RUN' }
  'PreToolUse'       { 'RUN' }
  'PermissionRequest'{ 'ASK' }
  default            { 'IDLE' }
}

function Get-DisplayUrl {
  foreach ($url in @('http://ai-status.local', 'http://192.168.0.59')) {
    try {
      Invoke-RestMethod -Uri "$url/health" -TimeoutSec 3 | Out-Null
      return $url
    } catch {}
  }
  return $null
}

try {
  $baseUrl = Get-DisplayUrl
  if (-not $baseUrl) { exit 0 }
  $current = Invoke-RestMethod -Uri "$baseUrl/status" -TimeoutSec 5
  $body = @{
    name         = if ($current.name) { $current.name } else { 'CODEX' }
    quota        = if ($null -ne $current.quota) { "$($current.quota)" } else { '?' }
    weekly_quota = if ($null -ne $current.weekly_quota) { "$($current.weekly_quota)" } else { '?' }
    quota_label  = if ($current.quota_label) { "$($current.quota_label)" } else { 'USE' }
    weekly_quota_label = if ($current.weekly_quota_label) { "$($current.weekly_quota_label)" } else { 'RST' }
    reset_count  = if ($current.reset_count) { "$($current.reset_count)" } else { '?' }
    reset_5h     = if ($current.reset_5h) { $current.reset_5h } else { '--:--' }
    state        = $state
    detail       = ''
  } | ConvertTo-Json -Compress
  Invoke-WebRequest -Uri "$baseUrl/status" -Method Post -ContentType 'application/json' -Body $body -TimeoutSec 8 | Out-Null
} catch {
  # A display outage must never interrupt or delay a Codex task.
}
