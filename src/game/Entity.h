// =============================================================================
//  Entity.h  ——  对局中的所有"活物"
//
//  继承结构：
//      Unit（基类：位置、血量、攻击、受击）
//        ├── Hero      英雄：等级、经验、金币、技能冷却、共鸣、护盾
//        ├── Minion    小兵：沿兵线推进
//        └── Structure 建筑物：防御塔 / 水晶（不可移动，水晶需先破塔）
// =============================================================================
#pragma once
#include <vector>
#include <string>
#include "../core/Vec2.h"
#include "../core/Color.h"
#include "../core/Config.h"

namespace vr {

class World;   // 前向声明，避免头文件循环包含

enum class UnitKind : int { Hero = 0, Minion = 1, Tower = 2, Base = 3 };

// -----------------------------------------------------------------------------
//  Unit：所有单位的公共基类
// -----------------------------------------------------------------------------
class Unit {
public:
    virtual ~Unit() = default;

    Unit(UnitKind k, int team_, const Vec2& p, float hp_, float radius_)
        : kind(k), team(team_), pos(p), radius(radius_), hp(hp_), maxHp(hp_) {}

    // 每帧逻辑，具体行为由子类实现
    virtual void update(World& w, float dt) = 0;

    // ---- 战斗 ----
    bool  isAlive()   const { return hp > 0.0f && deathTimer < 0.0f; }
    bool  isDying()   const { return deathTimer >= 0.0f; }
    float hpPct()     const { return maxHp > 0.0f ? clampf(hp / maxHp, 0.0f, 1.0f) : 0.0f; }
    float currentSpeed() const { return moveSpeed * slowMul(); }
    float slowMul()   const { return slowTimer > 0.0f ? (1.0f - slowAmount) : 1.0f; }

    // 结算伤害，返回实际造成值（含护盾吸收）
    float takeDamage(World& w, float amount, Unit* source, bool skillDamage);

    // 控制免疫（净化期间的英雄为真）
    virtual bool controlImmune() const { return false; }

    void applySlow(float amount, float duration);
    // 眩晕：期间不能移动 / 普攻 / 施法；免疫控制时无效
    void applyStun(float duration);

    // ---- 数据 ----
    UnitKind kind;
    int      team = 0;
    Vec2     pos;
    Vec2     face = Vec2(0.0f, -1.0f);   // 朝向（单位向量）
    float    radius = 20.0f;
    float    hp = 100.0f, maxHp = 100.0f;
    float    attack = 10.0f;
    float    attackRange = 100.0f;
    float    attackSpeed = 1.0f;         // 次/秒
    float    moveSpeed = 200.0f;

    float atkTimer = 0.0f;               // 攻击冷却倒计时
    float hitFlash = 0.0f;               // 受击白闪，1 -> 0
    float deathTimer = -1.0f;            // >=0 表示正在播放死亡动画
    float slowTimer = 0.0f;
    float slowAmount = 0.0f;
    float stunTimer = 0.0f;              // 眩晕剩余时间
    float silenceTimer = 0.0f;           // 沉默剩余时间（不能放技能）
    float attackAnim = 0.0f;             // 攻击动作进度 1 -> 0
    int   id = 0;

    bool isStunned() const { return stunTimer > 0.0f; }
    bool isSilenced() const { return silenceTimer > 0.0f; }

    // 联机：客机保存"主机给的目标位置"，每帧插值过去，避免 20Hz 的抖动。
    // netPrev 是上一帧的渲染位置，netT 在 [0,1] 间按一个快照间隔推进：
    // 这样位置是"匀速滑过去"而不是"快追上时突然变慢"，肉眼才不会一顿一顿。
    Vec2  netTarget = Vec2(0.0f, 0.0f);
    Vec2  netPrev   = Vec2(0.0f, 0.0f);
    float netT      = 1.0f;
    bool  netSnap   = false;             // 首帧直接就位，不要从 0 飞过去
};

// -----------------------------------------------------------------------------
//  Hero：玩家与敌方 AI 操控的英雄
// -----------------------------------------------------------------------------
class Hero : public Unit {
public:
    Hero(Role r, int team_, const Vec2& p);

    void update(World& w, float dt) override;

    // 输入意图（由玩家输入或 AI 决策写入）
    Vec2  moveDir = Vec2(0.0f, 0.0f);
    bool  wantMove = false;

    // ---- 卡死自愈 ----
    // 想走却几乎没位移（被墙角 / 建筑 / 一堆兵夹住）时，沿兵线横向让开半步，
    // 再斜着绕过去；否则英雄会长时间钉在原地，把整条兵线堵在身后。
    float stuckWindow = 0.0f;   // 0.6s 统计窗口
    float stuckMoved  = 0.0f;   // 窗口内累计位移
    float detourTimer = 0.0f;   // 绕行剩余时间
    Vec2  detourDir   = Vec2(0.0f, 0.0f);

    // ---- 成长 ----
    Role  role = Role::Blade;
    int   lane = 1;          // 所属路（0=左 1=中 2=右），AI 分路推进用
    int   level = 1;
    float xp = 0.0f;
    float gold = 0.0f;
    int   itemLevel = 0;     // 已购买装备件数（HUD / 经济面板用）
    int   kills = 0, deaths = 0;
    // 赏金：别人现在击杀自己能拿多少钱。开局满额，被连续击杀后递减，
    // 自己连续拿人头则上涨（上限 / 下限见 match_cfg::BOUNTY_*）。
    float bounty = match_cfg::HERO_KILL_GOLD;
    float damageDealt = 0.0f;

    // ---- 法力 ----
    float mana = 0.0f, maxMana = 100.0f;
    float manaRegen = 6.0f;

    // ---- 装备加成 ----
    float physBonus = 0.0f;                 // 物攻（装备 + 红 buff）
    float magicBonus = 0.0f;                // 法强（装备 + 红 buff）
    float itemPhys = 0.0f, itemMagic = 0.0f; // 纯装备加成（红 buff 到期后要还原）
    int   items[item_cfg::COUNT] = {};      // 每件装备的持有件数
    int   itemCount = 0;                    // 已占用格子数（上限 6）

    // ---- 红蓝 buff ----
    float blueBuffTimer = 0.0f;
    float redBuffTimer = 0.0f;

    float cdr() const { return blueBuffTimer > 0.0f ? buff_cfg::BLUE_CDR : 0.0f; }
    // 技能吃哪个属性：法师/辅助吃法强，其余吃物攻
    float skillPower() const { return magicRole(role) ? magicBonus : physBonus; }
    float redTrueDamage() const {
        return buff_cfg::RED_TRUE + buff_cfg::RED_TRUE_PER_LV * match_cfg::LEVEL_GROWTH * static_cast<float>(level - 1);
    }
    bool  hasRedBuff() const { return redBuffTimer > 0.0f; }
    // 装备/等级/buff 变化后重算最大生命与攻法加成
    void  recalcMaxHp();
    void  recalcBonus();
    float itemHp() const;
    float skillManaCost(int idx) const;

    // ---- 技能 ----
    float skillCd[3] = { 0.0f, 0.0f, 0.0f };
    int   skillCasts[3] = { 0, 0, 0 };
    float castAnim[3] = { 0.0f, 0.0f, 0.0f };
    // ---- 手动技能加点 ----
    int   skillRank[3] = { 0, 0, 0 };  // 三个技能各自加了几级
    int   skillPoints = 0;             // 待分配点数（每升一级 +1）

    // 技能点了至少 1 级才算学会；大招仍受 4 级门槛约束（加点时已校验）
    bool  skillUnlocked(int idx) const {
        return idx >= 0 && idx <= 2 && skillRank[idx] > 0;
    }
    // 能否给第 idx 个技能加点：有点数、未满级、且满足解锁等级
    bool  canUpgradeSkill(int idx) const;
    void  upgradeSkill(int idx);

    // ---- 状态 ----
    float shield = 0.0f;
    float shieldTimer = 0.0f;
    float resonance = 0.0f;              // 共鸣值 0~100，满值时下一技能强化
    bool  inBush = false;
    float revealTimer = 0.0f;            // 攻击后短暂暴露
    float respawnTimer = 0.0f;           // >0 表示死亡等待复活
    float atkSpeedBuffTimer = 0.0f;
    float moveSpeedBuffTimer = 0.0f;
    float stealthTimer = 0.0f;           // 潜行（技能给的隐身，和草丛隐身叠加）
    float huntBuffTimer = 0.0f;          // 击杀战狼：普攻强化
    float hasteBuffTimer = 0.0f;         // 击杀灵鹿：移速强化
    float objectiveBuffTimer = 0.0f;     // 击杀暴君 / 主宰：全队输出强化
    float healGlow = 0.0f;
    // 泉水回血攒到一定量再弹一次绿色数字，避免每帧刷屏
    float healAccum = 0.0f;
    float healTextCd = 0.0f;
    float levelFlash = 0.0f;      // 升级瞬间的扩散光环

    // ---- 回城引导（王者荣耀式）----
    // >0 表示正在引导；期间禁止移动/普攻/施法，受到伤害或按下移动即打断
    float recallChannel = 0.0f;
    float recallTotal = 4.0f;

    // ---- 召唤师技能冷却 + 普攻目标优先级 ----
    // 原本挂在 World 上，但联机时两个英雄各有各的冷却，必须跟着英雄走。
    float healCd = 0.0f, healCdMax = 60.0f;
    float recallCd = 0.0f, recallCdMax = 20.0f;
    int   targetMode = 0;        // 0=自动 1=优先建筑 2=优先小兵
    float zoneTimer = 0.0f;              // 站在伤害区内的闪烁提示

    // ---- 召唤师技能（开局选一个）----
    int   summonId = static_cast<int>(SummonKind::Heal);
    float summonCd = 0.0f;
    float summonCdMax = 60.0f;

    // ---- 召唤师技能带来的状态 ----
    float purifyTimer = 0.0f;    // 净化：免疫控制
    float rampageTimer = 0.0f;   // 狂暴：增伤 + 吸血
    float weakenTimer = 0.0f;    // 弱化（负面）：输出降低
    float sprintTimer = 0.0f;    // 疾跑：额外移速
    float lifesteal = 0.0f;      // 吸血比例（狂暴期间 >0）

    // 统计数据（经济面板用）
    int   assists = 0;

    bool  controlImmune() const override { return purifyTimer > 0.0f; }
    bool  summonReady() const { return summonCd <= 0.0f; }
    // 输出倍率：狂暴增伤、弱化减伤、暴君/主宰的全队增益
    float damageMul() const {
        float m = 1.0f;
        if (rampageTimer > 0.0f) m *= 1.0f + summonDef(SummonKind::Rampage).value;
        if (weakenTimer > 0.0f)  m *= 1.0f - summonDef(SummonKind::Weaken).value;
        if (objectiveBuffTimer > 0.0f) m *= 1.12f;   // 暴君 / 主宰：全队 +12% 输出
        return m;
    }

    // 草丛隐身 / 技能潜行都算隐身；技能潜行不做"出手破隐"，靠时间自然结束
    bool  isStealthed() const { return stealthTimer > 0.0f || (inBush && revealTimer <= 0.0f); }
    float effectiveAttackSpeed() const {
        return attackSpeed * (atkSpeedBuffTimer > 0.0f ? 1.42f : 1.0f);
    }
    // 普攻伤害（狩猎增益生效时更高；装备的物理攻击直接加在这里）
    float attackPower() const {
        return (attack + physBonus) * (huntBuffTimer > 0.0f ? 1.18f : 1.0f) * damageMul();
    }
    float effectiveMoveSpeed() const {
        return moveSpeed * slowMul()
             * (moveSpeedBuffTimer > 0.0f ? 1.26f : 1.0f)
             * (hasteBuffTimer > 0.0f ? 1.14f : 1.0f)
             * (sprintTimer > 0.0f ? (1.0f + summonDef(SummonKind::Sprint).value) : 1.0f);
    }
    // 物理防御 / 法术防御：职业底值 + 等级成长，减免走 def/(def+K) 曲线。
    // 面板要显示这两项，对拼里也真的按类型减伤（物理打物防、法系打法防）。
    float armor() const {
        return def_cfg::ARMOR_BASE[static_cast<int>(roleClassOf(role))]
             + def_cfg::ARMOR_PER_LEVEL * match_cfg::LEVEL_GROWTH * static_cast<float>(level - 1);
    }
    float magicResist() const {
        return def_cfg::MRES_BASE[static_cast<int>(roleClassOf(role))]
             + def_cfg::MRES_PER_LEVEL * match_cfg::LEVEL_GROWTH * static_cast<float>(level - 1);
    }

    void gainXp(World& w, float amount);
    void gainGold(World& w, float amount);
    void addResonance(World& w, float amount);
    void levelUp(World& w);
    float xpNeeded() const;
    void respawn(World& w);
    // 回城完成：传送回泉水并回满部分生命
    void teleportHome(World& w);
    bool isRecalling() const { return recallChannel > 0.0f; }

    float attackReach() const { return attackRange + radius; }
};

// -----------------------------------------------------------------------------
//  Minion：小兵，沿兵线向敌方推进
// -----------------------------------------------------------------------------
class Minion : public Unit {
public:
    Minion(int team_, const Vec2& p, float laneOffset);

    void update(World& w, float dt) override;

    float laneOffset = 0.0f;     // 相对本路兵线中心的横向偏移，避免完全重叠
    int   lane = 1;              // 属于哪条路（0=左 1=中 2=右），用于多路寻路
    float spawnDelay = 0.0f;

    // 中立野怪：原地不动，被打后才会反击
    bool  stationary = false;
    int   campIndex = -1;
    int   campKind  = 0;        // 营地种类（0=战狼 … 7=河道蟹），渲染用
    float aggroTimer = 0.0f;

    // 冒险模式的怪：主动追击英雄；boss 用于 HUD 血条与更大的外观
    bool  hunter = false;
    bool  boss   = false;
};

// -----------------------------------------------------------------------------
//  Structure：防御塔与水晶
// -----------------------------------------------------------------------------
class Structure : public Unit {
public:
    Structure(UnitKind k, int team_, const Vec2& p, float hp_, float radius_);

    void update(World& w, float dt) override;

    bool invulnerable = false;   // 水晶在防御塔存活时无敌
    bool highTower = false;      // 高地塔（原三座水晶改的），联机快照用 itemLevel 标记
    float shotGlow = 0.0f;       // 开火后的发光反馈
    float invulnTimer = 0.0f;    // 干扰：己方塔短暂无敌
    Vec2  aimDir = Vec2(0.0f, -1.0f);
};

} // namespace vr
