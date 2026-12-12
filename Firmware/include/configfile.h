#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string_view>

// LittleFS replaces the destination atomically on rename. File::close()
// cannot report a flush error, so check the closed file before committing it.
template<class FileSystem>
bool replaceConfig(FileSystem &fs, const char *path, std::string_view json) {
    constexpr auto temporary = "/config.tmp";
    auto file = fs.open(temporary, "w");
    if (!file)
        return false;

    const auto *data = reinterpret_cast<const uint8_t *>(json.data());
    bool ok = file.write(data, json.size()) == json.size();
    file.close();
    if (ok) {
        auto check = fs.open(temporary, "r");
        ok = check && check.size() == json.size();
        uint8_t buf[128];
        for (size_t pos = 0; ok && pos < json.size(); pos += sizeof(buf)) {
            const size_t n = std::min(sizeof(buf), json.size() - pos);
            ok = check.read(buf, n) == n && std::memcmp(buf, data + pos, n) == 0;
        }
        check.close();
    }
    if (ok && fs.rename(temporary, path))
        return true;
    fs.remove(temporary);
    return false;
}
