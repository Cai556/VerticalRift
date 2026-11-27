// =============================================================================
//  Vec2.h  ——  二维向量
//  仅保留游戏所需的运算，避免引入第三方数学库，保证工程零依赖。
// =============================================================================
#pragma once
#include <cmath>

namespace vr {

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;

    Vec2() = default;
    Vec2(float x_, float y_) : x(x_), y(y_) {}

    Vec2 operator+(const Vec2& o) const { return Vec2(x + o.x, y + o.y); }
    Vec2 operator-(const Vec2& o) const { return Vec2(x - o.x, y - o.y); }
    Vec2 operator*(float k)      const { return Vec2(x * k, y * k); }
    Vec2 operator/(float k)      const { return Vec2(x / k, y / k); }

    Vec2& operator+=(const Vec2& o) { x += o.x; y += o.y; return *this; }
    Vec2& operator-=(const Vec2& o) { x -= o.x; y -= o.y; return *this; }
    Vec2& operator*=(float k)       { x *= k;   y *= k;   return *this; }

    float lengthSq() const { return x * x + y * y; }
    float length()   const { return std::sqrt(lengthSq()); }

    // 归一化；零向量安全返回 (0,0)
    Vec2 normalized() const {
        const float len = length();
        return (len > 1e-6f) ? Vec2(x / len, y / len) : Vec2(0.0f, 0.0f);
    }

    // 限制最大长度（摇杆输入用）
    Vec2 clampedMagnitude(float maxLen) const {
        const float len = length();
        if (len <= maxLen || len < 1e-6f) return *this;
        return Vec2(x / len * maxLen, y / len * maxLen);
    }

    float dot(const Vec2& o) const { return x * o.x + y * o.y; }
    float cross(const Vec2& o) const { return x * o.y - y * o.x; }

    // 逆时针旋转 90 度，常用于求法线
    Vec2 perp() const { return Vec2(-y, x); }

    Vec2 rotated(float rad) const {
        const float c = std::cos(rad), s = std::sin(rad);
        return Vec2(x * c - y * s, x * s + y * c);
    }

    static Vec2 lerp(const Vec2& a, const Vec2& b, float t) {
        return Vec2(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t);
    }
    static Vec2 fromAngle(float rad) { return Vec2(std::cos(rad), std::sin(rad)); }
};

inline float distance(const Vec2& a, const Vec2& b) { return (a - b).length(); }
inline float distanceSq(const Vec2& a, const Vec2& b) { return (a - b).lengthSq(); }

// 常用小工具：把浮点限制在 [lo, hi]
inline float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }

// 帧率无关的指数趋近（比 lerp(a,b,t) 更稳定）
inline float damp(float cur, float target, float speed, float dt) {
    return lerpf(cur, target, 1.0f - std::exp(-speed * dt));
}

} // namespace vr
