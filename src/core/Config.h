// =============================================================================
//  Config.h  ——  全部可调参数集中在此，方便平衡性调优
//  设计原则：数值只写一次，逻辑代码不出现魔法数字。
// =============================================================================
#pragma once
#include "Vec2.h"

namespace vr {

// -----------------------------------------------------------------------------
//  地图尺寸：竖屏 9:16，视野宽度刚好铺满地图，摄像机只做纵向滚动
// -----------------------------------------------------------------------------
namespace world_cfg {
    // 2026-11-15 地图扩容：1560×4600 → 1900×6000（面积 +59%）。
    // 三路之间留出更宽的野区，才放得下主宰 / 暴君和可穿越墙体。
    constexpr float WORLD_W = 1900.0f;   // 地图宽（三路 + 两侧野区；比视野宽，摄像机左右跟随）
    // 地图底部要留出约 0.42 屏的高度，否则摄像机滚到底时
    // 英雄会被顶到画面 80% 的位置，正好被技能按钮挡住。
    constexpr float WORLD_H = 6000.0f;   // 地图长（纵向推进）
    constexpr float VIEW_W  = 720.0f;    // 摄像机取景框
    constexpr float VIEW_H  = 1280.0f;

    // 结构关于 y=3000 对称：蓝基地 5460 ↔ 红基地 540，蓝塔 4560 ↔ 红塔 1440。
    constexpr float MAP_MID_Y    = 3000.0f;
    constexpr float BLUE_BASE_Y  = 5460.0f;
    constexpr float BLUE_TOWER_Y = 4560.0f;
    constexpr float RED_TOWER_Y  = 1440.0f;
    constexpr float RED_BASE_Y   = 540.0f;

    // 兼容旧单路常量：等于中路与兵线半宽。多路模式用 lane_cfg::CENTER_X。
    constexpr float LANE_CENTER_X = 950.0f;
    constexpr float LANE_HALF_W   = 150.0f;

    constexpr float BASE_RADIUS  = 64.0f;
    constexpr float TOWER_RADIUS = 50.0f;

    // 泉水：站在己方水晶旁边持续回血回蓝（王者荣耀式，脱战回城后能快速补满）
    constexpr float FOUNTAIN_RADIUS   = 240.0f;
    constexpr float FOUNTAIN_HP_REGEN = 0.11f;   // 每秒回最大生命的 11%
    constexpr float FOUNTAIN_MP_REGEN = 0.18f;   // 每秒回最大法力的 18%

    // 防御塔后侧的血包：己方英雄捡起回血，之后进冷却
    constexpr float HEAL_PACK_BACK   = 148.0f;   // 放在塔后多远处（朝己方基地一侧）
    constexpr float HEAL_PACK_RADIUS = 66.0f;    // 拾取范围
    constexpr float HEAL_PACK_CD     = 70.0f;
    constexpr float HEAL_PACK_HP     = 0.30f;    // 回最大生命的 30%
    constexpr float HEAL_PACK_MP     = 0.25f;
}

// -----------------------------------------------------------------------------
//  多路车道
//  1v1 / 冒险 = 单路；3v3 = 双路；5v5 = 三路。
//  每条路有自己的兵线中心 x、半宽，塔与水晶建在各自的 centerX 上。
// -----------------------------------------------------------------------------
namespace lane_cfg {
    constexpr int MAX_LANES = 3;

    // 基地处的兵线中心 x（三路在这里从泉水出发）
    // 中路与旧单路 LANE_CENTER_X 一致，保证 1v1 完全不变
    constexpr float CENTER_X[MAX_LANES] = { 580.0f, 950.0f, 1320.0f };
    constexpr float HALF_W   = 150.0f;   // 各路兵线半宽

    // ---- 弯道 ----
    // 边路不是一条直竖线，而是从己方泉水斜着绕出去、到河道附近拐一下、
    // 再斜着绕回对方泉水。中路保持直线，于是整张图是
    // “上下路绕弯 + 中路直插”的三路结构。
    //
    // 外扩量按三角波算：f = 1 - |2t - 1|，t = 0 在红方基地、1 在蓝方基地。
    // 之所以不用正弦：正弦在中点斜率为 0，边路中段会退化成一条竖直直线，
    // 玩家在同一屏里根本看不出弯；三角波除了河道那一个拐点以外全程都在斜。
    constexpr float BEND_AMP = 230.0f;
    constexpr float BEND_ROUND = 0.16f;   // 河道拐点处的圆角范围（避免硬折角）
}

// -----------------------------------------------------------------------------
//  地图装饰物：草丛（可隐身）与河道，渲染与逻辑共用同一份坐标
// -----------------------------------------------------------------------------
namespace map_cfg {
    struct BushDef { float x, y, rx, ry; };

    // 2026-11-15：草丛 8 → 16。除了原来的两路之间，新增河道两侧与外侧野区的
    // 伏击点，绕后、抢暴君 / 主宰时都有地方藏人。
    inline constexpr BushDef kBushes[16] = {
        {  660.0f, 4000.0f, 78.0f, 94.0f },
        { 1240.0f, 4000.0f, 78.0f, 94.0f },
        {  660.0f, 3400.0f, 78.0f, 94.0f },
        { 1240.0f, 3400.0f, 78.0f, 94.0f },
        {  660.0f, 2600.0f, 78.0f, 94.0f },
        { 1240.0f, 2600.0f, 78.0f, 94.0f },
        {  660.0f, 2000.0f, 78.0f, 94.0f },
        { 1240.0f, 2000.0f, 78.0f, 94.0f },
        // 外侧野区（贴着地图边）
        {  170.0f, 3900.0f, 70.0f, 86.0f },
        { 1730.0f, 3900.0f, 70.0f, 86.0f },
        {  170.0f, 2100.0f, 70.0f, 86.0f },
        { 1730.0f, 2100.0f, 70.0f, 86.0f },
        // 河道两侧：抢暴君 / 主宰前可以在这里蹲一手
        {  600.0f, 2880.0f, 72.0f, 88.0f },
        { 1300.0f, 2880.0f, 72.0f, 88.0f },
        {  600.0f, 3120.0f, 72.0f, 88.0f },
        { 1300.0f, 3120.0f, 72.0f, 88.0f },
    };
    constexpr int   BUSH_COUNT = 16;
    constexpr float RIVER_Y0 = 2900.0f;
    constexpr float RIVER_Y1 = 3100.0f;

    // ---- 中立野怪营地 ----
    // kind: 0=战狼(攻击) 1=灵鹿(移速) 2=红buff 3=蓝buff
    //       4=双狼 5=蜥蜴 6=三猪 7=河道蟹 8=暴君 9=主宰 10=石甲虫
    // count = 一个营地放几只；minLanes = 至少几条路才启用（1v1 只有单路，
    // 多路地图的野区落在两路之间，单路模式下那位置正好是兵线，所以不刷）。
    struct CampDef {
        float x, y;
        int   kind;
        int   count;
        int   minLanes;   // 至少几条路才启用
        int   maxLanes;   // 最多几条路（单路专属营地填 1）
        float respawn;
    };

    inline constexpr CampDef kCamps[] = {
        // ===== 单路地图（1v1 / 冒险）专属：兵线两侧 =====
        {  620.0f, 3900.0f, 0, 1, 1, 1, 30.0f },
        { 1280.0f, 3900.0f, 1, 1, 1, 1, 30.0f },
        { 1280.0f, 2100.0f, 0, 1, 1, 1, 30.0f },
        {  620.0f, 2100.0f, 1, 1, 1, 1, 30.0f },

        // ===== 多路地图（3v3 / 5v5）：两路之间 + 外侧野区，中心对称 =====
        // 我方（下半区，蓝塔在 y=4560）
        {  660.0f, 4180.0f,  2, 1, 2, 3, 60.0f },   // 红 buff（攻击）
        { 1240.0f, 4180.0f,  3, 1, 2, 3, 60.0f },   // 蓝 buff（攻速+移速）
        {  660.0f, 3800.0f,  4, 2, 2, 3, 30.0f },   // 双狼
        { 1240.0f, 3800.0f,  5, 1, 2, 3, 30.0f },   // 蜥蜴
        {  660.0f, 3450.0f,  6, 3, 2, 3, 30.0f },   // 三猪
        { 1240.0f, 3450.0f, 10, 2, 2, 3, 35.0f },   // 石甲虫
        // 敌方（上半区，关于地图中心 180° 对称）
        { 1240.0f, 1820.0f,  2, 1, 2, 3, 60.0f },
        {  660.0f, 1820.0f,  3, 1, 2, 3, 60.0f },
        { 1240.0f, 2200.0f,  4, 2, 2, 3, 30.0f },
        {  660.0f, 2200.0f,  5, 1, 2, 3, 30.0f },
        { 1240.0f, 2550.0f,  6, 3, 2, 3, 30.0f },
        {  660.0f, 2550.0f, 10, 2, 2, 3, 35.0f },
        // 河道：暴君 / 主宰（击杀给全队增益，重生 2 分钟）
        {  650.0f, 3000.0f,  8, 1, 2, 3, 120.0f },   // 暴君
        { 1250.0f, 3000.0f,  9, 1, 2, 3, 120.0f },   // 主宰
    };
    constexpr int CAMP_COUNT = static_cast<int>(sizeof(kCamps) / sizeof(kCamps[0]));
    constexpr float CAMP_RESPAWN = 55.0f;   // 兼容旧引用的默认重生间隔

    // -------------------------------------------------------------------------
    //  可穿越墙体
    //  只有位移类技能（冲刺 Dash / 瞬移 Blink / 闪现）能过去；走路会被挡住。
    //  墙体只放在野区，绝不覆盖兵线，避免小兵卡墙、兵线停摆。
    //  minLanes = 至少几条路才启用（5v5 三路才有意义）。
    // -------------------------------------------------------------------------
    struct WallDef { float x, y, w, h; int minLanes; };
    inline constexpr WallDef kWalls[4] = {
        {  700.0f, 3400.0f, 30.0f, 420.0f, 3 },
        { 1170.0f, 3400.0f, 30.0f, 420.0f, 3 },
        {  700.0f, 2180.0f, 30.0f, 420.0f, 3 },
        { 1170.0f, 2180.0f, 30.0f, 420.0f, 3 },
    };
    constexpr int WALL_COUNT = static_cast<int>(sizeof(kWalls) / sizeof(kWalls[0]));
}

// -----------------------------------------------------------------------------
//  视野（战争迷雾）
//  用户口径："两个闪现的范围" —— 闪现位移 250，视野半径就是 2 × 250 = 500。
//  只有敌方单位落在任一「我方存活单位」的视野圈内，才会在主画面 / 小地图上出现；
//  圈子外面一律不可见。防御塔与水晶同样提供视野，但半径略小一档。
//  注意：这只管「看得见」，不干预索敌与伤害结算，AI 与两端的战斗规则保持完全一致。
// -----------------------------------------------------------------------------
namespace vision_cfg {
    constexpr float FLASH_RANGE      = 250.0f;   // 闪现位移距离（summonDef(Flash).range）
    constexpr float RADIUS           = FLASH_RANGE * 2.0f;   // 英雄 / 小兵视野半径
    constexpr float STRUCTURE_RADIUS = RADIUS * 0.85f;       // 塔 / 水晶视野半径
    constexpr float STEALTH_REVEAL   = 120.0f;   // 草丛隐身要贴到这么近才暴露
}

// -----------------------------------------------------------------------------
//  召唤师技能
//  开局前从 10 个里选一个，冷却独立于英雄技能；效果全部由 World::castSummoner 实现。
// -----------------------------------------------------------------------------
enum class SummonKind : int {
    None = 0,
    Flash,      // 闪现：向指定方向位移一段距离
    Purify,     // 净化：解除控制并短暂免疫
    Execute,    // 终结：对残血敌人补真实伤害
    Sprint,     // 疾跑：大幅加速并移除减速
    Smite,      // 惩戒：对野怪与小兵造成伤害
    Rampage,    // 狂暴：增加伤害与吸血
    Weaken,     // 弱化：降低周围敌人输出
    Stun,       // 晕眩：眩晕身边所有敌人
    Interfere,  // 干扰：沉默敌方防御塔 / 己方塔无敌
    Heal,       // 治疗：回复自己与附近队友
    Count
};

constexpr int SUMMON_COUNT = static_cast<int>(SummonKind::Count) - 1;   // 不含 None

struct SummonDef {
    const wchar_t* name;
    const wchar_t* tip;
    float cooldown;
    float range;      // 施法 / 位移距离
    float value;      // 主要数值：伤害比例 / 加速比例 / 回复比例
    float duration;   // 持续时间
};

inline const SummonDef& summonDef(SummonKind k) {
    static const SummonDef defs[] = {
        { L"无",   L"",                     60.0f,   0.0f, 0.00f, 0.0f },
        { L"闪现", L"向指定方向位移",        90.0f, vision_cfg::FLASH_RANGE, 0.00f, 0.0f },
        { L"净化", L"解除并免疫控制 1.5 秒", 90.0f,   0.0f, 0.00f, 1.5f },
        { L"终结", L"对残血敌人造成斩杀伤害", 90.0f, 420.0f, 0.16f, 0.0f },
        { L"疾跑", L"大幅加速并移除减速",    90.0f,   0.0f, 0.45f, 8.0f },
        { L"惩戒", L"对野怪与小兵造成伤害",  30.0f, 330.0f, 620.0f, 0.0f },
        { L"狂暴", L"增加伤害与吸血 7 秒",   60.0f,   0.0f, 0.18f, 7.0f },
        { L"弱化", L"降低周围敌人输出",      75.0f, 300.0f, 0.35f, 4.0f },
        { L"晕眩", L"眩晕身边所有敌人",      90.0f, 280.0f, 0.90f, 0.0f },
        { L"干扰", L"沉默敌方防御塔",        60.0f, 420.0f, 4.00f, 0.0f },
        { L"治疗", L"回复自己与附近队友",    60.0f, 300.0f, 0.16f, 2.5f },
    };
    const int i = static_cast<int>(k);
    const int n = static_cast<int>(sizeof(defs) / sizeof(defs[0]));
    return defs[(i >= 0 && i < n) ? i : 0];
}

// 默认召唤师技能（与旧版"恢复"对齐，老玩家进游戏不会觉得少了什么）
constexpr SummonKind SUMMON_DEFAULT = SummonKind::Heal;

// -----------------------------------------------------------------------------
//  对局节奏
// -----------------------------------------------------------------------------
namespace match_cfg {
    constexpr float START_GOLD      = 300.0f; // 开局每人初始金币（2026-11-15 用户要求）
    constexpr float PASSIVE_GOLD    = 1.6f;   // 每秒被动金币：不补刀也不至于完全没经济
    constexpr float WAVE_INTERVAL   = 26.0f;  // 兵线间隔（秒）
    constexpr int   WAVE_SIZE       = 3;      // 每波小兵数
    constexpr float FIRST_WAVE_TIME = 4.0f;   // 首波延迟
    constexpr float MINION_GOLD     = 34.0f;
    constexpr float MINION_XP       = 65.0f;
    constexpr float TOWER_GOLD      = 220.0f;
    constexpr float HERO_KILL_GOLD  = 200.0f; // 击杀英雄（首次，满赏金）
    constexpr float ASSIST_GOLD     = 100.0f; // 助攻分到的一半（820 范围内同队英雄）
    // 赏金递减（王者荣耀式）：同一个人不停被击杀时越来越不值钱，
    // 击杀者连续拿人头则自己的赏金上涨，给劣势方留翻盘空间。
    constexpr float BOUNTY_MIN      = 60.0f;  // 死了很多次之后的保底赏金
    constexpr float BOUNTY_MAX      = 380.0f; // 连杀后的封顶赏金
    constexpr float BOUNTY_DECAY    = 0.72f;  // 每次被击杀，自己下一次的赏金 ×0.72
    constexpr float BOUNTY_STEP_UP  = 24.0f;  // 每拿一个人头，自己的赏金 +24
    // 金币飘字：低于这个值不弹（过滤每秒 1.6 的被动收入 / 客机快照里的零头）
    constexpr float GOLD_TEXT_MIN   = 6.0f;
    constexpr float XP_SHARE_RANGE  = 820.0f; // 经验共享半径
    constexpr int   MAX_LEVEL       = 15;
    // 15 级总成长要接近旧的 8 级，避免数值膨胀：每级按 0.5 级计
    constexpr float LEVEL_GROWTH     = 0.50f;
    constexpr float XP_BASE          = 90.0f;   // 1 级升 2 级所需经验
    constexpr float XP_STEP          = 30.0f;   // 每级递增
    // ---- 手动技能加点 ----
    constexpr int   SKILL_POINT_FIRST = 1;      // 1 级送 1 点
    constexpr int   ULT_UNLOCK_LEVEL = 4;       // 大招 4 级才能加
    constexpr float BASE_HEAL_RATE  = 0.09f;  // 泉水每秒回复最大生命百分比
    constexpr float BASE_HEAL_RANGE = 150.0f;
    // 泉水在水晶后方（更靠近己方边界），水晶本身不再提供回血
    constexpr float FOUNTAIN_OFFSET = 250.0f;
    // 高地塔：比外塔更靠前的一圈"高地"，和中央水晶拉开距离。
    // 150 时塔的基座（半径 78）几乎压在水晶光环（150）上，视觉上挤成一坨；
    // 挪到 430 之后，塔基外沿离水晶还有 200 左右，三条路各守一座。
    constexpr float HIGH_TOWER_OFFSET = 430.0f;
    constexpr float RESPAWN_BASE    = 6.0f;
    constexpr float RESPAWN_PER_LV  = 1.6f;
}

// -----------------------------------------------------------------------------
//  物理防御 / 法术防御
//  以前英雄只有血量一条线，法系和物理打过来一样疼，属性面板也没有这两项。
//  现在按职业给底值（坦克最厚、法师法防高但物防低），随等级成长，
//  减免用 MOBA 通用的 def/(def+K) 曲线：1 级约 8%~19%，满级 21%~29%，
//  既让"出装/等级"有实感，又不会把对拼节奏拖成磨血。
// -----------------------------------------------------------------------------
namespace def_cfg {
    constexpr float K               = 220.0f;   // 减免曲线常数：越大减伤越平缓
    constexpr float ARMOR_PER_LEVEL = 5.5f;
    constexpr float MRES_PER_LEVEL  = 4.5f;
    // 下标 = RoleClass（战士 / 坦克 / 刺客 / 法师 / 射手 / 辅助）
    constexpr float ARMOR_BASE[6] = { 36.0f, 52.0f, 26.0f, 20.0f, 22.0f, 26.0f };
    constexpr float MRES_BASE[6]  = { 28.0f, 42.0f, 22.0f, 34.0f, 20.0f, 28.0f };
}

// 共鸣系统：命中积累能量，满值后下一个技能被强化（本作的原创机制）
namespace resonance_cfg {
    constexpr float MAX            = 100.0f;
    constexpr float GAIN_ON_HIT    = 14.0f;   // 普攻命中
    constexpr float GAIN_ON_SKILL  = 26.0f;   // 技能命中
    constexpr float GAIN_ON_KILL   = 34.0f;   // 击杀单位
    constexpr float BOOST_DAMAGE   = 0.55f;   // 强化技能伤害加成
    constexpr float BOOST_RADIUS   = 0.30f;   // 强化技能范围加成
}

// -----------------------------------------------------------------------------
//  英雄职业
//  六大职业：战士 / 坦克 / 刺客 / 法师 / 射手 / 辅助，每个职业 5 名英雄（共 30）。
//  每个英雄的差异来自"数值 + 三个技能的 kind 组合"，不再另写逻辑分支，
//  所以加一个英雄只要在下面补一行数值和三个技能配置。
// -----------------------------------------------------------------------------
enum class Role : int {
    Blade = 0,     // 剑影   战士 · 近战爆发
    Guard,         // 铁卫   坦克 · 高血厚盾
    Assassin,      // 夜刃   刺客 · 高攻速斩杀
    Mage,          // 灵珑   法师 · 远程消耗
    Storm,         // 雷咒   法师 · 短 CD 连击
    Archer,        // 羽箭   射手 · 持续输出
    Cannon,        // 炮手   射手 · 重炮轰击
    Druid,         // 森语   辅助 · 治疗续航
    Bone,          // 狂骨   战士 · 吸血续航
    Frost,         // 霜灵   法师 · 连锁控制
    Rock,          // 岩盾   坦克 · 范围眩晕
    Wind,          // 疾风   射手 · 位移风筝
    // ---- 2026-11-15 第二批：补齐到每个职业 5 人 ----
    // 战士
    Blaze,         // 赤锋   战士 · 灼烧旋风
    Rend,          // 裂空   战士 · 破甲连斩
    Fang,          // 铁牙   战士 · 换血缠斗
    // 坦克
    Aegis,         // 玄甲   坦克 · 护盾反打
    Mire,          // 沼心   坦克 · 泥沼控制
    Colossus,      // 巨像   坦克 · 巨体碾压
    // 刺客
    Fox,           // 影狐   刺客 · 隐身突袭
    Wasp,          // 毒蜂   刺客 · 毒针爆发
    Raven,         // 雪鸦   刺客 · 瞬移收割
    Wraith,        // 鬼刃   刺客 · 连斩追命
    // 法师
    Star,          // 星语   法师 · 星辰连锁
    Candle,        // 幽烛   法师 · 烛火护身
    // 射手
    Hawk,          // 鹰眼   射手 · 超远狙击
    Musket,        // 火铳   射手 · 重弹压线
    // 辅助
    Song,          // 灵歌   辅助 · 战歌鼓舞
    Spring,        // 清泉   辅助 · 持续回复
    Moon,          // 月祭   辅助 · 月华护佑
    Vine,          // 藤语   辅助 · 缠绕定身
    // ---- 2026-11-15 第三批：每个职业补齐到 8 人 ----
    // 战士
    Pojun,         // 破军   战士 · 破阵连斩
    Wolf,          // 苍狼   战士 · 追猎撕咬
    Spear,         // 铁槊   战士 · 长枪突刺
    // 坦克
    Boulder,       // 磐石   坦克 · 不动如山
    Xuanwu,        // 玄武   坦克 · 龟甲反伤
    Ironwall,      // 铁城   坦克 · 城墙壁垒
    // 刺客
    Shade,         // 无影   刺客 · 影袭无踪
    Crescent,      // 残月   刺客 · 月刃连斩
    Owl,           // 夜枭   刺客 · 夜行猎杀
    // 法师
    Firefly,       // 流萤   法师 · 流火消耗
    Dream,         // 织梦   法师 · 梦链控场
    Thunder,       // 紫电   法师 · 紫电连击
    // 射手
    Bowstring,     // 惊弦   射手 · 弦鸣穿透
    Moonchase,     // 逐月   射手 · 月下追猎
    Deadeye,       // 穿杨   射手 · 百步穿杨
    // 辅助
    Windchime,     // 吟风   辅助 · 风铃战歌
    Lingxi,        // 灵犀   辅助 · 心犀相通
    Dew,           // 甘露   辅助 · 甘霖回复
    Count
};
enum class Team : int { Blue = 0, Red = 1 };

constexpr int ROLE_COUNT = static_cast<int>(Role::Count);

// 职业族：装备评分、红蓝 buff 分支、界面分组都按它走
enum class RoleClass : int {
    Warrior = 0,   // 战士
    Tank,          // 坦克
    Assassin,      // 刺客
    Mage,          // 法师
    Marksman,      // 射手
    Support,       // 辅助
    Count
};
constexpr int CLASS_COUNT = static_cast<int>(RoleClass::Count);

inline RoleClass roleClassOf(Role r) {
    switch (r) {
        case Role::Blade: case Role::Bone:
        case Role::Blaze: case Role::Rend: case Role::Fang:
        case Role::Pojun: case Role::Wolf: case Role::Spear:
            return RoleClass::Warrior;
        case Role::Guard: case Role::Rock:
        case Role::Aegis: case Role::Mire: case Role::Colossus:
        case Role::Boulder: case Role::Xuanwu: case Role::Ironwall:
            return RoleClass::Tank;
        case Role::Assassin:
        case Role::Fox: case Role::Wasp: case Role::Raven: case Role::Wraith:
        case Role::Shade: case Role::Crescent: case Role::Owl:
            return RoleClass::Assassin;
        case Role::Mage: case Role::Storm: case Role::Frost:
        case Role::Star: case Role::Candle:
        case Role::Firefly: case Role::Dream: case Role::Thunder:
            return RoleClass::Mage;
        case Role::Archer: case Role::Cannon: case Role::Wind:
        case Role::Hawk: case Role::Musket:
        case Role::Bowstring: case Role::Moonchase: case Role::Deadeye:
            return RoleClass::Marksman;
        default:
            return RoleClass::Support;
    }
}

inline const wchar_t* className(RoleClass c) {
    switch (c) {
        case RoleClass::Warrior:  return L"战士";
        case RoleClass::Tank:     return L"坦克";
        case RoleClass::Assassin: return L"刺客";
        case RoleClass::Mage:     return L"法师";
        case RoleClass::Marksman: return L"射手";
        default:                  return L"辅助";
    }
}

// 技能吃法强还是物攻：法师/辅助吃法强，其余吃物攻
inline bool magicRole(Role r) {
    const RoleClass c = roleClassOf(r);
    return c == RoleClass::Mage || c == RoleClass::Support;
}
// 红 buff 的"战坦"分支：加最大生命
inline bool tankRole(Role r) {
    const RoleClass c = roleClassOf(r);
    return c == RoleClass::Warrior || c == RoleClass::Tank;
}

struct RoleDef {
    float maxHp;
    float hpPerLevel;
    float attack;
    float attackPerLevel;
    float attackRange;
    float attackSpeed;      // 每秒攻击次数
    float moveSpeed;
    float radius;
    float projectileSpeed;  // 0 表示近战，直接结算伤害
    float maxMana;          // 法力上限
    float manaPerLevel;     // 每级法力成长
    float manaRegen;        // 每秒回蓝
};

inline const RoleDef& roleDef(Role r) {
    static const RoleDef defs[ROLE_COUNT] = {
        // 剑影：近战爆发，血量厚，冲刺切入
        { 1180.0f,  96.0f, 64.0f,  8.0f,  96.0f, 1.20f, 212.0f, 33.0f,   0.0f, 380.0f, 30.0f, 6.0f },
        // 铁卫：场上最肉，出手慢，靠护盾和范围伤害磨
        { 1560.0f, 132.0f, 52.0f,  6.0f,  92.0f, 0.95f, 194.0f, 38.0f,   0.0f, 420.0f, 34.0f, 6.0f },
        // 夜刃：最脆最快，靠攻速和斩杀收人头
        {  920.0f,  70.0f, 72.0f, 10.0f,  88.0f, 1.55f, 236.0f, 28.0f,   0.0f, 340.0f, 26.0f, 7.0f },
        // 灵珑：远程消耗，陨星定胜负
        {  880.0f,  72.0f, 46.0f,  6.0f, 330.0f, 0.85f, 202.0f, 30.0f, 620.0f, 520.0f, 48.0f, 9.0f },
        // 雷咒：CD 短、单发低，靠频率压制
        {  900.0f,  74.0f, 42.0f,  5.0f, 318.0f, 1.05f, 208.0f, 30.0f, 760.0f, 500.0f, 46.0f, 9.0f },
        // 羽箭：攻速最高的持续输出
        {  950.0f,  78.0f, 54.0f,  7.0f, 355.0f, 1.30f, 206.0f, 30.0f, 780.0f, 400.0f, 34.0f, 7.0f },
        // 炮手：慢、准、伤害高，范围轰炸
        { 1040.0f,  86.0f, 62.0f,  8.0f, 342.0f, 0.78f, 190.0f, 33.0f, 640.0f, 420.0f, 36.0f, 7.0f },
        // 森语：辅助，输出低但能自我治疗续航
        {  980.0f,  80.0f, 44.0f,  5.0f, 300.0f, 0.95f, 204.0f, 31.0f, 580.0f, 480.0f, 44.0f, 8.5f },
        // ---- 2026-11-15 新增四名 ----
        // 狂骨：战士 · 吸血续航。攻击比剑影高一点，身板略薄，靠 Frenzy + Heal 硬换血
        { 1240.0f, 100.0f, 68.0f,  9.0f,  98.0f, 1.18f, 210.0f, 34.0f,   0.0f, 360.0f, 28.0f, 6.0f },
        // 霜灵：法师 · 连锁控制。全场血最少，但霜链能同时压三个人
        {  850.0f,  68.0f, 42.0f,  5.0f, 336.0f, 0.82f, 198.0f, 29.0f, 600.0f, 540.0f, 50.0f, 9.5f },
        // 岩盾：坦克 · 范围眩晕。最肉、出手最慢，盾击是唯一的先手
        { 1700.0f, 142.0f, 46.0f,  4.0f,  92.0f, 0.88f, 186.0f, 41.0f,   0.0f, 440.0f, 36.0f, 6.0f },
        // 疾风：射手 · 位移风筝。攻速最高、射程略短，靠凌风调整站位
        {  910.0f,  74.0f, 50.0f,  7.0f, 328.0f, 1.44f, 220.0f, 27.0f, 820.0f, 390.0f, 32.0f, 7.0f },
        // ---- 第二批：每个职业补齐到 5 人 ----
        // 战士：赤锋（灼烧旋风）/ 裂空（破甲连斩）/ 铁牙（换血缠斗）
        { 1210.0f, 100.0f, 66.0f,  8.5f,  98.0f, 1.16f, 214.0f, 33.0f,   0.0f, 360.0f, 28.0f, 6.0f },
        { 1120.0f,  92.0f, 70.0f,  9.0f, 102.0f, 1.24f, 216.0f, 32.0f,   0.0f, 340.0f, 26.0f, 6.0f },
        { 1260.0f, 104.0f, 62.0f,  7.5f,  96.0f, 1.10f, 208.0f, 34.0f,   0.0f, 350.0f, 27.0f, 6.0f },
        // 坦克：玄甲（护盾反打）/ 沼心（泥沼控制）/ 巨像（巨体碾压）
        { 1720.0f, 146.0f, 50.0f,  5.5f,  90.0f, 0.86f, 186.0f, 40.0f,   0.0f, 460.0f, 38.0f, 6.0f },
        { 1640.0f, 138.0f, 44.0f,  5.0f,  94.0f, 0.92f, 196.0f, 39.0f,   0.0f, 480.0f, 40.0f, 6.5f },
        { 1820.0f, 152.0f, 52.0f,  5.6f,  88.0f, 0.78f, 180.0f, 42.0f,   0.0f, 440.0f, 36.0f, 5.5f },
        // 刺客：影狐（隐身突袭）/ 毒蜂（毒针爆发）/ 雪鸦（瞬移收割）/ 鬼刃（连斩追命）
        {  900.0f,  68.0f, 70.0f,  9.5f,  92.0f, 1.50f, 240.0f, 28.0f,   0.0f, 330.0f, 25.0f, 7.0f },
        {  870.0f,  66.0f, 64.0f, 10.5f,  86.0f, 1.62f, 238.0f, 27.0f,   0.0f, 320.0f, 24.0f, 7.0f },
        {  930.0f,  72.0f, 74.0f, 10.5f,  90.0f, 1.48f, 234.0f, 28.0f,   0.0f, 330.0f, 25.0f, 7.0f },
        {  950.0f,  74.0f, 78.0f, 11.0f,  94.0f, 1.42f, 230.0f, 29.0f,   0.0f, 340.0f, 26.0f, 7.0f },
        // 法师：星语（星辰连锁）/ 幽烛（烛火护身）
        {  860.0f,  70.0f, 44.0f,  5.5f, 340.0f, 0.86f, 200.0f, 29.0f, 640.0f, 560.0f, 52.0f, 9.5f },
        {  890.0f,  73.0f, 48.0f,  6.0f, 325.0f, 0.84f, 204.0f, 30.0f, 610.0f, 540.0f, 50.0f, 9.0f },
        // 射手：鹰眼（超远狙击）/ 火铳（重弹压线）
        {  930.0f,  76.0f, 56.0f,  7.2f, 380.0f, 1.22f, 204.0f, 29.0f, 900.0f, 380.0f, 32.0f, 7.0f },
        { 1000.0f,  82.0f, 64.0f,  8.0f, 350.0f, 1.05f, 198.0f, 31.0f, 760.0f, 400.0f, 34.0f, 7.0f },
        // 辅助：灵歌（战歌鼓舞）/ 清泉（持续回复）/ 月祭（月华护佑）/ 藤语（缠绕定身）
        {  960.0f,  78.0f, 42.0f,  4.5f, 310.0f, 0.98f, 208.0f, 30.0f, 560.0f, 520.0f, 48.0f, 9.0f },
        { 1000.0f,  82.0f, 40.0f,  4.0f, 300.0f, 0.92f, 206.0f, 31.0f, 540.0f, 560.0f, 52.0f, 9.5f },
        {  950.0f,  76.0f, 46.0f,  5.0f, 315.0f, 0.95f, 205.0f, 30.0f, 570.0f, 500.0f, 46.0f, 8.5f },
        {  970.0f,  79.0f, 43.0f,  4.5f, 305.0f, 0.96f, 203.0f, 30.0f, 550.0f, 510.0f, 47.0f, 8.8f },
        // ---- 第三批：每个职业 8 人 ----
        // 战士：破军 / 苍狼 / 铁槊
        { 1200.0f,  98.0f, 68.0f,  8.6f, 100.0f, 1.18f, 212.0f, 33.0f,   0.0f, 350.0f, 27.0f, 6.0f },
        { 1150.0f,  95.0f, 64.0f,  8.2f,  96.0f, 1.30f, 220.0f, 32.0f,   0.0f, 340.0f, 26.0f, 6.0f },
        { 1300.0f, 106.0f, 60.0f,  7.4f, 112.0f, 1.02f, 206.0f, 34.0f,   0.0f, 360.0f, 28.0f, 6.0f },
        // 坦克：磐石 / 玄武 / 铁城
        { 1780.0f, 150.0f, 48.0f,  5.2f,  92.0f, 0.84f, 184.0f, 41.0f,   0.0f, 470.0f, 39.0f, 6.0f },
        { 1700.0f, 144.0f, 46.0f,  5.0f,  90.0f, 0.88f, 190.0f, 40.0f,   0.0f, 490.0f, 41.0f, 6.5f },
        { 1660.0f, 140.0f, 54.0f,  5.8f,  96.0f, 0.90f, 194.0f, 39.0f,   0.0f, 450.0f, 37.0f, 5.8f },
        // 刺客：无影 / 残月 / 夜枭
        {  890.0f,  67.0f, 72.0f, 10.2f,  90.0f, 1.52f, 242.0f, 27.0f,   0.0f, 330.0f, 25.0f, 7.0f },
        {  910.0f,  70.0f, 76.0f, 10.8f,  92.0f, 1.44f, 236.0f, 28.0f,   0.0f, 330.0f, 25.0f, 7.0f },
        {  880.0f,  66.0f, 68.0f, 10.0f,  88.0f, 1.58f, 240.0f, 27.0f,   0.0f, 320.0f, 24.0f, 7.0f },
        // 法师：流萤 / 织梦 / 紫电
        {  870.0f,  71.0f, 45.0f,  5.6f, 335.0f, 0.87f, 201.0f, 29.0f, 630.0f, 550.0f, 51.0f, 9.3f },
        {  880.0f,  72.0f, 43.0f,  5.2f, 330.0f, 0.85f, 203.0f, 29.0f, 600.0f, 570.0f, 53.0f, 9.6f },
        {  850.0f,  69.0f, 47.0f,  6.0f, 342.0f, 0.88f, 199.0f, 28.0f, 660.0f, 540.0f, 50.0f, 9.2f },
        // 射手：惊弦 / 逐月 / 穿杨
        {  940.0f,  77.0f, 56.0f,  7.4f, 362.0f, 1.26f, 205.0f, 30.0f, 860.0f, 390.0f, 33.0f, 7.0f },
        {  920.0f,  75.0f, 60.0f,  7.8f, 348.0f, 1.18f, 208.0f, 29.0f, 820.0f, 380.0f, 32.0f, 7.0f },
        {  900.0f,  73.0f, 62.0f,  8.0f, 392.0f, 1.12f, 202.0f, 29.0f, 960.0f, 370.0f, 31.0f, 7.0f },
        // 辅助：吟风 / 灵犀 / 甘露
        {  955.0f,  77.0f, 41.0f,  4.4f, 308.0f, 0.97f, 207.0f, 30.0f, 555.0f, 530.0f, 49.0f, 9.0f },
        {  965.0f,  78.0f, 44.0f,  4.8f, 312.0f, 0.94f, 206.0f, 30.0f, 560.0f, 515.0f, 47.0f, 8.8f },
        {  985.0f,  80.0f, 39.0f,  4.0f, 300.0f, 0.93f, 205.0f, 31.0f, 545.0f, 560.0f, 52.0f, 9.5f },
    };
    const int i = static_cast<int>(r);
    return defs[(i >= 0 && i < ROLE_COUNT) ? i : 0];
}

// 英雄名（原生端 HUD 用；网页版有一份自己的展示表）
inline const wchar_t* roleName(Role r) {
    switch (r) {
        case Role::Blade:    return L"剑影";
        case Role::Guard:    return L"铁卫";
        case Role::Assassin: return L"夜刃";
        case Role::Mage:     return L"灵珑";
        case Role::Storm:    return L"雷咒";
        case Role::Archer:   return L"羽箭";
        case Role::Cannon:   return L"炮手";
        case Role::Druid:    return L"森语";
        case Role::Bone:     return L"狂骨";
        case Role::Frost:    return L"霜灵";
        case Role::Rock:     return L"岩盾";
        case Role::Wind:     return L"疾风";
        case Role::Blaze:    return L"赤锋";
        case Role::Rend:     return L"裂空";
        case Role::Fang:     return L"铁牙";
        case Role::Aegis:    return L"玄甲";
        case Role::Mire:     return L"沼心";
        case Role::Colossus: return L"巨像";
        case Role::Fox:      return L"影狐";
        case Role::Wasp:     return L"毒蜂";
        case Role::Raven:    return L"雪鸦";
        case Role::Wraith:   return L"鬼刃";
        case Role::Star:     return L"星语";
        case Role::Candle:   return L"幽烛";
        case Role::Hawk:     return L"鹰眼";
        case Role::Musket:   return L"火铳";
        case Role::Song:     return L"灵歌";
        case Role::Spring:   return L"清泉";
        case Role::Moon:     return L"月祭";
        case Role::Vine:     return L"藤语";
        case Role::Pojun:    return L"破军";
        case Role::Wolf:     return L"苍狼";
        case Role::Spear:    return L"铁槊";
        case Role::Boulder:  return L"磐石";
        case Role::Xuanwu:   return L"玄武";
        case Role::Ironwall: return L"铁城";
        case Role::Shade:    return L"无影";
        case Role::Crescent: return L"残月";
        case Role::Owl:      return L"夜枭";
        case Role::Firefly:  return L"流萤";
        case Role::Dream:    return L"织梦";
        case Role::Thunder:  return L"紫电";
        case Role::Bowstring:return L"惊弦";
        case Role::Moonchase:return L"逐月";
        case Role::Deadeye:  return L"穿杨";
        case Role::Windchime:return L"吟风";
        case Role::Lingxi:   return L"灵犀";
        case Role::Dew:      return L"甘露";
        default:             return L"剑影";
    }
}

// 定位文字（战士 / 坦克 / 刺客 / 法师 / 射手 / 辅助）统一由职业族推导，
// 以后再加英雄不用再补一个 switch 分支。
inline const wchar_t* roleTitle(Role r) {
    return className(roleClassOf(r));
}

// -----------------------------------------------------------------------------
//  技能系统：数据驱动，新增英雄只需增加一行配置
// -----------------------------------------------------------------------------
enum class SkillKind : int {
    SlashDash,    // 冲刺斩：位移 + 落点范围伤害
    Guard,        // 护盾：吸收伤害
    Whirlwind,    // 身周多段伤害
    Bolt,         // 直线弹道 + 减速
    Blink,        // 瞬移
    Meteor,       // 延迟落点范围伤害
    PierceShot,   // 穿透直线弹道
    Frenzy,       // 攻速 / 移速增益
    ArrowRain,    // 落点持续多段伤害
    Execute,      // 处决：对残血目标额外伤害
    Heal,         // 治疗：回复自身与周围友军
    ChainBolt,    // 连锁闪电：瞬发，向附近敌人弹跳 3 次，伤害递减
    ShieldBash,   // 盾击：身周范围伤害 + 眩晕 + 减速
    Stealth,      // 潜行：短时间隐身 + 提速（出手不破隐，靠时间结束）
    Warcry        // 战歌：给自己与周围友军护盾 + 攻速 / 移速
};

// 每个技能可加的等级上限：技能0 六级、技能1 五级、大招四级（合计 15）
namespace skill_cfg {
    // 合计 15 级 = 满级 15 可获得的全部技能点，不会有点数花不掉
    constexpr int MAX_RANK[3] = { 6, 5, 4 };
}

struct SkillDef {
    SkillKind kind;
    float cooldown;
    int   unlockLevel;
    float range;          // 施法 / 位移距离
    float radius;         // 判定半径
    float damage;         // 基础伤害
    float damagePerLevel; // 每级成长
    float duration;       // 持续 / 延迟时间
    float tickInterval;   // 多段伤害间隔
    float speed;          // 弹道速度
    float slowAmount;     // 减速比例
    float slowTime;       // 减速时长
    float shield;         // 护盾量
    float shieldPerLevel;
};

// 每个英雄三个技能：0 普通技、1 战术技、2 奥义（3 级解锁）
inline const SkillDef& skillDef(Role r, int idx) {
    // ---- 剑影：冲刺 → 开盾 → 身周风暴 ----
    static const SkillDef bladeSkills[3] = {
        { SkillKind::SlashDash, 6.0f,  1, 195.0f,  80.0f,  88.0f, 24.0f, 0.0f, 0.0f,   0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Guard,    12.0f,  1,   0.0f,   0.0f,   0.0f,  0.0f, 4.0f, 0.0f,   0.0f, 0.0f, 0.0f, 210.0f, 62.0f },
        { SkillKind::Whirlwind,36.0f,  4 ,   0.0f, 176.0f,  56.0f, 15.0f, 1.6f, 0.4f,   0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };
    // ---- 铁卫：旋舞清兵 → 巨盾 → 冲撞 ----
    static const SkillDef guardSkills[3] = {
        { SkillKind::Whirlwind, 7.5f,  1,   0.0f, 150.0f,  34.0f, 10.0f, 1.4f, 0.45f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Guard,    14.0f,  1,   0.0f,   0.0f,   0.0f,  0.0f, 5.5f, 0.0f,   0.0f, 0.0f, 0.0f, 340.0f, 96.0f },
        { SkillKind::SlashDash,32.0f,  4 , 210.0f, 120.0f, 130.0f, 30.0f, 0.0f, 0.0f,   0.0f, 0.35f, 1.4f, 0.0f, 0.0f },
    };
    // ---- 夜刃：短冲刺 → 攻速爆发 → 处决 ----
    static const SkillDef assassinSkills[3] = {
        { SkillKind::SlashDash, 5.0f,  1, 165.0f,  62.0f,  74.0f, 20.0f, 0.0f, 0.0f,   0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Frenzy,   11.0f,  1,   0.0f,   0.0f,   0.0f,  0.0f, 3.0f, 0.0f,   0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Execute,  30.0f,  4 , 150.0f,  95.0f, 150.0f, 40.0f, 0.0f, 0.0f,   0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };
    // ---- 灵珑：霜锥 → 幻步 → 陨星 ----
    static const SkillDef mageSkills[3] = {
        { SkillKind::Bolt,      5.0f,  1, 360.0f,  26.0f,  80.0f, 23.0f, 0.0f, 0.0f, 620.0f, 0.34f, 2.0f, 0.0f, 0.0f },
        { SkillKind::Blink,    10.0f,  1, 235.0f,   0.0f,   0.0f,  0.0f, 0.0f, 0.0f,   0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Meteor,   38.0f,  4 , 345.0f, 186.0f, 245.0f, 70.0f, 0.85f, 0.0f, 0.0f, 0.30f, 1.6f, 0.0f, 0.0f },
    };
    // ---- 雷咒：高频雷击 → 感电加速 → 雷暴 ----
    static const SkillDef stormSkills[3] = {
        { SkillKind::Bolt,      3.6f,  1, 330.0f,  22.0f,  56.0f, 17.0f, 0.0f, 0.0f, 880.0f, 0.22f, 1.2f, 0.0f, 0.0f },
        { SkillKind::Frenzy,   10.0f,  1,   0.0f,   0.0f,   0.0f,  0.0f, 3.0f, 0.0f,   0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Meteor,   30.0f,  4 , 320.0f, 158.0f, 168.0f, 48.0f, 0.7f, 0.0f, 0.0f, 0.26f, 1.3f, 0.0f, 0.0f },
    };
    // ---- 羽箭：穿云 → 疾风 → 箭雨 ----
    static const SkillDef archerSkills[3] = {
        { SkillKind::PierceShot,5.0f,  1, 470.0f,  20.0f,  70.0f, 18.0f, 0.0f, 0.0f, 900.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Frenzy,   13.0f,  1,   0.0f,   0.0f,   0.0f,  0.0f, 3.5f, 0.0f,   0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::ArrowRain,34.0f,  4 , 420.0f, 172.0f,  42.0f, 11.0f, 2.0f, 0.4f,   0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };
    // ---- 炮手：穿甲弹 → 装甲 → 覆盖轰炸 ----
    static const SkillDef cannonSkills[3] = {
        { SkillKind::PierceShot,6.5f,  1, 430.0f,  26.0f, 104.0f, 26.0f, 0.0f, 0.0f, 720.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Guard,    15.0f,  1,   0.0f,   0.0f,   0.0f,  0.0f, 3.5f, 0.0f,   0.0f, 0.0f, 0.0f, 190.0f, 52.0f },
        { SkillKind::ArrowRain,40.0f,  4 , 400.0f, 205.0f,  58.0f, 15.0f, 2.4f, 0.45f,  0.0f, 0.15f, 1.0f, 0.0f, 0.0f },
    };
    // ---- 森语：荆棘 → 树皮 → 生命领域 ----
    static const SkillDef druidSkills[3] = {
        { SkillKind::Bolt,      5.5f,  1, 330.0f,  24.0f,  62.0f, 18.0f, 0.0f, 0.0f, 660.0f, 0.40f, 2.2f, 0.0f, 0.0f },
        { SkillKind::Guard,    13.0f,  1,   0.0f,   0.0f,   0.0f,  0.0f, 4.5f, 0.0f,   0.0f, 0.0f, 0.0f, 240.0f, 70.0f },
        { SkillKind::Heal,     32.0f,  4 ,   0.0f, 215.0f, 260.0f, 62.0f, 2.5f, 0.0f,   0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };

    // ---- 狂骨：血刃 → 嗜血 → 不死（大回血）----
    static const SkillDef boneSkills[3] = {
        { SkillKind::SlashDash, 5.5f, 1, 190.0f,  78.0f,  94.0f, 27.0f, 0.0f, 0.0f,   0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Frenzy,   11.5f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 4.5f, 0.0f,   0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Heal,     30.0f,  4 ,   0.0f, 150.0f, 300.0f, 70.0f, 2.0f, 0.0f,   0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };
    // ---- 霜灵：霜链（连锁）→ 幻步 → 极寒（陨星）----
    static const SkillDef frostSkills[3] = {
        { SkillKind::ChainBolt, 6.5f, 1, 330.0f, 120.0f,  74.0f, 21.0f, 0.0f, 0.0f,   0.0f, 0.32f, 1.8f, 0.0f, 0.0f },
        { SkillKind::Blink,    11.0f, 1, 230.0f,   0.0f,   0.0f,  0.0f, 0.0f, 0.0f,   0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Meteor,   36.0f,  4 , 340.0f, 190.0f, 224.0f, 64.0f, 0.9f, 0.0f,   0.0f, 0.40f, 2.2f, 0.0f, 0.0f },
    };
    // ---- 岩盾：盾击（眩晕）→ 壁垒 → 山崩 ----
    static const SkillDef rockSkills[3] = {
        { SkillKind::ShieldBash, 8.5f, 1,   0.0f, 220.0f,  46.0f, 12.0f, 1.2f, 0.0f,  0.0f, 0.35f, 1.6f, 0.0f, 0.0f },
        { SkillKind::Guard,     15.0f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 5.5f, 0.0f,  0.0f, 0.0f, 0.0f, 360.0f, 100.0f },
        { SkillKind::Whirlwind, 34.0f,  4 ,   0.0f, 190.0f,  62.0f, 16.0f, 1.8f, 0.4f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };
    // ---- 疾风：穿云 → 凌风（位移）→ 箭雨 ----
    static const SkillDef windSkills[3] = {
        { SkillKind::PierceShot, 4.5f, 1, 480.0f, 18.0f, 66.0f, 18.0f, 0.0f, 0.0f, 950.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::SlashDash, 11.0f, 1, 180.0f, 58.0f, 48.0f, 12.0f, 0.0f, 0.0f,   0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::ArrowRain, 32.0f,  4 , 430.0f, 175.0f, 40.0f, 10.0f, 2.0f, 0.4f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };

    // ---- 战士 ----
    // 赤锋：灼烧旋风 → 战意 → 烈焰突进
    static const SkillDef blazeSkills[3] = {
        { SkillKind::Whirlwind, 7.0f, 1,   0.0f, 150.0f,  34.0f, 10.0f, 1.4f, 0.40f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Frenzy,   11.0f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 4.0f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::SlashDash,30.0f,  4 , 205.0f, 118.0f, 130.0f, 30.0f, 0.0f, 0.0f,  0.0f, 0.30f, 1.2f, 0.0f, 0.0f },
    };
    // 裂空：破空斩 → 处决 → 剑刃风暴
    static const SkillDef rendSkills[3] = {
        { SkillKind::SlashDash, 5.2f, 1, 180.0f,  66.0f,  80.0f, 22.0f, 0.0f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Execute,  12.0f, 1, 140.0f,  90.0f, 110.0f, 32.0f, 0.0f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Whirlwind,32.0f,  4 ,   0.0f, 180.0f,  58.0f, 15.0f, 1.7f, 0.38f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };
    // 铁牙：旋风 → 硬化 → 冲锋
    static const SkillDef fangSkills[3] = {
        { SkillKind::Whirlwind, 7.0f, 1,   0.0f, 150.0f,  32.0f,  9.0f, 1.4f, 0.45f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Guard,    13.0f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 4.2f, 0.0f,  0.0f, 0.0f, 0.0f, 240.0f, 66.0f },
        { SkillKind::SlashDash,30.0f,  4 , 190.0f, 110.0f, 140.0f, 34.0f, 0.0f, 0.0f,  0.0f, 0.30f, 1.4f, 0.0f, 0.0f },
    };

    // ---- 坦克 ----
    // 玄甲：铁壁 → 旋盾 → 盾击
    static const SkillDef aegisSkills[3] = {
        { SkillKind::Guard,    12.0f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 6.0f, 0.0f,  0.0f, 0.0f, 0.0f, 380.0f, 104.0f },
        { SkillKind::Whirlwind, 8.0f, 1,   0.0f, 155.0f,  32.0f,  9.0f, 1.5f, 0.45f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::ShieldBash,30.0f,  4 ,   0.0f, 215.0f,  54.0f, 14.0f, 1.4f, 0.0f,  0.0f, 0.40f, 1.8f, 0.0f, 0.0f },
    };
    // 沼心：泥沼漩涡 → 泥甲 → 沼泽禁锢
    static const SkillDef mireSkills[3] = {
        { SkillKind::Whirlwind, 7.0f, 1,   0.0f, 165.0f,  30.0f,  8.0f, 1.8f, 0.45f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Guard,    14.0f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 5.0f, 0.0f,  0.0f, 0.0f, 0.0f, 330.0f, 92.0f },
        { SkillKind::ShieldBash,34.0f,  4 ,   0.0f, 200.0f,  46.0f, 12.0f, 1.1f, 0.0f,  0.0f, 0.50f, 2.2f, 0.0f, 0.0f },
    };
    // 巨像：巨力横扫 → 震地 → 蛮冲
    static const SkillDef colossusSkills[3] = {
        { SkillKind::Whirlwind, 8.0f, 1,   0.0f, 160.0f,  36.0f,  9.0f, 1.5f, 0.45f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::ShieldBash, 9.0f,1,   0.0f, 200.0f,  40.0f, 10.0f, 1.0f, 0.0f,  0.0f, 0.30f, 1.5f, 0.0f, 0.0f },
        { SkillKind::SlashDash,32.0f,  4 , 230.0f, 150.0f, 150.0f, 40.0f, 0.0f, 0.0f,  0.0f, 0.35f, 1.6f, 0.0f, 0.0f },
    };

    // ---- 刺客 ----
    // 影狐：影袭 → 潜行 → 处决
    static const SkillDef foxSkills[3] = {
        { SkillKind::SlashDash, 6.5f, 1, 170.0f,  64.0f,  78.0f, 21.0f, 0.0f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Stealth,  12.0f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 2.6f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Execute,  28.0f,  4 , 150.0f,  96.0f, 165.0f, 44.0f, 0.0f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };
    // 毒蜂：毒针突刺 → 亢奋 → 蜂毒处决
    static const SkillDef waspSkills[3] = {
        { SkillKind::SlashDash, 5.2f, 1, 160.0f,  60.0f,  66.0f, 18.0f, 0.0f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Frenzy,   10.0f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 3.2f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Execute,  26.0f,  4 , 140.0f,  88.0f, 150.0f, 40.0f, 0.0f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };
    // 雪鸦：幻步 → 雪隐 → 处决
    static const SkillDef ravenSkills[3] = {
        { SkillKind::Blink,     8.0f, 1, 240.0f,   0.0f,   0.0f,  0.0f, 0.0f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Stealth,  11.0f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 2.4f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Execute,  30.0f,  4 , 160.0f,  92.0f, 172.0f, 46.0f, 0.0f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };
    // 鬼刃：夺魂斩 → 嗜战 → 连斩风暴
    static const SkillDef wraithSkills[3] = {
        { SkillKind::Execute,   8.0f, 1, 140.0f,  80.0f,  70.0f, 18.0f, 0.0f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Frenzy,   11.0f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 3.6f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Whirlwind,30.0f,  4 ,   0.0f, 150.0f,  70.0f, 18.0f, 1.8f, 0.38f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };

    // ---- 法师 ----
    // 星语：星辰链 → 星火 → 陨星
    static const SkillDef starSkills[3] = {
        { SkillKind::ChainBolt, 6.0f, 1, 330.0f, 120.0f,  70.0f, 19.0f, 0.0f, 0.0f,  0.0f, 0.30f, 1.7f, 0.0f, 0.0f },
        { SkillKind::Bolt,      4.6f, 1, 350.0f,  24.0f,  70.0f, 20.0f, 0.0f, 0.0f, 660.0f, 0.25f, 1.5f, 0.0f, 0.0f },
        { SkillKind::Meteor,   36.0f,  4 , 345.0f, 188.0f, 232.0f, 66.0f, 0.9f, 0.0f,  0.0f, 0.34f, 2.0f, 0.0f, 0.0f },
    };
    // 幽烛：烛焰 → 烛罩 → 焚夜
    static const SkillDef candleSkills[3] = {
        { SkillKind::Bolt,      4.8f, 1, 345.0f,  22.0f,  74.0f, 21.0f, 0.0f, 0.0f, 680.0f, 0.22f, 1.4f, 0.0f, 0.0f },
        { SkillKind::Guard,    14.0f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 4.5f, 0.0f,  0.0f, 0.0f, 0.0f, 220.0f, 62.0f },
        { SkillKind::Meteor,   38.0f,  4 , 330.0f, 182.0f, 240.0f, 68.0f, 0.8f, 0.0f,  0.0f, 0.30f, 1.8f, 0.0f, 0.0f },
    };

    // ---- 射手 ----
    // 鹰眼：狙击 → 凝神 → 箭雨
    static const SkillDef hawkSkills[3] = {
        { SkillKind::Bolt,      5.0f, 1, 420.0f,  20.0f,  62.0f, 17.0f, 0.0f, 0.0f, 1000.0f, 0.35f, 2.0f, 0.0f, 0.0f },
        { SkillKind::Frenzy,   12.0f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 3.5f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::ArrowRain,32.0f,  4 , 430.0f, 168.0f,  40.0f, 10.0f, 2.0f, 0.38f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };
    // 火铳：重弹 → 铁膛 → 覆盖轰击
    static const SkillDef musketSkills[3] = {
        { SkillKind::PierceShot, 6.0f, 1, 440.0f,  24.0f,  96.0f, 24.0f, 0.0f, 0.0f, 740.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Guard,     15.0f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 3.5f, 0.0f,  0.0f, 0.0f, 0.0f, 180.0f, 50.0f },
        { SkillKind::ArrowRain, 38.0f,  4 , 410.0f, 205.0f,  56.0f, 14.0f, 2.4f, 0.44f, 0.0f, 0.15f, 1.0f, 0.0f, 0.0f },
    };

    // ---- 辅助 ----
    // 灵歌：音波 → 战歌 → 生命和弦
    static const SkillDef songSkills[3] = {
        { SkillKind::Bolt,      5.2f, 1, 320.0f,  24.0f,  58.0f, 16.0f, 0.0f, 0.0f, 640.0f, 0.32f, 1.8f, 0.0f, 0.0f },
        { SkillKind::Warcry,   12.0f, 1,   0.0f, 220.0f,   0.0f,  0.0f, 3.0f, 0.0f,  0.0f, 0.0f, 0.0f, 140.0f, 40.0f },
        { SkillKind::Heal,     30.0f,  4 ,   0.0f, 220.0f, 240.0f, 58.0f, 2.2f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };
    // 清泉：水箭 → 涌泉 → 潮汐守护
    static const SkillDef springSkills[3] = {
        { SkillKind::Bolt,      5.5f, 1, 310.0f,  22.0f,  54.0f, 14.0f, 0.0f, 0.0f, 620.0f, 0.28f, 1.6f, 0.0f, 0.0f },
        { SkillKind::Heal,     16.0f, 1,   0.0f, 200.0f, 150.0f, 40.0f, 1.2f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Warcry,   34.0f,  4 ,   0.0f, 260.0f,   0.0f,  0.0f, 4.0f, 0.0f,  0.0f, 0.0f, 0.0f, 300.0f, 80.0f },
    };
    // 月祭：月链 → 月华 → 月泉
    static const SkillDef moonSkills[3] = {
        { SkillKind::ChainBolt, 6.5f, 1, 320.0f, 115.0f,  64.0f, 17.0f, 0.0f, 0.0f,  0.0f, 0.30f, 1.6f, 0.0f, 0.0f },
        { SkillKind::Warcry,   13.0f, 1,   0.0f, 230.0f,   0.0f,  0.0f, 3.2f, 0.0f,  0.0f, 0.0f, 0.0f, 160.0f, 46.0f },
        { SkillKind::Heal,     32.0f,  4 ,   0.0f, 235.0f, 250.0f, 60.0f, 2.4f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };
    // 藤语：藤鞭 → 回春 → 生长结界
    static const SkillDef vineSkills[3] = {
        { SkillKind::Bolt,      5.0f, 1, 315.0f,  26.0f,  60.0f, 16.0f, 0.0f, 0.0f, 620.0f, 0.38f, 2.0f, 0.0f, 0.0f },
        { SkillKind::Heal,     15.0f, 1,   0.0f, 190.0f, 140.0f, 38.0f, 1.1f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Warcry,   33.0f,  4 ,   0.0f, 250.0f,   0.0f,  0.0f, 3.8f, 0.0f,  0.0f, 0.0f, 0.0f, 280.0f, 76.0f },
    };

    // ---- 第三批（每个职业 8 人）----
    static const SkillDef pojunSkills[3] = {
        { SkillKind::Whirlwind, 7.0f, 1,   0.0f, 150.0f,  34.0f, 10.0f, 1.4f, 0.40f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Execute,  12.0f, 1, 145.0f,  92.0f, 110.0f, 32.0f, 0.0f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::SlashDash,30.0f,  4 , 210.0f, 120.0f, 135.0f, 32.0f, 0.0f, 0.0f,  0.0f, 0.30f, 1.3f, 0.0f, 0.0f },
    };
    static const SkillDef wolfSkills[3] = {
        { SkillKind::SlashDash, 5.5f, 1, 175.0f,  64.0f,  80.0f, 22.0f, 0.0f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Frenzy,   10.5f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 4.2f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Whirlwind,32.0f,  4 ,   0.0f, 175.0f,  62.0f, 16.0f, 1.6f, 0.40f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };
    static const SkillDef spearSkills[3] = {
        { SkillKind::SlashDash, 7.0f, 1, 240.0f,  60.0f,  92.0f, 26.0f, 0.0f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Guard,    14.0f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 4.5f, 0.0f,  0.0f, 0.0f, 0.0f, 260.0f, 72.0f },
        { SkillKind::Whirlwind,34.0f,  4 ,   0.0f, 190.0f,  66.0f, 17.0f, 1.8f, 0.42f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };
    static const SkillDef boulderSkills[3] = {
        { SkillKind::ShieldBash, 9.0f,1,   0.0f, 210.0f,  42.0f, 11.0f, 1.2f, 0.0f,  0.0f, 0.35f, 1.6f, 0.0f, 0.0f },
        { SkillKind::Guard,    13.5f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 6.0f, 0.0f,  0.0f, 0.0f, 0.0f, 400.0f, 110.0f },
        { SkillKind::Whirlwind,35.0f,  4 ,   0.0f, 205.0f,  64.0f, 16.0f, 1.9f, 0.45f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };
    static const SkillDef xuanwuSkills[3] = {
        { SkillKind::Guard,    12.0f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 6.0f, 0.0f,  0.0f, 0.0f, 0.0f, 390.0f, 108.0f },
        { SkillKind::Whirlwind, 8.5f, 1,   0.0f, 165.0f,  34.0f,  9.0f, 1.6f, 0.45f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::ShieldBash,33.0f,  4 ,   0.0f, 220.0f,  50.0f, 13.0f, 1.5f, 0.0f,  0.0f, 0.40f, 2.0f, 0.0f, 0.0f },
    };
    static const SkillDef ironwallSkills[3] = {
        { SkillKind::Whirlwind, 7.5f, 1,   0.0f, 160.0f,  32.0f,  9.0f, 1.6f, 0.45f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Guard,    15.0f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 5.5f, 0.0f,  0.0f, 0.0f, 0.0f, 380.0f, 104.0f },
        { SkillKind::ShieldBash,32.0f,  4 ,   0.0f, 215.0f,  52.0f, 14.0f, 1.3f, 0.0f,  0.0f, 0.40f, 1.9f, 0.0f, 0.0f },
    };
    static const SkillDef shadeSkills[3] = {
        { SkillKind::SlashDash, 6.0f, 1, 165.0f,  62.0f,  76.0f, 20.0f, 0.0f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Stealth,  11.5f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 2.5f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Execute,  27.0f,  4 , 145.0f,  92.0f, 158.0f, 42.0f, 0.0f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };
    static const SkillDef crescentSkills[3] = {
        { SkillKind::Execute,   8.0f, 1, 135.0f,  78.0f,  68.0f, 17.0f, 0.0f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Frenzy,   10.5f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 3.4f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Whirlwind,29.0f,  4 ,   0.0f, 150.0f,  72.0f, 19.0f, 1.7f, 0.38f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };
    static const SkillDef owlSkills[3] = {
        { SkillKind::Blink,     8.5f, 1, 235.0f,   0.0f,   0.0f,  0.0f, 0.0f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Frenzy,   11.0f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 3.2f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Execute,  29.0f,  4 , 155.0f,  90.0f, 168.0f, 45.0f, 0.0f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };
    static const SkillDef fireflySkills[3] = {
        { SkillKind::Bolt,      4.7f, 1, 330.0f,  22.0f,  68.0f, 19.0f, 0.0f, 0.0f, 650.0f, 0.24f, 1.5f, 0.0f, 0.0f },
        { SkillKind::Blink,    10.0f, 1, 230.0f,   0.0f,   0.0f,  0.0f, 0.0f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Meteor,   35.0f,  4 , 335.0f, 180.0f, 226.0f, 64.0f, 0.85f, 0.0f, 0.0f, 0.30f, 1.9f, 0.0f, 0.0f },
    };
    static const SkillDef dreamSkills[3] = {
        { SkillKind::ChainBolt, 6.2f, 1, 325.0f, 118.0f,  66.0f, 18.0f, 0.0f, 0.0f,  0.0f, 0.34f, 1.9f, 0.0f, 0.0f },
        { SkillKind::Guard,    13.0f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 4.5f, 0.0f,  0.0f, 0.0f, 0.0f, 210.0f, 60.0f },
        { SkillKind::Meteor,   37.0f,  4 , 330.0f, 200.0f, 236.0f, 66.0f, 0.9f, 0.0f,  0.0f, 0.32f, 2.0f, 0.0f, 0.0f },
    };
    static const SkillDef thunderSkills[3] = {
        { SkillKind::ChainBolt, 6.0f, 1, 335.0f, 115.0f,  62.0f, 17.0f, 0.0f, 0.0f,  0.0f, 0.26f, 1.4f, 0.0f, 0.0f },
        { SkillKind::Frenzy,   10.0f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 3.0f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Meteor,   34.0f,  4 , 320.0f, 165.0f, 214.0f, 60.0f, 0.7f, 0.0f,  0.0f, 0.24f, 1.3f, 0.0f, 0.0f },
    };
    static const SkillDef bowstringSkills[3] = {
        { SkillKind::PierceShot, 5.0f, 1, 485.0f,  18.0f,  66.0f, 17.0f, 0.0f, 0.0f, 930.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Frenzy,    12.0f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 3.4f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::ArrowRain, 33.0f,  4 , 435.0f, 172.0f,  42.0f, 11.0f, 2.0f, 0.38f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };
    static const SkillDef moonchaseSkills[3] = {
        { SkillKind::Bolt,      5.0f, 1, 380.0f,  20.0f,  58.0f, 16.0f, 0.0f, 0.0f, 880.0f, 0.30f, 1.8f, 0.0f, 0.0f },
        { SkillKind::SlashDash,11.0f, 1, 175.0f,  56.0f,  46.0f, 12.0f, 0.0f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::ArrowRain,32.0f,  4 , 425.0f, 170.0f,  40.0f, 10.0f, 2.0f, 0.40f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };
    static const SkillDef deadeyeSkills[3] = {
        { SkillKind::Bolt,      5.5f, 1, 430.0f,  18.0f,  70.0f, 18.0f, 0.0f, 0.0f, 1050.0f, 0.28f, 1.7f, 0.0f, 0.0f },
        { SkillKind::Frenzy,   12.5f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 3.4f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::ArrowRain,34.0f,  4 , 420.0f, 180.0f,  44.0f, 12.0f, 2.2f, 0.40f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };
    static const SkillDef windchimeSkills[3] = {
        { SkillKind::Bolt,      5.2f, 1, 320.0f,  22.0f,  56.0f, 15.0f, 0.0f, 0.0f, 640.0f, 0.30f, 1.8f, 0.0f, 0.0f },
        { SkillKind::Warcry,   12.0f, 1,   0.0f, 225.0f,   0.0f,  0.0f, 3.0f, 0.0f,  0.0f, 0.0f, 0.0f, 150.0f, 42.0f },
        { SkillKind::Heal,     30.0f,  4 ,   0.0f, 225.0f, 238.0f, 58.0f, 2.2f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };
    static const SkillDef lingxiSkills[3] = {
        { SkillKind::Bolt,      5.3f, 1, 312.0f,  24.0f,  58.0f, 16.0f, 0.0f, 0.0f, 630.0f, 0.30f, 1.7f, 0.0f, 0.0f },
        { SkillKind::Heal,     15.5f, 1,   0.0f, 200.0f, 152.0f, 40.0f, 1.3f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { SkillKind::Warcry,   33.0f,  4 ,   0.0f, 250.0f,   0.0f,  0.0f, 3.9f, 0.0f,  0.0f, 0.0f, 0.0f, 290.0f, 78.0f },
    };
    static const SkillDef dewSkills[3] = {
        { SkillKind::Bolt,      5.0f, 1, 300.0f,  26.0f,  52.0f, 14.0f, 0.0f, 0.0f, 620.0f, 0.34f, 1.9f, 0.0f, 0.0f },
        { SkillKind::Guard,    13.5f, 1,   0.0f,   0.0f,   0.0f,  0.0f, 4.5f, 0.0f,  0.0f, 0.0f, 0.0f, 250.0f, 72.0f },
        { SkillKind::Heal,     31.0f,  4 ,   0.0f, 230.0f, 255.0f, 62.0f, 2.5f, 0.0f,  0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    };

    static const SkillDef* tables[ROLE_COUNT] = {
        bladeSkills, guardSkills, assassinSkills, mageSkills,
        stormSkills, archerSkills, cannonSkills, druidSkills,
        boneSkills, frostSkills, rockSkills, windSkills,
        blazeSkills, rendSkills, fangSkills,
        aegisSkills, mireSkills, colossusSkills,
        foxSkills, waspSkills, ravenSkills, wraithSkills,
        starSkills, candleSkills, hawkSkills, musketSkills,
        songSkills, springSkills, moonSkills, vineSkills,
        pojunSkills, wolfSkills, spearSkills,
        boulderSkills, xuanwuSkills, ironwallSkills,
        shadeSkills, crescentSkills, owlSkills,
        fireflySkills, dreamSkills, thunderSkills,
        bowstringSkills, moonchaseSkills, deadeyeSkills,
        windchimeSkills, lingxiSkills, dewSkills
    };
    const int i = static_cast<int>(r);
    const SkillDef* table = tables[(i >= 0 && i < ROLE_COUNT) ? i : 0];
    if (idx < 0) idx = 0;
    if (idx > 2) idx = 2;
    return table[idx];
}

// -----------------------------------------------------------------------------
//  法力（蓝条）
//  每个英雄都有蓝条，放技能按最大法力百分比扣除；蓝 buff 提升回蓝并给 20% 冷却缩减。
// -----------------------------------------------------------------------------
namespace mana_cfg {
    constexpr float SKILL_COST[3] = { 0.050f, 0.075f, 0.140f };  // 三个技能各扣多少比例（按技能等级微调）
    constexpr float SKILL_COST_PER_RANK = 0.010f;  // 技能每升一级，消耗 +1% 最大法力
    constexpr float COOLDOWN_PER_RANK   = 0.045f;  // 技能每升一级，冷却 -4.5%
    constexpr float NO_MANA_EPS   = 0.5f;
}

// -----------------------------------------------------------------------------
//  红 / 蓝 buff
//  蓝 buff：回蓝 + 20% 冷却缩减（所有英雄一致）
//  红 buff：所有英雄普攻附带真实伤害与减速；战坦额外加最大生命并回血，
//           刺客/法师额外加物攻与法强
// -----------------------------------------------------------------------------
namespace buff_cfg {
    constexpr float DURATION       = 60.0f;
    constexpr float BLUE_CDR       = 0.20f;   // 技能冷却 -20%
    constexpr float BLUE_MANA_MUL  = 2.2f;    // 回蓝速度倍率
    constexpr float RED_TRUE       = 14.0f;   // 每次普攻的额外真实伤害
    constexpr float RED_TRUE_PER_LV = 2.0f;
    constexpr float RED_SLOW       = 0.22f;
    constexpr float RED_SLOW_TIME  = 1.3f;
    constexpr float RED_HP         = 260.0f;  // 战坦：最大生命
    constexpr float RED_PHYS       = 18.0f;   // 刺客/法师：物攻
    constexpr float RED_MAGIC      = 22.0f;   // 刺客/法师：法强
}

// -----------------------------------------------------------------------------
//  装备
//  只有两种属性：物理攻击（普攻 + 物理技能）与法术强度（法术技能）。
//  金币够了在「装备」面板里手动买，最多 6 格。
// -----------------------------------------------------------------------------
namespace item_cfg {
    // 合成链：大装备由 1~3 件小装备升级而来，只补差价（= 总价 − 材料总价）。
    // 合成后材料被消耗、格子净减少，所以不会被"六格全满"卡死。
    constexpr int MAX_PARTS = 3;
    struct ItemDef {
        const wchar_t* name;
        const wchar_t* desc;
        float cost;                 // 总价值（直接买的价格）
        float phys;
        float magic;
        float hp;
        int   part[MAX_PARTS];      // 合成材料 id，-1 = 空
    };

    // id 0~3 是人人买得起的基础小件；4~9 中级；10~17 高级。
    // 前端 ITEMS 数组必须和这里逐行一致（顺序 / 价格 / 材料）。
    inline constexpr ItemDef kItems[] = {
        // ---- 基础小件（250~300 金，开局就能买）----
        { L"短剑",   L"物理攻击 +8",              250.0f,  8.0f,  0.0f,   0.0f, { -1, -1, -1 } },
        { L"咒符",   L"法术强度 +10",             250.0f,  0.0f, 10.0f,   0.0f, { -1, -1, -1 } },
        { L"生命石", L"最大生命 +150",            300.0f,  0.0f,  0.0f, 150.0f, { -1, -1, -1 } },
        { L"铁护腕", L"物攻 +5 · 生命 +90",       300.0f,  5.0f,  0.0f,  90.0f, { -1, -1, -1 } },
        // ---- 中级（小件合成，只补 150~350 差价）----
        { L"长剑",   L"物理攻击 +20",             550.0f, 20.0f,  0.0f,   0.0f, {  0, -1, -1 } },
        { L"法杖",   L"法术强度 +24",             550.0f,  0.0f, 24.0f,   0.0f, {  1, -1, -1 } },
        { L"战斧",   L"物攻 +16 · 生命 +200",     700.0f, 16.0f,  0.0f, 200.0f, {  0,  2, -1 } },
        { L"法冠",   L"法强 +20 · 生命 +190",     700.0f,  0.0f, 20.0f, 190.0f, {  1,  2, -1 } },
        { L"护身甲", L"最大生命 +340",            650.0f,  0.0f,  0.0f, 340.0f, {  2, -1, -1 } },
        { L"双刃",   L"物攻 +14 · 法强 +14",      650.0f, 14.0f, 14.0f,   0.0f, {  0,  1, -1 } },
        // ---- 高级（中件继续往上合）----
        { L"巨剑",   L"物理攻击 +42",            1200.0f, 42.0f,  0.0f,   0.0f, {  4, -1, -1 } },
        { L"秘典",   L"法术强度 +50",            1200.0f,  0.0f, 50.0f,   0.0f, {  5, -1, -1 } },
        { L"血魔斧", L"物攻 +32 · 生命 +560",    1500.0f, 32.0f,  0.0f, 560.0f, {  6,  8, -1 } },
        { L"贤者冠", L"法强 +38 · 生命 +560",    1500.0f,  0.0f, 38.0f, 560.0f, {  7,  8, -1 } },
        { L"虚空刃", L"物攻 +38 · 法强 +38",     1600.0f, 38.0f, 38.0f,   0.0f, {  9, -1, -1 } },
        { L"不灭铠", L"最大生命 +760",           1400.0f,  0.0f,  0.0f, 760.0f, {  8, -1, -1 } },
        { L"破军",   L"物理攻击 +82",            2200.0f, 82.0f,  0.0f,   0.0f, { 10, -1, -1 } },
        { L"圣杯",   L"法术强度 +98",            2200.0f,  0.0f, 98.0f,   0.0f, { 11, -1, -1 } },
    };

    constexpr int COUNT = static_cast<int>(sizeof(kItems) / sizeof(kItems[0]));
    constexpr int MAX_SLOTS = 6;

    inline const ItemDef& itemDef(int i) {
        if (i < 0) i = 0;
        if (i >= COUNT) i = COUNT - 1;
        return kItems[i];
    }
    inline bool isUpgrade(int id) {
        return id >= 0 && id < COUNT && kItems[id].part[0] >= 0;
    }
    // 材料折算掉的金币
    inline float partsValue(int id) {
        if (id < 0 || id >= COUNT) return 0.0f;
        float sum = 0.0f;
        for (int k = 0; k < MAX_PARTS; ++k) {
            const int p = kItems[id].part[k];
            if (p >= 0 && p < COUNT) sum += kItems[p].cost;
        }
        return sum;
    }
    // 手里有全部材料时，升级只需补这个差价
    inline float upgradePrice(int id) {
        if (id < 0 || id >= COUNT) return 0.0f;
        const float v = kItems[id].cost - partsValue(id);
        return v > 0.0f ? v : 0.0f;
    }
}

// -----------------------------------------------------------------------------
//  小兵 / 防御塔 / 水晶
// -----------------------------------------------------------------------------
namespace unit_cfg {
    constexpr float MINION_HP        = 230.0f;
    constexpr float MINION_ATK       = 19.0f;
    constexpr float MINION_RANGE     = 96.0f;
    constexpr float MINION_ATK_SPEED = 1.0f;
    constexpr float MINION_SPEED     = 118.0f;
    constexpr float MINION_RADIUS    = 18.0f;

    constexpr float TOWER_HP         = 1150.0f;
    constexpr float TOWER_ATK        = 92.0f;
    constexpr float TOWER_RANGE      = 340.0f;
    // 水晶也会还手，但伤害和射程都比塔弱一档——推水晶是"磨"，不是"秒"
    constexpr float BASE_ATK         = 56.0f;
    constexpr float BASE_RANGE       = 300.0f;
    constexpr float BASE_ATK_SPEED   = 0.55f;
    constexpr float TOWER_ATK_SPEED  = 0.85f;

    constexpr float BASE_HP          = 1450.0f;
}

} // namespace vr
