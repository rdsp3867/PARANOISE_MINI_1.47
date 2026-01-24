#pragma once

#include <Arduino.h>
#include <Wire.h>

#define TEA5767_ADDR 0x60

class TEA5767 {
public:
    TEA5767(TwoWire *wire = &Wire);

    bool init();
    void setFrequency(float freq_MHz);
    float getFrequency();
    uint8_t getSignalLevel();  // 0-15
    bool isStereo();
    void mute(bool on);
    void standby(bool on);

private:
    TwoWire *_wire;
    uint8_t _writeData[5];
    uint8_t _readData[5];
    float _frequency;
    bool _muted;
    bool _standby;

    void writeRegisters();
    void readRegisters();
    uint16_t freqToReg(float freq_MHz);
    float regToFreq(uint16_t reg);
};
