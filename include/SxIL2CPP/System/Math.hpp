#pragma once

#include <cmath>
#include <cstdint>
#include <type_traits>

namespace Sx::System {

struct Vector2;
struct Vector3;
struct Vector4;
struct Quaternion;
struct Color;
struct Color32;
struct Rect;
struct Bounds;
struct Matrix4x4;

// -----------------------------------------------------------------------------
// Vector2 (8 bytes, matches UnityEngine.Vector2)
// -----------------------------------------------------------------------------
struct Vector2 {
    float x = 0.0f;
    float y = 0.0f;

    constexpr Vector2() noexcept = default;
    constexpr Vector2(float x_, float y_) noexcept : x(x_), y(y_) {}

    [[nodiscard]] static constexpr Vector2 Zero()  noexcept { return {0.0f, 0.0f}; }
    [[nodiscard]] static constexpr Vector2 One()   noexcept { return {1.0f, 1.0f}; }
    [[nodiscard]] static constexpr Vector2 Up()    noexcept { return {0.0f, 1.0f}; }
    [[nodiscard]] static constexpr Vector2 Down()  noexcept { return {0.0f, -1.0f}; }
    [[nodiscard]] static constexpr Vector2 Left()  noexcept { return {-1.0f, 0.0f}; }
    [[nodiscard]] static constexpr Vector2 Right() noexcept { return {1.0f, 0.0f}; }

    [[nodiscard]] constexpr Vector2 operator-() const noexcept { return {-x, -y}; }
    [[nodiscard]] constexpr Vector2 operator+(const Vector2& rhs) const noexcept { return {x + rhs.x, y + rhs.y}; }
    [[nodiscard]] constexpr Vector2 operator-(const Vector2& rhs) const noexcept { return {x - rhs.x, y - rhs.y}; }
    [[nodiscard]] constexpr Vector2 operator*(const Vector2& rhs) const noexcept { return {x * rhs.x, y * rhs.y}; }
    [[nodiscard]] constexpr Vector2 operator/(const Vector2& rhs) const noexcept {
        return {rhs.x != 0.0f ? x / rhs.x : 0.0f, rhs.y != 0.0f ? y / rhs.y : 0.0f};
    }
    [[nodiscard]] constexpr Vector2 operator+(float s) const noexcept { return {x + s, y + s}; }
    [[nodiscard]] constexpr Vector2 operator-(float s) const noexcept { return {x - s, y - s}; }
    [[nodiscard]] constexpr Vector2 operator*(float s) const noexcept { return {x * s, y * s}; }
    [[nodiscard]] constexpr Vector2 operator/(float s) const noexcept {
        return s != 0.0f ? Vector2{x / s, y / s} : Vector2::Zero();
    }

    constexpr Vector2& operator+=(const Vector2& rhs) noexcept { x += rhs.x; y += rhs.y; return *this; }
    constexpr Vector2& operator-=(const Vector2& rhs) noexcept { x -= rhs.x; y -= rhs.y; return *this; }
    constexpr Vector2& operator*=(float s) noexcept { x *= s; y *= s; return *this; }
    constexpr Vector2& operator/=(float s) noexcept {
        if (s != 0.0f) { x /= s; y /= s; } else { x = 0.0f; y = 0.0f; }
        return *this;
    }

    [[nodiscard]] constexpr bool operator==(const Vector2& rhs) const noexcept = default;

    [[nodiscard]] constexpr float SqrMagnitude() const noexcept { return x * x + y * y; }
    [[nodiscard]] float Magnitude() const noexcept;
    [[nodiscard]] Vector2 Normalized() const noexcept;
    void Normalize() noexcept;

    [[nodiscard]] static constexpr float Dot(const Vector2& a, const Vector2& b) noexcept {
        return a.x * b.x + a.y * b.y;
    }
    [[nodiscard]] static float Distance(const Vector2& a, const Vector2& b) noexcept;
    [[nodiscard]] static float Angle(const Vector2& from, const Vector2& to) noexcept;
    [[nodiscard]] static Vector2 Lerp(const Vector2& a, const Vector2& b, float t) noexcept;
    [[nodiscard]] static Vector2 LerpUnclamped(const Vector2& a, const Vector2& b, float t) noexcept;
};

[[nodiscard]] constexpr Vector2 operator+(float lhs, const Vector2& rhs) noexcept { return {lhs + rhs.x, lhs + rhs.y}; }
[[nodiscard]] constexpr Vector2 operator-(float lhs, const Vector2& rhs) noexcept { return {lhs - rhs.x, lhs - rhs.y}; }
[[nodiscard]] constexpr Vector2 operator*(float lhs, const Vector2& rhs) noexcept { return {lhs * rhs.x, lhs * rhs.y}; }
[[nodiscard]] constexpr Vector2 operator/(float lhs, const Vector2& rhs) noexcept {
    return {rhs.x != 0.0f ? lhs / rhs.x : 0.0f, rhs.y != 0.0f ? lhs / rhs.y : 0.0f};
}

// -----------------------------------------------------------------------------
// Vector3 (12 bytes, matches UnityEngine.Vector3)
// -----------------------------------------------------------------------------
struct Vector3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    constexpr Vector3() noexcept = default;
    constexpr Vector3(float x_, float y_, float z_) noexcept : x(x_), y(y_), z(z_) {}
    constexpr explicit Vector3(const Vector2& v, float z_ = 0.0f) noexcept : x(v.x), y(v.y), z(z_) {}

    [[nodiscard]] static constexpr Vector3 Zero()     noexcept { return {0.0f, 0.0f, 0.0f}; }
    [[nodiscard]] static constexpr Vector3 One()      noexcept { return {1.0f, 1.0f, 1.0f}; }
    [[nodiscard]] static constexpr Vector3 Up()       noexcept { return {0.0f, 1.0f, 0.0f}; }
    [[nodiscard]] static constexpr Vector3 Down()     noexcept { return {0.0f, -1.0f, 0.0f}; }
    [[nodiscard]] static constexpr Vector3 Left()     noexcept { return {-1.0f, 0.0f, 0.0f}; }
    [[nodiscard]] static constexpr Vector3 Right()    noexcept { return {1.0f, 0.0f, 0.0f}; }
    [[nodiscard]] static constexpr Vector3 Forward()  noexcept { return {0.0f, 0.0f, 1.0f}; }
    [[nodiscard]] static constexpr Vector3 Backward() noexcept { return {0.0f, 0.0f, -1.0f}; }

    [[nodiscard]] constexpr Vector3 operator-() const noexcept { return {-x, -y, -z}; }
    [[nodiscard]] constexpr Vector3 operator+(const Vector3& rhs) const noexcept { return {x + rhs.x, y + rhs.y, z + rhs.z}; }
    [[nodiscard]] constexpr Vector3 operator-(const Vector3& rhs) const noexcept { return {x - rhs.x, y - rhs.y, z - rhs.z}; }
    [[nodiscard]] constexpr Vector3 operator*(const Vector3& rhs) const noexcept { return {x * rhs.x, y * rhs.y, z * rhs.z}; }
    [[nodiscard]] constexpr Vector3 operator/(const Vector3& rhs) const noexcept {
        return {
            rhs.x != 0.0f ? x / rhs.x : 0.0f,
            rhs.y != 0.0f ? y / rhs.y : 0.0f,
            rhs.z != 0.0f ? z / rhs.z : 0.0f
        };
    }
    [[nodiscard]] constexpr Vector3 operator+(float s) const noexcept { return {x + s, y + s, z + s}; }
    [[nodiscard]] constexpr Vector3 operator-(float s) const noexcept { return {x - s, y - s, z - s}; }
    [[nodiscard]] constexpr Vector3 operator*(float s) const noexcept { return {x * s, y * s, z * s}; }
    [[nodiscard]] constexpr Vector3 operator/(float s) const noexcept {
        return s != 0.0f ? Vector3{x / s, y / s, z / s} : Vector3::Zero();
    }

    constexpr Vector3& operator+=(const Vector3& rhs) noexcept { x += rhs.x; y += rhs.y; z += rhs.z; return *this; }
    constexpr Vector3& operator-=(const Vector3& rhs) noexcept { x -= rhs.x; y -= rhs.y; z -= rhs.z; return *this; }
    constexpr Vector3& operator*=(float s) noexcept { x *= s; y *= s; z *= s; return *this; }
    constexpr Vector3& operator/=(float s) noexcept {
        if (s != 0.0f) { x /= s; y /= s; z /= s; } else { x = 0.0f; y = 0.0f; z = 0.0f; }
        return *this;
    }

    [[nodiscard]] constexpr bool operator==(const Vector3& rhs) const noexcept = default;

    [[nodiscard]] constexpr float SqrMagnitude() const noexcept { return x * x + y * y + z * z; }
    [[nodiscard]] float Magnitude() const noexcept;
    [[nodiscard]] Vector3 Normalized() const noexcept;
    void Normalize() noexcept;

    [[nodiscard]] static constexpr float Dot(const Vector3& a, const Vector3& b) noexcept {
        return a.x * b.x + a.y * b.y + a.z * b.z;
    }
    [[nodiscard]] static constexpr Vector3 Cross(const Vector3& a, const Vector3& b) noexcept {
        return {
            a.y * b.z - a.z * b.y,
            a.z * b.x - a.x * b.z,
            a.x * b.y - a.y * b.x
        };
    }
    [[nodiscard]] static float Distance(const Vector3& a, const Vector3& b) noexcept;
    [[nodiscard]] static float Angle(const Vector3& from, const Vector3& to) noexcept;
    [[nodiscard]] static float SignedAngle(const Vector3& from, const Vector3& to, const Vector3& axis) noexcept;
    [[nodiscard]] static Vector3 Project(const Vector3& vec, const Vector3& onNormal) noexcept;
    [[nodiscard]] static Vector3 ProjectOnPlane(const Vector3& vec, const Vector3& planeNormal) noexcept;
    [[nodiscard]] static Vector3 Reflect(const Vector3& inDirection, const Vector3& inNormal) noexcept;
    [[nodiscard]] static Vector3 Orthogonal(const Vector3& v) noexcept;
    [[nodiscard]] static Vector3 Lerp(const Vector3& a, const Vector3& b, float t) noexcept;
    [[nodiscard]] static Vector3 LerpUnclamped(const Vector3& a, const Vector3& b, float t) noexcept;
    [[nodiscard]] static Vector3 MoveTowards(const Vector3& current, const Vector3& target, float maxDistanceDelta) noexcept;
    [[nodiscard]] static Vector3 ClampMagnitude(const Vector3& vec, float maxLength) noexcept;
};

[[nodiscard]] constexpr Vector3 operator+(float lhs, const Vector3& rhs) noexcept { return {lhs + rhs.x, lhs + rhs.y, lhs + rhs.z}; }
[[nodiscard]] constexpr Vector3 operator-(float lhs, const Vector3& rhs) noexcept { return {lhs - rhs.x, lhs - rhs.y, lhs - rhs.z}; }
[[nodiscard]] constexpr Vector3 operator*(float lhs, const Vector3& rhs) noexcept { return {lhs * rhs.x, lhs * rhs.y, lhs * rhs.z}; }
[[nodiscard]] constexpr Vector3 operator/(float lhs, const Vector3& rhs) noexcept {
    return {
        rhs.x != 0.0f ? lhs / rhs.x : 0.0f,
        rhs.y != 0.0f ? lhs / rhs.y : 0.0f,
        rhs.z != 0.0f ? lhs / rhs.z : 0.0f
    };
}

// -----------------------------------------------------------------------------
// Vector4 (16 bytes, matches UnityEngine.Vector4)
// -----------------------------------------------------------------------------
struct Vector4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;

    constexpr Vector4() noexcept = default;
    constexpr Vector4(float x_, float y_, float z_, float w_) noexcept : x(x_), y(y_), z(z_), w(w_) {}
    constexpr explicit Vector4(const Vector3& v, float w_ = 0.0f) noexcept : x(v.x), y(v.y), z(v.z), w(w_) {}

    [[nodiscard]] static constexpr Vector4 Zero() noexcept { return {0.0f, 0.0f, 0.0f, 0.0f}; }
    [[nodiscard]] static constexpr Vector4 One()  noexcept { return {1.0f, 1.0f, 1.0f, 1.0f}; }

    [[nodiscard]] constexpr Vector4 operator-() const noexcept { return {-x, -y, -z, -w}; }
    [[nodiscard]] constexpr Vector4 operator+(const Vector4& rhs) const noexcept { return {x + rhs.x, y + rhs.y, z + rhs.z, w + rhs.w}; }
    [[nodiscard]] constexpr Vector4 operator-(const Vector4& rhs) const noexcept { return {x - rhs.x, y - rhs.y, z - rhs.z, w - rhs.w}; }
    [[nodiscard]] constexpr Vector4 operator*(const Vector4& rhs) const noexcept { return {x * rhs.x, y * rhs.y, z * rhs.z, w * rhs.w}; }
    [[nodiscard]] constexpr Vector4 operator/(const Vector4& rhs) const noexcept {
        return {
            rhs.x != 0.0f ? x / rhs.x : 0.0f,
            rhs.y != 0.0f ? y / rhs.y : 0.0f,
            rhs.z != 0.0f ? z / rhs.z : 0.0f,
            rhs.w != 0.0f ? w / rhs.w : 0.0f
        };
    }
    [[nodiscard]] constexpr Vector4 operator+(float s) const noexcept { return {x + s, y + s, z + s, w + s}; }
    [[nodiscard]] constexpr Vector4 operator-(float s) const noexcept { return {x - s, y - s, z - s, w - s}; }
    [[nodiscard]] constexpr Vector4 operator*(float s) const noexcept { return {x * s, y * s, z * s, w * s}; }
    [[nodiscard]] constexpr Vector4 operator/(float s) const noexcept {
        return s != 0.0f ? Vector4{x / s, y / s, z / s, w / s} : Vector4::Zero();
    }

    [[nodiscard]] constexpr bool operator==(const Vector4& rhs) const noexcept = default;

    [[nodiscard]] constexpr float SqrMagnitude() const noexcept { return x * x + y * y + z * z + w * w; }
    [[nodiscard]] float Magnitude() const noexcept;
    [[nodiscard]] Vector4 Normalized() const noexcept;

    [[nodiscard]] static constexpr float Dot(const Vector4& a, const Vector4& b) noexcept {
        return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    }
};

[[nodiscard]] constexpr Vector4 operator+(float lhs, const Vector4& rhs) noexcept { return {lhs + rhs.x, lhs + rhs.y, lhs + rhs.z, lhs + rhs.w}; }
[[nodiscard]] constexpr Vector4 operator-(float lhs, const Vector4& rhs) noexcept { return {lhs - rhs.x, lhs - rhs.y, lhs - rhs.z, lhs - rhs.w}; }
[[nodiscard]] constexpr Vector4 operator*(float lhs, const Vector4& rhs) noexcept { return {lhs * rhs.x, lhs * rhs.y, lhs * rhs.z, lhs * rhs.w}; }
[[nodiscard]] constexpr Vector4 operator/(float lhs, const Vector4& rhs) noexcept {
    return {
        rhs.x != 0.0f ? lhs / rhs.x : 0.0f,
        rhs.y != 0.0f ? lhs / rhs.y : 0.0f,
        rhs.z != 0.0f ? lhs / rhs.z : 0.0f,
        rhs.w != 0.0f ? lhs / rhs.w : 0.0f
    };
}

// -----------------------------------------------------------------------------
// Quaternion (16 bytes, matches UnityEngine.Quaternion)
// -----------------------------------------------------------------------------
struct Quaternion {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 1.0f;

    constexpr Quaternion() noexcept = default;
    constexpr Quaternion(float x_, float y_, float z_, float w_) noexcept : x(x_), y(y_), z(z_), w(w_) {}

    [[nodiscard]] static constexpr Quaternion Identity() noexcept { return {0.0f, 0.0f, 0.0f, 1.0f}; }

    [[nodiscard]] constexpr Quaternion operator-() const noexcept { return {-x, -y, -z, -w}; }
    [[nodiscard]] constexpr Quaternion operator+(const Quaternion& rhs) const noexcept { return {x + rhs.x, y + rhs.y, z + rhs.z, w + rhs.w}; }
    [[nodiscard]] constexpr Quaternion operator-(const Quaternion& rhs) const noexcept { return {x - rhs.x, y - rhs.y, z - rhs.z, w - rhs.w}; }
    [[nodiscard]] constexpr Quaternion operator*(float s) const noexcept { return {x * s, y * s, z * s, w * s}; }
    [[nodiscard]] constexpr Quaternion operator/(float s) const noexcept {
        return s != 0.0f ? Quaternion{x / s, y / s, z / s, w / s} : Quaternion::Identity();
    }

    [[nodiscard]] constexpr Quaternion operator*(const Quaternion& rhs) const noexcept {
        return {
            w * rhs.x + x * rhs.w + y * rhs.z - z * rhs.y,
            w * rhs.y + y * rhs.w + z * rhs.x - x * rhs.z,
            w * rhs.z + z * rhs.w + x * rhs.y - y * rhs.x,
            w * rhs.w - x * rhs.x - y * rhs.y - z * rhs.z
        };
    }

    [[nodiscard]] constexpr Vector3 operator*(const Vector3& v) const noexcept {
        const float x2 = x * 2.0f;
        const float y2 = y * 2.0f;
        const float z2 = z * 2.0f;
        const float xx = x * x2;
        const float yy = y * y2;
        const float zz = z * z2;
        const float xy = x * y2;
        const float xz = x * z2;
        const float yz = y * z2;
        const float wx = w * x2;
        const float wy = w * y2;
        const float wz = w * z2;
        return {
            (1.0f - (yy + zz)) * v.x + (xy - wz) * v.y + (xz + wy) * v.z,
            (xy + wz) * v.x + (1.0f - (xx + zz)) * v.y + (yz - wx) * v.z,
            (xz - wy) * v.x + (yz + wx) * v.y + (1.0f - (xx + yy)) * v.z
        };
    }

    [[nodiscard]] constexpr bool operator==(const Quaternion& rhs) const noexcept = default;

    [[nodiscard]] constexpr float SqrMagnitude() const noexcept { return x * x + y * y + z * z + w * w; }
    [[nodiscard]] float Magnitude() const noexcept;
    [[nodiscard]] Quaternion Normalized() const noexcept;
    [[nodiscard]] constexpr Quaternion Conjugate() const noexcept { return {-x, -y, -z, w}; }
    [[nodiscard]] Quaternion Inverse() const noexcept;

    [[nodiscard]] Vector3 ToEuler() const noexcept;
    void ToAngleAxis(float& outAngleDeg, Vector3& outAxis) const noexcept;

    [[nodiscard]] static constexpr float Dot(const Quaternion& a, const Quaternion& b) noexcept {
        return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    }
    [[nodiscard]] static float Angle(const Quaternion& a, const Quaternion& b) noexcept;
    [[nodiscard]] static Quaternion FromEuler(float xDeg, float yDeg, float zDeg) noexcept;
    [[nodiscard]] static Quaternion FromEuler(const Vector3& eulerDeg) noexcept;
    [[nodiscard]] static Quaternion AngleAxis(float angleDeg, const Vector3& axis) noexcept;
    [[nodiscard]] static Quaternion LookRotation(const Vector3& forward, const Vector3& upwards = Vector3::Up()) noexcept;
    [[nodiscard]] static Quaternion Slerp(const Quaternion& a, const Quaternion& b, float t) noexcept;
    [[nodiscard]] static Quaternion Lerp(const Quaternion& a, const Quaternion& b, float t) noexcept;
};

[[nodiscard]] constexpr Quaternion operator+(float lhs, const Quaternion& rhs) noexcept { return {lhs + rhs.x, lhs + rhs.y, lhs + rhs.z, lhs + rhs.w}; }
[[nodiscard]] constexpr Quaternion operator-(float lhs, const Quaternion& rhs) noexcept { return {lhs - rhs.x, lhs - rhs.y, lhs - rhs.z, lhs - rhs.w}; }
[[nodiscard]] constexpr Quaternion operator*(float lhs, const Quaternion& rhs) noexcept { return {lhs * rhs.x, lhs * rhs.y, lhs * rhs.z, lhs * rhs.w}; }
[[nodiscard]] constexpr Quaternion operator/(float lhs, const Quaternion& rhs) noexcept {
    return {
        rhs.x != 0.0f ? lhs / rhs.x : 0.0f,
        rhs.y != 0.0f ? lhs / rhs.y : 0.0f,
        rhs.z != 0.0f ? lhs / rhs.z : 0.0f,
        rhs.w != 0.0f ? lhs / rhs.w : 0.0f
    };
}

// -----------------------------------------------------------------------------
// Color (16 bytes, matches UnityEngine.Color)
// -----------------------------------------------------------------------------
struct Color {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 1.0f;

    constexpr Color() noexcept = default;
    constexpr Color(float r_, float g_, float b_, float a_ = 1.0f) noexcept : r(r_), g(g_), b(b_), a(a_) {}

    [[nodiscard]] static constexpr Color White()   noexcept { return {1.0f, 1.0f, 1.0f, 1.0f}; }
    [[nodiscard]] static constexpr Color Black()   noexcept { return {0.0f, 0.0f, 0.0f, 1.0f}; }
    [[nodiscard]] static constexpr Color Red()     noexcept { return {1.0f, 0.0f, 0.0f, 1.0f}; }
    [[nodiscard]] static constexpr Color Green()   noexcept { return {0.0f, 1.0f, 0.0f, 1.0f}; }
    [[nodiscard]] static constexpr Color Blue()    noexcept { return {0.0f, 0.0f, 1.0f, 1.0f}; }
    [[nodiscard]] static constexpr Color Yellow()  noexcept { return {1.0f, 0.92f, 0.016f, 1.0f}; }
    [[nodiscard]] static constexpr Color Cyan()    noexcept { return {0.0f, 1.0f, 1.0f, 1.0f}; }
    [[nodiscard]] static constexpr Color Magenta() noexcept { return {1.0f, 0.0f, 1.0f, 1.0f}; }
    [[nodiscard]] static constexpr Color Clear()   noexcept { return {0.0f, 0.0f, 0.0f, 0.0f}; }

    [[nodiscard]] constexpr bool operator==(const Color& rhs) const noexcept = default;
    [[nodiscard]] Color32 ToColor32() const noexcept;
    [[nodiscard]] static Color Lerp(const Color& a, const Color& b, float t) noexcept;
};

// -----------------------------------------------------------------------------
// Color32 (4 bytes, matches UnityEngine.Color32)
// -----------------------------------------------------------------------------
struct Color32 {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 255;

    constexpr Color32() noexcept = default;
    constexpr Color32(uint8_t r_, uint8_t g_, uint8_t b_, uint8_t a_ = 255) noexcept : r(r_), g(g_), b(b_), a(a_) {}

    [[nodiscard]] constexpr bool operator==(const Color32& rhs) const noexcept = default;
    [[nodiscard]] constexpr Color ToColor() const noexcept {
        return {r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f};
    }
};

// -----------------------------------------------------------------------------
// Rect (16 bytes, matches UnityEngine.Rect)
// -----------------------------------------------------------------------------
struct Rect {
    float x      = 0.0f;
    float y      = 0.0f;
    float width  = 0.0f;
    float height = 0.0f;

    constexpr Rect() noexcept = default;
    constexpr Rect(float x_, float y_, float w_, float h_) noexcept : x(x_), y(y_), width(w_), height(h_) {}

    [[nodiscard]] constexpr float XMin() const noexcept { return x; }
    [[nodiscard]] constexpr float YMin() const noexcept { return y; }
    [[nodiscard]] constexpr float XMax() const noexcept { return x + width; }
    [[nodiscard]] constexpr float YMax() const noexcept { return y + height; }
    [[nodiscard]] constexpr Vector2 Center() const noexcept { return {x + width * 0.5f, y + height * 0.5f}; }
    [[nodiscard]] constexpr Vector2 Size() const noexcept { return {width, height}; }

    [[nodiscard]] constexpr bool Contains(const Vector2& pt) const noexcept {
        return pt.x >= x && pt.x < (x + width) && pt.y >= y && pt.y < (y + height);
    }

    [[nodiscard]] constexpr bool operator==(const Rect& rhs) const noexcept = default;
};

// -----------------------------------------------------------------------------
// Bounds (24 bytes, matches UnityEngine.Bounds)
// -----------------------------------------------------------------------------
struct Bounds {
    Vector3 center{};
    Vector3 extents{};

    constexpr Bounds() noexcept = default;
    constexpr Bounds(const Vector3& center_, const Vector3& size_) noexcept
        : center(center_), extents(size_.x * 0.5f, size_.y * 0.5f, size_.z * 0.5f) {}

    [[nodiscard]] constexpr Vector3 Size() const noexcept { return extents * 2.0f; }
    [[nodiscard]] constexpr Vector3 Min()  const noexcept { return center - extents; }
    [[nodiscard]] constexpr Vector3 Max()  const noexcept { return center + extents; }

    [[nodiscard]] constexpr bool Contains(const Vector3& pt) const noexcept {
        const Vector3 mn = Min();
        const Vector3 mx = Max();
        return pt.x >= mn.x && pt.x <= mx.x &&
               pt.y >= mn.y && pt.y <= mx.y &&
               pt.z >= mn.z && pt.z <= mx.z;
    }

    [[nodiscard]] constexpr bool operator==(const Bounds& rhs) const noexcept = default;
};

// -----------------------------------------------------------------------------
// Matrix4x4 (64 bytes, column-major matching UnityEngine.Matrix4x4)
// -----------------------------------------------------------------------------
struct Matrix4x4 {
    // Column-major layout matching UnityEngine.Matrix4x4: m[row][col] -> m00, m10, m20, m30, m01, ...
    float m00 = 1.0f, m10 = 0.0f, m20 = 0.0f, m30 = 0.0f;
    float m01 = 0.0f, m11 = 1.0f, m21 = 0.0f, m31 = 0.0f;
    float m02 = 0.0f, m12 = 0.0f, m22 = 1.0f, m32 = 0.0f;
    float m03 = 0.0f, m13 = 0.0f, m23 = 0.0f, m33 = 1.0f;

    constexpr Matrix4x4() noexcept = default;

    [[nodiscard]] static constexpr Matrix4x4 Identity() noexcept { return Matrix4x4{}; }
    [[nodiscard]] static constexpr Matrix4x4 Zero() noexcept {
        Matrix4x4 m{};
        m.m00 = m.m11 = m.m22 = m.m33 = 0.0f;
        return m;
    }

    [[nodiscard]] constexpr bool operator==(const Matrix4x4& rhs) const noexcept = default;

    [[nodiscard]] Matrix4x4 operator*(const Matrix4x4& rhs) const noexcept;
    [[nodiscard]] Vector4 operator*(const Vector4& v) const noexcept;

    [[nodiscard]] Vector3 MultiplyPoint(const Vector3& point) const noexcept;
    [[nodiscard]] Vector3 MultiplyPoint3x4(const Vector3& point) const noexcept;
    [[nodiscard]] Vector3 MultiplyVector(const Vector3& vec) const noexcept;
    [[nodiscard]] Matrix4x4 Transpose() const noexcept;

    // Projects a world-space point using a Unity ViewProjection (projection * worldToCamera) matrix.
    // Returns true if the point is in front of the camera (w > epsilon); outScreenPos has
    // (x, y) in pixels (top-left origin: y=0 at top, y=screenHeight at bottom) and z = NDC depth.
    [[nodiscard]] static bool WorldToScreen(const Vector3& worldPos,
                                            const Matrix4x4& viewProjection,
                                            float screenWidth,
                                            float screenHeight,
                                            Vector3& outScreenPos) noexcept;
};

// ABI layout guarantees
static_assert(sizeof(Vector2)    == 8,  "Vector2 must be 8 bytes");
static_assert(sizeof(Vector3)    == 12, "Vector3 must be 12 bytes");
static_assert(sizeof(Vector4)    == 16, "Vector4 must be 16 bytes");
static_assert(sizeof(Quaternion) == 16, "Quaternion must be 16 bytes");
static_assert(sizeof(Color)      == 16, "Color must be 16 bytes");
static_assert(sizeof(Color32)    == 4,  "Color32 must be 4 bytes");
static_assert(sizeof(Rect)       == 16, "Rect must be 16 bytes");
static_assert(sizeof(Bounds)     == 24, "Bounds must be 24 bytes");
static_assert(sizeof(Matrix4x4)  == 64, "Matrix4x4 must be 64 bytes");

static_assert(std::is_trivially_copyable_v<Vector2>);
static_assert(std::is_trivially_copyable_v<Vector3>);
static_assert(std::is_trivially_copyable_v<Vector4>);
static_assert(std::is_trivially_copyable_v<Quaternion>);
static_assert(std::is_trivially_copyable_v<Color>);
static_assert(std::is_trivially_copyable_v<Color32>);
static_assert(std::is_trivially_copyable_v<Rect>);
static_assert(std::is_trivially_copyable_v<Bounds>);
static_assert(std::is_trivially_copyable_v<Matrix4x4>);

} // namespace Sx::System
