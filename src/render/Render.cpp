// =============================================================================
//  Render.cpp  ——  把 World 的状态翻译成绘制指令
//
//  所有坐标都是"世界坐标"，前端只做一次统一的平移 + 缩放，
//  因此同一套绘制代码在网页端和 Windows 原生端表现完全一致。
// =============================================================================
#include "../game/World.h"
#include "../core/Random.h"
#include <algorithm>
#include <cmath>

namespace vr {

namespace {
constexpr float PI = 3.14159265f;

// 英雄体型相关的统一比例
float heroBody(const Hero& h) {
    // 体型按职业族统一：坦克更壮、刺客更瘦，同族里保留个别特例
    if (h.role == Role::Cannon) return h.radius * 1.07f;   // 炮手身上挂着炮管
    switch (roleClassOf(h.role)) {
    case RoleClass::Tank:     return h.radius * 1.12f;
    case RoleClass::Assassin: return h.radius * 0.88f;
    case RoleClass::Warrior:  return h.radius * 1.05f;
    case RoleClass::Support:  return h.radius * 1.02f;
    case RoleClass::Marksman: return h.radius * 1.01f;
    default:                  return h.radius;
    }
}

// 血条尺寸
struct BarSpec { float w, h, dy; };
BarSpec barSpecOf(const Unit& u) {
    switch (u.kind) {
        case UnitKind::Hero:  return { 70.0f, 9.5f, 46.0f };
        case UnitKind::Minion:return { 26.0f, 4.5f, 22.0f };
        case UnitKind::Tower: return { 88.0f, 10.0f, 122.0f };
        default:              return { 124.0f, 11.0f, 104.0f };
    }
}
} // namespace

// -----------------------------------------------------------------------------
//  总入口
// -----------------------------------------------------------------------------
// -----------------------------------------------------------------------------
//  塔后血包（独立一层，画在所有单位之上，避免被路面 / 威胁圈盖住）
// -----------------------------------------------------------------------------
void World::drawHealPacks() {
    const float viewTop = camY_ - 80.0f;
    const float viewBot = camY_ + viewH_ + 80.0f;
    const float t = gameTime_;
    const float V = vySign();     // 镜像视角下底座 / 影子仍要落在"屏幕下方"

    for (const HealPack& hp : healPacks_) {
        if (hp.pos.y < viewTop - 60.0f || hp.pos.y > viewBot + 60.0f) continue;
        draw_.setLocalAnchor(hp.pos.x, hp.pos.y);   // 绿盘白十字保持正立
        const Structure* tw = towerOfLane(hp.team, hp.lane);
        const bool towerUp = (tw != nullptr && tw->isAlive());
        const bool ready = towerUp && hp.cd <= 0.0f;
        // 自家血包绿色，敌方血包橙红色 —— 现在能抢对面的补给，颜色必须一眼分清
        const bool mine = (hp.team == viewTeam());
        const float pulse = 0.5f + 0.5f * std::sin(t * 3.4f + hp.pos.y * 0.01f);

        // 轻微上下浮动，让它看起来"能捡"
        const float bob = std::sin(t * 2.2f + hp.pos.y * 0.02f) * 2.2f;
        const float bx = hp.pos.x;
        const float by = hp.pos.y + bob;

        draw_.shadow(hp.pos.x, hp.pos.y + V * 15.0f, 20.0f, 8.5f, 0.34f);
        // 底座
        draw_.circle(hp.pos.x, hp.pos.y + V * 4.0f, 21.0f, Color(0.055f, 0.085f, 0.080f, 0.95f));
        draw_.ring(hp.pos.x, hp.pos.y + V * 4.0f, 21.0f,
                   ready ? pal::NATURE.withAlpha(0.85f) : Color(0.30f, 0.36f, 0.40f, 0.6f), 3.0f);
        if (ready) {
            draw_.glow(bx, by, 48.0f + pulse * 12.0f,
                       (mine ? pal::NATURE : pal::GOLD).withAlpha(0.20f + pulse * 0.14f));
        }

        // 主体：圆盘 + 白色粗十字。手机上这个尺寸只认得出"大十字"，
        // 所以不做瓶身细节，宁可符号化一点也要一眼看清。
        const Color disc = ready ? (mine ? Color(0.16f, 0.66f, 0.42f, 0.99f)
                                         : Color(0.78f, 0.34f, 0.16f, 0.99f))
                                 : Color(0.28f, 0.32f, 0.34f, 0.92f);
        const Color rim = ready ? (mine ? Color(0.74f, 1.0f, 0.88f, 0.9f)
                                        : Color(1.0f, 0.82f, 0.52f, 0.92f))
                                : Color(0.46f, 0.50f, 0.52f, 0.7f);
        draw_.circle(bx, by, 15.0f, disc);
        draw_.ring(bx, by, 15.0f, rim, 2.2f);

        const Color cross = ready ? (mine ? Color(1.0f, 1.0f, 1.0f, 0.98f)
                                          : Color(1.0f, 0.96f, 0.82f, 0.98f))
                                  : Color(0.62f, 0.66f, 0.68f, 0.75f);
        draw_.rect(bx - 2.6f, by - 9.5f, 5.2f, 19.0f, cross);
        draw_.rect(bx - 9.5f, by - 2.6f, 19.0f, 5.2f, cross);
        draw_.clearLocalAnchor();
    }
    draw_.clearLocalAnchor();
}

void World::buildDraw() {
    draw_.clear();
    // 红方（联机加入方）把整张图转 180° 再交给前端：地面、单位、弹道、
    // 飘字统一走同一个刚性变换，前后端都不用感知"谁在上方"。
    // ui_ 是屏幕空间图层，不能翻转（小地图自己按 viewFlipped 镜像）。
    draw_.setViewFlip(viewFlipped(), world_cfg::WORLD_W, world_cfg::WORLD_H);
    // 视野判断只算一次，主画面 / 血条 / 小地图共用（客机手机上省三遍 O(N²)）
    rebuildVisibility();
    drawGround();
    drawZones();
    drawTowerThreat();
    drawAttackRange();
    drawSkillPreview();
    // 粒子和弹道画在单位之下：单位轮廓永远清晰，伤害反馈交给血条与飘字
    drawParticles();
    drawUnitsSorted();
    drawProjectiles();
    drawHealthBars();

    drawHealPacks();

    for (const auto& t : texts_) draw_.rawText(t);
}

// -----------------------------------------------------------------------------
//  地面：草地、兵线、河道、草丛
// -----------------------------------------------------------------------------
namespace {

// 野区装饰物的位置只算一次，之后每帧按可视范围裁剪绘制
struct Deco { float x, y, s, rot; int kind; };

const std::vector<Deco>& decorations() {
    static std::vector<Deco> v;
    if (v.empty()) {
        v.reserve(300);
        Rng r(0x5EED2026u);
        for (int i = 0; i < 300; ++i) {
            float x = r.range(70.0f, world_cfg::WORLD_W - 70.0f);
            // 中路带上不放装饰（两边的边路交给绘制顺序：路面会盖住装饰）
            const float midL = world_cfg::LANE_CENTER_X - world_cfg::LANE_HALF_W - 30.0f;
            const float midR = world_cfg::LANE_CENTER_X + world_cfg::LANE_HALF_W + 30.0f;
            if (x > midL && x < midR) {
                x = (x < world_cfg::LANE_CENTER_X) ? r.range(70.0f, midL)
                                                   : r.range(midR, world_cfg::WORLD_W - 70.0f);
            }
            Deco d;
            d.x = x;
            d.y = r.range(70.0f, world_cfg::WORLD_H - 70.0f);
            d.s = r.range(0.65f, 1.45f);
            d.rot = r.range(0.0f, 6.2831f);
            d.kind = r.rangeInt(0, 4);
            v.push_back(d);
        }
    }
    return v;
}

} // namespace

void World::drawGround() {
    const float W = world_cfg::WORLD_W;
    const float H = world_cfg::WORLD_H;
    const float t = gameTime_;

    // 可视纵向范围，用来裁掉屏幕外的装饰，省下大量绘制指令
    const float viewTop = camY_ - 140.0f;
    const float viewBot = camY_ + viewH_ + 140.0f;

    // ---------------- 底色与明暗层次 ----------------
    // 红方镜头会略微越过地图上边界（红方基地离边界只有 130），
    // 草地多铺一屏，镜头越界时也不会露出黑底。
    const float pad = viewH_ + 240.0f;
    draw_.rect(0.0f, -pad, W, H + 2.0f * pad, pal::GRASS);

    // 大块苔藓：让野区不是一片纯色
    for (int i = 0; i < 26; ++i) {
        const float gx = static_cast<float>((i * 137) % static_cast<int>(W));
        const float gy = static_cast<float>((i * 431) % static_cast<int>(H));
        if (gy < viewTop || gy > viewBot) continue;
        const float rr = 90.0f + static_cast<float>((i * 53) % 120);
        draw_.ellipse(gx, gy, rr, rr * 0.62f,
                      Color(0.075f, 0.135f, 0.115f, 0.55f));
    }

    // 两侧幽暗，把视觉重心压在中间兵线上
    draw_.rect(0.0f, -pad, 120.0f, H + 2.0f * pad, Color(0.025f, 0.05f, 0.07f, 0.55f));
    draw_.rect(W - 120.0f, -pad, 120.0f, H + 2.0f * pad, Color(0.025f, 0.05f, 0.07f, 0.55f));

    // ---------------- 野区装饰 ----------------
    // 位置由 DrawList 统一做 180° 镜像；但"树冠在上、影子在下"这类固定垂直
    // 偏移要乘 vySign()，否则红方镜像视角里树会根朝上、发光菌会倒着长。
    // 对称的矩形 / 圆形不需要补偿（旋转后还是同一个形状）。
    const float V = vySign();
    for (const Deco& d : decorations()) {
        if (d.y < viewTop || d.y > viewBot) continue;
        // 装饰物只搬到镜像位置、自身保持正立（不然树会根朝上）
        draw_.setLocalAnchor(d.x, d.y);
        switch (d.kind) {
        case 0: {   // 岩石
            draw_.shadow(d.x, d.y + V * 6.0f * d.s, 15.0f * d.s, 6.0f * d.s, 0.35f);
            draw_.roundRect(d.x - 13.0f * d.s, d.y - 9.0f * d.s, 26.0f * d.s, 18.0f * d.s,
                            6.0f * d.s, Color(0.16f, 0.19f, 0.23f), d.rot * 0.15f);
            draw_.roundRect(d.x - 9.0f * d.s, d.y + V * (-11.0f * d.s), 16.0f * d.s, 9.0f * d.s,
                            4.0f * d.s, Color(0.22f, 0.26f, 0.31f), d.rot * 0.15f);
            break;
        }
        case 1: {   // 发光菌
            draw_.glow(d.x, d.y, 26.0f * d.s, Color(0.35f, 0.85f, 0.80f, 0.18f));
            draw_.line(d.x, d.y, d.x, d.y + V * (-12.0f * d.s),
                       Color(0.30f, 0.45f, 0.40f, 0.9f), 2.2f * d.s);
            draw_.ellipse(d.x, d.y + V * (-13.0f * d.s), 7.0f * d.s, 4.6f * d.s,
                          Color(0.45f, 0.95f, 0.88f, 0.95f));
            draw_.circle(d.x, d.y + V * (-14.0f * d.s), 1.6f * d.s, Color(1.0f, 1.0f, 0.95f, 0.9f));
            break;
        }
        case 2: {   // 蕨草
            for (int k = 0; k < 3; ++k) {
                const float a = -1.9f + static_cast<float>(k) * 0.55f + std::sin(t * 0.9f + d.rot) * 0.06f;
                draw_.line(d.x, d.y, d.x + std::cos(a) * 16.0f * d.s,
                           d.y + V * std::sin(a) * 16.0f * d.s,
                           Color(0.11f, 0.28f, 0.19f, 0.85f), 2.0f * d.s);
            }
            break;
        }
        case 3: {   // 枯树
            draw_.line(d.x, d.y, d.x, d.y + V * (-34.0f * d.s),
                       Color(0.14f, 0.16f, 0.18f, 0.95f), 4.0f * d.s);
            draw_.line(d.x, d.y + V * (-22.0f * d.s), d.x - 12.0f * d.s, d.y + V * (-34.0f * d.s),
                       Color(0.14f, 0.16f, 0.18f, 0.95f), 2.6f * d.s);
            draw_.line(d.x, d.y + V * (-26.0f * d.s), d.x + 13.0f * d.s, d.y + V * (-40.0f * d.s),
                       Color(0.14f, 0.16f, 0.18f, 0.95f), 2.4f * d.s);
            break;
        }
        default: {  // 符文石
            draw_.roundRect(d.x - 8.0f * d.s, d.y - 16.0f * d.s, 16.0f * d.s, 22.0f * d.s,
                            4.0f * d.s, Color(0.19f, 0.23f, 0.30f));
            const float pulse = 0.45f + 0.35f * std::sin(t * 1.6f + d.rot);
            draw_.ring(d.x, d.y + V * (-6.0f * d.s), 5.0f * d.s,
                       Color(0.38f, 0.72f, 0.95f, 0.55f * pulse), 1.6f);
            break;
        }
        }
        draw_.clearLocalAnchor();
    }

    // ---------------- 河道 ----------------
    const float riverY0 = map_cfg::RIVER_Y0;
    const float riverH = map_cfg::RIVER_Y1 - map_cfg::RIVER_Y0;
    draw_.rect(0.0f, riverY0, W, riverH, Color(0.05f, 0.14f, 0.21f, 0.92f));
    draw_.rect(0.0f, riverY0, W, 3.0f, Color(0.13f, 0.32f, 0.42f, 0.6f));
    draw_.rect(0.0f, riverY0 + riverH - 3.0f, W, 3.0f, Color(0.13f, 0.32f, 0.42f, 0.6f));
    // 流动的波纹
    for (int i = 0; i < 7; ++i) {
        const float yy = riverY0 + 14.0f + static_cast<float>(i) * (riverH - 28.0f) / 6.0f;
        const float phase = t * 26.0f + static_cast<float>(i) * 47.0f;
        for (int k = 0; k < 6; ++k) {
            const float sx = std::fmod(phase + static_cast<float>(k) * 190.0f, W + 190.0f) - 190.0f;
            draw_.line(sx, yy, sx + 74.0f, yy,
                       Color(0.35f, 0.62f, 0.78f, 0.16f + 0.10f * std::sin(t * 2.0f + static_cast<float>(i))),
                       2.0f);
        }
    }
    // 水面反光
    draw_.rect(0.0f, riverY0 + 6.0f, W, 2.0f, Color(0.45f, 0.75f, 0.90f, 0.10f));

    // ---------------- 兵线铺装（多路 + 弯道） ----------------
    // 边路是弯的，整条竖直矩形铺不出来，所以按纵向切段，每段 x 跟着 laneCurveX 走。
    // 段长 26，弯道斜率最大 0.08，段间横向台阶不到 2px，看不出锯齿。
    for (int lane = 0; lane < laneCount_; ++lane) {
        const float halfW = world_cfg::LANE_HALF_W;
        const float laneW = halfW * 2.0f;
        const float colW  = laneW / 3.0f;
        const float SEG   = 26.0f;

        const int segFirst = std::max(0, static_cast<int>((viewTop - 120.0f) / SEG));
        const int segLast  = static_cast<int>((viewBot + 120.0f) / SEG) + 1;

        for (int si = segFirst; si < segLast; ++si) {
            const float sy = static_cast<float>(si) * SEG;
            const float cy = sy + SEG * 0.5f;
            const float cx = laneCurveX(lane, cy);
            const float laneX = cx - halfW;

            // 路肩底色 + 两侧压边合成两条矩形：以前 4 条，5v5 每帧白白多出
            // 几百条绘制指令（手机端 canvas 填充是最贵的一步）。
            draw_.rect(laneX - 13.0f, sy, laneW + 26.0f, SEG + 1.0f,
                       Color(0.10f, 0.125f, 0.16f, 1.0f));
            // 路面
            draw_.rect(laneX, sy, laneW, SEG + 1.0f, pal::LANE);

            // 石板：三段一块（约 54 高，接近旧版 52 的比例）。
            // 每块按该处的路面斜率轻微旋转——纹理跟着路走，弯道才看得出来。
            if (si % 3 == 0) {
                const float dyStep = 4.0f;
                const float slope = (laneCurveX(lane, cy + dyStep) - laneCurveX(lane, cy - dyStep))
                                  / (2.0f * dyStep);
                const float stoneRot = std::atan(slope);
                const float stoneH = SEG * 3.0f - 9.0f;
                for (int col = 0; col < 3; ++col) {
                    const float bx = laneX + static_cast<float>(col) * colW + 3.5f;
                    const float bw = colW - 7.0f;
                    const unsigned int hsh = static_cast<unsigned int>(col * 977 + si * 31 + lane * 71);
                    const float v = 0.012f * static_cast<float>((hsh >> 3) % 7);
                    draw_.roundRect(bx, sy + 1.0f, bw, stoneH, 2.5f,
                                    Color(0.196f + v, 0.234f + v, 0.281f + v, 1.0f), stoneRot);
                    draw_.roundRect(bx + 2.0f, sy + 3.0f, bw - 4.0f, 7.0f, 2.0f,
                                    Color(1.0f, 1.0f, 1.0f, 0.026f), stoneRot);
                }
            }

            // 路缘石：每 3 段一块（约 78 一格，和旧版 74 接近）
            if (si % 3 == 0) {
                const float curH = SEG * 3.0f - 18.0f;
                draw_.rect(laneX - 11.0f, sy, 8.0f, curH, Color(0.26f, 0.31f, 0.37f, 0.95f));
                draw_.rect(laneX + laneW + 3.0f, sy, 8.0f, curH, Color(0.26f, 0.31f, 0.37f, 0.95f));
            }

            // 路肩杂草：跟着弯道走，路面一弯草也跟着弯
            if ((si & 1) == 0) {
                const int seed = si * 17 + lane * 131;
                for (int side = 0; side < 2; ++side) {
                    const float baseX = (side == 0) ? laneX - 12.0f : laneX + laneW + 12.0f;
                    const float jitter = static_cast<float>((seed >> 3) % 9) - 4.0f;
                    const float len = 9.0f + static_cast<float>((seed >> 5) % 8);
                    const float lean = std::sin(t * 1.8f + static_cast<float>(seed) * 0.01f) * 2.5f;
                    draw_.line(baseX + jitter, cy, baseX + jitter + lean, cy - len,
                               Color(0.13f, 0.26f, 0.20f, 0.75f), 2.0f);
                    if ((seed % 5) == 0) {
                        draw_.circle(baseX + jitter * 1.5f, cy + 4.0f, 2.0f,
                                     Color(0.18f, 0.34f, 0.24f, 0.8f));
                    }
                }
            }

            // 中线虚线：每 5 段一条
            if (si % 5 == 0) {
                draw_.rect(cx - 3.0f, sy + 4.0f, 6.0f, 52.0f,
                           Color(0.40f, 0.47f, 0.55f, 0.30f));
            }
        }
    }

    // ---------------- 可穿越墙体 ----------------
    // 只有位移技能能过去：画成"石墙 + 顶部符文"，玩家一眼就知道这是障碍而不是装饰。
    for (int i = 0; i < map_cfg::WALL_COUNT; ++i) {
        if (!wallActive_[i]) continue;
        const map_cfg::WallDef& wl = map_cfg::kWalls[i];
        if (wl.y + wl.h < viewTop || wl.y > viewBot) continue;

        // 投影：让墙体从草地上"立"起来
        draw_.roundRect(wl.x - 5.0f, wl.y + 10.0f, wl.w + 10.0f, wl.h, 12.0f,
                        Color(0.01f, 0.03f, 0.02f, 0.45f));
        // 墙体主体
        draw_.roundRect(wl.x, wl.y, wl.w, wl.h, 9.0f, Color(0.23f, 0.25f, 0.30f, 1.0f));
        // 左侧受光、右侧背光
        draw_.roundRect(wl.x + 1.5f, wl.y + 2.0f, wl.w * 0.42f, wl.h - 4.0f, 6.0f,
                        Color(0.34f, 0.37f, 0.44f, 0.85f));
        draw_.roundRect(wl.x + wl.w * 0.62f, wl.y + 2.0f, wl.w * 0.34f, wl.h - 4.0f, 5.0f,
                        Color(0.14f, 0.16f, 0.20f, 0.75f));
        // 砖缝
        for (float yy = wl.y + 30.0f; yy < wl.y + wl.h - 12.0f; yy += 38.0f) {
            draw_.line(wl.x + 3.0f, yy, wl.x + wl.w - 3.0f, yy,
                       Color(0.09f, 0.11f, 0.14f, 0.8f), 1.8f);
        }
        // 顶部符文带：告诉玩家"这里是可以用位移穿过去的"
        const float pulse = 0.55f + 0.45f * std::sin(t * 1.8f + static_cast<float>(i));
        draw_.rect(wl.x + 4.0f, wl.y + 5.0f, wl.w - 8.0f, 3.0f,
                   Color(0.48f, 0.80f, 1.0f, 0.30f + 0.22f * pulse));
        for (float yy = wl.y + 48.0f; yy < wl.y + wl.h - 24.0f; yy += 96.0f) {
            draw_.ring(wl.x + wl.w * 0.5f, yy, 5.5f,
                       Color(0.48f, 0.80f, 1.0f, 0.35f + 0.25f * pulse), 1.6f);
        }
    }

    // ---------------- 草丛 ----------------
    // 单个椭圆看着像"地上的一摊深色"，改成十几个旋转的小叶团拼轮廓，
    // 再压一层顶部高光和摇摆的草叶，才读得出是"可以藏人的灌木"。
    for (int i = 0; i < map_cfg::BUSH_COUNT; ++i) {
        const map_cfg::BushDef& b = map_cfg::kBushes[i];
        if (b.y + b.ry < viewTop || b.y - b.ry > viewBot) continue;
        const float sway = std::sin(t * 1.05f + static_cast<float>(i) * 1.7f) * 2.4f;

        // 地面投影
        draw_.ellipse(b.x, b.y + b.ry * 0.34f, b.rx + 15.0f, b.ry * 0.74f,
                      Color(0.02f, 0.05f, 0.04f, 0.60f));

        // 叶团：黄金角排布，越靠外越暗，形成体积
        for (int k = 0; k < 15; ++k) {
            const float a = static_cast<float>(k) * 2.39996f + static_cast<float>(i) * 0.8f;
            const float rad = 0.30f + 0.70f * (0.5f + 0.5f * std::sin(static_cast<float>(k) * 1.93f + 1.1f));
            const float lx = b.x + std::cos(a) * b.rx * rad * 0.82f;
            const float ly = b.y + std::sin(a) * b.ry * rad * 0.74f;
            const float lw = b.rx * (0.34f + 0.16f * std::cos(static_cast<float>(k) * 2.7f));
            const float lh = lw * 0.62f;
            const float depth = clampf(rad, 0.0f, 1.0f);
            const Color leaf(0.048f + 0.052f * (1.0f - depth),
                             0.132f + 0.115f * (1.0f - depth),
                             0.094f + 0.070f * (1.0f - depth), 0.98f);
            draw_.ellipse(lx, ly, lw, lh, leaf, a);
        }

        // 顶部受光
        draw_.ellipse(b.x + sway * 0.5f, b.y - b.ry * 0.46f, b.rx * 0.62f, b.ry * 0.30f,
                      Color(0.150f, 0.360f, 0.240f, 0.55f), 0.12f);
        draw_.ellipse(b.x - b.rx * 0.26f, b.y - b.ry * 0.58f, b.rx * 0.32f, b.ry * 0.15f,
                      Color(0.280f, 0.600f, 0.400f, 0.30f), -0.2f);

        // 边缘草叶
        for (int k = 0; k < 11; ++k) {
            const float a = static_cast<float>(k) * 0.5712f + static_cast<float>(i) * 1.3f;
            const float bx = b.x + std::cos(a) * b.rx * 0.86f;
            const float by = b.y + std::sin(a) * b.ry * 0.84f;
            const float lean = std::sin(t * 1.7f + a * 1.6f) * 4.5f;
            draw_.line(bx, by, bx + lean, by - 16.0f,
                       pal::BUSH_HI.withAlpha(0.85f), 2.2f);
            draw_.circle(bx + lean, by - 16.0f, 1.7f, Color(0.34f, 0.66f, 0.44f, 0.7f));
        }
    }

    // ---------------- 高地塔 / 单水晶 / 泉水 ----------------
    for (int lane = 0; lane < laneCount_; ++lane) {
        // 外塔基座
        draw_.ring(laneCurveX(lane, world_cfg::BLUE_TOWER_Y), world_cfg::BLUE_TOWER_Y, 66.0f,
                   pal::BLUE.withAlpha(0.18f), 3.0f);
        draw_.ring(laneCurveX(lane, world_cfg::RED_TOWER_Y), world_cfg::RED_TOWER_Y, 66.0f,
                   pal::RED.withAlpha(0.18f), 3.0f);

        // 高地塔：原三座水晶的位置，基座更大一圈
        const float blueHighY = world_cfg::BLUE_BASE_Y - match_cfg::HIGH_TOWER_OFFSET;
        const float redHighY  = world_cfg::RED_BASE_Y + match_cfg::HIGH_TOWER_OFFSET;
        const float bhx = laneCurveX(lane, blueHighY);
        const float rhx = laneCurveX(lane, redHighY);
        draw_.glow(bhx, blueHighY, 120.0f, pal::BLUE.withAlpha(0.16f));
        draw_.glow(rhx, redHighY, 120.0f, pal::RED.withAlpha(0.16f));
        draw_.ring(bhx, blueHighY, 78.0f, pal::BLUE.withAlpha(0.30f), 3.5f);
        draw_.ring(bhx, blueHighY, 58.0f, pal::BLUE.withAlpha(0.16f), 2.0f);
        draw_.ring(rhx, redHighY, 78.0f, pal::RED.withAlpha(0.30f), 3.5f);
        draw_.ring(rhx, redHighY, 58.0f, pal::RED.withAlpha(0.16f), 2.0f);
    }

    // 真正的水晶（每队一个）+ 后方泉水
    for (int side = 0; side < 2; ++side) {
        const Color c = (side == 0) ? pal::BLUE : pal::RED;
        const Vec2 crystal(world_cfg::LANE_CENTER_X,
                           (side == 0) ? world_cfg::BLUE_BASE_Y : world_cfg::RED_BASE_Y);
        draw_.glow(crystal.x, crystal.y, 260.0f, c.withAlpha(0.22f));
        draw_.ring(crystal.x, crystal.y, 150.0f, c.withAlpha(0.26f), 4.0f);
        draw_.ring(crystal.x, crystal.y, 118.0f, c.withAlpha(0.14f), 2.0f);
        for (int i = 0; i < 8; ++i) {
            const float a = static_cast<float>(i) * 0.785f + t * 0.18f;
            draw_.square(crystal.x + std::cos(a) * 150.0f,
                         crystal.y + std::sin(a) * 150.0f, 4.2f, a, c.withAlpha(0.5f));
        }

        const Vec2 f = fountainPos(side);
        const Color heal(0.34f, 0.92f, 0.66f, 1.0f);   // 补给区统一用治疗绿，和队伍色区分
        draw_.glow(f.x, f.y, 230.0f, c.withAlpha(0.16f));
        draw_.glow(f.x, f.y, 130.0f, heal.withAlpha(0.14f));
        // 泉台：一圈石台 + 内圈水面
        draw_.ellipse(f.x, f.y + 6.0f, 96.0f, 34.0f, Color(0.10f, 0.15f, 0.16f, 0.55f));
        draw_.ring(f.x, f.y + 6.0f, 94.0f, c.withAlpha(0.22f), 3.0f);
        draw_.ring(f.x, f.y, world_cfg::FOUNTAIN_RADIUS * 0.72f, c.withAlpha(0.20f), 2.5f);
        draw_.circle(f.x, f.y, 52.0f, heal.withAlpha(0.10f));
        // 泉眼：三圈缓慢旋转的水纹
        for (int i = 0; i < 3; ++i) {
            const float rr = 26.0f + i * 16.0f;
            const float a0 = t * (0.5f + i * 0.2f);
            draw_.ring(f.x, f.y, rr, heal.withAlpha(0.26f - i * 0.06f), 2.0f);
            draw_.square(f.x + std::cos(a0) * rr, f.y + std::sin(a0) * rr,
                         3.0f, a0, c.withAlpha(0.55f));
        }
        // 往上冒的补给气泡：告诉玩家"站进来就在回血"
        for (int i = 0; i < 7; ++i) {
            const float ph = std::fmod(t * 0.42f + static_cast<float>(i) * 0.143f, 1.0f);
            const float bx = f.x + std::sin(t * 1.3f + static_cast<float>(i) * 2.1f) * (24.0f + i * 3.0f);
            const float by = f.y + 18.0f - ph * 96.0f;
            draw_.circle(bx, by, 2.2f + ph * 1.6f, heal.withAlpha((1.0f - ph) * 0.55f));
        }
    }

}

// -----------------------------------------------------------------------------
//  地面特效：陨石预警、箭雨、剑刃风暴
// -----------------------------------------------------------------------------
void World::drawZones() {
    for (const auto& z : zones_) {
        const float elapsed = z.total - z.life;
        const bool warning = (elapsed < z.delay);
        const float pulse = 0.5f + 0.5f * std::sin(gameTime_ * 9.0f);

        if (warning) {
            // 预警圈：越接近落地越危险
            const float k = clampf(elapsed / std::max(z.delay, 0.01f), 0.0f, 1.0f);
            draw_.circle(z.pos.x, z.pos.y, z.radius, z.color.withAlpha(0.10f + 0.16f * k));
            draw_.ring(z.pos.x, z.pos.y, z.radius, z.color.withAlpha(0.55f + 0.4f * pulse), 3.5f);
            draw_.ring(z.pos.x, z.pos.y, z.radius * (0.35f + 0.55f * (1.0f - k)),
                       z.color.withAlpha(0.35f), 2.0f);
            continue;
        }

        if (z.kind == 3) {
            // 战歌：一圈向外扩散的金色光环
            const float k = clampf(z.life / std::max(z.total, 0.01f), 0.0f, 1.0f);
            const float rr = z.radius * (0.55f + 0.45f * (1.0f - k));
            draw_.circle(z.pos.x, z.pos.y, rr, z.color.withAlpha(0.10f * k));
            draw_.ring(z.pos.x, z.pos.y, rr, z.color.withAlpha(0.55f * k), 3.0f);
            draw_.ring(z.pos.x, z.pos.y, z.radius * 0.86f,
                       Color(1.0f, 0.92f, 0.66f, 0.30f * k), 1.6f);
            continue;
        }

        if (z.kind == 2) {
            // 剑刃风暴：旋转的双月牙
            draw_.circle(z.pos.x, z.pos.y, z.radius,
                         z.color.withAlpha(0.10f + 0.10f * z.flash));
            draw_.ring(z.pos.x, z.pos.y, z.radius, z.color.withAlpha(0.55f), 3.0f);
            for (int i = 0; i < 2; ++i) {
                const float a0 = z.spin * 3.4f + static_cast<float>(i) * PI;
                draw_.arc(z.pos.x, z.pos.y, z.radius * 0.82f, a0, 1.5f,
                          pal::BLADE.withAlpha(0.85f), 9.0f);
                draw_.arc(z.pos.x, z.pos.y, z.radius * 0.55f, a0 + 0.5f, 1.1f,
                          pal::WHITE.withAlpha(0.45f), 5.0f);
            }
            continue;
        }

        // 持续伤害区（箭雨）
        draw_.circle(z.pos.x, z.pos.y, z.radius,
                     z.color.withAlpha(0.10f + 0.14f * z.flash));
        draw_.ring(z.pos.x, z.pos.y, z.radius, z.color.withAlpha(0.45f), 3.0f);
        const float fade = clampf(z.life / 0.4f, 0.0f, 1.0f);
        for (int i = 0; i < 7; ++i) {
            const float a = z.spin * 1.2f + static_cast<float>(i) * 0.9f;
            const float r = z.radius * (0.25f + 0.7f * (static_cast<float>(i % 3) / 2.0f));
            const float lx = z.pos.x + std::cos(a) * r;
            const float ly = z.pos.y + std::sin(a) * r;
            draw_.line(lx, ly, lx + std::cos(a) * 4.0f, ly + 26.0f,
                       z.color.withAlpha(0.6f * fade), 2.5f);
        }
    }
}

// -----------------------------------------------------------------------------
//  普攻范围指示：按下普攻时在脚下亮一圈，0.9 秒淡出
//  只画给"当前操作的英雄"，和技能预览分开：一个是按键瞬间的反馈，一个是拖拽瞄准
// -----------------------------------------------------------------------------
void World::drawAttackRange() {
    if (atkRangeFlash_ <= 0.0f) return;
    if (player_ == nullptr || !player_->isAlive()) return;

    const float k = clampf(atkRangeFlash_ / 0.9f, 0.0f, 1.0f);
    const float r = player_->attackRange;
    const Vec2 c = player_->pos;

    // 淡色底 + 一圈虚线：比防御塔的威胁圈弱一档，不抢视线
    draw_.circle(c.x, c.y, r, Color(0.60f, 0.86f, 1.0f, 0.045f * k));
    draw_.ring(c.x, c.y, r, Color(0.68f, 0.90f, 1.0f, 0.16f * k), 1.4f);
    const int seg = 28;
    for (int i = 0; i < seg; i += 2) {
        const float a0 = static_cast<float>(i) * (6.28318f / static_cast<float>(seg))
                       + gameTime_ * 0.35f;
        draw_.arc(c.x, c.y, r, a0, (6.28318f / static_cast<float>(seg)) * 0.74f,
                  Color(0.84f, 0.96f, 1.0f, 0.72f * k), 2.6f);
    }
    // 内圈 = 身位，外圈 = 射程，读起来才知道"贴到多近才打得到"
    draw_.ring(c.x, c.y, player_->radius + 2.0f,
               Color(0.82f, 0.95f, 1.0f, 0.28f * k), 1.2f);
}

// -----------------------------------------------------------------------------
//  防御塔威胁圈：靠近敌方塔时显示它的攻击范围
//  新手最常见的死法就是无意识走进塔射程，这个提示能显著降低挫败感
// -----------------------------------------------------------------------------
void World::drawTowerThreat() {
    if (player_ == nullptr || !player_->isAlive()) return;

    // 找最近的敌方塔（多路），只在靠近时显示威胁圈
    Structure* tower = nullptr;
    float bestD = 1e9f;
    for (Structure* rt : redTowers_) {
        if (rt == nullptr || !rt->isAlive()) continue;
        const float dd = distance(player_->pos, rt->pos);
        if (dd < bestD) { bestD = dd; tower = rt; }
    }
    if (tower == nullptr) return;

    const float d = bestD;
    const float showRange = unit_cfg::TOWER_RANGE * 1.35f;
    if (d > showRange) return;

    // 越靠近越亮，靠近边缘时几乎不可见，避免平时干扰画面
    const float k = clampf(1.0f - (d - unit_cfg::TOWER_RANGE) / (showRange - unit_cfg::TOWER_RANGE),
                           0.0f, 1.0f);
    const float pulse = 0.75f + 0.25f * std::sin(gameTime_ * 6.0f);
    draw_.circle(tower->pos.x, tower->pos.y, unit_cfg::TOWER_RANGE,
                 pal::RED.withAlpha(0.05f + 0.05f * k));
    draw_.ring(tower->pos.x, tower->pos.y, unit_cfg::TOWER_RANGE,
               pal::RED.withAlpha((0.14f + 0.22f * k) * pulse), 2.5f);
}

// -----------------------------------------------------------------------------
//  技能瞄准预览
//  按住技能键拖动时，把射程、方向、落点一次性画出来，
//  让"这一下会打到哪"在松手之前就看得见。
// -----------------------------------------------------------------------------
void World::drawSkillPreview() {
    if (aimSkill_ < 0 || player_ == nullptr || !player_->isAlive()) return;

    const SkillDef& s = skillDef(playerRole_, aimSkill_);
    if (player_->level < s.unlockLevel) return;
    if (player_->skillCd[aimSkill_] > 0.0f) return;

    const Hero& h = *player_;
    const bool boosted = h.resonance >= resonance_cfg::MAX - 0.01f;
    const float radMul = boosted ? (1.0f + resonance_cfg::BOOST_RADIUS) : 1.0f;
    const float radius = s.radius * radMul;
    const Color c = boosted ? pal::GOLD : pal::WHITE;
    const Vec2 dir = aimDir_;
    const float pulse = 0.55f + 0.45f * std::sin(gameTime_ * 11.0f);

    // 射程环 + 方向箭头
    if (s.range > 1.0f) {
        draw_.ring(h.pos.x, h.pos.y, s.range, c.withAlpha(0.16f), 2.0f);
        const float arrowLen = std::min(s.range, 180.0f);
        const Vec2 tip = h.pos + dir * arrowLen;
        draw_.line(h.pos.x, h.pos.y, tip.x, tip.y, c.withAlpha(0.55f), 3.5f);
        const Vec2 side = dir.perp() * 10.0f;
        draw_.triangle(tip, tip - dir * 22.0f + side, tip - dir * 22.0f - side,
                       c.withAlpha(0.9f));
    }

    switch (s.kind) {
    case SkillKind::SlashDash: {
        const Vec2 to(clampf(h.pos.x + dir.x * s.range, h.radius, world_cfg::WORLD_W - h.radius),
                      clampf(h.pos.y + dir.y * s.range, h.radius, world_cfg::WORLD_H - h.radius));
        draw_.line(h.pos.x, h.pos.y, to.x, to.y, c.withAlpha(0.22f), radius * 1.5f);
        draw_.circle(to.x, to.y, radius, c.withAlpha(0.12f));
        draw_.ring(to.x, to.y, radius, c.withAlpha(0.6f * pulse), 3.0f);
        break;
    }
    case SkillKind::Bolt:
    case SkillKind::PierceShot: {
        const Vec2 to = h.pos + dir * s.range;
        draw_.line(h.pos.x, h.pos.y, to.x, to.y, c.withAlpha(0.20f), radius * 1.8f);
        draw_.ring(to.x, to.y, radius * 1.6f, c.withAlpha(0.35f), 2.0f);
        break;
    }
    case SkillKind::Blink: {
        const Vec2 to(clampf(h.pos.x + dir.x * s.range, h.radius, world_cfg::WORLD_W - h.radius),
                      clampf(h.pos.y + dir.y * s.range, h.radius, world_cfg::WORLD_H - h.radius));
        draw_.ring(to.x, to.y, h.radius + 10.0f, c.withAlpha(0.65f * pulse), 3.0f);
        draw_.circle(to.x, to.y, h.radius + 6.0f, c.withAlpha(0.10f));
        break;
    }
    case SkillKind::Meteor:
    case SkillKind::ArrowRain: {
        const Vec2 tp = pickSkillPoint(h, s.range, dir);
        draw_.circle(tp.x, tp.y, radius, c.withAlpha(0.13f));
        draw_.ring(tp.x, tp.y, radius, c.withAlpha(0.7f), 3.0f);
        draw_.ring(tp.x, tp.y, radius * 0.45f, c.withAlpha(0.4f * pulse), 2.0f);
        // 从英雄到落点的引导线
        draw_.line(h.pos.x, h.pos.y, tp.x, tp.y, c.withAlpha(0.18f), 2.0f);
        break;
    }
    case SkillKind::Whirlwind: {
        draw_.circle(h.pos.x, h.pos.y, radius, c.withAlpha(0.12f));
        draw_.ring(h.pos.x, h.pos.y, radius, c.withAlpha(0.65f * pulse), 3.5f);
        break;
    }
    case SkillKind::Guard:
    case SkillKind::Frenzy: {
        draw_.ring(h.pos.x, h.pos.y, h.radius + 16.0f, c.withAlpha(0.5f * pulse), 3.0f);
        draw_.glow(h.pos.x, h.pos.y, h.radius * 2.6f, c.withAlpha(0.10f));
        break;
    }
    case SkillKind::Execute: {
        // 处决：朝目标方向的近身判定圈（不补这一段，夜刃的奥义就没有落点提示）
        const Vec2 to = h.pos + dir * std::min(s.range, 90.0f);
        draw_.circle(to.x, to.y, radius, c.withAlpha(0.14f));
        draw_.ring(to.x, to.y, radius, c.withAlpha(0.65f * pulse), 3.0f);
        break;
    }
    case SkillKind::Heal: {
        // 治疗：以自己为中心的范围圈，绿色更直观
        const Color hc = boosted ? pal::GOLD : pal::NATURE;
        draw_.circle(h.pos.x, h.pos.y, radius, hc.withAlpha(0.12f));
        draw_.ring(h.pos.x, h.pos.y, radius, hc.withAlpha(0.62f * pulse), 3.5f);
        break;
    }
    case SkillKind::ChainBolt: {
        // 霜链：落点 + 连锁弹跳范围（150），让"能连到几个人"有预期
        const Vec2 to = h.pos + dir * s.range;
        draw_.line(h.pos.x, h.pos.y, to.x, to.y, c.withAlpha(0.18f), 2.0f);
        draw_.ring(to.x, to.y, radius, c.withAlpha(0.60f), 3.0f);
        draw_.ring(to.x, to.y, 150.0f, c.withAlpha(0.20f * pulse), 1.6f);
        break;
    }
    case SkillKind::ShieldBash: {
        // 盾击：身周眩晕圈
        draw_.circle(h.pos.x, h.pos.y, radius, c.withAlpha(0.13f));
        draw_.ring(h.pos.x, h.pos.y, radius, c.withAlpha(0.70f * pulse), 3.5f);
        break;
    }
    case SkillKind::Stealth: {
        // 潜行：脚下虚影圈，暗示"会隐身"
        const Color sc = boosted ? pal::GOLD : Color(0.66f, 0.58f, 0.98f, 1.0f);
        draw_.circle(h.pos.x, h.pos.y, h.radius + 20.0f, sc.withAlpha(0.12f));
        draw_.ring(h.pos.x, h.pos.y, h.radius + 20.0f, sc.withAlpha(0.60f * pulse), 3.0f);
        draw_.ring(h.pos.x, h.pos.y, h.radius + 34.0f, sc.withAlpha(0.22f * pulse), 1.6f);
        break;
    }
    case SkillKind::Warcry: {
        // 战歌：以自己为中心的鼓舞圈
        const Color wc = boosted ? pal::GOLD : Color(1.0f, 0.86f, 0.50f, 1.0f);
        draw_.circle(h.pos.x, h.pos.y, radius, wc.withAlpha(0.10f));
        draw_.ring(h.pos.x, h.pos.y, radius, wc.withAlpha(0.60f * pulse), 3.2f);
        break;
    }
    }
}

// -----------------------------------------------------------------------------
//  单位（按 y 排序，制造前后遮挡关系）
// -----------------------------------------------------------------------------
void World::drawUnitsSorted() {
    // 复用成员缓冲：每帧 new/delete 一个 vector 在手机上会引起分配抖动
    std::vector<const Unit*>& list = drawSort_;
    list.clear();
    for (size_t i = 0; i < units_.size(); ++i) {
        const Unit* u = units_[i].get();
        if (u == nullptr) continue;
        if (!u->isAlive() && !u->isDying()) continue;
        // 视野外的敌方单位（含野怪）直接不上屏，迷雾才真的有效
        if (!visibleAt(i)) continue;
        // 纵向裁剪：竖屏只看得到约 1/4 地图，屏幕外的单位没必要再构造路径。
        // 红蓝两方镜像后可视世界 y 都是 [camY_, camY_ + viewH_]，判断通用。
        if (u->pos.y < camY_ - 200.0f || u->pos.y > camY_ + viewH_ + 200.0f) continue;
        list.push_back(u);
    }
    // 镜像后"屏幕上方"对应世界 y 更大，前后遮挡顺序也要跟着反过来
    const bool flip = viewFlipped();
    std::sort(list.begin(), list.end(), [flip](const Unit* a, const Unit* b) {
        return flip ? (a->pos.y > b->pos.y) : (a->pos.y < b->pos.y);
    });
    for (const Unit* u : list) {
        // 每个单位以自己为锚点：位置镜像、造型不旋转（塔 / 血条 / 影子都正立）
        draw_.setLocalAnchor(u->pos.x, u->pos.y);
        drawUnit(*u);
    }
    draw_.clearLocalAnchor();
}

void World::drawUnit(const Unit& u) {
    switch (u.kind) {
        case UnitKind::Hero:   drawHero(static_cast<const Hero&>(u)); break;
        case UnitKind::Minion: drawMinion(static_cast<const Minion&>(u)); break;
        default:               drawStructure(static_cast<const Structure&>(u)); break;
    }
}

void World::drawRoleEmblem(const Hero& h, float cx, float cy, float r) {
    const float t = gameTime_;
    const Vec2 c(cx, cy);
    const Vec2 dir = h.face;
    const Vec2 side = dir.perp();
    const Color main = teamColor(h.team);

    switch (h.role) {
    // ---- 剑影：一柄竖着的长剑 ----
    case Role::Blade: {
        const Vec2 tip = c + dir * (r * 0.95f);
        const Vec2 hilt = c - dir * (r * 0.35f);
        draw_.line(hilt.x, hilt.y, tip.x, tip.y, pal::WHITE.withAlpha(0.92f), 3.4f);
        draw_.line(c.x - side.x * (r * 0.34f), c.y - side.y * (r * 0.34f),
                   c.x + side.x * (r * 0.34f), c.y + side.y * (r * 0.34f),
                   pal::BLADE.withAlpha(0.9f), 2.6f);
        break;
    }
    // ---- 铁卫：正面一面方盾 ----
    case Role::Guard: {
        const float w = r * 0.62f, hh = r * 0.74f;
        draw_.roundRect(cx - w, cy - hh, w * 2.0f, hh * 2.0f, r * 0.18f,
                        Color(0.72f, 0.76f, 0.82f, 0.92f));
        draw_.roundRect(cx - w * 0.62f, cy - hh * 0.62f, w * 1.24f, hh * 1.24f, r * 0.12f,
                        main.withAlpha(0.85f));
        draw_.line(cx, cy - hh * 0.8f, cx, cy + hh * 0.8f, pal::WHITE.withAlpha(0.55f), 2.0f);
        break;
    }
    // ---- 夜刃：交叉双刃 ----
    case Role::Assassin: {
        for (int k = -1; k <= 1; k += 2) {
            const Vec2 d = (dir + side * (0.75f * static_cast<float>(k))).normalized();
            draw_.line(c.x - d.x * (r * 0.55f), c.y - d.y * (r * 0.55f),
                       c.x + d.x * (r * 0.98f), c.y + d.y * (r * 0.98f),
                       pal::WHITE.withAlpha(0.88f), 2.8f);
        }
        draw_.circle(cx, cy, r * 0.16f, pal::RED.withAlpha(0.9f));
        break;
    }
    // ---- 灵珑：三颗环绕的法球 ----
    case Role::Mage: {
        for (int i = 0; i < 3; ++i) {
            const float a = t * 2.1f + static_cast<float>(i) * 2.094f;
            draw_.circle(cx + std::cos(a) * r * 0.78f, cy + std::sin(a) * r * 0.78f,
                         r * 0.20f, pal::FROST);
            draw_.glow(cx + std::cos(a) * r * 0.78f, cy + std::sin(a) * r * 0.78f,
                       r * 0.55f, pal::ARCANE.withAlpha(0.5f));
        }
        break;
    }
    // ---- 雷咒：三道折线闪电 ----
    case Role::Storm: {
        const float seed = std::sin(t * 6.0f) * 0.18f;
        for (int i = 0; i < 3; ++i) {
            const float off = (static_cast<float>(i) - 1.0f) * r * 0.42f;
            const float bx = cx + side.x * off;
            const float by = cy + side.y * off;
            draw_.line(bx, by - r * 0.52f, bx + r * (0.16f + seed), by, pal::GOLD.withAlpha(0.95f), 2.6f);
            draw_.line(bx + r * (0.16f + seed), by, bx - r * 0.10f, by + r * 0.52f, pal::GOLD.withAlpha(0.95f), 2.6f);
        }
        break;
    }
    // ---- 羽箭：一张弓 + 箭 ----
    case Role::Archer: {
        const float baseA = std::atan2(dir.y, dir.x);
        draw_.arc(cx, cy, r * 0.72f, baseA - 1.0f, 2.0f, pal::NATURE.withAlpha(0.95f), 3.0f);
        draw_.line(cx + std::cos(baseA) * r * 0.35f, cy + std::sin(baseA) * r * 0.35f,
                   cx + std::cos(baseA) * r * 0.98f, cy + std::sin(baseA) * r * 0.98f,
                   pal::WHITE.withAlpha(0.85f), 2.2f);
        break;
    }
    // ---- 炮手：一根粗炮管 + 炮口 ----
    case Role::Cannon: {
        const Vec2 muzzle = c + dir * (r * 0.95f);
        draw_.line(c.x + dir.x * (r * 0.1f), c.y + dir.y * (r * 0.1f),
                   muzzle.x, muzzle.y, Color(0.42f, 0.46f, 0.52f, 0.95f), r * 0.42f);
        draw_.circle(muzzle.x, muzzle.y, r * 0.24f, Color(0.20f, 0.23f, 0.27f, 0.98f));
        draw_.circle(muzzle.x, muzzle.y, r * 0.12f, pal::GOLD.withAlpha(0.9f));
        break;
    }
    // ---- 狂骨：三道血色爪痕 ----
    case Role::Bone: {
        for (int i = -1; i <= 1; ++i) {
            const float off = static_cast<float>(i) * r * 0.34f;
            draw_.line(cx - r * 0.52f + off, cy - r * 0.56f,
                       cx + r * 0.34f + off, cy + r * 0.56f,
                       Color(0.96f, 0.46f, 0.46f, 0.92f), 2.4f);
        }
        break;
    }
    // ---- 霜灵：旋转的六角雪花 ----
    case Role::Frost: {
        for (int i = 0; i < 3; ++i) {
            const float a = t * 0.45f + static_cast<float>(i) * 1.0472f;
            draw_.line(cx - std::cos(a) * r * 0.72f, cy - std::sin(a) * r * 0.72f,
                       cx + std::cos(a) * r * 0.72f, cy + std::sin(a) * r * 0.72f,
                       Color(0.64f, 0.90f, 1.0f, 0.92f), 2.2f);
        }
        draw_.circle(cx, cy, r * 0.16f, Color(0.86f, 0.97f, 1.0f, 0.95f));
        break;
    }
    // ---- 岩盾：一座小山 ----
    case Role::Rock: {
        draw_.triangle(Vec2(cx, cy - r * 0.56f),
                       Vec2(cx - r * 0.62f, cy + r * 0.40f),
                       Vec2(cx + r * 0.62f, cy + r * 0.40f),
                       Color(0.82f, 0.74f, 0.54f, 0.92f));
        draw_.line(cx - r * 0.72f, cy + r * 0.48f, cx + r * 0.72f, cy + r * 0.48f,
                   Color(0.56f, 0.49f, 0.35f, 0.9f), 2.4f);
        break;
    }
    // ---- 疾风：两道风弧 ----
    case Role::Wind: {
        const float baseA = std::atan2(dir.y, dir.x);
        for (int i = 0; i < 2; ++i) {
            const float rr = r * (0.52f + 0.22f * static_cast<float>(i));
            draw_.arc(cx, cy, rr, baseA - 1.1f, 2.2f,
                      Color(0.64f, 0.96f, 0.84f, 0.9f), 2.4f);
        }
        break;
    }
    // ---- 森语：三片叶子 ----
    case Role::Druid: {
        for (int i = -1; i <= 1; ++i) {
            const float a = -1.5708f + static_cast<float>(i) * 0.72f
                          + std::sin(t * 1.4f + static_cast<float>(i)) * 0.08f;
            const Vec2 d = Vec2::fromAngle(a);
            draw_.ellipse(c.x + d.x * r * 0.5f, c.y + d.y * r * 0.5f,
                          r * 0.34f, r * 0.16f, pal::NATURE.withAlpha(0.95f), a);
        }
        draw_.circle(cx, cy, r * 0.18f, Color(0.85f, 0.92f, 0.70f, 0.9f));
        break;
    }
    // ---- 第二批英雄：按职业族画徽记，角色序号做形态微差（避免 30 段专属绘制）----
    default: {
        const int variant = static_cast<int>(h.role) % 3;
        switch (roleClassOf(h.role)) {
        case RoleClass::Warrior: {
            // 交叉双刃 + 中心菱形
            for (int k = -1; k <= 1; k += 2) {
                const Vec2 d = (dir + side * (0.85f * static_cast<float>(k))).normalized();
                draw_.line(c.x - d.x * (r * 0.60f), c.y - d.y * (r * 0.60f),
                           c.x + d.x * (r * 0.95f), c.y + d.y * (r * 0.95f),
                           Color(0.98f, 0.88f, 0.62f, 0.92f), 2.6f);
            }
            draw_.square(cx, cy, r * 0.20f,
                         0.785f + static_cast<float>(variant) * 0.26f,
                         pal::WHITE.withAlpha(0.88f));
            break;
        }
        case RoleClass::Tank: {
            // 方盾 + 竖脊
            draw_.roundRect(cx - r * 0.52f, cy - r * 0.58f, r * 1.04f, r * 1.16f, r * 0.26f,
                            Color(0.80f, 0.84f, 0.90f, 0.92f));
            draw_.rect(cx - r * 0.10f, cy - r * 0.42f, r * 0.20f, r * 0.84f,
                       main.withAlpha(0.9f));
            break;
        }
        case RoleClass::Assassin: {
            // 细匕首 + 血点
            for (int k = -1; k <= 1; k += 2) {
                const Vec2 d = (dir + side * (0.55f * static_cast<float>(k))).normalized();
                draw_.line(c.x - d.x * (r * 0.42f), c.y - d.y * (r * 0.42f),
                           c.x + d.x * (r * 0.92f), c.y + d.y * (r * 0.92f),
                           pal::WHITE.withAlpha(0.85f), 2.0f);
            }
            draw_.circle(cx, cy, r * 0.13f, pal::RED.withAlpha(0.9f));
            break;
        }
        case RoleClass::Mage: {
            // 法球 + 环绕光点
            draw_.glow(cx, cy, r * 0.80f, pal::ARCANE.withAlpha(0.45f));
            draw_.circle(cx, cy, r * 0.24f, pal::ARCANE.withAlpha(0.95f));
            for (int i = 0; i < 3; ++i) {
                const float a = t * 1.8f + static_cast<float>(i) * 2.094f
                              + static_cast<float>(variant) * 0.7f;
                draw_.circle(cx + std::cos(a) * r * 0.72f, cy + std::sin(a) * r * 0.72f,
                             r * 0.12f, pal::WHITE.withAlpha(0.9f));
            }
            break;
        }
        case RoleClass::Marksman: {
            // 准星：圆环 + 四刻度
            draw_.ring(cx, cy, r * 0.62f, Color(0.86f, 0.94f, 1.0f, 0.9f), 2.2f);
            for (int i = 0; i < 4; ++i) {
                const float a = static_cast<float>(i) * 1.5708f + static_cast<float>(variant) * 0.2f;
                draw_.line(cx + std::cos(a) * r * 0.62f, cy + std::sin(a) * r * 0.62f,
                           cx + std::cos(a) * r * 0.95f, cy + std::sin(a) * r * 0.95f,
                           Color(0.86f, 0.94f, 1.0f, 0.85f), 2.2f);
            }
            draw_.circle(cx, cy, r * 0.10f, pal::RED.withAlpha(0.9f));
            break;
        }
        default: {
            // 辅助：四瓣花 + 花心
            for (int i = 0; i < 4; ++i) {
                const float a = static_cast<float>(i) * 1.5708f
                              + static_cast<float>(variant) * 0.3f;
                draw_.ellipse(cx + std::cos(a) * r * 0.46f, cy + std::sin(a) * r * 0.46f,
                              r * 0.30f, r * 0.16f, pal::NATURE.withAlpha(0.92f), a);
            }
            draw_.circle(cx, cy, r * 0.16f, Color(1.0f, 0.94f, 0.72f, 0.95f));
            break;
        }
        }
        break;
    }
    }
}

// 头顶装饰：远看轮廓就能分辨是哪个英雄
void World::drawHeroCrest(const Hero& h, float cx, float cy, float r) {
    const Color main = teamColor(h.team);
    const float top = cy - r * 1.02f;
    switch (h.role) {
    case Role::Blade:      // 剑尖
        draw_.triangle(Vec2(cx, top - r * 0.62f),
                       Vec2(cx - r * 0.26f, top), Vec2(cx + r * 0.26f, top),
                       pal::WHITE.withAlpha(0.9f));
        break;
    case Role::Guard:      // 横条盔
        draw_.roundRect(cx - r * 0.52f, top - r * 0.30f, r * 1.04f, r * 0.30f, r * 0.12f,
                        Color(0.78f, 0.82f, 0.88f, 0.95f));
        draw_.rect(cx - r * 0.1f, top - r * 0.62f, r * 0.2f, r * 0.34f, main.withAlpha(0.95f));
        break;
    case Role::Assassin:   // 尖兜帽
        draw_.triangle(Vec2(cx, top - r * 0.86f),
                       Vec2(cx - r * 0.42f, top + r * 0.08f),
                       Vec2(cx + r * 0.42f, top + r * 0.08f),
                       Color(0.16f, 0.14f, 0.22f, 0.95f));
        break;
    case Role::Mage:       // 高尖帽
        draw_.triangle(Vec2(cx, top - r * 1.05f),
                       Vec2(cx - r * 0.50f, top + r * 0.12f),
                       Vec2(cx + r * 0.50f, top + r * 0.12f),
                       pal::ARCANE.withAlpha(0.92f));
        draw_.circle(cx, top - r * 1.05f, r * 0.14f, pal::WHITE.withAlpha(0.9f));
        break;
    case Role::Storm:      // 三道闪电齿
        for (int i = -1; i <= 1; ++i) {
            const float x = cx + static_cast<float>(i) * r * 0.34f;
            draw_.line(x - r * 0.14f, top - r * 0.30f, x + r * 0.10f, top - r * 0.62f,
                       pal::GOLD.withAlpha(0.95f), 2.6f);
        }
        break;
    case Role::Archer:     // 侧向羽饰
        draw_.line(cx - r * 0.10f, top, cx + r * 0.62f, top - r * 0.66f,
                   pal::NATURE.withAlpha(0.95f), 3.0f);
        draw_.circle(cx + r * 0.66f, top - r * 0.70f, r * 0.14f, pal::WHITE.withAlpha(0.9f));
        break;
    case Role::Cannon:     // 炮口环
        draw_.roundRect(cx - r * 0.36f, top - r * 0.44f, r * 0.72f, r * 0.44f, r * 0.12f,
                        Color(0.40f, 0.44f, 0.50f, 0.95f));
        draw_.circle(cx, top - r * 0.24f, r * 0.13f, pal::GOLD.withAlpha(0.9f));
        break;
    case Role::Bone:       // 两根骨刺
        for (int i = -1; i <= 1; i += 2) {
            draw_.line(cx + static_cast<float>(i) * r * 0.30f, top,
                       cx + static_cast<float>(i) * r * 0.52f, top - r * 0.72f,
                       Color(0.92f, 0.88f, 0.82f, 0.95f), 3.0f);
        }
        break;
    case Role::Frost:      // 冰晶
        draw_.triangle(Vec2(cx, top - r * 0.78f),
                       Vec2(cx - r * 0.30f, top), Vec2(cx + r * 0.30f, top),
                       Color(0.72f, 0.94f, 1.0f, 0.92f));
        draw_.circle(cx, top - r * 0.40f, r * 0.10f, pal::WHITE.withAlpha(0.9f));
        break;
    case Role::Rock:       // 石盔
        draw_.roundRect(cx - r * 0.52f, top - r * 0.46f, r * 1.04f, r * 0.46f, r * 0.14f,
                        Color(0.72f, 0.64f, 0.46f, 0.95f));
        draw_.rect(cx - r * 0.12f, top - r * 0.40f, r * 0.24f, r * 0.40f,
                   Color(0.44f, 0.38f, 0.26f, 0.9f));
        break;
    case Role::Wind:       // 轻羽
        draw_.line(cx, top, cx + r * 0.10f, top - r * 0.72f,
                   Color(0.70f, 0.98f, 0.86f, 0.95f), 2.6f);
        draw_.ellipse(cx + r * 0.16f, top - r * 0.56f, r * 0.22f, r * 0.09f,
                      Color(0.70f, 0.98f, 0.86f, 0.9f), -0.5f);
        break;
    case Role::Druid:      // 三片叶
        for (int i = -1; i <= 1; ++i) {
            const float a = -1.5708f + static_cast<float>(i) * 0.6f;
            const Vec2 d = Vec2::fromAngle(a);
            draw_.ellipse(cx + d.x * r * 0.34f, top - r * 0.16f + d.y * r * 0.30f,
                          r * 0.30f, r * 0.13f, pal::NATURE.withAlpha(0.9f), a);
        }
        break;
    // ---- 第二批英雄：按职业族给一个能远看的头部轮廓 ----
    default: {
        const int variant = static_cast<int>(h.role) % 2;
        switch (roleClassOf(h.role)) {
        case RoleClass::Warrior:   // 双角盔
            for (int i = -1; i <= 1; i += 2) {
                draw_.triangle(Vec2(cx + static_cast<float>(i) * r * 0.46f, top - r * 0.66f),
                               Vec2(cx + static_cast<float>(i) * r * 0.14f, top),
                               Vec2(cx + static_cast<float>(i) * r * 0.58f, top),
                               Color(0.94f, 0.86f, 0.62f, 0.92f));
            }
            break;
        case RoleClass::Tank:      // 宽盔
            draw_.roundRect(cx - r * 0.56f, top - r * 0.34f, r * 1.12f, r * 0.34f, r * 0.12f,
                            Color(0.78f, 0.82f, 0.88f, 0.95f));
            break;
        case RoleClass::Assassin:  // 尖兜帽
            draw_.triangle(Vec2(cx, top - r * 0.80f),
                           Vec2(cx - r * 0.40f, top + r * 0.06f),
                           Vec2(cx + r * 0.40f, top + r * 0.06f),
                           Color(0.16f, 0.14f, 0.22f, 0.95f));
            break;
        case RoleClass::Mage:      // 星冠
            draw_.triangle(Vec2(cx, top - r * 0.92f),
                           Vec2(cx - r * 0.44f, top + r * 0.10f),
                           Vec2(cx + r * 0.44f, top + r * 0.10f),
                           pal::ARCANE.withAlpha(0.90f));
            draw_.circle(cx, top - r * 0.92f, r * 0.12f, pal::WHITE.withAlpha(0.9f));
            break;
        case RoleClass::Marksman:  // 轻羽
            draw_.line(cx, top, cx + (variant ? -1.0f : 1.0f) * r * 0.10f, top - r * 0.70f,
                       Color(0.70f, 0.98f, 0.86f, 0.95f), 2.6f);
            break;
        default:                   // 辅助光环
            draw_.arc(cx, top - r * 0.10f, r * 0.46f, -2.6f, 2.1f,
                      Color(1.0f, 0.92f, 0.66f, 0.85f), 2.4f);
            break;
        }
        break;
    }
    }
}

void World::drawHero(const Hero& h) {
    const float r = heroBody(h);
    const float t = gameTime_;
    const float V = vySign();     // 影子在下、头顶标记在上，镜像后也不能倒过来

    // 死亡：淡出的残影
    if (h.isDying() || h.hp <= 0.0f) {
        const float k = clampf((h.deathTimer > 0.0f ? h.deathTimer : 0.0f) / 0.85f, 0.0f, 1.0f);
        draw_.circle(h.pos.x, h.pos.y, r * (1.0f + (1.0f - k) * 0.7f),
                     teamColor(h.team).withAlpha(0.18f * k * 0.5f));
        return;
    }

    const bool stealth = h.isStealthed();
    const float alpha = stealth ? 0.34f : 1.0f;
    const Color main = teamColor(h.team);
    const Color deep = teamDeep(h.team);

    // 走路时轻微上下起伏，静止时轻微呼吸
    const float bob = h.wantMove ? std::sin(t * 13.0f + static_cast<float>(h.id)) * 1.9f
                                 : std::sin(t * 2.4f + static_cast<float>(h.id)) * 0.9f;
    const float hy = h.pos.y + V * bob;

    // 影子不跟着起伏
    draw_.shadow(h.pos.x, h.pos.y + V * r * 0.74f, r * 1.08f, r * 0.46f, 0.34f * alpha);

    // 脚下的阵营光环
    draw_.glow(h.pos.x, h.pos.y + V * r * 0.5f, r * 1.55f, main.withAlpha(0.07f * alpha));
    draw_.ring(h.pos.x, h.pos.y + V * r * 0.52f, r * 1.18f, main.withAlpha(0.32f * alpha), 2.0f);

    // 隐身时补一圈紫色虚线：不然玩家自己也分不清"是我隐身了"还是"我死了"
    if (stealth) {
        for (int i = 0; i < 8; ++i) {
            const float a0 = t * 1.2f + static_cast<float>(i) * 0.7854f;
            draw_.arc(h.pos.x, h.pos.y + V * r * 0.5f, r * 1.32f, a0, 0.42f,
                      Color(0.74f, 0.64f, 1.0f, 0.55f), 2.0f);
        }
    }

    // 玩家本人：一圈白色虚线环 + 头顶小三角。
    // 团战里五个人都是蓝的，没有这个标记根本找不到自己在哪。
    if (&h == player_) {
        const int seg = 10;
        for (int i = 0; i < seg; i += 2) {
            const float a0 = static_cast<float>(i) * 0.6283f + t * 0.6f;
            draw_.arc(h.pos.x, h.pos.y + V * r * 0.52f, r * 1.42f, a0, 0.6283f,
                      pal::WHITE.withAlpha(0.82f), 2.6f);
        }
        draw_.triangle(Vec2(h.pos.x, h.pos.y + V * (-r * 1.9f)),
                       Vec2(h.pos.x - r * 0.30f, h.pos.y + V * (-r * 1.45f)),
                       Vec2(h.pos.x + r * 0.30f, h.pos.y + V * (-r * 1.45f)),
                       pal::WHITE.withAlpha(0.85f));
    }

    // 共鸣充能环
    const float resPct = clampf(h.resonance / resonance_cfg::MAX, 0.0f, 1.0f);
    if (resPct > 0.01f) {
        const float start = -PI * 0.5f + t * 0.9f;
        const bool full = resPct >= 0.999f;
        const Color rc = full ? pal::GOLD : pal::ARCANE;
        draw_.arc(h.pos.x, hy, r + 13.0f, start, resPct * 6.28318f,
                  rc.withAlpha(full ? (0.6f + 0.4f * std::sin(t * 12.0f)) : 0.55f),
                  full ? 4.5f : 3.0f);
        if (full) draw_.glow(h.pos.x, hy, r * 2.6f, pal::GOLD.withAlpha(0.16f));
    }

    // 披风：朝身后展开的三角，让剪影不再是纯圆
    {
        const Vec2 back = h.face * -1.0f;
        const Vec2 side = h.face.perp() * (r * 0.92f);
        const Vec2 anchor = Vec2(h.pos.x, hy) + back * (r * 0.55f);
        const float wave = std::sin(t * 6.0f + static_cast<float>(h.id)) * (r * 0.14f);
        draw_.triangle(anchor + back * (r * 1.25f) + side * 0.15f,
                       Vec2(h.pos.x, hy) + side,
                       Vec2(h.pos.x, hy) - side,
                       deep.darken(0.04f).withAlpha(0.92f * alpha));
        draw_.triangle(anchor + back * (r * 1.05f + wave),
                       Vec2(h.pos.x, hy) + side * 0.7f,
                       Vec2(h.pos.x, hy) - side * 0.7f,
                       main.darken(0.12f).withAlpha(0.85f * alpha));
    }

    // 身体：深色描边把单位从石板上"抠"出来
    draw_.ring(h.pos.x, hy, r + 2.5f, Color(0.03f, 0.05f, 0.08f, 0.85f * alpha), 4.0f);
    draw_.circle(h.pos.x, hy, r, deep.withAlpha(0.98f * alpha));
    draw_.circle(h.pos.x, hy, r * 0.82f, main.darken(0.10f).withAlpha(0.98f * alpha));
    draw_.circle(h.pos.x, hy, r * 0.62f, main.withAlpha(0.95f * alpha));
    draw_.circle(h.pos.x, hy, r * 0.40f, main.lighten(0.16f).withAlpha(0.55f * alpha));
    draw_.circle(h.pos.x - r * 0.24f, hy + V * (-r * 0.28f), r * 0.30f,
                 pal::WHITE.withAlpha(0.30f * alpha));

    drawRoleEmblem(h, h.pos.x, hy, r);
    drawHeroCrest(h, h.pos.x, hy, r);

    // 朝向三角
    {
        const Vec2 base(h.pos.x, hy);
        const Vec2 tip = base + h.face * (r * 1.45f);
        const Vec2 side = h.face.perp() * (r * 0.42f);
        const Vec2 b2 = base + h.face * (r * 1.0f);
        draw_.triangle(tip, b2 + side, b2 - side, main.withAlpha(0.78f * alpha));
    }

    // 近战挥砍
    if (h.attackAnim > 0.0f && roleDef(h.role).projectileSpeed <= 0.01f) {
        const float baseA = std::atan2(h.face.y, h.face.x);
        const float swing = (1.0f - h.attackAnim) * 1.6f;
        draw_.arc(h.pos.x, hy, r * 1.55f, baseA - 0.9f + swing, 1.1f,
                  pal::BLADE.withAlpha(0.75f * h.attackAnim), 6.0f);
    }

    if (h.hitFlash > 0.01f) {
        draw_.circle(h.pos.x, hy, r * 1.02f, pal::WHITE.withAlpha(0.55f * h.hitFlash));
    }

    // 升级光环
    if (h.levelFlash > 0.01f) {
        const float k = 1.0f - h.levelFlash;
        draw_.ring(h.pos.x, hy, r * (1.2f + k * 2.4f),
                   pal::GOLD.withAlpha(0.75f * h.levelFlash), 4.0f * h.levelFlash + 1.0f);
        draw_.glow(h.pos.x, hy, r * (2.5f + k * 2.0f), pal::GOLD.withAlpha(0.22f * h.levelFlash));
    }

    // 护盾
    if (h.shield > 0.0f) {
        const float pulse = 0.6f + 0.4f * std::sin(t * 6.0f);
        draw_.ring(h.pos.x, hy, r + 10.0f, pal::GOLD.withAlpha(0.55f * pulse), 2.6f);
        draw_.circle(h.pos.x, hy, r + 9.0f, pal::GOLD.withAlpha(0.09f));
    }

    if (h.slowTimer > 0.0f) {
        draw_.ring(h.pos.x, hy, r + 7.0f, pal::FROST.withAlpha(0.5f), 2.0f);
    }

    // 增益环绕粒子
    if (h.atkSpeedBuffTimer > 0.0f || h.huntBuffTimer > 0.0f) {
        for (int i = 0; i < 3; ++i) {
            const float a = t * 4.0f + static_cast<float>(i) * 2.1f;
            draw_.circle(h.pos.x + std::cos(a) * (r + 15.0f),
                         hy + V * (std::sin(a) * (r + 15.0f) - 6.0f),
                         2.4f, pal::NATURE.withAlpha(0.8f));
        }
    }
    if (h.hasteBuffTimer > 0.0f) {
        for (int i = 0; i < 2; ++i) {
            const float a = -t * 5.0f + static_cast<float>(i) * 3.1f;
            draw_.circle(h.pos.x + std::cos(a) * (r + 18.0f),
                         hy + V * std::sin(a) * (r + 18.0f),
                         2.2f, pal::FROST.withAlpha(0.75f));
        }
    }

    // ---- 回城引导：蓝色法阵 + 进度环 ----
    // 进度环是玩家判断"还要站多久"的唯一依据，必须一眼可读
    if (h.recallChannel > 0.0f) {
        const float k = clampf(1.0f - h.recallChannel / std::max(0.01f, h.recallTotal), 0.0f, 1.0f);
        const float pulse = 0.6f + 0.4f * std::sin(t * 8.0f);

        draw_.glow(h.pos.x, h.pos.y + V * r * 0.4f, r * 3.0f, pal::BLUE.withAlpha(0.16f + 0.10f * k));
        draw_.ring(h.pos.x, h.pos.y + V * r * 0.4f, r * 1.75f, pal::BLUE.withAlpha(0.30f), 2.0f);
        draw_.arc(h.pos.x, h.pos.y + V * r * 0.4f, r * 1.75f, -PI * 0.5f, k * 6.28318f,
                  pal::BLUE.lighten(0.35f), 5.0f);

        // 上升的光柱：越接近完成越密
        for (int i = 0; i < 10; ++i) {
            const float ph = std::fmod(t * 1.1f + static_cast<float>(i) * 0.17f, 1.0f);
            const float ang = static_cast<float>(i) * 0.6283f + t * 0.8f;
            const float rr = r * 1.6f * (1.0f - ph * 0.55f);
            draw_.circle(h.pos.x + std::cos(ang) * rr,
                         h.pos.y + V * (r * 0.4f + std::sin(ang) * rr * 0.5f - ph * 54.0f),
                         2.6f * (1.0f - ph * 0.5f),
                         pal::BLUE.lighten(0.5f).withAlpha(0.55f * (0.4f + 0.6f * k) * pulse));
        }
    }

    if (stealth) {
        draw_.ring(h.pos.x, hy, r + 17.0f, pal::NATURE.withAlpha(0.35f), 1.5f);
    }

    if (h.healGlow > 0.01f) {
        draw_.glow(h.pos.x, hy, r * 3.0f, pal::NATURE.withAlpha(0.16f * h.healGlow));
    }
}

void World::drawMinion(const Minion& m) {
    const float r = m.radius;
    float alpha = 1.0f;
    const float V = vySign();

    // ---- 冒险模式的怪：尖刺轮廓 + 发红光的眼睛，和英雄一眼分开 ----
    if (m.hunter) {
        if (m.isDying() || m.hp <= 0.0f) alpha = clampf(m.deathTimer / 0.4f, 0.0f, 1.0f) * 0.6f;
        const bool isBoss = m.boss;
        const Color body = isBoss ? Color(0.55f, 0.10f, 0.14f, 0.97f * alpha)
                                  : Color(0.40f, 0.08f, 0.12f, 0.95f * alpha);
        draw_.shadow(m.pos.x, m.pos.y + V * r * 0.72f, r * 1.05f, r * 0.46f, 0.34f * alpha);
        draw_.glow(m.pos.x, m.pos.y, r * (isBoss ? 3.2f : 2.0f),
                   pal::RED.withAlpha((isBoss ? 0.24f : 0.13f) * alpha));

        // 六根尖刺
        const int spikes = isBoss ? 10 : 6;
        for (int k = 0; k < spikes; ++k) {
            const float a = static_cast<float>(k) * (6.28318f / static_cast<float>(spikes))
                          + gameTime_ * 0.5f;
            const Vec2 d = Vec2::fromAngle(a);
            draw_.triangle(m.pos + d * (r * (isBoss ? 1.9f : 1.65f)),
                           m.pos + d * (r * 0.85f) + d.perp() * (r * 0.30f),
                           m.pos + d * (r * 0.85f) - d.perp() * (r * 0.30f),
                           Color(0.30f, 0.05f, 0.09f, 0.92f * alpha));
        }
        draw_.ring(m.pos.x, m.pos.y, r + 2.0f, Color(0.02f, 0.02f, 0.03f, 0.85f * alpha), 3.0f);
        draw_.circle(m.pos.x, m.pos.y, r, body);
        draw_.circle(m.pos.x, m.pos.y, r * 0.66f, Color(0.62f, 0.16f, 0.18f, 0.95f * alpha));
        // 眼睛
        for (int k = -1; k <= 1; k += 2) {
            draw_.circle(m.pos.x + static_cast<float>(k) * r * 0.34f, m.pos.y + V * (-r * 0.18f),
                         r * 0.16f, pal::GOLD.withAlpha(0.95f * alpha));
        }
        if (m.hitFlash > 0.01f) {
            draw_.circle(m.pos.x, m.pos.y, r * 1.05f, pal::WHITE.withAlpha(0.5f * m.hitFlash));
        }
        return;
    }

    // ---- 中立野怪：和两边的小兵明显区分开，玩家一眼就知道"这是能打的资源" ----
    if (m.team == 2) {
        if (m.isDying() || m.hp <= 0.0f) alpha = clampf(m.deathTimer / 0.4f, 0.0f, 1.0f) * 0.6f;

        // 按营地种类给不同配色：红 buff / 蓝 buff 一眼可辨，狼、蜥蜴、猪、蟹各有色调
        struct CampPal { Color deep, main, eye; };
        static const CampPal kPal[11] = {
            { Color(0.07f, 0.16f, 0.11f), pal::NATURE,                          pal::GOLD },   // 战狼
            { Color(0.06f, 0.17f, 0.17f), Color::hex(0x5FE0C8),                 pal::GOLD },   // 灵鹿
            { Color(0.24f, 0.07f, 0.06f), Color::hex(0xFF6A3D),                 Color::hex(0xFFE0A0) }, // 红 buff
            { Color(0.06f, 0.11f, 0.26f), Color::hex(0x5AA8FF),                 Color::hex(0xD6ECFF) }, // 蓝 buff
            { Color(0.13f, 0.14f, 0.16f), Color::hex(0x9AA9BC),                 pal::GOLD },   // 双狼
            { Color(0.06f, 0.16f, 0.13f), Color::hex(0x49C9A0),                 Color::hex(0xFFD7A0) }, // 蜥蜴
            { Color(0.20f, 0.13f, 0.13f), Color::hex(0xE39A9A),                 pal::GOLD },   // 三猪
            { Color(0.20f, 0.16f, 0.06f), Color::hex(0xF0C05A),                 Color::hex(0xFFF2C8) }, // 河道蟹
            { Color(0.26f, 0.09f, 0.05f), Color::hex(0xFF7A3C),                 Color::hex(0xFFF0C0) }, // 暴君
            { Color(0.16f, 0.07f, 0.26f), Color::hex(0xB06AFF),                 Color::hex(0xEAD6FF) }, // 主宰
            { Color(0.14f, 0.16f, 0.14f), Color::hex(0x8FA88A),                 pal::GOLD },   // 石甲虫
        };
        const int ck = (m.campKind >= 0 && m.campKind < 11) ? m.campKind : 0;
        const CampPal& cp = kPal[ck];
        const bool isBuff = (ck == 2 || ck == 3);
        // 暴君 / 主宰：大一圈的脉动光环，站在河道就能看见"这里有东西"
        if (m.boss) {
            const float pulse = 0.5f + 0.5f * std::sin(gameTime_ * 2.2f);
            draw_.glow(m.pos.x, m.pos.y, r * (2.4f + 0.35f * pulse),
                       cp.main.withAlpha((0.22f + 0.12f * pulse) * alpha));
            draw_.ring(m.pos.x, m.pos.y, r + 20.0f + pulse * 6.0f,
                       cp.main.withAlpha(0.42f * alpha), 3.0f);
        }

        draw_.shadow(m.pos.x, m.pos.y + V * r * 0.72f, r * 1.0f, r * 0.44f, 0.32f * alpha);
        if (isBuff) {
            // buff 营地额外一圈脉动光环，远远就能看见
            const float pulse = 0.5f + 0.5f * std::sin(gameTime_ * 3.0f);
            draw_.glow(m.pos.x, m.pos.y, r * (2.6f + 0.3f * pulse),
                       cp.main.withAlpha((0.16f + 0.10f * pulse) * alpha));
            draw_.ring(m.pos.x, m.pos.y, r + 9.0f, cp.main.withAlpha(0.35f * alpha), 2.0f);
        }
        // 三根尖刺
        for (int i = 0; i < 3; ++i) {
            const float a = -3.14159f * 0.5f + (static_cast<float>(i) - 1.0f) * 1.1f;
            const Vec2 dir = Vec2::fromAngle(a);
            draw_.triangle(m.pos + dir * (r * 1.75f),
                           m.pos + dir * (r * 0.8f) + dir.perp() * (r * 0.34f),
                           m.pos + dir * (r * 0.8f) - dir.perp() * (r * 0.34f),
                           cp.deep.withAlpha(0.95f * alpha));
        }
        draw_.ring(m.pos.x, m.pos.y, r + 2.0f, Color(0.02f, 0.05f, 0.04f, 0.85f * alpha), 3.5f);
        draw_.circle(m.pos.x, m.pos.y, r, cp.deep.withAlpha(alpha));
        draw_.circle(m.pos.x, m.pos.y, r * 0.76f, cp.main.withAlpha(0.82f * alpha));
        draw_.circle(m.pos.x, m.pos.y, r * 0.42f, cp.deep.withAlpha(alpha));
        // 发光的眼睛：被打过会变红
        const Color eye = (m.aggroTimer > 0.0f) ? pal::RED : cp.eye;
        for (int i = -1; i <= 1; i += 2) {
            draw_.circle(m.pos.x + static_cast<float>(i) * (r * 0.30f), m.pos.y + V * (-r * 0.18f),
                         std::max(2.6f, r * 0.12f), eye.withAlpha(0.95f * alpha));
        }
        // buff 怪头顶加一个菱形标记
        if (isBuff) {
            const float bx = m.pos.x;
            const float by = m.pos.y + V * (-r - 16.0f);
            const float s = 5.0f;
            draw_.triangle(Vec2(bx, by - s), Vec2(bx + s, by), Vec2(bx - s, by),
                           cp.main.withAlpha(0.95f * alpha));
            draw_.triangle(Vec2(bx, by + s), Vec2(bx + s, by), Vec2(bx - s, by),
                           cp.main.withAlpha(0.85f * alpha));
        }
        draw_.glow(m.pos.x, m.pos.y, r * 2.0f, cp.main.withAlpha(0.12f * alpha));
        if (m.hitFlash > 0.01f) {
            draw_.circle(m.pos.x, m.pos.y, r * 1.05f, pal::WHITE.withAlpha(0.5f * m.hitFlash));
        }
        return;
    }
    if (m.isDying() || m.hp <= 0.0f) {
        alpha = clampf(m.deathTimer / 0.4f, 0.0f, 1.0f) * 0.7f;
    }

    const Color main = teamColor(m.team);
    const Color deep = teamDeep(m.team);

    draw_.shadow(m.pos.x, m.pos.y + V * r * 0.7f, r * 0.95f, r * 0.42f, 0.28f * alpha);

    // 攻城兵（大号小兵）额外一圈标记
    if (m.maxHp > unit_cfg::MINION_HP * 1.4f) {
        draw_.ring(m.pos.x, m.pos.y, r + 5.0f, main.withAlpha(0.45f * alpha), 2.0f);
    }

    draw_.ring(m.pos.x, m.pos.y, r + 1.8f, Color(0.03f, 0.05f, 0.08f, 0.8f * alpha), 3.0f);
    draw_.circle(m.pos.x, m.pos.y, r, deep.withAlpha(0.97f * alpha));
    draw_.circle(m.pos.x, m.pos.y, r * 0.68f, main.withAlpha(0.97f * alpha));

    // 朝向的小三角
    const Vec2 tip = m.pos + m.face * (r * 1.5f);
    const Vec2 side = m.face.perp() * (r * 0.5f);
    const Vec2 base = m.pos + m.face * (r * 0.9f);
    draw_.triangle(tip, base + side, base - side, main.withAlpha(0.6f * alpha));

    if (m.attackAnim > 0.0f) {
        draw_.circle(m.pos.x + m.face.x * (r + 4.0f), m.pos.y + m.face.y * (r + 4.0f),
                     r * 0.55f, pal::WHITE.withAlpha(0.5f * m.attackAnim));
    }
    if (m.hitFlash > 0.01f) {
        draw_.circle(m.pos.x, m.pos.y, r * 1.05f, pal::WHITE.withAlpha(0.5f * m.hitFlash));
    }
}

void World::drawStructure(const Structure& s) {
    const float x = s.pos.x;
    const float y = s.pos.y;
    const Color main = teamColor(s.team);
    const float t = gameTime_;
    const bool dead = (s.hp <= 0.0f);
    const float a = dead ? 0.22f : 1.0f;

    if (s.kind == UnitKind::Tower) {
        // 底座
        draw_.shadow(x, y + 26.0f, 66.0f, 26.0f, 0.45f * a);
        draw_.ellipse(x, y + 14.0f, 62.0f, 26.0f, Color(0.09f, 0.12f, 0.16f, 0.95f * a));
        draw_.ring(x, y + 14.0f, 56.0f, main.withAlpha(0.42f * a), 3.5f);

        if (dead) {
            // 废墟：几块歪斜的残石
            draw_.roundRect(x - 26.0f, y - 6.0f, 30.0f, 18.0f, 4.0f, Color(0.13f, 0.15f, 0.19f, 0.9f));
            draw_.roundRect(x + 2.0f, y + 2.0f, 22.0f, 14.0f, 4.0f, Color(0.11f, 0.13f, 0.17f, 0.9f));
            draw_.square(x - 6.0f, y - 14.0f, 9.0f, 0.7f, Color(0.14f, 0.16f, 0.20f, 0.9f));
            return;
        }

        // 塔身：三层收分，越往上越亮，读作"塔"而不是一根柱子
        draw_.roundRect(x - 48.0f, y - 10.0f, 96.0f, 48.0f, 11.0f, Color(0.235f, 0.285f, 0.355f, a));
        draw_.roundRect(x - 37.0f, y - 62.0f, 74.0f, 60.0f, 10.0f, Color(0.30f, 0.355f, 0.43f, a));
        draw_.roundRect(x - 28.0f, y - 104.0f, 56.0f, 48.0f, 9.0f, Color(0.365f, 0.425f, 0.50f, a));

        // 受光面高光 + 阵营刻纹
        draw_.roundRect(x - 37.0f, y - 62.0f, 14.0f, 60.0f, 8.0f, pal::WHITE.withAlpha(0.06f));
        draw_.roundRect(x - 28.0f, y - 104.0f, 10.0f, 48.0f, 6.0f, pal::WHITE.withAlpha(0.09f));
        draw_.rect(x - 4.0f, y - 60.0f, 8.0f, 46.0f, main.withAlpha(0.55f * a));
        draw_.rect(x - 37.0f, y - 62.0f, 74.0f, 3.0f, pal::WHITE.withAlpha(0.05f));

        // 顶部能量核心
        const float pulse = 0.72f + 0.28f * std::sin(t * 2.6f);
        draw_.glow(x, y - 120.0f, 96.0f, main.withAlpha((0.30f + 0.40f * s.shotGlow) * pulse));
        draw_.circle(x, y - 120.0f, 17.0f, Color(0.07f, 0.10f, 0.14f, 0.9f));
        draw_.square(x, y - 120.0f, 19.0f, t * 0.8f, main.withAlpha(0.92f));
        draw_.square(x, y - 120.0f, 8.0f, -t * 1.3f, pal::WHITE.withAlpha(0.95f));
        draw_.ring(x, y - 120.0f, 30.0f, main.withAlpha(0.55f * pulse), 2.0f);
        draw_.ring(x, y - 120.0f, 40.0f, main.withAlpha(0.22f * pulse), 1.4f);

        // 塔顶战旗：让建筑有"据点"的感觉
        {
            const float flagWave = std::sin(t * 3.0f + static_cast<float>(s.team)) * 3.0f;
            draw_.line(x + 34.0f, y - 100.0f, x + 34.0f, y - 146.0f, Color(0.30f, 0.34f, 0.40f), 2.2f);
            draw_.triangle(Vec2(x + 34.0f, y - 146.0f),
                           Vec2(x + 34.0f, y - 124.0f),
                           Vec2(x + 66.0f + flagWave, y - 134.0f),
                           main.withAlpha(0.85f));
        }

        // 开火瞄准线
        if (s.shotGlow > 0.05f) {
            draw_.line(x, y - 120.0f, x + s.aimDir.x * 320.0f, y - 120.0f + s.aimDir.y * 320.0f,
                       main.withAlpha(0.20f * s.shotGlow), 2.0f);
        }
    } else {
        // 水晶：台基 + 冲天光柱 + 六棱晶体 + 脉冲波。
        // 三座旧水晶改成高地塔之后，基地只剩这一颗，必须画得比塔"高一档"，
        // 玩家一眼就知道这是全队命脉。
        const float pulse = 0.75f + 0.25f * std::sin(t * 1.8f);
        auto poly = [&](float cx, float cy, float r, int n, float rot, const Color& c) {
            for (int i = 0; i < n; ++i) {
                const float a0 = rot + 6.28318f * static_cast<float>(i) / static_cast<float>(n);
                const float a1 = rot + 6.28318f * static_cast<float>(i + 1) / static_cast<float>(n);
                draw_.triangle(Vec2(cx, cy),
                               Vec2(cx + std::cos(a0) * r, cy + std::sin(a0) * r),
                               Vec2(cx + std::cos(a1) * r, cy + std::sin(a1) * r), c);
            }
        };
        draw_.shadow(x, y + 34.0f, 92.0f, 30.0f, 0.5f * a);

        if (dead) {
            draw_.circle(x, y, 42.0f, Color(0.09f, 0.11f, 0.14f, 0.92f));
            draw_.square(x, y, 20.0f, 0.5f, Color(0.15f, 0.17f, 0.20f, 0.9f));
            return;
        }

        // ---- 台基：三层收分 + 阵营刻纹 ----
        draw_.ellipse(x, y + 18.0f, 84.0f, 30.0f, Color(0.10f, 0.13f, 0.18f, 0.96f * a));
        draw_.ellipse(x, y + 10.0f, 70.0f, 25.0f, Color(0.15f, 0.19f, 0.26f, 0.98f * a));
        draw_.ellipse(x, y + 2.0f, 54.0f, 19.0f, Color(0.20f, 0.25f, 0.33f, 0.98f * a));
        draw_.ring(x, y + 10.0f, 68.0f, main.withAlpha(0.55f * a), 3.0f);
        draw_.ring(x, y + 18.0f, 82.0f, main.withAlpha(0.20f * a), 1.6f);
        // 台基上的一圈符文（慢慢转，像「正在运转」）
        for (int i = 0; i < 8; ++i) {
            const float ang = -t * 0.45f + 6.28318f * static_cast<float>(i) / 8.0f;
            draw_.square(x + std::cos(ang) * 62.0f, y + 8.0f + std::sin(ang) * 22.0f,
                         3.4f, ang, main.withAlpha(0.75f));
        }

        // ---- 冲天光柱：从台基往上一层层收窄，撑出"高级感" ----
        draw_.glow(x, y - 60.0f, 190.0f, main.withAlpha(0.22f * pulse));
        for (int i = 0; i < 5; ++i) {
            const float w = 44.0f - static_cast<float>(i) * 7.0f;
            const float h = 120.0f + static_cast<float>(i) * 26.0f;
            draw_.rect(x - w * 0.5f, y - h, w, h,
                       main.withAlpha((0.055f + 0.012f * static_cast<float>(i)) * pulse));
        }

        // ---- 主晶体：外层六棱 + 内层反旋 + 白芯 ----
        draw_.glow(x, y - 6.0f, 96.0f, main.withAlpha(0.30f * pulse));
        poly(x, y - 6.0f, 46.0f, 6, t * 0.35f, main.withAlpha(0.92f));
        poly(x, y - 6.0f, 33.0f, 6, -t * 0.55f, main.lighten(0.22f).withAlpha(0.95f));
        poly(x, y - 6.0f, 18.0f, 6, t * 0.85f, pal::WHITE.withAlpha(0.95f));
        draw_.ring(x, y - 6.0f, 52.0f, main.withAlpha(0.45f * pulse), 2.2f);

        // ---- 脉冲波：一圈圈往外扩，读作"这颗水晶在供能" ----
        for (int i = 0; i < 2; ++i) {
            const float ph = std::fmod(t * 0.55f + static_cast<float>(i) * 0.5f, 1.0f);
            draw_.ring(x, y + 6.0f, 46.0f + ph * 62.0f, main.withAlpha((1.0f - ph) * 0.35f * pulse),
                       1.8f + (1.0f - ph) * 1.4f);
        }

        // ---- 环绕碎晶：内外两圈，反向旋转 ----
        for (int i = 0; i < 6; ++i) {
            const float ang = t * 1.05f + static_cast<float>(i) * 1.0472f;
            const float r = 84.0f + std::sin(t * 1.6f + static_cast<float>(i)) * 5.0f;
            draw_.square(x + std::cos(ang) * r, y - 6.0f + std::sin(ang) * r * 0.62f,
                         6.5f, ang, main.withAlpha(0.85f));
        }
        for (int i = 0; i < 3; ++i) {
            const float ang = -t * 1.7f + static_cast<float>(i) * 2.094f;
            draw_.square(x + std::cos(ang) * 54.0f, y - 6.0f + std::sin(ang) * 34.0f,
                         4.0f, ang, pal::WHITE.withAlpha(0.75f));
        }

        // 无敌护罩：塔还在时水晶被保护，必须让玩家一眼看懂
        if (s.invulnerable) {
            draw_.ring(x, y, 78.0f, main.withAlpha(0.28f * pulse), 2.5f);
            for (int i = 0; i < 6; ++i) {
                const float ang = -t * 0.8f + static_cast<float>(i) * 1.047f;
                draw_.circle(x + std::cos(ang) * 78.0f, y + std::sin(ang) * 78.0f, 3.5f,
                             main.withAlpha(0.8f));
            }
        }
    }

    if (s.hitFlash > 0.01f) {
        draw_.circle(x, y - (s.kind == UnitKind::Tower ? 60.0f : 0.0f), 50.0f,
                     pal::WHITE.withAlpha(0.26f * s.hitFlash));
    }
}

// -----------------------------------------------------------------------------
//  弹道
// -----------------------------------------------------------------------------
void World::drawProjectiles() {
    for (const auto& p : projectiles_) {
        const Vec2 dir = p.vel.normalized();
        const float len = 16.0f * p.visual + 10.0f;
        draw_.line(p.pos.x - dir.x * len, p.pos.y - dir.y * len,
                   p.pos.x, p.pos.y, p.color.withAlpha(0.55f), 4.0f * p.visual);
        draw_.glow(p.pos.x, p.pos.y, p.radius * 3.2f, p.color.withAlpha(0.45f));
        draw_.circle(p.pos.x, p.pos.y, p.radius * 0.72f, p.color);
        draw_.circle(p.pos.x, p.pos.y, p.radius * 0.36f, pal::WHITE);
    }
}

// -----------------------------------------------------------------------------
//  粒子
// -----------------------------------------------------------------------------
void World::drawParticles() {
    for (const auto& p : particles_) {
        const float k = clampf(p.life / std::max(p.maxLife, 0.01f), 0.0f, 1.0f);
        const float size = p.size * (0.30f + 0.55f * k) * 0.78f;
        if (p.kind > 0.5f) {
            draw_.line(p.pos.x, p.pos.y,
                       p.pos.x - p.vel.x * 0.02f, p.pos.y - p.vel.y * 0.02f,
                       p.color.withAlpha(p.color.a * k), size * 0.8f);
        } else {
            draw_.circle(p.pos.x, p.pos.y, size, p.color.withAlpha(p.color.a * k * 0.78f));
        }
    }
}

// -----------------------------------------------------------------------------
//  血条
// -----------------------------------------------------------------------------
void World::drawHealthBars() {
    const float V = vySign();     // 血条永远挂在头顶，镜像视角里也一样
    for (size_t i = 0; i < units_.size(); ++i) {
        const Unit& u = *units_[i];
        if (!u.isAlive()) continue;
        if (u.kind == UnitKind::Base) continue;    // 水晶血量在顶部 HUD 展示
        if (!visibleAt(i)) continue;               // 迷雾里的敌人连血条都不能露
        // 屏幕外的单位不画血条（同样按可视世界 y 裁剪，两端通用）
        if (u.pos.y < camY_ - 200.0f || u.pos.y > camY_ + viewH_ + 200.0f) continue;
        draw_.setLocalAnchor(u.pos.x, u.pos.y);

        const BarSpec spec = barSpecOf(u);
        const float x = u.pos.x - spec.w * 0.5f;
        const float y = u.pos.y + V * (-u.radius - spec.dy);
        const float pct = u.hpPct();
        const Color team = teamColor(u.team);

        // 底槽
        draw_.roundRect(x - 1.5f, y + V * (-1.5f), spec.w + 3.0f, spec.h + 3.0f,
                        spec.h * 0.5f + 1.5f, Color(0.02f, 0.04f, 0.06f, 0.75f));
        // 血量
        if (pct > 0.0f) {
            draw_.roundRect(x, y, std::max(spec.w * pct, spec.h), spec.h,
                            spec.h * 0.5f, team);
            // 顶部高光
            draw_.roundRect(x + 1.0f, y + V * 0.8f, std::max(spec.w * pct - 2.0f, spec.h * 0.5f),
                            spec.h * 0.36f, spec.h * 0.18f, pal::WHITE.withAlpha(0.28f));
        }

        // 英雄的血条上叠加护盾段
        if (u.kind == UnitKind::Hero) {
            const Hero& h = static_cast<const Hero&>(u);
            if (h.shield > 0.001f) {
                const float shieldPct = clampf(h.shield / std::max(u.maxHp, 1.0f), 0.0f, 0.6f);
                draw_.roundRect(x + spec.w * pct, y + V * (-2.0f),
                                std::max(spec.w * shieldPct, 3.0f), spec.h * 0.55f,
                                spec.h * 0.3f, pal::GOLD.withAlpha(0.9f));
            }
            // 等级格：金框里直接写数字（1~15），不再是一个空黄块。
            // 用飘字通道画常驻数字：World 每帧重新压入，life 恒等于 maxLife，
            // 所以既不上浮也不淡出，比 7 段笔画在手机上更清楚。
            const float bw = 22.0f, bh = 17.0f;
            const float bx = x - bw - 3.0f;
            const float by = y - 4.0f;
            draw_.roundRect(bx, by, bw, bh, 4.0f, Color(0.05f, 0.07f, 0.10f, 0.92f));
            draw_.roundRect(bx + 1.0f, by + 1.0f, bw - 2.0f, bh - 2.0f, 3.2f,
                            pal::GOLD.withAlpha(0.95f));
            const int lv = std::max(1, std::min(15, h.level));
            draw_.text(bx + bw * 0.5f, by + bh * 0.5f, static_cast<float>(lv),
                       Color(0.16f, 0.10f, 0.02f, 1.0f), 0.46f, 0);
        }
        draw_.clearLocalAnchor();
    }
    draw_.clearLocalAnchor();
}

// -----------------------------------------------------------------------------
//  屏幕空间图层：小地图
//  地图变大之后，玩家必须知道"现在在哪、兵线到哪了、野怪还在不在"，
//  所以这里用一个不跟随摄像机的独立绘制列表画一条竖版小地图。
// -----------------------------------------------------------------------------
void World::buildUi() {
    ui_.clear();
    drawMinimap();
}

void World::drawMinimap() {
    const float vh = viewH_;

    // 竖版小地图贴在左上角（王者荣耀的经典位置），
    // 之前放在屏幕中部会正好压住兵线，挡视野。
    const float h = std::min(vh * 0.30f, 300.0f);
    const float w = h * (world_cfg::WORLD_W / world_cfg::WORLD_H);
    const float x = 12.0f;
    // 上沿由前端回传（`_vr_set_minimap_top`）：队友栏是 CSS 固定像素，
    // 而小地图是 view 坐标，窄屏上两者比例不同，写死任何一个值都会被压住。
    const float y = minimapTop_;

    // 红方视角是 180° 镜像，小地图必须跟着翻：否则主画面从下往上推进，
    // 小地图却显示"自己在上、敌人在下"，方向完全对不上。
    const bool flip = viewFlipped();
    auto mx = [&](float wx) {
        return x + (flip ? world_cfg::WORLD_W - wx : wx) / world_cfg::WORLD_W * w;
    };
    auto my = [&](float wy) {
        return y + (flip ? world_cfg::WORLD_H - wy : wy) / world_cfg::WORLD_H * h;
    };

    // 外框 + 底图：暗色地图上要够亮才看得清
    ui_.roundRect(x - 7.0f, y - 7.0f, w + 14.0f, h + 14.0f, 12.0f,
                  Color(0.38f, 0.48f, 0.58f, 0.55f));
    ui_.roundRect(x - 5.0f, y - 5.0f, w + 10.0f, h + 10.0f, 10.0f,
                  Color(0.04f, 0.07f, 0.11f, 0.92f));
    ui_.roundRect(x, y, w, h, 6.0f, Color(0.14f, 0.20f, 0.27f, 1.0f));

    // 兵线（多路 + 弯道）：按路中心折线画，宽度等于兵线宽
    {
        const float lanePxW = (world_cfg::LANE_HALF_W * 2.0f) / world_cfg::WORLD_W * w;
        const float r = lanePxW * 0.5f;
        const int   steps = 16;
        const float y0w = world_cfg::RED_BASE_Y;
        const float y1w = world_cfg::BLUE_BASE_Y;
        for (int lane = 0; lane < laneCount_; ++lane) {
            float prevX = mx(laneCurveX(lane, y0w));
            float prevY = my(y0w);
            ui_.circle(prevX, prevY, r, Color(0.31f, 0.38f, 0.46f, 1.0f));
            for (int k = 1; k <= steps; ++k) {
                const float wy = y0w + (y1w - y0w) * static_cast<float>(k) / steps;
                const float nx = mx(laneCurveX(lane, wy));
                const float ny = my(wy);
                ui_.line(prevX, prevY, nx, ny, Color(0.31f, 0.38f, 0.46f, 1.0f), lanePxW);
                ui_.circle(nx, ny, r, Color(0.31f, 0.38f, 0.46f, 1.0f));   // 补折线拐角的缺口
                prevX = nx; prevY = ny;
            }
        }
    }

    // 河道：镜像后两个端点的先后会反过来，必须先排好序再画矩形
    {
        float ry0 = my(map_cfg::RIVER_Y0);
        float ry1 = my(map_cfg::RIVER_Y1);
        if (ry0 > ry1) std::swap(ry0, ry1);
        ui_.rect(x, ry0, w, ry1 - ry0, Color(0.14f, 0.38f, 0.54f, 1.0f));
    }

    // 可穿越墙体（小地图上画成短灰条）
    for (int i = 0; i < map_cfg::WALL_COUNT; ++i) {
        if (!wallActive_[i]) continue;
        const map_cfg::WallDef& wl = map_cfg::kWalls[i];
        const float wx0 = mx(wl.x), wy0 = my(wl.y);
        const float wx1 = mx(wl.x + wl.w), wy1 = my(wl.y + wl.h);
        ui_.rect(std::min(wx0, wx1), std::min(wy0, wy1),
                 std::max(1.6f, std::fabs(wx1 - wx0)), std::max(1.6f, std::fabs(wy1 - wy0)),
                 Color(0.55f, 0.58f, 0.66f, 0.95f));
    }

    // 草丛
    for (int i = 0; i < map_cfg::BUSH_COUNT; ++i) {
        const map_cfg::BushDef& b = map_cfg::kBushes[i];
        ui_.ellipse(mx(b.x), my(b.y), 3.0f, 3.6f, pal::BUSH_HI.withAlpha(0.75f));
    }

    // 塔后血包：绿点表示可捡，灰点表示冷却中
    for (const HealPack& hp : healPacks_) {
        const Structure* tw = towerOfLane(hp.team, hp.lane);
        if (tw == nullptr || !tw->isAlive()) continue;
        const bool ready = hp.cd <= 0.0f;
        const bool mine = (hp.team == viewTeam());
        ui_.circle(mx(hp.pos.x), my(hp.pos.y), 2.0f,
                   ready ? (mine ? pal::NATURE.withAlpha(0.95f)
                                 : Color(1.0f, 0.62f, 0.30f, 0.95f))
                         : Color(0.34f, 0.40f, 0.44f, 0.55f));
    }

    // 野怪营地（不在 = 熄灭；红/蓝 buff 用对应颜色，一眼能看出哪个是增益）
    for (int i = 0; i < map_cfg::CAMP_COUNT; ++i) {
        if (!campActive_[i]) continue;
        const bool up = (campRespawn_[i] <= 0.0f);
        const int kd = map_cfg::kCamps[i].kind;
        Color c = pal::NATURE;
        float rad = 2.6f;
        if (kd == 2) { c = Color::hex(0xFF6A3D); rad = 3.2f; }
        else if (kd == 3) { c = Color::hex(0x5AA8FF); rad = 3.2f; }
        else if (kd == 7) { c = Color::hex(0xF0C05A); }
        else if (kd == 8) { c = Color::hex(0xFF7A3C); rad = 4.6f; }   // 暴君
        else if (kd == 9) { c = Color::hex(0xB06AFF); rad = 4.6f; }   // 主宰
        else if (kd == 10) { c = Color::hex(0x8FA88A); rad = 3.0f; }
        ui_.circle(mx(map_cfg::kCamps[i].x), my(map_cfg::kCamps[i].y), rad,
                   up ? c.withAlpha(0.95f) : c.withAlpha(0.22f));
        // 暴君 / 主宰：外面再套一圈，小地图上优先抢眼
        if (kd == 8 || kd == 9) {
            ui_.ring(mx(map_cfg::kCamps[i].x), my(map_cfg::kCamps[i].y), rad + 2.4f,
                     up ? c.withAlpha(0.75f) : c.withAlpha(0.18f), 1.2f);
        }
    }

    // 防御塔与水晶（高地塔画得比外塔大一圈，水晶最大）
    for (const auto& up : units_) {
        const Unit& u = *up;
        if (!u.isAlive()) continue;
        if (u.kind == UnitKind::Tower) {
            const bool high = static_cast<const Structure&>(u).highTower;
            ui_.square(mx(u.pos.x), my(u.pos.y), high ? 4.2f : 3.4f, 0.785f, teamColor(u.team));
        } else if (u.kind == UnitKind::Base) {
            ui_.square(mx(u.pos.x), my(u.pos.y), 5.4f, 0.785f, teamColor(u.team));
        }
    }
    // 泉水：小地图上一个绿色补给点
    for (int side = 0; side < 2; ++side) {
        if (side == 1 && mode_ == GameMode::Adventure) continue;
        const Vec2 f = fountainPos(side);
        ui_.circle(mx(f.x), my(f.y), 2.6f, Color(0.38f, 0.92f, 0.62f, 0.9f));
    }

    // ---- 视野圈：两个闪现的距离 ----
    // 用己方英雄 / 塔 / 水晶的圈画出"哪里看得见"，玩家就能理解
    // 为什么远处的敌人会突然从小地图上消失。小地图是压扁的，所以用椭圆。
    {
        const float rx = vision_cfg::RADIUS / world_cfg::WORLD_W * w;
        const float ry = vision_cfg::RADIUS / world_cfg::WORLD_H * h;
        for (const auto& up : units_) {
            const Unit& s = *up;
            if (!s.isAlive() || s.team != viewTeam()) continue;
            if (s.kind != UnitKind::Hero && s.kind != UnitKind::Tower &&
                s.kind != UnitKind::Base) continue;
            const float cx = mx(s.pos.x), cy = my(s.pos.y);
            // 5v5 己方 5 个英雄 + 塔的视野圈叠在一起会把小地图糊成一片，
            // 队友点位被自己的圈盖住 = 玩家说的"被队友遮挡"。压低不透明度、
            // 减少虚线点数，只留一个淡淡的轮廓提示。
            ui_.ellipse(cx, cy, rx, ry, Color(0.42f, 0.72f, 1.0f, 0.045f));
            for (int k = 0; k < 12; ++k) {
                const float a = k * (6.28318f / 12.0f);
                ui_.circle(cx + std::cos(a) * rx, cy + std::sin(a) * ry, 0.8f,
                           Color(0.58f, 0.82f, 1.0f, 0.26f));
            }
        }
    }

    // 小兵：视野外的敌方兵线不上图
    for (size_t i = 0; i < units_.size(); ++i) {
        const Unit& u = *units_[i];
        if (!u.isAlive() || u.kind != UnitKind::Minion || u.team == 2) continue;
        if (!visibleAt(i)) continue;
        ui_.circle(mx(u.pos.x), my(u.pos.y), 1.9f, teamColor(u.team));
    }

    // 英雄（自己带白圈）：视野外 / 草丛里的敌人一律不上图
    for (size_t i = 0; i < units_.size(); ++i) {
        const Unit& u = *units_[i];
        if (u.kind != UnitKind::Hero || !u.isAlive()) continue;
        if (!visibleAt(i)) continue;
        const float px = mx(u.pos.x);
        const float py = my(u.pos.y);
        const bool me = (u.team == viewTeam());
        if (me) ui_.ring(px, py, 5.2f, pal::WHITE.withAlpha(0.8f), 1.2f);
        ui_.square(px, py, me ? 3.8f : 3.4f, 0.785f, teamColor(u.team));
    }

    // 当前摄像机取景框：镜像后两个角会左右 / 上下互换，先排序再画
    float vx0 = mx(camX_);
    float vy0 = my(camY_);
    float vx1 = mx(camX_ + viewW_);
    float vy1 = my(camY_ + viewH_);
    if (vx0 > vx1) std::swap(vx0, vx1);
    if (vy0 > vy1) std::swap(vy0, vy1);
    // 红方镜头会略微越过地图上边界，取景框要裁在小地图内，别画到别处
    vx0 = clampf(vx0, x, x + w); vx1 = clampf(vx1, x, x + w);
    vy0 = clampf(vy0, y, y + h); vy1 = clampf(vy1, y, y + h);
    const Color vc = Color(1.0f, 1.0f, 1.0f, 0.45f);
    ui_.line(vx0, vy0, vx1, vy0, vc, 1.4f);
    ui_.line(vx1, vy0, vx1, vy1, vc, 1.4f);
    ui_.line(vx1, vy1, vx0, vy1, vc, 1.4f);
    ui_.line(vx0, vy1, vx0, vy0, vc, 1.4f);
}

} // namespace vr
