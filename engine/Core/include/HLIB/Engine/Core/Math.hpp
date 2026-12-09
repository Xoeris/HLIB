// HEngine math: column-major 4x4 matrices, quaternions and vectors. Clip-space helpers follow the HSL convention
// (+Y up, depth -1..1); HSL converts for Vulkan.
#pragma once

#include <array>
#include <cmath>

namespace HLIB::Engine::Core {

struct Vec3 {
    float x = 0, y = 0, z = 0;
    Vec3 operator+(Vec3 o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(Vec3 o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    bool operator==(const Vec3&) const = default;
};
inline float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float Length(Vec3 v) { return std::sqrt(Dot(v, v)); }
inline Vec3 Normalize(Vec3 v) { float l = Length(v); return l > 0 ? v * (1.0f / l) : v; }

struct Quat {
    float x = 0, y = 0, z = 0, w = 1;
    static Quat AxisAngle(Vec3 axis, float radians) {
        Vec3 a = Normalize(axis);
        float s = std::sin(radians / 2);
        return {a.x * s, a.y * s, a.z * s, std::cos(radians / 2)};
    }
    Quat operator*(Quat q) const {
        return {w * q.x + x * q.w + y * q.z - z * q.y, w * q.y - x * q.z + y * q.w + z * q.x,
                w * q.z + x * q.y - y * q.x + z * q.w, w * q.w - x * q.x - y * q.y - z * q.z};
    }
    bool operator==(const Quat&) const = default;
};

struct Mat4 {
    std::array<float, 16> m{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};  // column-major, identity
    float& operator()(int row, int col) { return m[col * 4 + row]; }
    float operator()(int row, int col) const { return m[col * 4 + row]; }

    Mat4 operator*(const Mat4& b) const {
        Mat4 r;
        for (int c = 0; c < 4; ++c)
            for (int rr = 0; rr < 4; ++rr) {
                float v = 0;
                for (int k = 0; k < 4; ++k) v += (*this)(rr, k) * b(k, c);
                r(rr, c) = v;
            }
        return r;
    }
    Vec3 TransformPoint(Vec3 p) const {
        return {(*this)(0, 0) * p.x + (*this)(0, 1) * p.y + (*this)(0, 2) * p.z + (*this)(0, 3),
                (*this)(1, 0) * p.x + (*this)(1, 1) * p.y + (*this)(1, 2) * p.z + (*this)(1, 3),
                (*this)(2, 0) * p.x + (*this)(2, 1) * p.y + (*this)(2, 2) * p.z + (*this)(2, 3)};
    }

    // translation * rotation * scale
    static Mat4 TRS(Vec3 t, Quat q, Vec3 s) {
        float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z, xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z, wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
        Mat4 r;
        r(0, 0) = (1 - 2 * (yy + zz)) * s.x; r(0, 1) = 2 * (xy - wz) * s.y;       r(0, 2) = 2 * (xz + wy) * s.z;       r(0, 3) = t.x;
        r(1, 0) = 2 * (xy + wz) * s.x;       r(1, 1) = (1 - 2 * (xx + zz)) * s.y; r(1, 2) = 2 * (yz - wx) * s.z;       r(1, 3) = t.y;
        r(2, 0) = 2 * (xz - wy) * s.x;       r(2, 1) = 2 * (yz + wx) * s.y;       r(2, 2) = (1 - 2 * (xx + yy)) * s.z; r(2, 3) = t.z;
        return r;
    }
    static Mat4 Perspective(float fovY, float aspect, float zn, float zf) {
        float f = 1.0f / std::tan(fovY / 2);
        Mat4 r;
        r.m = {f / aspect, 0, 0, 0, 0, f, 0, 0, 0, 0, (zf + zn) / (zn - zf), -1, 0, 0, 2 * zf * zn / (zn - zf), 0};
        return r;
    }
    static Mat4 LookAt(Vec3 eye, Vec3 at, Vec3 up = {0, 1, 0}) {
        Vec3 f = Normalize(at - eye), s = Normalize(Cross(f, up)), u = Cross(s, f);
        Mat4 r;
        r.m = {s.x, u.x, -f.x, 0, s.y, u.y, -f.y, 0, s.z, u.z, -f.z, 0, -Dot(s, eye), -Dot(u, eye), Dot(f, eye), 1};
        return r;
    }
};

}  // namespace HLIB::Engine::Core
