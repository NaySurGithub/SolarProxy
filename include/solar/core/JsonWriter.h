#pragma once

#include "Core/Json/Json.h"

#include <string>
#include <vector>

namespace solar::json_writer {

std::string quote(const std::string &value);
std::string number(double value);
std::string boolean(bool value);
std::string stringArray(const std::vector<std::string> &values);
std::string write(const json::Value &value);

class Object {
public:
    Object &raw(const std::string &key, const std::string &encoded);
    Object &string(const std::string &key, const std::string &value);
    Object &number(const std::string &key, double value);
    Object &boolean(const std::string &key, bool value);
    std::string str() const;

private:
    std::string body_;
};

}
