/* =============================================================================
 *  VerticalRift.c  ——  竖屏峡谷 · 控制台单文件版（纯 C11，零第三方依赖）
 *
 *  这是网页版（C++17 + Emscripten/WASM）的 **C 语言版本**：同一套地图坐标、
 *  同一套数值骨架（三条路、外塔 / 高地塔 / 单水晶、兵线、等级、金币、装备、
 *  技能点、回城、塔后血包、视野），只是把渲染换成终端字符、把触屏操作换成键盘。
 *
 *  编译（任选其一，都能直接过）：
 *      gcc  -std=c11 -O2 VerticalRift.c -o VerticalRift -lm
 *      clang -std=c11 -O2 VerticalRift.c -o VerticalRift -lm
 *      VS 的“开发者命令提示符”： cl /std:c11 /O2 VerticalRift.c
 *      Dev-C++：新建“Console Application (C)”，把本文件内容粘进去即可
 *
 *  运行：
 *      ./VerticalRift              正常对局（5v5，你 + 4 个 AI 队友 vs 5 个 AI）
 *      ./VerticalRift --hero 12    直接选第 12 个英雄（跳过选择界面）
 *      ./VerticalRift --1v1        单路单挑； --3v3 双路
 *      ./VerticalRift --demo 600   无人操作跑 600 秒，只打印战况（验证不崩）
 *
 *  操作：
 *      W A S D   移动（终端按键有自动重复，按住即可持续走）
 *      1 2 3     三个技能（自动瞄准最近的敌人；3 技能 4 级解锁）
 *                还有技能点时，按 1/2/3 是给该技能加点
 *      J         普攻（其实会自动普攻，这里留一个手动触发）
 *      B         回泉水后打开装备商店，再按 1-6 买对应装备
 *      R         回城（3 秒引导，期间移动会打断）
 *      Q         退出（商店里按 B 关闭）
 *
 *  和网页版的对应关系：
 *      · 48 个英雄（名字 / 职业 / 三个技能名）与 web/rift.js 的 HEROES 表一一对应，
 *        技能按职业映射成 8 类效果（弹道 / 范围 / 冲刺 / 治疗 / 护盾 / 控制 / 斩杀 / 加速）；
 *      · 地图 1900×6000：外塔 4560/1440、高地塔 BASE∓430、单水晶、三条路；
 *      · 30 秒一波兵、经验 90+30×(lv-1)、15 级上限、大招 4 级解锁；
 *      · 塔后血包（自家满血不吃、敌方的可以抢）、泉水回血、回城引导、6 件装备；
 *      · 水晶在高地塔全灭前无敌，推掉对面水晶获胜。
 *  野区营地 / 暴君 / 主宰 / 草丛隐身属于表现层扩展，控制台版聚焦“对线—推塔—破水晶”。
 * ========================================================================== */

#if defined(_MSC_VER)
#  define _CRT_SECURE_NO_WARNINGS 1
#endif
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#  define _POSIX_C_SOURCE 200809L   /* 让 gcc/clang 在 -std=c11 下也暴露 termios / clock_gettime */
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <stdint.h>

/* ------------------------------ 平台适配 ---------------------------------- */
#ifdef _WIN32
#  include <conio.h>
#  include <windows.h>
#  define PLATFORM_WIN 1
#else
#  include <termios.h>
#  include <unistd.h>
#  include <fcntl.h>
#  define PLATFORM_WIN 0
#endif

/* ------------------------------ 基础类型 ---------------------------------- */
typedef struct { float x, y; } Vec2;

static Vec2 v2(float x, float y) { Vec2 r; r.x = x; r.y = y; return r; }
static Vec2 vadd(Vec2 a, Vec2 b) { return v2(a.x + b.x, a.y + b.y); }
static Vec2 vsub(Vec2 a, Vec2 b) { return v2(a.x - b.x, a.y - b.y); }
static Vec2 vmul(Vec2 a, float s) { return v2(a.x * s, a.y * s); }
static float vdot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
static float vlen(Vec2 a) { return sqrtf(a.x * a.x + a.y * a.y); }
static float vdist(Vec2 a, Vec2 b) { return vlen(vsub(a, b)); }
static Vec2 vnorm(Vec2 a) {
    float l = vlen(a);
    if (l < 0.0001f) return v2(0.0f, 0.0f);
    return v2(a.x / l, a.y / l);
}
static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}
static float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static float rndf(void) { return (float)rand() / (float)RAND_MAX; }

/* ------------------------------ 世界常量 ---------------------------------- */
/* 与网页版 src/core/Config.h 保持一致，改这里就等于改地图 */
#define WORLD_W            1900.0f
#define WORLD_H            6000.0f
#define BLUE_BASE_Y        5460.0f      /* 蓝方水晶（下方） */
#define RED_BASE_Y          540.0f      /* 红方水晶（上方） */
#define BLUE_TOWER_Y       4560.0f      /* 蓝方外塔 */
#define RED_TOWER_Y        1440.0f      /* 红方外塔 */
#define HIGH_TOWER_OFFSET   430.0f      /* 高地塔：BASE ∓ 430（别再改回 150，会压水晶） */
#define LANE_CENTER_X       950.0f
#define BASE_RADIUS         150.0f
#define TOWER_RADIUS         46.0f
#define MINION_RADIUS        14.0f
#define HERO_RADIUS          30.0f

#define TOWER_RANGE         425.0f
#define TOWER_HP           4200.0f
#define TOWER_ATK           150.0f
#define TOWER_ASPD            0.80f
#define BASE_HP            9000.0f
#define BASE_ATK            120.0f
#define BASE_RANGE          380.0f
#define BASE_ASPD             0.60f

#define MINION_HP           900.0f
#define MINION_ATK           42.0f
#define MINION_RANGE        130.0f
#define MINION_ASPD           1.0f
#define MINION_SPEED        210.0f

#define FIRST_WAVE_TIME      12.0f
#define WAVE_INTERVAL        30.0f
#define WAVE_MELEE            3            /* 每波近战兵 */
#define WAVE_RANGED           1            /* 每波远程兵 */

#define MAX_LEVEL            15
#define ULT_UNLOCK_LEVEL      4
#define FOUNTAIN_OFFSET     250.0f
#define FOUNTAIN_RADIUS     240.0f
#define FOUNTAIN_HP_REGEN     0.11f        /* 每秒回最大生命 11% */
#define FOUNTAIN_MP_REGEN     0.18f
#define START_GOLD          300.0f
#define PASSIVE_GOLD          1.6f
#define MINION_KILL_GOLD     34.0f
#define HERO_KILL_GOLD      200.0f
#define TOWER_KILL_GOLD     350.0f
#define RESPAWN_BASE          6.0f
#define RESPAWN_PER_LV        1.6f
#define BUY_RANGE           420.0f         /* 只在自家泉水附近能买装备 */

#define MAX_UNITS           320
#define MAX_PROJS           128
#define MAX_LANES             3

/* 兵线：中间直路，边路三角波拐弯（网页版里正弦中点斜率为 0 会退化成直路） */
static const float LANE_CENTER[MAX_LANES] = { 300.0f, LANE_CENTER_X, 1600.0f };
static const float LANE_AMP[MAX_LANES]   = { 130.0f, 0.0f, -130.0f };

static int g_laneCount = 3;      /* 先声明，laneX 里要用 */

static float triWave(float y) {
    float p = fmodf(y, 1100.0f) / 1100.0f;
    if (p < 0.0f) p += 1.0f;
    return (p < 0.5f) ? (p * 4.0f - 1.0f) : (3.0f - p * 4.0f);
}
/* 1 路用中路、2 路用上下路，和网页版的分路规则一致 */
static int laneSlot(int lane) {
    if (g_laneCount <= 1) return 1;
    if (g_laneCount == 2) return (lane <= 0) ? 0 : 2;
    return (lane < 0) ? 0 : (lane > 2 ? 2 : lane);
}
/* 兵线横向坐标：平时沿本路走，靠近任一方基地时向中央水晶收拢，
   否则边路兵会贴着平行线一路走到地图角上，永远打不到水晶。 */
static float laneX(int lane, float y) {
    int slot = laneSlot(lane);
    float x = LANE_CENTER[slot] + LANE_AMP[slot] * triWave(y);
    {
        float dBlue = fabsf(y - BLUE_BASE_Y);
        float dRed  = fabsf(y - RED_BASE_Y);
        float d = (dBlue < dRed) ? dBlue : dRed;
        if (d < 900.0f) {
            float t = 1.0f - d / 900.0f;
            x = lerpf(x, LANE_CENTER_X, t * t);
        }
    }
    return x;
}

/* ------------------------------ 英雄数据 ---------------------------------- */
enum { SK_PROJ = 0, SK_AOE, SK_DASH, SK_HEAL, SK_SHIELD, SK_STUN, SK_EXEC, SK_HASTE };

typedef struct {
    const char *name;
    int   kind;        /* 上面 8 种技能类型 */
    float range;       /* 施法距离 */
    float radius;      /* 命中半径 / 冲刺距离 */
    float dmg;         /* 基础伤害 */
    float cd;
    float mana;
    float dur;         /* 控制 / 增益时长 */
} SkillDef;

typedef struct {
    const char *name;
    const char *role;      /* 职业中文名 */
    float hp, atk, range, spd;
    int   ranged;          /* 1 = 远程（普攻有弹道） */
    SkillDef sk[3];
} HeroDef;

static const HeroDef HEROES[48] = {
    { "剑影", "战士", 3900.0f, 195.0f, 135.0f, 330.0f, 0,
      { { "破风", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "铁壁", SK_SHIELD, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
        { "千刃", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "铁卫", "坦克", 4600.0f, 175.0f, 140.0f, 300.0f, 0,
      { { "盾舞", SK_STUN, 460.0f, 140.0f, 200.0f, 11.0f, 55.0f, 1.2f },
        { "壁垒", SK_SHIELD, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
        { "冲城", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "夜刃", "刺客", 3050.0f, 245.0f, 125.0f, 355.0f, 0,
      { { "影袭", SK_EXEC, 300.0f, 60.0f, 300.0f, 6.0f, 40.0f, 0.0f },
        { "杀意", SK_DASH, 420.0f, 340.0f, 260.0f, 11.0f, 60.0f, 0.0f },
        { "处决", SK_EXEC, 360.0f, 90.0f, 820.0f, 28.0f, 110.0f, 0.0f } } },
    { "灵珑", "法师", 2950.0f, 230.0f, 400.0f, 315.0f, 1,
      { { "霜锥", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "幻步", SK_STUN, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
        { "陨星", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "雷咒", "法师", 2950.0f, 230.0f, 400.0f, 315.0f, 1,
      { { "雷击", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "感电", SK_STUN, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
        { "雷暴", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "羽箭", "射手", 3100.0f, 215.0f, 420.0f, 320.0f, 1,
      { { "穿云", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "疾风", SK_HASTE, 220.0f, 0.0f, 0.0f, 13.0f, 45.0f, 5.0f },
        { "箭雨", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "炮手", "射手", 3100.0f, 215.0f, 420.0f, 320.0f, 1,
      { { "穿甲", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "装甲", SK_HASTE, 220.0f, 0.0f, 0.0f, 13.0f, 45.0f, 5.0f },
        { "轰炸", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "森语", "辅助", 3200.0f, 165.0f, 380.0f, 325.0f, 1,
      { { "荆棘", SK_HEAL, 520.0f, 220.0f, 620.0f, 10.0f, 60.0f, 0.0f },
        { "树皮", SK_STUN, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
        { "生命领域", SK_SHIELD, 520.0f, 260.0f, 1200.0f, 32.0f, 120.0f, 4.0f } } },
    { "狂骨", "战士", 3900.0f, 195.0f, 135.0f, 330.0f, 0,
      { { "血刃", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "嗜血", SK_SHIELD, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
        { "不死", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "霜灵", "法师", 2950.0f, 230.0f, 400.0f, 315.0f, 1,
      { { "霜链", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "幻步", SK_STUN, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
        { "极寒", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "岩盾", "坦克", 4600.0f, 175.0f, 140.0f, 300.0f, 0,
      { { "盾击", SK_STUN, 460.0f, 140.0f, 200.0f, 11.0f, 55.0f, 1.2f },
        { "壁垒", SK_SHIELD, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
        { "山崩", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "疾风", "射手", 3100.0f, 215.0f, 420.0f, 320.0f, 1,
      { { "穿云", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "凌风", SK_HASTE, 220.0f, 0.0f, 0.0f, 13.0f, 45.0f, 5.0f },
        { "箭雨", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "赤锋", "战士", 3900.0f, 195.0f, 135.0f, 330.0f, 0,
      { { "火环", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "战意", SK_SHIELD, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
        { "烈焰突进", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "裂空", "战士", 3900.0f, 195.0f, 135.0f, 330.0f, 0,
      { { "裂空斩", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "断岳", SK_SHIELD, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
        { "剑刃风暴", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "铁牙", "战士", 3900.0f, 195.0f, 135.0f, 330.0f, 0,
      { { "狂牙", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "硬化", SK_SHIELD, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
        { "崩山撞", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "玄甲", "坦克", 4600.0f, 175.0f, 140.0f, 300.0f, 0,
      { { "铁壁", SK_STUN, 460.0f, 140.0f, 200.0f, 11.0f, 55.0f, 1.2f },
        { "旋盾", SK_SHIELD, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
        { "震岳击", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "沼心", "坦克", 4600.0f, 175.0f, 140.0f, 300.0f, 0,
      { { "泥沼", SK_STUN, 460.0f, 140.0f, 200.0f, 11.0f, 55.0f, 1.2f },
        { "泥甲", SK_SHIELD, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
        { "沼泽禁锢", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "巨像", "坦克", 4600.0f, 175.0f, 140.0f, 300.0f, 0,
      { { "巨力横扫", SK_STUN, 460.0f, 140.0f, 200.0f, 11.0f, 55.0f, 1.2f },
        { "震地", SK_SHIELD, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
        { "蛮冲", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "影狐", "刺客", 3050.0f, 245.0f, 125.0f, 355.0f, 0,
      { { "影袭", SK_EXEC, 300.0f, 60.0f, 300.0f, 6.0f, 40.0f, 0.0f },
        { "潜行", SK_DASH, 420.0f, 340.0f, 260.0f, 11.0f, 60.0f, 0.0f },
        { "处决", SK_EXEC, 360.0f, 90.0f, 820.0f, 28.0f, 110.0f, 0.0f } } },
    { "毒蜂", "刺客", 3050.0f, 245.0f, 125.0f, 355.0f, 0,
      { { "毒针", SK_EXEC, 300.0f, 60.0f, 300.0f, 6.0f, 40.0f, 0.0f },
        { "亢奋", SK_DASH, 420.0f, 340.0f, 260.0f, 11.0f, 60.0f, 0.0f },
        { "蜂毒", SK_EXEC, 360.0f, 90.0f, 820.0f, 28.0f, 110.0f, 0.0f } } },
    { "雪鸦", "刺客", 3050.0f, 245.0f, 125.0f, 355.0f, 0,
      { { "幻步", SK_EXEC, 300.0f, 60.0f, 300.0f, 6.0f, 40.0f, 0.0f },
        { "雪隐", SK_DASH, 420.0f, 340.0f, 260.0f, 11.0f, 60.0f, 0.0f },
        { "收魂", SK_EXEC, 360.0f, 90.0f, 820.0f, 28.0f, 110.0f, 0.0f } } },
    { "鬼刃", "刺客", 3050.0f, 245.0f, 125.0f, 355.0f, 0,
      { { "夺魂斩", SK_EXEC, 300.0f, 60.0f, 300.0f, 6.0f, 40.0f, 0.0f },
        { "嗜战", SK_DASH, 420.0f, 340.0f, 260.0f, 11.0f, 60.0f, 0.0f },
        { "连斩", SK_EXEC, 360.0f, 90.0f, 820.0f, 28.0f, 110.0f, 0.0f } } },
    { "星语", "法师", 2950.0f, 230.0f, 400.0f, 315.0f, 1,
      { { "星辰链", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "星火", SK_STUN, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
        { "陨星", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "幽烛", "法师", 2950.0f, 230.0f, 400.0f, 315.0f, 1,
      { { "烛焰", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "烛罩", SK_STUN, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
        { "焚夜", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "鹰眼", "射手", 3100.0f, 215.0f, 420.0f, 320.0f, 1,
      { { "狙击", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "凝神", SK_HASTE, 220.0f, 0.0f, 0.0f, 13.0f, 45.0f, 5.0f },
        { "箭雨", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "火铳", "射手", 3100.0f, 215.0f, 420.0f, 320.0f, 1,
      { { "重弹", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "铁膛", SK_HASTE, 220.0f, 0.0f, 0.0f, 13.0f, 45.0f, 5.0f },
        { "覆盖轰击", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "灵歌", "辅助", 3200.0f, 165.0f, 380.0f, 325.0f, 1,
      { { "音波", SK_HEAL, 520.0f, 220.0f, 620.0f, 10.0f, 60.0f, 0.0f },
        { "战歌", SK_STUN, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
        { "生命和弦", SK_SHIELD, 520.0f, 260.0f, 1200.0f, 32.0f, 120.0f, 4.0f } } },
    { "清泉", "辅助", 3200.0f, 165.0f, 380.0f, 325.0f, 1,
      { { "水箭", SK_HEAL, 520.0f, 220.0f, 620.0f, 10.0f, 60.0f, 0.0f },
        { "涌泉", SK_STUN, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
        { "潮汐守护", SK_SHIELD, 520.0f, 260.0f, 1200.0f, 32.0f, 120.0f, 4.0f } } },
    { "月祭", "辅助", 3200.0f, 165.0f, 380.0f, 325.0f, 1,
      { { "月链", SK_HEAL, 520.0f, 220.0f, 620.0f, 10.0f, 60.0f, 0.0f },
        { "月华", SK_STUN, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
        { "月泉", SK_SHIELD, 520.0f, 260.0f, 1200.0f, 32.0f, 120.0f, 4.0f } } },
    { "藤语", "辅助", 3200.0f, 165.0f, 380.0f, 325.0f, 1,
      { { "藤鞭", SK_HEAL, 520.0f, 220.0f, 620.0f, 10.0f, 60.0f, 0.0f },
        { "回春", SK_STUN, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
        { "生长结界", SK_SHIELD, 520.0f, 260.0f, 1200.0f, 32.0f, 120.0f, 4.0f } } },
    { "破军", "战士", 3900.0f, 195.0f, 135.0f, 330.0f, 0,
      { { "破阵", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "斩将", SK_SHIELD, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
        { "破军突", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "苍狼", "战士", 3900.0f, 195.0f, 135.0f, 330.0f, 0,
      { { "狼突", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "狂猎", SK_SHIELD, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
        { "狼群撕咬", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "铁槊", "战士", 3900.0f, 195.0f, 135.0f, 330.0f, 0,
      { { "长槊", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "槊盾", SK_SHIELD, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
        { "槊扫", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "磐石", "坦克", 4600.0f, 175.0f, 140.0f, 300.0f, 0,
      { { "磐石击", SK_STUN, 460.0f, 140.0f, 200.0f, 11.0f, 55.0f, 1.2f },
        { "岩壁", SK_SHIELD, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
        { "石破", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "玄武", "坦克", 4600.0f, 175.0f, 140.0f, 300.0f, 0,
      { { "龟甲", SK_STUN, 460.0f, 140.0f, 200.0f, 11.0f, 55.0f, 1.2f },
        { "旋甲", SK_SHIELD, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
        { "玄武震", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "铁城", "坦克", 4600.0f, 175.0f, 140.0f, 300.0f, 0,
      { { "城壁扫", SK_STUN, 460.0f, 140.0f, 200.0f, 11.0f, 55.0f, 1.2f },
        { "城门", SK_SHIELD, 440.0f, 240.0f, 950.0f, 14.0f, 60.0f, 3.5f },
        { "城墙震", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "无影", "刺客", 3050.0f, 245.0f, 125.0f, 355.0f, 0,
      { { "无影刺", SK_EXEC, 300.0f, 60.0f, 300.0f, 6.0f, 40.0f, 0.0f },
        { "潜行", SK_DASH, 420.0f, 340.0f, 260.0f, 11.0f, 60.0f, 0.0f },
        { "影杀", SK_EXEC, 360.0f, 90.0f, 820.0f, 28.0f, 110.0f, 0.0f } } },
    { "残月", "刺客", 3050.0f, 245.0f, 125.0f, 355.0f, 0,
      { { "月刃", SK_EXEC, 300.0f, 60.0f, 300.0f, 6.0f, 40.0f, 0.0f },
        { "杀意", SK_DASH, 420.0f, 340.0f, 260.0f, 11.0f, 60.0f, 0.0f },
        { "月轮斩", SK_EXEC, 360.0f, 90.0f, 820.0f, 28.0f, 110.0f, 0.0f } } },
    { "夜枭", "刺客", 3050.0f, 245.0f, 125.0f, 355.0f, 0,
      { { "夜行", SK_EXEC, 300.0f, 60.0f, 300.0f, 6.0f, 40.0f, 0.0f },
        { "振翅", SK_DASH, 420.0f, 340.0f, 260.0f, 11.0f, 60.0f, 0.0f },
        { "枭首", SK_EXEC, 360.0f, 90.0f, 820.0f, 28.0f, 110.0f, 0.0f } } },
    { "流萤", "法师", 2950.0f, 230.0f, 400.0f, 315.0f, 1,
      { { "流火", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "瞬萤", SK_STUN, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
        { "萤火雨", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "织梦", "法师", 2950.0f, 230.0f, 400.0f, 315.0f, 1,
      { { "梦链", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "梦罩", SK_STUN, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
        { "梦魇", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "紫电", "法师", 2950.0f, 230.0f, 400.0f, 315.0f, 1,
      { { "紫电", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "电感", SK_STUN, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
        { "雷云", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "惊弦", "射手", 3100.0f, 215.0f, 420.0f, 320.0f, 1,
      { { "惊弦", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "凝神", SK_HASTE, 220.0f, 0.0f, 0.0f, 13.0f, 45.0f, 5.0f },
        { "弦雨", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "逐月", "射手", 3100.0f, 215.0f, 420.0f, 320.0f, 1,
      { { "月矢", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "踏月", SK_HASTE, 220.0f, 0.0f, 0.0f, 13.0f, 45.0f, 5.0f },
        { "月落", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "穿杨", "射手", 3100.0f, 215.0f, 420.0f, 320.0f, 1,
      { { "穿杨", SK_PROJ, 600.0f, 55.0f, 320.0f, 5.0f, 35.0f, 0.0f },
        { "屏息", SK_HASTE, 220.0f, 0.0f, 0.0f, 13.0f, 45.0f, 5.0f },
        { "箭幕", SK_AOE, 560.0f, 210.0f, 780.0f, 32.0f, 120.0f, 0.0f } } },
    { "吟风", "辅助", 3200.0f, 165.0f, 380.0f, 325.0f, 1,
      { { "风刃", SK_HEAL, 520.0f, 220.0f, 620.0f, 10.0f, 60.0f, 0.0f },
        { "战歌", SK_STUN, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
        { "风铃", SK_SHIELD, 520.0f, 260.0f, 1200.0f, 32.0f, 120.0f, 4.0f } } },
    { "灵犀", "辅助", 3200.0f, 165.0f, 380.0f, 325.0f, 1,
      { { "犀光", SK_HEAL, 520.0f, 220.0f, 620.0f, 10.0f, 60.0f, 0.0f },
        { "回春", SK_STUN, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
        { "心犀", SK_SHIELD, 520.0f, 260.0f, 1200.0f, 32.0f, 120.0f, 4.0f } } },
    { "甘露", "辅助", 3200.0f, 165.0f, 380.0f, 325.0f, 1,
      { { "露滴", SK_HEAL, 520.0f, 220.0f, 620.0f, 10.0f, 60.0f, 0.0f },
        { "甘露罩", SK_STUN, 480.0f, 150.0f, 240.0f, 12.0f, 60.0f, 1.4f },
        { "甘霖", SK_SHIELD, 520.0f, 260.0f, 1200.0f, 32.0f, 120.0f, 4.0f } } },
};

#define HERO_COUNT ((int)(sizeof(HEROES) / sizeof(HEROES[0])))

/* ------------------------------ 装备数据 ---------------------------------- */
typedef struct { const char *name; float price, atk, hp; } ItemDef;
static const ItemDef ITEMS[6] = {
    { "铁剑",   250.0f,  30.0f,    0.0f },
    { "护腕",   260.0f,   0.0f,  260.0f },
    { "长剑",   600.0f,  70.0f,    0.0f },
    { "重铠",   650.0f,   0.0f,  520.0f },
    { "巨斧",  1250.0f, 150.0f,  200.0f },
    { "不灭铠", 1300.0f,   0.0f, 1100.0f }
};

/* ------------------------------ 单位 -------------------------------------- */
enum { K_HERO = 0, K_MINION, K_TOWER, K_BASE };

typedef struct {
    int   kind;            /* K_* */
    int   team;            /* 0 = 蓝（下方） 1 = 红（上方） */
    int   alive;
    int   lane;
    Vec2  pos;
    float hp, maxHp, shield;
    float atk, range, aspd, spd, radius;
    float atkTimer, stunTimer, slowTimer, hasteTimer;
    float hitFlash;

    /* 英雄专用 */
    int   heroIdx;         /* HEROES 下标 */
    int   isPlayer;
    int   level, skillRank[3], skillPoints;
    int   items;           /* 装备件数 */
    int   itemMask;        /* 6 件装备的持有位（bit0..5） */
    int   kills, deaths, assists;
    float gold, xp;
    float mana, maxMana, manaRegen;
    float skillCd[3];
    float recallChannel, healCd;
    float bounty;

    /* 小兵专用 */
    int   ranged;
} Unit;

typedef struct {
    int   alive, team, owner;   /* owner = 发出者单元下标 */
    Vec2  pos, vel;
    float dmg, life, radius;
} Proj;

/* ------------------------------ 对局状态 ---------------------------------- */
typedef struct {
    Unit  units[MAX_UNITS];
    int   unitCount;
    Proj  projs[MAX_PROJS];
    int   projCount;

    int   laneCount;      /* 1 / 2 / 3 */
    int   teamSize;       /* 每队英雄数（含玩家） */
    int   state;          /* 0 进行中 1 蓝胜 2 红胜 */
    float time;
    float waveTimer;
    int   waveIndex;

    int   player;         /* units 下标 */
    int   blueHighAlive, redHighAlive;

    /* 事件日志（HUD 下方显示最近几条） */
    char  log[4][96];
    int   logN;
    float logT[4];
} Game;

/* 塔后血包：自家塔后一个，敌方的也能抢（网页版规则） */
typedef struct { Vec2 pos; int team, lane; float cd; } HealPack;
#define MAX_PACKS (MAX_LANES * 2)

/* 每队建筑下标（多路时每路一座） */
typedef struct {
    int outerBlue[MAX_LANES], outerRed[MAX_LANES];
    int highBlue[MAX_LANES],  highRed[MAX_LANES];
    int baseBlue, baseRed;
} Buildings;

/* ------------------------------ 全局 -------------------------------------- */
static Game     g;
static Buildings bd;
static HealPack g_packs[MAX_PACKS];
static int      g_packCount = 0;
static int      g_shopOpen = 0;
static int      g_running = 1;
static int      g_demo = 0;
static float    g_demoTime = 0.0f;

/* ------------------------------ 终端 -------------------------------------- */
static void term_init(void);
static void term_restore(void);
static void term_clear(void);
static int  term_key(void);       /* 无按键返回 0 */
static void term_sleep_ms(int ms);

#if PLATFORM_WIN
static HANDLE hOut;
static void term_init(void) {
    hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    GetConsoleMode(hOut, &mode);
    /* 打开 VT 处理，才能用 ANSI 颜色 / 清屏 */
    SetConsoleMode(hOut, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING | ENABLE_PROCESSED_OUTPUT);
}
static void term_restore(void) { printf("\x1b[0m\n"); }
static void term_clear(void) { printf("\x1b[2J\x1b[H"); }
static int term_key(void) {
    if (!_kbhit()) return 0;
    return _getch();
}
static void term_sleep_ms(int ms) { Sleep((DWORD)ms); }
#else
static struct termios g_oldTerm;
static int g_raw = 0;
static void term_init(void) {
    struct termios t;
    tcgetattr(STDIN_FILENO, &g_oldTerm);
    t = g_oldTerm;
    t.c_lflag &= (tcflag_t)~(ICANON | ECHO);
    t.c_cc[VMIN] = 0;
    t.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &t);
    g_raw = 1;
    fcntl(STDIN_FILENO, F_SETFL, fcntl(STDIN_FILENO, F_GETFL) | O_NONBLOCK);
}
static void term_restore(void) {
    if (g_raw) tcsetattr(STDIN_FILENO, TCSANOW, &g_oldTerm);
    printf("\x1b[0m\n");
}
static void term_clear(void) { printf("\x1b[2J\x1b[H"); }
static int term_key(void) {
    unsigned char c;
    if (read(STDIN_FILENO, &c, 1) != 1) return 0;
    return c;
}
static void term_sleep_ms(int ms) {
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}
#endif

/* ------------------------------ 小工具 ------------------------------------ */
static void pushLog(const char *text) {
    int i;
    for (i = 3; i > 0; --i) {
        strcpy(g.log[i], g.log[i - 1]);
        g.logT[i] = g.logT[i - 1];
    }
    strncpy(g.log[0], text, 95);
    g.log[0][95] = '\0';
    g.logT[0] = g.time;
}

/* ------------------------------ 单元查询 ---------------------------------- */
static int  unitAlive(int i) { return i >= 0 && i < g.unitCount && g.units[i].alive; }

static int findFreeUnit(void) {
    int i;
    for (i = 0; i < MAX_UNITS; ++i) {
        if (i >= g.unitCount) { g.unitCount = i + 1; return i; }
        if (!g.units[i].alive && g.units[i].kind == K_MINION) return i;
    }
    return -1;
}

static void unitInit(Unit *u, int kind, int team) {
    memset(u, 0, sizeof(*u));
    u->kind = kind;
    u->team = team;
    u->alive = 1;
    u->atkTimer = 0.0f;
    u->bounty = HERO_KILL_GOLD;
    u->hp = 100.0f;
    u->maxHp = 100.0f;
    u->radius = 20.0f;
    u->spd = 0.0f;
    u->range = 0.0f;
    u->aspd = 1.0f;
    u->atk = 0.0f;
    u->items = 0;
    u->lane = 1;
}

static Vec2 fountainPos(int team) {
    return v2(LANE_CENTER_X, team == 0 ? (BLUE_BASE_Y + FOUNTAIN_OFFSET)
                                       : (RED_BASE_Y - FOUNTAIN_OFFSET));
}

/* ------------------------------ 建筑 -------------------------------------- */
static int addStructure(int kind, int team, Vec2 pos, float hp, float radius, float atk, float range, float aspd, int lane, int isHigh) {
    int i = findFreeUnit();
    Unit *u;
    if (i < 0) return -1;
    u = &g.units[i];
    unitInit(u, kind, team);
    u->pos = pos;
    u->hp = u->maxHp = hp;
    u->radius = radius;
    u->atk = atk;
    u->range = range;
    u->aspd = aspd;
    u->lane = lane;
    u->ranged = isHigh;   /* 借这个字段标记高地塔，省一个成员 */
    return i;
}

static void buildMap(void) {
    int lane;
    memset(&bd, 0, sizeof(bd));
    bd.baseBlue = bd.baseRed = -1;
    for (lane = 0; lane < MAX_LANES; ++lane) {
        bd.outerBlue[lane] = bd.outerRed[lane] = -1;
        bd.highBlue[lane] = bd.highRed[lane] = -1;
    }

    for (lane = 0; lane < g.laneCount; ++lane) {
        float y;
        y = BLUE_TOWER_Y;
        bd.outerBlue[lane] = addStructure(K_TOWER, 0, v2(laneX(lane, y), y),
                                          TOWER_HP, TOWER_RADIUS, TOWER_ATK, TOWER_RANGE, TOWER_ASPD, lane, 0);
        y = RED_TOWER_Y;
        bd.outerRed[lane] = addStructure(K_TOWER, 1, v2(laneX(lane, y), y),
                                         TOWER_HP, TOWER_RADIUS, TOWER_ATK, TOWER_RANGE, TOWER_ASPD, lane, 0);

        y = BLUE_BASE_Y - HIGH_TOWER_OFFSET;
        bd.highBlue[lane] = addStructure(K_TOWER, 0, v2(laneX(lane, y), y),
                                         TOWER_HP * 1.45f, TOWER_RADIUS * 1.18f,
                                         TOWER_ATK * 1.18f, TOWER_RANGE + 24.0f, TOWER_ASPD, lane, 1);
        y = RED_BASE_Y + HIGH_TOWER_OFFSET;
        bd.highRed[lane] = addStructure(K_TOWER, 1, v2(laneX(lane, y), y),
                                        TOWER_HP * 1.45f, TOWER_RADIUS * 1.18f,
                                        TOWER_ATK * 1.18f, TOWER_RANGE + 24.0f, TOWER_ASPD, lane, 1);
    }

    bd.baseBlue = addStructure(K_BASE, 0, v2(LANE_CENTER_X, BLUE_BASE_Y),
                               BASE_HP, BASE_RADIUS * 1.35f, BASE_ATK, BASE_RANGE, BASE_ASPD, 1, 0);
    bd.baseRed = addStructure(K_BASE, 1, v2(LANE_CENTER_X, RED_BASE_Y),
                              BASE_HP, BASE_RADIUS * 1.35f, BASE_ATK, BASE_RANGE, BASE_ASPD, 1, 0);

    /* 塔后血包：蓝方在外塔后侧（更靠近自家基地），红方同理 */
    g_packCount = 0;
    for (lane = 0; lane < g.laneCount; ++lane) {
        float by = BLUE_TOWER_Y + 130.0f;
        float ry = RED_TOWER_Y - 130.0f;
        g_packs[g_packCount].pos = v2(laneX(lane, by), by);
        g_packs[g_packCount].team = 0;
        g_packs[g_packCount].lane = lane;
        g_packs[g_packCount].cd = 0.0f;
        g_packCount++;
        g_packs[g_packCount].pos = v2(laneX(lane, ry), ry);
        g_packs[g_packCount].team = 1;
        g_packs[g_packCount].lane = lane;
        g_packs[g_packCount].cd = 0.0f;
        g_packCount++;
    }
}

/* ------------------------------ 英雄 -------------------------------------- */
static float xpNeeded(int level) { return 90.0f + 30.0f * (float)(level - 1); }

static int spawnHero(int team, int heroIdx, Vec2 pos, int lane, int isPlayer) {
    int i = findFreeUnit();
    Unit *u;
    const HeroDef *d;
    if (i < 0) return -1;
    if (heroIdx < 0 || heroIdx >= HERO_COUNT) heroIdx = 0;
    d = &HEROES[heroIdx];
    u = &g.units[i];
    unitInit(u, K_HERO, team);
    u->pos = pos;
    u->heroIdx = heroIdx;
    u->isPlayer = isPlayer;
    u->lane = lane;
    u->maxHp = u->hp = d->hp;
    u->atk = d->atk;
    u->range = d->range;
    u->spd = d->spd;
    u->radius = HERO_RADIUS;
    u->ranged = d->ranged;
    u->level = 1;
    u->skillPoints = 1;
    u->maxMana = 320.0f;
    u->mana = u->maxMana;
    u->manaRegen = 9.0f;
    u->gold = START_GOLD;
    u->bounty = HERO_KILL_GOLD;
    return i;
}

static void heroRecalc(Unit *u) {
    const HeroDef *d = &HEROES[u->heroIdx];
    float itemAtk = 0.0f, itemHp = 0.0f;
    int i;
    for (i = 0; i < 6; ++i) {
        if (u->itemMask & (1 << i)) { itemAtk += ITEMS[i].atk; itemHp += ITEMS[i].hp; }
    }
    u->atk = d->atk + itemAtk + (float)(u->level - 1) * 9.0f;
    u->maxHp = d->hp + itemHp + (float)(u->level - 1) * 120.0f;
    if (u->hp > u->maxHp) u->hp = u->maxHp;
}

/* 买一件装备：返回 1 成功。金币不足 / 已拥有 / 满 6 件都算失败 */
static int buyItem(Unit *u, int id) {
    int n = 0, i;
    if (id < 0 || id >= 6) return 0;
    if (u->itemMask & (1 << id)) return 0;
    for (i = 0; i < 6; ++i) if (u->itemMask & (1 << i)) n++;
    if (n >= 6) return 0;
    if (u->gold < ITEMS[id].price) return 0;
    u->gold -= ITEMS[id].price;
    u->itemMask |= (1 << id);
    u->items = n + 1;
    heroRecalc(u);
    return 1;
}

static int canUpgrade(const Unit *u, int idx) {
    if (idx < 0 || idx > 2) return 0;
    if (u->skillPoints <= 0) return 0;
    if (u->skillRank[idx] >= (idx == 2 ? 3 : 5)) return 0;
    if (idx == 2 && u->level < ULT_UNLOCK_LEVEL) return 0;
    return 1;
}

static void upgradeSkill(Unit *u, int idx) {
    if (!canUpgrade(u, idx)) return;
    u->skillRank[idx]++;
    u->skillPoints--;
}

static void addXp(Unit *u, float amount) {
    if (u->level >= MAX_LEVEL) return;
    u->xp += amount;
    while (u->level < MAX_LEVEL && u->xp >= xpNeeded(u->level)) {
        u->xp -= xpNeeded(u->level);
        u->level++;
        u->skillPoints++;
        heroRecalc(u);
        u->hp = u->maxHp;                 /* 升级回满，减少新手挫败感 */
        u->mana = u->maxMana;
        if (u->isPlayer) pushLog("升级！获得 1 点技能点（按 1/2/3 加点）");
    }
}

/* ------------------------------ 战斗 -------------------------------------- */
static void applyDamage(Unit *src, Unit *dst, float dmg, int isSkill) {
    float real;
    (void)isSkill;                 /* 目前技能与普攻走同一套结算，留着参数方便扩展 */
    if (!dst->alive) return;
    if (dst->kind == K_BASE) {
        /* 水晶：三座高地塔全在时无敌 */
        int team = dst->team;
        int i, highAlive = 0;
        for (i = 0; i < MAX_LANES; ++i) {
            int idx = (team == 0) ? bd.highBlue[i] : bd.highRed[i];
            if (unitAlive(idx)) highAlive++;
        }
        if (highAlive > 0) return;
    }
    if (dst->shield > 0.0f) {
        float absorb = dmg < dst->shield ? dmg : dst->shield;
        dst->shield -= absorb;
        dmg -= absorb;
    }
    real = dmg;
    dst->hp -= real;
    dst->hitFlash = 1.0f;
    if (dst->hp <= 0.0f) {
        dst->hp = 0.0f;
        dst->alive = 0;
        if (dst->kind == K_HERO) {
            dst->deaths++;
            dst->atkTimer = 0.0f;      /* 从这里开始倒数复活 */
            if (src != NULL && src->kind == K_HERO) {
                Unit *killer = src;
                float bounty = dst->bounty;
                killer->kills++;
                killer->gold += bounty;
                killer->bounty = clampf(killer->bounty + 24.0f, 60.0f, 380.0f);
                dst->bounty = clampf(dst->bounty * 0.72f, 60.0f, 380.0f);
                addXp(killer, 120.0f + 12.0f * (float)dst->level);
                if (killer->isPlayer || dst->isPlayer) {
                    char buf[96];
                    sprintf(buf, "%s 击杀 %s  +%d 金",
                            HEROES[killer->heroIdx].name, HEROES[dst->heroIdx].name, (int)bounty);
                    pushLog(buf);
                }
            }
            if (dst->isPlayer) pushLog("你被击杀了，等待复活…");
        } else if (dst->kind == K_MINION) {
            if (src != NULL && src->kind == K_HERO) {
                src->gold += MINION_KILL_GOLD;
                addXp(src, 34.0f);
            }
        } else if (dst->kind == K_TOWER) {
            if (dst->lane >= 0 && dst->lane < MAX_LANES) {
                if (dst->ranged) {                       /* ranged 复用为“高地塔”标记 */
                    if (dst->team == 0) bd.highBlue[dst->lane] = -1;
                    else                bd.highRed[dst->lane] = -1;
                } else {
                    if (dst->team == 0) bd.outerBlue[dst->lane] = -1;
                    else                bd.outerRed[dst->lane] = -1;
                }
            }
            if (src != NULL && src->kind == K_HERO) {
                src->gold += TOWER_KILL_GOLD;
                addXp(src, 90.0f);
            }
            pushLog(dst->team == 0 ? "蓝方防御塔被摧毁" : "红方防御塔被摧毁");
        } else if (dst->kind == K_BASE) {
            g.state = (dst->team == 0) ? 2 : 1;
            g_running = 0;
            pushLog(dst->team == 0 ? "蓝方水晶被摧毁，红方获胜" : "红方水晶被摧毁，蓝方获胜");
        }
    }
}

/* 找最近的敌人（按优先级：英雄 > 小兵 > 塔 > 水晶） */
static int findTarget(const Unit *self, float range, int preferHero) {
    int i, best = -1;
    float bestScore = 1e9f;
    for (i = 0; i < g.unitCount; ++i) {
        const Unit *u = &g.units[i];
        float d, score;
        if (!u->alive || u->team == self->team) continue;
        d = vdist(self->pos, u->pos) - u->radius;
        if (d > range) continue;
        score = d;
        if (preferHero && u->kind == K_HERO) score -= 120.0f;
        if (u->kind == K_MINION) score -= 40.0f;
        if (u->kind == K_TOWER) score += 60.0f;
        if (u->kind == K_BASE) score += 200.0f;
        if (score < bestScore) { bestScore = score; best = i; }
    }
    return best;
}

static int findNearestEnemyOfTeam(Vec2 p, int team, float range) {
    int i, best = -1;
    float bestD = range;
    for (i = 0; i < g.unitCount; ++i) {
        const Unit *u = &g.units[i];
        float d;
        if (!u->alive || u->team == team) continue;
        d = vdist(p, u->pos) - u->radius;
        if (d < bestD) { bestD = d; best = i; }
    }
    return best;
}

static void fireProjectile(int ownerIdx, Vec2 from, Vec2 to, float speed, float dmg, float radius) {
    int i;
    Unit *o;
    Proj *p;
    if (ownerIdx < 0) return;
    o = &g.units[ownerIdx];
    for (i = 0; i < MAX_PROJS; ++i) {
        if (!g.projs[i].alive) break;
    }
    if (i >= MAX_PROJS) return;
    p = &g.projs[i];
    p->alive = 1;
    p->team = o->team;
    p->owner = ownerIdx;
    p->pos = from;
    p->vel = vmul(vnorm(vsub(to, from)), speed);
    p->dmg = dmg;
    p->radius = radius;
    p->life = 1.6f;
    if (i >= g.projCount) g.projCount = i + 1;
}

static void castSkill(Unit *u, int idx, Vec2 aim) {
    const SkillDef *sk;
    int t;
    if (idx < 0 || idx > 2) return;
    if (u->skillRank[idx] <= 0) return;
    if (idx == 2 && u->level < ULT_UNLOCK_LEVEL) return;
    if (u->skillCd[idx] > 0.0f) return;
    if (u->mana < HEROES[u->heroIdx].sk[idx].mana) return;

    sk = &HEROES[u->heroIdx].sk[idx];
    u->mana -= sk->mana;
    u->skillCd[idx] = sk->cd;
    u->recallChannel = 0.0f;

    switch (sk->kind) {
        case SK_PROJ:
            fireProjectile((int)(u - g.units), vadd(u->pos, vmul(vnorm(aim), 24.0f)), aim,
                           900.0f, sk->dmg + u->atk * 0.6f, sk->radius);
            break;
        case SK_AOE: {
            int i;
            float dmg = sk->dmg + u->atk * 0.8f;
            for (i = 0; i < g.unitCount; ++i) {
                Unit *o = &g.units[i];
                if (!o->alive || o->team == u->team) continue;
                if (vdist(o->pos, aim) <= sk->radius + o->radius)
                    applyDamage(u, o, dmg, 1);
            }
            break;
        }
        case SK_DASH: {
            Vec2 dir = vnorm(vsub(aim, u->pos));
            Vec2 np = vadd(u->pos, vmul(dir, sk->radius));
            int i;
            np.x = clampf(np.x, 40.0f, WORLD_W - 40.0f);
            np.y = clampf(np.y, 40.0f, WORLD_H - 40.0f);
            u->pos = np;
            for (i = 0; i < g.unitCount; ++i) {
                Unit *o = &g.units[i];
                if (!o->alive || o->team == u->team) continue;
                if (vdist(o->pos, np) <= 120.0f + o->radius)
                    applyDamage(u, o, sk->dmg + u->atk * 0.5f, 1);
            }
            break;
        }
        case SK_HEAL: {
            int i;
            for (i = 0; i < g.unitCount; ++i) {
                Unit *o = &g.units[i];
                if (!o->alive || o->team != u->team || o->kind != K_HERO) continue;
                if (vdist(o->pos, u->pos) <= sk->radius)
                    o->hp = clampf(o->hp + sk->dmg, 0.0f, o->maxHp);
            }
            break;
        }
        case SK_SHIELD: {
            int i;
            for (i = 0; i < g.unitCount; ++i) {
                Unit *o = &g.units[i];
                if (!o->alive || o->team != u->team || o->kind != K_HERO) continue;
                if (vdist(o->pos, u->pos) <= sk->radius)
                    o->shield = clampf(o->shield + sk->dmg, 0.0f, o->maxHp * 0.8f);
            }
            break;
        }
        case SK_STUN: {
            t = findTarget(u, sk->range, 1);
            if (t >= 0) {
                applyDamage(u, &g.units[t], sk->dmg + u->atk * 0.4f, 1);
                g.units[t].stunTimer = sk->dur;
            }
            break;
        }
        case SK_EXEC: {
            t = findTarget(u, sk->range, 1);
            if (t >= 0) {
                Unit *o = &g.units[t];
                float miss = 1.0f - clampf(o->hp / o->maxHp, 0.0f, 1.0f);
                applyDamage(u, o, (sk->dmg + u->atk * 0.7f) * (1.0f + miss * 0.8f), 1);
            }
            break;
        }
        case SK_HASTE:
            u->hasteTimer = sk->dur;
            break;
        default:
            break;
    }
}

/* ------------------------------ 移动 -------------------------------------- */
static float unitSpeed(const Unit *u) {
    float s = u->spd;
    if (u->slowTimer > 0.0f) s *= 0.6f;
    if (u->hasteTimer > 0.0f) s *= 1.35f;
    return s;
}

static void moveToward(Unit *u, Vec2 target, float dt) {
    Vec2 d = vnorm(vsub(target, u->pos));
    float sp = unitSpeed(u);
    if (sp <= 0.0f) return;
    u->pos = vadd(u->pos, vmul(d, sp * dt));
    u->pos.x = clampf(u->pos.x, 30.0f, WORLD_W - 30.0f);
    u->pos.y = clampf(u->pos.y, 30.0f, WORLD_H - 30.0f);
}

/* ------------------------------ 兵线 -------------------------------------- */
static void spawnWave(void) {
    int lane, k, team;
    g.waveIndex++;
    for (team = 0; team < 2; ++team) {
        for (lane = 0; lane < g.laneCount; ++lane) {
            float baseY = (team == 0) ? (BLUE_BASE_Y - 120.0f) : (RED_BASE_Y + 120.0f);
            float dirY = (team == 0) ? -1.0f : 1.0f;
            for (k = 0; k < WAVE_MELEE + WAVE_RANGED; ++k) {
                int i = findFreeUnit();
                Unit *u;
                if (i < 0) return;
                u = &g.units[i];
                unitInit(u, K_MINION, team);
                u->ranged = (k >= WAVE_MELEE);
                u->lane = lane;
                u->pos = v2(laneX(lane, baseY) + (float)(k - 1) * 34.0f,
                            baseY + dirY * (float)k * 26.0f);
                u->maxHp = u->hp = MINION_HP * (u->ranged ? 0.8f : 1.0f);
                u->atk = MINION_ATK * (u->ranged ? 1.15f : 1.0f);
                u->range = u->ranged ? 260.0f : MINION_RANGE;
                u->spd = MINION_SPEED;
                u->aspd = MINION_ASPD;
                u->radius = MINION_RADIUS;
            }
        }
    }
    if (g.waveIndex % 4 == 0) pushLog("兵线推进（每 30 秒一波）");
}

static void updateMinion(Unit *u, float dt) {
    int t;
    float goalY = (u->team == 0) ? (RED_BASE_Y + 60.0f) : (BLUE_BASE_Y - 60.0f);

    if (u->stunTimer > 0.0f) { u->stunTimer -= dt; return; }

    /* 索敌：小兵优先打小兵，其次英雄，最后才是塔（和网页版一致） */
    t = findTarget(u, u->range, 0);
    if (t >= 0) {
        Unit *o = &g.units[t];
        if (u->atkTimer <= 0.0f) {
            u->atkTimer = 1.0f / u->aspd;
            if (u->ranged)
                fireProjectile((int)(u - g.units), u->pos, o->pos, 700.0f, u->atk, 10.0f);
            else
                applyDamage(u, o, u->atk, 0);
        }
        return;
    }

    /* 推进：远远的时候沿兵线，进到对方半场最后一段就直接扑塔/水晶，
       否则边路兵会一直沿着平行线走，永远够不到中央基地 */
    {
        float dBase = (u->team == 0) ? fabsf(u->pos.y - RED_BASE_Y)
                                     : fabsf(u->pos.y - BLUE_BASE_Y);
        Vec2 goal;
        if (dBase < 950.0f) {
            int baseIdx = (u->team == 0) ? bd.baseRed : bd.baseBlue;
            goal = (baseIdx >= 0) ? g.units[baseIdx].pos : v2(LANE_CENTER_X, goalY);
        } else {
            goal = v2(laneX(u->lane, goalY), goalY);
        }
        {
            Vec2 d = vnorm(vsub(goal, u->pos));
            u->pos = vadd(u->pos, vmul(d, unitSpeed(u) * dt));
            u->pos.x = clampf(u->pos.x, 30.0f, WORLD_W - 30.0f);
            u->pos.y = clampf(u->pos.y, 30.0f, WORLD_H - 30.0f);
        }
    }
}

/* ------------------------------ AI ---------------------------------------- */
static void aiHero(Unit *u, float dt) {
    const HeroDef *d = &HEROES[u->heroIdx];
    Vec2 home = fountainPos(u->team);
    int t;

    if (u->stunTimer > 0.0f) { u->stunTimer -= dt; return; }

    /* AI 自动出装：钱够了就买一件还没买的（和网页版 AI 一致） */
    if (u->gold > 620.0f) {
        int id;
        for (id = 5; id >= 0; --id) {
            if (!(u->itemMask & (1 << id)) && u->gold >= ITEMS[id].price) {
                buyItem(u, id);
                break;
            }
        }
    }

    /* 技能点自动分配（玩家手动加） */
    while (!u->isPlayer && u->skillPoints > 0) {
        if (canUpgrade(u, 2) && (u->level >= 6 || u->skillRank[2] == 0)) upgradeSkill(u, 2);
        else if (canUpgrade(u, 0)) upgradeSkill(u, 0);
        else if (canUpgrade(u, 1)) upgradeSkill(u, 1);
        else break;
    }

    /* 残血回泉水 */
    if (u->hp < u->maxHp * 0.3f) {
        if (vdist(u->pos, home) > FOUNTAIN_RADIUS * 0.5f) moveToward(u, home, dt);
        return;
    }

    /* 附近有敌人：打最近的那个 */
    t = findNearestEnemyOfTeam(u->pos, u->team, 620.0f);
    if (t >= 0) {
        Unit *o = &g.units[t];
        float dist = vdist(u->pos, o->pos) - o->radius;
        if (dist > u->range * 0.9f) {
            moveToward(u, o->pos, dt);
        } else if (u->atkTimer <= 0.0f) {
            u->atkTimer = 1.0f / u->aspd;
            if (u->ranged) fireProjectile((int)(u - g.units), u->pos, o->pos, 950.0f, u->atk, 12.0f);
            else applyDamage(u, o, u->atk, 0);
        }
        /* 技能：能放就放 */
        if (u->skillRank[2] > 0 && dist < d->sk[2].range) castSkill(u, 2, o->pos);
        else if (u->skillRank[0] > 0 && dist < d->sk[0].range) castSkill(u, 0, o->pos);
        return;
    }

    /* 没有敌人：推进到对方外塔前 */
    {
        float pushY = (u->team == 0) ? (RED_TOWER_Y + 160.0f) : (BLUE_TOWER_Y - 160.0f);
        Vec2 goal = v2(laneX(u->lane, pushY), pushY);
        if (vdist(u->pos, goal) > 60.0f) moveToward(u, goal, dt);
    }
}

/* ------------------------------ 更新 -------------------------------------- */
static void updateUnitCommon(Unit *u, float dt) {
    if (u->atkTimer > 0.0f) u->atkTimer -= dt;
    if (u->slowTimer > 0.0f) u->slowTimer -= dt;
    if (u->hasteTimer > 0.0f) u->hasteTimer -= dt;
    if (u->hitFlash > 0.0f) u->hitFlash -= dt * 3.0f;
    if (u->recallChannel > 0.0f) {
        u->recallChannel -= dt;
        if (u->recallChannel <= 0.0f) {
            u->pos = fountainPos(u->team);
            u->recallChannel = 0.0f;
        }
    }
    if (u->kind == K_HERO) {
        int i;
        for (i = 0; i < 3; ++i) if (u->skillCd[i] > 0.0f) u->skillCd[i] -= dt;
        if (u->mana < u->maxMana) u->mana = clampf(u->mana + u->manaRegen * dt, 0.0f, u->maxMana);
        u->gold += PASSIVE_GOLD * dt;
    }
}

static void updateTower(Unit *u, float dt) {
    int t;
    if (!u->alive) return;
    if (u->atkTimer > 0.0f) u->atkTimer -= dt;
    t = findTarget(u, u->range, 0);
    if (t < 0) return;
    if (u->atkTimer <= 0.0f) {
        u->atkTimer = 1.0f / u->aspd;
        fireProjectile((int)(u - g.units), u->pos, g.units[t].pos, 800.0f, u->atk, 14.0f);
    }
}

static void updateProjs(float dt) {
    int i, j;
    for (i = 0; i < g.projCount; ++i) {
        Proj *p = &g.projs[i];
        if (!p->alive) continue;
        p->pos = vadd(p->pos, vmul(p->vel, dt));
        p->life -= dt;
        if (p->life <= 0.0f) { p->alive = 0; continue; }
        for (j = 0; j < g.unitCount; ++j) {
            Unit *o = &g.units[j];
            if (!o->alive || o->team == p->team) continue;
            if (vdist(p->pos, o->pos) <= o->radius + p->radius) {
                Unit *src = (p->owner >= 0 && p->owner < g.unitCount) ? &g.units[p->owner] : NULL;
                applyDamage(src, o, p->dmg, 0);
                p->alive = 0;
                break;
            }
        }
    }
}

static void updateFountain(float dt) {
    int i;
    for (i = 0; i < g.unitCount; ++i) {
        Unit *u = &g.units[i];
        if (!u->alive || u->kind != K_HERO) continue;
        if (vdist(u->pos, fountainPos(u->team)) <= FOUNTAIN_RADIUS) {
            u->hp = clampf(u->hp + u->maxHp * FOUNTAIN_HP_REGEN * dt, 0.0f, u->maxHp);
            u->mana = clampf(u->mana + u->maxMana * FOUNTAIN_MP_REGEN * dt, 0.0f, u->maxMana);
        }
    }
}

static void updateHeroesRespawn(float dt) {
    int i;
    for (i = 0; i < g.unitCount; ++i) {
        Unit *u = &g.units[i];
        if (u->kind != K_HERO || u->alive) continue;
        u->atkTimer -= dt;       /* 负值累计 = 复活倒计时 */       /* 用 atkTimer 当复活计时器（负值计数） */
        if (u->atkTimer <= -1.0f * (RESPAWN_BASE + RESPAWN_PER_LV * (float)u->level)) {
            u->alive = 1;
            u->hp = u->maxHp;
            u->mana = u->maxMana;
            u->atkTimer = 0.0f;
            u->pos = fountainPos(u->team);
            if (u->isPlayer) pushLog("已复活，回到泉水");
        }
    }
}

static void updatePacks(float dt) {
    int i, j;
    for (i = 0; i < g_packCount; ++i) {
        HealPack *pk = &g_packs[i];
        if (pk->cd > 0.0f) { pk->cd -= dt; continue; }
        for (j = 0; j < g.unitCount; ++j) {
            Unit *u = &g.units[j];
            if (!u->alive || u->kind != K_HERO) continue;
            if (vdist(u->pos, pk->pos) > 46.0f) continue;
            /* 自家血包：满血不浪费；敌方血包：满血也能抢 */
            if (pk->team == u->team && u->hp > u->maxHp * 0.98f) continue;
            u->hp = clampf(u->hp + u->maxHp * 0.32f, 0.0f, u->maxHp);
            u->mana = clampf(u->mana + u->maxMana * 0.32f, 0.0f, u->maxMana);
            pk->cd = 70.0f;
            if (u->isPlayer) pushLog(pk->team == u->team ? "拾取自家血包" : "抢到敌方血包");
            break;
        }
    }
}

static void updateWaves(float dt) {
    g.waveTimer -= dt;
    if (g.waveTimer <= 0.0f) {
        g.waveTimer = WAVE_INTERVAL;
        spawnWave();
    }
}

static void updateAI(float dt) {
    int i;
    for (i = 0; i < g.unitCount; ++i) {
        Unit *u = &g.units[i];
        if (!u->alive) continue;
        if (u->kind == K_HERO && !u->isPlayer) aiHero(u, dt);
    }
}

static void separate(float dt) {
    int i, j;
    (void)dt;
    for (i = 0; i < g.unitCount; ++i) {
        Unit *a = &g.units[i];
        if (!a->alive || a->kind == K_TOWER || a->kind == K_BASE) continue;
        for (j = i + 1; j < g.unitCount; ++j) {
            Unit *b = &g.units[j];
            Vec2 d, n;
            float minD, dist, push;
            int aHero, bHero;
            if (!b->alive || b->kind == K_TOWER || b->kind == K_BASE) continue;
            d = vsub(a->pos, b->pos);
            minD = a->radius + b->radius;
            dist = vlen(d);
            if (dist >= minD || dist <= 0.001f) continue;

            n = vmul(d, 1.0f / dist);
            push = (minD - dist) * 0.5f;
            aHero = (a->kind == K_HERO);
            bHero = (b->kind == K_HERO);

            if (aHero && bHero) continue;                 /* 英雄之间不互相挤 */
            if (aHero) { b->pos = vsub(b->pos, vmul(n, push)); continue; }
            if (bHero) { a->pos = vadd(a->pos, vmul(n, push)); continue; }

            if (a->team == b->team) {
                /* 友军挡路：小兵主要沿切向滑过去，别被顶回原地堆成一团 */
                Vec2 t = v2(-n.y, n.x);
                float sgn = (vdot(t, v2(0.0f, (a->team == 0) ? -1.0f : 1.0f)) >= 0.0f) ? 1.0f : -1.0f;
                a->pos = vadd(a->pos, vadd(vmul(t, push * 0.9f * sgn), vmul(n, push * 0.25f)));
                b->pos = vsub(b->pos, vmul(n, push * 0.25f));
            } else {
                a->pos = vadd(a->pos, vmul(n, push));
                b->pos = vsub(b->pos, vmul(n, push));
            }
        }
    }
}

static void gameUpdate(float dt) {
    int i;
    if (g.state != 0) return;
    g.time += dt;

    for (i = 0; i < g.unitCount; ++i) {
        Unit *u = &g.units[i];
        if (!u->alive) continue;
        updateUnitCommon(u, dt);
        if (u->kind == K_TOWER || u->kind == K_BASE) updateTower(u, dt);
        else if (u->kind == K_MINION) updateMinion(u, dt);
    }

    updateAI(dt);
    updateProjs(dt);
    updateFountain(dt);
    updatePacks(dt);
    updateWaves(dt);
    updateHeroesRespawn(dt);
    separate(dt);
}

/* ------------------------------ 渲染 -------------------------------------- */
#define VIEW_W 46
#define VIEW_H 19
#define CELL_X 42.0f     /* 每格多少世界单位（横向） */
#define CELL_Y 62.0f     /* 纵向密一点，竖屏比例 */

static void setColor(int r, int g0, int b) { printf("\x1b[38;2;%d;%d;%dm", r, g0, b); }
static void resetColor(void) { printf("\x1b[0m"); }

static void drawBar(const char *label, float v, float max, int width, int rr, int gg, int bb) {
    int n = (int)(clampf(v / (max > 0.0f ? max : 1.0f), 0.0f, 1.0f) * (float)width);
    int i;
    printf("%s", label);
    setColor(rr / 2, gg / 2, bb / 2);
    printf("[");
    for (i = 0; i < width; ++i) printf(i < n ? "#" : ".");
    printf("]");
    resetColor();
    printf(" %4d/%-4d", (int)v, (int)max);
}

static void renderGame(void) {
    static char grid[VIEW_H][VIEW_W + 1];
    static int  col[VIEW_H][VIEW_W];     /* 0 地面 1 蓝 2 红 3 塔 4 水晶 5 玩家 */
    Unit *p = (g.player >= 0 && g.player < g.unitCount) ? &g.units[g.player] : NULL;
    Vec2 cam = p ? p->pos : v2(LANE_CENTER_X, BLUE_BASE_Y);
    float x0 = cam.x - (float)VIEW_W * CELL_X * 0.5f;
    float y0 = cam.y - (float)VIEW_H * CELL_Y * 0.55f;
    int i, r, c;

    for (r = 0; r < VIEW_H; ++r) {
        for (c = 0; c < VIEW_W; ++c) { grid[r][c] = ' '; col[r][c] = 0; }
        grid[r][VIEW_W] = '\0';
    }

    /* 兵线 */
    for (i = 0; i < g.laneCount; ++i) {
        for (r = 0; r < VIEW_H; ++r) {
            int cc;
            for (cc = 0; cc < VIEW_W; ++cc) {
                Vec2 wp = v2(x0 + ((float)cc + 0.5f) * CELL_X, y0 + ((float)r + 0.5f) * CELL_Y);
                float lx = laneX(i, wp.y);
                if (fabsf(wp.x - lx) < 34.0f) {
                    grid[r][cc] = '.';
                    col[r][cc] = 6;
                }
            }
        }
    }

    /* 塔后血包：自家绿色、敌方橙色，冷却中不显示 */
    for (i = 0; i < g_packCount; ++i) {
        int cc, rr;
        if (g_packs[i].cd > 0.0f) continue;
        cc = (int)((g_packs[i].pos.x - x0) / CELL_X);
        rr = (int)((g_packs[i].pos.y - y0) / CELL_Y);
        if (cc < 0 || cc >= VIEW_W || rr < 0 || rr >= VIEW_H) continue;
        grid[rr][cc] = '+';
        col[rr][cc] = (g_packs[i].team == 0) ? 7 : 8;
    }

    /* 单位（后画的盖前面） */
    for (i = 0; i < g.unitCount; ++i) {
        Unit *u = &g.units[i];
        int cc, rr;
        char ch;
        if (!u->alive) continue;
        cc = (int)((u->pos.x - x0) / CELL_X);
        rr = (int)((u->pos.y - y0) / CELL_Y);
        if (cc < 0 || cc >= VIEW_W || rr < 0 || rr >= VIEW_H) continue;

        switch (u->kind) {
            case K_HERO:   ch = u->isPlayer ? '@' : (u->team == 0 ? 'H' : 'E'); break;
            case K_MINION: ch = u->ranged ? 'r' : 'm'; break;
            case K_TOWER:  ch = 'T'; break;
            default:       ch = 'B'; break;
        }
        grid[rr][cc] = ch;
        col[rr][cc] = u->isPlayer ? 5 : (u->team == 0 ? 1 : 2);
        if (u->kind == K_TOWER || u->kind == K_BASE)
            col[rr][cc] = u->team == 0 ? 3 : 4;
    }

    printf("\x1b[H");        /* 只把光标挪回左上角，不整屏清，闪烁小很多 */

    /* 顶部状态 */
    if (p != NULL) {
        const HeroDef *d = &HEROES[p->heroIdx];
        printf(" VerticalRift · 控制台版   %02d:%02d   第 %d 波",
               (int)(g.time / 60.0f), (int)fmodf(g.time, 60.0f), g.waveIndex);
        if (g.state == 0 && g.waveIndex == 0)
            printf("（下一波 %d 秒）", (int)ceilf(g.waveTimer));
        printf("  (WASD 移动 / 1-3 技能 / B 买装 / R 回城)\n");
        printf(" %s · %s  Lv.%d  金 %d   K/D %d/%d\n",
               d->name, d->role, p->level, (int)p->gold, p->kills, p->deaths);
        printf(" ");
        drawBar("HP", p->hp + p->shield, p->maxHp, 22, 80, 220, 140);
        printf("  ");
        drawBar("MP", p->mana, p->maxMana, 12, 90, 150, 240);
        printf("\n ");
        drawBar("XP", p->xp, xpNeeded(p->level), 22, 220, 190, 80);
        printf("  技能点 %d", p->skillPoints);
        {
            int k;
            for (k = 0; k < 3; ++k) {
                int rank = p->skillRank[k];
                if (rank <= 0) {
                    printf("  [%d]未学", k + 1);
                } else if (p->skillCd[k] > 0.0f) {
                    printf("  [%d]%s %.1fs", k + 1, HEROES[p->heroIdx].sk[k].name,
                           p->skillCd[k]);
                } else {
                    printf("  [%d]%s %d级", k + 1, HEROES[p->heroIdx].sk[k].name, rank);
                }
            }
        }
        printf("\x1b[K\n");
    }

    /* 地图 */
    {
        int lastCol = -1;
        for (r = 0; r < VIEW_H; ++r) {
            printf(" ");
            for (c = 0; c < VIEW_W; ++c) {
                int cc = col[r][c];
                char ch = grid[r][c];
                if (cc != lastCol) {
                    switch (cc) {
                        case 0:  resetColor(); break;
                        case 1:  setColor(90, 170, 255); break;   /* 蓝方 */
                        case 2:  setColor(255, 110, 110); break;  /* 红方 */
                        case 3:  setColor(120, 200, 255); break;  /* 蓝塔 */
                        case 4:  setColor(255, 150, 150); break;  /* 红塔 */
                        case 5:  setColor(255, 235, 120); break;  /* 玩家 */
                        case 6:  setColor(70, 90, 110); break;    /* 路面 */
                        case 7:  setColor(120, 240, 170); break;  /* 自家血包 */
                        case 8:  setColor(255, 170, 90); break;   /* 敌方血包 */
                        default: resetColor(); break;
                    }
                    lastCol = cc;
                }
                putchar(ch == ' ' ? ' ' : ch);
            }
            printf("\x1b[K\n");
        }
        resetColor();
        printf("\x1b[K\n");
    }

    /* 事件日志 */
    {
        int k;
        for (k = 0; k < 4; ++k) {
            if (g.log[k][0] == '\0') continue;
            if (g.time - g.logT[k] > 8.0f) continue;
            printf(" · %s\n", g.log[k]);
        }
    }

    if (p != NULL) {
        int highBlue = 0, highRed = 0, k;
        for (k = 0; k < MAX_LANES; ++k) {
            if (unitAlive(bd.highBlue[k])) highBlue++;
            if (unitAlive(bd.highRed[k])) highRed++;
        }
        printf(" 高地塔 蓝 %d/3  红 %d/3   水晶 蓝 %d  红 %d\n",
               highBlue, highRed,
               unitAlive(bd.baseBlue) ? (int)g.units[bd.baseBlue].hp : 0,
               unitAlive(bd.baseRed) ? (int)g.units[bd.baseRed].hp : 0);
    }

    if (g_shopOpen && p != NULL) {
        int k, owned = 0;
        printf("\x1b[K\n · 装备商店（按 1-6 购买，B 关闭）  金币 %d\n", (int)p->gold);
        for (k = 0; k < 6; ++k) {
            int has = (p->itemMask & (1 << k)) ? 1 : 0;
            if (has) owned++;
            printf("   %d.%s %d%s", k + 1, ITEMS[k].name, (int)ITEMS[k].price,
                   has ? "(已购)" : "");
            if (k == 2) printf("\n");
        }
        printf("\n   已出装 %d/6\n", owned);
    }
    fflush(stdout);
}

/* ------------------------------ 输入 -------------------------------------- */
static void handleInput(int key, float dt) {
    Unit *p = (g.player >= 0 && g.player < g.unitCount) ? &g.units[g.player] : NULL;
    static float holdT[4] = { 0, 0, 0, 0 };   /* 上 下 左 右 的“按住”余量 */
    static Vec2  holdDir = { 0, 0 };
    int i;

    if (p == NULL || !p->alive) {
        for (i = 0; i < 4; ++i) holdT[i] = 0.0f;
        return;
    }

    if (key == 'q' || key == 'Q') { g_running = 0; return; }

    /* 商店打开时，数字键买对应装备 */
    if (g_shopOpen) {
        if (key >= '1' && key <= '6') {
            int id = key - '1';
            if (buyItem(p, id)) {
                char buf[96];
                sprintf(buf, "买下 %s（-%.0f 金）", ITEMS[id].name, ITEMS[id].price);
                pushLog(buf);
            } else pushLog("买不了：金币不足或已拥有");
        } else if (key == 'b' || key == 'B' || key == 27) {
            g_shopOpen = 0;
        }
        return;
    }

    /* 方向键：终端有按键自动重复，按一下给 0.28 秒余量 */
    if (key == 'w' || key == 'W') { holdDir = v2(0, -1); holdT[0] = 0.28f; }
    else if (key == 's' || key == 'S') { holdDir = v2(0, 1); holdT[1] = 0.28f; }
    else if (key == 'a' || key == 'A') { holdDir = v2(-1, 0); holdT[2] = 0.28f; }
    else if (key == 'd' || key == 'D') { holdDir = v2(1, 0); holdT[3] = 0.28f; }

    /* 技能 */
    if (key >= '1' && key <= '3') {
        int idx = key - '1';
        int t = findTarget(p, HEROES[p->heroIdx].sk[idx].range, 1);
        Vec2 aim = (t >= 0) ? g.units[t].pos : vadd(p->pos, v2(0, p->team == 0 ? -1.0f : 1.0f));
        if (canUpgrade(p, idx)) {
            upgradeSkill(p, idx);      /* 第一下点技能＝加点，和网页版一致的手感 */
            pushLog("技能升级");
        } else {
            castSkill(p, idx, aim);
        }
    }

    /* 普攻 */
    if (key == 'j' || key == 'J') {
        int t = findTarget(p, p->range, 1);
        if (t >= 0 && p->atkTimer <= 0.0f) {
            p->atkTimer = 1.0f / p->aspd;
            if (p->ranged) fireProjectile((int)(p - g.units), p->pos, g.units[t].pos, 1000.0f, p->atk, 12.0f);
            else applyDamage(p, &g.units[t], p->atk, 0);
        }
    }

    /* 商店：只在自家泉水附近能开（和网页版一致） */
    if (key == 'b' || key == 'B') {
        if (vdist(p->pos, fountainPos(p->team)) <= BUY_RANGE) {
            g_shopOpen = 1;
        } else {
            pushLog("回泉水才能买装备（按 R 回城）");
        }
    }

    /* 回城 */
    if (key == 'r' || key == 'R') {
        if (p->recallChannel <= 0.0f) {
            p->recallChannel = 3.0f;
            pushLog("回城引导 3 秒，移动会打断");
        }
    }

    /* 移动：按住的方向还有余量就走 */
    for (i = 0; i < 4; ++i) if (holdT[i] > 0.0f) holdT[i] -= dt;
    if (holdT[0] > 0.0f || holdT[1] > 0.0f || holdT[2] > 0.0f || holdT[3] > 0.0f) {
        Vec2 d = vnorm(holdDir);
        p->pos = vadd(p->pos, vmul(d, unitSpeed(p) * dt));
        p->pos.x = clampf(p->pos.x, 30.0f, WORLD_W - 30.0f);
        p->pos.y = clampf(p->pos.y, 30.0f, WORLD_H - 30.0f);
        p->recallChannel = 0.0f;
    }

    /* 玩家也自动普攻（和网页版一致：站桩会自动打最近的敌人） */
    if (p->atkTimer <= 0.0f) {
        int t = findTarget(p, p->range, 1);
        if (t >= 0) {
            p->atkTimer = 1.0f / p->aspd;
            if (p->ranged) fireProjectile((int)(p - g.units), p->pos, g.units[t].pos, 1000.0f, p->atk, 12.0f);
            else applyDamage(p, &g.units[t], p->atk, 0);
        }
    }
}

/* ------------------------------ 初始化 ------------------------------------ */
static void resetGame(int laneCount, int teamSize, int mode, int heroIdx) {
    memset(&g, 0, sizeof(g));
    g.laneCount = laneCount;
    g_laneCount = laneCount;
    g.teamSize = teamSize;
    g.state = 0;
    g.time = 0.0f;
    g.waveTimer = FIRST_WAVE_TIME;
    g.player = -1;
    (void)mode;

    buildMap();

    /* 玩家：走中路 */
    g.player = spawnHero(0, heroIdx, v2(laneX(1, BLUE_BASE_Y - 120.0f), BLUE_BASE_Y - 120.0f), 1, 1);

    /* 队友与对手：按路轮流分配，站位错开一点免得叠在一起 */
    {
        int idx;
        for (idx = 1; idx < teamSize; ++idx) {
            int li = idx % laneCount;
            float y = BLUE_BASE_Y - 150.0f - (float)idx * 46.0f;
            spawnHero(0, (heroIdx + idx) % HERO_COUNT, v2(laneX(li, y), y), li, 0);
        }
        for (idx = 0; idx < teamSize; ++idx) {
            int li = idx % laneCount;
            float y = RED_BASE_Y + 150.0f + (float)idx * 46.0f;
            spawnHero(1, (heroIdx + 2 + idx) % HERO_COUNT, v2(laneX(li, y), y), li, 0);
        }
    }

    pushLog("对局开始：推掉对面水晶获胜（高地塔全灭后水晶才可打）");
}

/* ------------------------------ 选英雄 ------------------------------------ */
static int selectHero(void) {
    int i, chosen = -1, len = 0;
    char buf[4];
    term_clear();
    printf("  ================ 选择英雄 ================\n\n");
    for (i = 0; i < HERO_COUNT; ++i) {
        printf("%2d.%-5s %-3s  ", i + 1, HEROES[i].name, HEROES[i].role);
        if ((i % 3) == 2) printf("\n");
    }
    printf("\n  输入编号后回车（直接回车＝随机）：");
    fflush(stdout);
    for (;;) {
        int k = term_key();
        if (k == '\r' || k == '\n') break;
        if (k >= '0' && k <= '9' && len < 2) {
            buf[len++] = (char)k;
            printf("%c", k);
            fflush(stdout);
        } else if ((k == 127 || k == 8) && len > 0) {
            len--;
            printf("\b \b");
            fflush(stdout);
        }
        term_sleep_ms(10);
    }
    if (len > 0) {
        int v = 0;
        for (i = 0; i < len; ++i) v = v * 10 + (buf[i] - '0');
        if (v >= 1 && v <= HERO_COUNT) chosen = v - 1;
    }
    if (chosen < 0) chosen = rand() % HERO_COUNT;
    printf("\n  你选择了：%s（%s）\n", HEROES[chosen].name, HEROES[chosen].role);
    term_sleep_ms(650);
    return chosen;
}

/* ------------------------------ 主循环 ------------------------------------ */
static float nowSeconds(void) {
#if PLATFORM_WIN
    static LARGE_INTEGER freq;
    static int init = 0;
    LARGE_INTEGER c;
    if (!init) { QueryPerformanceFrequency(&freq); init = 1; }
    QueryPerformanceCounter(&c);
    return (float)c.QuadPart / (float)freq.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (float)ts.tv_sec + (float)ts.tv_nsec / 1e9f;
#endif
}

int main(int argc, char **argv) {
    int i;
    int laneCount = 3, teamSize = 5;
    int demo = 0;
    int heroPick = -1;          /* -1 = 进游戏前选英雄 */
    float demoSeconds = 0.0f;

    setvbuf(stdout, NULL, _IOFBF, 1 << 16);
    srand((unsigned)time(NULL));

    for (i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--demo") == 0) {
            demo = 1;
            if (i + 1 < argc) demoSeconds = (float)atof(argv[++i]);
            if (demoSeconds <= 0.0f) demoSeconds = 300.0f;
        } else if (strcmp(argv[i], "--hero") == 0 && i + 1 < argc) {
            heroPick = atoi(argv[++i]) - 1;
            if (heroPick < 0 || heroPick >= HERO_COUNT) heroPick = -1;
        } else if (strcmp(argv[i], "--1v1") == 0) { laneCount = 1; teamSize = 1; }
        else if (strcmp(argv[i], "--3v3") == 0) { laneCount = 2; teamSize = 3; }
        else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printf("VerticalRift 控制台版\n");
            printf("  --1v1 / --3v3   切换人数（默认 5v5 三路）\n");
            printf("  --demo [秒数]   无人操作跑一段，打印战况（默认 300 秒）\n");
            printf("  --hero N        直接选第 N 个英雄（跳过选择界面，N=1..48）\n");
            printf("操作：WASD 移动，1/2/3 技能（有技能点时为加点），J 普攻，\n");
            printf("      B 泉水买装，R 回城，Q 退出\n");
            return 0;
        }
    }

    if (demo) {
        resetGame(laneCount, teamSize, 0, 0);
    }

    if (demo) {
        /* 无人演示：固定步长推进，不读键盘，方便自动验证 */
        const float dt = 1.0f / 60.0f;
        float t = 0.0f;
        int lastReport = 0;
        while (t < demoSeconds && g.state == 0) {
            gameUpdate(dt);
            t += dt;
            if ((int)t / 30 > lastReport) {
                lastReport = (int)t / 30;
                {
                    int mi, bMin = 0, rMin = 0;
                    float ymin = 9e9f, ymax = -9e9f;
                    int bKill = 0, rKill = 0;
                    for (mi = 0; mi < g.unitCount; ++mi) {
                        Unit *uu = &g.units[mi];
                        if (uu->kind == K_MINION && uu->alive) {
                            if (uu->team == 0) bMin++; else rMin++;
                            if (uu->pos.y < ymin) ymin = uu->pos.y;
                            if (uu->pos.y > ymax) ymax = uu->pos.y;
                        }
                        if (uu->kind == K_HERO) {
                            if (uu->team == 0) bKill += uu->kills; else rKill += uu->kills;
                        }
                    }
                    printf("        小兵 蓝%d 红%d  y范围 %.0f~%.0f   英雄击杀 蓝%d 红%d\n",
                           bMin, rMin, ymin > 8e9f ? 0.0f : ymin, ymax < -8e9f ? 0.0f : ymax, bKill, rKill);
                }
                {
                    int oi; float bOut = 0.0f, rOut = 0.0f;
                    for (oi = 0; oi < laneCount; ++oi) {
                        if (unitAlive(bd.outerBlue[oi])) bOut += g.units[bd.outerBlue[oi]].hp;
                        if (unitAlive(bd.outerRed[oi]))  rOut += g.units[bd.outerRed[oi]].hp;
                    }
                    printf("        外塔血量 蓝 %.0f  红 %.0f\n", bOut, rOut);
                }
                printf("[演示 %3d 秒] 蓝塔高地 %d  红塔高地 %d  蓝水晶 %d  红水晶 %d  击杀 %d:%d\n",
                       (int)t,
                       unitAlive(bd.highBlue[0]) + (laneCount > 1 ? unitAlive(bd.highBlue[1]) : 0) +
                           (laneCount > 2 ? unitAlive(bd.highBlue[2]) : 0),
                       unitAlive(bd.highRed[0]) + (laneCount > 1 ? unitAlive(bd.highRed[1]) : 0) +
                           (laneCount > 2 ? unitAlive(bd.highRed[2]) : 0),
                       unitAlive(bd.baseBlue) ? (int)g.units[bd.baseBlue].hp : 0,
                       unitAlive(bd.baseRed) ? (int)g.units[bd.baseRed].hp : 0,
                       g.player >= 0 ? g.units[g.player].kills : 0,
                       g.player >= 0 ? g.units[g.player].deaths : 0);
                fflush(stdout);
            }
        }
        printf("\n演示结束：状态=%s  时长=%d 秒  单位数=%d\n",
               g.state == 0 ? "进行中" : (g.state == 1 ? "蓝方胜" : "红方胜"),
               (int)g.time, g.unitCount);
        return 0;
    }

    term_init();
    {
        if (heroPick < 0) heroPick = selectHero();
        const float dt = 1.0f / 60.0f;
        float acc = 0.0f, last = nowSeconds(), renderAcc = 0.0f;
        resetGame(laneCount, teamSize, 0, heroPick);
        term_clear();
        while (g_running) {
            float now = nowSeconds();
            float frame = now - last;
            int key;
            if (frame > 0.25f) frame = 0.25f;
            last = now;

            acc += frame;
            key = term_key();
            if (key) handleInput(key, dt);
            while (acc >= dt) {
                gameUpdate(dt);
                acc -= dt;
            }

            renderAcc += frame;
            if (renderAcc >= 0.1f) {          /* 10 FPS 刷新，终端不会闪 */
                renderAcc = 0.0f;
                renderGame();
            }
            term_sleep_ms(8);
            if (g.state != 0) {
                renderGame();
                printf("\n  对局结束：%s（按任意键退出）\n", g.state == 1 ? "蓝方胜利" : "红方胜利");
                fflush(stdout);
                while (term_key() == 0) term_sleep_ms(50);
                break;
            }
        }
    }
    term_restore();
    return 0;
}
