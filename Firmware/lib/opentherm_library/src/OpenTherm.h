/*
OpenTherm.h - OpenTherm Library for the ESP8266/ESP32/Arduino platform
https://github.com/ihormelnyk/OpenTherm
http://ihormelnyk.com/pages/OpenTherm
Licensed under MIT license
Copyright 2023, Ihor Melnyk

Frame Structure:
P MGS-TYPE SPARE DATA-ID  DATA-VALUE
0 000      0000  00000000 00000000 00000000
*/

#ifndef OpenTherm_h
#define OpenTherm_h

#include <stdint.h>
#include <Arduino.h>

#ifndef __AVR__
#include "FunctionalInterrupt.h"
#endif

#if defined(SOC_GPTIMER_SUPPORTED) && SOC_GPTIMER_SUPPORTED
#include <bitset>
#include <driver/gptimer.h>
#endif

#include "OpenThermFrame.h"

enum class OpenThermRxStatus : byte
{
    NOT_INITIALIZED,
    IDLE,
    RX_START_BIT,
    RX_DATA,
    DATA_READY,
    DATA_INVALID
};

enum class OpenThermTxStatus : byte
{
    IDLE,
    TX_DATA,
    WAIT_RESPONSE,
    LOW_POWER_LOW_1,
    LOW_POWER_HIGH_1,
    LOW_POWER_LOW_2
};

enum class OpenThermSmartPower : byte
{
    SMART_POWER_LOW = 0,
    SMART_POWER_MEDIUM = 1,
    SMART_POWER_HIGH = 2
};

class OpenTherm : public OpenThermFrame
{
public:
    OpenTherm(int inPin = 4, int outPin = 5, bool isSlave = false);
    virtual ~OpenTherm();
    volatile OpenThermRxStatus rxStatus;
    bool getAlwaysReceive();
    void setAlwaysReceive(bool value);
    void setRequestDelay(const uint16_t ms);
    void setResponseTimeout(const uint16_t ms);
    bool begin(void (*handleInterruptCallback)(void));
    bool begin(void (*handleInterruptCallback)(void), void (*processResponseCallback)(unsigned long, OpenThermResponseStatus));
#ifndef __AVR__
    bool begin();
    bool begin(std::function<void(unsigned long, OpenThermResponseStatus)> processResponseFunction);
#endif
    bool isReady();
    bool requestLowPower();
    virtual unsigned long sendRequest(unsigned long request);
    virtual bool sendResponse(unsigned long request);
    virtual bool sendRequestAsync(unsigned long request);
    [[deprecated("Use OpenTherm::sendRequestAsync(unsigned long) instead")]]
    bool sendRequestAync(unsigned long request) {
        return sendRequestAsync(request);
    }
    unsigned long getLastResponse();
    OpenThermResponseStatus getLastResponseStatus();
    static const char *statusToString(OpenThermResponseStatus status);
    void handleInterrupt();
#ifndef __AVR__
    static void handleInterruptHelper(void* ptr);
#endif
    void process();
    void end();

    static const char *messageTypeToString(OpenThermMessageType message_type);

    OpenThermSmartPower getSmartPowerState();

    // requests
    static unsigned long buildSetBoilerTemperatureRequest(float temperature);
    static unsigned long buildGetBoilerTemperatureRequest();

    // responses
    static bool isFault(unsigned long response);
    static bool isCentralHeatingActive(unsigned long response);
    static bool isHotWaterActive(unsigned long response);
    static bool isFlameOn(unsigned long response);
    static bool isCoolingActive(unsigned long response);
    static bool isDiagnostic(unsigned long response);
    static uint16_t getUInt(const unsigned long response);

    // basic requests
    unsigned long setBoilerStatus(bool enableCentralHeating, bool enableHotWater = false, bool enableCooling = false, bool enableOutsideTemperatureCompensation = false, bool enableCentralHeating2 = false, bool summerWinterMode = false, bool dhwBlocking = false, uint8_t lb = 0);
    bool setBoilerTemperature(float temperature);
    float getBoilerTemperature();
    float getReturnTemperature();
    bool setDHWSetpoint(float temperature);
    float getDHWTemperature();
    float getModulation();
    float getPressure();
    unsigned char getFault();

protected:
    const int inPin;
    const int outPin;
    const bool isSlave;
    bool alwaysReceive;
    uint16_t requestDelay;
    uint32_t responseTimeoutUs;

    volatile unsigned long response;
    volatile OpenThermResponseStatus responseStatus;
    volatile unsigned long responseTimestamp;
    volatile byte responseBitIndex;
    volatile OpenThermTxStatus txStatus;
    volatile unsigned long requestTimestamp;
    volatile unsigned long delayTimestamp;

    volatile bool smartPowerEnabled {false};
    volatile bool rxIdleLevel {false};
    volatile bool txIdleLevel {false};
    volatile bool rxPinState;
    volatile bool txIdleChangeRequest {false};
    volatile unsigned long lowPowerSignalTimestamp {0};
    void setDelay(uint16_t ms);

#if defined(SOC_GPTIMER_SUPPORTED) && SOC_GPTIMER_SUPPORTED
    gptimer_handle_t txTimer;
    std::bitset<68> txBuffer;
    volatile size_t txIndex;
    static bool IRAM_ATTR onTxTimer(gptimer_handle_t, const gptimer_alarm_event_data_t *, void *);
#endif

    int readState();
    void setActiveState();
    void setIdleState();
    void activateBoiler();

#if !defined(SOC_GPTIMER_SUPPORTED) || !SOC_GPTIMER_SUPPORTED
    void sendBit(bool high);
#endif
    void sendFrame(const unsigned long);
    void processResponse();
    void (*processResponseCallback)(unsigned long, OpenThermResponseStatus);
#ifndef __AVR__
    std::function<void(unsigned long, OpenThermResponseStatus)> processResponseFunction;
#endif
};

#ifndef ICACHE_RAM_ATTR
#define ICACHE_RAM_ATTR
#endif

#ifndef IRAM_ATTR
#define IRAM_ATTR ICACHE_RAM_ATTR
#endif

#endif // OpenTherm_h
