// =============================================================================
//  EnemyAI.cpp  ——  敌方英雄行为
// =============================================================================
#include "EnemyAI.h"
#include "World.h"
#include "../core/Random.h"
#include <algorithm>
#include <cmath>

namespace vr {

void EnemyAI::reset() {
    state_       = State::Farm;
    thinkTimer_  = 0.0f;
    engageTimer_ = 0.0f;
    skillGap_    = 0.8f;
    strafe_      = 1.0f;
    strafeTimer_ = 0.0f;
    stuckTimer_  = 0.0f;
}

bool EnemyAI::shouldEngage(const Hero& self, const Hero& foe) const {
    // 血线优势、等级优势、或对手残血 —— 才主动开打
    const float myHp   = self.hpPct();
    const float foeHp  = foe.hpPct();
    const float dist   = distance(self.pos, foe.pos);

    if (foeHp < 0.30f && myHp > 0.35f && dist < 520.0f) return true;
    if (myHp - foeHp > 0.22f && dist < 430.0f) return true;
    if (self.level - foe.level >= 2 && myHp > 0.5f && dist < 420.0f) return true;
    // 近战贴脸时不要怂
    if (self.role == Role::Blade && dist < 190.0f && myHp > 0.5f) return true;
    return false;
}

Vec2 EnemyAI::predictAim(const Vec2& from, const Vec2& target, const Vec2& targetVel,
                         float projSpeed) const {
    Vec2 d = target - from;
    if (projSpeed <= 1.0f || d.lengthSq() < 1.0f) return d.normalized();

    // 两次迭代足够收敛：飞行时间依赖命中点，命中点又依赖飞行时间
    float t = d.length() / projSpeed;
    for (int i = 0; i < 2; ++i) {
        const Vec2 p = target + targetVel * t;
        t = (p - from).length() / projSpeed;
    }
    return ((target + targetVel * t) - from).normalized();
}

Vec2 EnemyAI::safeSpot(const World& w, const Hero& self) const {
    // 残血必须回到**真正的泉水**（会回血的那个点）。
    // 以前取的是"自己这条路线上、基地前 40 单位"的位置：边路英雄会在
    // 离泉水 700 多单位的地方停下，既回不了血又不出门，原地卡死几十秒，
    // 顺便把整条兵线堵在后面。
    return w.fountainPos(self.team);
}

void EnemyAI::think(World& w, Hero& self, Hero* foe, float dt) {
    if (!self.isAlive()) return;

    thinkTimer_  -= dt;
    skillGap_    -= dt;
    engageTimer_ -= dt;
    strafeTimer_ -= dt;
    patrolPhase_ += dt;
    if (strafeTimer_ <= 0.0f) {
        strafeTimer_ = globalRng().range(0.8f, 1.8f);
        strafe_ = globalRng().chance(0.5f) ? -1.0f : 1.0f;
    }

    const Vec2 ownBase = safeSpot(w, self);
    Hero* aliveFoe = (foe != nullptr && foe->isAlive() && !foe->isStealthed()) ? foe : nullptr;
    const float foeDist = (aliveFoe != nullptr) ? distance(self.pos, aliveFoe->pos) : 99999.0f;

    // 目标速度估计，供技能预判使用
    Vec2 foeVel(0.0f, 0.0f);
    if (aliveFoe != nullptr && aliveFoe->wantMove) {
        foeVel = aliveFoe->moveDir.normalized() * aliveFoe->effectiveMoveSpeed();
    }

    // ---------------- 召唤师技能 ----------------
    // AI 也会用，只是判断简单：残血交保命、贴脸交控制/爆发、打野交惩戒。
    if (self.summonCd <= 0.0f && self.summonId > 0) {
        const SummonKind sk = static_cast<SummonKind>(self.summonId);
        const Vec2 toFoe = (aliveFoe != nullptr) ? (aliveFoe->pos - self.pos).normalized()
                                                 : Vec2(0.0f, self.team == 0 ? -1.0f : 1.0f);
        bool use = false;
        Vec2 aim = toFoe;

        if (self.hpPct() < 0.42f) {
            if (sk == SummonKind::Heal || sk == SummonKind::Sprint || sk == SummonKind::Purify) {
                use = true;
            } else if (sk == SummonKind::Flash) {
                aim = (ownBase - self.pos).normalized();
                use = true;
            }
        }
        if (!use && aliveFoe != nullptr && foeDist < 300.0f) {
            if (sk == SummonKind::Stun || sk == SummonKind::Rampage ||
                sk == SummonKind::Execute || sk == SummonKind::Weaken) {
                use = true;
            }
        }
        if (!use && sk == SummonKind::Smite) {
            Unit* mon = w.findNearestEnemy(self.pos, 2, 320.0f, false);
            if (mon != nullptr) {
                aim = (mon->pos - self.pos).normalized();
                use = true;
            }
        }
        if (use) w.castSummoner(self, aim);
    }

    // ---------------- 状态机 ----------------
    if (self.hpPct() < 0.30f) {
        state_ = State::Retreat;
    } else if (state_ == State::Retreat) {
        if (self.hpPct() > 0.68f) state_ = State::Farm;
    } else if (aliveFoe != nullptr && shouldEngage(self, *aliveFoe)) {
        state_ = State::Engage;
        engageTimer_ = 1.1f;
    } else if (state_ == State::Engage && engageTimer_ > 0.0f) {
        // 保持追击节奏，避免一帧一帧地来回切换
    } else {
        state_ = State::Farm;
    }

    self.wantMove = false;
    self.moveDir = Vec2(0.0f, 0.0f);

    // 按"有没有弹道"判断远程，别再用"不是剑影就算远程"——
    // 那样铁卫 / 夜刃 / 岩盾这些近战会被当成远程站桩。
    const bool ranged = (roleDef(self.role).projectileSpeed > 0.01f);
    const float prefDist = ranged ? self.attackRange * 0.82f : self.attackRange * 0.62f;

    // ---------------- 残血撤退 ----------------
    if (state_ == State::Retreat) {
        const Vec2 d = ownBase - self.pos;
        if (d.length() > 110.0f) {
            self.wantMove = true;
            self.moveDir = d.normalized();
        }
        // 被贴脸时交保命技能
        if (aliveFoe != nullptr && foeDist < 260.0f && skillGap_ <= 0.0f) {
            if (w.castSkill(self, 1, (ownBase - self.pos).normalized())) skillGap_ = 0.9f;
        }
        return;
    }

    // ---------------- 对拼 ----------------
    if (state_ == State::Engage && aliveFoe != nullptr) {
        Vec2 toFoe = aliveFoe->pos - self.pos;
        const Vec2 dir = toFoe.normalized();

        if (foeDist > prefDist * 1.15f) {
            self.wantMove = true;
            self.moveDir = dir;
        } else if (foeDist < prefDist * 0.62f && ranged) {
            self.wantMove = true;                       // 远程风筝：拉开距离
            self.moveDir = dir * -1.0f + dir.perp() * strafe_ * 0.45f;
        } else {
            // 平 A 距离内左右走位，避免站桩
            self.moveDir = dir.perp() * strafe_;
            self.wantMove = true;
        }

        // 技能连招：奥义优先，其次普通技，最后战术技
        if (skillGap_ <= 0.0f) {
            const SkillDef& ult = skillDef(self.role, 2);
            const SkillDef& s0  = skillDef(self.role, 0);
            if (self.level >= ult.unlockLevel && self.skillCd[2] <= 0.0f &&
                foeDist < ult.range + 120.0f) {
                if (w.castSkill(self, 2, predictAim(self.pos, aliveFoe->pos, foeVel, 900.0f))) {
                    skillGap_ = 0.75f;
                    return;
                }
            }
            if (self.skillCd[0] <= 0.0f && foeDist < s0.range + 90.0f) {
                if (w.castSkill(self, 0, predictAim(self.pos, aliveFoe->pos, foeVel, s0.speed))) {
                    skillGap_ = 0.65f;
                    return;
                }
            }
            if (self.skillCd[1] <= 0.0f && self.hpPct() > 0.45f) {
                if (w.castSkill(self, 1, dir)) { skillGap_ = 0.8f; return; }
            }
        }
        return;
    }

    // ---------------- 清兵 / 推进 ----------------
    // 优先打小兵：能补刀、也能让兵线推进
    Unit* victim = w.findNearestEnemy(self.pos, 1 - self.team, 520.0f, false);
    if (victim != nullptr && victim->kind == UnitKind::Minion) {
        const Vec2 d = victim->pos - self.pos;
        const float dist = d.length();
        if (dist > self.attackRange * 0.85f) {
            self.wantMove = true;
            self.moveDir = d.normalized();
        } else if (dist < self.attackRange * 0.45f && ranged) {
            self.wantMove = true;
            self.moveDir = d.normalized() * -1.0f;
        }

        // 顺手消耗对手
        if (aliveFoe != nullptr && skillGap_ <= 0.0f && foeDist < 380.0f && self.hpPct() > 0.55f) {
            const SkillDef& s0 = skillDef(self.role, 0);
            if (self.skillCd[0] <= 0.0f) {
                if (w.castSkill(self, 0, predictAim(self.pos, aliveFoe->pos, foeVel, s0.speed))) {
                    skillGap_ = 0.9f;
                    return;
                }
            }
        }
        return;
    }

    // 线上暂时没兵：去最近的野怪营地刷钱刷经验。
    // 必须按**野怪本体**的位置走，不能按营地中心：以前站在营地中心
    // 但野怪在射程外，英雄就会一直站着不动（既不打也不走），活活卡死。
    if (self.hpPct() > 0.55f && self.level >= 2) {
        Unit* mon = w.findNearestEnemy(self.pos, 2, 700.0f, false);
        if (mon != nullptr) {
            const float d = distance(self.pos, mon->pos);
            if (d > self.attackRange * 0.80f) {
                self.wantMove = true;
                self.moveDir = (mon->pos - self.pos).normalized();
            }
            return;   // 站进射程后交给自动普攻
        }
    }

    // 没有小兵可打：向前推进，但别单枪匹马走进敌方塔的射程
    // 只关心自己这条路的塔：别的路的塔还活着，也不该拦着我推这路
    Structure* eTower = w.towerOfLane(1 - self.team, self.lane);
    const float pushY = self.team == 1 ? world_cfg::BLUE_TOWER_Y + 150.0f
                                       : world_cfg::RED_TOWER_Y - 150.0f;
    const Vec2 pushTarget(w.laneCurveX(self.lane, pushY), pushY);
    Vec2 d = pushTarget - self.pos;

    if (eTower != nullptr && eTower->isAlive()) {
        const float towerDist = distance(self.pos, eTower->pos);
        const float danger = unit_cfg::TOWER_RANGE + 30.0f;
        if (towerDist < danger && self.hpPct() < 0.75f) {
            // 退出塔的攻击范围
            self.wantMove = true;
            self.moveDir = (self.pos - eTower->pos).normalized();
            return;
        }
    }

    if (d.length() > 40.0f) {
        self.wantMove = true;
        self.moveDir = d.normalized();
        return;
    }

    // 已经站在推进线上、附近又没有敌人：去附近的野区找事做（别杵在原地），
    // 连野怪都没有就沿兵线小幅巡航，看起来是在守线而不是卡死。
    Unit* mon = w.findNearestEnemy(self.pos, 2, 1500.0f, false);
    if (mon != nullptr) {
        self.wantMove = true;
        self.moveDir = (mon->pos - self.pos).normalized();
        return;
    }
    const float baseX = w.laneCurveX(self.lane, pushY);
    const Vec2 patrol(baseX + std::sin(patrolPhase_ * 0.55f) * 95.0f,
                      pushY + std::cos(patrolPhase_ * 0.42f) * 70.0f);
    const Vec2 pd = patrol - self.pos;
    if (pd.length() > 26.0f) {
        self.wantMove = true;
        self.moveDir = pd.normalized();
    }
}

} // namespace vr
