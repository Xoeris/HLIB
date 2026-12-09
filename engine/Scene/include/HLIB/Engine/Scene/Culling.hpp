// HCULL (ARCHITECTURE §20): view-frustum culling against bounding spheres. Planes come from the view-projection
// matrix (Gribb & Hartmann), HSL clip convention (depth -1..1).
#pragma once

#include "HLIB/Engine/Core/Math.hpp"

#include <array>
#include <cmath>

namespace HLIB::Engine::Rendering {

struct Frustum {
    std::array<std::array<float, 4>, 6> planes{};  // ax + by + cz + d >= 0 inside; normalised

    static Frustum FromViewProj(const HLIB::Engine::Core::Mat4& m) {
        Frustum f;
        auto row = [&](int r) { return std::array<float, 4>{m(r, 0), m(r, 1), m(r, 2), m(r, 3)}; };
        auto r0 = row(0), r1 = row(1), r2 = row(2), r3 = row(3);
        for (int i = 0; i < 6; ++i) {
            const auto& r = i < 2 ? r0 : i < 4 ? r1 : r2;
            float sign = (i % 2 == 0) ? 1.0f : -1.0f;  // left/right, bottom/top, near/far
            auto& p = f.planes[(size_t)i];
            for (int k = 0; k < 4; ++k) p[(size_t)k] = r3[(size_t)k] + sign * r[(size_t)k];
            float len = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
            if (len > 0) for (auto& v : p) v /= len;
        }
        return f;
    }

    bool SphereVisible(HLIB::Engine::Core::Vec3 c, float radius) const {
        for (const auto& p : planes)
            if (p[0] * c.x + p[1] * c.y + p[2] * c.z + p[3] < -radius) return false;
        return true;
    }
};

// Bounding sphere of a unit-cube-sized local box [-0.5,0.5]x[0,1]x[-0.5,0.5] under a world matrix.
inline void BoxSphere(const HLIB::Engine::Core::Mat4& world, HLIB::Engine::Core::Vec3& center, float& radius) {
    center = world.TransformPoint({0, 0.5f, 0});
    auto col = [&](int c) { return HLIB::Engine::Core::Vec3{world(0, c), world(1, c), world(2, c)}; };
    radius = 0.5f * std::sqrt(HLIB::Engine::Core::Dot(col(0), col(0)) + HLIB::Engine::Core::Dot(col(1), col(1)) + HLIB::Engine::Core::Dot(col(2), col(2)));
}

}  // namespace HLIB::Engine::Rendering
