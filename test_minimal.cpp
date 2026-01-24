// ABSOLUTE MINIMUM TEST - No TFT_eSPI library!
// Just raw GPIO to prove hardware works
// If this crashes, it's 100% hardware/power issue

#include <Arduino.h>

#define LCD_BL  14  // Backlight

void setup() {
    Serial.begin(115200);
    delay(2000);  // Wait for serial
    
    Serial.println("\n\n======================");
    Serial.println("MINIMUM HARDWARE TEST");
    Serial.println("No libraries, just GPIO");
    Serial.println("======================\n");
    
    // Just control backlight - simplest possible test
    pinMode(LCD_BL, OUTPUT);
    
    Serial.println("Backlight test starting...");
    Serial.println("Display should flash on/off if hardware OK");
    Serial.println("");
}

void loop() {
    Serial.println("Backlight ON");
    digitalWrite(LCD_BL, HIGH);
    delay(1000);
    
    Serial.println("Backlight OFF");
    digitalWrite(LCD_BL, LOW);
    delay(1000);
    
    Serial.println("Still running... (if you see this, code is NOT crashing)");
    Serial.println("");
}
