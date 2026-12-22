#include "../../include/SxIL2CPP/System/Math.hpp"

#include <algorithm>
#include <cmath>

namespace Sx::System {

namespace {

constexpr float kEpsilon    = 1e-6f;
constexpr float kSqrEpsilon = 1e-12f;
constexpr float kPi         = 3.14159265358979323846f;
constexpr float kDeg2Rad    = kPi / 180.0f;
constexpr float kRad2Deg    = 180.0f / kPi;

[[nodiscard]] constexpr float Clamp01(float v) noexcept {
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

[[nodiscard]] constexpr float Clamp(float v, float lo, float hi) noexcept {
    return v < lo ? lo : (v > hi ? hi : v);
}

[[nodiscard]] uint8_t FloatToByte(float v) noexcept {
    const float clamped = Clamp01(v) * 255.0f + 0.5f;
    return static_cast<uint8_t>(clamped >= 255.0f ? 255.0f : clamped);
}

} // namespace

// -----------------------------------------------------------------------------
// Vector2
// -----------------------------------------------------------------------------
float Vector2::Magnitude() const noexcept {
    return std::sqrt(SqrMagnitude());
}

Vector2 Vector2::Normalized() const noexcept {
    const float sqr = SqrMagnitude();
    if (sqr <= kSqrEpsilon) return Vector2::Zero();
    const float inv = 1.0f / std::sqrt(sqr);
    return {x * inv, y * inv};
}

void Vector2::Normalize() noexcept {
    *this = Normalized();
}

float Vector2::Distance(const Vector2& a, const Vector2& b) noexcept {
    return (a - b).Magnitude();
}

float Vector2::Angle(const Vector2& from, const Vector2& to) noexcept {
    const float denom = std::sqrt(from.SqrMagnitude() * to.SqrMagnitude());
    if (denom <= kEpsilon) return 0.0f;
    const float dot = Clamp(Dot(from, to) / denom, -1.0f, 1.0f);
    return std::acos(dot) * kRad2Deg;
}

Vector2 Vector2::Lerp(const Vector2& a, const Vector2& b, float t) noexcept {
    return LerpUnclamped(a, b, Clamp01(t));
}

Vector2 Vector2::LerpUnclamped(const Vector2& a, const Vector2& b, float t) noexcept {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}

// -----------------------------------------------------------------------------
// Vector3
// -----------------------------------------------------------------------------
float Vector3::Magnitude() const noexcept {
    return std::sqrt(SqrMagnitude());
}

Vector3 Vector3::Normalized() const noexcept {
    const float sqr = SqrMagnitude();
    if (sqr <= kSqrEpsilon) return Vector3::Zero();
    const float inv = 1.0f / std::sqrt(sqr);
    return {x * inv, y * inv, z * inv};
}

void Vector3::Normalize() noexcept {
    *this = Normalized();
}

float Vector3::Distance(const Vector3& a, const Vector3& b) noexcept {
    return (a - b).Magnitude();
}

float Vector3::Angle(const Vector3& from, const Vector3& to) noexcept {
    const float denom = std::sqrt(from.SqrMagnitude() * to.SqrMagnitude());
    if (denom <= kEpsilon) return 0.0f;
    const float dot = Clamp(Dot(from, to) / denom, -1.0f, 1.0f);
    return std::acos(dot) * kRad2Deg;
}

float Vector3::SignedAngle(const Vector3& from, const Vector3& to, const Vector3& axis) noexcept {
    const float unsignedAngle = Angle(from, to);
    const Vector3 cross = Cross(from, to);
    const float sign = Dot(axis, cross) >= 0.0f ? 1.0f : -1.0f;
    return unsignedAngle * sign;
}

Vector3 Vector3::Project(const Vector3& vec, const Vector3& onNormal) noexcept {
    const float sqrMag = onNormal.SqrMagnitude();
    if (sqrMag <= kSqrEpsilon) return Vector3::Zero();
    const float dot = Dot(vec, onNormal);
    return onNormal * (dot / sqrMag);
}

Vector3 Vector3::ProjectOnPlane(const Vector3& vec, const Vector3& planeNormal) noexcept {
    return vec - Project(vec, planeNormal);
}

Vector3 Vector3::Reflect(const Vector3& inDirection, const Vector3& inNormal) noexcept {
    const float factor = -2.0f * Dot(inNormal, inDirection);
    return {
        factor * inNormal.x + inDirection.x,
        factor * inNormal.y + inDirection.y,
        factor * inNormal.z + inDirection.z
    };
}

Vector3 Vector3::Orthogonal(const Vector3& v) noexcept {
    const float ax = std::fabs(v.x);
    const float ay = std::fabs(v.y);
    const float az = std::fabs(v.z);
    if (ax <= kEpsilon && ay <= kEpsilon && az <= kEpsilon) {
        return Vector3::Right();
    }
    const Vector3 other = (ax < ay)
        ? ((ax < az) ? Vector3::Right() : Vector3::Forward())
        : ((ay < az) ? Vector3::Up() : Vector3::Forward());
    return Cross(v, other);
}

Vector3 Vector3::Lerp(const Vector3& a, const Vector3& b, float t) noexcept {
    return LerpUnclamped(a, b, Clamp01(t));
}

Vector3 Vector3::LerpUnclamped(const Vector3& a, const Vector3& b, float t) noexcept {
    return {
        a.x + (b.x - a.x) * t,
        a.y + (b.y - a.y) * t,
        a.z + (b.z - a.z) * t
    };
}

Vector3 Vector3::MoveTowards(const Vector3& current, const Vector3& target, float maxDistanceDelta) noexcept {
    const Vector3 delta = target - current;
    const float sqrDist = delta.SqrMagnitude();
    if (sqrDist == 0.0f || (maxDistanceDelta >= 0.0f && sqrDist <= maxDistanceDelta * maxDistanceDelta)) {
        return target;
    }
    const float dist = std::sqrt(sqrDist);
    return current + delta * (maxDistanceDelta / dist);
}

Vector3 Vector3::ClampMagnitude(const Vector3& vec, float maxLength) noexcept {
    if (maxLength <= 0.0f) return Vector3::Zero();
    const float sqrMag = vec.SqrMagnitude();
    if (sqrMag > maxLength * maxLength) {
        return vec * (maxLength / std::sqrt(sqrMag));
    }
    return vec;
}

// -----------------------------------------------------------------------------
// Vector4
// -----------------------------------------------------------------------------
float Vector4::Magnitude() const noexcept {
    return std::sqrt(SqrMagnitude());
}

Vector4 Vector4::Normalized() const noexcept {
    const float sqr = SqrMagnitude();
    if (sqr <= kSqrEpsilon) return Vector4::Zero();
    const float inv = 1.0f / std::sqrt(sqr);
    return {x * inv, y * inv, z * inv, w * inv};
}

// -----------------------------------------------------------------------------
// Quaternion
// -----------------------------------------------------------------------------
float Quaternion::Magnitude() const noexcept {
    return std::sqrt(SqrMagnitude());
}

Quaternion Quaternion::Normalized() const noexcept {
    const float sqr = SqrMagnitude();
    if (sqr <= kSqrEpsilon) return Quaternion::Identity();
    const float inv = 1.0f / std::sqrt(sqr);
    return {x * inv, y * inv, z * inv, w * inv};
}

Quaternion Quaternion::Inverse() const noexcept {
    const float sqr = SqrMagnitude();
    if (sqr <= kSqrEpsilon) return Quaternion::Identity();
    const float inv = 1.0f / sqr;
    return {-x * inv, -y * inv, -z * inv, w * inv};
}

Vector3 Quaternion::ToEuler() const noexcept {
    const Quaternion q = Normalized();

    // Unity intrinsic Y-X-Z Euler order matching FromEuler(x, y, z) = q_y * q_x * q_z.
    // From R = Ry(Y) * Rx(X) * Rz(Z):
    //   R12 = -sin(X) = 2*(y*z - w*x)  =>  sin(X) = 2*(w*x - y*z)
    constexpr float kGimbalThreshold = 0.999999f;
    const float sinX = Clamp(2.0f * (q.w * q.x - q.y * q.z), -1.0f, 1.0f);
    const float eulerX = std::asin(sinX);

    float eulerY = 0.0f;
    float eulerZ = 0.0f;
    if (std::fabs(sinX) < kGimbalThreshold) {
        // Non-gimbal-lock: cos(X) > 0
        //   R02 = sin(Y)*cos(X) = 2*(x*z + w*y),  R22 = cos(Y)*cos(X) = 1 - 2*(x*x + y*y)
        //   R10 = cos(X)*sin(Z) = 2*(x*y + w*z),  R11 = cos(X)*cos(Z) = 1 - 2*(x*x + z*z)
        eulerY = std::atan2(2.0f * (q.x * q.z + q.w * q.y),
                            1.0f - 2.0f * (q.x * q.x + q.y * q.y));
        eulerZ = std::atan2(2.0f * (q.x * q.y + q.w * q.z),
                            1.0f - 2.0f * (q.x * q.x + q.z * q.z));
    } else {
        // Gimbal lock at X = +/-90 deg: fold roll into yaw (Z = 0) with zero NaN.
        //   At X = +90 deg: R01 =  sin(Y - Z) = 2*(x*y - w*z), R00 = cos(Y - Z) = 1 - 2*(y*y + z*z)
        //   At X = -90 deg: R01 = -sin(Y + Z) = 2*(x*y - w*z), R00 = cos(Y + Z) = 1 - 2*(y*y + z*z)
        const float r00 = 1.0f - 2.0f * (q.y * q.y + q.z * q.z);
        const float r01 = 2.0f * (q.x * q.y - q.w * q.z);
        eulerY = (sinX > 0.0f) ? std::atan2(r01, r00) : std::atan2(-r01, r00);
        eulerZ = 0.0f;
    }

    return {eulerX * kRad2Deg, eulerY * kRad2Deg, eulerZ * kRad2Deg};
}

void Quaternion::ToAngleAxis(float& outAngleDeg, Vector3& outAxis) const noexcept {
    Quaternion q = *this;
    if (std::fabs(q.w) > 1.0f) {
        q = q.Normalized();
    }
    const float clampedW = Clamp(q.w, -1.0f, 1.0f);
    outAngleDeg = 2.0f * std::acos(clampedW) * kRad2Deg;

    const float s = std::sqrt(std::max(0.0f, 1.0f - clampedW * clampedW));
    if (s <= kEpsilon) {
        outAxis = Vector3::Right();
    } else {
        const float inv = 1.0f / s;
        outAxis = {q.x * inv, q.y * inv, q.z * inv};
    }
}

float Quaternion::Angle(const Quaternion& a, const Quaternion& b) noexcept {
    const float denom = std::sqrt(a.SqrMagnitude() * b.SqrMagnitude());
    if (denom <= kEpsilon) return 0.0f;
    const float dot = Clamp(std::fabs(Dot(a, b)) / denom, 0.0f, 1.0f);
    return 2.0f * std::acos(dot) * kRad2Deg;
}

Quaternion Quaternion::FromEuler(float xDeg, float yDeg, float zDeg) noexcept {
    const float hx = xDeg * kDeg2Rad * 0.5f;
    const float hy = yDeg * kDeg2Rad * 0.5f;
    const float hz = zDeg * kDeg2Rad * 0.5f;

    const float cx = std::cos(hx);
    const float sx = std::sin(hx);
    const float cy = std::cos(hy);
    const float sy = std::sin(hy);
    const float cz = std::cos(hz);
    const float sz = std::sin(hz);

    return {
        sx * cy * cz + cx * sy * sz,
        cx * sy * cz - sx * cy * sz,
        cx * cy * sz - sx * sy * cz,
        cx * cy * cz + sx * sy * sz
    };
}

Quaternion Quaternion::FromEuler(const Vector3& eulerDeg) noexcept {
    return FromEuler(eulerDeg.x, eulerDeg.y, eulerDeg.z);
}

Quaternion Quaternion::AngleAxis(float angleDeg, const Vector3& axis) noexcept {
    const Vector3 normAxis = axis.Normalized();
    if (normAxis.SqrMagnitude() <= kSqrEpsilon) {
        return Quaternion::Identity();
    }
    const float halfRad = angleDeg * kDeg2Rad * 0.5f;
    const float s = std::sin(halfRad);
    return {normAxis.x * s, normAxis.y * s, normAxis.z * s, std::cos(halfRad)};
}

Quaternion Quaternion::LookRotation(const Vector3& forward, const Vector3& upwards) noexcept {
    const Vector3 f = forward.Normalized();
    if (f.SqrMagnitude() <= kSqrEpsilon) {
        return Quaternion::Identity();
    }
    Vector3 r = Vector3::Cross(upwards, f).Normalized();
    if (r.SqrMagnitude() <= kSqrEpsilon) {
        r = Vector3::Orthogonal(f).Normalized();
    }
    const Vector3 u = Vector3::Cross(f, r);

    const float m00 = r.x, m01 = u.x, m02 = f.x;
    const float m10 = r.y, m11 = u.y, m12 = f.y;
    const float m20 = r.z, m21 = u.z, m22 = f.z;

    const float trace = m00 + m11 + m22;
    Quaternion q{};
    if (trace > 0.0f) {
        const float s = std::sqrt(trace + 1.0f);
        q.w = s * 0.5f;
        const float inv = 0.5f / s;
        q.x = (m21 - m12) * inv;
        q.y = (m02 - m20) * inv;
        q.z = (m10 - m01) * inv;
    } else if (m00 >= m11 && m00 >= m22) {
        const float s = std::sqrt(1.0f + m00 - m11 - m22);
        const float inv = 0.5f / s;
        q.x = 0.5f * s;
        q.y = (m01 + m10) * inv;
        q.z = (m02 + m20) * inv;
        q.w = (m21 - m12) * inv;
    } else if (m11 > m22) {
        const float s = std::sqrt(1.0f + m11 - m00 - m22);
        const float inv = 0.5f / s;
        q.x = (m10 + m01) * inv;
        q.y = 0.5f * s;
        q.z = (m21 + m12) * inv;
        q.w = (m02 - m20) * inv;
    } else {
        const float s = std::sqrt(1.0f + m22 - m00 - m11);
        const float inv = 0.5f / s;
        q.x = (m20 + m02) * inv;
        q.y = (m21 + m12) * inv;
        q.z = 0.5f * s;
        q.w = (m10 - m01) * inv;
    }
    return q.Normalized();
}

Quaternion Quaternion::Slerp(const Quaternion& a, const Quaternion& b, float t) noexcept {
    const float tc = Clamp01(t);
    const Quaternion qa = a.Normalized();
    Quaternion qb = b.Normalized();

    float dot = Dot(qa, qb);
    if (dot < 0.0f) {
        qb = -qb;
        dot = -dot;
    }
    if (dot > 0.9995f) {
        return Lerp(qa, qb, tc);
    }

    dot = Clamp(dot, -1.0f, 1.0f);
    const float theta0 = std::acos(dot);
    const float sinTheta0 = std::sin(theta0);
    if (std::fabs(sinTheta0) <= kEpsilon) {
        return Lerp(qa, qb, tc);
    }
    const float theta = theta0 * tc;
    const float s0 = std::sin(theta0 - theta) / sinTheta0;
    const float s1 = std::sin(theta) / sinTheta0;
    return (qa * s0 + qb * s1).Normalized();
}

Quaternion Quaternion::Lerp(const Quaternion& a, const Quaternion& b, float t) noexcept {
    const float tc = Clamp01(t);
    Quaternion qb = b;
    if (Dot(a, b) < 0.0f) {
        qb = -qb;
    }
    return Quaternion{
        a.x + (qb.x - a.x) * tc,
        a.y + (qb.y - a.y) * tc,
        a.z + (qb.z - a.z) * tc,
        a.w + (qb.w - a.w) * tc
    }.Normalized();
}

// -----------------------------------------------------------------------------
// Color
// -----------------------------------------------------------------------------
Color32 Color::ToColor32() const noexcept {
    return {FloatToByte(r), FloatToByte(g), FloatToByte(b), FloatToByte(a)};
}

Color Color::Lerp(const Color& a, const Color& b, float t) noexcept {
    const float tc = Clamp01(t);
    return {
        a.r + (b.r - a.r) * tc,
        a.g + (b.g - a.g) * tc,
        a.b + (b.b - a.b) * tc,
        a.a + (b.a - a.a) * tc
    };
}

// -----------------------------------------------------------------------------
// Matrix4x4
// -----------------------------------------------------------------------------
Matrix4x4 Matrix4x4::operator*(const Matrix4x4& rhs) const noexcept {
    Matrix4x4 r{};
    r.m00 = m00 * rhs.m00 + m01 * rhs.m10 + m02 * rhs.m20 + m03 * rhs.m30;
    r.m10 = m10 * rhs.m00 + m11 * rhs.m10 + m12 * rhs.m20 + m13 * rhs.m30;
    r.m20 = m20 * rhs.m00 + m21 * rhs.m10 + m22 * rhs.m20 + m23 * rhs.m30;
    r.m30 = m30 * rhs.m00 + m31 * rhs.m10 + m32 * rhs.m20 + m33 * rhs.m30;

    r.m01 = m00 * rhs.m01 + m01 * rhs.m11 + m02 * rhs.m21 + m03 * rhs.m31;
    r.m11 = m10 * rhs.m01 + m11 * rhs.m11 + m12 * rhs.m21 + m13 * rhs.m31;
    r.m21 = m20 * rhs.m01 + m21 * rhs.m11 + m22 * rhs.m21 + m23 * rhs.m31;
    r.m31 = m30 * rhs.m01 + m31 * rhs.m11 + m32 * rhs.m21 + m33 * rhs.m31;

    r.m02 = m00 * rhs.m02 + m01 * rhs.m12 + m02 * rhs.m22 + m03 * rhs.m32;
    r.m12 = m10 * rhs.m02 + m11 * rhs.m12 + m12 * rhs.m22 + m13 * rhs.m32;
    r.m22 = m20 * rhs.m02 + m21 * rhs.m12 + m22 * rhs.m22 + m23 * rhs.m32;
    r.m32 = m30 * rhs.m02 + m31 * rhs.m12 + m32 * rhs.m22 + m33 * rhs.m32;

    r.m03 = m00 * rhs.m03 + m01 * rhs.m13 + m02 * rhs.m23 + m03 * rhs.m33;
    r.m13 = m10 * rhs.m03 + m11 * rhs.m13 + m12 * rhs.m23 + m13 * rhs.m33;
    r.m23 = m20 * rhs.m03 + m21 * rhs.m13 + m22 * rhs.m23 + m23 * rhs.m33;
    r.m33 = m30 * rhs.m03 + m31 * rhs.m13 + m32 * rhs.m23 + m33 * rhs.m33;
    return r;
}

Vector4 Matrix4x4::operator*(const Vector4& v) const noexcept {
    return {
        m00 * v.x + m01 * v.y + m02 * v.z + m03 * v.w,
        m10 * v.x + m11 * v.y + m12 * v.z + m13 * v.w,
        m20 * v.x + m21 * v.y + m22 * v.z + m23 * v.w,
        m30 * v.x + m31 * v.y + m32 * v.z + m33 * v.w
    };
}

Vector3 Matrix4x4::MultiplyPoint(const Vector3& point) const noexcept {
    const float x = m00 * point.x + m01 * point.y + m02 * point.z + m03;
    const float y = m10 * point.x + m11 * point.y + m12 * point.z + m13;
    const float z = m20 * point.x + m21 * point.y + m22 * point.z + m23;
    const float w = m30 * point.x + m31 * point.y + m32 * point.z + m33;
    if (std::fabs(w) <= kEpsilon) return Vector3::Zero();
    const float invW = 1.0f / w;
    return {x * invW, y * invW, z * invW};
}

Vector3 Matrix4x4::MultiplyPoint3x4(const Vector3& point) const noexcept {
    return {
        m00 * point.x + m01 * point.y + m02 * point.z + m03,
        m10 * point.x + m11 * point.y + m12 * point.z + m13,
        m20 * point.x + m21 * point.y + m22 * point.z + m23
    };
}

Vector3 Matrix4x4::MultiplyVector(const Vector3& vec) const noexcept {
    return {
        m00 * vec.x + m01 * vec.y + m02 * vec.z,
        m10 * vec.x + m11 * vec.y + m12 * vec.z,
        m20 * vec.x + m21 * vec.y + m22 * vec.z
    };
}

Matrix4x4 Matrix4x4::Transpose() const noexcept {
    Matrix4x4 r{};
    r.m00 = m00; r.m10 = m01; r.m20 = m02; r.m30 = m03;
    r.m01 = m10; r.m11 = m11; r.m21 = m12; r.m31 = m13;
    r.m02 = m20; r.m12 = m21; r.m22 = m22; r.m32 = m23;
    r.m03 = m30; r.m13 = m31; r.m23 = m32; r.m33 = m33;
    return r;
}

bool Matrix4x4::WorldToScreen(const Vector3& worldPos,
                              const Matrix4x4& viewProjection,
                              float screenWidth,
                              float screenHeight,
                              Vector3& outScreenPos) noexcept {
    const Vector4 clip = viewProjection * Vector4{worldPos.x, worldPos.y, worldPos.z, 1.0f};
    if (clip.w <= kEpsilon) {
        return false;
    }
    const float invW = 1.0f / clip.w;
    const float ndcX = clip.x * invW;
    const float ndcY = clip.y * invW;
    const float ndcZ = clip.z * invW;

    outScreenPos.x = (ndcX * 0.5f + 0.5f) * screenWidth;
    outScreenPos.y = (0.5f - ndcY * 0.5f) * screenHeight;
    outScreenPos.z = ndcZ;
    return true;
}

} // namespace Sx::System
