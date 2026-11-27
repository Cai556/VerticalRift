// =============================================================================
//  World.h  ——  一局对战的全部状态与规则
//
//  职责划分：
//    World   掌管单位容器、弹道、伤害区、粒子、兵线节奏、胜负判定、摄像机。
//    EnemyAI 只负责"敌方英雄这一帧想做什么"，通过写 Hero 的意图字段来操控，
//            与玩家输入走完全相同的执行路径，保证规则公平。
// =============================================================================
#pragma once
#include <memory>
#include <vector>
#include "../core/Config.h"
#include "../render/DrawList.h"
#include "Entity.h"
#include "EnemyAI.h"

namespace vr {

// 对局模式：首页选择
enum class GameMode : int {
    Duel = 0,      // 1v1 单挑
    Team3v3,       // 3v3 小队
    Team5v5,       // 5v5 大乱斗
    Adventure      // 冒险：刷怪过关
};

constexpr int MAX_TEAM_SIZE = 5;

// 联机角色：主机跑权威模拟并广播快照；客机不模拟，只回放快照
enum class NetRole : int { Off = 0, Host = 1, Guest = 2 };

// 音效事件：C++ 只发出事件码，前端合成声音（游戏逻辑不依赖音频库）
enum class Sfx : int {
    Hit = 0, HeroHit, SkillCast, Ultimate, Death, TowerShot,
    LevelUp, Gold, Shield, Blink, Meteor, ArrowRain, Victory, Defeat, Respawn, ResOn
};

// 弹道
struct Projectile {
    Vec2  pos, vel;
    float radius = 9.0f;
    float damage = 0.0f;
    int   team = 0;
    bool  pierce = false;
    bool  isSkill = false;
    float slowAmount = 0.0f;
    float slowTime = 0.0f;
    float life = 2.2f;
    float trailTimer = 0.0f;
    float visual = 1.0f;
    float trueDmg = 0.0f;      // 红 buff：命中时额外真实伤害
    int   ownerId = 0;         // 施法者单位 id（远程普攻也要能拿到击杀与金币）
    Color color = pal::ARCANE;
    bool  alive = true;
    std::vector<int> hitIds;   // 穿透弹道已命中的单位，避免同一次射击重复结算
};

// 伤害区域（陨石、箭雨、剑刃风暴）
struct Zone {
    Vec2  pos;
    float radius = 100.0f;
    float duration = 0.0f;
    float life = 0.0f;
    float total = 0.0f;        // 初始总时长，用于计算已过时间
    float delay = 0.0f;
    float tickInterval = 0.0f;
    float tickTimer = 0.0f;
    float damage = 0.0f;
    int   team = 0;
    int   kind = 0;            // 0=陨石 1=箭雨 2=剑刃风暴
    int   ownerId = 0;         // 跟随施法者（剑刃风暴）
    bool  followOwner = false;
    float slowAmount = 0.0f;
    float slowTime = 0.0f;
    bool  alive = true;
    bool  singleHit = false;
    bool  fired = false;
    float flash = 0.0f;
    float spin = 0.0f;
    Color color = pal::FROST;
};

// 粒子
struct Particle {
    Vec2  pos, vel;
    float life = 0.6f, maxLife = 0.6f;
    float size = 4.0f;
    float drag = 2.4f;
    float kind = 0.0f;         // 0=圆点 1=拖尾线段
    float rot = 0.0f;
    Color color = pal::WHITE;
};

// HUD 字段索引：与 web/ui.js 中的读取顺序一一对应
enum HudIndex : int {
    HUD_HERO_HP = 0, HUD_HERO_MAX_HP, HUD_HERO_LEVEL, HUD_HERO_XP, HUD_XP_NEED, HUD_GOLD,
    HUD_RESONANCE,
    HUD_CD0, HUD_CD1, HUD_CD2,
    HUD_CDMAX0, HUD_CDMAX1, HUD_CDMAX2,
    HUD_UNLOCK0, HUD_UNLOCK1, HUD_UNLOCK2,
    HUD_ENEMY_HP, HUD_ENEMY_MAX_HP, HUD_ENEMY_LEVEL, HUD_ENEMY_ROLE,
    HUD_BLUE_TOWER_HP, HUD_RED_TOWER_HP, HUD_BLUE_BASE_HP, HUD_RED_BASE_HP,
    HUD_BLUE_TOWER_MAX, HUD_RED_TOWER_MAX, HUD_BLUE_BASE_MAX, HUD_RED_BASE_MAX,
    HUD_TIME, HUD_STATE, HUD_CAMERA_Y, HUD_KILLS, HUD_DEATHS,
    HUD_RESPAWN, HUD_ENEMY_RESPAWN, HUD_SHIELD, HUD_ATK_BUFF, HUD_MOVE_BUFF,
    HUD_PLAYER_ROLE, HUD_STEALTH, HUD_ENEMY_STEALTH, HUD_WAVE_CD,
    HUD_KILLS_TOTAL, HUD_ENEMY_KILLS, HUD_PLAYER_ALIVE, HUD_ENEMY_ALIVE,
    HUD_SHAKE, HUD_END_FLASH, HUD_WAVE_INDEX, HUD_GAME_TIME, HUD_DAMAGE,
    HUD_CAMERA_X, HUD_HUNT_BUFF, HUD_HASTE_BUFF, HUD_INTRO,
    // 召唤师技能与目标选择（王者荣耀式的两个技能键 + 推塔/清兵切换）
    HUD_HEAL_CD, HUD_HEAL_CDMAX, HUD_RECALL_CD, HUD_RECALL_CDMAX,
    HUD_RECALLING, HUD_RECALL_T, HUD_RECALL_DONE,
    HUD_TARGET_MODE, HUD_ITEM_LEVEL, HUD_ENEMY_ITEM_LEVEL,
    // 模式与队伍状态
    HUD_MODE, HUD_TEAM_SIZE, HUD_ALLY_COUNT,
    HUD_WAVE_NO, HUD_WAVE_TOTAL, HUD_ADV_STATE, HUD_ADV_TIMER,
    HUD_ENEMY_COUNT,
    // 队友 4 组，每组 5 个字段：hp / maxHp / level / alive / role
    HUD_ALLY0_HP, HUD_ALLY0_MAX, HUD_ALLY0_LV, HUD_ALLY0_ALIVE, HUD_ALLY0_ROLE,
    HUD_ALLY1_HP, HUD_ALLY1_MAX, HUD_ALLY1_LV, HUD_ALLY1_ALIVE, HUD_ALLY1_ROLE,
    HUD_ALLY2_HP, HUD_ALLY2_MAX, HUD_ALLY2_LV, HUD_ALLY2_ALIVE, HUD_ALLY2_ROLE,
    HUD_ALLY3_HP, HUD_ALLY3_MAX, HUD_ALLY3_LV, HUD_ALLY3_ALIVE, HUD_ALLY3_ROLE,
    // 敌方英雄 5 组，用于小地图与"还有几个敌人"的提示（hp / maxHp / level / alive / role）
    HUD_FOE0_HP, HUD_FOE0_MAX, HUD_FOE0_LV, HUD_FOE0_ALIVE, HUD_FOE0_ROLE,
    HUD_FOE1_HP, HUD_FOE1_MAX, HUD_FOE1_LV, HUD_FOE1_ALIVE, HUD_FOE1_ROLE,
    HUD_FOE2_HP, HUD_FOE2_MAX, HUD_FOE2_LV, HUD_FOE2_ALIVE, HUD_FOE2_ROLE,
    HUD_FOE3_HP, HUD_FOE3_MAX, HUD_FOE3_LV, HUD_FOE3_ALIVE, HUD_FOE3_ROLE,
    HUD_FOE4_HP, HUD_FOE4_MAX, HUD_FOE4_LV, HUD_FOE4_ALIVE, HUD_FOE4_ROLE,
    HUD_BOSS_HP, HUD_BOSS_MAX,
    // ---- 召唤师技能 ----
    HUD_SUM_ID, HUD_SUM_CD, HUD_SUM_CDMAX,
    // ---- 对战数据（经济面板）----
    HUD_BLUE_TOWER_DOWN, HUD_RED_TOWER_DOWN,
    // 每名英雄 6 项：gold / kills / deaths / assists / damage / items
    HUD_STAT_ALLY0 = HUD_RED_TOWER_DOWN + 1,   // 5 组，起点 + i*6（0 号是玩家自己）
    HUD_STAT_FOE0  = HUD_STAT_ALLY0 + 5 * 6,   // 5 组，起点 + i*6
    // ---- 法力 / buff / 装备 ----
    HUD_MANA       = HUD_STAT_FOE0 + 5 * 6,
    HUD_MANA_MAX,
    HUD_BLUE_BUFF,
    HUD_RED_BUFF,
    HUD_ITEM0,                                  // item_cfg::COUNT 件装备的持有数（玩家）
    HUD_ITEM_LAST  = HUD_ITEM0 + item_cfg::COUNT - 1,
    HUD_PHYS,
    HUD_MAGIC,
    // 每名英雄的 6 个装备槽，存"装备 id + 1"，0 表示空（经济面板展示用）
    HUD_LOADOUT_ALLY0 = HUD_MAGIC + 1,          // 5 组 × 6 槽
    HUD_LOADOUT_FOE0  = HUD_LOADOUT_ALLY0 + 5 * 6,
    // ---- 播报（顶部击杀条）----
    // 一个环形"最新一条"槽位 + 递增序号：前端只在序号变化时弹一条，
    // 不需要在 wasm 里维护字符串。
    HUD_FEED_SEQ = HUD_LOADOUT_FOE0 + 5 * 6,
    HUD_FEED_TYPE,          // 0 空 / 1 英雄击杀 / 2 野怪 / 3 暴君主宰 / 4 关卡
    HUD_FEED_ACTOR,         // 击杀者职业 id，-1 表示无
    HUD_FEED_ACTOR_TEAM,
    HUD_FEED_VICTIM,
    HUD_FEED_VICTIM_TEAM,
    HUD_FEED_CAMP,          // 野怪种类（0..10），-1 表示不是野怪
    HUD_FEED_VALUE,         // 关卡号 / 赏金等附加数值
    HUD_OBJECTIVE_BUFF,     // 暴君 / 主宰增益剩余秒数
    HUD_TYRANT_CD,          // 暴君刷新倒计时（0 = 在场 / 本模式没有）
    HUD_OVERLORD_CD,        // 主宰刷新倒计时
    HUD_PACK_CD,            // 最近的己方塔后血包冷却（0 = 可拾取）
    // ---- 手动技能加点（v10）----
    HUD_SKILL_RANK0, HUD_SKILL_RANK1, HUD_SKILL_RANK2,  // 三个技能各加了几级
    HUD_SKILL_POINTS,        // 待分配技能点
    HUD_CAN_UPGRADE,         // 位标记：bit0/1/2 表示该技能此刻能否加点
    HUD_COUNT
};

// 防御塔后侧的血包：己方英雄走上去回血，之后进冷却（塔被拆则失效）
struct HealPack {
    Vec2  pos;
    int   team = 0;
    int   lane = 0;
    float cd   = 0.0f;
};

// 顶部播报的一条记录。只用数字 + 类别，具体文案由前端按英雄名拼。
struct KillFeed {
    int type = 0;        // 0 空 / 1 英雄击杀 / 2 野怪 / 3 暴君·主宰 / 4 关卡
    int actor = -1;      // 击杀者职业 id
    int actorTeam = 0;
    int victim = -1;     // 被击杀者职业 id
    int victimTeam = 1;
    int camp = -1;       // 野怪种类
    int value = 0;       // 关卡号 / 赏金
};

class World {
public:
    World();

    // ---- 对局控制 ----
    void start(Role playerRole, GameMode mode = GameMode::Duel);
    GameMode mode() const { return mode_; }
    int teamSize() const { return teamSize_; }
    // 前端上报可视区域（世界单位），用于摄像机边界与纵向构图
    void setViewport(float w, float h);
    // 小地图上沿（view 坐标）：由前端按"队友栏实际底部 + 留白"换算后回传，
    // 避免窄屏上 CSS 固定像素的队友栏压住小地图。C++ 只负责用这个值绘制。
    void setMinimapTop(float viewY);
    float minimapTop() const { return minimapTop_; }

    // ---- 外部输入 ----
    void setMoveInput(float x, float y);
    bool pressSkill(int idx);
    // 拖拽瞄准：按住技能键拖动时预览落点，松手按该方向释放
    void setSkillAim(int idx, float dx, float dy);
    void clearSkillAim();
    bool pressSkillDirected(int idx, float dx, float dy);

    // ---- 召唤师技能（王者荣耀式：回城 / 恢复）----
    bool useHeal();
    bool useRecall();
    // ---- 召唤师技能（开局十选一）----
    void setSummonerChoice(int id) { summonChoice_ = id; }
    int  summonerChoice() const { return summonChoice_; }
    // 联机：主机记录客机选的召唤师技能，开局时落到远端英雄身上
    void setGuestSummoner(int id) { netGuestSummon_ = id; }
    // 玩家按下召唤师技能键；dx/dy 是拖拽方向（可为零，表示自动瞄准）
    bool useSummon(float dx, float dy);
    // 通用入口：任何英雄（含 AI）都能释放
    bool castSummoner(Hero& h, Vec2 aim);
    // ---- 装备商店 ----
    // 给玩家买（金币不足 / 格子满了会失败）；材料齐时自动改成"合成，只补差价"
    bool buyItem(int id);
    bool buyBestFor(Hero& h);          // 原生端 B 键：给玩家挑一件最合适的
    bool buyItemFor(Hero& h, int id);
    // 卖掉一件装备：只退还原价的一部分（见 itemSellPrice），联机由主机权威执行
    bool sellItem(int id);
    bool sellItemFor(Hero& h, int id);
    float itemSellPrice(int id) const;
    bool autoShopFor(Hero& h);         // 人机按职业挑装备（玩家自己不会被调用）
    int  itemCountOwned(const Hero& h) const;
    // 这件装备当前实际要付多少钱；材料齐 → 差价，否则 → 全价。
    // 返回 -1 表示买不了（id 非法 / 格子满且不是合成）。
    float itemPriceFor(const Hero& h, int id, bool* outUpgrade = nullptr) const;
    // ---- 阵亡观战：死亡时玩家可以拖动镜头看局势 ----
    bool isPlayerDead() const { return player_ != nullptr && !player_->isAlive(); }
    bool freeCamera() const { return camFree_; }
    // 阵亡观战时把镜头直接对准某个世界坐标（拖小地图取景框用）
    void centerCamera(float wx, float wy);
    void panCamera(float dx, float dy);   // 只在自由视角下生效

    // ---- 普攻键与目标优先级 ----
    // mode 0=自动（英雄>小兵>建筑） 1=优先建筑 2=优先小兵
    void pressAttack();
    void setTargetMode(int mode);
    void finishRecall(Hero& h);   // 由 Hero 在传送回泉水时回调（联机要区分是谁回城）

    // ---------------- 联机 ----------------
    // 联机开局：mode 0=1v1 1=3v3 2=5v5（由房主选择，客机从 hello 里拿到同一个值）
    void startOnlineHost(Role hostRole, Role guestRole, int mode);
    void startOnlineGuest(Role myRole, int mode);
    NetRole netRole() const { return netRole_; }
    // 按下普攻时在脚下亮一圈攻击范围（0.9 秒淡出）
    void flashAttackRange() { atkRangeFlash_ = 0.9f; }
    int  netTeam() const { return netTeam_; }

    // 主机：把远端玩家的输入落到他的英雄上
    void applyRemoteInput(float moveX, float moveY, int skill,
                          float aimX, float aimY, int flags, int mode);
    // 主机：把当前世界打包成 float 快照
    void buildSnapshot();
    const float* netBuffer() const { return netBuf_.data(); }
    int  netBufferSize() const { return static_cast<int>(netBuf_.size()); }
    // 客机：应用快照
    void applySnapshot(const float* d, int n);
    void netLerp(float dt);
    // 客机：镜像单位增删后，重新绑定所有裸指针与多路建筑数组
    void rebindNetPointers();
    Hero* remoteHero() const { return remoteHero_; }
    int  targetMode() const { return (player_ != nullptr) ? player_->targetMode : 0; }
    // 按优先级索敌（普攻与技能共用）
    Unit* findTargetMode(const Unit& self, float range, int mode);

    // ---- 每帧推进 ----
    void update(float dt);

    // ---- 输出给前端 ----
    const DrawList& drawList() const { return draw_; }
    // 屏幕空间图层（小地图等），前端用不跟随摄像机的变换绘制
    const DrawList& uiList() const { return ui_; }
    const float* hud() const { return hud_; }
    static constexpr int HUD_SIZE = HUD_COUNT;
    const std::vector<int>& sfxEvents() const { return sfx_; }
    void clearSfx() { sfx_.clear(); }
    bool running() const { return state_ == 0; }
    Role playerRole() const { return playerRole_; }
    Hero* playerHero() const { return player_; }
    // 手动技能加点（网页 vr_skill_upgrade / 原生端共用）
    bool upgradePlayerSkill(int idx) {
        if (player_ == nullptr || !player_->canUpgradeSkill(idx)) return false;
        player_->upgradeSkill(idx);
        return true;
    }

    // ---- 战斗辅助（Entity / EnemyAI 也会调用）----
    Unit* findTarget(const Unit& self, float range, bool preferHero, bool needAttackable);
    Unit* findClosestHero(const Vec2& p, int enemyTeam, float range);
    Unit* findNearestEnemy(const Vec2& p, int enemyTeam, float range, bool includeStructures);
    bool  isVisibleTo(const Unit& target, int viewerTeam) const;
    // 生成一枚弹道（普攻与投射类技能共用）
    void  fireProjectile(const Vec2& from, const Vec2& to, float speed, float radius,
                         float damage, int team, const Color& color, bool isSkill = false,
                         int ownerId = 0, float trueDmg = 0.0f,
                         float slowAmt = 0.0f, float slowT = 0.0f);
    bool  castSkill(Hero& h, int idx, Vec2 aim);
    void  dealDamage(Unit* target, float amount, Unit* source, bool skillDamage, bool showText);
    void  spawnHitParticles(const Vec2& p, const Color& c, int count, float speed);
    void  spawnParticles(const Vec2& p, const Color& c, int count, float speed,
                         float size, float life, float kind = 0.0f);
    // 金币进账飘字：只给本机玩家弹，主机 / 客机各走各的入口
    void  addGoldText(const Vec2& p, float amount);
    // 绿色治疗数字（"+N"）：恢复 / 血包 / 治疗技能 / 泉水共用，同一位置会合并
    void  addHealText(const Vec2& p, float amount, float size = 1.15f);
    // 泉水位置（水晶后方）：复活、回城、回血都用它，不再贴着水晶回血
    Vec2  fountainPos(int team) const;
    void  addSfx(Sfx s) { sfx_.push_back(static_cast<int>(s)); }
    void  addResonanceFrom(Hero& h, float v);
    void  onUnitKilled(Unit& victim, Unit* killer);
    Vec2  laneTarget(int team, float laneOffset) const;
    Vec2  laneTargetLane(int team, int lane, float laneOffset) const;
    int   laneCount() const { return laneCount_; }
    float laneCenterX(int lane) const { return laneCenterX_[lane]; }
    // 该路在纵坐标 y 处的中心 x：边路是弯的，中路是直的
    float laneCurveX(int lane, float y) const;
    // 沿路前进的前视点：小兵用它就能顺着弯道走，而不是一头扎向终点
    Vec2  laneWaypoint(int team, int lane, const Vec2& from,
                       float laneOffset, float lookahead) const;
    // 给英雄/小兵分配一条路
    int   laneForIndex(int i) const;
    bool  pointInBush(const Vec2& p) const;
    bool  campAvailable(int index) const;
    // ---- 可穿越墙体 ----
    // 普通移动会被挡住；位移类技能（冲刺 / 瞬移 / 闪现）不经过这里，能直接过去。
    void  resolveWalls(Vec2& p, float radius) const;
    // 小兵绕行：前方若有己方英雄 / 小兵挡路，返回一个侧向分量（已归一化上限 1），
    // 让小兵贴着挡路者滑过去，而不是被顶在身后堆成一团。
    Vec2  minionAvoid(const Unit& self, const Vec2& dir, float look) const;
    bool  wallActive(int i) const {
        return i >= 0 && i < map_cfg::WALL_COUNT && wallActive_[i];
    }
    bool  pointInWall(const Vec2& p) const;
    // 调试用：读取双方英雄坐标
    float debugPlayerX() const { return player_ ? player_->pos.x : -1.0f; }
    float debugPlayerY() const { return player_ ? player_->pos.y : -1.0f; }
    float debugEnemyX()  const { return enemy_ ? enemy_->pos.x : -1.0f; }
    float debugEnemyY()  const { return enemy_ ? enemy_->pos.y : -1.0f; }
    float debugEnemyRole() const { return enemy_ ? static_cast<float>(static_cast<int>(enemy_->role)) : -1.0f; }
    float debugEnemyTeam() const { return enemy_ ? static_cast<float>(enemy_->team) : -1.0f; }
    float debugPlayerRole() const { return player_ ? static_cast<float>(static_cast<int>(player_->role)) : -1.0f; }
    // 调试：units_ 里第 n 个英雄的 team（10+）和 role（20+）
    float debugHeroTeam(int n) const {
        int c = 0;
        for (auto& up : units_) {
            if (up->kind != UnitKind::Hero) continue;
            if (c == n) return static_cast<float>(up->team);
            ++c;
        }
        return -1.0f;
    }
    float debugHeroRole(int n) const {
        int c = 0;
        for (auto& up : units_) {
            if (up->kind != UnitKind::Hero) continue;
            if (c == n) return static_cast<float>(static_cast<int>(static_cast<Hero*>(up.get())->role));
            ++c;
        }
        return -1.0f;
    }
    float debugUnitCount() const { return static_cast<float>(units_.size()); }
    // 回归用：按 units_ 下标读单位字段（0 kind / 1 team / 2 x / 3 y / 4 radius）
    // 主要给"英雄卡死""小兵堵成一团"这类场景做自动化检测。
    float debugUnitField(int i, int k) const {
        if (i < 0 || static_cast<size_t>(i) >= units_.size()) return -1.0f;
        const Unit& u = *units_[static_cast<size_t>(i)];
        switch (k) {
            case 0: return static_cast<float>(static_cast<int>(u.kind));
            case 1: return static_cast<float>(u.team);
            case 2: return u.pos.x;
            case 3: return u.pos.y;
            case 4: return u.radius;
            case 5: return u.isAlive() ? 1.0f : 0.0f;
            case 6: return (u.kind == UnitKind::Hero && static_cast<const Hero&>(u).wantMove)
                           ? 1.0f : 0.0f;
            case 7: return u.atkTimer;
            case 8: return u.hp;
            case 9: return u.stunTimer;
            case 10: return u.attackRange;
            default: return u.isAlive() ? 1.0f : 0.0f;
        }
    }
    // 回归用：每队只能有一座水晶、laneCount 座高地塔
    float debugBaseCount(int team) const {
        return static_cast<float>((team == 0) ? blueBases_.size() : redBases_.size());
    }
    float debugHighCount(int team) const {
        return static_cast<float>((team == 0) ? blueHighs_.size() : redHighs_.size());
    }
    // 调试用：在给定优先级下，玩家当前会锁定什么（-1 无 / 0 英雄 / 1 小兵 / 2 塔 / 3 水晶）
    float debugTargetKind(int mode);
    // 仅供自动化回归：走真实结算流程击杀第 index 个英雄
    // （0=玩家，1..=队友，之后=敌方），revive=true 时立刻在泉水复活。
    // 用来验证赏金递减：连杀同一个敌人，击杀者拿到的钱必须逐次减少。
    void debugKillHero(int index, bool revive);
    // 供 AI 读取战场建筑
    Structure* towerOf(int team) const;
    // 多路：取某一路上的塔（AI 在自己那路推进时要判断的是这路的塔）
    Structure* towerOfLane(int team, int lane) const;
    void updateFountain(float dt);      // 泉水持续回血回蓝
    void updateHealPacks(float dt);     // 血包拾取与冷却
    void updateAIShopping(float dt);    // 敌方人机按职业自动出装
    Structure* baseOf(int team) const;
    // 找最近的敌方英雄（AI 选对手用）
    Hero* nearestEnemyHero(const Hero& self) const;
    // 敌方英雄数量 / 队友列表（渲染与 HUD 用）
    const std::vector<Hero*>& allies() const { return allies_; }
    const std::vector<Hero*>& enemies() const { return enemies_; }

    // ---- 视角与视野 -------------------------------------------------------
    // 联机加入方是红方，世界坐标沿用的是主机的（自己出生在 y 小的一端），
    // 所以要把整张图转 180° 才和开房方一样"从下往上推进"。
    // 单挑 / 冒险 / 开房方永远是蓝方，flip = false，画面与旧版完全一致。
    bool  viewFlipped() const { return netRole_ == NetRole::Guest; }
    // 我方阵营：快照在客机侧做过一次翻转，所以两端"我方"都恒为 0。
    int   viewTeam() const { return player_ != nullptr ? player_->team : 0; }
    // 镜像采用「局部锚点平移」：地面整体转 180°，但每个单位 / 建筑 / 装饰
    // 只把中心搬到镜像位置、自身不旋转，所以血条、影子、塔顶核心、树冠这些
    // 固定上下偏移保持原号即可。渲染代码里显式留着这个系数，是为了标出
    // 「这里是一个附着偏移」；若将来改回整体旋转，只要把它改成 -1。
    float vySign() const { return 1.0f; }
    // 蓝方让英雄停在屏幕 58%；红方画面整体镜像，要落在同样的 58%，
    // 就需要他在"世界可视区"里处于 42% 处。而红方基地离地图上边界只有 130，
    // 算出来 camY 会是负数 —— 因此允许红方镜头略微越过地图上边界，
    // drawGround() 已把草地向外延伸，不会出现黑边。
    float viewCameraOffsetY() const { return viewFlipped() ? viewH_ * 0.42f : viewH_ * 0.58f; }
    float cameraMinY() const { return viewFlipped() ? -viewH_ * 0.42f : 0.0f; }
    // 下边界：蓝方基地贴着地图底边，站在泉水里会被屏幕底部的技能键挡住。
    // 允许镜头越过下边界一段（红方在上边界已经在 cameraMinY 里允许越界了）。
    float cameraMaxY() const {
        const float base = std::max(cameraMinY(), world_cfg::WORLD_H - viewH_);
        return viewFlipped() ? base : base + viewH_ * 0.24f;
    }
    // 该单位 / 该点是否落在两个闪现范围的友方视野内（渲染与小地图过滤用）
    bool  unitInVision(const Unit& u) const;
    bool  pointInVision(const Vec2& p, int team) const;
    int   debugVisibleFoes() const;
    // 调试：玩家最近的那个血包（距离 / 剩余冷却），用来核对"抢对方血包"是否真的触发
    void  debugWarpPlayer(float x, float y) {
        if (player_ != nullptr) player_->pos = Vec2(x, y);
    }
    float debugNearestPackDist() const;
    float debugNearestPackCd() const;
    // 回归专用：暴君 / 主宰的位置，验证它们不会被玩家"推着走"
    Vec2 debugBossPos(int which) const {
        Vec2 p(0.0f, 0.0f);
        for (const auto& up : units_) {
            const Unit* u = up.get();
            if (u->kind != UnitKind::Minion) continue;
            const Minion& m = static_cast<const Minion&>(*u);
            if (!m.boss) continue;
            const int kind = (m.campIndex >= 0 && m.campIndex < map_cfg::CAMP_COUNT)
                           ? map_cfg::kCamps[m.campIndex].kind : 0;
            if (kind == which) return m.pos;
        }
        return p;
    }

private:
    void createTeams();
    void createHeroesForMode();
    void spawnAdventureWave();
    void updateAdventure(float dt);
    void updateHeroAI(float dt);
    void spawnWave();
    void updateWaves(float dt);
    void updatePlayerInput(float dt);
    void updateUnits(float dt);
    void updateProjectiles(float dt);
    void updateZones(float dt);
    void updateParticles(float dt);
    void updateTexts(float dt);
    void updateCamera(float dt);
    void updateCamps(float dt);
    void spawnCamp(int index);
    void checkVictory();
    Vec2 computeAim(const Hero& h) const;
    Vec2 pickSkillPoint(const Hero& h, float range, Vec2 aim) const;
    void damageArea(const Vec2& center, float radius, int team, float damage,
                    Hero* source, bool skill);

    // ---- 渲染 ----
    // 视野判断是 O(N²)：每帧只算一次缓存，主画面 / 血条 / 小地图共用。
    // 客机（手机）上这一项能省掉三遍重复遍历。
    std::vector<unsigned char> visibleCache_;
    std::vector<const Unit*>   drawSort_;   // 每帧复用的排序缓冲，避免反复分配
    void rebuildVisibility();
    bool visibleAt(size_t i) const {
        return i < visibleCache_.size() ? (visibleCache_[i] != 0) : true;
    }
    void buildDraw();
    void buildUi();
    void drawMinimap();
    void drawGround();
    void drawHealPacks();   // 塔后血包：单独一层画在单位之上
    void drawZones();
    void drawTowerThreat();
    void drawAttackRange();
    void drawSkillPreview();
    void drawUnitsSorted();
    void drawUnit(const Unit& u);
    void drawHero(const Hero& h);
    void drawMinion(const Minion& m);
    void drawStructure(const Structure& s);
    void drawProjectiles();
    void drawParticles();
    void drawHealthBars();
    void drawRoleEmblem(const Hero& h, float cx, float cy, float r);
    void drawHeroCrest(const Hero& h, float cx, float cy, float r);
    void writeHud();

    // ---- 数据 ----
    std::vector<std::unique_ptr<Unit>> units_;
    std::vector<Projectile> projectiles_;
    std::vector<Zone>       zones_;
    std::vector<Particle>   particles_;
    std::vector<FloatText>  texts_;

    Hero* player_ = nullptr;
    Hero* enemy_  = nullptr;              // 当前"最近的敌人"，兼容旧逻辑
    std::vector<Hero*> allies_;           // 队友（不含玩家）
    std::vector<Hero*> enemies_;          // 全部敌方英雄
    std::vector<EnemyAI> aiPool_;         // 每个 AI 英雄一个大脑

    // 联机状态
    NetRole netRole_ = NetRole::Off;
    bool    netStartPending_ = false;     // startOnlineXxx 内部置真：start() 不要清掉联机身份
    int     netTeam_ = 0;
    Role    netGuestRole_ = Role::Archer;
    Hero*   remoteHero_ = nullptr;        // 主机：远端玩家操控的英雄（不走 AI）
    std::vector<float> netBuf_;           // 快照缓冲，避免每帧重新分配
    // 客机镜像：按主机单位 id 原地更新，避免每 50ms 全量销毁重建（会闪屏）
    // 客机插值节奏：按实际到达间隔自适应，网络抖动时也能匀速播放
    float           atkRangeFlash_ = 0.0f;  // 普攻范围指示的剩余时间
    float           netSnapGap_ = 0.05f;    // 一包快照应播多久（秒）
    // 最近的包间隔峰值（缓慢衰减）：手机网络会偶发晚到，播放时长要按峰值留余量，
    // 否则那一拍会先播完、停住等包，看起来就是"卡一下"。
    float           netGapPeak_ = 0.05f;
    float           netSinceSnap_ = 0.05f;  // 距上一包的累计帧时间
    bool            netCameraSnapped_ = false;  // 客机首帧是否已把镜头对准自己
    bool            netMirrorReady_ = false;
    std::vector<int> netIds_;             // 与 units_ 平行：对应的主机单位 id
    int             netSelfId_ = -1;      // 主机 remoteHero_ 的 id，即客机自己
    // 多路建筑：每条路一套塔+水晶。1v1 只有 lane 0 一个元素。
    std::vector<Structure*> blueTowers_;   // 每条路的蓝塔
    std::vector<Structure*> redTowers_;
    std::vector<Structure*> blueBases_;    // 真正的水晶（每队一个）
    std::vector<Structure*> redBases_;
    std::vector<Structure*> blueHighs_;    // 高地塔（原来的三座水晶改的）
    std::vector<Structure*> redHighs_;

    std::vector<HealPack> healPacks_;   // 每座塔后一个

    // 兼容旧单指针的快捷访问（lane 0）
    Structure* blueTower_ = nullptr;
    Structure* redTower_  = nullptr;
    Structure* blueBase_  = nullptr;
    Structure* redBase_   = nullptr;

    DrawList draw_;
    DrawList ui_;
    std::vector<int> sfx_;
    EnemyAI ai_;

    Role  playerRole_ = Role::Blade;
    Role  enemyRole_  = Role::Archer;
    GameMode mode_ = GameMode::Duel;
    int   teamSize_ = 1;
    int   laneCount_ = 1;                 // 本局多少条路
    float laneCenterX_[lane_cfg::MAX_LANES] = { 620.0f, 620.0f, 620.0f };  // 本局各路“基地处”中心 x
    float laneAmp_ = 0.0f;                // 本局边路中段向外拐的幅度（0 = 直线）

    // 冒险模式（闯关）
    int   advWave_     = 0;        // 当前关卡序号（1 起）
    int   advWaveTotal_ = 12;      // 总关卡数
    int   advState_    = 0;        // 0=准备 1=战斗中 2=清场间歇
    float advTimer_    = 0.0f;
    float advBossHp_   = 0.0f;
    float advBossMax_  = 0.0f;
    int   advCleared_  = 0;        // 已通关卡数（阵亡不清零，用于结算）

    // 顶部播报：只保留"最新一条 + 序号"，前端按序号去重
    KillFeed feed_;
    int      feedSeq_ = 0;
    void pushFeed(int type, const Hero* actor, const Hero* victim, int camp, int value = 0);
    // 击杀暴君 / 主宰：给整支队伍挂增益
    void grantObjectiveBuff(int team, float seconds, float gold);
    bool wallActive_[map_cfg::WALL_COUNT] = {};

    // 击杀结算里不能直接往 units_ 里 push_back：伤害通常发生在
    // for (auto& up : units_) 的遍历中间，扩容会让迭代器全部失效。
    // 先攒到待生成队列，等这一帧所有遍历结束再统一挂进世界。
    std::vector<std::unique_ptr<Unit>> pendingSpawns_;
    void flushPendingSpawns();

    // 客机不跑 updateCamps，大龙刷新倒计时由快照尾部下发
    float netTyrantCd_  = 0.0f;
    float netOverlordCd_ = 0.0f;

    float intro_     = 0.0f;    // 开局倒计时，期间冻结战斗
    float gameTime_  = 0.0f;
    float aiShopTimer_ = 0.0f;  // 人机出装节流（每秒最多买一件）
    float waveTimer_ = 0.0f;
    int   waveIndex_ = 0;
    int   state_     = 0;       // 0=进行中 1=胜利 2=失败
    float stateTimer_ = 0.0f;
    float endFlash_  = 0.0f;

    float camX_   = 0.0f;
    float camY_   = 0.0f;
    bool  camFree_ = false;     // 阵亡后镜头脱离英雄，交给玩家拖动
    float minimapTop_ = 258.0f;  // 小地图上沿（view 坐标），前端可覆盖
    float viewW_  = world_cfg::VIEW_W;
    float viewH_  = world_cfg::VIEW_H;
    float shake_  = 0.0f;
    float shakeX_ = 0.0f, shakeY_ = 0.0f;

    float joyX_ = 0.0f, joyY_ = 0.0f;
    bool  joyActive_ = false;

    int   aimSkill_ = -1;                    // 正在瞄准的技能，-1 表示没有
    Vec2  aimDir_ = Vec2(0.0f, -1.0f);

    // 召唤师技能状态
    int   recallDone_ = 0;                   // 刚完成一次回城（供前端播报）
    int   summonChoice_ = static_cast<int>(SUMMON_DEFAULT);   // 开局前选的召唤师技能
    int   netGuestSummon_ = static_cast<int>(SUMMON_DEFAULT); // 客机选的召唤师技能
    // 对战数据：双方推掉的塔数
    int   blueTowersDown_ = 0;
    int   redTowersDown_  = 0;

    float hud_[HUD_SIZE] = { 0.0f };
    int   nextId_ = 1;
    float campRespawn_[map_cfg::CAMP_COUNT] = {};
    bool  campActive_[map_cfg::CAMP_COUNT] = {};   // 本局是否启用这个营地
};

} // namespace vr
