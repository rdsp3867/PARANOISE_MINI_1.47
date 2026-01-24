#include "TEA5767.h"

// TEA5767 register bits
#define REG1_MUTE       0x80
#define REG1_SM         0x40  // Search mode
#define REG3_SUD        0x80  // Search up/down
#define REG3_SSL_MID    0x20  // Search stop level mid
#define REG3_HLSI       0x10  // High/low side injection
#define REG3_MS         0x08  // Mono/stereo
#define REG3_MR         0x04  // Mute right
#define REG3_ML         0x02  // Mute left
#define REG3_SWP1       0x01  // Software programmable port 1
#define REG4_SWP2       0x80  // Software programmable port 2
#define REG4_STBY       0x40  // Standby
#define REG4_BL         0x20  // Band limit (Japan/US-Europe)
#define REG4_XTAL       0x10  // Crystal freq (32.768kHz)
#define REG4_SMUTE      0x08  // Soft mute
#define REG4_HCC        0x04  // High cut control
#define REG4_SNC        0x02  // Stereo noise cancelling
#define REG4_SI         0x01  // Search indicator
#define REG5_PLLREF     0x80  // PLL reference
#define REG5_DTC        0x40  // De-emphasis time constant

TEA5767::TEA5767(TwoWire *wire) {
    _wire = wire;
    _frequency = 88.0;
    _muted = false;
    _standby = false;

    // Default write data
    _writeData[0] = 0x00;
    _writeData[1] = 0x00;
    _writeData[2] = 0xB0;  // High side injection, search stop mid
    _writeData[3] = REG4_XTAL | REG4_SMUTE | REG4_HCC | REG4_SNC;  // 32.768kHz crystal, soft mute, high cut, stereo noise cancel
    _writeData[4] = 0x00;
}

bool TEA5767::init() {
    _wire->beginTransmission(TEA5767_ADDR);
    if (_wire->endTransmission() != 0) {
        return false;
    }
    setFrequency(88.0);
    return true;
}

uint16_t TEA5767::freqToReg(float freq_MHz) {
    // PLL formula: N = 4 * (Frf + Fif) / Fref
    // Fif = 225kHz (high side injection)
    // Fref = 32.768kHz
    // N = 4 * (freq_MHz * 1000 + 225) / 32.768
    float n = 4.0 * (freq_MHz * 1000.0 + 225.0) / 32.768;
    return (uint16_t)(n + 0.5);
}

float TEA5767::regToFreq(uint16_t reg) {
    // Reverse of freqToReg
    float freq = (reg * 32.768 / 4.0 - 225.0) / 1000.0;
    return freq;
}

void TEA5767::setFrequency(float freq_MHz) {
    if (freq_MHz < 76.0) freq_MHz = 76.0;
    if (freq_MHz > 108.0) freq_MHz = 108.0;

    _frequency = freq_MHz;
    uint16_t pll = freqToReg(freq_MHz);

    _writeData[0] = (pll >> 8) & 0x3F;  // Upper 6 bits of PLL
    if (_muted) _writeData[0] |= REG1_MUTE;

    _writeData[1] = pll & 0xFF;  // Lower 8 bits of PLL

    _writeData[2] = REG3_HLSI | REG3_SSL_MID;  // High side injection

    _writeData[3] = REG4_XTAL | REG4_HCC | REG4_SNC;  // Soft mute off for spirit box
    if (_standby) _writeData[3] |= REG4_STBY;

    _writeData[4] = 0x00;

    writeRegisters();
}

float TEA5767::getFrequency() {
    return _frequency;
}

void TEA5767::writeRegisters() {
    _wire->beginTransmission(TEA5767_ADDR);
    for (int i = 0; i < 5; i++) {
        _wire->write(_writeData[i]);
    }
    _wire->endTransmission();
}

void TEA5767::readRegisters() {
    _wire->requestFrom((uint8_t)TEA5767_ADDR, (uint8_t)5);
    for (int i = 0; i < 5; i++) {
        if (_wire->available()) {
            _readData[i] = _wire->read();
        }
    }
}

uint8_t TEA5767::getSignalLevel() {
    readRegisters();
    // ADC level is in bits 7-4 of byte 4
    return (_readData[3] >> 4) & 0x0F;
}

bool TEA5767::isStereo() {
    readRegisters();
    return (_readData[2] & 0x80) != 0;
}

void TEA5767::mute(bool on) {
    _muted = on;
    setFrequency(_frequency);  // Rewrite registers
}

void TEA5767::standby(bool on) {
    _standby = on;
    setFrequency(_frequency);  // Rewrite registers
}
