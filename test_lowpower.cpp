// LOW POWER VERSION - For weak USB power supplies
// Dims backlight to 30% using PWM to reduce current draw

#include <SPI.h>
#include <TFT_eSPI.h>

TFT_eSPI tft = TFT_eSPI();

#define LCD_BL  14  // Backlight
#define LCD_BL_PWM_CHANNEL 0
#define LCD_BL_PWM_FREQ 5000
#define LCD_BL_PWM_RESOLUTION 8

// 30% brightness = 77 out of 255
#define BRIGHTNESS 77  

void setup() {
    Serial.begin(115200);
    delay(1000);
    
    Serial.println("\n=== LOW POWER TEST ===");
    Serial.println("Backlight dimmed to 30% to save power");
    Serial.println("Slower refresh to reduce current spikes");
    
    // PWM backlight control for lower power
    pinMode(LCD_BL, OUTPUT);
    ledcSetup(LCD_BL_PWM_CHANNEL, LCD_BL_PWM_FREQ, LCD_BL_PWM_RESOLUTION);
    ledcAttachPin(LCD_BL, LCD_BL_PWM_CHANNEL);
    ledcWrite(LCD_BL_PWM_CHANNEL, 0);  // Start OFF
    
    Serial.println("Backlight configured (PWM, 30%)");
    
    // Very slow SPI to reduce current spikes
    SPI.begin(10, -1, 13, 12);
    SPI.setFrequency(10000000);  // 10MHz - very conservative
    Serial.println("SPI: 10MHz (slow to save power)");
    
    // Init display
    tft.init();
    delay(200);
    tft.setRotation(0);
    
    Serial.println("Display initialized");
    Serial.println("Drawing blue screen...");
    
    // Draw BEFORE turning on backlight
    tft.fillScreen(TFT_BLUE);
    delay(200);
    
    // Fade in backlight slowly
    Serial.println("Fading in backlight...");
    for (int i = 0; i <= BRIGHTNESS; i++) {
        ledcWrite(LCD_BL_PWM_CHANNEL, i);
        delay(10);  // Slow fade = less current spike
    }
    
    Serial.println("Backlight ON at 30%");
    Serial.println("Display should be DIM BLUE (dark but visible)");
    Serial.println("If this works, power issue is confirmed!");
}

void loop() {
    // Very slow color cycling to minimize current draw
    
    Serial.println("RED (dim)");
    tft.fillScreen(TFT_RED);
    delay(3000);  // Longer delays = less power
    
    Serial.println("GREEN (dim)");
    tft.fillScreen(TFT_GREEN);
    delay(3000);
    
    Serial.println("BLUE (dim)");
    tft.fillScreen(TFT_BLUE);
    delay(3000);
    
    Serial.println("Still running... (no crashes = power fix works!)");
}
