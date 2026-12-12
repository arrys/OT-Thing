#pragma once

#include <optional>

// A saved setting is the startup value. Only a change to that setting
// should replace a live override when another part of the config is saved.
template<class T>
class SavedSetting {
    std::optional<T> previous;
public:
    bool apply(T &live, T configured) {
        if (previous == configured)
            return false;
        previous = configured;
        live = configured;
        return true;
    }
};
