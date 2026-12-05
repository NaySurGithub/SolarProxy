#pragma once

#include <string>

namespace solar::hash {

std::string toHex(const std::string &bytes);
std::string sha256(const std::string &data);
std::string hmacSha256Hex(const std::string &key, const std::string &message);
bool constantTimeEquals(const std::string &left, const std::string &right);

}
