/*
 * PARANOISE - Paranormal Investigation Suite
 * Waveshare ESP32-S3 1.47" Touch LCD
 *
 * Features:
 * 1. Paranoise - Spirit Box
 * 2. Mimic - EVP Recorder
 * 3. Tarot - Card Reader
 * 4. Settings
 *
 * Colors: White, Black, Teal
 */

#include <Arduino.h>
#include <lvgl.h>
#include <Arduino_GFX_Library.h>
#include <Wire.h>
#include <SD_MMC.h>
#include <FS.h>
#include <driver/i2s.h>
#include "esp_lcd_touch_axs5106l.h"
#include "SI4703.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"

// SI4703 FM Radio reset pin
#define SI4703_RST 9

// ============== PIN DEFINITIONS ==============
#define GFX_BL    46
#define LCD_DC    45
#define LCD_CS    21
#define LCD_SCK   38
#define LCD_MOSI  39
#define LCD_RST   40

#define TOUCH_SDA 42
#define TOUCH_SCL 41
#define TOUCH_RST 47
#define TOUCH_INT 48

#define SCREEN_WIDTH  172
#define SCREEN_HEIGHT 320

// ============== AUDIO INPUT (Dual MAX9814 Mics) ==============
#define MIC_LEFT_PIN   4   // Left channel ADC
#define MIC_RIGHT_PIN  5   // Right channel ADC
#define SAMPLE_RATE    8000  // 8kHz sample rate for EVP
#define AUDIO_BUFFER_SIZE 512

// ============== SD CARD (SD_MMC - onboard TF slot) ==============
// From schematic: CLK=16, CMD=15, D0=17, D1=18, D2=13, D3=14
#define SD_MMC_CLK  16
#define SD_MMC_CMD  15
#define SD_MMC_D0   17
bool sdCardPresent = false;

// ============== I2S AUDIO OUTPUT (for EVP playback) ==============
#define I2S_BCLK  1   // Bit clock
#define I2S_LRC   2   // Left/Right clock (Word Select)
#define I2S_DOUT  3   // Data out
#define I2S_PORT  I2S_NUM_0
#define PLAYBACK_SAMPLE_RATE 8000
#define I2S_BUFFER_SIZE 512
bool i2sInitialized = false;

// ============== COLORS (White, Black, Teal, Chrome) ==============
#define COLOR_BLACK   lv_color_hex(0x000000)
#define COLOR_WHITE   lv_color_hex(0xFFFFFF)
#define COLOR_TEAL    lv_color_hex(0x00CED1)
#define COLOR_DIM     lv_color_hex(0x888888)  // Lighter gray for visibility
#define COLOR_DARK    lv_color_hex(0x2a2a2a)
// Chrome effect colors - high contrast mirror shine
#define COLOR_CHROME_PEAK   lv_color_hex(0xFFFFFF)  // Pure white highlight
#define COLOR_CHROME_BRIGHT lv_color_hex(0xE0E0E0)  // Bright reflection
#define COLOR_CHROME_MID    lv_color_hex(0x909090)  // Mid chrome
#define COLOR_CHROME_DARK   lv_color_hex(0x484848)  // Dark reflection
#define COLOR_CHROME_SHADOW lv_color_hex(0x202020)  // Deep shadow
#define COLOR_CHROME_EDGE   lv_color_hex(0x606060)  // Edge highlight

// ============== DISPLAY SETUP ==============
Arduino_DataBus *bus = new Arduino_ESP32SPI(LCD_DC, LCD_CS, LCD_SCK, LCD_MOSI);
Arduino_GFX *gfx = new Arduino_ST7789(
    bus, LCD_RST, 0, false,
    172, 320, 34, 0, 34, 0
);

// ============== FM RADIO (SI4703) ==============
SI4703 radio(&Wire, SI4703_RST, TOUCH_SDA);  // RST=9, SDIO=42 (shared with I2C)
bool radioInitialized = false;

// ============== LVGL ==============
static lv_disp_draw_buf_t draw_buf;
static lv_color_t buf[SCREEN_WIDTH * 40];

// ============== SCREENS ==============
lv_obj_t *splash_screen;
lv_obj_t *menu_screen;
lv_obj_t *paranoise_screen;
lv_obj_t *mimic_screen;
lv_obj_t *tarot_screen;
lv_obj_t *settings_screen;

// ============== GHOST SPLASH ==============
lv_obj_t *ghost_fill_arc;
lv_obj_t *loading_label;
int loading_progress = 0;

// ============== SPIRIT BOX STATE ==============
bool spiritBoxRunning = false;
bool sweepForward = true;
float currentFreq = 88.0;
const float FM_MIN = 88.0;
const float FM_MAX = 108.0;
const float STEP_SIZE = 0.2;  // 200kHz steps - bigger jumps, punchier
const float FLUTTER_RANGE = 0.05;  // ±50kHz flutter

// Sweep speeds in ms - wide range from rapid to slow
const int SWEEP_SPEEDS[] = {25, 50, 75, 100, 150, 200, 300};
const char* SPEED_LABELS[] = {"25", "50", "75", "100", "150", "200", "300"};
int currentSpeedIndex = 2;  // Default 75ms
const int NUM_SPEEDS = 7;
unsigned long lastSweepTime = 0;

// Spirit Box UI elements
lv_obj_t *freq_label;
lv_obj_t *freq_decimal_label;
lv_obj_t *sweep_bar;
lv_obj_t *signal_bar;
lv_obj_t *direction_label;
lv_obj_t *speed_label;
lv_obj_t *start_btn;
lv_obj_t *start_label;
lv_timer_t *sweep_timer = NULL;

// Chrome spinner elements
lv_obj_t *chrome_ring_container;
lv_obj_t *chrome_arcs[12];  // 12 segments for smoother chrome effect
lv_obj_t *chrome_freq_label;  // Frequency inside the spinner
lv_obj_t *chrome_mhz_label;   // MHz label inside spinner
int chrome_rotation = 0;
lv_timer_t *chrome_timer = NULL;

// Volume control (SI4703 uses 0-15)
uint8_t radioVolume = 8;  // 0-15 for SI4703
lv_obj_t *volume_arc;
lv_obj_t *volume_label;

// ============== MIMIC (EVP Recorder) STATE ==============
bool mimicRecording = false;
bool mimicPlayback = false;
bool noiseReductionEnabled = true;
unsigned long recordingStartTime = 0;
unsigned long recordingDuration = 0;

// Audio buffers
int16_t audioBufferLeft[AUDIO_BUFFER_SIZE];
int16_t audioBufferRight[AUDIO_BUFFER_SIZE];
int audioBufferIndex = 0;

// Waveform display
#define WAVEFORM_WIDTH 140
#define WAVEFORM_HEIGHT 60
int8_t waveformData[WAVEFORM_WIDTH];
int waveformIndex = 0;

// Anomaly detection
int16_t noiseFloor = 0;
int16_t anomalyThreshold = 500;  // Adjustable sensitivity
int anomalyCount = 0;
bool anomalyFlash = false;
unsigned long lastAnomalyTime = 0;

// Recording file handling
File recordingFile;
char currentFileName[32] = "";
int fileIndex = 0;
uint32_t bytesWritten = 0;

// Playback state
bool playerVisible = false;
bool isPlaying = false;
int currentPlaybackFile = 0;
int totalRecordings = 0;
char playbackFiles[20][32];  // Store up to 20 file names

// Player UI elements
lv_obj_t *player_panel;
lv_obj_t *player_filename_label;
lv_obj_t *player_play_btn;
lv_obj_t *player_prev_btn;
lv_obj_t *player_next_btn;
lv_obj_t *player_close_btn;
lv_obj_t *player_progress_bar;
lv_obj_t *player_status_label;
lv_obj_t *player_time_label;
lv_timer_t *player_anim_timer = NULL;
int player_progress = 0;

// Audio playback state
File playbackFile;
uint32_t playbackFileSize = 0;
uint32_t playbackPosition = 0;
uint32_t playbackDataStart = 44;  // WAV header size
bool playbackMono = false;
uint32_t playbackWavRate = 8000;
int16_t i2sStereoBuffer[I2S_BUFFER_SIZE * 2];  // For mono->stereo expansion
lv_timer_t *playback_timer = NULL;
int16_t playbackBuffer[I2S_BUFFER_SIZE];

// MIMIC UI elements
lv_obj_t *mimic_waveform_canvas;
lv_obj_t *mimic_time_label;
lv_obj_t *mimic_status_label;
lv_obj_t *mimic_anomaly_label;
lv_obj_t *mimic_rec_btn;
lv_obj_t *mimic_rec_label;
lv_obj_t *mimic_nr_btn;  // Noise reduction toggle
lv_timer_t *mimic_timer = NULL;

// ============== LCD INIT SEQUENCE ==============
void lcd_reg_init() {
    static const uint8_t init_operations[] = {
        BEGIN_WRITE,
        WRITE_COMMAND_8, 0x11,
        END_WRITE,
        DELAY, 120,
        BEGIN_WRITE,
        WRITE_C8_D16, 0xDF, 0x98, 0x53,
        WRITE_C8_D8, 0xB2, 0x23,
        WRITE_COMMAND_8, 0xB7, WRITE_BYTES, 4, 0x00, 0x47, 0x00, 0x6F,
        WRITE_COMMAND_8, 0xBB, WRITE_BYTES, 6, 0x1C, 0x1A, 0x55, 0x73, 0x63, 0xF0,
        WRITE_C8_D16, 0xC0, 0x44, 0xA4,
        WRITE_C8_D8, 0xC1, 0x16,
        WRITE_COMMAND_8, 0xC3, WRITE_BYTES, 8, 0x7D, 0x07, 0x14, 0x06, 0xCF, 0x71, 0x72, 0x77,
        WRITE_COMMAND_8, 0xC4, WRITE_BYTES, 12, 0x00, 0x00, 0xA0, 0x79, 0x0B, 0x0A, 0x16, 0x79, 0x0B, 0x0A, 0x16, 0x82,
        WRITE_COMMAND_8, 0xC8, WRITE_BYTES, 32, 0x3F, 0x32, 0x29, 0x29, 0x27, 0x2B, 0x27, 0x28, 0x28, 0x26, 0x25, 0x17, 0x12, 0x0D, 0x04, 0x00, 0x3F, 0x32, 0x29, 0x29, 0x27, 0x2B, 0x27, 0x28, 0x28, 0x26, 0x25, 0x17, 0x12, 0x0D, 0x04, 0x00,
        WRITE_COMMAND_8, 0xD0, WRITE_BYTES, 5, 0x04, 0x06, 0x6B, 0x0F, 0x00,
        WRITE_C8_D16, 0xD7, 0x00, 0x30,
        WRITE_C8_D8, 0xE6, 0x14,
        WRITE_C8_D8, 0xDE, 0x01,
        WRITE_COMMAND_8, 0xB7, WRITE_BYTES, 5, 0x03, 0x13, 0xEF, 0x35, 0x35,
        WRITE_COMMAND_8, 0xC1, WRITE_BYTES, 3, 0x14, 0x15, 0xC0,
        WRITE_C8_D16, 0xC2, 0x06, 0x3A,
        WRITE_C8_D16, 0xC4, 0x72, 0x12,
        WRITE_C8_D8, 0xBE, 0x00,
        WRITE_C8_D8, 0xDE, 0x02,
        WRITE_COMMAND_8, 0xE5, WRITE_BYTES, 3, 0x00, 0x02, 0x00,
        WRITE_COMMAND_8, 0xE5, WRITE_BYTES, 3, 0x01, 0x02, 0x00,
        WRITE_C8_D8, 0xDE, 0x00,
        WRITE_C8_D8, 0x35, 0x00,
        WRITE_C8_D8, 0x3A, 0x05,
        WRITE_COMMAND_8, 0x2A, WRITE_BYTES, 4, 0x00, 0x22, 0x00, 0xCD,
        WRITE_COMMAND_8, 0x2B, WRITE_BYTES, 4, 0x00, 0x00, 0x01, 0x3F,
        WRITE_C8_D8, 0xDE, 0x02,
        WRITE_COMMAND_8, 0xE5, WRITE_BYTES, 3, 0x00, 0x02, 0x00,
        WRITE_C8_D8, 0xDE, 0x00,
        WRITE_C8_D8, 0x36, 0x00,
        WRITE_COMMAND_8, 0x21,
        END_WRITE,
        DELAY, 10,
        BEGIN_WRITE,
        WRITE_COMMAND_8, 0x29,
        END_WRITE
    };
    bus->batchOperation(init_operations, sizeof(init_operations));
}

// ============== LVGL DISPLAY FLUSH ==============
void disp_flush(lv_disp_drv_t *disp_drv, const lv_area_t *area, lv_color_t *color_p) {
    uint32_t w = (area->x2 - area->x1 + 1);
    uint32_t h = (area->y2 - area->y1 + 1);
    gfx->draw16bitBeRGBBitmap(area->x1, area->y1, (uint16_t *)&color_p->full, w, h);
    lv_disp_flush_ready(disp_drv);
}

// ============== LVGL TOUCH READ ==============
void touchpad_read(lv_indev_drv_t *indev_drv, lv_indev_data_t *data) {
    touch_data_t touch_data;
    bsp_touch_read();
    bool touched = bsp_touch_get_coordinates(&touch_data);

    if (touched) {
        data->point.x = touch_data.coords[0].x;
        data->point.y = touch_data.coords[0].y;
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

// ============== I2S AUDIO OUTPUT ==============
bool initI2S() {
    i2s_config_t i2s_config = {
        .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
        .sample_rate = PLAYBACK_SAMPLE_RATE,
        .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
        .channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT,  // Stereo
        .communication_format = I2S_COMM_FORMAT_STAND_I2S,
        .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count = 8,
        .dma_buf_len = 256,
        .use_apll = false,
        .tx_desc_auto_clear = true,
        .fixed_mclk = 0
    };

    i2s_pin_config_t pin_config = {
        .bck_io_num = I2S_BCLK,
        .ws_io_num = I2S_LRC,
        .data_out_num = I2S_DOUT,
        .data_in_num = I2S_PIN_NO_CHANGE
    };

    esp_err_t err = i2s_driver_install(I2S_PORT, &i2s_config, 0, NULL);
    if (err != ESP_OK) {
        Serial.printf("I2S driver install failed: %d\n", err);
        return false;
    }

    err = i2s_set_pin(I2S_PORT, &pin_config);
    if (err != ESP_OK) {
        Serial.printf("I2S set pin failed: %d\n", err);
        return false;
    }

    Serial.println("I2S initialized for audio playback");
    return true;
}

void stopPlayback() {
    isPlaying = false;

    if (playbackFile) {
        playbackFile.close();
    }

    if (playback_timer != NULL) {
        lv_timer_del(playback_timer);
        playback_timer = NULL;
    }

    // Clear I2S buffer
    if (i2sInitialized) {
        i2s_zero_dma_buffer(I2S_PORT);
    }

    playbackPosition = 0;
}

bool startPlayback(const char* filename) {
    if (!sdCardPresent || !i2sInitialized) {
        Serial.println("Cannot play: SD or I2S not ready");
        return false;
    }

    // Stop any current playback
    stopPlayback();

    // Open the file
    char fullPath[48];
    snprintf(fullPath, sizeof(fullPath), "/recordings/%s", filename);
    playbackFile = SD_MMC.open(fullPath, FILE_READ);

    if (!playbackFile) {
        Serial.printf("Failed to open: %s\n", fullPath);
        return false;
    }

    // Read WAV header to get file info
    uint8_t header[44];
    if (playbackFile.read(header, 44) != 44) {
        Serial.println("Failed to read WAV header");
        playbackFile.close();
        return false;
    }

    // Verify it's a WAV file
    if (header[0] != 'R' || header[1] != 'I' || header[2] != 'F' || header[3] != 'F') {
        Serial.println("Not a valid WAV file");
        playbackFile.close();
        return false;
    }

    // Get data size from header (bytes 40-43)
    uint32_t dataSize = header[40] | (header[41] << 8) | (header[42] << 16) | (header[43] << 24);

    // Read sample rate from WAV header and set I2S to match
    uint32_t wavSampleRate = header[24] | (header[25] << 8) | (header[26] << 16) | (header[27] << 24);
    uint16_t wavChannels = header[22] | (header[23] << 8);
    if (wavSampleRate >= 4000 && wavSampleRate <= 48000) {
        i2s_set_sample_rates(I2S_PORT, wavSampleRate);
        Serial.printf("I2S rate set to: %lu Hz, channels: %u\n", wavSampleRate, wavChannels);
    }

    playbackFileSize = dataSize;
    playbackPosition = 0;
    playbackDataStart = 44;
    playbackMono = (wavChannels == 1);
    playbackWavRate = wavSampleRate;

    Serial.printf("Playing: %s (%lu bytes)\n", filename, dataSize);

    isPlaying = true;
    return true;
}

void playbackTimerCallback(lv_timer_t *timer) {
    if (!isPlaying || !playbackFile) {
        stopPlayback();
        return;
    }

    // Read audio data from file
    size_t bytesToRead = sizeof(playbackBuffer);
    size_t bytesRead = playbackFile.read((uint8_t*)playbackBuffer, bytesToRead);

    if (bytesRead == 0) {
        // End of file
        Serial.println("Playback complete");
        stopPlayback();

        // Update UI
        if (player_play_btn != NULL) {
            lv_obj_t *label = lv_obj_get_child(player_play_btn, 0);
            if (label) lv_label_set_text(label, LV_SYMBOL_PLAY);
            lv_obj_set_style_bg_color(player_play_btn, COLOR_TEAL, 0);
        }
        if (player_status_label != NULL) {
            lv_label_set_text(player_status_label, "FINISHED");
            lv_obj_set_style_text_color(player_status_label, COLOR_TEAL, 0);
        }
        if (player_progress_bar != NULL) {
            lv_bar_set_value(player_progress_bar, 100, LV_ANIM_OFF);
        }
        return;
    }

    // Write to I2S - expand mono to stereo if needed
    size_t i2sBytesWritten = 0;
    if (playbackMono) {
        int numSamples = bytesRead / sizeof(int16_t);
        for (int i = 0; i < numSamples; i++) {
            i2sStereoBuffer[i * 2] = playbackBuffer[i];
            i2sStereoBuffer[i * 2 + 1] = playbackBuffer[i];
        }
        i2s_write(I2S_PORT, i2sStereoBuffer, numSamples * 4, &i2sBytesWritten, portMAX_DELAY);
    } else {
        i2s_write(I2S_PORT, playbackBuffer, bytesRead, &i2sBytesWritten, portMAX_DELAY);
    }

    playbackPosition += bytesRead;

    // Update progress
    if (playbackFileSize > 0) {
        int progress = (playbackPosition * 100) / playbackFileSize;
        if (player_progress_bar != NULL) {
            lv_bar_set_value(player_progress_bar, progress, LV_ANIM_OFF);
        }

        // Update time display
        uint32_t bytesPerSec = playbackMono ? (playbackWavRate * 2) : (playbackWavRate * 4);
        uint32_t totalSeconds = bytesPerSec > 0 ? playbackFileSize / bytesPerSec : 0;
        uint32_t currentSeconds = bytesPerSec > 0 ? playbackPosition / bytesPerSec : 0;
        if (player_time_label != NULL) {
            char timeStr[16];
            snprintf(timeStr, sizeof(timeStr), "%lu:%02lu / %lu:%02lu",
                     currentSeconds / 60, currentSeconds % 60,
                     totalSeconds / 60, totalSeconds % 60);
            lv_label_set_text(player_time_label, timeStr);
        }
    }
}

// ============== SCREEN NAVIGATION ==============
void load_menu_screen();
void load_paranoise_screen();
void load_mimic_screen();
void load_tarot_screen();
void load_settings_screen();

// ============== SPIRIT BOX FUNCTIONS ==============
void updateFrequencyDisplay() {
    int whole = (int)currentFreq;
    int decimal = (int)((currentFreq - whole) * 10 + 0.5);
    if (decimal >= 10) {
        whole++;
        decimal = 0;
    }

    char buf[16];
    snprintf(buf, sizeof(buf), "%d", whole);
    lv_label_set_text(freq_label, buf);

    snprintf(buf, sizeof(buf), ".%d", decimal);
    lv_label_set_text(freq_decimal_label, buf);

    // Update chrome spinner frequency display
    if (chrome_freq_label != NULL) {
        snprintf(buf, sizeof(buf), "%d.%d", whole, decimal);
        lv_label_set_text(chrome_freq_label, buf);
    }

    // Update sweep position bar
    float progress = (currentFreq - FM_MIN) / (FM_MAX - FM_MIN) * 100;
    lv_bar_set_value(sweep_bar, (int)progress, LV_ANIM_OFF);
}

void updateSignalLevel() {
    if (radioInitialized) {
        uint8_t level = radio.getSignalLevel();
        lv_bar_set_value(signal_bar, level * 100 / 15, LV_ANIM_OFF);
    }
}

float applyFlutter(float freq) {
    // Random flutter ±50kHz
    float flutter = ((random(100) - 50) / 1000.0) * FLUTTER_RANGE * 2;
    return freq + flutter;
}

void spiritBoxStep() {
    if (!spiritBoxRunning) return;

    // Apply flutter to current frequency
    float tuneFreq = applyFlutter(currentFreq);
    if (tuneFreq < FM_MIN) tuneFreq = FM_MIN;
    if (tuneFreq > FM_MAX) tuneFreq = FM_MAX;

    // Tune radio
    if (radioInitialized) {
        radio.setFrequency(tuneFreq);
    }

    // Step to next frequency
    if (sweepForward) {
        currentFreq += STEP_SIZE;
        if (currentFreq > FM_MAX) {
            currentFreq = FM_MIN;
        }
    } else {
        currentFreq -= STEP_SIZE;
        if (currentFreq < FM_MIN) {
            currentFreq = FM_MAX;
        }
    }

    updateFrequencyDisplay();
    updateSignalLevel();
}

static void sweep_timer_cb(lv_timer_t *timer) {
    spiritBoxStep();
}

// Chrome spinner animation - simulates light reflecting off spinning polished metal
static void chrome_spinner_cb(lv_timer_t *timer) {
    if (!spiritBoxRunning) return;

    chrome_rotation += 12;  // Rotate 12 degrees per frame for smooth spin
    if (chrome_rotation >= 360) chrome_rotation = 0;

    // Update each arc segment rotation to create spinning chrome effect
    for (int i = 0; i < 12; i++) {
        if (chrome_arcs[i] != NULL) {
            lv_arc_set_rotation(chrome_arcs[i], chrome_rotation + (i * 30));
        }
    }
}

// ============== CHROME BALL GRID BACKGROUND ==============
void createChromeBallGrid(lv_obj_t *parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, lv_coord_t h) {
    // Container for the ball grid
    lv_obj_t *grid_container = lv_obj_create(parent);
    lv_obj_set_size(grid_container, w, h);
    lv_obj_align(grid_container, LV_ALIGN_TOP_MID, x, y);
    lv_obj_set_style_bg_color(grid_container, COLOR_BLACK, 0);
    lv_obj_set_style_border_width(grid_container, 0, 0);
    lv_obj_set_style_pad_all(grid_container, 0, 0);
    lv_obj_clear_flag(grid_container, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_move_to_index(grid_container, 0);  // Send to back

    // Ball settings
    const int ball_size = 18;      // Size of each ball
    const int ball_spacing = 20;   // Space between ball centers
    const int cols = 8;
    const int rows = 7;

    // Calculate starting offset to center the grid
    int start_x = (w - (cols * ball_spacing)) / 2 + 4;
    int start_y = (h - (rows * ball_spacing)) / 2 + 4;

    // Center of grid for "balloon bulge" effect
    float center_col = cols / 2.0f;
    float center_row = rows / 2.0f;
    float max_dist = sqrt(center_col * center_col + center_row * center_row);

    for (int row = 0; row < rows; row++) {
        for (int col = 0; col < cols; col++) {
            // Calculate distance from center for bulge effect
            float dist_col = col - center_col + 0.5f;
            float dist_row = row - center_row + 0.5f;
            float dist = sqrt(dist_col * dist_col + dist_row * dist_row);
            float bulge = 1.0f - (dist / max_dist) * 0.4f;  // 0.6 to 1.0 brightness multiplier

            // Create ball (outer dark ring)
            lv_obj_t *ball_shadow = lv_obj_create(grid_container);
            lv_obj_set_size(ball_shadow, ball_size, ball_size);
            lv_obj_set_pos(ball_shadow, start_x + col * ball_spacing, start_y + row * ball_spacing);
            lv_obj_set_style_radius(ball_shadow, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(ball_shadow, COLOR_CHROME_SHADOW, 0);
            lv_obj_set_style_border_width(ball_shadow, 0, 0);
            lv_obj_clear_flag(ball_shadow, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

            // Inner chrome ball with highlight
            lv_obj_t *ball = lv_obj_create(ball_shadow);
            lv_obj_set_size(ball, ball_size - 4, ball_size - 4);
            lv_obj_align(ball, LV_ALIGN_CENTER, 0, 0);
            lv_obj_set_style_radius(ball, LV_RADIUS_CIRCLE, 0);

            // Apply bulge effect - center balls are brighter
            uint8_t bright = (uint8_t)(0x50 + (0x30 * bulge));
            lv_obj_set_style_bg_color(ball, lv_color_make(bright, bright, bright), 0);
            lv_obj_set_style_border_width(ball, 0, 0);
            lv_obj_clear_flag(ball, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

            // Highlight dot (top-left shine)
            lv_obj_t *shine = lv_obj_create(ball);
            lv_obj_set_size(shine, 5, 5);
            lv_obj_align(shine, LV_ALIGN_TOP_LEFT, 2, 2);
            lv_obj_set_style_radius(shine, LV_RADIUS_CIRCLE, 0);
            uint8_t shine_bright = (uint8_t)(0xA0 + (0x40 * bulge));
            lv_obj_set_style_bg_color(shine, lv_color_make(shine_bright, shine_bright, shine_bright), 0);
            lv_obj_set_style_border_width(shine, 0, 0);
            lv_obj_clear_flag(shine, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        }
    }
}

void createChromeSpinner(lv_obj_t *parent, lv_coord_t x, lv_coord_t y) {
    // Container for the chrome spinner - BIGGER now
    chrome_ring_container = lv_obj_create(parent);
    lv_obj_set_size(chrome_ring_container, 130, 130);
    lv_obj_align(chrome_ring_container, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_set_style_bg_opa(chrome_ring_container, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(chrome_ring_container, 0, 0);
    lv_obj_set_style_pad_all(chrome_ring_container, 0, 0);
    lv_obj_clear_flag(chrome_ring_container, LV_OBJ_FLAG_SCROLLABLE);

    // 12 segments for smoother chrome mirror effect - high contrast
    lv_color_t chrome_colors[12] = {
        COLOR_CHROME_PEAK,     // Pure white hotspot
        COLOR_CHROME_PEAK,     // Sustained peak
        COLOR_CHROME_BRIGHT,   // Bright reflection
        COLOR_CHROME_MID,      // Transition
        COLOR_CHROME_EDGE,     // Edge
        COLOR_CHROME_DARK,     // Dark side
        COLOR_CHROME_SHADOW,   // Deep shadow
        COLOR_CHROME_SHADOW,   // Sustained shadow
        COLOR_CHROME_DARK,     // Coming back
        COLOR_CHROME_EDGE,     // Edge
        COLOR_CHROME_MID,      // Mid recovery
        COLOR_CHROME_BRIGHT    // Back to bright
    };

    // Outer chrome ring
    for (int i = 0; i < 12; i++) {
        chrome_arcs[i] = lv_arc_create(chrome_ring_container);
        lv_obj_set_size(chrome_arcs[i], 125, 125);
        lv_obj_center(chrome_arcs[i]);

        // Each segment covers 30 degrees
        lv_arc_set_rotation(chrome_arcs[i], i * 30);
        lv_arc_set_bg_angles(chrome_arcs[i], 0, 33);  // Slight overlap
        lv_arc_set_value(chrome_arcs[i], 100);

        lv_obj_remove_style(chrome_arcs[i], NULL, LV_PART_KNOB);
        lv_obj_set_style_arc_color(chrome_arcs[i], chrome_colors[i], LV_PART_INDICATOR);
        lv_obj_set_style_arc_width(chrome_arcs[i], 10, LV_PART_INDICATOR);
        lv_obj_set_style_arc_opa(chrome_arcs[i], LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_clear_flag(chrome_arcs[i], LV_OBJ_FLAG_CLICKABLE);
    }

    // Inner circle - dark background for frequency display
    lv_obj_t *inner = lv_obj_create(chrome_ring_container);
    lv_obj_set_size(inner, 100, 100);
    lv_obj_center(inner);
    lv_obj_set_style_bg_color(inner, COLOR_BLACK, 0);
    lv_obj_set_style_radius(inner, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_color(inner, COLOR_CHROME_EDGE, 0);
    lv_obj_set_style_border_width(inner, 2, 0);
    lv_obj_set_style_pad_all(inner, 0, 0);
    lv_obj_clear_flag(inner, LV_OBJ_FLAG_SCROLLABLE);

    // Frequency display inside the spinner
    chrome_freq_label = lv_label_create(inner);
    lv_label_set_text(chrome_freq_label, "88.0");
    lv_obj_set_style_text_color(chrome_freq_label, COLOR_WHITE, 0);
    lv_obj_set_style_text_font(chrome_freq_label, &lv_font_montserrat_28, 0);
    lv_obj_align(chrome_freq_label, LV_ALIGN_CENTER, 0, -5);

    // MHz label
    chrome_mhz_label = lv_label_create(inner);
    lv_label_set_text(chrome_mhz_label, "MHz");
    lv_obj_set_style_text_color(chrome_mhz_label, COLOR_TEAL, 0);
    lv_obj_set_style_text_font(chrome_mhz_label, &lv_font_montserrat_14, 0);
    lv_obj_align(chrome_mhz_label, LV_ALIGN_CENTER, 0, 20);
}

void startSweep() {
    spiritBoxRunning = true;

    // UNMUTE the radio when starting!
    if (radioInitialized) {
        radio.standby(false);
        radio.mute(false);
    }

    lv_label_set_text(start_label, "STOP");
    lv_obj_set_style_bg_color(start_btn, COLOR_TEAL, 0);
    lv_obj_set_style_text_color(start_label, COLOR_BLACK, 0);

    // Show chrome spinner, hide static frequency
    if (chrome_ring_container != NULL) {
        lv_obj_clear_flag(chrome_ring_container, LV_OBJ_FLAG_HIDDEN);
    }
    if (freq_label != NULL) {
        lv_obj_add_flag(freq_label, LV_OBJ_FLAG_HIDDEN);
    }
    if (freq_decimal_label != NULL) {
        lv_obj_add_flag(freq_decimal_label, LV_OBJ_FLAG_HIDDEN);
    }

    if (sweep_timer == NULL) {
        sweep_timer = lv_timer_create(sweep_timer_cb, SWEEP_SPEEDS[currentSpeedIndex], NULL);
    } else {
        lv_timer_set_period(sweep_timer, SWEEP_SPEEDS[currentSpeedIndex]);
        lv_timer_resume(sweep_timer);
    }

    // Start chrome spinner animation (faster - 25fps for punchy rotation)
    if (chrome_timer == NULL) {
        chrome_timer = lv_timer_create(chrome_spinner_cb, 25, NULL);
    } else {
        lv_timer_resume(chrome_timer);
    }
}

void stopSweep() {
    spiritBoxRunning = false;

    // MUTE THE RADIO when stopping!
    if (radioInitialized) {
        radio.mute(true);
        radio.standby(true);
    }

    lv_label_set_text(start_label, "START");
    lv_obj_set_style_bg_color(start_btn, COLOR_BLACK, 0);
    lv_obj_set_style_text_color(start_label, COLOR_TEAL, 0);

    // Hide chrome spinner, show static frequency
    if (chrome_ring_container != NULL) {
        lv_obj_add_flag(chrome_ring_container, LV_OBJ_FLAG_HIDDEN);
    }
    if (freq_label != NULL) {
        lv_obj_clear_flag(freq_label, LV_OBJ_FLAG_HIDDEN);
    }
    if (freq_decimal_label != NULL) {
        lv_obj_clear_flag(freq_decimal_label, LV_OBJ_FLAG_HIDDEN);
    }

    if (sweep_timer != NULL) {
        lv_timer_pause(sweep_timer);
    }

    if (chrome_timer != NULL) {
        lv_timer_pause(chrome_timer);
    }
}

// ============== SPIRIT BOX EVENT HANDLERS ==============
static void start_btn_event(lv_event_t *e) {
    if (spiritBoxRunning) {
        stopSweep();
    } else {
        startSweep();
    }
}

static void direction_btn_event(lv_event_t *e) {
    sweepForward = !sweepForward;
    lv_label_set_text(direction_label, sweepForward ? "FWD" : "REV");
}

static void speed_up_event(lv_event_t *e) {
    if (currentSpeedIndex < NUM_SPEEDS - 1) {
        currentSpeedIndex++;
        lv_label_set_text(speed_label, SPEED_LABELS[currentSpeedIndex]);
        if (sweep_timer != NULL) {
            lv_timer_set_period(sweep_timer, SWEEP_SPEEDS[currentSpeedIndex]);
        }
    }
}

static void speed_down_event(lv_event_t *e) {
    if (currentSpeedIndex > 0) {
        currentSpeedIndex--;
        lv_label_set_text(speed_label, SPEED_LABELS[currentSpeedIndex]);
        if (sweep_timer != NULL) {
            lv_timer_set_period(sweep_timer, SWEEP_SPEEDS[currentSpeedIndex]);
        }
    }
}

// ============== BACK BUTTON EVENT ==============
static void back_btn_event(lv_event_t *e) {
    stopSweep();
    load_menu_screen();
}

// Simple back for screens that don't need cleanup
static void simple_back_event(lv_event_t *e) {
    load_menu_screen();
}

// ============== MENU BUTTON EVENTS ==============
static void paranoise_btn_event(lv_event_t *e) {
    load_paranoise_screen();
}

static void mimic_btn_event(lv_event_t *e) {
    load_mimic_screen();
}

static void tarot_btn_event(lv_event_t *e) {
    load_tarot_screen();
}

static void settings_btn_event(lv_event_t *e) {
    load_settings_screen();
}

// ============== CREATE CHROME MENU BUTTON ==============
lv_obj_t* create_menu_btn(lv_obj_t *parent, const char *text, lv_coord_t y, lv_event_cb_t event_cb) {
    // Outer chrome border effect
    lv_obj_t *chrome_border = lv_obj_create(parent);
    lv_obj_set_size(chrome_border, 154, 54);
    lv_obj_align(chrome_border, LV_ALIGN_TOP_MID, 0, y - 2);
    lv_obj_set_style_bg_color(chrome_border, COLOR_CHROME_MID, 0);
    lv_obj_set_style_radius(chrome_border, 12, 0);
    lv_obj_set_style_border_width(chrome_border, 0, 0);
    lv_obj_set_style_shadow_color(chrome_border, COLOR_CHROME_BRIGHT, 0);
    lv_obj_set_style_shadow_width(chrome_border, 2, 0);
    lv_obj_set_style_shadow_ofs_y(chrome_border, -1, 0);
    lv_obj_clear_flag(chrome_border, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_pad_all(chrome_border, 0, 0);

    lv_obj_t *btn = lv_btn_create(parent);
    lv_obj_set_size(btn, 150, 50);
    lv_obj_align(btn, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_set_style_bg_color(btn, COLOR_BLACK, 0);
    lv_obj_set_style_border_color(btn, COLOR_CHROME_BRIGHT, 0);
    lv_obj_set_style_border_width(btn, 1, 0);
    lv_obj_set_style_border_side(btn, LV_BORDER_SIDE_TOP | LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_outline_color(btn, COLOR_CHROME_DARK, 0);
    lv_obj_set_style_outline_width(btn, 1, 0);
    lv_obj_set_style_radius(btn, 10, 0);
    lv_obj_set_style_bg_color(btn, COLOR_TEAL, LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn, event_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *label = lv_label_create(btn);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, COLOR_WHITE, 0);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_18, 0);
    lv_obj_center(label);

    return btn;
}

// ============== CREATE BACK BUTTON ==============
void create_back_btn(lv_obj_t *parent) {
    lv_obj_t *btn = lv_btn_create(parent);
    lv_obj_set_size(btn, 50, 26);
    lv_obj_align(btn, LV_ALIGN_BOTTOM_LEFT, 8, -8);
    lv_obj_set_style_bg_color(btn, COLOR_BLACK, 0);
    lv_obj_set_style_border_color(btn, COLOR_DIM, 0);
    lv_obj_set_style_border_width(btn, 1, 0);
    lv_obj_set_style_radius(btn, 4, 0);
    lv_obj_add_event_cb(btn, back_btn_event, LV_EVENT_CLICKED, NULL);

    lv_obj_t *label = lv_label_create(btn);
    lv_label_set_text(label, LV_SYMBOL_LEFT);
    lv_obj_set_style_text_color(label, COLOR_WHITE, 0);
    lv_obj_center(label);
}

// ============== SPLASH SCREEN WITH GHOST ==============
void create_splash_screen() {
    splash_screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(splash_screen, COLOR_BLACK, 0);

    // Title "PARANOISE" at top
    lv_obj_t *title = lv_label_create(splash_screen);
    lv_label_set_text(title, "PARANOISE");
    lv_obj_set_style_text_color(title, COLOR_TEAL, 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_24, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 20);

    // Ghost outline (using arc as circular ghost body)
    lv_obj_t *ghost_outline = lv_arc_create(splash_screen);
    lv_obj_set_size(ghost_outline, 100, 100);
    lv_arc_set_rotation(ghost_outline, 135);
    lv_arc_set_bg_angles(ghost_outline, 0, 270);
    lv_arc_set_value(ghost_outline, 100);
    lv_obj_remove_style(ghost_outline, NULL, LV_PART_KNOB);
    lv_obj_set_style_arc_color(ghost_outline, COLOR_WHITE, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(ghost_outline, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(ghost_outline, COLOR_BLACK, LV_PART_MAIN);
    lv_obj_align(ghost_outline, LV_ALIGN_CENTER, 0, -20);
    lv_obj_clear_flag(ghost_outline, LV_OBJ_FLAG_CLICKABLE);

    // Ghost fill arc (fills with teal)
    ghost_fill_arc = lv_arc_create(splash_screen);
    lv_obj_set_size(ghost_fill_arc, 94, 94);
    lv_arc_set_rotation(ghost_fill_arc, 135);
    lv_arc_set_bg_angles(ghost_fill_arc, 0, 270);
    lv_arc_set_range(ghost_fill_arc, 0, 100);
    lv_arc_set_value(ghost_fill_arc, 0);
    lv_obj_remove_style(ghost_fill_arc, NULL, LV_PART_KNOB);
    lv_obj_set_style_arc_color(ghost_fill_arc, COLOR_TEAL, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(ghost_fill_arc, 40, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(ghost_fill_arc, COLOR_BLACK, LV_PART_MAIN);
    lv_obj_set_style_arc_width(ghost_fill_arc, 40, LV_PART_MAIN);
    lv_obj_align(ghost_fill_arc, LV_ALIGN_CENTER, 0, -20);
    lv_obj_clear_flag(ghost_fill_arc, LV_OBJ_FLAG_CLICKABLE);

    // Ghost eyes (two small white circles)
    lv_obj_t *eye_left = lv_obj_create(splash_screen);
    lv_obj_set_size(eye_left, 12, 12);
    lv_obj_set_style_bg_color(eye_left, COLOR_WHITE, 0);
    lv_obj_set_style_radius(eye_left, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(eye_left, 0, 0);
    lv_obj_align(eye_left, LV_ALIGN_CENTER, -15, -30);

    lv_obj_t *eye_right = lv_obj_create(splash_screen);
    lv_obj_set_size(eye_right, 12, 12);
    lv_obj_set_style_bg_color(eye_right, COLOR_WHITE, 0);
    lv_obj_set_style_radius(eye_right, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(eye_right, 0, 0);
    lv_obj_align(eye_right, LV_ALIGN_CENTER, 15, -30);

    // Loading text
    loading_label = lv_label_create(splash_screen);
    lv_label_set_text(loading_label, "Initializing...");
    lv_obj_set_style_text_color(loading_label, COLOR_DIM, 0);
    lv_obj_set_style_text_font(loading_label, &lv_font_montserrat_14, 0);
    lv_obj_align(loading_label, LV_ALIGN_CENTER, 0, 60);

    // Version
    lv_obj_t *version = lv_label_create(splash_screen);
    lv_label_set_text(version, "v1.0");
    lv_obj_set_style_text_color(version, COLOR_DIM, 0);
    lv_obj_set_style_text_font(version, &lv_font_montserrat_12, 0);
    lv_obj_align(version, LV_ALIGN_BOTTOM_MID, 0, -10);
}

// ============== MAIN MENU SCREEN ==============
void load_menu_screen() {
    lv_obj_t *old_scr = lv_scr_act();

    menu_screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(menu_screen, COLOR_BLACK, 0);

    // Chrome accent line at top
    lv_obj_t *top_line = lv_obj_create(menu_screen);
    lv_obj_set_size(top_line, 172, 3);
    lv_obj_align(top_line, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_bg_color(top_line, COLOR_CHROME_BRIGHT, 0);
    lv_obj_set_style_border_width(top_line, 0, 0);
    lv_obj_set_style_radius(top_line, 0, 0);

    // Title with chrome shadow effect
    lv_obj_t *title_shadow = lv_label_create(menu_screen);
    lv_label_set_text(title_shadow, "PARANOISE");
    lv_obj_set_style_text_color(title_shadow, COLOR_CHROME_DARK, 0);
    lv_obj_set_style_text_font(title_shadow, &lv_font_montserrat_22, 0);
    lv_obj_align(title_shadow, LV_ALIGN_TOP_MID, 1, 13);

    lv_obj_t *title = lv_label_create(menu_screen);
    lv_label_set_text(title, "PARANOISE");
    lv_obj_set_style_text_color(title, COLOR_TEAL, 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_22, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 12);

    // Chrome underline for title
    lv_obj_t *title_line = lv_obj_create(menu_screen);
    lv_obj_set_size(title_line, 120, 2);
    lv_obj_align(title_line, LV_ALIGN_TOP_MID, 0, 38);
    lv_obj_set_style_bg_color(title_line, COLOR_CHROME_MID, 0);
    lv_obj_set_style_border_width(title_line, 0, 0);
    lv_obj_set_style_radius(title_line, 1, 0);

    // Menu buttons
    create_menu_btn(menu_screen, "PARANOISE", 55, paranoise_btn_event);
    create_menu_btn(menu_screen, "MIMIC", 115, mimic_btn_event);
    create_menu_btn(menu_screen, "TAROT", 175, tarot_btn_event);
    create_menu_btn(menu_screen, "SETTINGS", 235, settings_btn_event);

    lv_scr_load(menu_screen);
    if (old_scr && old_scr != menu_screen) {
        lv_obj_del(old_scr);
    }
}

// ============== PARANOISE - SPIRIT BOX SCREEN ==============
void load_paranoise_screen() {
    lv_obj_t *old_scr = lv_scr_act();

    paranoise_screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(paranoise_screen, COLOR_BLACK, 0);

    // -------- Chrome top accent --------
    lv_obj_t *chrome_top = lv_obj_create(paranoise_screen);
    lv_obj_set_size(chrome_top, 172, 2);
    lv_obj_align(chrome_top, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_bg_color(chrome_top, COLOR_CHROME_BRIGHT, 0);
    lv_obj_set_style_border_width(chrome_top, 0, 0);

    // -------- Header with chrome effect --------
    lv_obj_t *title_shadow = lv_label_create(paranoise_screen);
    lv_label_set_text(title_shadow, "SPIRIT BOX");
    lv_obj_set_style_text_color(title_shadow, COLOR_CHROME_SHADOW, 0);
    lv_obj_set_style_text_font(title_shadow, &lv_font_montserrat_16, 0);
    lv_obj_align(title_shadow, LV_ALIGN_TOP_MID, 1, 7);

    lv_obj_t *title = lv_label_create(paranoise_screen);
    lv_label_set_text(title, "SPIRIT BOX");
    lv_obj_set_style_text_color(title, COLOR_TEAL, 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 6);

    // -------- Chrome separator line --------
    lv_obj_t *line1 = lv_obj_create(paranoise_screen);
    lv_obj_set_size(line1, 160, 2);
    lv_obj_align(line1, LV_ALIGN_TOP_MID, 0, 26);
    lv_obj_set_style_bg_color(line1, COLOR_CHROME_MID, 0);
    lv_obj_set_style_border_width(line1, 0, 0);
    lv_obj_set_style_radius(line1, 1, 0);

    // -------- FM Range indicator --------
    lv_obj_t *fm_range = lv_label_create(paranoise_screen);
    lv_label_set_text(fm_range, "88.0                    108.0");
    lv_obj_set_style_text_color(fm_range, COLOR_DIM, 0);
    lv_obj_set_style_text_font(fm_range, &lv_font_montserrat_12, 0);
    lv_obj_align(fm_range, LV_ALIGN_TOP_MID, 0, 34);

    // -------- Sweep position bar --------
    sweep_bar = lv_bar_create(paranoise_screen);
    lv_obj_set_size(sweep_bar, 156, 4);
    lv_obj_align(sweep_bar, LV_ALIGN_TOP_MID, 0, 50);
    lv_bar_set_range(sweep_bar, 0, 100);
    lv_bar_set_value(sweep_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(sweep_bar, COLOR_DARK, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sweep_bar, COLOR_TEAL, LV_PART_INDICATOR);
    lv_obj_set_style_radius(sweep_bar, 2, LV_PART_MAIN);
    lv_obj_set_style_radius(sweep_bar, 2, LV_PART_INDICATOR);

    // -------- Large frequency display --------
    // Main frequency (whole number)
    freq_label = lv_label_create(paranoise_screen);
    lv_label_set_text(freq_label, "88");
    lv_obj_set_style_text_color(freq_label, COLOR_WHITE, 0);
    lv_obj_set_style_text_font(freq_label, &lv_font_montserrat_48, 0);
    lv_obj_align(freq_label, LV_ALIGN_TOP_MID, -15, 60);

    // Decimal part
    freq_decimal_label = lv_label_create(paranoise_screen);
    lv_label_set_text(freq_decimal_label, ".0");
    lv_obj_set_style_text_color(freq_decimal_label, COLOR_TEAL, 0);
    lv_obj_set_style_text_font(freq_decimal_label, &lv_font_montserrat_32, 0);
    lv_obj_align_to(freq_decimal_label, freq_label, LV_ALIGN_OUT_RIGHT_BOTTOM, 0, -8);

    // MHz label
    lv_obj_t *mhz_label = lv_label_create(paranoise_screen);
    lv_label_set_text(mhz_label, "MHz");
    lv_obj_set_style_text_color(mhz_label, COLOR_DIM, 0);
    lv_obj_set_style_text_font(mhz_label, &lv_font_montserrat_14, 0);
    lv_obj_align(mhz_label, LV_ALIGN_TOP_MID, 0, 115);

    // -------- Signal strength with chrome frame --------
    lv_obj_t *sig_label = lv_label_create(paranoise_screen);
    lv_label_set_text(sig_label, "SIGNAL");
    lv_obj_set_style_text_color(sig_label, COLOR_CHROME_MID, 0);
    lv_obj_set_style_text_font(sig_label, &lv_font_montserrat_12, 0);
    lv_obj_align(sig_label, LV_ALIGN_TOP_LEFT, 10, 178);

    // Chrome frame around signal bar
    lv_obj_t *sig_frame = lv_obj_create(paranoise_screen);
    lv_obj_set_size(sig_frame, 104, 12);
    lv_obj_align(sig_frame, LV_ALIGN_TOP_RIGHT, -8, 176);
    lv_obj_set_style_bg_color(sig_frame, COLOR_CHROME_DARK, 0);
    lv_obj_set_style_border_color(sig_frame, COLOR_CHROME_BRIGHT, 0);
    lv_obj_set_style_border_width(sig_frame, 1, 0);
    lv_obj_set_style_border_side(sig_frame, LV_BORDER_SIDE_TOP | LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_radius(sig_frame, 4, 0);
    lv_obj_clear_flag(sig_frame, LV_OBJ_FLAG_CLICKABLE);

    signal_bar = lv_bar_create(paranoise_screen);
    lv_obj_set_size(signal_bar, 98, 6);
    lv_obj_align(signal_bar, LV_ALIGN_TOP_RIGHT, -11, 179);
    lv_bar_set_range(signal_bar, 0, 100);
    lv_bar_set_value(signal_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(signal_bar, COLOR_DARK, LV_PART_MAIN);
    lv_obj_set_style_bg_color(signal_bar, COLOR_TEAL, LV_PART_INDICATOR);
    lv_obj_set_style_radius(signal_bar, 3, LV_PART_MAIN);
    lv_obj_set_style_radius(signal_bar, 3, LV_PART_INDICATOR);

    // -------- Chrome separator --------
    lv_obj_t *line2 = lv_obj_create(paranoise_screen);
    lv_obj_set_size(line2, 160, 2);
    lv_obj_align(line2, LV_ALIGN_TOP_MID, 0, 196);
    lv_obj_set_style_bg_color(line2, COLOR_CHROME_MID, 0);
    lv_obj_set_style_border_width(line2, 0, 0);
    lv_obj_set_style_radius(line2, 1, 0);

    // -------- Direction control with chrome --------
    lv_obj_t *dir_title = lv_label_create(paranoise_screen);
    lv_label_set_text(dir_title, "DIR");
    lv_obj_set_style_text_color(dir_title, COLOR_CHROME_MID, 0);
    lv_obj_set_style_text_font(dir_title, &lv_font_montserrat_12, 0);
    lv_obj_align(dir_title, LV_ALIGN_TOP_LEFT, 12, 206);

    lv_obj_t *dir_btn = lv_btn_create(paranoise_screen);
    lv_obj_set_size(dir_btn, 50, 28);
    lv_obj_align(dir_btn, LV_ALIGN_TOP_LEFT, 10, 220);
    lv_obj_set_style_bg_color(dir_btn, COLOR_BLACK, 0);
    lv_obj_set_style_border_color(dir_btn, COLOR_CHROME_BRIGHT, 0);
    lv_obj_set_style_border_width(dir_btn, 1, 0);
    lv_obj_set_style_border_side(dir_btn, LV_BORDER_SIDE_TOP | LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_outline_color(dir_btn, COLOR_CHROME_DARK, 0);
    lv_obj_set_style_outline_width(dir_btn, 1, 0);
    lv_obj_set_style_radius(dir_btn, 4, 0);
    lv_obj_add_event_cb(dir_btn, direction_btn_event, LV_EVENT_CLICKED, NULL);

    direction_label = lv_label_create(dir_btn);
    lv_label_set_text(direction_label, "FWD");
    lv_obj_set_style_text_color(direction_label, COLOR_TEAL, 0);
    lv_obj_set_style_text_font(direction_label, &lv_font_montserrat_14, 0);
    lv_obj_center(direction_label);

    // -------- Speed control with chrome --------
    lv_obj_t *spd_title = lv_label_create(paranoise_screen);
    lv_label_set_text(spd_title, "SPEED");
    lv_obj_set_style_text_color(spd_title, COLOR_CHROME_MID, 0);
    lv_obj_set_style_text_font(spd_title, &lv_font_montserrat_12, 0);
    lv_obj_align(spd_title, LV_ALIGN_TOP_RIGHT, -25, 206);

    // Speed down button - chrome style
    lv_obj_t *spd_down = lv_btn_create(paranoise_screen);
    lv_obj_set_size(spd_down, 28, 28);
    lv_obj_align(spd_down, LV_ALIGN_TOP_RIGHT, -80, 220);
    lv_obj_set_style_bg_color(spd_down, COLOR_BLACK, 0);
    lv_obj_set_style_border_color(spd_down, COLOR_CHROME_BRIGHT, 0);
    lv_obj_set_style_border_width(spd_down, 1, 0);
    lv_obj_set_style_border_side(spd_down, LV_BORDER_SIDE_TOP | LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_outline_color(spd_down, COLOR_CHROME_DARK, 0);
    lv_obj_set_style_outline_width(spd_down, 1, 0);
    lv_obj_set_style_radius(spd_down, 4, 0);
    lv_obj_add_event_cb(spd_down, speed_down_event, LV_EVENT_CLICKED, NULL);

    lv_obj_t *down_lbl = lv_label_create(spd_down);
    lv_label_set_text(down_lbl, "-");
    lv_obj_set_style_text_color(down_lbl, COLOR_CHROME_BRIGHT, 0);
    lv_obj_center(down_lbl);

    // Speed value
    speed_label = lv_label_create(paranoise_screen);
    lv_label_set_text(speed_label, SPEED_LABELS[currentSpeedIndex]);
    lv_obj_set_style_text_color(speed_label, COLOR_WHITE, 0);
    lv_obj_set_style_text_font(speed_label, &lv_font_montserrat_16, 0);
    lv_obj_align(speed_label, LV_ALIGN_TOP_RIGHT, -45, 225);

    // Speed up button - chrome style
    lv_obj_t *spd_up = lv_btn_create(paranoise_screen);
    lv_obj_set_size(spd_up, 28, 28);
    lv_obj_align(spd_up, LV_ALIGN_TOP_RIGHT, -10, 220);
    lv_obj_set_style_bg_color(spd_up, COLOR_BLACK, 0);
    lv_obj_set_style_border_color(spd_up, COLOR_CHROME_BRIGHT, 0);
    lv_obj_set_style_border_width(spd_up, 1, 0);
    lv_obj_set_style_border_side(spd_up, LV_BORDER_SIDE_TOP | LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_outline_color(spd_up, COLOR_CHROME_DARK, 0);
    lv_obj_set_style_outline_width(spd_up, 1, 0);
    lv_obj_set_style_radius(spd_up, 4, 0);
    lv_obj_add_event_cb(spd_up, speed_up_event, LV_EVENT_CLICKED, NULL);

    lv_obj_t *up_lbl = lv_label_create(spd_up);
    lv_label_set_text(up_lbl, "+");
    lv_obj_set_style_text_color(up_lbl, COLOR_CHROME_BRIGHT, 0);
    lv_obj_center(up_lbl);

    // -------- START/STOP button with chrome frame --------
    lv_obj_t *start_frame = lv_obj_create(paranoise_screen);
    lv_obj_set_size(start_frame, 146, 48);
    lv_obj_align(start_frame, LV_ALIGN_TOP_MID, 0, 256);
    lv_obj_set_style_bg_color(start_frame, COLOR_CHROME_DARK, 0);
    lv_obj_set_style_border_color(start_frame, COLOR_CHROME_BRIGHT, 0);
    lv_obj_set_style_border_width(start_frame, 1, 0);
    lv_obj_set_style_border_side(start_frame, LV_BORDER_SIDE_TOP | LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_radius(start_frame, 8, 0);
    lv_obj_clear_flag(start_frame, LV_OBJ_FLAG_CLICKABLE);

    start_btn = lv_btn_create(paranoise_screen);
    lv_obj_set_size(start_btn, 140, 42);
    lv_obj_align(start_btn, LV_ALIGN_TOP_MID, 0, 259);
    lv_obj_set_style_bg_color(start_btn, COLOR_BLACK, 0);
    lv_obj_set_style_border_color(start_btn, COLOR_TEAL, 0);
    lv_obj_set_style_border_width(start_btn, 2, 0);
    lv_obj_set_style_radius(start_btn, 6, 0);
    lv_obj_add_event_cb(start_btn, start_btn_event, LV_EVENT_CLICKED, NULL);

    start_label = lv_label_create(start_btn);
    lv_label_set_text(start_label, "START");
    lv_obj_set_style_text_color(start_label, COLOR_TEAL, 0);
    lv_obj_set_style_text_font(start_label, &lv_font_montserrat_20, 0);
    lv_obj_center(start_label);

    // -------- Chrome spinner (hidden until scanning) - centered over freq display --------
    createChromeSpinner(paranoise_screen, 0, 38);
    lv_obj_add_flag(chrome_ring_container, LV_OBJ_FLAG_HIDDEN);  // Hidden initially

    // -------- Back button --------
    create_back_btn(paranoise_screen);

    // Initialize display
    updateFrequencyDisplay();

    lv_scr_load(paranoise_screen);
    if (old_scr && old_scr != paranoise_screen) {
        lv_obj_del(old_scr);
    }
}

// ============== SD CARD FUNCTIONS ==============
bool initSDCard() {
    Serial.println("Initializing SD Card...");
    Serial.printf("Pins: CLK=%d, CMD=%d, D0=%d\n", SD_MMC_CLK, SD_MMC_CMD, SD_MMC_D0);

    // Enable internal pullups on SD pins (required for some boards)
    pinMode(SD_MMC_CLK, INPUT_PULLUP);
    pinMode(SD_MMC_CMD, INPUT_PULLUP);
    pinMode(SD_MMC_D0, INPUT_PULLUP);
    delay(100);

    // Set up SD_MMC pins for 1-bit mode
    if (!SD_MMC.setPins(SD_MMC_CLK, SD_MMC_CMD, SD_MMC_D0)) {
        Serial.println("ERROR: SD_MMC.setPins() failed!");
        return false;
    }

    // Give SD card plenty of time to stabilize
    delay(500);

    // Mount in 1-bit mode with slower probing speed first
    Serial.println("Trying SD mount at probing speed...");
    if (!SD_MMC.begin("/sdcard", true, false, SDMMC_FREQ_PROBING)) {
        Serial.println("Probing failed, trying default speed...");

        if (!SD_MMC.begin("/sdcard", true, false, SDMMC_FREQ_DEFAULT)) {
            Serial.println("ERROR: SD Card mount failed!");
            Serial.println("- Is card inserted fully?");
            Serial.println("- Is card FAT32 formatted?");
            Serial.println("- Is card write-lock switch OFF?");
            return false;
        }
    }
    Serial.println("SD Card mounted successfully");

    // Card mounted - show info
    uint8_t cardType = SD_MMC.cardType();
    if (cardType == CARD_NONE) {
        Serial.println("No card detected!");
        return false;
    }

    uint64_t cardSize = SD_MMC.cardSize() / (1024 * 1024);
    Serial.printf("Card Size: %lluMB\n", cardSize);

    // Create recordings directory if it doesn't exist
    if (!SD_MMC.exists("/recordings")) {
        SD_MMC.mkdir("/recordings");
    }

    // Count existing recordings to set file index
    File root = SD_MMC.open("/recordings");
    fileIndex = 0;
    if (root) {
        while (File entry = root.openNextFile()) {
            if (!entry.isDirectory()) {
                fileIndex++;
            }
            entry.close();
        }
        root.close();
    }

    return true;
}

void writeWavHeader(File &file, uint32_t sampleRate, uint16_t bitsPerSample, uint16_t channels) {
    // WAV file header (44 bytes)
    uint32_t dataSize = 0;  // Will be updated when closing
    uint32_t fileSize = 36 + dataSize;
    uint32_t byteRate = sampleRate * channels * bitsPerSample / 8;
    uint16_t blockAlign = channels * bitsPerSample / 8;

    file.write((const uint8_t*)"RIFF", 4);
    file.write((uint8_t*)&fileSize, 4);
    file.write((const uint8_t*)"WAVE", 4);
    file.write((const uint8_t*)"fmt ", 4);

    uint32_t subchunk1Size = 16;
    file.write((uint8_t*)&subchunk1Size, 4);

    uint16_t audioFormat = 1;  // PCM
    file.write((uint8_t*)&audioFormat, 2);
    file.write((uint8_t*)&channels, 2);
    file.write((uint8_t*)&sampleRate, 4);
    file.write((uint8_t*)&byteRate, 4);
    file.write((uint8_t*)&blockAlign, 2);
    file.write((uint8_t*)&bitsPerSample, 2);

    file.write((const uint8_t*)"data", 4);
    file.write((uint8_t*)&dataSize, 4);
}

void updateWavHeader(File &file, uint32_t dataSize) {
    // Update file size at position 4
    uint32_t fileSize = 36 + dataSize;
    file.seek(4);
    file.write((uint8_t*)&fileSize, 4);

    // Update data size at position 40
    file.seek(40);
    file.write((uint8_t*)&dataSize, 4);
}

void scanRecordings() {
    totalRecordings = 0;
    if (!sdCardPresent) return;

    File root = SD_MMC.open("/recordings");
    if (!root) {
        Serial.println("Failed to open /recordings");
        return;
    }

    File entry = root.openNextFile();
    while (entry) {
        if (!entry.isDirectory() && totalRecordings < 20) {
            String name = String(entry.name());
            // Handle both full path and filename only
            int lastSlash = name.lastIndexOf('/');
            if (lastSlash >= 0) {
                name = name.substring(lastSlash + 1);
            }
            if (name.endsWith(".wav") || name.endsWith(".WAV")) {
                strncpy(playbackFiles[totalRecordings], name.c_str(), 31);
                playbackFiles[totalRecordings][31] = '\0';
                Serial.printf("Found: %s\n", playbackFiles[totalRecordings]);
                totalRecordings++;
            }
        }
        entry.close();
        entry = root.openNextFile();
    }
    root.close();
    Serial.printf("Total recordings: %d\n", totalRecordings);
}

void deleteCurrentRecording() {
    if (!sdCardPresent || totalRecordings == 0) return;

    char fullPath[64];
    snprintf(fullPath, sizeof(fullPath), "/recordings/%s", playbackFiles[currentPlaybackFile]);

    if (SD_MMC.remove(fullPath)) {
        Serial.printf("Deleted: %s\n", fullPath);
        // Rescan and update display
        scanRecordings();
        if (currentPlaybackFile >= totalRecordings) {
            currentPlaybackFile = totalRecordings > 0 ? totalRecordings - 1 : 0;
        }
    } else {
        Serial.printf("Failed to delete: %s\n", fullPath);
    }
}

// ============== MIMIC AUDIO FUNCTIONS ==============
// SD write buffer for batched writes
#define SD_WRITE_BUF_SIZE 4096
int16_t sdWriteBuffer[SD_WRITE_BUF_SIZE / 2];
volatile int sdWriteBufPos = 0;

// Sample ring buffer - sampling fills it, display timer drains to SD
#define SAMPLE_RING_SIZE 8192
int16_t sampleRing[SAMPLE_RING_SIZE];
volatile int sampleRingHead = 0;
volatile int sampleRingTail = 0;

// Waveform peak tracking (updated by timer callback, read by display timer)
volatile int16_t currentPeak = 0;
volatile bool audioTaskActive = false;
volatile uint32_t sampleCount = 0;
volatile int16_t isrPeak = 0;

// Audio filters
volatile int32_t hpFilterState = 0;  // High-pass filter state
#define HP_ALPHA 32          // Higher = more bass cut (32 = ~250Hz cutoff at 8kHz)
#define NOISE_GATE_THRESH 40 // Noise gate threshold (raw 12-bit units)
#define NOISE_GATE_HOLD 800  // Hold gate open for N samples after signal (~100ms)
volatile int noiseGateCounter = 0;

// Hardware timer for precise 8kHz sampling
esp_timer_handle_t sampleTimer = NULL;

// Timer callback - runs at exactly 8kHz (125us interval)
static void IRAM_ATTR sampleTimerCallback(void *arg) {
    if (!audioTaskActive) return;

    int16_t rawSample = analogRead(MIC_LEFT_PIN) - 2048;

    // High-pass filter (removes DC offset and low-freq hum)
    // y[n] = x[n] - x[n-1] + alpha * y[n-1]  (alpha close to 1)
    int32_t hpOutput = rawSample - (hpFilterState >> 8) + ((hpFilterState * (256 - HP_ALPHA)) >> 8);
    hpFilterState = (hpFilterState * (256 - HP_ALPHA) + (rawSample << 8)) >> 0;
    hpFilterState = rawSample << 8;  // Store current sample for next iteration

    // Simplified high-pass: subtract running average
    static int32_t dcOffset = 0;
    dcOffset = (dcOffset * 255 + (rawSample << 8)) >> 8;
    int16_t sample = rawSample - (dcOffset >> 8);

    // Noise gate
    int16_t finalSample = sample;
    if (noiseReductionEnabled) {
        if (abs(sample) > NOISE_GATE_THRESH) {
            noiseGateCounter = NOISE_GATE_HOLD;  // Signal detected, hold gate open
        }
        if (noiseGateCounter > 0) {
            noiseGateCounter--;
            // Gate open - pass audio through
        } else {
            // Gate closed - output silence
            finalSample = 0;
        }
    }

    // Push to ring buffer (16-bit scaled)
    int nextHead = (sampleRingHead + 1) % SAMPLE_RING_SIZE;
    if (nextHead != sampleRingTail) {
        sampleRing[sampleRingHead] = finalSample << 4;
        sampleRingHead = nextHead;
    }

    // Track peak for waveform (use filtered sample for display)
    if (abs(sample) > abs(isrPeak)) {
        isrPeak = sample;
    }

    sampleCount++;
    if ((sampleCount & 0x3F) == 0) {
        currentPeak = isrPeak;
        isrPeak = 0;
    }
}

bool initSampleTimer() {
    esp_timer_create_args_t timer_args = {
        .callback = sampleTimerCallback,
        .arg = NULL,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "sample_timer",
        .skip_unhandled_events = true,
    };

    if (esp_timer_create(&timer_args, &sampleTimer) != ESP_OK) {
        Serial.println("Failed to create sample timer");
        return false;
    }

    Serial.println("Sample timer created (starts with recording)");
    return true;
}

void flushRingToSD() {
    // Drain ring buffer to SD card
    if (!sdCardPresent || !recordingFile) return;

    while (sampleRingTail != sampleRingHead) {
        sdWriteBuffer[sdWriteBufPos++] = sampleRing[sampleRingTail];
        sampleRingTail = (sampleRingTail + 1) % SAMPLE_RING_SIZE;

        if (sdWriteBufPos >= SD_WRITE_BUF_SIZE / 2) {
            size_t written = recordingFile.write((uint8_t*)sdWriteBuffer, sdWriteBufPos * 2);
            bytesWritten += written;
            sdWriteBufPos = 0;
        }
    }
}

void updateWaveAndAnomaly() {
    int16_t peak = currentPeak;

    // Store in buffer
    audioBufferLeft[audioBufferIndex] = peak;
    audioBufferRight[audioBufferIndex] = peak;
    audioBufferIndex = (audioBufferIndex + 1) % AUDIO_BUFFER_SIZE;

    // Update waveform display
    int8_t waveVal = constrain(peak / 32, -30, 30);
    waveformData[waveformIndex] = waveVal;
    waveformIndex = (waveformIndex + 1) % WAVEFORM_WIDTH;

    // Anomaly detection
    int16_t signalLevel = abs(peak);
    noiseFloor = (noiseFloor * 31 + signalLevel) / 32;

    if (signalLevel > noiseFloor + anomalyThreshold) {
        if (millis() - lastAnomalyTime > 500) {
            anomalyCount++;
            anomalyFlash = true;
            lastAnomalyTime = millis();
        }
    }
}

void drawWaveform() {
    if (mimic_waveform_canvas == NULL) return;

    // Clear and redraw waveform
    lv_canvas_fill_bg(mimic_waveform_canvas, COLOR_BLACK, LV_OPA_COVER);

    // Draw center line
    lv_draw_line_dsc_t line_dsc;
    lv_draw_line_dsc_init(&line_dsc);
    line_dsc.color = COLOR_CHROME_DARK;
    line_dsc.width = 1;

    lv_point_t center_line[2] = {{0, WAVEFORM_HEIGHT/2}, {WAVEFORM_WIDTH, WAVEFORM_HEIGHT/2}};
    lv_canvas_draw_line(mimic_waveform_canvas, center_line, 2, &line_dsc);

    // Draw waveform
    line_dsc.color = anomalyFlash ? COLOR_TEAL : COLOR_CHROME_BRIGHT;
    line_dsc.width = 2;

    for (int i = 1; i < WAVEFORM_WIDTH; i++) {
        int idx1 = (waveformIndex + i - 1) % WAVEFORM_WIDTH;
        int idx2 = (waveformIndex + i) % WAVEFORM_WIDTH;

        lv_point_t wave_pts[2] = {
            {(lv_coord_t)(i-1), (lv_coord_t)(WAVEFORM_HEIGHT/2 - waveformData[idx1])},
            {(lv_coord_t)i, (lv_coord_t)(WAVEFORM_HEIGHT/2 - waveformData[idx2])}
        };
        lv_canvas_draw_line(mimic_waveform_canvas, wave_pts, 2, &line_dsc);
    }

    // Reset flash after drawing
    if (anomalyFlash && millis() - lastAnomalyTime > 200) {
        anomalyFlash = false;
    }
}

void updateMimicDisplay() {
    if (!mimicRecording) return;

    // Update time display
    unsigned long elapsed = (millis() - recordingStartTime) / 1000;
    int mins = elapsed / 60;
    int secs = elapsed % 60;
    char timeStr[16];
    snprintf(timeStr, sizeof(timeStr), "%02d:%02d", mins, secs);
    lv_label_set_text(mimic_time_label, timeStr);

    // Update anomaly count
    char anomStr[16];
    snprintf(anomStr, sizeof(anomStr), "%d", anomalyCount);
    lv_label_set_text(mimic_anomaly_label, anomStr);

    // Flash background on anomaly
    if (anomalyFlash) {
        lv_obj_set_style_bg_color(mimic_screen, lv_color_hex(0x002020), 0);
    } else {
        lv_obj_set_style_bg_color(mimic_screen, COLOR_BLACK, 0);
    }
}

// Display timer: SD flush + waveform + display (runs every 30ms)
static void display_timer_cb(lv_timer_t *timer) {
    if (mimicRecording) {
        flushRingToSD();
        updateWaveAndAnomaly();
        drawWaveform();
        updateMimicDisplay();
    }
}

void startRecording() {
    mimicRecording = true;
    recordingStartTime = millis();
    sdWriteBufPos = 0;
    anomalyCount = 0;
    noiseFloor = 0;
    waveformIndex = 0;
    bytesWritten = 0;
    memset(waveformData, 0, sizeof(waveformData));

    // Create new WAV file on SD card
    if (sdCardPresent) {
        fileIndex++;
        snprintf(currentFileName, sizeof(currentFileName), "/recordings/EVP_%04d.wav", fileIndex);
        recordingFile = SD_MMC.open(currentFileName, FILE_WRITE);
        if (recordingFile) {
            writeWavHeader(recordingFile, SAMPLE_RATE, 16, 1);  // 16-bit mono
            Serial.printf("Recording to: %s\n", currentFileName);
        }
    }

    lv_label_set_text(mimic_rec_label, "STOP");
    lv_obj_set_style_bg_color(mimic_rec_btn, lv_color_hex(0xFF3333), 0);  // Red when recording
    lv_label_set_text(mimic_status_label, "RECORDING");
    lv_obj_set_style_text_color(mimic_status_label, lv_color_hex(0xFF3333), 0);

    sampleRingHead = 0;
    sampleRingTail = 0;
    sampleCount = 0;
    hpFilterState = 0;
    noiseGateCounter = 0;

    // Start hardware timer for exact 8kHz sampling (125us = 8000Hz)
    audioTaskActive = true;
    if (sampleTimer) {
        esp_timer_start_periodic(sampleTimer, 125);  // 125 microseconds
    }

    if (mimic_timer == NULL) {
        mimic_timer = lv_timer_create(display_timer_cb, 30, NULL);  // 30ms - display + SD flush
    } else {
        lv_timer_resume(mimic_timer);
    }
}

void stopRecording() {
    mimicRecording = false;
    audioTaskActive = false;

    // Stop hardware timer
    if (sampleTimer) {
        esp_timer_stop(sampleTimer);
    }

    recordingDuration = millis() - recordingStartTime;

    // Flush buffer and close WAV file
    if (recordingFile) {
        if (sdWriteBufPos > 0) {
            size_t written = recordingFile.write((uint8_t*)sdWriteBuffer, sdWriteBufPos * 2);
            bytesWritten += written;
            sdWriteBufPos = 0;
        }
        // Calculate actual sample rate and write to header
        uint32_t actualRate = SAMPLE_RATE;
        if (recordingDuration > 0) {
            uint32_t totalSamples = bytesWritten / 2;  // mono 16-bit = 2 bytes per sample
            actualRate = (uint32_t)((uint64_t)totalSamples * 1000 / recordingDuration);
            // No clamp - write actual rate so playback timing matches exactly
            Serial.printf("Actual rate: %lu Hz (%lu samples in %lu ms)\n", actualRate, totalSamples, recordingDuration);
        }
        // Update header with actual data size and sample rate
        uint32_t fileSize = 36 + bytesWritten;
        recordingFile.seek(4);
        recordingFile.write((uint8_t*)&fileSize, 4);
        recordingFile.seek(24);
        recordingFile.write((uint8_t*)&actualRate, 4);
        uint32_t byteRate = actualRate * 1 * 16 / 8;  // mono 16-bit
        recordingFile.seek(28);
        recordingFile.write((uint8_t*)&byteRate, 4);
        recordingFile.seek(40);
        recordingFile.write((uint8_t*)&bytesWritten, 4);
        recordingFile.close();
        Serial.printf("Saved: %s (%lu bytes)\n", currentFileName, bytesWritten);

        // Refresh the recordings list
        scanRecordings();
    }

    lv_label_set_text(mimic_rec_label, "REC");
    lv_obj_set_style_bg_color(mimic_rec_btn, COLOR_TEAL, 0);

    if (sdCardPresent && bytesWritten > 0) {
        lv_label_set_text(mimic_status_label, "SAVED!");
        lv_obj_set_style_text_color(mimic_status_label, COLOR_TEAL, 0);
    } else if (!sdCardPresent) {
        lv_label_set_text(mimic_status_label, "NO SD");
        lv_obj_set_style_text_color(mimic_status_label, COLOR_DIM, 0);
    } else {
        lv_label_set_text(mimic_status_label, "READY");
        lv_obj_set_style_text_color(mimic_status_label, COLOR_TEAL, 0);
    }

    lv_obj_set_style_bg_color(mimic_screen, COLOR_BLACK, 0);

    audioTaskActive = false;  // Stop FreeRTOS sampling task

    if (mimic_timer != NULL) {
        lv_timer_pause(mimic_timer);
    }
}

static void mimic_rec_btn_event(lv_event_t *e) {
    if (mimicRecording) {
        stopRecording();
    } else {
        startRecording();
    }
}

static void mimic_nr_btn_event(lv_event_t *e) {
    noiseReductionEnabled = !noiseReductionEnabled;
    lv_obj_t *btn = lv_event_get_target(e);
    if (noiseReductionEnabled) {
        lv_obj_set_style_bg_color(btn, COLOR_TEAL, 0);
    } else {
        lv_obj_set_style_bg_color(btn, COLOR_CHROME_DARK, 0);
    }
}

static void mimic_back_btn_event(lv_event_t *e) {
    stopRecording();
    load_menu_screen();
}

static void anomaly_reset_event(lv_event_t *e) {
    anomalyCount = 0;
    if (mimic_anomaly_label != NULL) {
        lv_label_set_text(mimic_anomaly_label, "0");
    }
}

// ============== PLAYER PANEL FUNCTIONS ==============
static void player_anim_cb(lv_timer_t *timer) {
    if (isPlaying && player_progress_bar != NULL) {
        player_progress += 1;
        if (player_progress > 100) player_progress = 0;
        lv_bar_set_value(player_progress_bar, player_progress, LV_ANIM_ON);

        // Update fake time display (for visual feedback)
        int fakeSecs = player_progress * 3;  // Assume ~5 min max
        int mins = fakeSecs / 60;
        int secs = fakeSecs % 60;
        char timeStr[16];
        snprintf(timeStr, sizeof(timeStr), "%d:%02d", mins, secs);
        if (player_time_label != NULL) {
            lv_label_set_text(player_time_label, timeStr);
        }
    }
}

void updatePlayerDisplay() {
    if (totalRecordings > 0 && player_filename_label != NULL) {
        lv_label_set_text(player_filename_label, playbackFiles[currentPlaybackFile]);
    } else if (player_filename_label != NULL) {
        lv_label_set_text(player_filename_label, "No recordings");
    }
}

static void player_close_event(lv_event_t *e) {
    if (player_panel != NULL) {
        // Stop actual audio playback
        stopPlayback();

        // Animate slide up - FULL SCREEN
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, player_panel);
        lv_anim_set_values(&a, lv_obj_get_y(player_panel), -320);
        lv_anim_set_time(&a, 250);
        lv_anim_set_exec_cb(&a, (lv_anim_exec_xcb_t)lv_obj_set_y);
        lv_anim_start(&a);
        playerVisible = false;
    }
}

static void player_play_event(lv_event_t *e) {
    lv_obj_t *btn = lv_event_get_target(e);
    lv_obj_t *label = lv_obj_get_child(btn, 0);

    if (!isPlaying) {
        // Start playback
        if (totalRecordings == 0) {
            if (player_status_label != NULL) {
                lv_label_set_text(player_status_label, "NO FILES");
                lv_obj_set_style_text_color(player_status_label, lv_color_hex(0xFF6666), 0);
            }
            return;
        }

        if (!i2sInitialized) {
            if (player_status_label != NULL) {
                lv_label_set_text(player_status_label, "NO AUDIO OUT");
                lv_obj_set_style_text_color(player_status_label, lv_color_hex(0xFF6666), 0);
            }
            return;
        }

        // Start actual playback
        if (startPlayback(playbackFiles[currentPlaybackFile])) {
            lv_label_set_text(label, LV_SYMBOL_PAUSE);
            lv_obj_set_style_bg_color(btn, lv_color_hex(0xFF6600), 0);  // Orange when playing

            if (player_status_label != NULL) {
                lv_label_set_text(player_status_label, "PLAYING");
                lv_obj_set_style_text_color(player_status_label, COLOR_TEAL, 0);
            }

            // Start playback timer (feeds audio data)
            if (playback_timer == NULL) {
                playback_timer = lv_timer_create(playbackTimerCallback, 20, NULL);
            }
        } else {
            if (player_status_label != NULL) {
                lv_label_set_text(player_status_label, "PLAY ERROR");
                lv_obj_set_style_text_color(player_status_label, lv_color_hex(0xFF6666), 0);
            }
        }
    } else {
        // Stop playback
        stopPlayback();

        lv_label_set_text(label, LV_SYMBOL_PLAY);
        lv_obj_set_style_bg_color(btn, COLOR_TEAL, 0);

        if (player_status_label != NULL) {
            lv_label_set_text(player_status_label, "STOPPED");
            lv_obj_set_style_text_color(player_status_label, COLOR_DIM, 0);
        }
    }
}

static void player_prev_event(lv_event_t *e) {
    if (totalRecordings > 0) {
        stopPlayback();  // Stop current playback when switching
        currentPlaybackFile--;
        if (currentPlaybackFile < 0) currentPlaybackFile = totalRecordings - 1;
        updatePlayerDisplay();

        // Reset play button
        if (player_play_btn != NULL) {
            lv_obj_t *label = lv_obj_get_child(player_play_btn, 0);
            if (label) lv_label_set_text(label, LV_SYMBOL_PLAY);
            lv_obj_set_style_bg_color(player_play_btn, COLOR_TEAL, 0);
        }
        if (player_status_label != NULL) {
            lv_label_set_text(player_status_label, "STOPPED");
            lv_obj_set_style_text_color(player_status_label, COLOR_DIM, 0);
        }
    }
}

static void player_next_event(lv_event_t *e) {
    if (totalRecordings > 0) {
        stopPlayback();  // Stop current playback when switching
        currentPlaybackFile++;
        if (currentPlaybackFile >= totalRecordings) currentPlaybackFile = 0;
        updatePlayerDisplay();

        // Reset play button
        if (player_play_btn != NULL) {
            lv_obj_t *label = lv_obj_get_child(player_play_btn, 0);
            if (label) lv_label_set_text(label, LV_SYMBOL_PLAY);
            lv_obj_set_style_bg_color(player_play_btn, COLOR_TEAL, 0);
        }
        if (player_status_label != NULL) {
            lv_label_set_text(player_status_label, "STOPPED");
            lv_obj_set_style_text_color(player_status_label, COLOR_DIM, 0);
        }
    }
}

static void player_delete_event(lv_event_t *e) {
    if (totalRecordings > 0) {
        stopPlayback();  // Stop playback before deleting
        deleteCurrentRecording();
        updatePlayerDisplay();

        // Update status
        if (player_status_label != NULL) {
            lv_label_set_text(player_status_label, "DELETED");
            lv_obj_set_style_text_color(player_status_label, lv_color_hex(0xFF6666), 0);
        }
        // Reset play button
        if (player_play_btn != NULL) {
            lv_obj_t *label = lv_obj_get_child(player_play_btn, 0);
            if (label) lv_label_set_text(label, LV_SYMBOL_PLAY);
            lv_obj_set_style_bg_color(player_play_btn, COLOR_TEAL, 0);
        }
    }
}

void showPlayer() {
    if (player_panel == NULL) return;

    scanRecordings();
    currentPlaybackFile = totalRecordings > 0 ? totalRecordings - 1 : 0;  // Start with latest
    updatePlayerDisplay();

    // Reset player state
    isPlaying = false;
    player_progress = 0;
    if (player_progress_bar != NULL) {
        lv_bar_set_value(player_progress_bar, 0, LV_ANIM_OFF);
    }
    if (player_time_label != NULL) {
        lv_label_set_text(player_time_label, "0:00");
    }
    if (player_status_label != NULL) {
        lv_label_set_text(player_status_label, "STOPPED");
        lv_obj_set_style_text_color(player_status_label, COLOR_DIM, 0);
    }

    // Animate slide down - FULL SCREEN
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, player_panel);
    lv_anim_set_values(&a, -320, 0);
    lv_anim_set_time(&a, 250);
    lv_anim_set_exec_cb(&a, (lv_anim_exec_xcb_t)lv_obj_set_y);
    lv_anim_start(&a);
    playerVisible = true;
}

static void player_btn_event(lv_event_t *e) {
    if (!playerVisible) {
        showPlayer();
    } else {
        player_close_event(e);
    }
}

void createPlayerPanel(lv_obj_t *parent) {
    // FULL SCREEN slide-down player panel
    player_panel = lv_obj_create(parent);
    lv_obj_set_size(player_panel, 172, 320);
    lv_obj_set_pos(player_panel, 0, -320);  // Hidden above screen
    lv_obj_set_style_bg_color(player_panel, COLOR_BLACK, 0);
    lv_obj_set_style_border_width(player_panel, 0, 0);
    lv_obj_set_style_radius(player_panel, 0, 0);
    lv_obj_set_style_pad_all(player_panel, 0, 0);
    lv_obj_clear_flag(player_panel, LV_OBJ_FLAG_SCROLLABLE);

    // Chrome top accent
    lv_obj_t *chrome_top = lv_obj_create(player_panel);
    lv_obj_set_size(chrome_top, 172, 2);
    lv_obj_align(chrome_top, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_bg_color(chrome_top, COLOR_CHROME_BRIGHT, 0);
    lv_obj_set_style_border_width(chrome_top, 0, 0);

    // Player title with shadow
    lv_obj_t *title_shadow = lv_label_create(player_panel);
    lv_label_set_text(title_shadow, "PLAYBACK");
    lv_obj_set_style_text_color(title_shadow, COLOR_CHROME_SHADOW, 0);
    lv_obj_set_style_text_font(title_shadow, &lv_font_montserrat_18, 0);
    lv_obj_align(title_shadow, LV_ALIGN_TOP_MID, 1, 11);

    lv_obj_t *title = lv_label_create(player_panel);
    lv_label_set_text(title, "PLAYBACK");
    lv_obj_set_style_text_color(title, COLOR_TEAL, 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_18, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 10);

    // Chrome separator
    lv_obj_t *line1 = lv_obj_create(player_panel);
    lv_obj_set_size(line1, 160, 2);
    lv_obj_align(line1, LV_ALIGN_TOP_MID, 0, 38);
    lv_obj_set_style_bg_color(line1, COLOR_CHROME_MID, 0);
    lv_obj_set_style_border_width(line1, 0, 0);

    // File counter
    lv_obj_t *file_counter = lv_label_create(player_panel);
    lv_label_set_text(file_counter, "EVP RECORDINGS");
    lv_obj_set_style_text_color(file_counter, COLOR_CHROME_MID, 0);
    lv_obj_set_style_text_font(file_counter, &lv_font_montserrat_12, 0);
    lv_obj_align(file_counter, LV_ALIGN_TOP_MID, 0, 50);

    // Filename display - BIG
    player_filename_label = lv_label_create(player_panel);
    lv_label_set_text(player_filename_label, "No recordings");
    lv_obj_set_style_text_color(player_filename_label, COLOR_WHITE, 0);
    lv_obj_set_style_text_font(player_filename_label, &lv_font_montserrat_20, 0);
    lv_obj_set_width(player_filename_label, 160);
    lv_label_set_long_mode(player_filename_label, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_align(player_filename_label, LV_ALIGN_TOP_MID, 0, 70);

    // Status label (PLAYING / PAUSED / STOPPED)
    player_status_label = lv_label_create(player_panel);
    lv_label_set_text(player_status_label, "STOPPED");
    lv_obj_set_style_text_color(player_status_label, COLOR_DIM, 0);
    lv_obj_set_style_text_font(player_status_label, &lv_font_montserrat_14, 0);
    lv_obj_align(player_status_label, LV_ALIGN_TOP_MID, 0, 100);

    // Progress bar with chrome frame
    lv_obj_t *prog_frame = lv_obj_create(player_panel);
    lv_obj_set_size(prog_frame, 152, 20);
    lv_obj_align(prog_frame, LV_ALIGN_TOP_MID, 0, 130);
    lv_obj_set_style_bg_color(prog_frame, COLOR_CHROME_DARK, 0);
    lv_obj_set_style_border_color(prog_frame, COLOR_CHROME_BRIGHT, 0);
    lv_obj_set_style_border_width(prog_frame, 1, 0);
    lv_obj_set_style_border_side(prog_frame, LV_BORDER_SIDE_TOP | LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_radius(prog_frame, 4, 0);
    lv_obj_clear_flag(prog_frame, LV_OBJ_FLAG_SCROLLABLE);

    player_progress_bar = lv_bar_create(player_panel);
    lv_obj_set_size(player_progress_bar, 144, 12);
    lv_obj_align(player_progress_bar, LV_ALIGN_TOP_MID, 0, 134);
    lv_bar_set_range(player_progress_bar, 0, 100);
    lv_bar_set_value(player_progress_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(player_progress_bar, COLOR_DARK, LV_PART_MAIN);
    lv_obj_set_style_bg_color(player_progress_bar, COLOR_TEAL, LV_PART_INDICATOR);
    lv_obj_set_style_radius(player_progress_bar, 3, LV_PART_MAIN);
    lv_obj_set_style_radius(player_progress_bar, 3, LV_PART_INDICATOR);

    // Time display
    player_time_label = lv_label_create(player_panel);
    lv_label_set_text(player_time_label, "0:00");
    lv_obj_set_style_text_color(player_time_label, COLOR_WHITE, 0);
    lv_obj_set_style_text_font(player_time_label, &lv_font_montserrat_14, 0);
    lv_obj_align(player_time_label, LV_ALIGN_TOP_MID, 0, 158);

    // Chrome separator
    lv_obj_t *line2 = lv_obj_create(player_panel);
    lv_obj_set_size(line2, 160, 2);
    lv_obj_align(line2, LV_ALIGN_TOP_MID, 0, 185);
    lv_obj_set_style_bg_color(line2, COLOR_CHROME_MID, 0);
    lv_obj_set_style_border_width(line2, 0, 0);

    // Transport controls - BIGGER
    // Previous button
    player_prev_btn = lv_btn_create(player_panel);
    lv_obj_set_size(player_prev_btn, 50, 50);
    lv_obj_align(player_prev_btn, LV_ALIGN_TOP_LEFT, 15, 200);
    lv_obj_set_style_bg_color(player_prev_btn, COLOR_BLACK, 0);
    lv_obj_set_style_border_color(player_prev_btn, COLOR_CHROME_BRIGHT, 0);
    lv_obj_set_style_border_width(player_prev_btn, 1, 0);
    lv_obj_set_style_border_side(player_prev_btn, LV_BORDER_SIDE_TOP | LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_radius(player_prev_btn, 8, 0);
    lv_obj_add_event_cb(player_prev_btn, player_prev_event, LV_EVENT_CLICKED, NULL);
    lv_obj_t *prev_lbl = lv_label_create(player_prev_btn);
    lv_label_set_text(prev_lbl, LV_SYMBOL_PREV);
    lv_obj_set_style_text_color(prev_lbl, COLOR_WHITE, 0);
    lv_obj_set_style_text_font(prev_lbl, &lv_font_montserrat_18, 0);
    lv_obj_center(prev_lbl);

    // Play/Pause button - BIG center
    player_play_btn = lv_btn_create(player_panel);
    lv_obj_set_size(player_play_btn, 60, 50);
    lv_obj_align(player_play_btn, LV_ALIGN_TOP_MID, 0, 200);
    lv_obj_set_style_bg_color(player_play_btn, COLOR_TEAL, 0);
    lv_obj_set_style_radius(player_play_btn, 8, 0);
    lv_obj_add_event_cb(player_play_btn, player_play_event, LV_EVENT_CLICKED, NULL);
    lv_obj_t *play_lbl = lv_label_create(player_play_btn);
    lv_label_set_text(play_lbl, LV_SYMBOL_PLAY);
    lv_obj_set_style_text_color(play_lbl, COLOR_BLACK, 0);
    lv_obj_set_style_text_font(play_lbl, &lv_font_montserrat_22, 0);
    lv_obj_center(play_lbl);

    // Next button
    player_next_btn = lv_btn_create(player_panel);
    lv_obj_set_size(player_next_btn, 50, 50);
    lv_obj_align(player_next_btn, LV_ALIGN_TOP_RIGHT, -15, 200);
    lv_obj_set_style_bg_color(player_next_btn, COLOR_BLACK, 0);
    lv_obj_set_style_border_color(player_next_btn, COLOR_CHROME_BRIGHT, 0);
    lv_obj_set_style_border_width(player_next_btn, 1, 0);
    lv_obj_set_style_border_side(player_next_btn, LV_BORDER_SIDE_TOP | LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_radius(player_next_btn, 8, 0);
    lv_obj_add_event_cb(player_next_btn, player_next_event, LV_EVENT_CLICKED, NULL);
    lv_obj_t *next_lbl = lv_label_create(player_next_btn);
    lv_label_set_text(next_lbl, LV_SYMBOL_NEXT);
    lv_obj_set_style_text_color(next_lbl, COLOR_WHITE, 0);
    lv_obj_set_style_text_font(next_lbl, &lv_font_montserrat_18, 0);
    lv_obj_center(next_lbl);

    // DELETE button - red, dangerous!
    lv_obj_t *delete_btn = lv_btn_create(player_panel);
    lv_obj_set_size(delete_btn, 100, 32);
    lv_obj_align(delete_btn, LV_ALIGN_TOP_MID, 0, 260);
    lv_obj_set_style_bg_color(delete_btn, lv_color_hex(0x660000), 0);
    lv_obj_set_style_border_color(delete_btn, lv_color_hex(0xFF3333), 0);
    lv_obj_set_style_border_width(delete_btn, 1, 0);
    lv_obj_set_style_radius(delete_btn, 6, 0);
    lv_obj_add_event_cb(delete_btn, player_delete_event, LV_EVENT_CLICKED, NULL);
    lv_obj_t *del_lbl = lv_label_create(delete_btn);
    lv_label_set_text(del_lbl, LV_SYMBOL_TRASH " DELETE");
    lv_obj_set_style_text_color(del_lbl, lv_color_hex(0xFF6666), 0);
    lv_obj_set_style_text_font(del_lbl, &lv_font_montserrat_14, 0);
    lv_obj_center(del_lbl);

    // Close button at bottom
    player_close_btn = lv_btn_create(player_panel);
    lv_obj_set_size(player_close_btn, 100, 32);
    lv_obj_align(player_close_btn, LV_ALIGN_BOTTOM_MID, 0, -10);
    lv_obj_set_style_bg_color(player_close_btn, COLOR_BLACK, 0);
    lv_obj_set_style_border_color(player_close_btn, COLOR_DIM, 0);
    lv_obj_set_style_border_width(player_close_btn, 1, 0);
    lv_obj_set_style_radius(player_close_btn, 6, 0);
    lv_obj_add_event_cb(player_close_btn, player_close_event, LV_EVENT_CLICKED, NULL);
    lv_obj_t *close_lbl = lv_label_create(player_close_btn);
    lv_label_set_text(close_lbl, "CLOSE");
    lv_obj_set_style_text_color(close_lbl, COLOR_WHITE, 0);
    lv_obj_set_style_text_font(close_lbl, &lv_font_montserrat_14, 0);
    lv_obj_center(close_lbl);
}

// ============== MIMIC SCREEN ==============
void load_mimic_screen() {
    lv_obj_t *old_scr = lv_scr_act();

    mimic_screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(mimic_screen, COLOR_BLACK, 0);

    // -------- Chrome top accent --------
    lv_obj_t *chrome_top = lv_obj_create(mimic_screen);
    lv_obj_set_size(chrome_top, 172, 2);
    lv_obj_align(chrome_top, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_bg_color(chrome_top, COLOR_CHROME_BRIGHT, 0);
    lv_obj_set_style_border_width(chrome_top, 0, 0);

    // -------- Title --------
    lv_obj_t *title_shadow = lv_label_create(mimic_screen);
    lv_label_set_text(title_shadow, "MIMIC");
    lv_obj_set_style_text_color(title_shadow, COLOR_CHROME_SHADOW, 0);
    lv_obj_set_style_text_font(title_shadow, &lv_font_montserrat_18, 0);
    lv_obj_align(title_shadow, LV_ALIGN_TOP_MID, 1, 7);

    lv_obj_t *title = lv_label_create(mimic_screen);
    lv_label_set_text(title, "MIMIC");
    lv_obj_set_style_text_color(title, COLOR_TEAL, 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_18, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 6);

    lv_obj_t *subtitle = lv_label_create(mimic_screen);
    lv_label_set_text(subtitle, "EVP RECORDER");
    lv_obj_set_style_text_color(subtitle, COLOR_CHROME_MID, 0);
    lv_obj_set_style_text_font(subtitle, &lv_font_montserrat_12, 0);
    lv_obj_align(subtitle, LV_ALIGN_TOP_MID, 0, 28);

    // -------- Chrome separator --------
    lv_obj_t *line1 = lv_obj_create(mimic_screen);
    lv_obj_set_size(line1, 160, 2);
    lv_obj_align(line1, LV_ALIGN_TOP_MID, 0, 44);
    lv_obj_set_style_bg_color(line1, COLOR_CHROME_MID, 0);
    lv_obj_set_style_border_width(line1, 0, 0);

    // -------- Status and Time --------
    mimic_status_label = lv_label_create(mimic_screen);
    lv_label_set_text(mimic_status_label, "READY");
    lv_obj_set_style_text_color(mimic_status_label, COLOR_TEAL, 0);
    lv_obj_set_style_text_font(mimic_status_label, &lv_font_montserrat_14, 0);
    lv_obj_align(mimic_status_label, LV_ALIGN_TOP_LEFT, 12, 52);

    mimic_time_label = lv_label_create(mimic_screen);
    lv_label_set_text(mimic_time_label, "00:00");
    lv_obj_set_style_text_color(mimic_time_label, COLOR_WHITE, 0);
    lv_obj_set_style_text_font(mimic_time_label, &lv_font_montserrat_14, 0);
    lv_obj_align(mimic_time_label, LV_ALIGN_TOP_RIGHT, -12, 52);

    // -------- Waveform display with chrome frame --------
    lv_obj_t *wave_frame = lv_obj_create(mimic_screen);
    lv_obj_set_size(wave_frame, 152, 72);
    lv_obj_align(wave_frame, LV_ALIGN_TOP_MID, 0, 72);
    lv_obj_set_style_bg_color(wave_frame, COLOR_CHROME_DARK, 0);
    lv_obj_set_style_border_color(wave_frame, COLOR_CHROME_BRIGHT, 0);
    lv_obj_set_style_border_width(wave_frame, 1, 0);
    lv_obj_set_style_border_side(wave_frame, LV_BORDER_SIDE_TOP | LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_radius(wave_frame, 6, 0);
    lv_obj_clear_flag(wave_frame, LV_OBJ_FLAG_SCROLLABLE);

    // Canvas for waveform
    static lv_color_t cbuf[LV_CANVAS_BUF_SIZE_TRUE_COLOR(WAVEFORM_WIDTH, WAVEFORM_HEIGHT)];
    mimic_waveform_canvas = lv_canvas_create(mimic_screen);
    lv_canvas_set_buffer(mimic_waveform_canvas, cbuf, WAVEFORM_WIDTH, WAVEFORM_HEIGHT, LV_IMG_CF_TRUE_COLOR);
    lv_obj_align(mimic_waveform_canvas, LV_ALIGN_TOP_MID, 0, 78);
    lv_canvas_fill_bg(mimic_waveform_canvas, COLOR_BLACK, LV_OPA_COVER);

    // -------- Anomaly indicator --------
    lv_obj_t *anom_title = lv_label_create(mimic_screen);
    lv_label_set_text(anom_title, "ANOMALIES");
    lv_obj_set_style_text_color(anom_title, COLOR_CHROME_MID, 0);
    lv_obj_set_style_text_font(anom_title, &lv_font_montserrat_12, 0);
    lv_obj_align(anom_title, LV_ALIGN_TOP_LEFT, 12, 152);

    mimic_anomaly_label = lv_label_create(mimic_screen);
    lv_label_set_text(mimic_anomaly_label, "0");
    lv_obj_set_style_text_color(mimic_anomaly_label, COLOR_TEAL, 0);
    lv_obj_set_style_text_font(mimic_anomaly_label, &lv_font_montserrat_24, 0);
    lv_obj_align(mimic_anomaly_label, LV_ALIGN_TOP_LEFT, 12, 166);

    // Reset button for anomaly counter
    lv_obj_t *reset_btn = lv_btn_create(mimic_screen);
    lv_obj_set_size(reset_btn, 36, 22);
    lv_obj_align(reset_btn, LV_ALIGN_TOP_LEFT, 50, 170);
    lv_obj_set_style_bg_color(reset_btn, COLOR_BLACK, 0);
    lv_obj_set_style_border_color(reset_btn, COLOR_DIM, 0);
    lv_obj_set_style_border_width(reset_btn, 1, 0);
    lv_obj_set_style_radius(reset_btn, 3, 0);
    lv_obj_add_event_cb(reset_btn, anomaly_reset_event, LV_EVENT_CLICKED, NULL);

    lv_obj_t *reset_lbl = lv_label_create(reset_btn);
    lv_label_set_text(reset_lbl, "CLR");
    lv_obj_set_style_text_color(reset_lbl, COLOR_DIM, 0);
    lv_obj_set_style_text_font(reset_lbl, &lv_font_montserrat_12, 0);
    lv_obj_center(reset_lbl);

    // -------- Noise Reduction toggle --------
    lv_obj_t *nr_title = lv_label_create(mimic_screen);
    lv_label_set_text(nr_title, "STEREO NR");
    lv_obj_set_style_text_color(nr_title, COLOR_CHROME_MID, 0);
    lv_obj_set_style_text_font(nr_title, &lv_font_montserrat_12, 0);
    lv_obj_align(nr_title, LV_ALIGN_TOP_RIGHT, -12, 152);

    mimic_nr_btn = lv_btn_create(mimic_screen);
    lv_obj_set_size(mimic_nr_btn, 50, 28);
    lv_obj_align(mimic_nr_btn, LV_ALIGN_TOP_RIGHT, -12, 168);
    lv_obj_set_style_bg_color(mimic_nr_btn, COLOR_TEAL, 0);  // ON by default
    lv_obj_set_style_border_color(mimic_nr_btn, COLOR_CHROME_BRIGHT, 0);
    lv_obj_set_style_border_width(mimic_nr_btn, 1, 0);
    lv_obj_set_style_radius(mimic_nr_btn, 4, 0);
    lv_obj_add_event_cb(mimic_nr_btn, mimic_nr_btn_event, LV_EVENT_CLICKED, NULL);

    lv_obj_t *nr_label = lv_label_create(mimic_nr_btn);
    lv_label_set_text(nr_label, "ON");
    lv_obj_set_style_text_color(nr_label, COLOR_BLACK, 0);
    lv_obj_set_style_text_font(nr_label, &lv_font_montserrat_14, 0);
    lv_obj_center(nr_label);

    // -------- Chrome separator --------
    lv_obj_t *line2 = lv_obj_create(mimic_screen);
    lv_obj_set_size(line2, 160, 2);
    lv_obj_align(line2, LV_ALIGN_TOP_MID, 0, 202);
    lv_obj_set_style_bg_color(line2, COLOR_CHROME_MID, 0);
    lv_obj_set_style_border_width(line2, 0, 0);

    // -------- Record button with chrome frame --------
    lv_obj_t *rec_frame = lv_obj_create(mimic_screen);
    lv_obj_set_size(rec_frame, 74, 74);
    lv_obj_align(rec_frame, LV_ALIGN_TOP_MID, 0, 212);
    lv_obj_set_style_bg_color(rec_frame, COLOR_CHROME_DARK, 0);
    lv_obj_set_style_border_color(rec_frame, COLOR_CHROME_BRIGHT, 0);
    lv_obj_set_style_border_width(rec_frame, 2, 0);
    lv_obj_set_style_radius(rec_frame, LV_RADIUS_CIRCLE, 0);
    lv_obj_clear_flag(rec_frame, LV_OBJ_FLAG_CLICKABLE);

    mimic_rec_btn = lv_btn_create(mimic_screen);
    lv_obj_set_size(mimic_rec_btn, 64, 64);
    lv_obj_align(mimic_rec_btn, LV_ALIGN_TOP_MID, 0, 217);
    lv_obj_set_style_bg_color(mimic_rec_btn, COLOR_TEAL, 0);
    lv_obj_set_style_radius(mimic_rec_btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_add_event_cb(mimic_rec_btn, mimic_rec_btn_event, LV_EVENT_CLICKED, NULL);

    mimic_rec_label = lv_label_create(mimic_rec_btn);
    lv_label_set_text(mimic_rec_label, "REC");
    lv_obj_set_style_text_color(mimic_rec_label, COLOR_BLACK, 0);
    lv_obj_set_style_text_font(mimic_rec_label, &lv_font_montserrat_16, 0);
    lv_obj_center(mimic_rec_label);

    // -------- Back button (custom for MIMIC to stop recording) --------
    lv_obj_t *back_btn = lv_btn_create(mimic_screen);
    lv_obj_set_size(back_btn, 50, 26);
    lv_obj_align(back_btn, LV_ALIGN_BOTTOM_LEFT, 8, -8);
    lv_obj_set_style_bg_color(back_btn, COLOR_BLACK, 0);
    lv_obj_set_style_border_color(back_btn, COLOR_DIM, 0);
    lv_obj_set_style_border_width(back_btn, 1, 0);
    lv_obj_set_style_radius(back_btn, 4, 0);
    lv_obj_add_event_cb(back_btn, mimic_back_btn_event, LV_EVENT_CLICKED, NULL);

    lv_obj_t *back_label = lv_label_create(back_btn);
    lv_label_set_text(back_label, LV_SYMBOL_LEFT);
    lv_obj_set_style_text_color(back_label, COLOR_WHITE, 0);
    lv_obj_center(back_label);

    // -------- Player button (shows slide-down player) --------
    lv_obj_t *player_open_btn = lv_btn_create(mimic_screen);
    lv_obj_set_size(player_open_btn, 50, 26);
    lv_obj_align(player_open_btn, LV_ALIGN_BOTTOM_RIGHT, -8, -8);
    lv_obj_set_style_bg_color(player_open_btn, COLOR_BLACK, 0);
    lv_obj_set_style_border_color(player_open_btn, COLOR_DIM, 0);
    lv_obj_set_style_border_width(player_open_btn, 1, 0);
    lv_obj_set_style_radius(player_open_btn, 4, 0);
    lv_obj_add_event_cb(player_open_btn, player_btn_event, LV_EVENT_CLICKED, NULL);

    lv_obj_t *player_open_label = lv_label_create(player_open_btn);
    lv_label_set_text(player_open_label, LV_SYMBOL_LIST);
    lv_obj_set_style_text_color(player_open_label, COLOR_WHITE, 0);
    lv_obj_center(player_open_label);

    // Initialize waveform
    memset(waveformData, 0, sizeof(waveformData));
    playerVisible = false;

    // Create the slide-down player panel (hidden initially)
    createPlayerPanel(mimic_screen);

    lv_scr_load(mimic_screen);
    if (old_scr && old_scr != mimic_screen) {
        lv_obj_del(old_scr);
    }
}

// ============== TAROT CARD DATA ==============
// Major Arcana (22 cards)
const char* majorArcana[] = {
    "The Fool", "The Magician", "High Priestess", "The Empress", "The Emperor",
    "The Hierophant", "The Lovers", "The Chariot", "Strength", "The Hermit",
    "Wheel of Fortune", "Justice", "The Hanged Man", "Death", "Temperance",
    "The Devil", "The Tower", "The Star", "The Moon", "The Sun",
    "Judgement", "The World"
};

const char* majorMeanings[] = {
    "New beginnings, innocence, spontaneity",
    "Willpower, creation, manifestation",
    "Intuition, mystery, inner knowledge",
    "Abundance, nurturing, fertility",
    "Authority, structure, control",
    "Tradition, conformity, beliefs",
    "Love, harmony, relationships",
    "Determination, willpower, success",
    "Courage, patience, inner strength",
    "Soul-searching, introspection, guidance",
    "Change, cycles, fate",
    "Fairness, truth, law",
    "Surrender, letting go, new perspective",
    "Transformation, endings, change",
    "Balance, moderation, patience",
    "Bondage, materialism, ignorance",
    "Sudden change, upheaval, revelation",
    "Hope, faith, renewal",
    "Illusion, fear, anxiety",
    "Joy, success, vitality",
    "Reflection, reckoning, awakening",
    "Completion, achievement, travel"
};

// Minor Arcana suits
const char* suits[] = {"Wands", "Cups", "Swords", "Pentacles"};
const char* ranks[] = {"Ace", "Two", "Three", "Four", "Five", "Six", "Seven",
                       "Eight", "Nine", "Ten", "Page", "Knight", "Queen", "King"};

// Tarot state
int tarotPhase = 0;  // 0=intro, 1=focus, 2=dealing, 3=reading
int drawnCards[3] = {-1, -1, -1};
bool cardReversed[3] = {false, false, false};
int currentCardView = 0;

// Tarot UI elements
lv_obj_t *tarot_instruction;
lv_obj_t *tarot_card_labels[3];
lv_obj_t *tarot_meaning_label;
lv_obj_t *tarot_deal_btn;

void getCardName(int cardIndex, char* buffer, int bufSize) {
    if (cardIndex < 22) {
        // Major Arcana
        snprintf(buffer, bufSize, "%s", majorArcana[cardIndex]);
    } else {
        // Minor Arcana (22-77)
        int minorIndex = cardIndex - 22;
        int suit = minorIndex / 14;
        int rank = minorIndex % 14;
        snprintf(buffer, bufSize, "%s of %s", ranks[rank], suits[suit]);
    }
}

void getCardMeaning(int cardIndex, bool reversed, char* buffer, int bufSize) {
    if (cardIndex < 22) {
        if (reversed) {
            snprintf(buffer, bufSize, "(Reversed)\n%s", majorMeanings[cardIndex]);
        } else {
            snprintf(buffer, bufSize, "%s", majorMeanings[cardIndex]);
        }
    } else {
        // Simplified meanings for Minor Arcana
        int minorIndex = cardIndex - 22;
        int suit = minorIndex / 14;
        int rank = minorIndex % 14;

        const char* suitMeaning[] = {
            "passion, energy, action",      // Wands
            "emotions, intuition, love",    // Cups
            "intellect, conflict, truth",   // Swords
            "material, wealth, practical"   // Pentacles
        };

        if (reversed) {
            snprintf(buffer, bufSize, "(Reversed)\n%s of %s:\nBlocked %s",
                     ranks[rank], suits[suit], suitMeaning[suit]);
        } else {
            snprintf(buffer, bufSize, "%s of %s:\n%s",
                     ranks[rank], suits[suit], suitMeaning[suit]);
        }
    }
}

void shuffleAndDraw() {
    // Draw 3 random cards from 78-card deck
    bool used[78] = {false};

    for (int i = 0; i < 3; i++) {
        int card;
        do {
            card = random(78);
        } while (used[card]);
        used[card] = true;
        drawnCards[i] = card;
        cardReversed[i] = random(100) < 30;  // 30% chance reversed
    }
}

static void tarot_deal_event(lv_event_t *e);
static void tarot_card_event(lv_event_t *e);
void showTarotReading();
void showTarotCards();

static void tarot_start_event(lv_event_t *e) {
    tarotPhase = 1;
    lv_label_set_text(tarot_instruction, "Focus on your\nquestion...\n\nTap when ready");
    lv_label_set_text(lv_obj_get_child(tarot_deal_btn, 0), "DRAW CARDS");
    lv_obj_remove_event_cb(tarot_deal_btn, tarot_start_event);
    lv_obj_add_event_cb(tarot_deal_btn, tarot_deal_event, LV_EVENT_CLICKED, NULL);
}

static void tarot_deal_event(lv_event_t *e) {
    tarotPhase = 2;
    shuffleAndDraw();
    showTarotCards();
}

static void tarot_card_event(lv_event_t *e) {
    lv_obj_t *btn = lv_event_get_target(e);
    int cardIdx = (int)(intptr_t)lv_event_get_user_data(e);
    currentCardView = cardIdx;
    showTarotReading();
}

static void tarot_back_to_cards(lv_event_t *e) {
    showTarotCards();
}

static void tarot_reset_event(lv_event_t *e) {
    load_tarot_screen();
}

void showTarotCards() {
    // Clear and rebuild screen for card display
    lv_obj_clean(tarot_screen);
    lv_obj_set_style_bg_color(tarot_screen, COLOR_BLACK, 0);

    // Title
    lv_obj_t *title = lv_label_create(tarot_screen);
    lv_label_set_text(title, "YOUR READING");
    lv_obj_set_style_text_color(title, COLOR_TEAL, 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 8);

    // Position labels
    const char* positions[] = {"PAST", "PRESENT", "FUTURE"};

    for (int i = 0; i < 3; i++) {
        // Card container
        lv_obj_t *card_btn = lv_btn_create(tarot_screen);
        lv_obj_set_size(card_btn, 150, 75);
        lv_obj_align(card_btn, LV_ALIGN_TOP_MID, 0, 35 + (i * 85));
        lv_obj_set_style_bg_color(card_btn, COLOR_DARK, 0);
        lv_obj_set_style_border_color(card_btn, COLOR_CHROME_BRIGHT, 0);
        lv_obj_set_style_border_width(card_btn, 1, 0);
        lv_obj_set_style_radius(card_btn, 8, 0);
        lv_obj_add_event_cb(card_btn, tarot_card_event, LV_EVENT_CLICKED, (void*)(intptr_t)i);

        // Position label
        lv_obj_t *pos = lv_label_create(card_btn);
        lv_label_set_text(pos, positions[i]);
        lv_obj_set_style_text_color(pos, COLOR_CHROME_MID, 0);
        lv_obj_set_style_text_font(pos, &lv_font_montserrat_12, 0);
        lv_obj_align(pos, LV_ALIGN_TOP_LEFT, 5, 5);

        // Card name
        char cardName[32];
        getCardName(drawnCards[i], cardName, sizeof(cardName));

        lv_obj_t *name = lv_label_create(card_btn);
        lv_label_set_text(name, cardName);
        lv_obj_set_style_text_color(name, COLOR_WHITE, 0);
        lv_obj_set_style_text_font(name, &lv_font_montserrat_14, 0);
        lv_obj_align(name, LV_ALIGN_CENTER, 0, 5);

        // Reversed indicator
        if (cardReversed[i]) {
            lv_obj_t *rev = lv_label_create(card_btn);
            lv_label_set_text(rev, "(Reversed)");
            lv_obj_set_style_text_color(rev, lv_color_hex(0xFF6666), 0);
            lv_obj_set_style_text_font(rev, &lv_font_montserrat_12, 0);
            lv_obj_align(rev, LV_ALIGN_BOTTOM_MID, 0, -5);
        }
    }

    // New reading button
    lv_obj_t *new_btn = lv_btn_create(tarot_screen);
    lv_obj_set_size(new_btn, 70, 28);
    lv_obj_align(new_btn, LV_ALIGN_BOTTOM_RIGHT, -8, -8);
    lv_obj_set_style_bg_color(new_btn, COLOR_TEAL, 0);
    lv_obj_set_style_radius(new_btn, 4, 0);
    lv_obj_add_event_cb(new_btn, tarot_reset_event, LV_EVENT_CLICKED, NULL);
    lv_obj_t *new_lbl = lv_label_create(new_btn);
    lv_label_set_text(new_lbl, "NEW");
    lv_obj_set_style_text_color(new_lbl, COLOR_BLACK, 0);
    lv_obj_center(new_lbl);

    // Back button
    lv_obj_t *back_btn = lv_btn_create(tarot_screen);
    lv_obj_set_size(back_btn, 50, 28);
    lv_obj_align(back_btn, LV_ALIGN_BOTTOM_LEFT, 8, -8);
    lv_obj_set_style_bg_color(back_btn, COLOR_BLACK, 0);
    lv_obj_set_style_border_color(back_btn, COLOR_DIM, 0);
    lv_obj_set_style_border_width(back_btn, 1, 0);
    lv_obj_set_style_radius(back_btn, 4, 0);
    lv_obj_add_event_cb(back_btn, simple_back_event, LV_EVENT_CLICKED, NULL);
    lv_obj_t *back_label = lv_label_create(back_btn);
    lv_label_set_text(back_label, LV_SYMBOL_LEFT);
    lv_obj_set_style_text_color(back_label, COLOR_WHITE, 0);
    lv_obj_center(back_label);
}

void showTarotReading() {
    // Clear and show single card reading
    lv_obj_clean(tarot_screen);
    lv_obj_set_style_bg_color(tarot_screen, COLOR_BLACK, 0);

    const char* positions[] = {"PAST", "PRESENT", "FUTURE"};

    // Position
    lv_obj_t *pos = lv_label_create(tarot_screen);
    lv_label_set_text(pos, positions[currentCardView]);
    lv_obj_set_style_text_color(pos, COLOR_CHROME_MID, 0);
    lv_obj_set_style_text_font(pos, &lv_font_montserrat_14, 0);
    lv_obj_align(pos, LV_ALIGN_TOP_MID, 0, 10);

    // Card name
    char cardName[32];
    getCardName(drawnCards[currentCardView], cardName, sizeof(cardName));

    lv_obj_t *name = lv_label_create(tarot_screen);
    lv_label_set_text(name, cardName);
    lv_obj_set_style_text_color(name, COLOR_TEAL, 0);
    lv_obj_set_style_text_font(name, &lv_font_montserrat_18, 0);
    lv_obj_align(name, LV_ALIGN_TOP_MID, 0, 30);

    // Chrome separator
    lv_obj_t *line = lv_obj_create(tarot_screen);
    lv_obj_set_size(line, 150, 2);
    lv_obj_align(line, LV_ALIGN_TOP_MID, 0, 60);
    lv_obj_set_style_bg_color(line, COLOR_CHROME_MID, 0);
    lv_obj_set_style_border_width(line, 0, 0);

    // Meaning
    char meaning[128];
    getCardMeaning(drawnCards[currentCardView], cardReversed[currentCardView], meaning, sizeof(meaning));

    lv_obj_t *meaningLabel = lv_label_create(tarot_screen);
    lv_label_set_text(meaningLabel, meaning);
    lv_obj_set_style_text_color(meaningLabel, COLOR_WHITE, 0);
    lv_obj_set_style_text_font(meaningLabel, &lv_font_montserrat_14, 0);
    lv_obj_set_width(meaningLabel, 160);
    lv_label_set_long_mode(meaningLabel, LV_LABEL_LONG_WRAP);
    lv_obj_align(meaningLabel, LV_ALIGN_TOP_MID, 0, 75);

    // Navigation dots
    for (int i = 0; i < 3; i++) {
        lv_obj_t *dot = lv_obj_create(tarot_screen);
        lv_obj_set_size(dot, 10, 10);
        lv_obj_align(dot, LV_ALIGN_CENTER, (i - 1) * 20, 60);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, i == currentCardView ? COLOR_TEAL : COLOR_DIM, 0);
        lv_obj_set_style_border_width(dot, 0, 0);
    }

    // Prev/Next buttons
    if (currentCardView > 0) {
        lv_obj_t *prev = lv_btn_create(tarot_screen);
        lv_obj_set_size(prev, 40, 40);
        lv_obj_align(prev, LV_ALIGN_LEFT_MID, 5, 30);
        lv_obj_set_style_bg_color(prev, COLOR_BLACK, 0);
        lv_obj_set_style_border_color(prev, COLOR_DIM, 0);
        lv_obj_set_style_border_width(prev, 1, 0);
        lv_obj_set_style_radius(prev, 4, 0);
        lv_obj_add_event_cb(prev, [](lv_event_t *e) {
            currentCardView--;
            showTarotReading();
        }, LV_EVENT_CLICKED, NULL);
        lv_obj_t *prev_lbl = lv_label_create(prev);
        lv_label_set_text(prev_lbl, LV_SYMBOL_LEFT);
        lv_obj_set_style_text_color(prev_lbl, COLOR_WHITE, 0);
        lv_obj_center(prev_lbl);
    }

    if (currentCardView < 2) {
        lv_obj_t *next = lv_btn_create(tarot_screen);
        lv_obj_set_size(next, 40, 40);
        lv_obj_align(next, LV_ALIGN_RIGHT_MID, -5, 30);
        lv_obj_set_style_bg_color(next, COLOR_BLACK, 0);
        lv_obj_set_style_border_color(next, COLOR_DIM, 0);
        lv_obj_set_style_border_width(next, 1, 0);
        lv_obj_set_style_radius(next, 4, 0);
        lv_obj_add_event_cb(next, [](lv_event_t *e) {
            currentCardView++;
            showTarotReading();
        }, LV_EVENT_CLICKED, NULL);
        lv_obj_t *next_lbl = lv_label_create(next);
        lv_label_set_text(next_lbl, LV_SYMBOL_RIGHT);
        lv_obj_set_style_text_color(next_lbl, COLOR_WHITE, 0);
        lv_obj_center(next_lbl);
    }

    // Back to all cards
    lv_obj_t *all_btn = lv_btn_create(tarot_screen);
    lv_obj_set_size(all_btn, 100, 32);
    lv_obj_align(all_btn, LV_ALIGN_BOTTOM_MID, 0, -10);
    lv_obj_set_style_bg_color(all_btn, COLOR_BLACK, 0);
    lv_obj_set_style_border_color(all_btn, COLOR_TEAL, 0);
    lv_obj_set_style_border_width(all_btn, 1, 0);
    lv_obj_set_style_radius(all_btn, 6, 0);
    lv_obj_add_event_cb(all_btn, tarot_back_to_cards, LV_EVENT_CLICKED, NULL);
    lv_obj_t *all_lbl = lv_label_create(all_btn);
    lv_label_set_text(all_lbl, "ALL CARDS");
    lv_obj_set_style_text_color(all_lbl, COLOR_TEAL, 0);
    lv_obj_center(all_lbl);
}

// ============== TAROT SCREEN ==============
void load_tarot_screen() {
    lv_obj_t *old_scr = lv_scr_act();

    tarot_screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(tarot_screen, COLOR_BLACK, 0);
    tarotPhase = 0;

    // Chrome top accent
    lv_obj_t *chrome_top = lv_obj_create(tarot_screen);
    lv_obj_set_size(chrome_top, 172, 2);
    lv_obj_align(chrome_top, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_bg_color(chrome_top, COLOR_CHROME_BRIGHT, 0);
    lv_obj_set_style_border_width(chrome_top, 0, 0);

    // Title
    lv_obj_t *title = lv_label_create(tarot_screen);
    lv_label_set_text(title, "TAROT");
    lv_obj_set_style_text_color(title, COLOR_TEAL, 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_22, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 15);

    lv_obj_t *sub = lv_label_create(tarot_screen);
    lv_label_set_text(sub, "78 Card Reading");
    lv_obj_set_style_text_color(sub, COLOR_CHROME_MID, 0);
    lv_obj_set_style_text_font(sub, &lv_font_montserrat_12, 0);
    lv_obj_align(sub, LV_ALIGN_TOP_MID, 0, 42);

    // Chrome separator
    lv_obj_t *line = lv_obj_create(tarot_screen);
    lv_obj_set_size(line, 150, 2);
    lv_obj_align(line, LV_ALIGN_TOP_MID, 0, 62);
    lv_obj_set_style_bg_color(line, COLOR_CHROME_MID, 0);
    lv_obj_set_style_border_width(line, 0, 0);

    // Instruction text
    tarot_instruction = lv_label_create(tarot_screen);
    lv_label_set_text(tarot_instruction, "The cards will\nreveal your\nPast, Present\nand Future\n\nTap to begin");
    lv_obj_set_style_text_color(tarot_instruction, COLOR_WHITE, 0);
    lv_obj_set_style_text_font(tarot_instruction, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_align(tarot_instruction, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(tarot_instruction, LV_ALIGN_CENTER, 0, -10);

    // Begin/Deal button
    tarot_deal_btn = lv_btn_create(tarot_screen);
    lv_obj_set_size(tarot_deal_btn, 120, 45);
    lv_obj_align(tarot_deal_btn, LV_ALIGN_BOTTOM_MID, 0, -50);
    lv_obj_set_style_bg_color(tarot_deal_btn, COLOR_TEAL, 0);
    lv_obj_set_style_radius(tarot_deal_btn, 8, 0);
    lv_obj_add_event_cb(tarot_deal_btn, tarot_start_event, LV_EVENT_CLICKED, NULL);

    lv_obj_t *deal_lbl = lv_label_create(tarot_deal_btn);
    lv_label_set_text(deal_lbl, "BEGIN");
    lv_obj_set_style_text_color(deal_lbl, COLOR_BLACK, 0);
    lv_obj_set_style_text_font(deal_lbl, &lv_font_montserrat_16, 0);
    lv_obj_center(deal_lbl);

    // Back button
    lv_obj_t *back_btn = lv_btn_create(tarot_screen);
    lv_obj_set_size(back_btn, 50, 26);
    lv_obj_align(back_btn, LV_ALIGN_BOTTOM_LEFT, 8, -8);
    lv_obj_set_style_bg_color(back_btn, COLOR_BLACK, 0);
    lv_obj_set_style_border_color(back_btn, COLOR_DIM, 0);
    lv_obj_set_style_border_width(back_btn, 1, 0);
    lv_obj_set_style_radius(back_btn, 4, 0);
    lv_obj_add_event_cb(back_btn, simple_back_event, LV_EVENT_CLICKED, NULL);

    lv_obj_t *back_label = lv_label_create(back_btn);
    lv_label_set_text(back_label, LV_SYMBOL_LEFT);
    lv_obj_set_style_text_color(back_label, COLOR_WHITE, 0);
    lv_obj_center(back_label);

    lv_scr_load(tarot_screen);
    if (old_scr && old_scr != tarot_screen) {
        lv_obj_del(old_scr);
    }
}

// ============== SETTINGS SCREEN ==============
lv_obj_t *erase_status_label;

void eraseAllRecordings() {
    if (!sdCardPresent) {
        if (erase_status_label != NULL) {
            lv_label_set_text(erase_status_label, "No SD Card!");
            lv_obj_set_style_text_color(erase_status_label, lv_color_hex(0xFF6666), 0);
        }
        return;
    }

    File root = SD_MMC.open("/recordings");
    if (!root) {
        if (erase_status_label != NULL) {
            lv_label_set_text(erase_status_label, "Can't open folder");
        }
        return;
    }

    int deleted = 0;
    File entry = root.openNextFile();
    while (entry) {
        if (!entry.isDirectory()) {
            String name = String(entry.name());
            // Handle full path vs filename
            int lastSlash = name.lastIndexOf('/');
            String filename = (lastSlash >= 0) ? name.substring(lastSlash + 1) : name;

            String fullPath = "/recordings/" + filename;
            entry.close();

            if (SD_MMC.remove(fullPath.c_str())) {
                deleted++;
                Serial.printf("Deleted: %s\n", fullPath.c_str());
            }
        } else {
            entry.close();
        }
        entry = root.openNextFile();
    }
    root.close();

    // Reset file index
    fileIndex = 0;
    totalRecordings = 0;

    Serial.printf("Erased %d recordings\n", deleted);

    if (erase_status_label != NULL) {
        char msg[32];
        snprintf(msg, sizeof(msg), "Erased %d files!", deleted);
        lv_label_set_text(erase_status_label, msg);
        lv_obj_set_style_text_color(erase_status_label, COLOR_TEAL, 0);
    }
}

static void erase_btn_event(lv_event_t *e) {
    eraseAllRecordings();
}

// Delete single EVP callback
static void delete_evp_event(lv_event_t *e) {
    int fileIndex = (int)(intptr_t)lv_event_get_user_data(e);
    if (fileIndex >= 0 && fileIndex < totalRecordings) {
        char fullPath[64];
        snprintf(fullPath, sizeof(fullPath), "/recordings/%s", playbackFiles[fileIndex]);
        if (SD_MMC.remove(fullPath)) {
            Serial.printf("Deleted: %s\n", fullPath);
            scanRecordings();
            load_settings_screen();  // Refresh the screen
        }
    }
}

void load_settings_screen() {
    lv_obj_t *old_scr = lv_scr_act();

    settings_screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(settings_screen, COLOR_BLACK, 0);

    // Chrome top accent
    lv_obj_t *chrome_top = lv_obj_create(settings_screen);
    lv_obj_set_size(chrome_top, 172, 2);
    lv_obj_align(chrome_top, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_bg_color(chrome_top, COLOR_CHROME_BRIGHT, 0);
    lv_obj_set_style_border_width(chrome_top, 0, 0);

    lv_obj_t *title = lv_label_create(settings_screen);
    lv_label_set_text(title, "SETTINGS");
    lv_obj_set_style_text_color(title, COLOR_TEAL, 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_18, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 8);

    // Chrome separator
    lv_obj_t *line1 = lv_obj_create(settings_screen);
    lv_obj_set_size(line1, 160, 1);
    lv_obj_align(line1, LV_ALIGN_TOP_MID, 0, 32);
    lv_obj_set_style_bg_color(line1, COLOR_CHROME_MID, 0);
    lv_obj_set_style_border_width(line1, 0, 0);

    // Brightness row (compact)
    lv_obj_t *bright_label = lv_label_create(settings_screen);
    lv_label_set_text(bright_label, "Bright");
    lv_obj_set_style_text_color(bright_label, COLOR_WHITE, 0);
    lv_obj_set_style_text_font(bright_label, &lv_font_montserrat_12, 0);
    lv_obj_align(bright_label, LV_ALIGN_TOP_LEFT, 8, 40);

    lv_obj_t *bright_slider = lv_slider_create(settings_screen);
    lv_obj_set_size(bright_slider, 100, 6);
    lv_obj_align(bright_slider, LV_ALIGN_TOP_RIGHT, -8, 42);
    lv_slider_set_value(bright_slider, 80, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(bright_slider, COLOR_DARK, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bright_slider, COLOR_TEAL, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(bright_slider, COLOR_WHITE, LV_PART_KNOB);
    lv_obj_set_style_pad_all(bright_slider, 2, LV_PART_KNOB);

    // Volume row (compact)
    lv_obj_t *vol_label = lv_label_create(settings_screen);
    lv_label_set_text(vol_label, "Volume");
    lv_obj_set_style_text_color(vol_label, COLOR_WHITE, 0);
    lv_obj_set_style_text_font(vol_label, &lv_font_montserrat_12, 0);
    lv_obj_align(vol_label, LV_ALIGN_TOP_LEFT, 8, 60);

    lv_obj_t *vol_slider = lv_slider_create(settings_screen);
    lv_obj_set_size(vol_slider, 100, 6);
    lv_obj_align(vol_slider, LV_ALIGN_TOP_RIGHT, -8, 62);
    lv_slider_set_value(vol_slider, 70, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(vol_slider, COLOR_DARK, LV_PART_MAIN);
    lv_obj_set_style_bg_color(vol_slider, COLOR_TEAL, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(vol_slider, COLOR_WHITE, LV_PART_KNOB);
    lv_obj_set_style_pad_all(vol_slider, 2, LV_PART_KNOB);

    // Chrome separator
    lv_obj_t *line2 = lv_obj_create(settings_screen);
    lv_obj_set_size(line2, 160, 1);
    lv_obj_align(line2, LV_ALIGN_TOP_MID, 0, 82);
    lv_obj_set_style_bg_color(line2, COLOR_CHROME_MID, 0);
    lv_obj_set_style_border_width(line2, 0, 0);

    // EVP LOG title
    lv_obj_t *evp_title = lv_label_create(settings_screen);
    lv_label_set_text(evp_title, "EVP LOG");
    lv_obj_set_style_text_color(evp_title, COLOR_TEAL, 0);
    lv_obj_set_style_text_font(evp_title, &lv_font_montserrat_14, 0);
    lv_obj_align(evp_title, LV_ALIGN_TOP_MID, 0, 88);

    // SD status (compact, inline)
    lv_obj_t *sd_status = lv_label_create(settings_screen);
    if (sdCardPresent && totalRecordings > 0) {
        char sdMsg[24];
        snprintf(sdMsg, sizeof(sdMsg), "(%d files)", totalRecordings);
        lv_label_set_text(sd_status, sdMsg);
        lv_obj_set_style_text_color(sd_status, COLOR_DIM, 0);
    } else if (!sdCardPresent) {
        lv_label_set_text(sd_status, "(No SD Card)");
        lv_obj_set_style_text_color(sd_status, lv_color_hex(0xFF6666), 0);
    } else {
        lv_label_set_text(sd_status, "(Empty)");
        lv_obj_set_style_text_color(sd_status, COLOR_DIM, 0);
    }
    lv_obj_set_style_text_font(sd_status, &lv_font_montserrat_12, 0);
    lv_obj_align(sd_status, LV_ALIGN_TOP_MID, 0, 105);

    // Scrollable EVP list container
    lv_obj_t *evp_list = lv_obj_create(settings_screen);
    lv_obj_set_size(evp_list, 156, 120);
    lv_obj_align(evp_list, LV_ALIGN_TOP_MID, 0, 118);
    lv_obj_set_style_bg_color(evp_list, COLOR_DARK, 0);
    lv_obj_set_style_border_color(evp_list, COLOR_CHROME_DARK, 0);
    lv_obj_set_style_border_width(evp_list, 1, 0);
    lv_obj_set_style_radius(evp_list, 4, 0);
    lv_obj_set_style_pad_all(evp_list, 4, 0);
    lv_obj_set_flex_flow(evp_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(evp_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollbar_mode(evp_list, LV_SCROLLBAR_MODE_AUTO);

    // Populate EVP list
    if (sdCardPresent && totalRecordings > 0) {
        for (int i = 0; i < totalRecordings; i++) {
            // Row container
            lv_obj_t *row = lv_obj_create(evp_list);
            lv_obj_set_size(row, 140, 22);
            lv_obj_set_style_bg_color(row, COLOR_BLACK, 0);
            lv_obj_set_style_border_width(row, 0, 0);
            lv_obj_set_style_pad_all(row, 0, 0);
            lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);

            // File name label
            lv_obj_t *fname = lv_label_create(row);
            lv_label_set_text(fname, playbackFiles[i]);
            lv_obj_set_style_text_color(fname, COLOR_WHITE, 0);
            lv_obj_set_style_text_font(fname, &lv_font_montserrat_12, 0);
            lv_obj_align(fname, LV_ALIGN_LEFT_MID, 2, 0);

            // Delete X button
            lv_obj_t *del_btn = lv_btn_create(row);
            lv_obj_set_size(del_btn, 20, 18);
            lv_obj_align(del_btn, LV_ALIGN_RIGHT_MID, -2, 0);
            lv_obj_set_style_bg_color(del_btn, lv_color_hex(0x660000), 0);
            lv_obj_set_style_border_width(del_btn, 0, 0);
            lv_obj_set_style_radius(del_btn, 3, 0);
            lv_obj_set_style_pad_all(del_btn, 0, 0);
            lv_obj_add_event_cb(del_btn, delete_evp_event, LV_EVENT_CLICKED, (void*)(intptr_t)i);

            lv_obj_t *x_label = lv_label_create(del_btn);
            lv_label_set_text(x_label, "X");
            lv_obj_set_style_text_color(x_label, lv_color_hex(0xFF6666), 0);
            lv_obj_set_style_text_font(x_label, &lv_font_montserrat_12, 0);
            lv_obj_center(x_label);
        }
    } else {
        lv_obj_t *empty_label = lv_label_create(evp_list);
        lv_label_set_text(empty_label, sdCardPresent ? "No recordings" : "Insert SD Card");
        lv_obj_set_style_text_color(empty_label, COLOR_DIM, 0);
        lv_obj_set_style_text_font(empty_label, &lv_font_montserrat_12, 0);
    }

    // ERASE ALL button
    lv_obj_t *erase_btn = lv_btn_create(settings_screen);
    lv_obj_set_size(erase_btn, 100, 28);
    lv_obj_align(erase_btn, LV_ALIGN_TOP_MID, 0, 245);
    lv_obj_set_style_bg_color(erase_btn, lv_color_hex(0x660000), 0);
    lv_obj_set_style_border_color(erase_btn, lv_color_hex(0xFF3333), 0);
    lv_obj_set_style_border_width(erase_btn, 1, 0);
    lv_obj_set_style_radius(erase_btn, 4, 0);
    lv_obj_add_event_cb(erase_btn, erase_btn_event, LV_EVENT_CLICKED, NULL);

    lv_obj_t *erase_label = lv_label_create(erase_btn);
    lv_label_set_text(erase_label, "ERASE ALL");
    lv_obj_set_style_text_color(erase_label, lv_color_hex(0xFF6666), 0);
    lv_obj_set_style_text_font(erase_label, &lv_font_montserrat_12, 0);
    lv_obj_center(erase_label);

    // Erase status feedback
    erase_status_label = lv_label_create(settings_screen);
    lv_label_set_text(erase_status_label, "");
    lv_obj_set_style_text_color(erase_status_label, COLOR_DIM, 0);
    lv_obj_set_style_text_font(erase_status_label, &lv_font_montserrat_12, 0);
    lv_obj_align(erase_status_label, LV_ALIGN_TOP_MID, 0, 276);

    // Back button
    lv_obj_t *back_btn = lv_btn_create(settings_screen);
    lv_obj_set_size(back_btn, 50, 26);
    lv_obj_align(back_btn, LV_ALIGN_BOTTOM_LEFT, 8, -8);
    lv_obj_set_style_bg_color(back_btn, COLOR_BLACK, 0);
    lv_obj_set_style_border_color(back_btn, COLOR_DIM, 0);
    lv_obj_set_style_border_width(back_btn, 1, 0);
    lv_obj_set_style_radius(back_btn, 4, 0);
    lv_obj_add_event_cb(back_btn, simple_back_event, LV_EVENT_CLICKED, NULL);

    lv_obj_t *back_label = lv_label_create(back_btn);
    lv_label_set_text(back_label, LV_SYMBOL_LEFT);
    lv_obj_set_style_text_color(back_label, COLOR_WHITE, 0);
    lv_obj_center(back_label);

    lv_scr_load(settings_screen);
    if (old_scr && old_scr != settings_screen) {
        lv_obj_del(old_scr);
    }
}

// ============== SETUP ==============
void setup() {
    Serial.begin(115200);
    delay(500);  // Let SD card and peripherals power up
    Serial.println("PARANOISE Starting...");

    // Init SD Card FIRST (before anything else uses the pins)
    sdCardPresent = initSDCard();
    if (sdCardPresent) {
        Serial.println("SD Card ready for recording");
        scanRecordings();
    } else {
        Serial.println("No SD Card - recordings will not be saved");
    }

    // Init display
    if (!gfx->begin()) {
        Serial.println("Display init failed!");
        while (1) delay(100);
    }
    lcd_reg_init();
    gfx->setRotation(0);
    gfx->fillScreen(BLACK);

    // Backlight on
    pinMode(GFX_BL, OUTPUT);
    digitalWrite(GFX_BL, HIGH);

    // Select SI4703 I2C mode BEFORE starting I2C bus
    // This must happen before Wire.begin() since it manipulates SDA pin
    SI4703::selectI2CMode(SI4703_RST, TOUCH_SDA);

    // Init touch (starts I2C bus)
    Wire.begin(TOUCH_SDA, TOUCH_SCL);
    bsp_touch_init(&Wire, TOUCH_RST, TOUCH_INT, 0, SCREEN_WIDTH, SCREEN_HEIGHT);

    // Init FM Radio (I2C bus already started)
    delay(100);
    radioInitialized = radio.init();
    if (radioInitialized) {
        Serial.println("SI4703 initialized");
        radio.setFrequency(88.0);
        radio.mute(true);  // Start muted until Spirit Box is activated
    } else {
        Serial.println("SI4703 not found - running in demo mode");
    }

    // Init I2S for audio playback
    i2sInitialized = initI2S();
    if (i2sInitialized) {
        Serial.println("I2S ready for EVP playback");
    } else {
        Serial.println("I2S init failed - playback disabled");
    }

    // Init hardware timer for precise 8kHz sampling
    if (!initSampleTimer()) {
        Serial.println("Sample timer init failed!");
    }

    randomSeed(analogRead(0) ^ millis());

    // Init LVGL
    lv_init();
    lv_disp_draw_buf_init(&draw_buf, buf, NULL, SCREEN_WIDTH * 40);

    // Display driver
    static lv_disp_drv_t disp_drv;
    lv_disp_drv_init(&disp_drv);
    disp_drv.hor_res = SCREEN_WIDTH;
    disp_drv.ver_res = SCREEN_HEIGHT;
    disp_drv.flush_cb = disp_flush;
    disp_drv.draw_buf = &draw_buf;
    lv_disp_drv_register(&disp_drv);

    // Touch driver
    static lv_indev_drv_t indev_drv;
    lv_indev_drv_init(&indev_drv);
    indev_drv.type = LV_INDEV_TYPE_POINTER;
    indev_drv.read_cb = touchpad_read;
    lv_indev_drv_register(&indev_drv);

    Serial.println("LVGL initialized");

    // Create and show splash screen
    create_splash_screen();
    lv_scr_load(splash_screen);

    Serial.println("Setup complete!");
}

// ============== MAIN LOOP ==============
void loop() {
    lv_timer_handler();

    // Splash screen loading animation
    static bool splash_done = false;
    if (!splash_done && loading_progress <= 100) {
        loading_progress += 2;
        lv_arc_set_value(ghost_fill_arc, loading_progress);

        if (loading_progress >= 20 && loading_progress < 40) {
            lv_label_set_text(loading_label, "Loading SD...");
        } else if (loading_progress >= 40 && loading_progress < 60) {
            lv_label_set_text(loading_label, "Init radio...");
        } else if (loading_progress >= 60 && loading_progress < 80) {
            lv_label_set_text(loading_label, "Init audio...");
        } else if (loading_progress >= 80 && loading_progress < 100) {
            lv_label_set_text(loading_label, "Ready!");
        } else if (loading_progress >= 100) {
            splash_done = true;
            delay(500);
            load_menu_screen();
        }
        delay(30);
    }

    delay(5);
}
