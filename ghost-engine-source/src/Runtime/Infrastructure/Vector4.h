#pragma once

#include <glm/glm.hpp>

struct Vector4 {
    union {
        struct { float x, y, z, w; };
        struct { float r, g, b, a; };
    };

    Vector4() : x(0), y(0), z(0), w(0) {}
    Vector4(float v) : x(v), y(v), z(v), w(v) {}
    Vector4(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}

    // Implicit conversion to glm::vec4 for backwards compatibility
    operator glm::vec4() const { return glm::vec4(x, y, z, w); }
};
