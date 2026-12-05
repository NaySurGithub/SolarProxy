#include "solar/game/render/ShapeCanvas.h"

#include <utility>

namespace solar {

ShapeCanvas::ShapeCanvas(int32_t dimension) : dimension_(dimension) {
}

void ShapeCanvas::setScope(const std::string &scope) {
    scope_ = scope;
}

Shape &ShapeCanvas::line(const std::string &key, const Vector3f &start, const Vector3f &end, uint32_t color) {
    Shape shape;
    shape.kind = ShapeKind::Line;
    shape.position = start;
    shape.end = end;
    shape.color = color;
    return add(key, std::move(shape));
}

Shape &ShapeCanvas::box(const std::string &key, const Vector3f &origin, const Vector3f &bounds, uint32_t color) {
    Shape shape;
    shape.kind = ShapeKind::Box;
    shape.position = origin;
    shape.bounds = bounds;
    shape.color = color;
    return add(key, std::move(shape));
}

Shape &ShapeCanvas::text(const std::string &key, const Vector3f &position, const std::string &text, uint32_t color) {
    Shape shape;
    shape.kind = ShapeKind::Text;
    shape.position = position;
    shape.text = text;
    shape.color = color;
    return add(key, std::move(shape));
}

Shape &ShapeCanvas::sphere(const std::string &key, const Vector3f &center, float radius, uint32_t color) {
    Shape shape;
    shape.kind = ShapeKind::Sphere;
    shape.position = center;
    shape.scale = radius;
    shape.color = color;
    return add(key, std::move(shape));
}

Shape &ShapeCanvas::add(const std::string &key, Shape shape) {
    shape.dimension = dimension_;
    auto &slot = shapes_[scope_ + key];
    slot = std::move(shape);
    return slot;
}

const std::map<std::string, Shape> &ShapeCanvas::shapes() const {
    return shapes_;
}

}
