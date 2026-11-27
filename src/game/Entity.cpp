// =============================================================================
//  Entity.cpp  ——  单位行为实现
// =============================================================================
#include "Entity.h"
#include "World.h"
#include <algorithm>
#include <cmath>

namespace vr {

// -----------------------------------------------------------------------------
//  Unit
// -----------------------------------------------------------------------------
void Unit::applySlow(float amount, float duration) {
    if (controlImmune()) return;
    // 取更强的减速，同时刷新时长
    if (amount >= slowAmount || slowTimer <= 0.0f) slowAmount = amount;
    slowTimer = std::max(slowTimer, duration);
}

void Unit::applyStun(float duration) {
    if (controlImmune() || duration <= 0.0f) return;
    stunTimer = std::max(stunTimer, duration);
}

float Unit::takeDamage(World& /*w*/, float amount, Unit* /*source*/, bool /*skillDamage*/) {
    if (!isAlive() || amount <= 0.0f) return 0.0f;

    float remain = amount;

    // 护盾优先吸收（只有英雄拥有护盾）
    if (kind == UnitKind::Hero) {
        Hero& h = static_cast<Hero&>(*this);
        if (h.shield > 0.0f) {
            const float absorbed = std::min(h.shield, remain);
            h.shield -= absorbed;
            remain -= absorbed;
            if (h.shield <= 0.0f) { h.shield = 0.0f; h.shieldTimer = 0.0f; }
        }
    }

    hp -= remain;
    hitFlash = 1.0f;
    if (hp < 0.0f) hp = 0.0f;
    return remain;
}

// -----------------------------------------------------------------------------
//  Hero
// -----------------------------------------------------------------------------
Hero::Hero(Role r, int team_, const Vec2& p)
    : Unit(UnitKind::Hero, team_, p, roleDef(r).maxHp, roleDef(r).radius), role(r) {
    const RoleDef& d = roleDef(r);
    maxHp = d.maxHp;
    hp = d.maxHp;
    attack = d.attack;
    attackRange = d.attackRange;
    attackSpeed = d.attackSpeed;
    moveSpeed = d.moveSpeed;
    maxMana = d.maxMana;
    mana = maxMana;
    manaRegen = d.manaRegen;
    // 开局每人一笔启动资金：够买一件小件，对线期不用空手出门
    gold = match_cfg::START_GOLD;
    skillPoints = match_cfg::SKILL_POINT_FIRST;  // 1 级送 1 点，玩家/AI 自行分配
    face = Vec2(0.0f, team_ == 0 ? -1.0f : 1.0f);
}

// 装备提供的生命上限
float Hero::itemHp() const {
    float v = 0.0f;
    for (int i = 0; i < item_cfg::COUNT; ++i) {
        if (items[i] > 0) v += item_cfg::itemDef(i).hp * static_cast<float>(items[i]);
    }
    return v;
}

// 等级 / 装备 / 红 buff 变化后重算最大生命
void Hero::recalcMaxHp() {
    const RoleDef& d = roleDef(role);
    float next = d.maxHp + d.hpPerLevel * match_cfg::LEVEL_GROWTH * static_cast<float>(level - 1) + itemHp();
    if (redBuffTimer > 0.0f && tankRole(role)) next += buff_cfg::RED_HP;

    const float delta = next - maxHp;
    maxHp = next;
    if (delta > 0.0f) hp += delta;        // 提升上限时同步补血，不会"血条凭空多一截空格"
    if (hp > maxHp) hp = maxHp;
    if (hp < 0.0f) hp = 0.0f;
}

// 装备 + 红 buff 的攻法加成
void Hero::recalcBonus() {
    float ip = 0.0f, im = 0.0f;
    for (int i = 0; i < item_cfg::COUNT; ++i) {
        const int n = items[i];
        if (n <= 0) continue;
        const item_cfg::ItemDef& it = item_cfg::itemDef(i);
        ip += it.phys * static_cast<float>(n);
        im += it.magic * static_cast<float>(n);
    }
    itemPhys = ip;
    itemMagic = im;

    // 红 buff 的"刺客 / 法师"分支：物攻与法强同时提升
    const bool redPower = (redBuffTimer > 0.0f) &&
                          (magicRole(role) || role == Role::Assassin);
    physBonus = itemPhys + (redPower ? buff_cfg::RED_PHYS : 0.0f);
    magicBonus = itemMagic + (redPower ? buff_cfg::RED_MAGIC : 0.0f);
}

float Hero::skillManaCost(int idx) const {
    if (idx < 0) idx = 0;
    if (idx > 2) idx = 2;
    const float rate = mana_cfg::SKILL_COST[idx]
        + mana_cfg::SKILL_COST_PER_RANK * static_cast<float>(std::max(0, skillRank[idx] - 1));
    return maxMana * rate;
}

bool Hero::canUpgradeSkill(int idx) const {
    if (idx < 0 || idx > 2) return false;
    if (skillPoints <= 0) return false;
    if (skillRank[idx] >= skill_cfg::MAX_RANK[idx]) return false;
    // 大招必须英雄 4 级才能点第一级；小技能 1 级即可
    const int needLv = (idx == 2) ? match_cfg::ULT_UNLOCK_LEVEL : 1;
    return level >= needLv;
}

void Hero::upgradeSkill(int idx) {
    if (!canUpgradeSkill(idx)) return;
    ++skillRank[idx];
    --skillPoints;
}

float Hero::xpNeeded() const {
    return match_cfg::XP_BASE + match_cfg::XP_STEP * static_cast<float>(level - 1);
}

void Hero::gainXp(World& w, float amount) {
    if (level >= match_cfg::MAX_LEVEL) return;
    xp += amount;
    while (level < match_cfg::MAX_LEVEL && xp >= xpNeeded()) {
        xp -= xpNeeded();
        levelUp(w);
    }
}

void Hero::levelUp(World& w) {
    const RoleDef& d = roleDef(role);
    ++level;
    const float steps = match_cfg::LEVEL_GROWTH * static_cast<float>(level - 1);
    recalcMaxHp();
    attack = d.attack + d.attackPerLevel * steps;
    hp = std::min(maxHp, hp + d.hpPerLevel * match_cfg::LEVEL_GROWTH * 0.55f);

    // 法力上限同步成长，升级时补上新增的那部分
    const float prevMaxMana = maxMana;
    maxMana = d.maxMana + d.manaPerLevel * steps;
    mana = std::min(maxMana, mana + std::max(0.0f, maxMana - prevMaxMana));

    // 升级给 1 技能点；只有 AI 自动分配。本机玩家与联机远端玩家都由前端手动点。
    ++skillPoints;
    if (w.playerHero() != this && w.remoteHero() != this) {
        // 优先级：大招（4 级后）> 技能0 > 技能1，尽量把点数花完
        while (skillPoints > 0) {
            int best = -1;
            if (canUpgradeSkill(2)) best = 2;
            else if (canUpgradeSkill(0)) best = 0;
            else if (canUpgradeSkill(1)) best = 1;
            if (best < 0) break;
            upgradeSkill(best);
        }
    }
    levelFlash = 1.0f;
    w.spawnParticles(pos, pal::GOLD, 16, 150.0f, 5.0f, 0.7f);
    // 客机现在是红方(1)，音效要跟着"本机玩家"走，不能写死蓝方
    if (team == w.viewTeam()) w.addSfx(Sfx::LevelUp);
}

void Hero::gainGold(World& w, float amount) {
    gold += amount;
    // 金币不再自动变装备：留给玩家在「装备」面板里自己买（AI 由 World 代买）。
    // 本机玩家每笔击杀收入都在头顶弹一枚 "+N 金"，AI 的进账不弹，避免满屏数字。
    if (this == w.playerHero() && amount >= match_cfg::GOLD_TEXT_MIN) {
        w.addGoldText(pos, amount);
    }
    // 只有大额进账才响金币声，否则补刀会变成一串噪音。
    if (team == w.viewTeam() && amount >= 100.0f) w.addSfx(Sfx::Gold);
}

void Hero::addResonance(World& w, float amount) {
    const float before = resonance;
    resonance = std::min(resonance_cfg::MAX, resonance + amount);
    if (before < resonance_cfg::MAX && resonance >= resonance_cfg::MAX && team == w.viewTeam()) {
        w.addSfx(Sfx::ResOn);
    }
}

void Hero::respawn(World& w) {
    // 复活在泉水中心偏一侧：正好站在水晶/高地塔正下方会被建筑碰撞"顶住"
    const float side = (team == 0) ? -82.0f : 82.0f;
    const Vec2 f = w.fountainPos(team);
    pos = Vec2(f.x + side, f.y);
    hp = maxHp;
    mana = maxMana;
    shield = 0.0f;
    shieldTimer = 0.0f;
    blueBuffTimer = 0.0f;
    redBuffTimer = 0.0f;
    recalcMaxHp();
    recalcBonus();
    for (int i = 0; i < 3; ++i) skillCd[i] = 0.0f;
    deathTimer = -1.0f;
    respawnTimer = 0.0f;
    inBush = false;
    revealTimer = 0.0f;
    hitFlash = 0.0f;
    stunTimer = 0.0f;
    silenceTimer = 0.0f;
    purifyTimer = 0.0f;
    rampageTimer = 0.0f;
    weakenTimer = 0.0f;
    sprintTimer = 0.0f;
    lifesteal = 0.0f;
    face = Vec2(0.0f, team == 0 ? -1.0f : 1.0f);
}

void Hero::teleportHome(World& w) {
    const float side = (team == 0) ? -82.0f : 82.0f;
    const Vec2 from = pos;
    // 回城落点是水晶后方的泉水
    const Vec2 f = w.fountainPos(team);
    pos = Vec2(f.x + side, f.y);

    // 回城不是"瞬移消失"，给一段光柱把起点和终点连起来，
    // 否则玩家会觉得英雄是凭空跳了一下。
    for (int i = 0; i <= 12; ++i) {
        const Vec2 p = Vec2::lerp(from, pos, static_cast<float>(i) / 12.0f);
        w.spawnParticles(p, pal::BLUE.lighten(0.25f), 2, 30.0f, 5.0f, 0.55f + 0.02f * i);
    }
    w.spawnParticles(pos, pal::BLUE, 26, 210.0f, 6.0f, 0.85f);
    hp = std::min(maxHp, hp + maxHp * 0.25f);   // 泉水的第一口回血
    healGlow = 1.0f;
    inBush = false;
    revealTimer = 0.0f;
    w.addSfx(Sfx::Blink);
    w.finishRecall(*this);
}

void Hero::update(World& w, float dt) {
    // ---- 计时器推进 ----
    hitFlash = std::max(0.0f, hitFlash - dt * 3.2f);
    attackAnim = std::max(0.0f, attackAnim - dt * 3.4f);
    for (int i = 0; i < 3; ++i) {
        if (skillCd[i] > 0.0f) skillCd[i] = std::max(0.0f, skillCd[i] - dt);
        castAnim[i] = std::max(0.0f, castAnim[i] - dt * 2.0f);
    }
    if (slowTimer > 0.0f) slowTimer = std::max(0.0f, slowTimer - dt);
    if (revealTimer > 0.0f) revealTimer = std::max(0.0f, revealTimer - dt);
    if (shieldTimer > 0.0f) {
        shieldTimer -= dt;
        if (shieldTimer <= 0.0f) { shieldTimer = 0.0f; shield = 0.0f; }
    }
    if (atkSpeedBuffTimer > 0.0f) atkSpeedBuffTimer = std::max(0.0f, atkSpeedBuffTimer - dt);
    if (huntBuffTimer > 0.0f) huntBuffTimer = std::max(0.0f, huntBuffTimer - dt);
    if (hasteBuffTimer > 0.0f) hasteBuffTimer = std::max(0.0f, hasteBuffTimer - dt);
    if (moveSpeedBuffTimer > 0.0f) moveSpeedBuffTimer = std::max(0.0f, moveSpeedBuffTimer - dt);
    if (stealthTimer > 0.0f) stealthTimer = std::max(0.0f, stealthTimer - dt);
    if (objectiveBuffTimer > 0.0f) objectiveBuffTimer = std::max(0.0f, objectiveBuffTimer - dt);
    if (healGlow > 0.0f) healGlow = std::max(0.0f, healGlow - dt * 2.2f);
    if (levelFlash > 0.0f) levelFlash = std::max(0.0f, levelFlash - dt * 1.6f);
    if (healCd > 0.0f) healCd = std::max(0.0f, healCd - dt);
    if (recallCd > 0.0f) recallCd = std::max(0.0f, recallCd - dt);
    if (zoneTimer > 0.0f) zoneTimer = std::max(0.0f, zoneTimer - dt);

    // ---- 召唤师技能状态 ----
    if (summonCd > 0.0f) summonCd = std::max(0.0f, summonCd - dt);
    if (purifyTimer > 0.0f) purifyTimer = std::max(0.0f, purifyTimer - dt);
    if (rampageTimer > 0.0f) {
        rampageTimer = std::max(0.0f, rampageTimer - dt);
        lifesteal = (rampageTimer > 0.0f) ? 0.22f : 0.0f;
    }
    if (weakenTimer > 0.0f) weakenTimer = std::max(0.0f, weakenTimer - dt);
    if (sprintTimer > 0.0f) sprintTimer = std::max(0.0f, sprintTimer - dt);
    if (stunTimer > 0.0f) stunTimer = std::max(0.0f, stunTimer - dt);
    if (silenceTimer > 0.0f) silenceTimer = std::max(0.0f, silenceTimer - dt);

    // ---- 红蓝 buff 计时 ----
    if (blueBuffTimer > 0.0f) blueBuffTimer = std::max(0.0f, blueBuffTimer - dt);
    if (redBuffTimer > 0.0f) {
        redBuffTimer = std::max(0.0f, redBuffTimer - dt);
        if (redBuffTimer <= 0.0f) {   // 战坦的生命加成、刺客法师的攻法加成都到期
            recalcMaxHp();
            recalcBonus();
        }
    }

    // ---- 法力回复（蓝 buff 期间更快）----
    if (mana < maxMana) {
        const float regen = manaRegen * (blueBuffTimer > 0.0f ? buff_cfg::BLUE_MANA_MUL : 1.0f);
        mana = std::min(maxMana, mana + regen * dt);
    }

    // ---- 死亡：等待复活 ----
    if (hp <= 0.0f) {
        recallChannel = 0.0f;
        if (deathTimer >= 0.0f) {
            deathTimer -= dt;
            if (deathTimer < 0.0f) deathTimer = -1.0f;
        }
        respawnTimer -= dt;
        if (respawnTimer <= 0.0f) respawn(w);
        return;
    }

    if (atkTimer > 0.0f) atkTimer -= dt;

    // ---- 眩晕：动不了也打不了，回城会被打断 ----
    if (stunTimer > 0.0f) {
        recallChannel = 0.0f;
        wantMove = false;
        return;
    }

    // ---- 回城引导 ----
    // 王者荣耀里回城是要"站定吟唱"的，这段时间既不能走也不能打，
    // 于是"什么时候回城"本身成了决策：兵线压过来时回城会被打断。
    if (recallChannel > 0.0f) {
        if (wantMove) {
            recallChannel = 0.0f;            // 一动就断
            w.spawnParticles(pos, teamColor(team), 8, 120.0f, 4.0f, 0.35f);
        } else {
            recallChannel -= dt;
            if (recallChannel <= 0.0f) {
                recallChannel = 0.0f;
                teleportHome(w);
            }
            return;                          // 引导期间跳过普攻与移动
        }
    }

    // 泉水回复统一由 World::updateFountain 处理（水晶后方），
    // 水晶本体不再自带回血，避免"站在水晶边上就能回满"。

    // ---- 草丛潜行 ----
    inBush = w.pointInBush(pos);
    if (inBush && revealTimer <= 0.0f) {
        // 隐身状态：静止或移动都保持，攻击会打破
    }

    // ---- 自动普攻 ----
    // 竖屏只给玩家摇杆 + 三个技能键，普攻交给系统自动索敌：
    // 优先英雄，其次小兵，最后建筑，这是移动端 MOBA 的通用做法。
    if (atkTimer <= 0.0f) {
        // 玩家自己控制的英雄用他选的目标优先级；AI 保持自动
        const int mode = targetMode;
        Unit* t = w.findTargetMode(*this, attackRange, mode);
        if (t != nullptr) {
            atkTimer = 1.0f / effectiveAttackSpeed();
            attackAnim = 1.0f;
            revealTimer = std::max(revealTimer, 0.9f);   // 出手即显形
            face = (t->pos - pos).normalized();

            const float projSpeed = roleDef(role).projectileSpeed;
            const bool  red = hasRedBuff();
            const float trueDmg = red ? redTrueDamage() : 0.0f;
            if (projSpeed > 0.0f) {
                w.fireProjectile(pos, t->pos, projSpeed,
                                 role == Role::Mage ? 7.0f : 6.0f,
                                 attackPower(), team, teamColor(team), false, id,
                                 trueDmg,
                                 red ? buff_cfg::RED_SLOW : 0.0f,
                                 red ? buff_cfg::RED_SLOW_TIME : 0.0f);
            } else {
                w.dealDamage(t, attackPower(), this, false, true);
                if (red) {
                    // 红 buff：额外真实伤害 + 减速，近战直接结算
                    w.dealDamage(t, trueDmg, this, false, false);   // 红 buff 是普攻附带的，按普攻算（能打塔）
                    t->applySlow(buff_cfg::RED_SLOW, buff_cfg::RED_SLOW_TIME);
                }
                w.spawnHitParticles(t->pos, teamColor(team), 2, 70.0f);
            }
        }
    }

    // ---- 移动 ----
    const Vec2 beforeMove = pos;
    Vec2 stepDir = moveDir.normalized();
    if (detourTimer > 0.0f) {
        detourTimer -= dt;
        // 斜着绕：主方向仍朝目标，侧向分量帮它蹭过挡路的墙角 / 建筑
        stepDir = (detourDir + stepDir * 0.45f).normalized();
    }
    if (wantMove && stepDir.lengthSq() > 0.5f) {
        face = stepDir;
        pos += stepDir * effectiveMoveSpeed() * dt;
    }

    // 可穿越墙体：只有走路会被挡住；冲刺 / 瞬移由 World 直接改 pos，不经过这里
    w.resolveWalls(pos, radius);

    // 限制在地图内
    pos.x = clampf(pos.x, radius + 6.0f, world_cfg::WORLD_W - radius - 6.0f);
    pos.y = clampf(pos.y, radius + 6.0f, world_cfg::WORLD_H - radius - 6.0f);

    // ---- 卡死自愈（只给 AI 英雄，玩家的走位完全交给摇杆）----
    // 想走却连续 0.6 秒几乎没位移，多半是被墙角 / 建筑 / 兵堆夹住：
    // 先朝兵线中线一侧拱出半步，再用 0.55 秒的斜向绕行脱困。
    if (wantMove) stuckMoved += distance(beforeMove, pos);
    stuckWindow += dt;
    if (stuckWindow >= 0.6f) {
        const bool aiDriven = (w.playerHero() != this && w.remoteHero() != this);
        if (aiDriven && detourTimer <= 0.0f && wantMove &&
            moveDir.lengthSq() > 0.1f && stuckMoved < 12.0f) {
            const Vec2 fwd = moveDir.normalized();
            Vec2 side = fwd.perp();
            const float cx = w.laneCurveX(lane, pos.y);
            if ((pos.x - cx) * side.x > 0.0f) side = side * -1.0f;  // 往路中间绕
            if (side.lengthSq() < 0.01f) side = Vec2(1.0f, 0.0f);
            detourDir = side;
            detourTimer = 0.55f;
            pos += side * 8.0f;
            w.resolveWalls(pos, radius);   // 这一拱可能顶到墙里，立刻推回路面
        }
        stuckWindow = 0.0f;
        stuckMoved = 0.0f;
    }
}

// -----------------------------------------------------------------------------
//  Minion
// -----------------------------------------------------------------------------
Minion::Minion(int team_, const Vec2& p, float laneOffset_)
    : Unit(UnitKind::Minion, team_, p, unit_cfg::MINION_HP, unit_cfg::MINION_RADIUS),
      laneOffset(laneOffset_) {
    attack = unit_cfg::MINION_ATK;
    attackRange = unit_cfg::MINION_RANGE;
    attackSpeed = unit_cfg::MINION_ATK_SPEED;
    moveSpeed = unit_cfg::MINION_SPEED;
    face = Vec2(0.0f, team_ == 0 ? -1.0f : 1.0f);
}

void Minion::update(World& w, float dt) {
    if (deathTimer >= 0.0f) {
        deathTimer -= dt;
        if (deathTimer < 0.0f) deathTimer = -1.0f;
        return;
    }
    if (hp <= 0.0f) return;

    // 眩晕：站着不动，也不出手
    if (stunTimer > 0.0f) {
        stunTimer = std::max(0.0f, stunTimer - dt);
        return;
    }

    hitFlash = std::max(0.0f, hitFlash - dt * 3.2f);
    attackAnim = std::max(0.0f, attackAnim - dt * 4.0f);
    if (slowTimer > 0.0f) slowTimer = std::max(0.0f, slowTimer - dt);
    if (atkTimer > 0.0f) atkTimer -= dt;

    // ---- 中立野怪：守在自己的营地，受到攻击才会反击 ----
    if (stationary) {
        if (aggroTimer > 0.0f) aggroTimer -= dt;
        // 河道蟹这种 attack=0 的怪只挨打不还手
        if (aggroTimer > 0.0f && attack > 0.0f) {
            Unit* foe = w.findTarget(*this, attackRange, false, true);
            if (foe != nullptr) {
                face = (foe->pos - pos).normalized();
                if (atkTimer <= 0.0f) {
                    atkTimer = 1.0f / attackSpeed;
                    attackAnim = 1.0f;
                    w.dealDamage(foe, attack, this, false, true);
                    w.spawnHitParticles(foe->pos, pal::NATURE, 4, 90.0f);
                }
            }
        }
        return;
    }

    // ---- 冒险模式的怪：主动追着英雄打 ----
    if (hunter) {
        Unit* t = w.findTarget(*this, attackRange + 260.0f, true, true);
        if (t != nullptr) {
            const float d = distance(pos, t->pos);
            const float reach = attackRange + t->radius;
            face = (t->pos - pos).normalized();
            if (d <= reach) {
                if (atkTimer <= 0.0f) {
                    atkTimer = 1.0f / attackSpeed;
                    attackAnim = 1.0f;
                    w.dealDamage(t, attack, this, false, true);
                    w.spawnHitParticles(t->pos, teamColor(team), 3, 92.0f);
                }
            } else {
                pos += face * moveSpeed * slowMul() * dt;
            }
        } else {
            // 追不到人：玩家还活着就直接朝玩家压过去，别绕去拆家。
            // 闯关模式的乐趣是"打怪"，不是"守家"；只有玩家阵亡时怪才推水晶。
            Hero* ph = w.playerHero();
            if (ph != nullptr && ph->isAlive()) {
                Vec2 d = ph->pos - pos;
                if (d.lengthSq() > 1.0f) {
                    face = d.normalized();
                    pos += face * moveSpeed * slowMul() * dt;
                }
            } else {
                pos.y += moveSpeed * 0.55f * dt;
            }
        }
        return;
    }

    // 只索敌、不打建筑时优先小兵
    Unit* t = w.findTarget(*this, attackRange + 120.0f, false, true);

    if (t != nullptr) {
        const float d = distance(pos, t->pos);
        const float reach = attackRange + t->radius;
        if (d <= reach) {
            face = (t->pos - pos).normalized();
            if (atkTimer <= 0.0f) {
                atkTimer = 1.0f / attackSpeed;
                attackAnim = 1.0f;
                w.dealDamage(t, attack, this, false, true);
                w.spawnHitParticles(t->pos, teamColor(team), 2, 80.0f);
            }
            return;
        }
        if (d < reach + 150.0f) {
            const Vec2 dir = (t->pos - pos).normalized();
            face = dir;
            pos += dir * currentSpeed() * dt;
            return;
        }
    }

    // 沿兵线推进（按所属路）。取“前方一段”的路点而不是终点，
    // 这样边路拐弯时小兵会顺着弯道走，而不是一头扎向对面基地的直线。
    const Vec2 goal = w.laneWaypoint(team, lane, pos, laneOffset, 340.0f);
    Vec2 dir = (goal - pos).normalized();
    // 前方有己方英雄 / 友军挡路时先侧向让开，绕过去再回到路线：
    // 以前只靠"互相挤开"的径向回推，一个站着不动的英雄就能把整波兵堵死。
    const Vec2 avoid = w.minionAvoid(*this, dir, 58.0f);
    if (avoid.lengthSq() > 0.0001f) dir = (dir + avoid * 1.05f).normalized();
    if (dir.lengthSq() > 0.01f) face = dir;
    pos += dir * currentSpeed() * dt;

    // 墙体只放在野区，兵线不会穿墙；这里兜一层，防止被推到墙里卡住
    w.resolveWalls(pos, radius);
    pos.x = clampf(pos.x, radius + 4.0f, world_cfg::WORLD_W - radius - 4.0f);
    pos.y = clampf(pos.y, radius + 4.0f, world_cfg::WORLD_H - radius - 4.0f);
}

// -----------------------------------------------------------------------------
//  Structure
// -----------------------------------------------------------------------------
Structure::Structure(UnitKind k, int team_, const Vec2& p, float hp_, float radius_)
    : Unit(k, team_, p, hp_, radius_) {
    moveSpeed = 0.0f;
    attackRange = unit_cfg::TOWER_RANGE;
    attackSpeed = unit_cfg::TOWER_ATK_SPEED;
    attack = unit_cfg::TOWER_ATK;
}

void Structure::update(World& w, float dt) {
    if (hp <= 0.0f) {
        if (deathTimer >= 0.0f) {
            deathTimer -= dt;
            if (deathTimer < 0.0f) deathTimer = -1.0f;
        }
        return;
    }
    hitFlash = std::max(0.0f, hitFlash - dt * 3.2f);
    if (shotGlow > 0.0f) shotGlow = std::max(0.0f, shotGlow - dt * 2.6f);
    if (atkTimer > 0.0f) atkTimer -= dt;
    if (silenceTimer > 0.0f) silenceTimer = std::max(0.0f, silenceTimer - dt);
    if (invulnTimer > 0.0f) invulnTimer = std::max(0.0f, invulnTimer - dt);

    // 塔和水晶都会还手；水晶的伤害与射程更低（见 createTeams 里的设置）
    if (kind != UnitKind::Tower && kind != UnitKind::Base) return;

    // 干扰：被沉默的塔这段时间不能开火
    if (silenceTimer > 0.0f) return;

    Unit* t = w.findTarget(*this, attackRange, false, true);
    if (t == nullptr) return;

    aimDir = (t->pos - pos).normalized();
    if (atkTimer <= 0.0f) {
        atkTimer = 1.0f / attackSpeed;
        shotGlow = 1.0f;
        w.spawnParticles(pos + aimDir * (radius * 0.8f), teamColor(team), 5, 140.0f, 5.0f, 0.45f);
        w.addSfx(Sfx::TowerShot);
        w.dealDamage(t, attack, this, false, true);
    }
}

} // namespace vr
