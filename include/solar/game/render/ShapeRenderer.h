#pragma once

#include "solar/game/render/Shape.h"

#include <chrono>
#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>

namespace solar {

class ModuleContext;

class ShapeRenderer {
public:
    void apply(ModuleContext &context, const std::map<std::string, Shape> &desired);
    void clear(ModuleContext &context);
    void forget();

private:
    struct Entry {
        uint64_t id = 0;
        Shape shape;
        std::chrono::steady_clock::time_point sent{};
        int resends = 0;
    };

    std::unordered_map<std::string, Entry> entries_;
    uint64_t nextId_ = 0;
};

}
