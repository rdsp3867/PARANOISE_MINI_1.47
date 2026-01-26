#include "SI4703.h"

SI4703::SI4703(TwoWire *wire, int resetPin, int sdioPin) {
    _wire = wire;
    _resetPin = resetPin;
    _sdioPin = sdioPin;
    _frequency = 88.0;
    _volume = 8;
    _muted = false;

    for (int i = 0; i < 16; i++) {
        _registers[i] = 0;
    }
}

// Static function to select I2C mode - call BEFORE Wire.begin()
void SI4703::selectI2CMode(int resetPin, int sdioPin) {
    // SI4703 2-wire mode selection sequence:
    // SEN is internally pulled HIGH (I2C enable)
    // SDIO must be LOW when RST rises to latch 2-wire mode

    pinMode(resetPin, OUTPUT);
    pinMode(sdioPin, OUTPUT);

    // Step 1: Both low to start
    digitalWrite(resetPin, LOW);
    digitalWrite(sdioPin, LOW);
    delay(1);  // Hold briefly

    // Step 2: RST high while SDIO still LOW - latches 2-wire mode
    digitalWrite(resetPin, HIGH);
    delay(1);  // Mode latches on rising edge

    // Step 3: Now release SDIO for I2C use
    pinMode(sdioPin, INPUT);  // Let it float for I2C
    delay(100);  // Give chip time to boot

    Serial.println("SI4703: I2C mode selected");
}

bool SI4703::init() {
    // NOTE: selectI2CMode() must be called BEFORE Wire.begin()
    // If not called, mode selection won't work properly with shared I2C bus
    delay(10);

    // Check if SI4703 responds at 0x10
    _wire->beginTransmission(SI4703_ADDR);
    _wire->setTimeout(100);
    uint8_t error = _wire->endTransmission();

    if (error != 0) {
        Serial.println("SI4703 not found");
        return false;
    }

    // Read all registers
    readRegisters();

    // Enable the oscillator (required before power on)
    _registers[SI4703_TEST1] = 0x8100;  // XOSCEN
    writeRegisters();
    delay(250);  // Wait for oscillator to stabilize

    // Power up with mute disabled, stereo
    readRegisters();
    _registers[SI4703_POWERCFG] = PWR_DMUTE | PWR_DSMUTE | PWR_ENABLE;
    writeRegisters();
    delay(110);  // Power up time

    // Configure for US/Europe FM band (87.5-108 MHz), 100kHz spacing
    readRegisters();
    _registers[SI4703_SYSCONFIG1] |= SYS1_DE;  // 50us de-emphasis (Europe) - or remove for 75us (US)
    _registers[SI4703_SYSCONFIG2] &= ~SYS2_BAND_MASK;   // Band 00 = 87.5-108 MHz
    _registers[SI4703_SYSCONFIG2] &= ~SYS2_SPACE_MASK;  // Clear spacing bits
    _registers[SI4703_SYSCONFIG2] |= 0x0010;            // 100kHz spacing (for finer tuning)
    _registers[SI4703_SYSCONFIG2] &= ~SYS2_VOLUME_MASK;
    _registers[SI4703_SYSCONFIG2] |= (_volume & 0x0F);  // Set default volume
    _registers[SI4703_SYSCONFIG3] = 0x0000;             // No extended features
    writeRegisters();

    // Set initial frequency
    setFrequency(_frequency);

    Serial.println("SI4703 initialized");
    return true;
}

void SI4703::readRegisters() {
    // SI4703 reads starting at register 0x0A, wraps to 0x00
    // Returns 32 bytes (16 registers x 2 bytes each)
    _wire->requestFrom((uint8_t)SI4703_ADDR, (uint8_t)32);

    // Registers come back in order: 0A, 0B, 0C, 0D, 0E, 0F, 00, 01, 02, 03, 04, 05, 06, 07, 08, 09
    int regIndex = 0x0A;
    while (_wire->available() >= 2) {
        uint8_t highByte = _wire->read();
        uint8_t lowByte = _wire->read();
        _registers[regIndex] = (highByte << 8) | lowByte;
        regIndex++;
        if (regIndex == 0x10) regIndex = 0x00;  // Wrap around
    }
}

void SI4703::writeRegisters() {
    // SI4703 writes starting at register 0x02 through 0x07
    _wire->beginTransmission(SI4703_ADDR);

    for (int i = 0x02; i <= 0x07; i++) {
        _wire->write(_registers[i] >> 8);    // High byte
        _wire->write(_registers[i] & 0xFF);  // Low byte
    }

    _wire->endTransmission();
}

uint16_t SI4703::freqToChannel(float freq_MHz) {
    // Channel = (Freq - 87.5) / 0.1 for 100kHz spacing
    // Freq in MHz, result is channel number
    return (uint16_t)((freq_MHz - 87.5) / 0.1);
}

float SI4703::channelToFreq(uint16_t channel) {
    return 87.5 + (channel * 0.1);
}

void SI4703::setFrequency(float freq_MHz) {
    if (freq_MHz < 87.5) freq_MHz = 87.5;
    if (freq_MHz > 108.0) freq_MHz = 108.0;

    _frequency = freq_MHz;
    uint16_t channel = freqToChannel(freq_MHz);

    readRegisters();

    // Set channel and tune bit
    _registers[SI4703_CHANNEL] &= 0xFE00;  // Clear channel bits
    _registers[SI4703_CHANNEL] |= channel;
    _registers[SI4703_CHANNEL] |= CH_TUNE;  // Set tune bit

    writeRegisters();

    // Quick wait for tune - spirit box doesn't need to wait for full lock
    delayMicroseconds(500);  // 0.5ms minimal settling

    // Clear tune bit immediately for fast sweeping
    _registers[SI4703_CHANNEL] &= ~CH_TUNE;
    writeRegisters();
}

float SI4703::getFrequency() {
    readRegisters();
    uint16_t channel = _registers[SI4703_READCHAN] & 0x03FF;
    return channelToFreq(channel);
}

void SI4703::setVolume(uint8_t volume) {
    if (volume > 15) volume = 15;
    _volume = volume;

    readRegisters();
    _registers[SI4703_SYSCONFIG2] &= ~SYS2_VOLUME_MASK;
    _registers[SI4703_SYSCONFIG2] |= (volume & 0x0F);
    writeRegisters();
}

uint8_t SI4703::getVolume() {
    readRegisters();
    return _registers[SI4703_SYSCONFIG2] & SYS2_VOLUME_MASK;
}

uint8_t SI4703::getSignalLevel() {
    readRegisters();
    return _registers[SI4703_STATUSRSSI] & STAT_RSSI;  // 0-75 typical
}

bool SI4703::isStereo() {
    readRegisters();
    return (_registers[SI4703_STATUSRSSI] & STAT_ST) != 0;
}

void SI4703::mute(bool on) {
    _muted = on;
    readRegisters();

    if (on) {
        _registers[SI4703_POWERCFG] &= ~PWR_DMUTE;
        _registers[SI4703_POWERCFG] &= ~PWR_DSMUTE;
    } else {
        _registers[SI4703_POWERCFG] |= PWR_DMUTE;
        _registers[SI4703_POWERCFG] |= PWR_DSMUTE;
    }

    writeRegisters();
}

void SI4703::standby(bool on) {
    readRegisters();

    if (on) {
        _registers[SI4703_POWERCFG] &= ~PWR_ENABLE;
        _registers[SI4703_POWERCFG] |= PWR_DISABLE;
    } else {
        _registers[SI4703_POWERCFG] &= ~PWR_DISABLE;
        _registers[SI4703_POWERCFG] |= PWR_ENABLE;
    }

    writeRegisters();
    if (!on) delay(110);  // Power up time
}
