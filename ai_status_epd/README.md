# AI 鐘舵€佸ⅷ姘村睆鍥轰欢 v0.1

杩欐槸 ESP32-C3 澧ㄦ按灞忕殑鍙繍琛屽浐浠躲€傚畠浣跨敤 Wi鈥慒i 鎺ユ敹灞€鍩熺綉鐘舵€侊紝棣栨寮€鏈烘垨鑱旂綉澶辫触鏃跺紑鍚厤缃戦〉锛沀SB 涓插彛浠嶅彲鐢ㄤ簬鐑у綍涓庤皟璇曘€?
## 鐑у綍

鍦?Arduino IDE 瀹夎 **GxEPD2** 鍜?**Adafruit GFX Library**锛屽紑鍙戞澘閫夋嫨 `ESP32C3 Dev Module`锛屾墦寮€ `ai_status_epd.ino` 骞朵笂浼犺嚦璁惧銆?
闈㈡澘椹卞姩褰撳墠涓?`GxEPD2_213_B74`锛岄€傞厤甯歌 2.13 鑻卞 122脳250 榛戠櫧灞忋€傝嫢灞忓箷鑳岄潰鍨嬪彿涓嶅悓锛屽厛淇敼绋嬪簭寮€澶寸殑 `Panel` 绫诲瀷銆?
## 棣栨鑱旂綉

1. 璁惧浼氬湪灞忓箷涓婃樉绀?`WIFI SETUP`銆?2. 杩炴帴璁惧鐑偣 `token mate`銆?3. 杈撳叆鐑偣瀵嗙爜 `88888888`銆?4. 娴忚鍣ㄦ墦寮€ `http://192.168.4.1/`銆?5. 鐐瑰嚮鈥滄壂鎻忛檮杩?Wi鈥慒i鈥濓紝浠庡垪琛ㄤ腑閫夋嫨 2.4GHz Wi鈥慒i銆?6. 杈撳叆 Wi鈥慒i 瀵嗙爜骞朵繚瀛橈紝璁惧浼氳嚜鍔ㄩ噸鍚€?7. 璁惧鍔犲叆灞€鍩熺綉鍚庯紝閫氳繃 `http://ai-status.local/health` 纭鍦ㄧ嚎銆?
寤鸿鍦ㄩ娆＄儳褰曞悗淇敼鐑偣榛樿瀵嗙爜 `kApPassword` / `kApSsid`銆?
## Wi鈥慒i 閰嶅涓庢棤绾垮埛鏂?
璁惧棣栨鍚姩銆佹垨鏈兘杩炴帴宸蹭繚瀛樼綉缁滄椂锛屼細寤虹珛 `token mate` 閰嶇綉鐑偣銆傝繛鎺ョ儹鐐瑰悗锛屾祻瑙堝櫒閫氬父浼氳嚜鍔ㄨ繘鍏ラ厤缃〉锛涜嫢娌℃湁鑷姩寮瑰嚭锛岃闂换鎰忕綉鍧€鎴栨墦寮€ `http://192.168.4.1/` 鍗冲彲銆?
鍥轰欢宸插惎鐢ㄥ甫瀵嗙爜鐨?Arduino OTA锛屼富鏈哄悕涓?`token-mate.local`銆傜鏈夊瘑鐮佷繚瀛樺湪鏈満 `ai_status_epd/secrets.h`锛岃鏂囦欢宸茶 Git 蹇界暐锛涙ā鏉胯 `secrets.example.h`銆?
璁惧鍦ㄧ嚎鏃讹紝鍙棤绾垮埛鏂帮細

```powershell
.\tools\flash-token-mate-ota.ps1 -DeviceIp 192.168.0.59
```

璇蜂娇鐢ㄨ澶囧綋鍓?IP锛涘彲浠ラ€氳繃璺敱鍣?DHCP 鍒楄〃鎴?`http://ai-status.local/health` 纭銆侽TA 浠呭簲鍦ㄥ彲淇′换鐨勫眬鍩熺綉鍐呬娇鐢ㄣ€?
## 鎺ㄩ€佺姸鎬?
```powershell
$body = @{ name = 'CODEX'; quota = 75; weekly_quota = 51; reset_5h = '01:58'; state = 'RUN'; detail = 'indexing files' } | ConvertTo-Json -Compress
Invoke-RestMethod -Uri http://ai-status.local/status -Method Post -ContentType 'application/json' -Body $body
```

鍙敤鐘舵€佷负 `OFF`銆乣IDLE`銆乣RUN`銆乣ASK`銆乣ERROR`锛沗quota` 涓?`weekly_quota` 涓?`0..100` 鎴栧瓧绗︿覆 `?`銆?
涓插彛鍗忚淇濇寔鍏煎锛歚AI|CODEX|75|RUN`锛屼互鎹㈣缁撴潫銆?
