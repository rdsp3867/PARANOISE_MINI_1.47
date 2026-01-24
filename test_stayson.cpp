// STAYS ON VERSION - Never turns off backlight!
// No serial wait, no timeouts, no sleep

#include <SPI.h>
#include <TFT_eSPI.h>

TFT_eSPI tft = TFT_eSPI();

#define LCD_BL  14

void setup() {
    // NO delay for serial - start immediately!
    Serial.begin(115200);
    
    // Force backlight ON first (before anything else)
    pinMode(LCD_BL, OUTPUT);
    digitalWrite(LCD_BL, HIGH);
    
    Serial.println("\n=== STAYS ON TEST ===");
    
    // Init SPI
    SPI.begin(10, -1, 13, 12);
    SPI.setFrequency(27000000);
    
    // Init display
    tft.init();
    tft.setRotation(0);
    
    // Draw blue immediately
    tft.fillScreen(TFT_BLUE);
    
    Serial.println("BLUE - Backlight should STAY ON!");
}

void loop() {
    // Force backlight HIGH every loop (prevent anything from turning it off)
    digitalWrite(LCD_BL, HIGH);
    
    // Cycle colors slowly
    Serial.println("RED");
    tft.fillScreen(TFT_RED);
    delay(3000);
    
    digitalWrite(LCD_BL, HIGH);  // Force on again
    
    Serial.println("GREEN");
    tft.fillScreen(TFT_GREEN);
    delay(3000);
    
    digitalWrite(LCD_BL, HIGH);  // Force on again
    
    Serial.println("BLUE");
    tft.fillScreen(TFT_BLUE);
    delay(3000);
    
    digitalWrite(LCD_BL, HIGH);  // Force on again
    
    Serial.println("YELLOW");
    tft.fillScreen(TFT_YELLOW);
    delay(3000);
    
    // Keep forcing backlight on
    digitalWrite(LCD_BL, HIGH);
}
