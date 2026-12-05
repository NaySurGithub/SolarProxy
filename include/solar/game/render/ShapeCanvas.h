#pragma once

#include "solar/game/render/Shape.h"

#include <map>
#include <string>

namespace solar {

class ShapeCanvas {
public:
    explicit ShapeCanvas(int32_t dimension);

    void setScope(const std::string &scope);

    Shape &line(const std::string &key, const Vector3f &start, const Vector3f &end, uint32_t color);
    Shape &box(const std::string &key, const Vector3f &origin, const Vector3f &bounds, uint32_t color);
    Shape &text(const std::string &key, const Vector3f &position, const std::string &text, uint32_t color);
    Shape &sphere(const std::string &key, const Vector3f &center, float radius, uint32_t color);
    Shape &add(const std::string &key, Shape shape);

    const std::map<std::string, Shape> &shapes() const;

private:
    int32_t dimension_;
    std::string scope_;
    std::map<std::string, Shape> shapes_;
};

}
