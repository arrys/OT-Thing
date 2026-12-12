#ifndef _devconfig_h
#define _devconfig_h

#include <Arduino.h>
#include <string_view>
#include <atomic>
#include <ArduinoJson.h>
#include <LittleFS.h>

extern class DevConfig {
private:
    bool update();
    std::atomic<bool> writeBufFlag;
    String hostname;
    bool authConfigured;
    String authSalt;
    String authHash;
public:
    DevConfig();
    bool begin();
    File getFile();
    bool write(std::string_view json);
    void remove();
    bool blwCoolingOff() const;
    bool setBlwCoolingOff(bool off);
    bool backupCoolingOff() const;
    bool setBackupCoolingOff(bool off);
    void loop();
    bool isAuthConfigured() const;
    bool verifyUiCredentials(const String &password) const;
    bool setUiCredentials(const String &password);
    bool clearUiCredentials();
    String getHostname() const;
    bool masterOvrdEnabled; // set if otMode is master+slave
} devconfig;

extern const char CFG_FILENAME[] PROGMEM;

extern PGM_P STR_CONFKEY_HYSTERESIS PROGMEM;
extern PGM_P STR_CONFKEY_HEATING PROGMEM;
extern PGM_P STR_CONFKEY_RETURNLIMIT PROGMEM;

#endif
