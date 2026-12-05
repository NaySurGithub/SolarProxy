#pragma once

#include <string>

namespace solar {

std::string randomUuid();
std::string nameUuid(const std::string &space, const std::string &name);
bool isUuid(const std::string &value);
std::string utcTimestamp();

}
