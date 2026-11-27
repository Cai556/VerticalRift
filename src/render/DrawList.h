// =============================================================================
//  DrawList.h  ——  立即模式绘制指令列表
//
//  架构说明（本工程的核心设计）：
//    游戏逻辑与可视化彻底分离。C++ 每帧把所有图元（圆、矩形、光晕、弧线…）
//    压入一个定长的浮点缓冲区，前端 JS 读取该缓冲区并用 Canvas2D 逐条回放。
//    C++ 不依赖任何图形 API，因此同一份逻辑既能编译成 WebAssembly，
//    也能在将来接 OpenGL / SDL 后端，这是"渲染后端可替换"的经典做法。
// =============================================================================
#pragma once
#include <vector>
#include "../core/Vec2.h"
#include "../core/Color.h"

namespace vr {

// 图元类型（与 web/renderer.js 中的 switch 分支一一对应，修改需同步）
enum class DrawType : int {
    Circle    = 0,  // 实心圆      x,y  r=a
    Ring      = 1,  // 描边圆      x,y  r=a      extra=线宽
    Rect      = 2,  // 实心矩形    x,y  w=a h=b
    RoundRect = 3,  // 圆角矩形    x,y  w=a h=b    extra=圆角
    Line      = 4,  // 线段        x,y -> a,b     extra=线宽
    Glow      = 5,  // 径向光晕    x,y  r=a（中心实、边缘透明）
    Arc       = 6,  // 圆弧描边    x,y  r=a  rot=起始角 arc=扫过角  extra=线宽
    Ellipse   = 7,  // 椭圆        x,y  rx=a ry=b  rot=旋转
    Triangle  = 8,  // 三角形      p1(x,y) p2(a,b) p3(rot,arc)
    Square    = 9,  // 旋转方块    x,y  half=a  rot=旋转角
};

// 单条绘制指令：13 个 float，与前端 Float32Array 的 stride 保持一致
struct DrawCmd {
    float type = 0.0f;
    float x = 0.0f, y = 0.0f;
    float a = 0.0f, b = 0.0f;
    float rot = 0.0f, arc = 0.0f;
    float r = 1.0f, g = 1.0f, bl = 1.0f, alpha = 1.0f;
    float extra = 1.0f;
};

// 飘字（伤害数字、获得金钱等），由前端负责排版
struct FloatText {
    float x = 0.0f, y = 0.0f;
    float vy = 0.0f;
    float life = 1.0f, maxLife = 1.0f;
    float value = 0.0f;      // 数值，前端四舍五入成整数
    float size = 1.0f;       // 相对字号
    float r = 1.0f, g = 1.0f, b = 1.0f, a = 1.0f;
    float style = 0.0f;      // 0=伤害 1=治疗/护盾 2=金币
};

class DrawList {
public:
    static constexpr int STRIDE = 12;   // type,x,y,a,b,rot,arc,r,g,b,alpha,extra

    DrawList() { cmds_.reserve(4096); texts_.reserve(128); }

    void clear() {
        cmds_.clear();
        texts_.clear();
        local_ = false;
    }

    // -------------------------------------------------------------------------
    //  视角镜像：红方（联机加入方）看到的地图要转 180°，才能和蓝方一样
    //  「从下往上推进」。这里把每条绘制指令的坐标统一映射到「视图坐标系」
    //      vx = W - x, vy = H - y
    //  注意：这是刚性旋转，地面与单位的相对位置完全不变；前端只要把摄像机
    //  也换成同一个视图坐标系即可，Canvas 不需要再做旋转，飘字因此保持正立。
    //  ui_ 是屏幕空间图层（小地图），不设置 flip，由 drawMinimap 自己镜像。
    // -------------------------------------------------------------------------
    void setViewFlip(bool on, float w, float h) {
        flip_ = on;
        vw_ = w;
        vh_ = h;
    }
    bool viewFlip() const { return flip_; }
    float tx(float x) const { return flip_ ? vw_ - x : x; }
    float ty(float y) const { return flip_ ? vh_ - y : y; }

    // 局部锚点：绘制"一个有上下结构的物体"时调用。
    // 变换退化为纯平移 (x,y) -> (W-2ax+x, H-2ay+y)：
    // 物体中心落在全局镜像后的位置，但自身不旋转，塔不会倒立、血条仍在头顶。
    // 地面 / 弹道 / 粒子仍走全局 180° 旋转。
    void setLocalAnchor(float ax, float ay) { local_ = true; lax_ = ax; lay_ = ay; }
    void clearLocalAnchor() { local_ = false; }
    float ox() const { return flip_ ? (local_ ? vw_ - 2.0f * lax_ : 0.0f) : 0.0f; }
    float oy() const { return flip_ ? (local_ ? vh_ - 2.0f * lay_ : 0.0f) : 0.0f; }

    // ---------------- 基础图元 ----------------
    void circle(float x, float y, float radius, const Color& c) {
        if (radius <= 0.0f || c.a <= 0.003f) return;
        push(DrawType::Circle, x, y, radius, 0.0f, 0.0f, 0.0f, c, 1.0f);
    }

    void ring(float x, float y, float radius, const Color& c, float width = 2.0f) {
        if (radius <= 0.0f || c.a <= 0.003f) return;
        push(DrawType::Ring, x, y, radius, 0.0f, 0.0f, 0.0f, c, width);
    }

    void rect(float x, float y, float w, float h, const Color& c) {
        if (w <= 0.0f || h <= 0.0f || c.a <= 0.003f) return;
        push(DrawType::Rect, x, y, w, h, 0.0f, 0.0f, c, 0.0f);
    }

    void roundRect(float x, float y, float w, float h, float radius,
                   const Color& c, float rot = 0.0f) {
        if (w <= 0.0f || h <= 0.0f || c.a <= 0.003f) return;
        push(DrawType::RoundRect, x, y, w, h, rot, 0.0f, c, radius);
    }

    void line(float x1, float y1, float x2, float y2, const Color& c, float width = 2.0f) {
        if (c.a <= 0.003f) return;
        push(DrawType::Line, x1, y1, x2, y2, 0.0f, 0.0f, c, width);
    }

    // 径向光晕：绘制特效的主要手段，中心亮、边缘淡出
    void glow(float x, float y, float radius, const Color& c) {
        if (radius <= 0.0f || c.a <= 0.003f) return;
        push(DrawType::Glow, x, y, radius, 0.0f, 0.0f, 0.0f, c, 0.0f);
    }

    void arc(float x, float y, float radius, float startAngle, float sweep,
             const Color& c, float width = 3.0f) {
        if (radius <= 0.0f || c.a <= 0.003f) return;
        push(DrawType::Arc, x, y, radius, 0.0f, startAngle, sweep, c, width);
    }

    void ellipse(float x, float y, float rx, float ry, const Color& c, float rot = 0.0f) {
        if (rx <= 0.0f || ry <= 0.0f || c.a <= 0.003f) return;
        push(DrawType::Ellipse, x, y, rx, ry, rot, 0.0f, c, 0.0f);
    }

    void triangle(const Vec2& p1, const Vec2& p2, const Vec2& p3, const Color& c) {
        if (c.a <= 0.003f) return;
        push(DrawType::Triangle, p1.x, p1.y, p2.x, p2.y, p3.x, p3.y, c, 0.0f);
    }

    void square(float x, float y, float half, float rot, const Color& c) {
        if (half <= 0.0f || c.a <= 0.003f) return;
        push(DrawType::Square, x, y, half, 0.0f, rot, 0.0f, c, 0.0f);
    }

    // ---------------- 组合图元 ----------------
    // 带描边的实心圆（单位最常见的画法）
    void disc(float x, float y, float radius, const Color& fill,
              const Color& stroke, float strokeWidth = 2.5f) {
        circle(x, y, radius, fill);
        ring(x, y, radius, stroke, strokeWidth);
    }

    // 投影：地面上的柔和暗影
    void shadow(float x, float y, float rx, float ry, float alpha = 0.34f) {
        ellipse(x, y, rx, ry, Color(0.02f, 0.04f, 0.06f, alpha));
    }

    // ---------------- 飘字 ----------------
    // 直接追加一条已算好生命周期的飘字（World 自己维护飘字动画）
    void rawText(const FloatText& t) {
        if (texts_.size() >= 512) return;
        FloatText v = t;
        if (flip_ && !local_) {
            v.x = tx(v.x);
            v.y = ty(v.y);
            v.vy = -v.vy;      // 世界里"往上飘"，镜像后仍要往上飘
        } else if (flip_) {
            v.x += ox();
            v.y += oy();
        }
        texts_.push_back(v);
    }

    void text(float x, float y, float value, const Color& c, float size = 1.0f,
              int style = 0, float riseSpeed = 92.0f) {
        FloatText t;
        if (flip_ && local_) {
            t.x = x + ox(); t.y = y + oy();
            t.vy = riseSpeed;
        } else {
            t.x = tx(x); t.y = ty(y);
            t.vy = (flip_ && !local_) ? -riseSpeed : riseSpeed;
        }
        t.life = 0.95f; t.maxLife = 0.95f;
        t.value = value;
        t.size = size;
        t.r = c.r; t.g = c.g; t.b = c.b; t.a = c.a;
        t.style = static_cast<float>(style);
        texts_.push_back(t);
    }

    void textColored(float x, float y, float value, int style) {
        switch (style) {
            case 2: text(x, y, value, pal::GOLD, 1.05f, 2); break;          // 金币
            case 1: text(x, y, value, pal::NATURE, 1.0f, 1); break;         // 治疗
            default: text(x, y, value, pal::WHITE, 1.0f, 0); break;
        }
    }

    // ---------------- 数据访问 ----------------
    const DrawCmd* data() const { return cmds_.data(); }
    int count() const { return static_cast<int>(cmds_.size()); }
    const FloatText* texts() const { return texts_.data(); }
    int textCount() const { return static_cast<int>(texts_.size()); }

    // 上限保护：极端情况下也不会撑爆缓冲区
    static constexpr int MAX_CMDS = 8000;

private:
    void push(DrawType t, float x, float y, float a, float b, float rot, float arc,
              const Color& c, float extra) {
        if (static_cast<int>(cmds_.size()) >= MAX_CMDS) return;

        if (flip_ && local_) {
            // 局部锚点：纯平移，物体自身保持正立。
            const float dx = ox(), dy = oy();
            switch (t) {
            case DrawType::Rect:
            case DrawType::RoundRect:
                x += dx; y += dy;                 // a/b 是宽高，不能平移
                break;
            case DrawType::Line:
                x += dx; y += dy; a += dx; b += dy;
                break;
            case DrawType::Triangle:
                x += dx; y += dy; a += dx; b += dy; rot += dx; arc += dy;
                break;
            default:                            // Circle / Ring / Glow / Arc / Ellipse / Square
                x += dx; y += dy;                // 角度参数保持原值
                break;
            }
        } else if (flip_) {
            // 全局 180° 旋转：(x,y) -> (W-x, H-y)。
            // 带"左上角 + 宽高"的图元要重新算左上角；三顶点图元逐点映射；
            // 角度型参数统一 +PI，和坐标点的旋转保持一致。
            constexpr float PI = 3.14159265f;
            switch (t) {
            case DrawType::Rect:
            case DrawType::RoundRect: {
                const float nx = tx(x + a);
                const float ny = ty(y + b);
                x = nx; y = ny;
                if (t == DrawType::RoundRect) rot += PI;
                break;
            }
            case DrawType::Line: {
                const float x2 = a, y2 = b;
                const float nx = tx(x), ny = ty(y);
                a = tx(x2); b = ty(y2);
                x = nx; y = ny;
                break;
            }
            case DrawType::Triangle: {
                const float x2 = a, y2 = b, x3 = rot, y3 = arc;
                const float nx = tx(x), ny = ty(y);
                a = tx(x2); b = ty(y2);
                rot = tx(x3); arc = ty(y3);
                x = nx; y = ny;
                break;
            }
            case DrawType::Arc:
            case DrawType::Ellipse:
            case DrawType::Square:
                x = tx(x); y = ty(y);
                rot += PI;
                break;
            default:                       // Circle / Ring / Glow
                x = tx(x); y = ty(y);
                break;
            }
        }

        DrawCmd cmd;
        cmd.type = static_cast<float>(t);
        cmd.x = x; cmd.y = y;
        cmd.a = a; cmd.b = b;
        cmd.rot = rot; cmd.arc = arc;
        cmd.r = c.r; cmd.g = c.g; cmd.bl = c.b; cmd.alpha = c.a;
        cmd.extra = extra;
        cmds_.push_back(cmd);
    }

    bool  flip_ = false;
    bool  local_ = false;
    float vw_ = 0.0f, vh_ = 0.0f;
    float lax_ = 0.0f, lay_ = 0.0f;
    std::vector<DrawCmd>   cmds_;
    std::vector<FloatText> texts_;
};

} // namespace vr
