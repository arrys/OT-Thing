#include "otconfig.h"
#include "configfile.h"
#include "savedsetting.h"
#include "scheduler.h"
#include <cassert>
#include <fstream>

static void profileSave() {
    SavedSetting<bool> ch, dhw;
    SavedSetting<double> temp, flow;
    bool heat = false, water = false;
    double target = 0, supply = 0;
    auto save = [&](bool chOn, double waterTemp) {
        ch.apply(heat, chOn);
        dhw.apply(water, true);
        temp.apply(target, waterTemp);
        flow.apply(supply, 35);
    };
    save(true, 45);
    assert(heat && water && target == 45 && supply == 35);
    heat = water = false;
    target = 53;
    supply = 37;
    save(true, 45); // profile only
    assert(!heat && !water && target == 53 && supply == 37);
    save(false, 40);
    save(true, 40); // explicit edits win independently
    assert(heat && !water && target == 40 && supply == 37);
}

static void dhwLimits() {
    JsonDocument doc;
    assert(!deserializeJson(doc, R"({"dhwTemperature":70,"dhwSchedule":{"enabled":true,
        "entries":[{"temp":82},{"temp":4},{"temp":53},{"temp":"bad"}]}})"));
    auto boiler = doc.as<JsonObject>();
    assert(!OTProtocol::normalizeDhw(boiler)); // reject new uploads
    assert(boiler["dhwTemperature"] == 65); // migrate existing settings
    auto entries = boiler["dhwSchedule"]["entries"].as<JsonArray>();
    assert(entries[0]["temp"] == 65 && entries[1]["temp"] == 5);
    assert(entries[2]["temp"] == 53 && entries[3]["temp"] == 45);
    assert(OTProtocol::normalizeDhw(boiler));
    boiler["dhwTemperature"] = 40;
    assert(OTProtocol::normalizeDhw(boiler) && boiler["dhwTemperature"] == 40);
    entries[1]["temp"] = 65.01;
    assert(!OTProtocol::normalizeDhw(boiler));
    assert(OTProtocol::normalizeDhw(JsonObject{}));
}

static void chOffTemperature() {
    JsonDocument doc;
    auto boiler = doc.to<JsonObject>();
    assert(OTProtocol::chOffTemperature(boiler) == 10);
    for (double value : {-1.0, 0.0, 10.0, 18.5, 40.0, 41.0}) {
        boiler["chOffTemp"] = value;
        assert(OTProtocol::chOffTemperature(boiler) == std::clamp(value, 0.0, 40.0));
    }
}

struct TestFS {
    enum Failure {None, Open, ShortWrite, Flush, Reopen, ShortRead, Corrupt, Rename} failure;
    std::string saved = "original", temp;
    struct File {
        TestFS &fs;
        bool valid;
        size_t pos = 0;
        explicit operator bool() const { return valid; }
        size_t size() const { return fs.temp.size(); }
        size_t write(const uint8_t *data, size_t n) {
            assert(valid);
            fs.temp.assign(reinterpret_cast<const char *>(data), n - (fs.failure == ShortWrite));
            return size();
        }
        void close() {
            if (valid && fs.failure == Flush)
                fs.temp.clear();
        }
        size_t read(uint8_t *data, size_t n) {
            assert(valid);
            std::memcpy(data, fs.temp.data() + pos, n);
            pos += n;
            if (fs.failure == Corrupt && pos == size())
                data[n - 1] ^= 1;
            return n - (fs.failure == ShortRead);
        }
    };
    File open(std::string_view path, std::string_view mode) {
        assert(path == "/config.tmp");
        return {*this, failure != (mode == "w" ? Open : Reopen)};
    }
    bool rename(std::string_view from, std::string_view to) {
        assert(from == "/config.tmp" && to == "/config.json");
        if (failure == Rename)
            return false;
        saved = temp;
        temp.clear();
        return true;
    }
    void remove(std::string_view path) {
        assert(path == "/config.tmp");
        temp.clear();
    }
};

static void safeSave() {
    const std::string json = "{\"name\":\"" + std::string(320, 'x') + "\"}";
    TestFS fs;
    for (auto fault : {TestFS::Open, TestFS::ShortWrite, TestFS::Flush, TestFS::Reopen,
                       TestFS::ShortRead, TestFS::Corrupt, TestFS::Rename, TestFS::None}) {
        fs.failure = fault;
        const bool ok = replaceConfig(fs, "/config.json", json);
        assert(ok == (fault == TestFS::None));
        assert(fs.saved == (ok ? json : "original"));
        assert(fs.temp.empty());
    }
}

static void scheduleReconnection() {
    JsonDocument doc;
    assert(!deserializeJson(doc, R"({"enabled":true,"entries":[{"days":"12345","time":"08:00","temp":40}]})"));
    auto config = doc.as<JsonObject>();
    Scheduler schedule;
    assert(schedule.acceptTarget(true));
    schedule.setConfig(config);
    assert(!schedule.acceptTarget(true));
    tm now{};
    now.tm_yday = 50;
    now.tm_wday = 1;
    now.tm_hour = 9;
    double target = 0;
    assert(schedule.getSetpoint(target, now) && target == 40);
    target = 53; // live override
    schedule.setConfig(config); // profile save
    assert(!schedule.acceptTarget(true));
    assert(!schedule.getSetpoint(target, now) && target == 53);
    ++now.tm_yday;
    ++now.tm_wday;
    now.tm_hour = 7;
    assert(!schedule.getSetpoint(target, now) && target == 53);
    now.tm_hour = 8;
    assert(schedule.getSetpoint(target, now) && target == 40);
    config["enabled"] = false;
    schedule.setConfig(config);
    assert(schedule.acceptTarget(true) && !schedule.getSetpoint(target, now));
    config["enabled"] = true;
    config["entries"].clear();
    schedule.setConfig(config);
    assert(schedule.acceptTarget(true));
}

static void missedSchedule() {
    JsonDocument doc;
    assert(!deserializeJson(doc, R"({"enabled":true,"entries":[{"days":"12345","time":"08:00","temp":40}]})"));
    Scheduler schedule;
    schedule.setConfig(doc.as<JsonObject>());
    tm now{};
    now.tm_year = 124; // 2024 starts on Monday
    now.tm_wday = 1;
    now.tm_hour = 9;
    double target = 0;
    assert(schedule.getSetpoint(target, now) && target == 40);
    target = 53;
    now.tm_yday = 2;
    now.tm_wday = 3;
    now.tm_hour = 7; // bypass ended Wednesday, after Tuesday's repeated slot
    assert(schedule.getSetpoint(target, now) && target == 40);
    target = 53;
    assert(!schedule.getSetpoint(target, now) && target == 53);
    now.tm_hour = 8;
    assert(schedule.getSetpoint(target, now) && target == 40);
    now.tm_yday = 365;
    now.tm_wday = 2;
    assert(schedule.getSetpoint(target, now));
    target = 53;
    now.tm_year = 125;
    now.tm_yday = 0;
    now.tm_wday = 3;
    now.tm_hour = 7;
    assert(!schedule.getSetpoint(target, now) && target == 53);
    now.tm_hour = 8;
    assert(schedule.getSetpoint(target, now) && target == 40);
}

static void earlyOverride() {
    JsonDocument doc;
    assert(!deserializeJson(doc, R"({"enabled":true,"entries":[{"days":"12345","time":"08:00","temp":40},
        {"days":"12345","time":"12:00","temp":50}]})"));
    auto config = doc.as<JsonObject>();
    tm now{};
    now.tm_year = 124;
    now.tm_wday = 1;
    now.tm_hour = 9;
    for (double manual : {19.0, 53.0}) {
        Scheduler schedule;
        schedule.setConfig(config);
        assert(!schedule.acceptTarget(true)); // retained commands never establish the hold
        assert(schedule.acceptTarget(false));
        double target = manual;
        schedule.setConfig(config); // a profile save shouldn't lose it either
        assert(!schedule.getSetpoint(target, now) && target == manual);
        assert(!schedule.getSetpoint(target, now) && target == manual);
        assert(schedule.acceptTarget(false));
        now.tm_hour = 12;
        assert(schedule.getSetpoint(target, now) && target == 50);
        now.tm_hour = 9;
    }
    Scheduler normal;
    normal.setConfig(config);
    assert(!normal.acceptTarget(true));
    double target = 0;
    assert(normal.getSetpoint(target, now) && target == 40);
}

int main() {
    earlyOverride();
    missedSchedule();
    scheduleReconnection();
    safeSave();
    chOffTemperature();
    dhwLimits();
    profileSave();
    std::ifstream input("tests/portconfig.json");
    JsonDocument cases;
    assert(!deserializeJson(cases, input));
    assert(cases.size() > 0);
    for (JsonArrayConst row : cases.as<JsonArrayConst>()) {
        const auto ports = OTProtocol::readPortConfig(row[0].as<JsonObjectConst>());
        assert(ports.mode == row[1].as<int>());
        assert(ports.bypass == row[2].as<bool>());
        assert(!ports.bypass || !ports.roomPower());
    }
}
