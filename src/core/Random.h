// =============================================================================
//  Random.h  ——  轻量确定性随机数
//  不用 std::random_device，保证同一份种子能复现同一局战斗，方便调试与录像。
// =============================================================================
#pragma once
#include <cstdint>

namespace vr {

class Rng {
public:
    explicit Rng(uint32_t seed = 0x9E3779B9u) : state_(seed ? seed : 1u) {}

    void seed(uint32_t s) { state_ = s ? s : 1u; }

    // [0, 1)
    float next() {
        state_ = state_ * 1664525u + 1013904223u;   // Numerical Recipes LCG
        return static_cast<float>((state_ >> 8) & 0x00FFFFFFu) / 16777216.0f;
    }

    // [lo, hi)
    float range(float lo, float hi) { return lo + (hi - lo) * next(); }

    // [lo, hi] 整数
    int rangeInt(int lo, int hi) {
        if (hi <= lo) return lo;
        return lo + static_cast<int>(next() * static_cast<float>(hi - lo + 1));
    }

    // 以 p 的概率返回 true
    bool chance(float p) { return next() < p; }

private:
    uint32_t state_;
};

// 全局随机源（对局内使用，保证可复现）
inline Rng& globalRng() {
    static Rng rng(20261106u);
    return rng;
}

} // namespace vr
