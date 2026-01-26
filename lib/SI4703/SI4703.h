#ifndef SI4703_H
#define SI4703_H

#include <Arduino.h>
#include <Wire.h>

// SI4703 I2C Address
#define SI4703_ADDR 0x10

// Register addresses
#define SI4703_DEVICEID     0x00
#define SI4703_CHIPID       0x01
#define SI4703_POWERCFG     0x02
#define SI4703_CHANNEL      0x03
#define SI4703_SYSCONFIG1   0x04
#define SI4703_SYSCONFIG2   0x05
#define SI4703_SYSCONFIG3   0x06
#define SI4703_TEST1        0x07
#define SI4703_TEST2        0x08
#define SI4703_BOOTCONFIG   0x09
#define SI4703_STATUSRSSI   0x0A
#define SI4703_READCHAN     0x0B

// Register bit definitions
// POWERCFG
#define PWR_DSMUTE  0x8000
#define PWR_DMUTE   0x4000
#define PWR_MONO    0x2000
#define PWR_RDSM    0x0800
#define PWR_SKMODE  0x0400
#define PWR_SEEKUP  0x0200
#define PWR_SEEK    0x0100
#define PWR_DISABLE 0x0040
#define PWR_ENABLE  0x0001

// CHANNEL
#define CH_TUNE     0x8000

// SYSCONFIG1
#define SYS1_RDSIEN 0x8000
#define SYS1_STCIEN 0x4000
#define SYS1_RDS    0x1000
#define SYS1_DE     0x0800
#define SYS1_AGCD   0x0400
#define SYS1_BLNDADJ 0x00C0
#define SYS1_GPIO3  0x0030
#define SYS1_GPIO2  0x000C
#define SYS1_GPIO1  0x0003

// SYSCONFIG2
#define SYS2_SEEKTH_MASK 0xFF00
#define SYS2_BAND_MASK   0x00C0
#define SYS2_SPACE_MASK  0x0030
#define SYS2_VOLUME_MASK 0x000F

// STATUSRSSI
#define STAT_RDSR   0x8000
#define STAT_STC    0x4000
#define STAT_SFBL   0x2000
#define STAT_AFCRL  0x1000
#define STAT_RDSS   0x0800
#define STAT_BLERA  0x0600
#define STAT_ST     0x0100
#define STAT_RSSI   0x00FF

class SI4703 {
public:
    SI4703(TwoWire *wire, int resetPin, int sdioPin);

    // Call this BEFORE Wire.begin() to select I2C mode
    static void selectI2CMode(int resetPin, int sdioPin);

    bool init();  // Call AFTER Wire.begin()
    void setFrequency(float freq_MHz);
    float getFrequency();
    void setVolume(uint8_t volume);  // 0-15
    uint8_t getVolume();
    uint8_t getSignalLevel();        // RSSI 0-75
    bool isStereo();
    void mute(bool on);
    void standby(bool on);

private:
    TwoWire *_wire;
    int _resetPin;
    int _sdioPin;
    uint16_t _registers[16];
    float _frequency;
    uint8_t _volume;
    bool _muted;

    void readRegisters();
    void writeRegisters();
    uint16_t freqToChannel(float freq_MHz);
    float channelToFreq(uint16_t channel);
};

#endif
