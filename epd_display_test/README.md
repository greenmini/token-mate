# ESP32-C3 墨水屏显示验证

这个示例会在墨水屏上显示 `EPD OK`、接线信息、边框和黑白条纹。它只在上电时完整刷新一次，随后让屏幕休眠；图像仍会保持。

## 已使用的引脚

| 信号 | ESP32-C3 GPIO |
| --- | ---: |
| EPD_CS | 3 |
| EPD_DC | 4 |
| EPD_RES | 5 |
| EPD_CLK | 6 |
| EPD_MOSI | 7 |
| EPD_BUSY | 8 |

`GPIO13 (EPD_CS2)` 没有用于这个单色屏测试；它通常用于第二块屏或板上复用功能。

## Arduino IDE 操作

1. 安装开发板包 **esp32 by Espressif Systems**，选择实际的 ESP32-C3 板型（不确定时先试 `ESP32C3 Dev Module`）。
2. 在库管理器安装 **GxEPD2** 与 **Adafruit GFX Library**。
3. 打开 `epd_display_test.ino`，端口选择 `COM8`，上传。
4. 打开串口监视器（115200），应依次看到 `Starting...` 和 `Display update complete`。

## 如果屏幕没有正常显示

引脚表未包含屏幕型号、分辨率或驱动 IC；这些决定了 GxEPD2 的 `Panel` 类型。当前程序预设为常见的 `GxEPD2_213_B74`（2.13 英寸、122×250、黑白）。若只显示噪点、全白或图像错位，请提供屏幕背面标签/购买链接/丝印，我可以替换为准确的面板驱动。
