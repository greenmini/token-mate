# AI 状态上报工具

`report-ai-status.ps1` 将状态推送到墨水屏。默认配额是 `?`，这表示未知，而不是零。

```powershell
.\tools\report-ai-status.ps1 -State RUN -Detail 'building firmware'
.\tools\report-ai-status.ps1 -State IDLE
.\tools\report-ai-status.ps1 -State RUN -Quota 75
```

只有在 `75` 来自已授权、可验证的来源时才传入 `-Quota 75`。当前系统的额度服务会在本机读取授权的 `auth.json`，调用 Codex 使用量接口后推送 5 小时与周额度；不会读取会话正文。

用户级 Hook 位于 `C:\Users\ysq15\.codex\hooks.json`：它会在任务开始时发送 `RUN`、结束时发送 `IDLE`。首次生效前，在 Codex CLI 中运行 `/hooks` 并信任 `ai-status-epaper-hook.ps1`；它只会向局域网显示器发送状态枚举，不读取或上传对话内容。

`flash-token-mate-ota.ps1` 会编译并通过 Wi-Fi 刷写当前固件。使用前设备必须已经完成配网，并且本机存在 `ai_status_epd\secrets.h`。
