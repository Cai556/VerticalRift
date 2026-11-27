// =============================================================================
//  VerticalRift.cpp  ——  竖屏峡谷 · 单文件 C++17（Windows 原生窗口版 / 控制台版）
//
//  网页版（C++17 + Emscripten → WebAssembly）的同源单文件版本：
//  同一套地图坐标、数值曲线、48 个英雄与三个技能名、兵线 / 塔 / 水晶的胜负链路。
//
//  · Windows：默认编成**图形窗口版**（Win32 + GDI，不依赖浏览器与第三方库），
//    有兵线、塔、水晶、小兵、英雄、血条、小地图、技能盘、商店，效果对齐网页版；
//  · 其他平台，或加了 -DVR_CONSOLE_ONLY：编成控制台字符版（ANSI 色块 + 键盘）。
//
//  编译（任选其一）：
//      VS 开发者命令提示符：  cl /std:c++17 /O2 /EHsc VerticalRift.cpp
//                             → 直接得到窗口版 exe（user32/gdi32 已用 #pragma 链接）
//      MinGW / g++ (Windows)：g++ -std=c++17 -O2 VerticalRift.cpp -o VerticalRift.exe ^
//                                 -lgdi32 -luser32 -mwindows
//      Linux / macOS：        g++ -std=c++17 -O2 VerticalRift.cpp -o VerticalRift
//                             （自动走控制台版）
//      Windows 想强制控制台：  cl /std:c++17 /DVR_CONSOLE_ONLY VerticalRift.cpp
//
//  运行：
//      VerticalRift.exe              窗口版：先选英雄（点卡片），再进 5v5 三路
//      VerticalRift.exe --1v1        单路 1v1（--3v3 双路）
//      VerticalRift.exe --shot a.bmp --sec 30    无窗口渲染一帧存 BMP（自检用）
//      VerticalRift（控制台版） --demo 300       无人跑一段打印战况
//
//  操作（窗口版）：
//      W A S D  移动（按住即可）
//      1 2 3    三个技能；有技能点时同一个键 = 加点（大招 4 级解锁）
//      J        手动普攻（不按也会自动普攻）
//      B        泉水处开/关商店，鼠标点卡片或按 1-6 购买
//      R        回城（3 秒引导，移动打断）
//      ESC      退出
// =============================================================================

#if defined(_MSC_VER)
#  define _CRT_SECURE_NO_WARNINGS 1
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#if defined(_WIN32)
#  define NOMINMAX
#  include <conio.h>
#  include <windows.h>
#  include <windowsx.h>
#else
#  include <fcntl.h>
#  include <termios.h>
#  include <unistd.h>
#endif

namespace vr {

// =============================================================================
//  数学
// =============================================================================
struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;

    Vec2() = default;
    Vec2(float px, float py) : x(px), y(py) {}

    Vec2 operator+(const Vec2& o) const { return Vec2(x + o.x, y + o.y); }
    Vec2 operator-(const Vec2& o) const { return Vec2(x - o.x, y - o.y); }
    Vec2 operator*(float s) const { return Vec2(x * s, y * s); }
    Vec2& operator+=(const Vec2& o) { x += o.x; y += o.y; return *this; }
    Vec2& operator-=(const Vec2& o) { x -= o.x; y -= o.y; return *this; }

    float dot(const Vec2& o) const { return x * o.x + y * o.y; }
    float length() const { return std::sqrt(x * x + y * y); }
    Vec2 perp() const { return Vec2(-y, x); }
    Vec2 normalized() const {
        const float l = length();
        return (l < 1e-4f) ? Vec2() : Vec2(x / l, y / l);
    }
};

inline float distance(const Vec2& a, const Vec2& b) { return (a - b).length(); }

// 边路拐弯用三角波（正弦在中点斜率为 0，会让弯道退化成直路）
inline float triWave(float y) {
    float p = std::fmod(y, 1100.0f) / 1100.0f;
    if (p < 0.0f) p += 1.0f;
    return (p < 0.5f) ? (p * 4.0f - 1.0f) : (3.0f - p * 4.0f);
}
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }

// =============================================================================
//  世界常量（与网页版 src/core/Config.h 一致）
// =============================================================================
namespace cfg {
constexpr float kWorldW = 1900.0f;
constexpr float kWorldH = 6000.0f;
constexpr float kBlueBaseY = 5460.0f;      // 蓝方水晶在下方
constexpr float kRedBaseY = 540.0f;        // 红方水晶在上方
constexpr float kBlueTowerY = 4560.0f;     // 蓝方外塔
constexpr float kRedTowerY = 1440.0f;      // 红方外塔
constexpr float kHighTowerOffset = 430.0f; // 高地塔 = BASE ∓ 430（别调回 150，会压水晶）
constexpr float kLaneCenterX = 950.0f;

constexpr float kBaseRadius = 150.0f;
constexpr float kTowerRadius = 46.0f;
constexpr float kMinionRadius = 14.0f;
constexpr float kHeroRadius = 30.0f;

constexpr float kTowerRange = 425.0f, kTowerHp = 4200.0f, kTowerAtk = 150.0f, kTowerAspd = 0.80f;
constexpr float kBaseHp = 9000.0f, kBaseAtk = 120.0f, kBaseRange = 380.0f, kBaseAspd = 0.60f;
constexpr float kMinionHp = 900.0f, kMinionAtk = 42.0f, kMinionRange = 130.0f;
constexpr float kMinionAspd = 1.0f, kMinionSpeed = 210.0f;

constexpr float kFirstWave = 12.0f, kWaveInterval = 30.0f;
constexpr int   kWaveMelee = 3, kWaveRanged = 1;

constexpr int   kMaxLevel = 15, kUltUnlockLevel = 4;
constexpr float kFountainOffset = 250.0f, kFountainRadius = 240.0f;
constexpr float kFountainHpRegen = 0.11f, kFountainMpRegen = 0.18f;
constexpr float kStartGold = 300.0f, kPassiveGold = 1.6f;
constexpr float kMinionKillGold = 34.0f, kHeroKillGold = 200.0f, kTowerKillGold = 350.0f;
constexpr float kRespawnBase = 6.0f, kRespawnPerLevel = 1.6f;
constexpr float kBuyRange = 420.0f;
constexpr float kHeroMaxMana = 320.0f, kHeroManaRegen = 9.0f;

constexpr int   kMaxUnits = 320;
constexpr int   kMaxProjs = 128;
constexpr int   kMaxLanes = 3;
}  // namespace cfg

// 三条路的横向中心与拐弯幅度（边路走三角波，中路过原点斜率为 0 会退化成直路）
static const std::array<float, cfg::kMaxLanes> kLaneCenter = {{300.0f, cfg::kLaneCenterX, 1600.0f}};
static const std::array<float, cfg::kMaxLanes> kLaneAmp = {{130.0f, 0.0f, -130.0f}};

// =============================================================================
//  英雄 / 技能 / 装备数据
// =============================================================================
enum class Kind { Hero, Minion, Tower, Base };
enum class Team { Blue = 0, Red = 1 };
enum class SkillKind { Projectile, Area, Dash, Heal, Shield, Stun, Execute, Haste };

struct SkillDef {
    std::string name;
    SkillKind kind;
    float range;
    float radius;
    float damage;
    float cd;
    float mana;
    float duration;
};

struct HeroDef {
    std::string name;
    std::string role;
    float hp;
    float atk;
    float range;
    float speed;
    bool ranged;
    std::array<SkillDef, 3> skills;
};

static const std::array<HeroDef, 48> kHeroes = {{
    { "剑影", "战士", 3900.0f, 195.0f, 135.0f, 330.0f, false,
      {{ { "破风", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "铁壁", SkillKind::Shield, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
         { "千刃", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "铁卫", "坦克", 4600.0f, 175.0f, 140.0f, 300.0f, false,
      {{ { "盾舞", SkillKind::Stun, 460.0f, 140.0f, 200.0f, 11.0f, 55.0f, 1.2f },
         { "壁垒", SkillKind::Shield, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
         { "冲城", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "夜刃", "刺客", 3050.0f, 245.0f, 125.0f, 355.0f, false,
      {{ { "影袭", SkillKind::Execute, 300.0f, 60.0f, 300.0f, 6.0f, 40.0f, 0.0f },
         { "杀意", SkillKind::Dash, 420.0f, 340.0f, 260.0f, 11.0f, 60.0f, 0.0f },
         { "处决", SkillKind::Execute, 360.0f, 90.0f, 820.0f, 28.0f, 110.0f, 0.0f } }} },
    { "灵珑", "法师", 2950.0f, 230.0f, 400.0f, 315.0f, true,
      {{ { "霜锥", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "幻步", SkillKind::Stun, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
         { "陨星", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "雷咒", "法师", 2950.0f, 230.0f, 400.0f, 315.0f, true,
      {{ { "雷击", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "感电", SkillKind::Stun, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
         { "雷暴", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "羽箭", "射手", 3100.0f, 215.0f, 420.0f, 320.0f, true,
      {{ { "穿云", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "疾风", SkillKind::Haste, 220.0f, 0.0f, 0.0f, 13.0f, 45.0f, 5.0f },
         { "箭雨", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "炮手", "射手", 3100.0f, 215.0f, 420.0f, 320.0f, true,
      {{ { "穿甲", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "装甲", SkillKind::Haste, 220.0f, 0.0f, 0.0f, 13.0f, 45.0f, 5.0f },
         { "轰炸", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "森语", "辅助", 3200.0f, 165.0f, 380.0f, 325.0f, true,
      {{ { "荆棘", SkillKind::Heal, 520.0f, 220.0f, 620.0f, 10.0f, 60.0f, 0.0f },
         { "树皮", SkillKind::Stun, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
         { "生命领域", SkillKind::Shield, 520.0f, 260.0f, 1200.0f, 32.0f, 120.0f, 4.0f } }} },
    { "狂骨", "战士", 3900.0f, 195.0f, 135.0f, 330.0f, false,
      {{ { "血刃", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "嗜血", SkillKind::Shield, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
         { "不死", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "霜灵", "法师", 2950.0f, 230.0f, 400.0f, 315.0f, true,
      {{ { "霜链", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "幻步", SkillKind::Stun, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
         { "极寒", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "岩盾", "坦克", 4600.0f, 175.0f, 140.0f, 300.0f, false,
      {{ { "盾击", SkillKind::Stun, 460.0f, 140.0f, 200.0f, 11.0f, 55.0f, 1.2f },
         { "壁垒", SkillKind::Shield, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
         { "山崩", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "疾风", "射手", 3100.0f, 215.0f, 420.0f, 320.0f, true,
      {{ { "穿云", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "凌风", SkillKind::Haste, 220.0f, 0.0f, 0.0f, 13.0f, 45.0f, 5.0f },
         { "箭雨", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "赤锋", "战士", 3900.0f, 195.0f, 135.0f, 330.0f, false,
      {{ { "火环", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "战意", SkillKind::Shield, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
         { "烈焰突进", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "裂空", "战士", 3900.0f, 195.0f, 135.0f, 330.0f, false,
      {{ { "裂空斩", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "断岳", SkillKind::Shield, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
         { "剑刃风暴", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "铁牙", "战士", 3900.0f, 195.0f, 135.0f, 330.0f, false,
      {{ { "狂牙", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "硬化", SkillKind::Shield, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
         { "崩山撞", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "玄甲", "坦克", 4600.0f, 175.0f, 140.0f, 300.0f, false,
      {{ { "铁壁", SkillKind::Stun, 460.0f, 140.0f, 200.0f, 11.0f, 55.0f, 1.2f },
         { "旋盾", SkillKind::Shield, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
         { "震岳击", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "沼心", "坦克", 4600.0f, 175.0f, 140.0f, 300.0f, false,
      {{ { "泥沼", SkillKind::Stun, 460.0f, 140.0f, 200.0f, 11.0f, 55.0f, 1.2f },
         { "泥甲", SkillKind::Shield, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
         { "沼泽禁锢", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "巨像", "坦克", 4600.0f, 175.0f, 140.0f, 300.0f, false,
      {{ { "巨力横扫", SkillKind::Stun, 460.0f, 140.0f, 200.0f, 11.0f, 55.0f, 1.2f },
         { "震地", SkillKind::Shield, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
         { "蛮冲", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "影狐", "刺客", 3050.0f, 245.0f, 125.0f, 355.0f, false,
      {{ { "影袭", SkillKind::Execute, 300.0f, 60.0f, 300.0f, 6.0f, 40.0f, 0.0f },
         { "潜行", SkillKind::Dash, 420.0f, 340.0f, 260.0f, 11.0f, 60.0f, 0.0f },
         { "处决", SkillKind::Execute, 360.0f, 90.0f, 820.0f, 28.0f, 110.0f, 0.0f } }} },
    { "毒蜂", "刺客", 3050.0f, 245.0f, 125.0f, 355.0f, false,
      {{ { "毒针", SkillKind::Execute, 300.0f, 60.0f, 300.0f, 6.0f, 40.0f, 0.0f },
         { "亢奋", SkillKind::Dash, 420.0f, 340.0f, 260.0f, 11.0f, 60.0f, 0.0f },
         { "蜂毒", SkillKind::Execute, 360.0f, 90.0f, 820.0f, 28.0f, 110.0f, 0.0f } }} },
    { "雪鸦", "刺客", 3050.0f, 245.0f, 125.0f, 355.0f, false,
      {{ { "幻步", SkillKind::Execute, 300.0f, 60.0f, 300.0f, 6.0f, 40.0f, 0.0f },
         { "雪隐", SkillKind::Dash, 420.0f, 340.0f, 260.0f, 11.0f, 60.0f, 0.0f },
         { "收魂", SkillKind::Execute, 360.0f, 90.0f, 820.0f, 28.0f, 110.0f, 0.0f } }} },
    { "鬼刃", "刺客", 3050.0f, 245.0f, 125.0f, 355.0f, false,
      {{ { "夺魂斩", SkillKind::Execute, 300.0f, 60.0f, 300.0f, 6.0f, 40.0f, 0.0f },
         { "嗜战", SkillKind::Dash, 420.0f, 340.0f, 260.0f, 11.0f, 60.0f, 0.0f },
         { "连斩", SkillKind::Execute, 360.0f, 90.0f, 820.0f, 28.0f, 110.0f, 0.0f } }} },
    { "星语", "法师", 2950.0f, 230.0f, 400.0f, 315.0f, true,
      {{ { "星辰链", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "星火", SkillKind::Stun, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
         { "陨星", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "幽烛", "法师", 2950.0f, 230.0f, 400.0f, 315.0f, true,
      {{ { "烛焰", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "烛罩", SkillKind::Stun, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
         { "焚夜", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "鹰眼", "射手", 3100.0f, 215.0f, 420.0f, 320.0f, true,
      {{ { "狙击", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "凝神", SkillKind::Haste, 220.0f, 0.0f, 0.0f, 13.0f, 45.0f, 5.0f },
         { "箭雨", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "火铳", "射手", 3100.0f, 215.0f, 420.0f, 320.0f, true,
      {{ { "重弹", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "铁膛", SkillKind::Haste, 220.0f, 0.0f, 0.0f, 13.0f, 45.0f, 5.0f },
         { "覆盖轰击", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "灵歌", "辅助", 3200.0f, 165.0f, 380.0f, 325.0f, true,
      {{ { "音波", SkillKind::Heal, 520.0f, 220.0f, 620.0f, 10.0f, 60.0f, 0.0f },
         { "战歌", SkillKind::Stun, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
         { "生命和弦", SkillKind::Shield, 520.0f, 260.0f, 1200.0f, 32.0f, 120.0f, 4.0f } }} },
    { "清泉", "辅助", 3200.0f, 165.0f, 380.0f, 325.0f, true,
      {{ { "水箭", SkillKind::Heal, 520.0f, 220.0f, 620.0f, 10.0f, 60.0f, 0.0f },
         { "涌泉", SkillKind::Stun, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
         { "潮汐守护", SkillKind::Shield, 520.0f, 260.0f, 1200.0f, 32.0f, 120.0f, 4.0f } }} },
    { "月祭", "辅助", 3200.0f, 165.0f, 380.0f, 325.0f, true,
      {{ { "月链", SkillKind::Heal, 520.0f, 220.0f, 620.0f, 10.0f, 60.0f, 0.0f },
         { "月华", SkillKind::Stun, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
         { "月泉", SkillKind::Shield, 520.0f, 260.0f, 1200.0f, 32.0f, 120.0f, 4.0f } }} },
    { "藤语", "辅助", 3200.0f, 165.0f, 380.0f, 325.0f, true,
      {{ { "藤鞭", SkillKind::Heal, 520.0f, 220.0f, 620.0f, 10.0f, 60.0f, 0.0f },
         { "回春", SkillKind::Stun, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
         { "生长结界", SkillKind::Shield, 520.0f, 260.0f, 1200.0f, 32.0f, 120.0f, 4.0f } }} },
    { "破军", "战士", 3900.0f, 195.0f, 135.0f, 330.0f, false,
      {{ { "破阵", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "斩将", SkillKind::Shield, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
         { "破军突", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "苍狼", "战士", 3900.0f, 195.0f, 135.0f, 330.0f, false,
      {{ { "狼突", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "狂猎", SkillKind::Shield, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
         { "狼群撕咬", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "铁槊", "战士", 3900.0f, 195.0f, 135.0f, 330.0f, false,
      {{ { "长槊", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "槊盾", SkillKind::Shield, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
         { "槊扫", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "磐石", "坦克", 4600.0f, 175.0f, 140.0f, 300.0f, false,
      {{ { "磐石击", SkillKind::Stun, 460.0f, 140.0f, 200.0f, 11.0f, 55.0f, 1.2f },
         { "岩壁", SkillKind::Shield, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
         { "石破", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "玄武", "坦克", 4600.0f, 175.0f, 140.0f, 300.0f, false,
      {{ { "龟甲", SkillKind::Stun, 460.0f, 140.0f, 200.0f, 11.0f, 55.0f, 1.2f },
         { "旋甲", SkillKind::Shield, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
         { "玄武震", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "铁城", "坦克", 4600.0f, 175.0f, 140.0f, 300.0f, false,
      {{ { "城壁扫", SkillKind::Stun, 460.0f, 140.0f, 200.0f, 11.0f, 55.0f, 1.2f },
         { "城门", SkillKind::Shield, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
         { "城墙震", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "无影", "刺客", 3050.0f, 245.0f, 125.0f, 355.0f, false,
      {{ { "无影刺", SkillKind::Execute, 300.0f, 60.0f, 300.0f, 6.0f, 40.0f, 0.0f },
         { "潜行", SkillKind::Dash, 420.0f, 340.0f, 260.0f, 11.0f, 60.0f, 0.0f },
         { "影杀", SkillKind::Execute, 360.0f, 90.0f, 820.0f, 28.0f, 110.0f, 0.0f } }} },
    { "残月", "刺客", 3050.0f, 245.0f, 125.0f, 355.0f, false,
      {{ { "月刃", SkillKind::Execute, 300.0f, 60.0f, 300.0f, 6.0f, 40.0f, 0.0f },
         { "杀意", SkillKind::Dash, 420.0f, 340.0f, 260.0f, 11.0f, 60.0f, 0.0f },
         { "月轮斩", SkillKind::Execute, 360.0f, 90.0f, 820.0f, 28.0f, 110.0f, 0.0f } }} },
    { "夜枭", "刺客", 3050.0f, 245.0f, 125.0f, 355.0f, false,
      {{ { "夜行", SkillKind::Execute, 300.0f, 60.0f, 300.0f, 6.0f, 40.0f, 0.0f },
         { "振翅", SkillKind::Dash, 420.0f, 340.0f, 260.0f, 11.0f, 60.0f, 0.0f },
         { "枭首", SkillKind::Execute, 360.0f, 90.0f, 820.0f, 28.0f, 110.0f, 0.0f } }} },
    { "流萤", "法师", 2950.0f, 230.0f, 400.0f, 315.0f, true,
      {{ { "流火", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "瞬萤", SkillKind::Stun, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
         { "萤火雨", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "织梦", "法师", 2950.0f, 230.0f, 400.0f, 315.0f, true,
      {{ { "梦链", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "梦罩", SkillKind::Stun, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
         { "梦魇", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "紫电", "法师", 2950.0f, 230.0f, 400.0f, 315.0f, true,
      {{ { "紫电", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "电感", SkillKind::Stun, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
         { "雷云", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "惊弦", "射手", 3100.0f, 215.0f, 420.0f, 320.0f, true,
      {{ { "惊弦", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "凝神", SkillKind::Haste, 220.0f, 0.0f, 0.0f, 13.0f, 45.0f, 5.0f },
         { "弦雨", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "逐月", "射手", 3100.0f, 215.0f, 420.0f, 320.0f, true,
      {{ { "月矢", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "踏月", SkillKind::Haste, 220.0f, 0.0f, 0.0f, 13.0f, 45.0f, 5.0f },
         { "月落", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "穿杨", "射手", 3100.0f, 215.0f, 420.0f, 320.0f, true,
      {{ { "穿杨", SkillKind::Projectile, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
         { "屏息", SkillKind::Haste, 220.0f, 0.0f, 0.0f, 13.0f, 45.0f, 5.0f },
         { "箭幕", SkillKind::Area, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } }} },
    { "吟风", "辅助", 3200.0f, 165.0f, 380.0f, 325.0f, true,
      {{ { "风刃", SkillKind::Heal, 520.0f, 220.0f, 620.0f, 10.0f, 60.0f, 0.0f },
         { "战歌", SkillKind::Stun, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
         { "风铃", SkillKind::Shield, 520.0f, 260.0f, 1200.0f, 32.0f, 120.0f, 4.0f } }} },
    { "灵犀", "辅助", 3200.0f, 165.0f, 380.0f, 325.0f, true,
      {{ { "犀光", SkillKind::Heal, 520.0f, 220.0f, 620.0f, 10.0f, 60.0f, 0.0f },
         { "回春", SkillKind::Stun, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
         { "心犀", SkillKind::Shield, 520.0f, 260.0f, 1200.0f, 32.0f, 120.0f, 4.0f } }} },
    { "甘露", "辅助", 3200.0f, 165.0f, 380.0f, 325.0f, true,
      {{ { "露滴", SkillKind::Heal, 520.0f, 220.0f, 620.0f, 10.0f, 60.0f, 0.0f },
         { "甘露罩", SkillKind::Stun, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
         { "甘霖", SkillKind::Shield, 520.0f, 260.0f, 1200.0f, 32.0f, 120.0f, 4.0f } }} },
}};

struct ItemDef {
    std::string name;
    float price;
    float atk;
    float hp;
};

static const std::array<ItemDef, 6> kItems = {{
    {"铁剑", 250.0f, 30.0f, 0.0f},
    {"护腕", 260.0f, 0.0f, 260.0f},
    {"长剑", 600.0f, 70.0f, 0.0f},
    {"重铠", 650.0f, 0.0f, 520.0f},
    {"巨斧", 1250.0f, 150.0f, 200.0f},
    {"不灭铠", 1300.0f, 0.0f, 1100.0f},
}};

class World;

// =============================================================================
//  终端（ANSI 颜色 + 非阻塞按键）
// =============================================================================
class Console {
public:
    static void init() {
#if defined(_WIN32)
        out_ = GetStdHandle(STD_OUTPUT_HANDLE);
        DWORD mode = 0;
        GetConsoleMode(out_, &mode);
        SetConsoleMode(out_, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING | ENABLE_PROCESSED_OUTPUT);
#else
        termios t{};
        tcgetattr(STDIN_FILENO, &old_);
        t = old_;
        t.c_lflag &= static_cast<tcflag_t>(~(ICANON | ECHO));
        t.c_cc[VMIN] = 0;
        t.c_cc[VTIME] = 0;
        tcsetattr(STDIN_FILENO, TCSANOW, &t);
        raw_ = true;
        fcntl(STDIN_FILENO, F_SETFL, fcntl(STDIN_FILENO, F_GETFL) | O_NONBLOCK);
#endif
    }

    static void restore() {
#if !defined(_WIN32)
        if (raw_) tcsetattr(STDIN_FILENO, TCSANOW, &old_);
#endif
        std::printf("\x1b[0m\n");
    }

    static void clear() { std::printf("\x1b[2J\x1b[H"); }
    static void home() { std::printf("\x1b[H"); }

    static int key() {
#if defined(_WIN32)
        return _kbhit() ? _getch() : 0;
#else
        unsigned char c = 0;
        return (::read(STDIN_FILENO, &c, 1) == 1) ? static_cast<int>(c) : 0;
#endif
    }

    static void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

    static void color(int r, int g, int b) { std::printf("\x1b[38;2;%d;%d;%dm", r, g, b); }
    static void reset() { std::printf("\x1b[0m"); }

private:
#if defined(_WIN32)
    static inline HANDLE out_ = nullptr;
#else
    static inline termios old_{};
    static inline bool raw_ = false;
#endif
};

// =============================================================================
//  单位基类：位置 / 血量 / 攻击 / 半径，Update 交给子类
// =============================================================================
class Unit {
public:
    Unit(Kind k, Team t, Vec2 p) : kind_(k), team_(t), pos_(p) {}
    virtual ~Unit() = default;

    virtual void update(World& w, float dt) = 0;

    Kind kind() const { return kind_; }
    Team team() const { return team_; }
    bool alive() const { return alive_; }
    Vec2 pos() const { return pos_; }
    float hp() const { return hp_; }
    float maxHp() const { return maxHp_; }
    float radius() const { return radius_; }
    int lane() const { return lane_; }

    Team enemyTeam() const { return team_ == Team::Blue ? Team::Red : Team::Blue; }

protected:
    friend class World;

    void faceTo(Vec2 target) {
        const Vec2 d = (target - pos_).normalized();
        if (d.length() > 0.01f) face_ = d;
    }
    float moveSpeed() const {
        float s = speed_;
        if (slowTimer_ > 0.0f) s *= 0.6f;
        if (hasteTimer_ > 0.0f) s *= 1.35f;
        return s;
    }

    Kind kind_;
    Team team_;
    Vec2 pos_;
    Vec2 face_{0.0f, -1.0f};
    bool alive_ = true;
    int lane_ = 1;

    float hp_ = 100.0f, maxHp_ = 100.0f, shield_ = 0.0f;
    float atk_ = 0.0f, range_ = 0.0f, aspd_ = 1.0f, speed_ = 0.0f, radius_ = 20.0f;
    float atkTimer_ = 0.0f, stunTimer_ = 0.0f, slowTimer_ = 0.0f, hasteTimer_ = 0.0f;
    float hitFlash_ = 0.0f;
    bool ranged_ = false;
};

// =============================================================================
//  英雄
// =============================================================================
class Hero final : public Unit {
public:
    Hero(Team t, Vec2 p, int heroIdx, int lane, bool isPlayer)
        : Unit(Kind::Hero, t, p), heroIdx_(heroIdx), isPlayer_(isPlayer) {
        const HeroDef& d = def();
        lane_ = lane;
        maxHp_ = hp_ = d.hp;
        atk_ = d.atk;
        range_ = d.range;
        speed_ = d.speed;
        ranged_ = d.ranged;
        radius_ = cfg::kHeroRadius;
        mana_ = maxMana_ = cfg::kHeroMaxMana;
        gold_ = cfg::kStartGold;
        bounty_ = cfg::kHeroKillGold;
        face_ = Vec2(0.0f, t == Team::Blue ? -1.0f : 1.0f);
    }

    void update(World& w, float dt) override;

    const HeroDef& def() const { return kHeroes[static_cast<size_t>(heroIdx_)]; }
    int heroIdx() const { return heroIdx_; }
    bool isPlayer() const { return isPlayer_; }
    int level() const { return level_; }
    float gold() const { return gold_; }
    float mana() const { return mana_; }
    float maxMana() const { return maxMana_; }
    float xp() const { return xp_; }
    int kills() const { return kills_; }
    int deaths() const { return deaths_; }
    int items() const { return items_; }
    int skillRank(int i) const { return skillRank_[i]; }
    int skillPoints() const { return skillPoints_; }
    float skillCd(int i) const { return skillCd_[i]; }
    float recallChannel() const { return recall_; }

    static float xpNeeded(int level) { return 90.0f + 30.0f * static_cast<float>(level - 1); }

    void castSkill(World& w, int idx, Vec2 aim);
    void moveBy(Vec2 dir, float dt);       // 输入驱动的移动（会打断回城）
    void basicAttack(World& w);            // 手动普攻（不按也会自动普攻）
    void startRecall() { if (recall_ <= 0.0f) recall_ = 3.0f; }
    bool hasItem(int id) const { return (itemMask_ & (1 << id)) != 0; }
    void upgradeSkill(int idx);
    bool canUpgrade(int idx) const;
    bool buyItem(int id);
    void gainXp(float amount);
    void recalcStats();

private:
    friend class World;

    int heroIdx_;
    bool isPlayer_;
    int level_ = 1;
    int skillRank_[3] = {0, 0, 0};
    int skillPoints_ = 1;
    int items_ = 0;
    int itemMask_ = 0;
    int kills_ = 0, deaths_ = 0;
    float gold_ = 0.0f, xp_ = 0.0f;
    float mana_ = 0.0f, maxMana_ = cfg::kHeroMaxMana;
    float skillCd_[3] = {0.0f, 0.0f, 0.0f};
    float recall_ = 0.0f;
    float respawn_ = 0.0f;
    float bounty_ = cfg::kHeroKillGold;
};

// =============================================================================
//  小兵
// =============================================================================
class Minion final : public Unit {
public:
    explicit Minion(Team t, Vec2 p, int lane, bool ranged)
        : Unit(Kind::Minion, t, p) {
        lane_ = lane;
        ranged_ = ranged;
        radius_ = cfg::kMinionRadius;
        maxHp_ = hp_ = cfg::kMinionHp * (ranged ? 0.8f : 1.0f);
        atk_ = cfg::kMinionAtk * (ranged ? 1.15f : 1.0f);
        range_ = ranged ? 260.0f : cfg::kMinionRange;
        speed_ = cfg::kMinionSpeed;
        aspd_ = cfg::kMinionAspd;
        face_ = Vec2(0.0f, t == Team::Blue ? -1.0f : 1.0f);
    }

    void update(World& w, float dt) override;

private:
    friend class World;
};

// =============================================================================
//  建筑（外塔 / 高地塔 / 水晶）
// =============================================================================
class Structure final : public Unit {
public:
    Structure(Kind k, Team t, Vec2 p, float hp, float radius, float atk, float range,
              float aspd, int lane, bool highTower)
        : Unit(k, t, p) {
        lane_ = lane;
        highTower_ = highTower;
        radius_ = radius;
        maxHp_ = hp_ = hp;
        atk_ = atk;
        range_ = range;
        aspd_ = aspd;
        speed_ = 0.0f;
    }

    void update(World& w, float dt) override;
    bool highTower() const { return highTower_; }

private:
    friend class World;
    bool highTower_;
};

// =============================================================================
//  世界
// =============================================================================
struct Projectile {
    bool alive = false;
    Team team = Team::Blue;
    Unit* owner = nullptr;
    Vec2 pos, vel;
    float dmg = 0.0f, life = 0.0f, radius = 10.0f;
};

struct HealPack {
    Vec2 pos;
    Team team = Team::Blue;
    float cd = 0.0f;
};

struct Buildings {
    std::array<Unit*, cfg::kMaxLanes> outerBlue{};
    std::array<Unit*, cfg::kMaxLanes> outerRed{};
    std::array<Unit*, cfg::kMaxLanes> highBlue{};
    std::array<Unit*, cfg::kMaxLanes> highRed{};
    Unit* baseBlue = nullptr;
    Unit* baseRed = nullptr;
};

class World {
public:
    World(int laneCount, int teamSize, int heroPick, bool demoMode = false);

    void update(float dt);
    void render();

    bool finished() const { return state_ != 0; }
    int state() const { return state_; }
    float time() const { return time_; }
    int waveIndex() const { return waveIndex_; }
    float waveTimer() const { return waveTimer_; }
    Hero* player() { return player_; }
    const std::vector<std::unique_ptr<Unit>>& units() const { return units_; }
    const Buildings& buildings() const { return bd_; }
    const std::vector<HealPack>& packs() const { return packs_; }

    void pushLog(const std::string& s);

    // 供单位调用的世界接口
    Unit* findTarget(const Unit& self, float range, bool preferHero) const;
    Unit* nearestEnemy(Team team, Vec2 from, float range) const;
    void applyDamage(Unit* src, Unit* dst, float dmg);
    void addShield(Unit* u, float amount) {
        if (u) u->shield_ = clampf(u->shield_ + amount, 0.0f, u->maxHp_ * 0.8f);
    }
    void applyStun(Unit* u, float duration) {
        if (u) u->stunTimer_ = std::max(u->stunTimer_, duration);
    }
    void fireProjectile(Unit* owner, Vec2 from, Vec2 target, float speed, float dmg, float radius);
    void moveToward(Unit& u, Vec2 goal, float dt);
    Vec2 fountainPos(Team t) const;

    float laneX(int lane, float y) const;
    int laneSlot(int lane) const;

private:
    void buildMap();
    void spawnWave();
    void updateAI(float dt);
    void updateProjectiles(float dt);
    void updateFountain(float dt);
    void updatePacks(float dt);
    void updateWaves(float dt);
    void separate();
    void compact();

    bool baseInvulnerable(const Unit& base) const;
    void aiHero(Hero& h, float dt);
    void renderHud();
    void renderMap();

    std::vector<std::unique_ptr<Unit>> units_;
    std::vector<Projectile> projs_;
    std::vector<HealPack> packs_;
    Buildings bd_;

    int laneCount_ = 3;
    int teamSize_ = 5;
    int heroPick_ = 0;
    int state_ = 0;              // 0 进行中 1 蓝胜 2 红胜
    float time_ = 0.0f;
    float waveTimer_ = cfg::kFirstWave;
    int waveIndex_ = 0;
    Hero* player_ = nullptr;
    bool demoMode_ = false;

    std::vector<std::string> log_;
    std::vector<float> logT_;
};

// -----------------------------------------------------------------------------
//  Hero：计时器、成长、血包、移动
// -----------------------------------------------------------------------------
void Hero::update(World& w, float dt) {
    // 阵亡：等复活
    if (!alive_) {
        respawn_ -= dt;
        if (respawn_ <= 0.0f) {
            alive_ = true;
            hp_ = maxHp_;
            mana_ = maxMana_;
            pos_ = w.fountainPos(team_);
            respawn_ = 0.0f;
            if (isPlayer_) w.pushLog("已复活，回到泉水");
        }
        return;
    }

    for (int i = 0; i < 3; ++i) {
        if (skillCd_[i] > 0.0f) skillCd_[i] = std::max(0.0f, skillCd_[i] - dt);
    }
    if (atkTimer_ > 0.0f) atkTimer_ -= dt;
    if (stunTimer_ > 0.0f) stunTimer_ = std::max(0.0f, stunTimer_ - dt);
    if (slowTimer_ > 0.0f) slowTimer_ = std::max(0.0f, slowTimer_ - dt);
    if (hasteTimer_ > 0.0f) hasteTimer_ = std::max(0.0f, hasteTimer_ - dt);
    if (hitFlash_ > 0.0f) hitFlash_ = std::max(0.0f, hitFlash_ - dt * 3.0f);
    if (mana_ < maxMana_) mana_ = std::min(maxMana_, mana_ + cfg::kHeroManaRegen * dt);
    gold_ += cfg::kPassiveGold * dt;

    // 回城引导（被移动打断由输入侧处理）
    if (recall_ > 0.0f) {
        recall_ -= dt;
        if (recall_ <= 0.0f) {
            recall_ = 0.0f;
            pos_ = w.fountainPos(team_);
        }
        return;
    }

    if (stunTimer_ > 0.0f) return;

    // 自动普攻：优先英雄，其次小兵，最后建筑
    if (atkTimer_ <= 0.0f) {
        if (Unit* t = w.findTarget(*this, range_, true)) {
            atkTimer_ = 1.0f / aspd_;
            faceTo(t->pos());
            if (ranged_) {
                w.fireProjectile(this, pos_, t->pos(), 950.0f, atk_, 12.0f);
            } else {
                w.applyDamage(this, t, atk_);
            }
        }
    }

}

void Hero::moveBy(Vec2 dir, float dt) {
    const Vec2 d = dir.normalized();
    if (d.length() < 0.01f) return;
    pos_ += d * (moveSpeed() * dt);
    pos_.x = clampf(pos_.x, 30.0f, cfg::kWorldW - 30.0f);
    pos_.y = clampf(pos_.y, 30.0f, cfg::kWorldH - 30.0f);
    face_ = d;
    recall_ = 0.0f;
}

void Hero::basicAttack(World& w) {
    if (atkTimer_ > 0.0f) return;
    Unit* t = w.findTarget(*this, range_, true);
    if (!t) return;
    atkTimer_ = 1.0f / aspd_;
    faceTo(t->pos());
    if (ranged_) w.fireProjectile(this, pos_, t->pos(), 1000.0f, atk_, 12.0f);
    else w.applyDamage(this, t, atk_);
}

void Hero::recalcStats() {
    const HeroDef& d = def();
    float itemAtk = 0.0f, itemHp = 0.0f;
    for (int i = 0; i < 6; ++i) {
        if (itemMask_ & (1 << i)) {
            itemAtk += kItems[static_cast<size_t>(i)].atk;
            itemHp += kItems[static_cast<size_t>(i)].hp;
        }
    }
    atk_ = d.atk + itemAtk + static_cast<float>(level_ - 1) * 9.0f;
    maxHp_ = d.hp + itemHp + static_cast<float>(level_ - 1) * 120.0f;
    if (hp_ > maxHp_) hp_ = maxHp_;
}

bool Hero::canUpgrade(int idx) const {
    if (idx < 0 || idx > 2) return false;
    if (skillPoints_ <= 0) return false;
    if (skillRank_[idx] >= (idx == 2 ? 3 : 5)) return false;
    if (idx == 2 && level_ < cfg::kUltUnlockLevel) return false;
    return true;
}

void Hero::upgradeSkill(int idx) {
    if (!canUpgrade(idx)) return;
    skillRank_[idx]++;
    skillPoints_--;
}

bool Hero::buyItem(int id) {
    if (id < 0 || id >= 6) return false;
    if (itemMask_ & (1 << id)) return false;
    if (items_ >= 6) return false;
    if (gold_ < kItems[static_cast<size_t>(id)].price) return false;
    gold_ -= kItems[static_cast<size_t>(id)].price;
    itemMask_ |= (1 << id);
    items_++;
    recalcStats();
    return true;
}

void Hero::gainXp(float amount) {
    if (level_ >= cfg::kMaxLevel) return;
    xp_ += amount;
    while (level_ < cfg::kMaxLevel && xp_ >= xpNeeded(level_)) {
        xp_ -= xpNeeded(level_);
        level_++;
        skillPoints_++;
        recalcStats();
        hp_ = maxHp_;
        mana_ = maxMana_;
    }
}

void Hero::castSkill(World& w, int idx, Vec2 aim) {
    if (idx < 0 || idx > 2) return;
    if (skillRank_[idx] <= 0) return;
    if (idx == 2 && level_ < cfg::kUltUnlockLevel) return;
    if (skillCd_[idx] > 0.0f) return;

    const SkillDef& sk = def().skills[static_cast<size_t>(idx)];
    if (mana_ < sk.mana) return;

    mana_ -= sk.mana;
    skillCd_[idx] = sk.cd;
    recall_ = 0.0f;

    switch (sk.kind) {
        case SkillKind::Projectile:
            w.fireProjectile(this, pos_ + aim.normalized() * 24.0f, aim, 900.0f,
                             sk.damage + atk_ * 0.6f, sk.radius);
            break;

        case SkillKind::Area: {
            const float dmg = sk.damage + atk_ * 0.8f;
            for (const auto& up : w.units()) {
                Unit* o = up.get();
                if (!o->alive() || o->team() == team_) continue;
                if (distance(o->pos(), aim) <= sk.radius + o->radius()) w.applyDamage(this, o, dmg);
            }
            break;
        }

        case SkillKind::Dash: {
            const Vec2 dir = (aim - pos_).normalized();
            pos_ = pos_ + dir * sk.radius;
            pos_.x = clampf(pos_.x, 40.0f, cfg::kWorldW - 40.0f);
            pos_.y = clampf(pos_.y, 40.0f, cfg::kWorldH - 40.0f);
            for (const auto& up : w.units()) {
                Unit* o = up.get();
                if (!o->alive() || o->team() == team_) continue;
                if (distance(o->pos(), pos_) <= 120.0f + o->radius())
                    w.applyDamage(this, o, sk.damage + atk_ * 0.5f);
            }
            break;
        }

        case SkillKind::Heal:
            for (const auto& up : w.units()) {
                Unit* o = up.get();
                if (!o->alive() || o->team() != team_ || o->kind() != Kind::Hero) continue;
                Hero* ally = static_cast<Hero*>(o);
                if (distance(ally->pos(), pos_) <= sk.radius)
                    ally->hp_ = clampf(ally->hp_ + sk.damage, 0.0f, ally->maxHp_);
            }
            break;

        case SkillKind::Shield:
            for (const auto& up : w.units()) {
                Unit* o = up.get();
                if (!o->alive() || o->team() != team_ || o->kind() != Kind::Hero) continue;
                if (distance(o->pos(), pos_) <= sk.radius) w.addShield(o, sk.damage);
            }
            break;

        case SkillKind::Stun:
            if (Unit* t = w.findTarget(*this, sk.range, true)) {
                w.applyDamage(this, t, sk.damage + atk_ * 0.4f);
                w.applyStun(t, sk.duration);
            }
            break;

        case SkillKind::Execute:
            if (Unit* t = w.findTarget(*this, sk.range, true)) {
                const float missing = 1.0f - clampf(t->hp() / t->maxHp(), 0.0f, 1.0f);
                w.applyDamage(this, t, (sk.damage + atk_ * 0.7f) * (1.0f + missing * 0.8f));
            }
            break;

        case SkillKind::Haste:
            hasteTimer_ = sk.duration;
            break;
    }
}

// -----------------------------------------------------------------------------
//  Minion
// -----------------------------------------------------------------------------
void Minion::update(World& w, float dt) {
    if (!alive_) return;
    if (atkTimer_ > 0.0f) atkTimer_ -= dt;
    if (slowTimer_ > 0.0f) slowTimer_ = std::max(0.0f, slowTimer_ - dt);
    if (stunTimer_ > 0.0f) {
        stunTimer_ = std::max(0.0f, stunTimer_ - dt);
        return;
    }

    if (Unit* t = w.findTarget(*this, range_, false)) {
        if (atkTimer_ <= 0.0f) {
            atkTimer_ = 1.0f / aspd_;
            faceTo(t->pos());
            if (ranged_)
                w.fireProjectile(this, pos_, t->pos(), 700.0f, atk_, 10.0f);
            else
                w.applyDamage(this, t, atk_);
        }
        return;
    }

    const float goalY = (team_ == Team::Blue) ? (cfg::kRedBaseY + 60.0f)
                                              : (cfg::kBlueBaseY - 60.0f);
    Vec2 goal;
    const float dBase = (team_ == Team::Blue) ? std::fabs(pos_.y - cfg::kRedBaseY)
                                              : std::fabs(pos_.y - cfg::kBlueBaseY);
    if (dBase < 950.0f) {
        Unit* base = (team_ == Team::Blue) ? w.buildings().baseRed : w.buildings().baseBlue;
        goal = base ? base->pos() : Vec2(cfg::kLaneCenterX, goalY);
    } else {
        goal = Vec2(w.laneX(lane_, goalY), goalY);
    }
    w.moveToward(*this, goal, dt);
}

// -----------------------------------------------------------------------------
//  Structure
// -----------------------------------------------------------------------------
void Structure::update(World& w, float dt) {
    if (!alive_) return;
    if (atkTimer_ > 0.0f) atkTimer_ -= dt;
    Unit* t = w.findTarget(*this, range_, false);
    if (!t) return;
    if (atkTimer_ <= 0.0f) {
        atkTimer_ = 1.0f / aspd_;
        w.fireProjectile(this, pos_, t->pos(), 800.0f, atk_, 14.0f);
    }
}

// =============================================================================
//  World 实现
// =============================================================================
World::World(int laneCount, int teamSize, int heroPick, bool demoMode)
    : laneCount_(laneCount), teamSize_(teamSize), heroPick_(heroPick), demoMode_(demoMode) {
    buildMap();
    pushLog("对局开始：推掉对面水晶获胜（高地塔全灭后水晶才可打）");
}

int World::laneSlot(int lane) const {
    if (laneCount_ <= 1) return 1;           // 单路走中路
    if (laneCount_ == 2) return (lane <= 0) ? 0 : 2;
    return (lane < 0) ? 0 : (lane > 2 ? 2 : lane);
}

float World::laneX(int lane, float y) const {
    const int slot = laneSlot(lane);
    float x = kLaneCenter[static_cast<size_t>(slot)] +
              kLaneAmp[static_cast<size_t>(slot)] * triWave(y);
    // 靠近任一方基地时向中央水晶收拢，否则边路兵会沿着平行线走远
    const float dBlue = std::fabs(y - cfg::kBlueBaseY);
    const float dRed = std::fabs(y - cfg::kRedBaseY);
    const float d = std::min(dBlue, dRed);
    if (d < 900.0f) {
        const float t = 1.0f - d / 900.0f;
        x = lerpf(x, cfg::kLaneCenterX, t * t);
    }
    return x;
}

Vec2 World::fountainPos(Team t) const {
    return Vec2(cfg::kLaneCenterX, t == Team::Blue ? (cfg::kBlueBaseY + cfg::kFountainOffset)
                                                   : (cfg::kRedBaseY - cfg::kFountainOffset));
}

void World::buildMap() {
    for (auto& p : bd_.outerBlue) p = nullptr;
    for (auto& p : bd_.outerRed) p = nullptr;
    for (auto& p : bd_.highBlue) p = nullptr;
    for (auto& p : bd_.highRed) p = nullptr;

    for (int lane = 0; lane < laneCount_; ++lane) {
        const float by = cfg::kBlueTowerY, ry = cfg::kRedTowerY;
        auto outerB = std::make_unique<Structure>(Kind::Tower, Team::Blue, Vec2(laneX(lane, by), by),
                                                  cfg::kTowerHp, cfg::kTowerRadius, cfg::kTowerAtk,
                                                  cfg::kTowerRange, cfg::kTowerAspd, lane, false);
        bd_.outerBlue[static_cast<size_t>(lane)] = outerB.get();
        units_.push_back(std::move(outerB));

        auto outerR = std::make_unique<Structure>(Kind::Tower, Team::Red, Vec2(laneX(lane, ry), ry),
                                                  cfg::kTowerHp, cfg::kTowerRadius, cfg::kTowerAtk,
                                                  cfg::kTowerRange, cfg::kTowerAspd, lane, false);
        bd_.outerRed[static_cast<size_t>(lane)] = outerR.get();
        units_.push_back(std::move(outerR));

        const float bhy = cfg::kBlueBaseY - cfg::kHighTowerOffset;
        auto highB = std::make_unique<Structure>(Kind::Tower, Team::Blue, Vec2(laneX(lane, bhy), bhy),
                                                 cfg::kTowerHp * 1.45f, cfg::kTowerRadius * 1.18f,
                                                 cfg::kTowerAtk * 1.18f, cfg::kTowerRange + 24.0f,
                                                 cfg::kTowerAspd, lane, true);
        bd_.highBlue[static_cast<size_t>(lane)] = highB.get();
        units_.push_back(std::move(highB));

        const float rhy = cfg::kRedBaseY + cfg::kHighTowerOffset;
        auto highR = std::make_unique<Structure>(Kind::Tower, Team::Red, Vec2(laneX(lane, rhy), rhy),
                                                 cfg::kTowerHp * 1.45f, cfg::kTowerRadius * 1.18f,
                                                 cfg::kTowerAtk * 1.18f, cfg::kTowerRange + 24.0f,
                                                 cfg::kTowerAspd, lane, true);
        bd_.highRed[static_cast<size_t>(lane)] = highR.get();
        units_.push_back(std::move(highR));
    }

    {
        auto baseB = std::make_unique<Structure>(Kind::Base, Team::Blue,
                                                 Vec2(cfg::kLaneCenterX, cfg::kBlueBaseY),
                                                 cfg::kBaseHp, cfg::kBaseRadius * 1.35f,
                                                 cfg::kBaseAtk, cfg::kBaseRange, cfg::kBaseAspd, 1, false);
        bd_.baseBlue = baseB.get();
        units_.push_back(std::move(baseB));

        auto baseR = std::make_unique<Structure>(Kind::Base, Team::Red,
                                                 Vec2(cfg::kLaneCenterX, cfg::kRedBaseY),
                                                 cfg::kBaseHp, cfg::kBaseRadius * 1.35f,
                                                 cfg::kBaseAtk, cfg::kBaseRange, cfg::kBaseAspd, 1, false);
        bd_.baseRed = baseR.get();
        units_.push_back(std::move(baseR));
    }

    // 塔后血包
    for (int lane = 0; lane < laneCount_; ++lane) {
        const float by = cfg::kBlueTowerY + 130.0f;
        const float ry = cfg::kRedTowerY - 130.0f;
        packs_.push_back(HealPack{Vec2(laneX(lane, by), by), Team::Blue, 0.0f});
        packs_.push_back(HealPack{Vec2(laneX(lane, ry), ry), Team::Red, 0.0f});
    }

    // 玩家：中路；队友与对手按路分配
    {
        // 出生点放在泉水里（水晶后方），别站在水晶上
        const Vec2 homeB = fountainPos(Team::Blue);
        Hero* p = new Hero(Team::Blue, Vec2(homeB.x, homeB.y - 30.0f), heroPick_, 1, true);
        player_ = p;
        units_.emplace_back(p);

        for (int i = 1; i < teamSize_; ++i) {
            const int li = i % laneCount_;
            const float ox = static_cast<float>((i % 3) - 1) * 70.0f;
            const float oy = static_cast<float>(i / 3) * 60.0f;
            units_.push_back(std::make_unique<Hero>(
                Team::Blue, Vec2(homeB.x + ox, homeB.y - 30.0f + oy),
                (heroPick_ + i) % static_cast<int>(kHeroes.size()), li, false));
        }
        const Vec2 homeR = fountainPos(Team::Red);
        for (int i = 0; i < teamSize_; ++i) {
            const int li = i % laneCount_;
            const float ox = static_cast<float>((i % 3) - 1) * 70.0f;
            const float oy = static_cast<float>(i / 3) * 60.0f;
            units_.push_back(std::make_unique<Hero>(
                Team::Red, Vec2(homeR.x + ox, homeR.y + 30.0f - oy),
                (heroPick_ + 2 + i) % static_cast<int>(kHeroes.size()), li, false));
        }
    }
}

void World::pushLog(const std::string& s) {
    if (s.empty()) return;
    log_.insert(log_.begin(), s);
    logT_.insert(logT_.begin(), time_);
    if (log_.size() > 5) { log_.pop_back(); logT_.pop_back(); }
}

Unit* World::findTarget(const Unit& self, float range, bool preferHero) const {
    Unit* best = nullptr;
    float bestScore = 1e9f;
    for (const auto& up : units_) {
        Unit* u = up.get();
        if (!u->alive_ || u->team_ == self.team_) continue;
        const float d = distance(self.pos_, u->pos_) - u->radius_;
        if (d > range) continue;
        float score = d;
        if (preferHero && u->kind_ == Kind::Hero) score -= 120.0f;
        if (u->kind_ == Kind::Minion) score -= 40.0f;
        if (u->kind_ == Kind::Tower) score += 60.0f;
        if (u->kind_ == Kind::Base) score += 200.0f;
        if (score < bestScore) { bestScore = score; best = u; }
    }
    return best;
}

Unit* World::nearestEnemy(Team team, Vec2 from, float range) const {
    Unit* best = nullptr;
    float bestD = range;
    for (const auto& up : units_) {
        Unit* u = up.get();
        if (!u->alive_ || u->team_ == team) continue;
        const float d = distance(from, u->pos_) - u->radius_;
        if (d < bestD) { bestD = d; best = u; }
    }
    return best;
}

bool World::baseInvulnerable(const Unit& base) const {
    const auto& highs = (base.team_ == Team::Blue) ? bd_.highBlue : bd_.highRed;
    for (Unit* h : highs) {
        if (h && h->alive_) return true;
    }
    return false;
}

void World::applyDamage(Unit* src, Unit* dst, float dmg) {
    if (!dst || !dst->alive_) return;
    if (dst->kind_ == Kind::Base && baseInvulnerable(*dst)) return;

    if (dst->shield_ > 0.0f) {
        const float absorb = std::min(dmg, dst->shield_);
        dst->shield_ -= absorb;
        dmg -= absorb;
    }
    dst->hp_ -= dmg;
    dst->hitFlash_ = 1.0f;
    if (dst->hp_ > 0.0f) return;

    dst->hp_ = 0.0f;
    dst->alive_ = false;

    switch (dst->kind_) {
        case Kind::Hero: {
            Hero* h = static_cast<Hero*>(dst);
            h->deaths_++;
            h->respawn_ = cfg::kRespawnBase + cfg::kRespawnPerLevel * static_cast<float>(h->level_);
            h->recall_ = 0.0f;
            if (src && src->kind_ == Kind::Hero) {
                Hero* k = static_cast<Hero*>(src);
                const float bounty = h->bounty_;
                k->kills_++;
                k->gold_ += bounty;
                k->bounty_ = clampf(k->bounty_ + 24.0f, 60.0f, 380.0f);
                h->bounty_ = clampf(h->bounty_ * 0.72f, 60.0f, 380.0f);
                k->gainXp(120.0f + 12.0f * static_cast<float>(h->level_));
                if (k->isPlayer_ || h->isPlayer_) {
                    char buf[128];
                    std::snprintf(buf, sizeof(buf), "%s 击杀 %s  +%d 金",
                                  k->def().name.c_str(), h->def().name.c_str(),
                                  static_cast<int>(bounty));
                    pushLog(buf);
                }
            }
            if (h->isPlayer_) pushLog("你被击杀了，等待复活…");
            break;
        }

        case Kind::Minion:
            if (src && src->kind_ == Kind::Hero) {
                Hero* k = static_cast<Hero*>(src);
                k->gold_ += cfg::kMinionKillGold;
                k->gainXp(34.0f);
            }
            break;

        case Kind::Tower: {
            Structure* s = static_cast<Structure*>(dst);
            if (s->lane_ >= 0 && s->lane_ < cfg::kMaxLanes) {
                auto& arr = s->highTower_
                                ? (s->team_ == Team::Blue ? bd_.highBlue : bd_.highRed)
                                : (s->team_ == Team::Blue ? bd_.outerBlue : bd_.outerRed);
                arr[static_cast<size_t>(s->lane_)] = nullptr;
            }
            if (src && src->kind_ == Kind::Hero) {
                Hero* k = static_cast<Hero*>(src);
                k->gold_ += cfg::kTowerKillGold;
                k->gainXp(90.0f);
            }
            pushLog(s->team_ == Team::Blue ? "蓝方防御塔被摧毁" : "红方防御塔被摧毁");
            break;
        }

        case Kind::Base:
            state_ = (dst->team_ == Team::Blue) ? 2 : 1;
            pushLog(dst->team_ == Team::Blue ? "蓝方水晶被摧毁，红方获胜"
                                             : "红方水晶被摧毁，蓝方获胜");
            break;
    }
}

void World::fireProjectile(Unit* owner, Vec2 from, Vec2 target, float speed, float dmg, float radius) {
    if (!owner) return;
    for (auto& p : projs_) {
        if (p.alive) continue;
        p.alive = true;
        p.team = owner->team_;
        p.owner = owner;
        p.pos = from;
        p.vel = (target - from).normalized() * speed;
        p.dmg = dmg;
        p.radius = radius;
        p.life = 1.6f;
        return;
    }
    Projectile p;
    p.alive = true;
    p.team = owner->team_;
    p.owner = owner;
    p.pos = from;
    p.vel = (target - from).normalized() * speed;
    p.dmg = dmg;
    p.radius = radius;
    p.life = 1.6f;
    projs_.push_back(p);
}

void World::moveToward(Unit& u, Vec2 goal, float dt) {
    const Vec2 dir = (goal - u.pos_).normalized();
    if (dir.length() < 0.01f) return;
    u.pos_ += dir * (u.moveSpeed() * dt);
    u.pos_.x = clampf(u.pos_.x, 30.0f, cfg::kWorldW - 30.0f);
    u.pos_.y = clampf(u.pos_.y, 30.0f, cfg::kWorldH - 30.0f);
    u.face_ = dir;
}

void World::spawnWave() {
    waveIndex_++;
    for (int t = 0; t < 2; ++t) {
        const Team team = (t == 0) ? Team::Blue : Team::Red;
        for (int lane = 0; lane < laneCount_; ++lane) {
            const float baseY = (team == Team::Blue) ? (cfg::kBlueBaseY - 120.0f)
                                                     : (cfg::kRedBaseY + 120.0f);
            const float dirY = (team == Team::Blue) ? -1.0f : 1.0f;
            for (int k = 0; k < cfg::kWaveMelee + cfg::kWaveRanged; ++k) {
                if (units_.size() >= static_cast<size_t>(cfg::kMaxUnits)) return;
                const bool ranged = (k >= cfg::kWaveMelee);
                units_.push_back(std::make_unique<Minion>(
                    team,
                    Vec2(laneX(lane, baseY) + static_cast<float>(k - 1) * 34.0f,
                         baseY + dirY * static_cast<float>(k) * 26.0f),
                    lane, ranged));
            }
        }
    }
}

void World::updateProjectiles(float dt) {
    for (auto& p : projs_) {
        if (!p.alive) continue;
        p.pos += p.vel * dt;
        p.life -= dt;
        if (p.life <= 0.0f) { p.alive = false; continue; }
        for (const auto& up : units_) {
            Unit* o = up.get();
            if (!o->alive_ || o->team_ == p.team) continue;
            if (distance(p.pos, o->pos_) <= o->radius_ + p.radius) {
                applyDamage(p.owner, o, p.dmg);
                p.alive = false;
                break;
            }
        }
    }
}

void World::updateFountain(float dt) {
    for (const auto& up : units_) {
        Unit* u = up.get();
        if (!u->alive_ || u->kind_ != Kind::Hero) continue;
        if (distance(u->pos_, fountainPos(u->team_)) <= cfg::kFountainRadius) {
            u->hp_ = clampf(u->hp_ + u->maxHp_ * cfg::kFountainHpRegen * dt, 0.0f, u->maxHp_);
            Hero* h = static_cast<Hero*>(u);
            h->mana_ = clampf(h->mana_ + h->maxMana_ * cfg::kFountainMpRegen * dt, 0.0f, h->maxMana_);
        }
    }
}

void World::updatePacks(float dt) {
    for (auto& pk : packs_) {
        if (pk.cd > 0.0f) { pk.cd -= dt; continue; }
        for (const auto& up : units_) {
            Unit* u = up.get();
            if (!u->alive_ || u->kind_ != Kind::Hero) continue;
            if (distance(u->pos_, pk.pos) > 46.0f) continue;
            if (pk.team == u->team_ && u->hp_ > u->maxHp_ * 0.98f) continue;  // 满血不浪费自家的
            Hero* h = static_cast<Hero*>(u);
            h->hp_ = clampf(h->hp_ + h->maxHp_ * 0.32f, 0.0f, h->maxHp_);
            h->mana_ = clampf(h->mana_ + h->maxMana_ * 0.32f, 0.0f, h->maxMana_);
            pk.cd = 70.0f;
            if (h->isPlayer_) pushLog(pk.team == h->team_ ? "拾取自家血包" : "抢到敌方血包");
            break;
        }
    }
}

void World::updateWaves(float dt) {
    waveTimer_ -= dt;
    if (waveTimer_ > 0.0f) return;
    waveTimer_ = cfg::kWaveInterval;
    spawnWave();
}

void World::separate() {
    for (size_t i = 0; i < units_.size(); ++i) {
        Unit* a = units_[i].get();
        if (!a->alive_ || a->kind_ == Kind::Tower || a->kind_ == Kind::Base) continue;
        for (size_t j = i + 1; j < units_.size(); ++j) {
            Unit* b = units_[j].get();
            if (!b->alive_ || b->kind_ == Kind::Tower || b->kind_ == Kind::Base) continue;
            Vec2 d = a->pos_ - b->pos_;
            const float minD = a->radius_ + b->radius_;
            const float dist = d.length();
            if (dist >= minD || dist <= 0.001f) continue;

            const Vec2 n = d * (1.0f / dist);
            const float push = (minD - dist) * 0.5f;
            const bool aHero = (a->kind_ == Kind::Hero);
            const bool bHero = (b->kind_ == Kind::Hero);

            if (aHero && bHero) continue;                 // 英雄之间不互相挤
            if (aHero) { b->pos_ -= n * push; continue; }
            if (bHero) { a->pos_ += n * push; continue; }

            if (a->team_ == b->team_) {
                // 友军挡路：小兵沿切向让开，避免整波兵被顶死
                const Vec2 t = n.perp();
                const float sgn = (t.dot(Vec2(0.0f, a->team_ == Team::Blue ? -1.0f : 1.0f)) >= 0.0f)
                                      ? 1.0f : -1.0f;
                a->pos_ += t * (push * 0.9f * sgn) + n * (push * 0.25f);
                b->pos_ -= n * (push * 0.25f);
            } else {
                a->pos_ += n * push;
                b->pos_ -= n * push;
            }
        }
    }
}

void World::compact() {
    units_.erase(std::remove_if(units_.begin(), units_.end(),
                                [this](const std::unique_ptr<Unit>& u) {
                                    return u->kind_ == Kind::Minion && !u->alive_;
                                }),
                 units_.end());
}

void World::update(float dt) {
    if (state_ != 0) return;
    time_ += dt;

    for (const auto& up : units_) {
        if (up->alive_) up->update(*this, dt);
    }

    updateAI(dt);
    updateProjectiles(dt);
    updateFountain(dt);
    updatePacks(dt);
    updateWaves(dt);
    separate();
    compact();
}

// -----------------------------------------------------------------------------
//  AI：残血回泉水 / 打架 / 推进，顺便自动加点出装
// -----------------------------------------------------------------------------
void World::aiHero(Hero& h, float dt) {
    if (!h.alive_) return;
    const HeroDef& d = h.def();
    const Vec2 home = fountainPos(h.team_);
    (void)dt;

    if (h.gold_ > 620.0f) {
        for (int id = 5; id >= 0; --id) {
            if (!(h.itemMask_ & (1 << id)) && h.gold_ >= kItems[static_cast<size_t>(id)].price) {
                h.buyItem(id);
                break;
            }
        }
    }
    while (h.skillPoints_ > 0) {
        if (h.canUpgrade(2) && (h.level_ >= 6 || h.skillRank_[2] == 0)) h.upgradeSkill(2);
        else if (h.canUpgrade(0)) h.upgradeSkill(0);
        else if (h.canUpgrade(1)) h.upgradeSkill(1);
        else break;
    }

    if (h.stunTimer_ > 0.0f) return;

    if (h.hp_ < h.maxHp_ * 0.3f) {                    // 残血回泉水
        if (distance(h.pos_, home) > cfg::kFountainRadius * 0.5f) moveToward(h, home, dt);
        return;
    }

    // 血量不满就别站在敌方塔下：先退出射程再打，否则开局就被塔打死
    if (h.hp_ < h.maxHp_ * 0.8f) {
        for (const auto& up : units_) {
            Unit* o = up.get();
            if (o->kind_ != Kind::Tower || o->team_ == h.team_ || !o->alive_) continue;
            if (distance(h.pos_, o->pos_) < cfg::kTowerRange - 20.0f) {
                h.moveBy((h.pos_ - o->pos_).normalized(), dt);
                return;
            }
        }
    }

    if (Unit* t = nearestEnemy(h.team_, h.pos_, 620.0f)) {
        const float dist = distance(h.pos_, t->pos()) - t->radius();
        if (dist > h.range_ * 0.9f) {
            moveToward(h, t->pos(), dt);
        } else if (h.atkTimer_ <= 0.0f) {
            h.atkTimer_ = 1.0f / h.aspd_;
            h.faceTo(t->pos());
            if (h.ranged_) fireProjectile(&h, h.pos_, t->pos(), 950.0f, h.atk_, 12.0f);
            else applyDamage(&h, t, h.atk_);
        }
        if (h.skillRank_[2] > 0 && dist < d.skills[2].range) h.castSkill(*this, 2, t->pos());
        else if (h.skillRank_[0] > 0 && dist < d.skills[0].range) h.castSkill(*this, 0, t->pos());
        return;
    }

    const float pushY = (h.team_ == Team::Blue) ? (cfg::kRedTowerY + 160.0f)
                                                : (cfg::kBlueTowerY - 160.0f);
    const Vec2 goal(laneX(h.lane_, pushY), pushY);
    if (distance(h.pos_, goal) > 60.0f) moveToward(h, goal, dt);
}

void World::updateAI(float dt) {
    for (const auto& up : units_) {
        if (up->kind_ != Kind::Hero || !up->alive_) continue;
        Hero* h = static_cast<Hero*>(up.get());
        if (h->isPlayer_ && !demoMode_) continue;   // 演示模式下玩家也交给 AI，5v5 才公平
        aiHero(*h, dt);
    }
}

// -----------------------------------------------------------------------------
//  渲染
// -----------------------------------------------------------------------------
void World::render() {
    renderHud();
    renderMap();
    std::fflush(stdout);
}

void World::renderHud() {
    Hero* p = player_;
    if (!p) return;
    Console::home();
    std::printf(" VerticalRift · C++ 控制台版   %02d:%02d   第 %d 波",
                static_cast<int>(time_ / 60.0f), static_cast<int>(std::fmod(time_, 60.0f)),
                waveIndex_);
    if (state_ == 0 && waveIndex_ == 0)
        std::printf("（下一波 %d 秒）", static_cast<int>(std::ceil(waveTimer_)));
    std::printf("   (WASD 移动 / 1-3 技能 / B 商店 / R 回城)\x1b[K\n");

    const HeroDef& d = p->def();
    std::printf(" %s · %s  Lv.%d  金 %d   K/D %d/%d\x1b[K\n", d.name.c_str(), d.role.c_str(),
                p->level_, static_cast<int>(p->gold_), p->kills_, p->deaths_);

    // HP / MP / XP
    auto bar = [](const char* label, float v, float max, int width, int r, int g, int b) {
        const int n = static_cast<int>(clampf(v / (max > 0.0f ? max : 1.0f), 0.0f, 1.0f) *
                                       static_cast<float>(width));
        std::printf("%s[", label);
        Console::color(r, g, b);
        for (int i = 0; i < width; ++i) std::printf(i < n ? "#" : ".");
        Console::reset();
        std::printf("] %4d/%-4d", static_cast<int>(v), static_cast<int>(max));
    };
    std::printf(" ");
    bar("HP", p->hp_ + p->shield_, p->maxHp_, 22, 80, 220, 140);
    std::printf("  ");
    bar("MP", p->mana_, p->maxMana_, 12, 90, 150, 240);
    std::printf("\x1b[K\n ");

    bar("XP", p->xp_, Hero::xpNeeded(p->level_), 22, 220, 190, 80);
    std::printf("  技能点 %d", p->skillPoints_);
    for (int i = 0; i < 3; ++i) {
        const int rank = p->skillRank_[i];
        if (rank <= 0) std::printf("  [%d]未学", i + 1);
        else if (p->skillCd_[i] > 0.0f)
            std::printf("  [%d]%s %.1fs", i + 1, d.skills[static_cast<size_t>(i)].name.c_str(),
                        p->skillCd_[i]);
        else
            std::printf("  [%d]%s %d级", i + 1, d.skills[static_cast<size_t>(i)].name.c_str(), rank);
    }
    std::printf("\x1b[K\n");
}

void World::renderMap() {
    constexpr int kViewW = 46;
    constexpr int kViewH = 18;
    constexpr float kCellX = 42.0f;
    constexpr float kCellY = 62.0f;

    Hero* p = player_;
    const Vec2 cam = p ? p->pos_ : Vec2(cfg::kLaneCenterX, cfg::kBlueBaseY);
    const float x0 = cam.x - static_cast<float>(kViewW) * kCellX * 0.5f;
    const float y0 = cam.y - static_cast<float>(kViewH) * kCellY * 0.55f;

    std::array<std::array<char, kViewW>, kViewH> grid{};
    std::array<std::array<int, kViewW>, kViewH> color{};
    for (auto& row : grid) row.fill(' ');
    for (auto& row : color) row.fill(0);

    // 兵线
    for (int lane = 0; lane < laneCount_; ++lane) {
        for (int r = 0; r < kViewH; ++r) {
            for (int c = 0; c < kViewW; ++c) {
                const Vec2 wp(x0 + (static_cast<float>(c) + 0.5f) * kCellX,
                              y0 + (static_cast<float>(r) + 0.5f) * kCellY);
                if (std::fabs(wp.x - laneX(lane, wp.y)) < 34.0f) {
                    grid[static_cast<size_t>(r)][static_cast<size_t>(c)] = '.';
                    color[static_cast<size_t>(r)][static_cast<size_t>(c)] = 6;
                }
            }
        }
    }

    // 血包
    for (const auto& pk : packs_) {
        if (pk.cd > 0.0f) continue;
        const int c = static_cast<int>((pk.pos.x - x0) / kCellX);
        const int r = static_cast<int>((pk.pos.y - y0) / kCellY);
        if (c < 0 || c >= kViewW || r < 0 || r >= kViewH) continue;
        grid[static_cast<size_t>(r)][static_cast<size_t>(c)] = '+';
        color[static_cast<size_t>(r)][static_cast<size_t>(c)] = (pk.team == Team::Blue) ? 7 : 8;
    }

    // 单位
    for (const auto& up : units_) {
        const Unit* u = up.get();
        if (!u->alive_) continue;
        const int c = static_cast<int>((u->pos_.x - x0) / kCellX);
        const int r = static_cast<int>((u->pos_.y - y0) / kCellY);
        if (c < 0 || c >= kViewW || r < 0 || r >= kViewH) continue;
        char ch = 'm';
        int col = (u->team_ == Team::Blue) ? 1 : 2;
        switch (u->kind_) {
            case Kind::Hero:
                ch = (u == player_) ? '@' : (u->team_ == Team::Blue ? 'H' : 'E');
                if (u == player_) col = 5;
                break;
            case Kind::Minion: ch = u->ranged_ ? 'r' : 'm'; break;
            case Kind::Tower:  ch = 'T'; col = (u->team_ == Team::Blue) ? 3 : 4; break;
            case Kind::Base:   ch = 'B'; col = (u->team_ == Team::Blue) ? 3 : 4; break;
        }
        grid[static_cast<size_t>(r)][static_cast<size_t>(c)] = ch;
        color[static_cast<size_t>(r)][static_cast<size_t>(c)] = col;
    }

    for (int r = 0; r < kViewH; ++r) {
        std::printf(" ");
        int last = -1;
        for (int c = 0; c < kViewW; ++c) {
            const int cc = color[static_cast<size_t>(r)][static_cast<size_t>(c)];
            if (cc != last) {
                switch (cc) {
                    case 1: Console::color(90, 170, 255); break;
                    case 2: Console::color(255, 110, 110); break;
                    case 3: Console::color(120, 200, 255); break;
                    case 4: Console::color(255, 150, 150); break;
                    case 5: Console::color(255, 235, 120); break;
                    case 6: Console::color(70, 90, 110); break;
                    case 7: Console::color(120, 240, 170); break;
                    case 8: Console::color(255, 170, 90); break;
                    default: Console::reset(); break;
                }
                last = cc;
            }
            std::printf("%c", grid[static_cast<size_t>(r)][static_cast<size_t>(c)]);
        }
        Console::reset();
        std::printf("\x1b[K\n");
    }

    for (size_t i = 0; i < log_.size(); ++i) {
        if (time_ - logT_[i] > 8.0f) continue;
        std::printf(" · %s\x1b[K\n", log_[i].c_str());
    }

    int highBlue = 0, highRed = 0;
    for (int i = 0; i < cfg::kMaxLanes; ++i) {
        if (bd_.highBlue[static_cast<size_t>(i)] && bd_.highBlue[static_cast<size_t>(i)]->alive_) highBlue++;
        if (bd_.highRed[static_cast<size_t>(i)] && bd_.highRed[static_cast<size_t>(i)]->alive_) highRed++;
    }
    std::printf(" 高地塔 蓝 %d/3  红 %d/3   水晶 蓝 %d  红 %d\x1b[K\n",
                highBlue, highRed,
                (bd_.baseBlue && bd_.baseBlue->alive_) ? static_cast<int>(bd_.baseBlue->hp_) : 0,
                (bd_.baseRed && bd_.baseRed->alive_) ? static_cast<int>(bd_.baseRed->hp_) : 0);
}

}  // namespace vr

// =============================================================================
//  主程序
// =============================================================================
namespace {

using namespace vr;

int selectHero() {
    const int count = static_cast<int>(kHeroes.size());
    Console::clear();
    std::printf("  ================ 选择英雄 ================\n\n");
    for (int i = 0; i < count; ++i) {
        std::printf("%2d.%-5s %-3s  ", i + 1, kHeroes[static_cast<size_t>(i)].name.c_str(),
                    kHeroes[static_cast<size_t>(i)].role.c_str());
        if (i % 3 == 2) std::printf("\n");
    }
    std::printf("\n  输入编号后回车（直接回车＝随机）：");
    std::fflush(stdout);

    std::string buf;
    for (;;) {
        const int k = Console::key();
        if (k == '\r' || k == '\n') break;
        if (k >= '0' && k <= '9' && buf.size() < 2) {
            buf.push_back(static_cast<char>(k));
            std::printf("%c", k);
            std::fflush(stdout);
        } else if ((k == 127 || k == 8) && !buf.empty()) {
            buf.pop_back();
            std::printf("\b \b");
            std::fflush(stdout);
        }
        Console::sleepMs(10);
    }
    int pick = buf.empty() ? (std::rand() % count) : (std::atoi(buf.c_str()) - 1);
    if (pick < 0 || pick >= count) pick = std::rand() % count;
    std::printf("\n  你选择了：%s（%s）\n", kHeroes[static_cast<size_t>(pick)].name.c_str(),
                kHeroes[static_cast<size_t>(pick)].role.c_str());
    Console::sleepMs(600);
    return pick;
}

int runInteractive(int laneCount, int teamSize, int heroPick) {
    Console::init();
    if (heroPick < 0) heroPick = selectHero();

    World world(laneCount, teamSize, heroPick);
    Console::clear();

    const float dt = 1.0f / 60.0f;
    auto last = std::chrono::steady_clock::now();
    float acc = 0.0f, renderAcc = 0.0f;
    constexpr float kMoveHold = 0.28f;
    float hold[4] = {0, 0, 0, 0};
    Vec2 dir(0.0f, 0.0f);
    int shopOpen = 0;

    while (true) {
        const auto now = std::chrono::steady_clock::now();
        float frame = std::chrono::duration<float>(now - last).count();
        last = now;
        if (frame > 0.25f) frame = 0.25f;

        // ---- 输入 ----
        while (const int key = Console::key()) {
            if (key == 'q' || key == 'Q') { Console::restore(); return 0; }

            Hero* p = world.player();
            if (!p || !p->alive()) continue;

            if (shopOpen) {
                if (key >= '1' && key <= '6') {
                    const int id = key - '1';
                    if (p->buyItem(id)) {
                        char buf[96];
                        std::snprintf(buf, sizeof(buf), "买下 %s（-%.0f 金）",
                                      kItems[static_cast<size_t>(id)].name.c_str(),
                                      kItems[static_cast<size_t>(id)].price);
                        world.pushLog(buf);
                    } else {
                        world.pushLog("买不了：金币不足或已拥有");
                    }
                } else if (key == 'b' || key == 'B' || key == 27) {
                    shopOpen = 0;
                }
                continue;
            }

            switch (key) {
                case 'w': case 'W': dir = Vec2(0.0f, -1.0f); hold[0] = kMoveHold; break;
                case 's': case 'S': dir = Vec2(0.0f, 1.0f);  hold[1] = kMoveHold; break;
                case 'a': case 'A': dir = Vec2(-1.0f, 0.0f); hold[2] = kMoveHold; break;
                case 'd': case 'D': dir = Vec2(1.0f, 0.0f);  hold[3] = kMoveHold; break;
                default: break;
            }

            if (key >= '1' && key <= '3') {
                const int idx = key - '1';
                if (p->canUpgrade(idx)) {
                    p->upgradeSkill(idx);
                    world.pushLog("技能升级");
                } else {
                    Unit* t = world.findTarget(*p, p->def().skills[static_cast<size_t>(idx)].range, true);
                    const Vec2 aim = t ? t->pos() : p->pos() + Vec2(0.0f, p->team() == Team::Blue ? -1.0f : 1.0f);
                    p->castSkill(world, idx, aim);
                }
            }

            if (key == 'j' || key == 'J') p->basicAttack(world);

            if (key == 'b' || key == 'B') {
                if (distance(p->pos(), world.fountainPos(p->team())) <= cfg::kBuyRange) shopOpen = 1;
                else world.pushLog("回泉水才能买装备（按 R 回城）");
            }

            if (key == 'r' || key == 'R') {
                if (p->recallChannel() <= 0.0f) {
                    p->startRecall();
                    world.pushLog("回城引导 3 秒，移动会打断");
                }
            }
        }

        // ---- 移动 ----
        {
            Hero* p = world.player();
            if (p && p->alive()) {
                bool moving = false;
                for (float& h : hold) {
                    if (h > 0.0f) { h -= frame; moving = true; }
                }
                if (moving) p->moveBy(dir, frame);
            }
        }

        // ---- 固定步长推进 ----
        acc += frame;
        while (acc >= dt) {
            world.update(dt);
            acc -= dt;
        }

        renderAcc += frame;
        if (renderAcc >= 0.1f) {
            renderAcc = 0.0f;
            world.render();
            if (shopOpen) {
                Hero* p = world.player();
                if (p) {
                    std::printf(" · 装备商店（按 1-6 购买，B 关闭）  金币 %d\x1b[K\n",
                                static_cast<int>(p->gold()));
                    for (int i = 0; i < 6; ++i) {
                        std::printf("   %d.%s %d%s", i + 1,
                                    kItems[static_cast<size_t>(i)].name.c_str(),
                                    static_cast<int>(kItems[static_cast<size_t>(i)].price),
                                    p->hasItem(i) ? "(已购)" : "");
                        if (i == 2) std::printf("\n");
                    }
                    std::printf("\n   已出装 %d/6\x1b[K\n", p->items());
                    std::fflush(stdout);
                }
            } else {
                std::printf("\x1b[J");     // 关掉商店时把面板残留擦掉
            }
        }

        if (world.finished()) {
            world.render();
            std::printf("\n  对局结束：%s（按任意键退出）\n", world.state() == 1 ? "蓝方胜利" : "红方胜利");
            std::fflush(stdout);
            while (Console::key() == 0) Console::sleepMs(50);
            break;
        }
        Console::sleepMs(8);
    }
    Console::restore();
    return 0;
}

int runDemo(int laneCount, int teamSize, float seconds) {
    World world(laneCount, teamSize, 0, true);
    const float dt = 1.0f / 60.0f;
    float t = 0.0f;
    int lastReport = -1;
    while (t < seconds && !world.finished()) {
        world.update(dt);
        t += dt;
        if (static_cast<int>(t) / 30 > lastReport) {
            lastReport = static_cast<int>(t) / 30;
            int blueMin = 0, redMin = 0, bk = 0, rk = 0;
            for (const auto& up : world.units()) {
                const Unit* u = up.get();
                if (!u->alive()) continue;
                if (u->kind() == Kind::Minion) (u->team() == Team::Blue ? blueMin : redMin)++;
                if (u->kind() == Kind::Hero) {
                    const Hero* h = static_cast<const Hero*>(u);
                    (h->team() == Team::Blue ? bk : rk) += h->kills();
                }
            }
            const auto& b = world.buildings();
            int highB = 0, highR = 0;
            for (int i = 0; i < cfg::kMaxLanes; ++i) {
                if (b.highBlue[static_cast<size_t>(i)] && b.highBlue[static_cast<size_t>(i)]->alive()) highB++;
                if (b.highRed[static_cast<size_t>(i)] && b.highRed[static_cast<size_t>(i)]->alive()) highR++;
            }
            std::printf("[演示 %3d 秒] 小兵 蓝%d 红%d  高地塔 蓝%d 红%d  水晶 蓝%d 红%d  击杀 蓝%d 红%d\n",
                        static_cast<int>(t), blueMin, redMin, highB, highR,
                        (b.baseBlue && b.baseBlue->alive()) ? static_cast<int>(b.baseBlue->hp()) : 0,
                        (b.baseRed && b.baseRed->alive()) ? static_cast<int>(b.baseRed->hp()) : 0,
                        bk, rk);
            std::fflush(stdout);
        }
    }
    std::printf("\n演示结束：状态=%s  时长=%d 秒  单位数=%d\n",
                world.state() == 0 ? "进行中" : (world.state() == 1 ? "蓝方胜" : "红方胜"),
                static_cast<int>(world.time()), static_cast<int>(world.units().size()));
    return 0;
}

}  // namespace

int runConsole(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IOFBF, 1 << 16);
    std::srand(static_cast<unsigned>(std::time(nullptr)));

    int laneCount = 3, teamSize = 5, heroPick = -1;
    int demo = 0;
    float demoSeconds = 300.0f;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--demo") {
            demo = 1;
            if (i + 1 < argc) demoSeconds = static_cast<float>(std::atof(argv[++i]));
            if (demoSeconds <= 0.0f) demoSeconds = 300.0f;
        } else if (arg == "--hero" && i + 1 < argc) {
            heroPick = std::atoi(argv[++i]) - 1;
            if (heroPick < 0 || heroPick >= static_cast<int>(kHeroes.size())) heroPick = -1;
        } else if (arg == "--1v1") { laneCount = 1; teamSize = 1; }
        else if (arg == "--3v3") { laneCount = 2; teamSize = 3; }
        else if (arg == "--help" || arg == "-h") {
            std::printf("VerticalRift · C++ 控制台版\n");
            std::printf("  --hero N       直接选第 N 个英雄（1-%d）\n", static_cast<int>(kHeroes.size()));
            std::printf("  --1v1 / --3v3  切换人数（默认 5v5 三路）\n");
            std::printf("  --demo [秒数]  无人操作跑一段并打印战况\n");
            std::printf("操作：WASD 移动，1/2/3 技能（有点数时为加点），J 普攻，\n");
            std::printf("      B 泉水商店（1-6 购买），R 回城，Q 退出\n");
            return 0;
        }
    }

    if (demo) return runDemo(laneCount, teamSize, demoSeconds);
    return runInteractive(laneCount, teamSize, heroPick);
}

// =============================================================================
//  Win32 + GDI 图形层（仅 Windows，且没有定义 VR_CONSOLE_ONLY 时启用）
//  用同一套 World 数据直接画窗口：兵线、塔、水晶、小兵、英雄、血条、
//  小地图、技能盘、商店，效果对齐网页版；不依赖浏览器，也不需要第三方库。
// =============================================================================
#if defined(_WIN32) && !defined(VR_CONSOLE_ONLY)

#if defined(_MSC_VER)
#  pragma comment(lib, "user32.lib")
#  pragma comment(lib, "gdi32.lib")
#endif

namespace gui {

using namespace vr;

// 需要 <unordered_map>（文件顶部已包含）与 <windowsx.h> 的 GET_X_LPARAM

constexpr int kWinW = 468;          // 竖屏，和手机版比例接近
constexpr int kWinH = 812;
constexpr float kScale = 0.52f;     // 世界单位 → 屏幕像素

HWND    g_hwnd = nullptr;
HDC     g_mem = nullptr;
HBITMAP g_bmp = nullptr;
HFONT   g_font = nullptr;
HFONT   g_fontBig = nullptr;
HFONT   g_fontSm = nullptr;

World*  g_world = nullptr;
int     g_phase = 0;                // 0 = 选英雄, 1 = 对局
int     g_laneCount = 3;
int     g_teamSize = 5;
bool    g_shop = false;
bool    g_quit = false;
Vec2    g_cam{cfg::kLaneCenterX, cfg::kBlueBaseY};
float   g_acc = 0.0f;
double  g_last = 0.0;
int     g_hover = -1;

// ------------------------------ 颜色 ----------------------------------------
const COLORREF C_BG      = RGB(15, 23, 20);
const COLORREF C_GRASS   = RGB(22, 34, 27);
const COLORREF C_LANE    = RGB(56, 68, 80);
const COLORREF C_LANE_HI = RGB(74, 88, 102);
const COLORREF C_BLUE    = RGB(86, 170, 255);
const COLORREF C_BLUE_D  = RGB(32, 74, 120);
const COLORREF C_RED     = RGB(255, 104, 104);
const COLORREF C_RED_D   = RGB(120, 40, 44);
const COLORREF C_GOLD    = RGB(245, 200, 92);
const COLORREF C_WHITE   = RGB(232, 244, 255);
const COLORREF C_DIM     = RGB(120, 138, 158);
const COLORREF C_HP      = RGB(92, 226, 150);
const COLORREF C_MP      = RGB(96, 158, 240);
const COLORREF C_BACK    = RGB(24, 30, 38);
const COLORREF C_PACK_OWN = RGB(120, 240, 170);
const COLORREF C_PACK_FOE = RGB(255, 170, 90);

// ------------------------------ GDI 缓存 ------------------------------------
HBRUSH brushOf(COLORREF c) {
    static std::unordered_map<COLORREF, HBRUSH> cache;
    auto it = cache.find(c);
    if (it != cache.end()) return it->second;
    HBRUSH b = CreateSolidBrush(c);
    cache[c] = b;
    return b;
}

HPEN penOf(COLORREF c, int w) {
    static std::unordered_map<unsigned, HPEN> cache;
    const unsigned key = (static_cast<unsigned>(c) << 8) | static_cast<unsigned>(w & 0xFF);
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    HPEN p = CreatePen(PS_SOLID, w, c);
    cache[key] = p;
    return p;
}

void fillRect(int x, int y, int w, int h, COLORREF c) {
    RECT r{x, y, x + w, y + h};
    FillRect(g_mem, &r, brushOf(c));
}

void fillCircle(int cx, int cy, int r, COLORREF c) {
    HBRUSH b = brushOf(c);
    HBRUSH ob = static_cast<HBRUSH>(SelectObject(g_mem, b));
    HPEN p = penOf(c, 1);
    HPEN op = static_cast<HPEN>(SelectObject(g_mem, p));
    Ellipse(g_mem, cx - r, cy - r, cx + r, cy + r);
    SelectObject(g_mem, ob);
    SelectObject(g_mem, op);
}

void ringCircle(int cx, int cy, int r, COLORREF c, int width) {
    HBRUSH ob = static_cast<HBRUSH>(SelectObject(g_mem, GetStockObject(NULL_BRUSH)));
    HPEN p = penOf(c, width);
    HPEN op = static_cast<HPEN>(SelectObject(g_mem, p));
    Ellipse(g_mem, cx - r, cy - r, cx + r, cy + r);
    SelectObject(g_mem, ob);
    SelectObject(g_mem, op);
}

void lineOf(int x1, int y1, int x2, int y2, COLORREF c, int width) {
    HPEN p = penOf(c, width);
    HPEN op = static_cast<HPEN>(SelectObject(g_mem, p));
    MoveToEx(g_mem, x1, y1, nullptr);
    LineTo(g_mem, x2, y2);
    SelectObject(g_mem, op);
}

void polylineOf(const POINT* pts, int n, COLORREF c, int width) {
    HPEN p = penOf(c, width);
    HPEN op = static_cast<HPEN>(SelectObject(g_mem, p));
    Polyline(g_mem, pts, n);
    SelectObject(g_mem, op);
}

void textOut(int x, int y, const std::string& s, COLORREF c, HFONT f) {
    HFONT of = static_cast<HFONT>(SelectObject(g_mem, f ? f : g_font));
    SetBkMode(g_mem, TRANSPARENT);
    SetTextColor(g_mem, c);
    TextOutA(g_mem, x, y, s.c_str(), static_cast<int>(s.size()));
    SelectObject(g_mem, of);
}

int textWidth(const std::string& s, HFONT f) {
    HFONT of = static_cast<HFONT>(SelectObject(g_mem, f ? f : g_font));
    SIZE sz{};
    GetTextExtentPoint32A(g_mem, s.c_str(), static_cast<int>(s.size()), &sz);
    SelectObject(g_mem, of);
    return sz.cx;
}

void textCenter(int cx, int y, const std::string& s, COLORREF c, HFONT f) {
    textOut(cx - textWidth(s, f) / 2, y, s, c, f);
}

// ------------------------------ 坐标 ----------------------------------------
int sx(float wx) { return static_cast<int>((wx - g_cam.x) * kScale + kWinW * 0.5f); }
int sy(float wy) { return static_cast<int>((wy - g_cam.y) * kScale + kWinH * 0.58f); }

void bar(int x, int y, int w, int h, float pct, COLORREF fg, COLORREF bg) {
    fillRect(x, y, w, h, bg);
    int n = static_cast<int>(clampf(pct, 0.0f, 1.0f) * static_cast<float>(w));
    if (n > 0) fillRect(x, y, n, h, fg);
    // 细边框
    fillRect(x, y, w, 1, RGB(0, 0, 0));
    fillRect(x, y + h - 1, w, 1, RGB(0, 0, 0));
}

// ------------------------------ 选择英雄 ------------------------------------
constexpr int kSelCols = 6;
constexpr int kSelCellW = 72;
constexpr int kSelCellH = 84;
constexpr int kSelX0 = 12;
constexpr int kSelY0 = 86;

int heroTileAt(int mx, int my) {
    if (my < kSelY0) return -1;
    const int col = (mx - kSelX0) / kSelCellW;
    const int row = (my - kSelY0) / kSelCellH;
    if (col < 0 || col >= kSelCols || row < 0) return -1;
    const int idx = row * kSelCols + col;
    if (idx < 0 || idx >= static_cast<int>(kHeroes.size())) return -1;
    // 命中格内才算
    const int ox = kSelX0 + col * kSelCellW;
    const int oy = kSelY0 + row * kSelCellH;
    if (mx > ox + kSelCellW - 6 || my > oy + kSelCellH - 6) return -1;
    return idx;
}

void renderSelect() {
    fillRect(0, 0, kWinW, kWinH, C_BG);
    fillRect(0, 0, kWinW, 66, RGB(20, 28, 36));
    textCenter(kWinW / 2, 14, "竖屏峡谷 · 选择英雄", C_WHITE, g_fontBig);
    textCenter(kWinW / 2, 42, "点一下英雄卡开始对局（5v5 三路）", C_DIM, g_fontSm);

    for (int i = 0; i < static_cast<int>(kHeroes.size()); ++i) {
        const int col = i % kSelCols;
        const int row = i / kSelCols;
        const int x = kSelX0 + col * kSelCellW;
        const int y = kSelY0 + row * kSelCellH;
        const HeroDef& d = kHeroes[static_cast<size_t>(i)];
        const bool hot = (i == g_hover);
        fillRect(x, y, kSelCellW - 6, kSelCellH - 8, hot ? RGB(46, 62, 82) : RGB(30, 40, 52));
        fillRect(x, y, kSelCellW - 6, 3, hot ? C_GOLD : RGB(64, 84, 106));
        textCenter(x + (kSelCellW - 6) / 2, y + 14, d.name, hot ? C_WHITE : RGB(206, 222, 238), g_font);
        textCenter(x + (kSelCellW - 6) / 2, y + 40, d.role, C_DIM, g_fontSm);
        // 职业色条
        COLORREF rc = RGB(120, 150, 180);
        if (d.role == "战士") rc = RGB(220, 140, 90);
        else if (d.role == "坦克") rc = RGB(150, 180, 210);
        else if (d.role == "刺客") rc = RGB(190, 120, 220);
        else if (d.role == "法师") rc = RGB(120, 170, 240);
        else if (d.role == "射手") rc = RGB(240, 190, 110);
        else if (d.role == "辅助") rc = RGB(120, 220, 180);
        fillRect(x + 10, y + 62, kSelCellW - 26, 2, rc);
    }
}

// ------------------------------ 对局渲染 ------------------------------------
void drawWorld() {
    const Hero* p = g_world->player();
    if (p) g_cam = p->pos();

    fillRect(0, 0, kWinW, kWinH, C_GRASS);

    // 三条兵线：沿 laneX 采样画粗线
    for (int lane = 0; lane < g_laneCount; ++lane) {
        POINT pts[64];
        int n = 0;
        for (int i = 0; i < 60; ++i) {
            const float wy = g_cam.y - 900.0f + static_cast<float>(i) * 30.0f;
            pts[n].x = sx(g_world->laneX(lane, wy));
            pts[n].y = sy(wy);
            n++;
        }
        polylineOf(pts, n, RGB(46, 56, 66), 24);
        polylineOf(pts, n, C_LANE, 18);
    }

    // 血包
    for (const auto& pk : g_world->packs()) {
        if (pk.cd > 0.0f) continue;
        const int x = sx(pk.pos.x), y = sy(pk.pos.y);
        if (x < -40 || x > kWinW + 40 || y < -40 || y > kWinH + 40) continue;
        fillCircle(x, y, 7, pk.team == Team::Blue ? C_PACK_OWN : C_PACK_FOE);
        lineOf(x - 4, y, x + 4, y, C_BACK, 2);
        lineOf(x, y - 4, x, y + 4, C_BACK, 2);
    }

    // 先画水晶：它是地面建筑，不参与"按 y 排序"，否则会把站在它
    // 前面的英雄整个盖住（网页版里水晶也是在地面层绘制的）
    for (const auto& up : g_world->units()) {
        const Unit* u = up.get();
        if (!u->alive() || u->kind() != Kind::Base) continue;
        const int x = sx(u->pos().x), y = sy(u->pos().y);
        if (x < -200 || x > kWinW + 200 || y < -200 || y > kWinH + 200) continue;
        const bool blue = (u->team() == Team::Blue);
        const int r = static_cast<int>(u->radius() * kScale);
        ringCircle(x, y, r + 18, blue ? RGB(60, 110, 160) : RGB(150, 70, 70), 3);
        fillCircle(x, y, r, blue ? C_BLUE_D : C_RED_D);
        fillCircle(x, y, r - 8, blue ? C_BLUE : C_RED);
        fillCircle(x, y, r - 22, RGB(240, 250, 255));
        bar(x - 40, y - r - 22, 80, 7, u->hp() / u->maxHp(), C_HP, C_BACK);
    }

    // 其他单位按 y 排序，靠下的后画（遮挡关系）
    std::vector<const Unit*> list;
    for (const auto& up : g_world->units()) {
        if (!up->alive() || up->kind() == Kind::Base) continue;
        const int x = sx(up->pos().x);
        const int y = sy(up->pos().y);
        if (x < -120 || x > kWinW + 120 || y < -160 || y > kWinH + 160) continue;
        list.push_back(up.get());
    }
    std::sort(list.begin(), list.end(), [](const Unit* a, const Unit* b) {
        return a->pos().y < b->pos().y;
    });

    for (const Unit* u : list) {
        const int x = sx(u->pos().x);
        const int y = sy(u->pos().y);
        const bool blue = (u->team() == Team::Blue);
        const COLORREF main = blue ? C_BLUE : C_RED;
        const COLORREF dark = blue ? C_BLUE_D : C_RED_D;

        switch (u->kind()) {
            case Kind::Tower: {
                const int r = static_cast<int>(u->radius() * kScale);
                ringCircle(x, y, r + 6, blue ? RGB(70, 130, 190) : RGB(180, 80, 80), 2);
                fillCircle(x, y, r, dark);
                fillCircle(x, y, r - 4, main);
                fillRect(x - 3, y - r - 10, 6, 12, main);
                bar(x - 26, y - r - 22, 52, 5, u->hp() / u->maxHp(), C_HP, C_BACK);
                break;
            }
            case Kind::Minion: {
                fillCircle(x, y, 7, dark);
                fillCircle(x, y, 5, main);
                bar(x - 11, y - 14, 22, 3, u->hp() / u->maxHp(),
                    blue ? RGB(120, 200, 255) : RGB(255, 140, 140), C_BACK);
                break;
            }
            case Kind::Hero: {
                const Hero* h = static_cast<const Hero*>(u);
                const int r = 15;
                if (h == g_world->player()) {
                    ringCircle(x, y, r + 7, C_GOLD, 2);
                }
                ringCircle(x, y, r + 2, blue ? RGB(120, 190, 255) : RGB(255, 150, 150), 2);
                fillCircle(x, y, r, dark);
                fillCircle(x, y, r - 4, main);
                // 面向指示
                bar(x - 22, y - r - 18, 44, 5, u->hp() / u->maxHp(), C_HP, C_BACK);
                // 等级
                {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "%d", h->level());
                    fillRect(x - 30, y - r - 18, 14, 12, RGB(12, 16, 22));
                    textCenter(x - 23, y - r - 19, buf, C_GOLD, g_fontSm);
                }
                textCenter(x, y + r + 4, h->def().name, blue ? RGB(170, 210, 250) : RGB(255, 190, 190), g_fontSm);
                break;
            }
        }
        if (u->kind() == Kind::Hero) {
            const Hero* h = static_cast<const Hero*>(u);
            const float mm = h->maxMana() > 0.0f ? h->maxMana() : 1.0f;
            bar(x - 18, y + 16, 36, 3, h->mana() / mm, C_MP, C_BACK);
        }
    }
}

void drawMinimap() {
    const int mx = 12, my = 78, mw = 96, mh = 210;
    fillRect(mx, my, mw, mh, RGB(10, 14, 18));
    fillRect(mx, my, mw, 1, RGB(60, 80, 100));
    auto my2 = [&](float worldY) {
        return my + static_cast<int>((worldY / cfg::kWorldH) * (mh - 4)) + 2;
    };
    auto mx2 = [&](float worldX) {
        return mx + static_cast<int>((worldX / cfg::kWorldW) * (mw - 4)) + 2;
    };
    for (int lane = 0; lane < g_laneCount; ++lane) {
        POINT pts[24];
        for (int i = 0; i < 24; ++i) {
            const float wy = cfg::kWorldH * static_cast<float>(i) / 23.0f;
            pts[i].x = mx2(g_world->laneX(lane, wy));
            pts[i].y = my2(wy);
        }
        polylineOf(pts, 24, RGB(40, 54, 66), 2);
    }
    for (const auto& up : g_world->units()) {
        const Unit* u = up.get();
        if (!u->alive()) continue;
        const COLORREF c = (u->team() == Team::Blue) ? C_BLUE : C_RED;
        const int x = mx2(u->pos().x), y = my2(u->pos().y);
        if (u->kind() == Kind::Tower) fillRect(x - 1, y - 1, 3, 3, c);
        else if (u->kind() == Kind::Base) fillRect(x - 2, y - 2, 5, 5, c);
        else if (u->kind() == Kind::Hero) fillRect(x - 1, y - 1, 3, 3, C_GOLD);
    }
    // 当前视野框
    const float viewH = static_cast<float>(kWinH) / kScale;
    fillRect(mx + 1, my2(g_cam.y - viewH * 0.42f), mw - 2, 1, RGB(90, 130, 170));
    fillRect(mx + 1, my2(g_cam.y + viewH * 0.58f), mw - 2, 1, RGB(90, 130, 170));
}

void drawHud() {
    const Hero* p = g_world->player();
    if (!p) return;

    // 顶部条
    fillRect(0, 0, kWinW, 46, RGB(10, 15, 20));
    char buf[96];
    std::snprintf(buf, sizeof(buf), "%02d:%02d", static_cast<int>(g_world->time() / 60.0f),
                  static_cast<int>(std::fmod(g_world->time(), 60.0f)));
    textCenter(kWinW / 2, 6, buf, C_WHITE, g_fontBig);

    // 双方水晶血量
    const Buildings& b = g_world->buildings();
    if (b.baseBlue) bar(8, 34, 150, 6, b.baseBlue->hp() / b.baseBlue->maxHp(), C_BLUE, C_BACK);
    if (b.baseRed) bar(kWinW - 158, 34, 150, 6, b.baseRed->hp() / b.baseRed->maxHp(), C_RED, C_BACK);

    // 击杀比
    int bk = 0, rk = 0;
    for (const auto& up : g_world->units()) {
        if (up->kind() != Kind::Hero) continue;
        const Hero* h = static_cast<const Hero*>(up.get());
        (h->team() == Team::Blue ? bk : rk) += h->kills();
    }
    std::snprintf(buf, sizeof(buf), "%d : %d", bk, rk);
    textCenter(kWinW / 2, 26, buf, C_DIM, g_fontSm);

    // 播报
    // （World 内部维护 log，这里只显示最新几条：通过公开接口拿不到，改用静态缓存）
    drawMinimap();

    // 左下：摇杆提示
    const int jx = 92, jy = kWinH - 96;
    ringCircle(jx, jy, 48, RGB(70, 92, 116), 2);
    fillCircle(jx, jy, 20, RGB(46, 64, 84));
    textCenter(jx, jy - 8, "WASD", C_DIM, g_fontSm);
    textCenter(jx, jy + 6, "移动", C_DIM, g_fontSm);

    // 右下：普攻 + 三技能
    const int ax = kWinW - 74, ay = kWinH - 86;
    ringCircle(ax, ay, 38, C_GOLD, 3);
    fillCircle(ax, ay, 34, RGB(60, 44, 20));
    textCenter(ax, ay - 8, "普攻", C_GOLD, g_fontSm);

    const char* keys[3] = {"1", "2", "3"};
    for (int i = 0; i < 3; ++i) {
        const int cx = kWinW - 150 + i * 0;
        const int cy = kWinH - 210 + i * 52;
        const bool learned = p->skillRank(i) > 0;
        const bool ready = learned && p->skillCd(i) <= 0.0f;
        ringCircle(cx, cy, 24, ready ? C_BLUE : RGB(60, 78, 96), 2);
        fillCircle(cx, cy, 21, learned ? RGB(28, 44, 62) : RGB(24, 30, 38));
        textCenter(cx, cy - 8, p->def().skills[static_cast<size_t>(i)].name, ready ? C_WHITE : C_DIM, g_fontSm);
        if (!learned) textCenter(cx, cy + 6, keys[i], C_DIM, g_fontSm);
        else if (!ready) {
            std::snprintf(buf, sizeof(buf), "%.1f", p->skillCd(i));
            textCenter(cx, cy + 6, buf, C_GOLD, g_fontSm);
        } else {
            textCenter(cx, cy + 6, keys[i], C_BLUE, g_fontSm);
        }
    }

    // 底部：HP / MP / 金币 / 等级
    fillRect(0, kWinH - 34, kWinW, 34, RGB(10, 15, 20));
    bar(10, kWinH - 28, 220, 9, p->hp() / p->maxHp(), C_HP, C_BACK);
    bar(10, kWinH - 15, 220, 7, p->mana() / (p->maxMana() > 0 ? p->maxMana() : 1.0f), C_MP, C_BACK);
    std::snprintf(buf, sizeof(buf), "Lv.%d", p->level());
    textOut(244, kWinH - 30, buf, C_GOLD, g_fontSm);
    std::snprintf(buf, sizeof(buf), "%d 金", static_cast<int>(p->gold()));
    textOut(300, kWinH - 30, buf, C_GOLD, g_fontSm);
    if (p->skillPoints() > 0) {
        std::snprintf(buf, sizeof(buf), "技能点 %d", p->skillPoints());
        textOut(244, kWinH - 16, buf, C_BLUE, g_fontSm);
    }
    if (p->recallChannel() > 0.0f) {
        std::snprintf(buf, sizeof(buf), "回城 %.1fs", p->recallChannel());
        textCenter(kWinW / 2, kWinH - 70, buf, C_GOLD, g_font);
    }

    // 商店
    if (g_shop) {
        const int px = 60, py = 150, pw = kWinW - 120, ph = 380;
        fillRect(px, py, pw, ph, RGB(14, 20, 28));
        fillRect(px, py, pw, 2, C_GOLD);
        textCenter(kWinW / 2, py + 12, "装备商店（点卡片购买 / B 关闭）", C_WHITE, g_font);
        std::snprintf(buf, sizeof(buf), "金币 %d", static_cast<int>(p->gold()));
        textCenter(kWinW / 2, py + 36, buf, C_GOLD, g_fontSm);
        for (int i = 0; i < 6; ++i) {
            const int iy = py + 70 + i * 46;
            const bool own = p->hasItem(i);
            const bool can = p->gold() >= kItems[static_cast<size_t>(i)].price;
            fillRect(px + 14, iy, pw - 28, 38, own ? RGB(30, 52, 40) : (can ? RGB(30, 42, 58) : RGB(24, 30, 38)));
            textOut(px + 24, iy + 11, kItems[static_cast<size_t>(i)].name,
                    own ? C_HP : (can ? C_WHITE : C_DIM), g_font);
            std::snprintf(buf, sizeof(buf), "%d", static_cast<int>(kItems[static_cast<size_t>(i)].price));
            textOut(px + pw - 90, iy + 11, buf, own ? C_HP : C_GOLD, g_font);
            if (own) textOut(px + pw - 46, iy + 11, "已购", C_HP, g_fontSm);
        }
    }

    // 结束
    if (g_world->finished()) {
        fillRect(0, kWinH / 2 - 60, kWinW, 120, RGB(8, 12, 18));
        textCenter(kWinW / 2, kWinH / 2 - 40,
                   g_world->state() == 1 ? "蓝方胜利" : "红方胜利", C_GOLD, g_fontBig);
        textCenter(kWinW / 2, kWinH / 2 + 2, "按 ESC 退出", C_DIM, g_font);
    }
}

void render() {
    drawWorld();
    drawHud();
}

// ------------------------------ 输入 ----------------------------------------
void castOrUpgrade(Hero* p, int idx) {
    if (!p) return;
    if (p->canUpgrade(idx)) {
        p->upgradeSkill(idx);
        return;
    }
    Unit* t = g_world->findTarget(*p, p->def().skills[static_cast<size_t>(idx)].range, true);
    const Vec2 aim = t ? t->pos() : p->pos() + Vec2(0.0f, p->team() == Team::Blue ? -1.0f : 1.0f);
    p->castSkill(*g_world, idx, aim);
}

void handleKey(int vk) {
    if (vk == VK_ESCAPE) { g_quit = true; return; }
    if (g_phase != 1 || !g_world) return;
    Hero* p = g_world->player();
    if (!p || !p->alive()) return;

    if (vk >= '1' && vk <= '3') {
        if (g_shop) {
            const int id = vk - '1';
            if (id < 6) p->buyItem(id);      // 商店里 1-3 是买装备
        } else {
            castOrUpgrade(p, vk - '1');
        }
        return;
    }
    if (g_shop) {
        if (vk >= '4' && vk <= '6') { p->buyItem(vk - '1'); return; }
        if (vk == 'B') { g_shop = false; return; }
        return;
    }
    switch (vk) {
        case 'B':
            if (distance(p->pos(), g_world->fountainPos(p->team())) <= cfg::kBuyRange) g_shop = true;
            break;
        case 'R':
            if (p->recallChannel() <= 0.0f) p->startRecall();
            break;
        case 'J':
            p->basicAttack(*g_world);
            break;
        default:
            break;
    }
}

void updateInput(float dt) {
    if (g_phase != 1 || !g_world) return;
    Hero* p = g_world->player();
    if (!p || !p->alive()) return;
    if (g_shop) return;

    Vec2 dir(0.0f, 0.0f);
    if (GetAsyncKeyState('W') & 0x8000) dir.y -= 1.0f;
    if (GetAsyncKeyState('S') & 0x8000) dir.y += 1.0f;
    if (GetAsyncKeyState('A') & 0x8000) dir.x -= 1.0f;
    if (GetAsyncKeyState('D') & 0x8000) dir.x += 1.0f;
    if (dir.length() > 0.01f) p->moveBy(dir, dt);
}

// ------------------------------ 离屏截图（自检用） --------------------------
void ensureFonts() {
    if (g_font) return;
    g_font = CreateFontA(13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                         OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                         DEFAULT_PITCH | FF_DONTCARE, "Microsoft YaHei");
    g_fontBig = CreateFontA(20, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH | FF_DONTCARE, "Microsoft YaHei");
    g_fontSm = CreateFontA(11, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, "Microsoft YaHei");
}

bool saveBmp(const char* path) {
    if (!g_mem || !g_bmp) return false;
    BITMAPINFOHEADER bi{};
    bi.biSize = sizeof(bi);
    bi.biWidth = kWinW;
    bi.biHeight = -kWinH;          // 负数 = 自上而下
    bi.biPlanes = 1;
    bi.biBitCount = 32;
    bi.biCompression = BI_RGB;
    std::vector<unsigned char> buf(static_cast<size_t>(kWinW) * kWinH * 4);
    if (!GetDIBits(g_mem, g_bmp, 0, kWinH, buf.data(),
                   reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS))
        return false;

    BITMAPFILEHEADER fh{};
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(fh) + sizeof(bi);
    fh.bfSize = fh.bfOffBits + static_cast<DWORD>(buf.size());
    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    std::fwrite(&fh, sizeof(fh), 1, f);
    std::fwrite(&bi, sizeof(bi), 1, f);
    std::fwrite(buf.data(), 1, buf.size(), f);
    std::fclose(f);
    return true;
}

// 无窗口渲染一帧并存成 BMP：给自动化核对画面用
int runShot(const char* path, int seconds, int laneCount, int teamSize) {
    HDC screen = GetDC(nullptr);
    g_mem = CreateCompatibleDC(screen);
    g_bmp = CreateCompatibleBitmap(screen, kWinW, kWinH);
    SelectObject(g_mem, g_bmp);
    ensureFonts();

    g_laneCount = laneCount;
    if (seconds == -1) {          // -1：截商店界面
        g_world = new World(laneCount, teamSize, 0, false);
        g_phase = 1;
        g_shop = true;
        render();
    } else if (seconds <= 0) {
        g_phase = 0;
        g_hover = 4;
        renderSelect();
    } else {
        // 截图模式下玩家也交给 AI：让它走到兵线上，画面里才有交战可看
        g_world = new World(laneCount, teamSize, 0, true);
        const float step = 1.0f / 60.0f;
        for (float t = 0.0f; t < static_cast<float>(seconds); t += step) g_world->update(step);
        g_phase = 1;
        render();
    }
    const bool ok = saveBmp(path);

    delete g_world;
    g_world = nullptr;
    SelectObject(g_mem, GetStockObject(NULL_BRUSH));
    DeleteObject(g_bmp);
    DeleteDC(g_mem);
    g_mem = nullptr;
    g_bmp = nullptr;
    ReleaseDC(nullptr, screen);
    return ok ? 0 : 1;
}

// ------------------------------ 窗口 ----------------------------------------
LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            if (g_mem) BitBlt(dc, 0, 0, kWinW, kWinH, g_mem, 0, 0, SRCCOPY);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (g_phase == 0) {
                g_hover = heroTileAt(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            const int mx = GET_X_LPARAM(lp), my = GET_Y_LPARAM(lp);
            if (g_phase == 0) {
                const int idx = heroTileAt(mx, my);
                if (idx >= 0) {
                    g_world = new World(g_laneCount, g_teamSize, idx, false);
                    g_phase = 1;
                    g_shop = false;
                }
            } else if (g_shop && g_world && g_world->player()) {
                Hero* p = g_world->player();
                const int px = 60, py = 150, pw = kWinW - 120;
                for (int i = 0; i < 6; ++i) {
                    const int iy = py + 70 + i * 46;
                    if (mx >= px + 14 && mx <= px + pw - 14 && my >= iy && my <= iy + 38) {
                        p->buyItem(i);
                        break;
                    }
                }
            }
            return 0;
        }
        case WM_KEYDOWN:
            handleKey(static_cast<int>(wp));
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

double nowSeconds() {
    static LARGE_INTEGER freq{};
    static bool init = false;
    if (!init) { QueryPerformanceFrequency(&freq); init = true; }
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) / static_cast<double>(freq.QuadPart);
}

int runGui(int laneCount, int teamSize) {
    g_laneCount = laneCount;
    g_teamSize = teamSize;

    HINSTANCE inst = GetModuleHandleA(nullptr);
    WNDCLASSA wc{};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = "VerticalRiftWnd";
    RegisterClassA(&wc);

    RECT rc{0, 0, kWinW, kWinH};
    AdjustWindowRect(&rc, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
    g_hwnd = CreateWindowExA(0, "VerticalRiftWnd", "竖屏峡谷 · VerticalRift (C++/GDI)",
                             WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                             CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top,
                             nullptr, nullptr, inst, nullptr);
    if (!g_hwnd) return 1;

    HDC dc = GetDC(g_hwnd);
    g_mem = CreateCompatibleDC(dc);
    g_bmp = CreateCompatibleBitmap(dc, kWinW, kWinH);
    SelectObject(g_mem, g_bmp);
    ReleaseDC(g_hwnd, dc);

    g_font = CreateFontA(13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                         OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                         DEFAULT_PITCH | FF_DONTCARE, "Microsoft YaHei");
    g_fontBig = CreateFontA(20, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH | FF_DONTCARE, "Microsoft YaHei");
    g_fontSm = CreateFontA(11, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, "Microsoft YaHei");

    ShowWindow(g_hwnd, SW_SHOW);
    UpdateWindow(g_hwnd);

    g_last = nowSeconds();
    while (!g_quit) {
        MSG msg;
        while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }

        const double now = nowSeconds();
        float dt = static_cast<float>(now - g_last);
        g_last = now;
        if (dt > 0.1f) dt = 0.1f;

        if (g_phase == 0) {
            renderSelect();
        } else if (g_world) {
            updateInput(dt);
            g_acc += dt;
            const float step = 1.0f / 60.0f;
            int guard = 0;
            while (g_acc >= step && guard++ < 8) {
                g_world->update(step);
                g_acc -= step;
            }
            render();
        }
        InvalidateRect(g_hwnd, nullptr, FALSE);
        Sleep(2);
    }

    if (g_world) { delete g_world; g_world = nullptr; }
    DeleteObject(g_font);
    DeleteObject(g_fontBig);
    DeleteObject(g_fontSm);
    DeleteObject(g_bmp);
    DeleteDC(g_mem);
    return 0;
}

}  // namespace gui

static int entryFromArgs(const char* cmdLine) {
    int laneCount = 3, teamSize = 5;
    std::string shot;
    int shotSeconds = 20;
    if (cmdLine) {
        const std::string args = cmdLine;
        if (args.find("--1v1") != std::string::npos) { laneCount = 1; teamSize = 1; }
        else if (args.find("--3v3") != std::string::npos) { laneCount = 2; teamSize = 3; }
        const size_t sp = args.find("--shot");
        if (sp != std::string::npos) {
            size_t i = sp + 6;
            while (i < args.size() && args[i] == ' ') ++i;
            const size_t b = i;
            while (i < args.size() && args[i] != ' ' && args[i] != '"') ++i;
            shot = args.substr(b, i - b);
            const size_t sq = args.find("--sec");
            if (sq != std::string::npos) shotSeconds = std::atoi(args.c_str() + sq + 5);
        }
    }
    if (!shot.empty()) return gui::runShot(shot.c_str(), shotSeconds, laneCount, teamSize);
    return gui::runGui(laneCount, teamSize);
}

#if defined(UNICODE) || defined(_UNICODE)
int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) { return entryFromArgs(nullptr); }
#else
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR cmdLine, int) { return entryFromArgs(cmdLine); }
#endif

#endif  // _WIN32 && !VR_CONSOLE_ONLY

// -----------------------------------------------------------------------------
//  入口：Windows 默认走窗口版（WinMain 在上面的 #if 块里）；
//  其他平台或 -DVR_CONSOLE_ONLY 走控制台版
// -----------------------------------------------------------------------------
#if !defined(_WIN32) || defined(VR_CONSOLE_ONLY)
int main(int argc, char** argv) { return runConsole(argc, argv); }
#endif
