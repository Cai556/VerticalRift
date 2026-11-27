// =============================================================================
//  Color.h  ——  颜色与游戏配色
//  颜色以 0~1 浮点表示，最终原样写入绘制指令缓冲，由前端换算成 CSS 颜色。
// =============================================================================
#pragma once
#include <cmath>

namespace vr {

struct Color {
    float r = 1.0f, g = 1.0f, b = 1.0f, a = 1.0f;

    constexpr Color() = default;
    constexpr Color(float r_, float g_, float b_, float a_ = 1.0f)
        : r(r_), g(g_), b(b_), a(a_) {}

    // 0xRRGGBB 形式的十六进制构造，写调色板时更直观
    static constexpr Color hex(unsigned int rgb, float alpha = 1.0f) {
        return Color(static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
                     static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
                     static_cast<float>(rgb & 0xFF) / 255.0f, alpha);
    }

    constexpr Color withAlpha(float alpha) const { return Color(r, g, b, alpha); }

    // 亮度调整，用于生成高光 / 阴影
    Color lighten(float k) const {
        return Color(std::fmin(1.0f, r + k), std::fmin(1.0f, g + k),
                     std::fmin(1.0f, b + k), a);
    }
    Color darken(float k) const {
        return Color(std::fmax(0.0f, r - k), std::fmax(0.0f, g - k),
                     std::fmax(0.0f, b - k), a);
    }

    static Color lerp(const Color& x, const Color& y, float t) {
        return Color(x.r + (y.r - x.r) * t, x.g + (y.g - x.g) * t,
                     x.b + (y.b - x.b) * t, x.a + (y.a - x.a) * t);
    }
};

// -----------------------------------------------------------------------------
//  全局调色板：暗色奇幻 + 冷蓝（我方）/ 暖红（敌方）双色对抗
// -----------------------------------------------------------------------------
namespace pal {
    constexpr Color BG_DEEP    = Color::hex(0x0B1220).withAlpha(1.0f); // 底色
    constexpr Color GRASS      = Color(0.098f, 0.168f, 0.152f);        // 草地
    constexpr Color LANE       = Color(0.232f, 0.262f, 0.300f);        // 兵线石板
    constexpr Color LANE_EDGE  = Color(0.330f, 0.380f, 0.430f);
    constexpr Color BUSH       = Color(0.098f, 0.278f, 0.196f);        // 草丛
    constexpr Color BUSH_HI    = Color(0.145f, 0.380f, 0.267f);

    constexpr Color BLUE       = Color::hex(0x3FA9F5);
    constexpr Color BLUE_DEEP  = Color::hex(0x1B6FB5);
    constexpr Color RED        = Color::hex(0xFF5A5F);
    constexpr Color RED_DEEP   = Color::hex(0xB62B3A);
    constexpr Color GOLD       = Color::hex(0xFFC85C);
    constexpr Color WHITE      = Color(1.0f, 1.0f, 1.0f, 1.0f);
    constexpr Color DARK       = Color::hex(0x0A1018);

    // 技能元素色
    constexpr Color ARCANE     = Color::hex(0x8C7BFF);
    constexpr Color FROST      = Color::hex(0x66D9FF);
    constexpr Color BLADE      = Color::hex(0xFFE7A8);
    constexpr Color BLOOD      = Color::hex(0xFF3B57);
    constexpr Color NATURE     = Color::hex(0x7BE495);
}

// 阵营主色（2 = 中立野怪）
inline Color teamColor(int team) {
    if (team == 0) return pal::BLUE;
    if (team == 1) return pal::RED;
    return pal::NATURE;
}
inline Color teamDeep(int team) {
    if (team == 0) return pal::BLUE_DEEP;
    if (team == 1) return pal::RED_DEEP;
    return Color(0.07f, 0.18f, 0.12f);
}

} // namespace vr
