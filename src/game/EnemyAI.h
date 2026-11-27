// =============================================================================
//  EnemyAI.h  ——  敌方英雄的"大脑"
//
//  设计：AI 不直接改单位状态，只写 Hero 的意图（moveDir / 是否移动）并调用
//        World::castSkill，与玩家输入走同一条执行路径，因此 AI 不会"作弊"。
//
//  行为是一个有限状态机：
//     Retreat  残血回城
//     Engage   与玩家对拼（含走位、技能连招）
//     Farm     清兵发育 / 推进
// =============================================================================
#pragma once
#include "../core/Config.h"
#include "Entity.h"

namespace vr {

class World;

class EnemyAI {
public:
    enum class State { Farm = 0, Engage = 1, Retreat = 2 };

    void reset();

    // 每帧决策：self 为敌方英雄，foe 为玩家英雄（可能为空）
    void think(World& w, Hero& self, Hero* foe, float dt);

    State state() const { return state_; }

private:
    // 估算"我能否打赢"：综合血量差、等级差、距离
    bool  shouldEngage(const Hero& self, const Hero& foe) const;
    Vec2  safeSpot(const World& w, const Hero& self) const;
    // 弹道预判：按目标速度与弹速迭代求解命中点，让 AI 的远程技能"会瞄"
    Vec2  predictAim(const Vec2& from, const Vec2& target, const Vec2& targetVel,
                     float projSpeed) const;

    State   state_       = State::Farm;
    float   thinkTimer_  = 0.0f;   // 决策节流，避免每帧抖动
    float   engageTimer_ = 0.0f;   // 进入对拼后的最短持续时间
    float   skillGap_    = 0.0f;   // 技能之间的间隔，防止一口气全丢
    float   strafe_      = 0.0f;   // 走位方向偏好 -1 / +1
    float   strafeTimer_ = 0.0f;
    float   stuckTimer_  = 0.0f;
    float   patrolPhase_ = 0.0f;   // 守线时的小幅巡航相位（避免杵在原地像卡死）
};

} // namespace vr
