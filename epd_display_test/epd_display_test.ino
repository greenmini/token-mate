// ESP32-C3 e-paper display smoke test
//
// Board wiring (from the supplied pinout):
//   EPD_CS   GPIO3       EPD_DC    GPIO4
//   EPD_RES  GPIO5       EPD_BUSY  GPIO8
//   EPD_CLK  GPIO6       EPD_MOSI  GPIO7
//
// Library Manager dependencies:
//   - GxEPD2
//   - Adafruit GFX Library

#include <GxEPD2_BW.h>
#include <Fonts/FreeMonoBold12pt7b.h>

constexpr uint8_t EPD_CS   = 3;
constexpr uint8_t EPD_DC   = 4;
constexpr uint8_t EPD_RST  = 5;
constexpr uint8_t EPD_BUSY = 8;
constexpr uint8_t EPD_SCK  = 6;
constexpr uint8_t EPD_MOSI = 7;

// The supplied table does not state the panel controller or resolution. This is
// the common 2.13-inch, 122 x 250, black-and-white GDEY0213B74 panel. If the
// image is garbled, select the exact panel class from GxEPD2_Example.ino here.
using Panel = GxEPD2_213_B74;
GxEPD2_BW<Panel, Panel::HEIGHT> display(Panel(EPD_CS, EPD_DC, EPD_RST, EPD_BUSY));

void drawTestPattern()
{
  display.setRotation(1); // Landscape; 250 x 122 on the selected panel.
  display.setFullWindow();
  display.firstPage();
  do
  {
    display.fillScreen(GxEPD_WHITE);
    display.drawRect(0, 0, display.width(), display.height(), GxEPD_BLACK);

    display.setTextColor(GxEPD_BLACK);
    display.setFont(&FreeMonoBold12pt7b);
    display.setCursor(12, 31);
    display.print("EPD OK");

    display.setFont();
    display.setCursor(12, 52);
    display.print("ESP32-C3 display test");
    display.setCursor(12, 68);
    display.print("SPI: 6/7  CS:3 DC:4");
    display.setCursor(12, 84);
    display.print("RST:5 BUSY:8");

    // Visual checks for black/white levels and SPI drawing integrity.
    for (int x = 12; x < display.width() - 12; x += 16)
    {
      display.fillRect(x, 96, 8, 14, GxEPD_BLACK);
    }
  }
  while (display.nextPage()); // A complete refresh follows this call.
}

void setup()
{
  Serial.begin(115200);
  delay(300);
  Serial.println("Starting e-paper display test");

  // ESP32-C3 GPIO matrix allows the SPI bus to use the board's routed pins.
  SPI.begin(EPD_SCK, -1, EPD_MOSI, EPD_CS);
  display.init(115200, true, 50, false);
  drawTestPattern();
  display.hibernate(); // Keeps the static e-paper image while reducing power.
  Serial.println("Display update complete");
}

void loop()
{
  // E-paper retains the test pattern; no repeated refresh is necessary.
  delay(1000);
}
