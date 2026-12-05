#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>

namespace solar {

struct StoredSchematicPlacement {
    std::array<int32_t, 3> origin{};
    uint8_t rotation = 0;
    uint8_t anchor = 0;
    int32_t dimension = 0;
};

class SchematicPlacements {
public:
    explicit SchematicPlacements(std::filesystem::path file = {});

    std::optional<StoredSchematicPlacement> find(const std::string &scope) const;
    void store(const std::string &scope, const StoredSchematicPlacement &placement);

private:
    std::map<std::string, StoredSchematicPlacement> load() const;

    std::filesystem::path file_;
    mutable std::mutex mutex_;
};

}
