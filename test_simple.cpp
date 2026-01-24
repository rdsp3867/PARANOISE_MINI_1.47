// ULTRA SIMPLE DISPLAY TEST
// No text, no radio, no complex features
// Just colors to prove display works

#include <SPI.h>
#include <TFT_eSPI.h>

TFT_eSPI tft = TFT_eSPI();

#define LCD_BL  14  // Backlight

void setup() {
    Serial.begin(115200);
    delay(1000);
    
    Serial.println("=== ULTRA SIMPLE TEST ===");
    Serial.println("Just showing solid colors - no crashes possible!");
    
    // Backlight control
    pinMode(LCD_BL, OUTPUT);
    digitalWrite(LCD_BL, LOW);  // OFF first
    
    // Manual SPI
    SPI.begin(10, -1, 13, 12);
    SPI.setFrequency(20000000);  // 20MHz - very conservative
    Serial.println("SPI: 20MHz");
    
    // Init display
    tft.init();
    delay(100);
    tft.setRotation(0);
    
    Serial.println("Display initialized");
    
    // Turn on backlight AFTER drawing
    tft.fillScreen(TFT_BLUE);
    delay(100);
    digitalWrite(LCD_BL, HIGH);
    
    Serial.println("BLUE - Backlight ON");
    Serial.println("Display should be SOLID BLUE now!");
    Serial.println("If you see this message, blue should be visible");
}

void loop() {
    // Cycle through colors forever
    // This will prove display stays working
    
    Serial.println("RED");
    tft.fillScreen(TFT_RED);
    delay(2000);
    
    Serial.println("GREEN");
    tft.fillScreen(TFT_GREEN);
    delay(2000);
    
    Serial.println("BLUE");
    tft.fillScreen(TFT_BLUE);
    delay(2000);
    
    Serial.println("YELLOW");
    tft.fillScreen(TFT_YELLOW);
    delay(2000);
    
    Serial.println("CYAN");
    tft.fillScreen(TFT_CYAN);
    delay(2000);
    
    Serial.println("MAGENTA");
    tft.fillScreen(TFT_MAGENTA);
    delay(2000);
    
    Serial.println("WHITE");
    tft.fillScreen(TFT_WHITE);
    delay(2000);
    
    Serial.println("BLACK");
    tft.fillScreen(TFT_BLACK);
    delay(2000);
    
    Serial.println("--- Cycle complete, starting again ---");
}
