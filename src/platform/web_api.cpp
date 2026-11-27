// =============================================================================
//  web_api.cpp  ——  WebAssembly 导出接口
//
//  前端只通过下面这几个函数与 C++ 交互：
//    vr_start / vr_update / vr_move / vr_skill       —— 驱动游戏
//    vr_draw_ptr / vr_draw_count                     —— 读取绘制指令缓冲
//    vr_text_ptr / vr_text_count                     —— 读取飘字
//    vr_hud_ptr  / vr_hud_size                       —— 读取 HUD 数值
//    vr_sfx_ptr  / vr_sfx_count / vr_sfx_clear       —— 读取音效事件
//
//  这样前端完全不含游戏规则，删掉网页也只影响画面表现。
// =============================================================================
#include <emscripten/emscripten.h>
#include "../game/World.h"

using namespace vr;

namespace {
World* g_world = nullptr;

World& world() {
    if (g_world == nullptr) g_world = new World();
    return *g_world;
}

// 本局所有英雄的访问顺序：玩家 → 队友 → 敌方。
// 局内属性面板只列这一批人（而不是 48 个英雄大全），装备加成也在这里读实时值。
Hero* heroAt(int i) {
    World& w = world();
    if (i == 0) return w.playerHero();
    const std::vector<Hero*>& allies = w.allies();
    const int na = static_cast<int>(allies.size());
    if (i - 1 < na) return allies[i - 1];
    const int j = i - 1 - na;
    const std::vector<Hero*>& foes = w.enemies();
    if (j >= 0 && j < static_cast<int>(foes.size())) return foes[j];
    return nullptr;
}
} // namespace

extern "C" {

EMSCRIPTEN_KEEPALIVE
void vr_start(int role) {
    world().start(static_cast<Role>(role), GameMode::Duel);
}

// 带模式开局：0=单挑 1=3v3 2=5v5 3=冒险
EMSCRIPTEN_KEEPALIVE
void vr_start_mode(int role, int mode) {
    if (mode < 0) mode = 0;
    if (mode > 3) mode = 3;
    world().start(static_cast<Role>(role), static_cast<GameMode>(mode));
}

// -----------------------------------------------------------------------------
//  技能 / 召唤师技能详情（首页"点开看介绍"用，数值直接读 Config.h，避免前端抄一遍）
//  field: 0 kind 1 cooldown 2 unlockLevel 3 range 4 radius 5 damage
//         6 damagePerLevel 7 duration 8 tickInterval 9 slowAmount 10 slowTime
//         11 shield 12 shieldPerLevel
// -----------------------------------------------------------------------------
EMSCRIPTEN_KEEPALIVE
float vr_skill_field(int role, int idx, int field) {
    const SkillDef& s = skillDef(static_cast<Role>(role), idx);
    switch (field) {
        case 0:  return static_cast<float>(static_cast<int>(s.kind));
        case 1:  return s.cooldown;
        case 2:  return static_cast<float>(s.unlockLevel);
        case 3:  return s.range;
        case 4:  return s.radius;
        case 5:  return s.damage;
        case 6:  return s.damagePerLevel;
        case 7:  return s.duration;
        case 8:  return s.tickInterval;
        case 9:  return s.slowAmount;
        case 10: return s.slowTime;
        case 11: return s.shield;
        default: return s.shieldPerLevel;
    }
}

// -----------------------------------------------------------------------------
//  英雄基础数值（首页"英雄属性总览"用）
//  field: 0 hp 1 hpPerLevel 2 attack 3 attackPerLevel 4 range 5 attackSpeed
//         6 moveSpeed 7 radius 8 projectileSpeed 9 mana 10 manaPerLevel 11 manaRegen
//         12 职业族（0 战士 1 坦克 2 刺客 3 法师 4 射手 5 辅助）
// -----------------------------------------------------------------------------
EMSCRIPTEN_KEEPALIVE
float vr_role_field(int role, int field) {
    if (role < 0 || role >= ROLE_COUNT) return 0.0f;
    const RoleDef& d = roleDef(static_cast<Role>(role));
    switch (field) {
        case 0:  return d.maxHp;
        case 1:  return d.hpPerLevel;
        case 2:  return d.attack;
        case 3:  return d.attackPerLevel;
        case 4:  return d.attackRange;
        case 5:  return d.attackSpeed;
        case 6:  return d.moveSpeed;
        case 7:  return d.radius;
        case 8:  return d.projectileSpeed;
        case 9:  return d.maxMana;
        case 10: return d.manaPerLevel;
        case 11: return d.manaRegen;
        default: return static_cast<float>(static_cast<int>(roleClassOf(static_cast<Role>(role))));
    }
}

// 地图尺寸：前端 / 自动化测试算比例时不能写死数字
EMSCRIPTEN_KEEPALIVE
float vr_world_w() { return world_cfg::WORLD_W; }
EMSCRIPTEN_KEEPALIVE
float vr_world_h() { return world_cfg::WORLD_H; }

// 本局启用的可穿越墙体数量（测试用：1v1 应该 0，5v5 应该 4）
EMSCRIPTEN_KEEPALIVE
int vr_wall_count() {
    int n = 0;
    for (int i = 0; i < map_cfg::WALL_COUNT; ++i) {
        if (world().wallActive(i)) ++n;
    }
    return n;
}

// QA 专用：把玩家挪到指定坐标，供 tools/net2.mjs 触发「击杀播报同步」用例。
// 只在自检脚本里调用；游戏 UI 不暴露这个入口，也不会影响正常对局。
EMSCRIPTEN_KEEPALIVE
void vr_debug_warp(float x, float y) {
    world().debugWarpPlayer(x, y);
}

// 仅自动化回归用：给玩家加经验，验证升级 / 加点 / 等级上限
EMSCRIPTEN_KEEPALIVE
void vr_debug_xp(float amount) {
    Hero* h = world().playerHero();
    if (h != nullptr) h->gainXp(world(), amount);
}

// 回归专用：击杀第 index 个英雄（1 = 第一个敌人），revive=1 时立刻复活
EMSCRIPTEN_KEEPALIVE
void vr_debug_kill_hero(int index, int revive) {
    world().debugKillHero(index, revive != 0);
}

// 这个点是否落在墙里（测试"走路过不去"用）
EMSCRIPTEN_KEEPALIVE
int vr_point_in_wall(float x, float y) {
    return world().pointInWall(Vec2(x, y)) ? 1 : 0;
}

// 三个技能各消耗多少比例的最大法力（0.055 / 0.085 / 0.13）
EMSCRIPTEN_KEEPALIVE
float vr_skill_mana_pct(int idx) {
    if (idx < 0) idx = 0;
    if (idx > 2) idx = 2;
    return mana_cfg::SKILL_COST[idx] * 100.0f;
}

// 召唤师技能：0 cooldown 1 range 2 value 3 duration
EMSCRIPTEN_KEEPALIVE
float vr_summon_field(int kind, int field) {
    const SummonDef& d = summonDef(static_cast<SummonKind>(kind));
    switch (field) {
        case 0:  return d.cooldown;
        case 1:  return d.range;
        case 2:  return d.value;
        default: return d.duration;
    }
}

// 联机：主机开局（hostRole 是我，guestRole 是远端选的英雄，mode 0=1v1 1=3v3 2=5v5）
EMSCRIPTEN_KEEPALIVE
void vr_start_host(int hostRole, int guestRole, int mode) {
    world().startOnlineHost(static_cast<Role>(hostRole), static_cast<Role>(guestRole), mode);
}

// 联机：客机开局（myRole 是我，mode 由主机的 hello 下发）
EMSCRIPTEN_KEEPALIVE
void vr_start_guest(int myRole, int mode) {
    world().startOnlineGuest(static_cast<Role>(myRole), mode);
}

// 按下普攻时调用：在脚下显示一圈攻击范围（纯表现，0.9 秒淡出）
EMSCRIPTEN_KEEPALIVE
void vr_show_attack_range() {
    world().flashAttackRange();
}

// 主机：写入远端玩家输入
EMSCRIPTEN_KEEPALIVE
void vr_remote_input(float mx, float my, int skill, float ax, float ay, int flags, int mode) {
    world().applyRemoteInput(mx, my, skill, ax, ay, flags, mode);
}

// 主机：打包快照，返回指针与长度
EMSCRIPTEN_KEEPALIVE
void vr_snapshot_build() {
    world().buildSnapshot();
}
EMSCRIPTEN_KEEPALIVE
const float* vr_snapshot_ptr() {
    return world().netBuffer();
}
EMSCRIPTEN_KEEPALIVE
int vr_snapshot_size() {
    return world().netBufferSize();
}

// 客机：应用快照
EMSCRIPTEN_KEEPALIVE
void vr_snapshot_apply(const float* data, int n) {
    world().applySnapshot(data, n);
}

// 联机角色：0=单机 1=主机 2=客机
EMSCRIPTEN_KEEPALIVE
int vr_net_role() {
    return static_cast<int>(world().netRole());
}


EMSCRIPTEN_KEEPALIVE
void vr_update(float dt) {
    world().update(dt);
}

EMSCRIPTEN_KEEPALIVE
void vr_move(float x, float y) {
    world().setMoveInput(x, y);
}

EMSCRIPTEN_KEEPALIVE
void vr_set_view(float w, float h) {
    world().setViewport(w, h);
}

// 小地图上沿（view 坐标）：前端按队友栏底部 + 留白换算后回传，
// 窄屏上就能把小地图整体压到队友头像下面，而不是被头像挡住。
EMSCRIPTEN_KEEPALIVE
void vr_set_minimap_top(float y) {
    world().setMinimapTop(y);
}

EMSCRIPTEN_KEEPALIVE
int vr_attack() {
    world().pressAttack();
    return 1;
}

EMSCRIPTEN_KEEPALIVE
int vr_heal() {
    return world().useHeal() ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE
int vr_recall() {
    return world().useRecall() ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE
int vr_target_mode(int mode) {
    world().setTargetMode(mode);
    return world().targetMode();
}

// 开局前选择召唤师技能（1..10，见 Config.h 的 SummonKind）
EMSCRIPTEN_KEEPALIVE
void vr_set_summon(int id) {
    world().setSummonerChoice(id);
}

// 联机：主机登记客机选的召唤师技能
EMSCRIPTEN_KEEPALIVE
void vr_set_guest_summon(int id) {
    world().setGuestSummoner(id);
}

// 买装备：金币不足 / 装备栏已满都会返回 0
EMSCRIPTEN_KEEPALIVE
int vr_buy_item(int id) {
    return world().buyItem(id) ? 1 : 0;
}

// 卖装备：只退部分金币；联机客机不直接调这里，走主机权威上行。
EMSCRIPTEN_KEEPALIVE
int vr_sell_item(int id) {
    return world().sellItem(id) ? 1 : 0;
}

// 一键买当前属性最合适的（原生端快捷键 / 调试用）
EMSCRIPTEN_KEEPALIVE
int vr_buy_best() {
    Hero* p = world().playerHero();
    if (p == nullptr) return 0;
    return world().buyBestFor(*p) ? 1 : 0;
}

// 释放召唤师技能：dx/dy 是拖拽方向，传 0/0 表示自动瞄准
EMSCRIPTEN_KEEPALIVE
int vr_summon(float dx, float dy) {
    return world().useSummon(dx, dy) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE
int vr_skill(int idx) {
    return world().pressSkill(idx) ? 1 : 0;
}

// 手动技能加点：对本局玩家英雄的第 idx 个技能加 1 点，返回是否成功
EMSCRIPTEN_KEEPALIVE
int vr_skill_upgrade(int idx) {
    Hero* h = world().playerHero();
    if (h == nullptr) return 0;
    if (!h->canUpgradeSkill(idx)) return 0;
    h->upgradeSkill(idx);
    return 1;
}

// 给远端（联机客机）英雄加点：主机权威模拟里找到 remoteHero 再加
EMSCRIPTEN_KEEPALIVE
int vr_remote_skill_upgrade(int idx) {
    Hero* h = world().remoteHero();
    if (h == nullptr) return 0;
    if (!h->canUpgradeSkill(idx)) return 0;
    h->upgradeSkill(idx);
    return 1;
}

EMSCRIPTEN_KEEPALIVE
int vr_skill_rank(int idx) {
    Hero* h = world().playerHero();
    return (h != nullptr && idx >= 0 && idx <= 2) ? h->skillRank[idx] : 0;
}

EMSCRIPTEN_KEEPALIVE
int vr_skill_points() {
    Hero* h = world().playerHero();
    return (h != nullptr) ? h->skillPoints : 0;
}

// 拖拽瞄准：按下技能键时开始预览，松手时按方向释放
EMSCRIPTEN_KEEPALIVE
void vr_aim(int idx, float dx, float dy) {
    world().setSkillAim(idx, dx, dy);
}

EMSCRIPTEN_KEEPALIVE
void vr_aim_clear() {
    world().clearSkillAim();
}

EMSCRIPTEN_KEEPALIVE
int vr_skill_aim(int idx, float dx, float dy) {
    return world().pressSkillDirected(idx, dx, dy) ? 1 : 0;
}

// 阵亡后拖动镜头（dx/dy 是世界坐标的位移量，非死亡状态会被忽略）
EMSCRIPTEN_KEEPALIVE
void vr_cam_pan(float dx, float dy) {
    world().panCamera(dx, dy);
}

// 阵亡后拖小地图：把镜头中心直接对到世界坐标 (wx, wy)
EMSCRIPTEN_KEEPALIVE
void vr_cam_to(float wx, float wy) {
    world().centerCamera(wx, wy);
}

EMSCRIPTEN_KEEPALIVE
int vr_cam_free() {
    return world().freeCamera() ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE
const float* vr_draw_ptr() {
    return reinterpret_cast<const float*>(world().drawList().data());
}

EMSCRIPTEN_KEEPALIVE
int vr_draw_count() {
    return world().drawList().count();
}

EMSCRIPTEN_KEEPALIVE
const float* vr_text_ptr() {
    return reinterpret_cast<const float*>(world().drawList().texts());
}

EMSCRIPTEN_KEEPALIVE
int vr_text_count() {
    return world().drawList().textCount();
}

EMSCRIPTEN_KEEPALIVE
const float* vr_ui_ptr() {
    return reinterpret_cast<const float*>(world().uiList().data());
}

EMSCRIPTEN_KEEPALIVE
int vr_ui_count() {
    return world().uiList().count();
}

EMSCRIPTEN_KEEPALIVE
float vr_debug(int which) {
    switch (which) {
        case 0: return world().debugPlayerX();
        case 1: return world().debugPlayerY();
        case 2: return world().debugEnemyX();
        case 3: return world().debugEnemyY();
        case 4: return world().debugTargetKind(0);
        case 5: return world().debugTargetKind(1);
        case 6: return world().debugTargetKind(2);
        case 7: return world().debugEnemyRole();
        case 8: return world().debugEnemyTeam();
        case 9: return world().debugPlayerRole();
        case 10: return world().debugHeroTeam(0);
        case 11: return world().debugHeroRole(0);
        case 12: return world().debugHeroTeam(1);
        case 13: return world().debugHeroRole(1);
        // 镜像视角 / 视野回归自检用
        case 20: return world().viewFlipped() ? 1.0f : 0.0f;
        case 21: return static_cast<float>(world().debugVisibleFoes());
        case 22: return vision_cfg::RADIUS;
        case 23: return world().hud()[HUD_CAMERA_Y];
        case 24: return world().debugNearestPackDist();
        case 25: return world().debugNearestPackCd();
        case 26: return world().debugBaseCount(0);
        case 27: return world().debugBaseCount(1);
        case 28: return world().debugHighCount(0);
        case 29: return world().debugHighCount(1);
        // 30/31 = 暴君 X/Y，32/33 = 主宰 X/Y（验证野怪不会被推动）
        case 30: return world().debugBossPos(8).x;
        case 31: return world().debugBossPos(8).y;
        case 32: return world().debugBossPos(9).x;
        case 33: return world().debugBossPos(9).y;
        default: return world().debugUnitCount();
    }
}

// 回归专用：按 units_ 下标读单位字段（0 kind / 1 team / 2 x / 3 y / 4 radius / 5 alive）
EMSCRIPTEN_KEEPALIVE
float vr_debug_unit(int index, int field) {
    return world().debugUnitField(index, field);
}

EMSCRIPTEN_KEEPALIVE
const float* vr_hud_ptr() {
    return world().hud();
}

EMSCRIPTEN_KEEPALIVE
int vr_hud_size() {
    return World::HUD_SIZE;
}

EMSCRIPTEN_KEEPALIVE
const int* vr_sfx_ptr() {
    const std::vector<int>& e = world().sfxEvents();
    return e.empty() ? nullptr : e.data();
}

EMSCRIPTEN_KEEPALIVE
int vr_sfx_count() {
    return static_cast<int>(world().sfxEvents().size());
}

EMSCRIPTEN_KEEPALIVE
void vr_sfx_clear() {
    world().clearSfx();
}

// -----------------------------------------------------------------------------
//  局内属性面板：只统计本局英雄（玩家 + 队友 + 敌方），读的是实时数值，
//  所以等级成长、装备、红蓝 buff、暴君增益都已经算进去了。
//  stat field: 0 team / 1 role / 2 level / 3 hp / 4 maxHp / 5 攻击力
//              6 攻速 / 7 射程 / 8 移速 / 9 法力 / 10 最大法力 / 11 回蓝
//              12 物攻加成 / 13 法强加成 / 14 击杀 / 15 死亡 / 16 助攻
//              17 总输出 / 18 装备件数 / 19..24 六个装备格（id+1，0=空）
// -----------------------------------------------------------------------------
EMSCRIPTEN_KEEPALIVE
int vr_hero_count() {
    return 1 + static_cast<int>(world().allies().size())
             + static_cast<int>(world().enemies().size());
}

EMSCRIPTEN_KEEPALIVE
float vr_hero_stat(int i, int field) {
    const Hero* h = heroAt(i);
    if (h == nullptr) return 0.0f;
    switch (field) {
        case 0:  return static_cast<float>(h->team);
        case 1:  return static_cast<float>(static_cast<int>(h->role));
        case 2:  return static_cast<float>(h->level);
        case 3:  return h->hp;
        case 4:  return h->maxHp;
        case 5:  return h->attackPower();
        case 6:  return h->effectiveAttackSpeed();
        case 7:  return h->attackRange;
        case 8:  return h->effectiveMoveSpeed();
        case 9:  return h->mana;
        case 10: return h->maxMana;
        case 11: return h->manaRegen;
        case 12: return h->physBonus;
        case 13: return h->magicBonus;
        case 14: return static_cast<float>(h->kills);
        case 15: return static_cast<float>(h->deaths);
        case 16: return static_cast<float>(h->assists);
        case 17: return h->damageDealt;
        case 18: return static_cast<float>(h->itemCount);
        case 25: return h->bounty;   // 自查用：当前赏金（被连续击杀会下降）
        case 26: return h->armor();        // 物理防御
        case 27: return h->magicResist();  // 法术防御
        case 28: return static_cast<float>(h->skillRank[0]);
        case 29: return static_cast<float>(h->skillRank[1]);
        case 30: return static_cast<float>(h->skillRank[2]);
        default: {
            // 六个装备格：按 items[] 展开（和 HUD_LOADOUT 的顺序一致）
            const int slot = field - 19;
            if (slot < 0 || slot >= 6) return 0.0f;
            int seen = 0;
            for (int id = 0; id < item_cfg::COUNT; ++id) {
                for (int c = 0; c < h->items[id]; ++c) {
                    if (seen == slot) return static_cast<float>(id + 1);
                    ++seen;
                }
            }
            return 0.0f;
        }
    }
}

} // extern "C"
