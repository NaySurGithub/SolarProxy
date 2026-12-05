#pragma once

#include <string>

namespace solar {

inline const std::string kVanillaFormMarker = "§r§r";

inline std::string formTitle(std::string title) {
    if (title.rfind("solar_", 0) == 0 || title.rfind(kVanillaFormMarker, 0) == 0) {
        return title;
    }
    return kVanillaFormMarker + title;
}

}
