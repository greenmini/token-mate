param(
    [ValidateSet('OFF', 'IDLE', 'RUN', 'ASK', 'ERROR')]
    [string]$State = 'IDLE',

    [ValidatePattern('^[A-Za-z0-9 ]{1,12}$')]
    [string]$Name = 'CODEX',

    # Quota must be supplied only from a source you trust. '?' is the safe
    # default because Codex/ChatGPT account usage is not inferred locally.
    [ValidateScript({ $_ -eq '?' -or ($_ -match '^\d+$' -and [int]$_ -ge 0 -and [int]$_ -le 100) })]
    [string]$Quota = '?',

    [string]$Detail = '',
    [string]$BaseUrl = 'http://ai-status.local'
)

$body = @{
    name = $Name.ToUpperInvariant()
    quota = $Quota
    state = $State
    detail = $Detail
} | ConvertTo-Json -Compress

Invoke-RestMethod `
    -Uri "$($BaseUrl.TrimEnd('/'))/status" `
    -Method Post `
    -ContentType 'application/json' `
    -Body $body `
    -TimeoutSec 10
