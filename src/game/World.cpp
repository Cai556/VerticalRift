// =============================================================================
//  World.cpp  ——  对局主循环与规则实现
// =============================================================================
#include "World.h"
#include "../core/Random.h"
#include <algorithm>
#include <cmath>

namespace vr {

namespace {
// 把点限制在地图可走区域内
Vec2 clampToWorld(const Vec2& p, float radius) {
    return Vec2(clampf(p.x, radius + 6.0f, world_cfg::WORLD_W - radius - 6.0f),
                clampf(p.y, radius + 6.0f, world_cfg::WORLD_H - radius - 6.0f));
}

// AI 的召唤师技能：只从"AI 能自己判断时机"的八个里循环取，
// 避免随机到干扰这种需要配合建筑的目标型技能，白占一个键位。
int aiSummonId(int i) {
    static const int kIds[8] = {
        static_cast<int>(SummonKind::Flash),
        static_cast<int>(SummonKind::Sprint),
        static_cast<int>(SummonKind::Smite),
        static_cast<int>(SummonKind::Rampage),
        static_cast<int>(SummonKind::Stun),
        static_cast<int>(SummonKind::Execute),
        static_cast<int>(SummonKind::Heal),
        static_cast<int>(SummonKind::Purify),
    };
    return kIds[((i % 8) + 8) % 8];
}
} // namespace

World::World() = default;

// -----------------------------------------------------------------------------
//  开局
// -----------------------------------------------------------------------------
void World::start(Role playerRole, GameMode mode) {
    units_.clear();
    projectiles_.clear();
    zones_.clear();
    particles_.clear();
    texts_.clear();
    sfx_.clear();
    allies_.clear();
    enemies_.clear();
    aiPool_.clear();
    nextId_ = 1;

    // 重开一局必须丢掉上一局的联机镜像，否则 netIds_ 与新的 units_ 会错位
    netMirrorReady_ = false;
    netIds_.clear();
    netSelfId_ = -1;
    netGapPeak_ = 0.05f;
    remoteHero_ = nullptr;

    // 单机开局要彻底退出联机身份：否则打完一局联机再开单机，
    // 客机会继续用镜像视角、主机也不让 AI 出装（netRole_ 卡在上一局）。
    if (!netStartPending_) {
        netRole_ = NetRole::Off;
        netTeam_ = 0;
    }

    // 关键：units_ 被清空后，这些裸指针全部悬空。
    // 冒险模式不创建敌方建筑，如果不置空，redTower_ 会指向已释放的内存，
    // 表现为画面上多出一座"幽灵塔"、甚至直接崩溃。
    player_ = nullptr;
    enemy_  = nullptr;
    blueTower_ = blueBase_ = redTower_ = redBase_ = nullptr;
    blueTowers_.clear(); redTowers_.clear(); blueBases_.clear(); redBases_.clear();
    blueHighs_.clear(); redHighs_.clear();

    // 职业号可能来自网络 hello，模式号也可能被外部传错：Hero::role 会原样
    // 写进快照，客机前端 HEROES[er] 越界会直接抛 TypeError。统一夹到合法范围。
    const int pri = static_cast<int>(playerRole);
    if (pri < 0 || pri >= ROLE_COUNT) playerRole = static_cast<Role>(0);
    const int mi = static_cast<int>(mode);
    if (mi < 0 || mi > 3) mode = GameMode::Duel;

    playerRole_ = playerRole;
    mode_ = mode;
    switch (mode) {
        case GameMode::Team3v3:   teamSize_ = 3; break;
        case GameMode::Team5v5:   teamSize_ = 5; break;
        default:                  teamSize_ = 1; break;   // 单挑 / 冒险都是 1 人
    }

    // 多路：1v1/冒险=1 路，3v3=2 路，5v5=3 路
    laneCount_ = 1;
    if (mode == GameMode::Team3v3) laneCount_ = 2;
    else if (mode == GameMode::Team5v5) laneCount_ = 3;
    // 这里是“基地处”的中心 x；边路往中间走会向外拐（见 laneCurveX）。
    // 单路固定中路(620)，完全没有弯道，1v1 / 冒险的手感和旧版一致。
    if (laneCount_ == 1) {
        laneCenterX_[0] = world_cfg::LANE_CENTER_X;
        laneAmp_ = 0.0f;
    } else if (laneCount_ == 2) {
        laneCenterX_[0] = lane_cfg::CENTER_X[0];   // 上路（基地处）
        laneCenterX_[1] = lane_cfg::CENTER_X[2];   // 下路（基地处）
        laneAmp_ = lane_cfg::BEND_AMP;
    } else {
        laneCenterX_[0] = lane_cfg::CENTER_X[0];   // 上路（基地处）
        laneCenterX_[1] = lane_cfg::CENTER_X[1];   // 中路：直线
        laneCenterX_[2] = lane_cfg::CENTER_X[2];   // 下路（基地处）
        laneAmp_ = lane_cfg::BEND_AMP;
    }

    // 冒险模式：12 关闯关，第 4 / 8 / 12 关是首领关
    advWave_      = 0;
    advWaveTotal_ = 12;
    advState_     = 0;
    advTimer_     = 0.0f;
    advBossHp_    = 0.0f;
    advBossMax_   = 0.0f;
    advCleared_   = 0;

    // 顶部播报：新开一局清空，否则会带出上一局最后一条击杀
    feed_ = KillFeed();
    feedSeq_ = 0;
    // 上一局残留的延迟生成单位 / 客机首领倒计时也一起清，
    // 否则打完联机再开单机会冒出上一局的主宰先锋。
    pendingSpawns_.clear();
    netTyrantCd_ = 0.0f;
    netOverlordCd_ = 0.0f;

    createTeams();

    // 技能点：本机玩家 + 联机远端玩家都留着手动分配，只有 AI 自动加满。
    // 远端玩家英雄不能当成 AI，否则他开局那一点会被自动花掉，客机点「+」永远失败。
    for (const auto& up : units_) {
        if (up->kind != UnitKind::Hero) continue;
        Hero* h = static_cast<Hero*>(up.get());
        if (h == player_ || h == remoteHero_) continue;
        while (h->skillPoints > 0) {
            int best = -1;
            if (h->canUpgradeSkill(0)) best = 0;
            else if (h->canUpgradeSkill(1)) best = 1;
            if (best < 0) break;
            h->upgradeSkill(best);
        }
    }

    gameTime_   = 0.0f;
    intro_      = 3.0f;
    waveTimer_  = match_cfg::FIRST_WAVE_TIME;
    waveIndex_  = 0;
    state_      = 0;
    stateTimer_ = 0.0f;
    endFlash_   = 0.0f;
    shake_      = 0.0f;
    aimSkill_   = -1;
    recallDone_ = 0;
    // 重开一局要把上一局的"临时状态"一起清掉，否则会残留：
    // 阵亡观战的自由镜头、AI 出装节流、客机的快照间隔统计。
    camFree_      = false;
    aiShopTimer_  = 0.0f;
    netSinceSnap_ = 0.05f;
    netSnapGap_   = 0.05f;
    netCameraSnapped_ = false;

    // 可穿越墙体：只在地图足够宽的多路地图上启用（5v5 三路）
    for (int i = 0; i < map_cfg::WALL_COUNT; ++i) {
        wallActive_[i] = (laneCount_ >= map_cfg::kWalls[i].minLanes);
    }

    for (int i = 0; i < map_cfg::CAMP_COUNT; ++i) {
        campRespawn_[i] = 0.0f;
        // 多路地图的野区落在两路之间，单路模式下那个位置就是兵线本身，
        // 反过来单路专属营地在外路地图会压到路面上，所以两头都要限制。
        campActive_[i] = (map_cfg::kCamps[i].minLanes <= laneCount_ &&
                          laneCount_ <= map_cfg::kCamps[i].maxLanes);
        if (campActive_[i]) spawnCamp(i);
    }

    // 召唤师技能：开局前选的那个落到玩家身上
    if (player_ != nullptr) {
        int sid = summonChoice_;
        if (sid <= 0 || sid >= static_cast<int>(SummonKind::Count)) {
            sid = static_cast<int>(SUMMON_DEFAULT);
        }
        player_->summonId = sid;
        player_->summonCd = 0.0f;
        player_->summonCdMax = summonDef(static_cast<SummonKind>(sid)).cooldown;
        // 冒险模式是 PVE 闯关：给一笔启动资金，第一波之前就能买两件小件。
        // 否则裸装单刷 5 波又慢又难（实测清到第 4 波要 4 分钟）。
        if (mode_ == GameMode::Adventure) player_->gold = 900.0f;
    }
    blueTowersDown_ = 0;
    redTowersDown_ = 0;

    camX_ = clampf(player_->pos.x - viewW_ * 0.5f, 0.0f,
                   std::max(0.0f, world_cfg::WORLD_W - viewW_));
    camY_ = clampf(player_->pos.y - viewCameraOffsetY(), cameraMinY(),
                   cameraMaxY());

    buildDraw();
    buildUi();
    writeHud();
}

void World::setViewport(float w, float h) {
    viewW_ = clampf(w, 360.0f, world_cfg::WORLD_W);
    viewH_ = clampf(h, 640.0f, world_cfg::WORLD_H);
    camY_ = clampf(camY_, cameraMinY(),
                   cameraMaxY());
}

void World::setMinimapTop(float viewY) {
    // 允许的范围要盖住"窄屏把队友栏让小地图"的场景：320×568 时
    // CSS 130px 换算成 view 坐标约 348，旧的固定 258 会让上沿被队友头像压住。
    minimapTop_ = clampf(viewY, 120.0f, 900.0f);
}

void World::createTeams() {
    auto add = [this](std::unique_ptr<Unit> u) -> Unit* {
        u->id = nextId_++;
        Unit* raw = u.get();
        units_.push_back(std::move(u));
        return raw;
    };

    // 建筑血量随队伍规模放大：5 个人一起推，塔不能还是 1v1 的血量
    const float scale = 1.0f + 0.30f * static_cast<float>(teamSize_ - 1);

    // 多路建筑：每条路一座外塔 + 一座高地塔；真正的水晶只有一个，在基地原点。
    // 以前每路一座水晶，屏幕上出现"三个水晶"，用户要求改成高地塔 + 单水晶。
    for (int l = 0; l < laneCount_; ++l) {
        const float towerCx = laneCurveX(l, world_cfg::BLUE_TOWER_Y);
        Structure* bt = static_cast<Structure*>(add(std::make_unique<Structure>(
            UnitKind::Tower, 0, Vec2(towerCx, world_cfg::BLUE_TOWER_Y),
            unit_cfg::TOWER_HP * scale, world_cfg::TOWER_RADIUS)));
        blueTowers_.push_back(bt);

        // 高地塔：比外塔更硬、打得也更疼，站在原水晶位置偏前一点
        const float blueHighY = world_cfg::BLUE_BASE_Y - match_cfg::HIGH_TOWER_OFFSET;
        Structure* bh = static_cast<Structure*>(add(std::make_unique<Structure>(
            UnitKind::Tower, 0, Vec2(laneCurveX(l, blueHighY), blueHighY),
            unit_cfg::TOWER_HP * 1.45f * scale, world_cfg::TOWER_RADIUS * 1.18f)));
        bh->attack      = unit_cfg::TOWER_ATK * 1.18f;
        bh->attackRange = unit_cfg::TOWER_RANGE + 24.0f;
        bh->attackSpeed = unit_cfg::TOWER_ATK_SPEED;
        bh->highTower   = true;
        blueHighs_.push_back(bh);

        // 冒险模式没有敌方建筑，胜利条件是清完所有波次
        if (mode_ != GameMode::Adventure) {
            const float redTowerCx = laneCurveX(l, world_cfg::RED_TOWER_Y);
            Structure* rt = static_cast<Structure*>(add(std::make_unique<Structure>(
                UnitKind::Tower, 1, Vec2(redTowerCx, world_cfg::RED_TOWER_Y),
                unit_cfg::TOWER_HP * scale, world_cfg::TOWER_RADIUS)));
            redTowers_.push_back(rt);

            const float redHighY = world_cfg::RED_BASE_Y + match_cfg::HIGH_TOWER_OFFSET;
            Structure* rh = static_cast<Structure*>(add(std::make_unique<Structure>(
                UnitKind::Tower, 1, Vec2(laneCurveX(l, redHighY), redHighY),
                unit_cfg::TOWER_HP * 1.45f * scale, world_cfg::TOWER_RADIUS * 1.18f)));
            rh->attack      = unit_cfg::TOWER_ATK * 1.18f;
            rh->attackRange = unit_cfg::TOWER_RANGE + 24.0f;
            rh->attackSpeed = unit_cfg::TOWER_ATK_SPEED;
            rh->highTower   = true;
            redHighs_.push_back(rh);
        }
    }

    // 单水晶：两队各一个，血量比旧版厚一点（现在只有一座，不能被三路分摊）
    {
        Structure* bb = static_cast<Structure*>(add(std::make_unique<Structure>(
            UnitKind::Base, 0, Vec2(world_cfg::LANE_CENTER_X, world_cfg::BLUE_BASE_Y),
            unit_cfg::BASE_HP * 1.6f * scale, world_cfg::BASE_RADIUS * 1.35f)));
        bb->attack      = unit_cfg::BASE_ATK;
        bb->attackRange = unit_cfg::BASE_RANGE;
        bb->attackSpeed = unit_cfg::BASE_ATK_SPEED;
        blueBases_.push_back(bb);
        if (mode_ != GameMode::Adventure) {
            Structure* rb = static_cast<Structure*>(add(std::make_unique<Structure>(
                UnitKind::Base, 1, Vec2(world_cfg::LANE_CENTER_X, world_cfg::RED_BASE_Y),
                unit_cfg::BASE_HP * 1.6f * scale, world_cfg::BASE_RADIUS * 1.35f)));
            rb->attack      = unit_cfg::BASE_ATK;
            rb->attackRange = unit_cfg::BASE_RANGE;
            rb->attackSpeed = unit_cfg::BASE_ATK_SPEED;
            redBases_.push_back(rb);
        }
    }

    // 每座塔的"后侧"（朝己方基地那一侧）放一个血包
    healPacks_.clear();
    for (int l = 0; l < laneCount_; ++l) {
        const float blueY = world_cfg::BLUE_TOWER_Y + world_cfg::HEAL_PACK_BACK;
        HealPack bp;
        bp.pos  = Vec2(laneCurveX(l, blueY), blueY);
        bp.team = 0;
        bp.lane = l;
        healPacks_.push_back(bp);

        if (mode_ != GameMode::Adventure) {
            const float redY = world_cfg::RED_TOWER_Y - world_cfg::HEAL_PACK_BACK;
            HealPack rp;
            rp.pos  = Vec2(laneCurveX(l, redY), redY);
            rp.team = 1;
            rp.lane = l;
            healPacks_.push_back(rp);
        }
    }

    // 单指针别名指向第一路（lane 0），兼容 HUD/胜负/联机的旧引用
    if (!blueTowers_.empty())  blueTower_ = blueTowers_[0];
    if (!redTowers_.empty())   redTower_  = redTowers_[0];
    if (!blueBases_.empty())   blueBase_  = blueBases_[0];
    if (!redBases_.empty())    redBase_   = redBases_[0];

    createHeroesForMode();
}

// -----------------------------------------------------------------------------
//  按模式创建英雄阵容
//  队伍构成用一张固定的职业顺序表推导，保证每队都有前排 + 输出，
//  而不是随机到五个法师。
// -----------------------------------------------------------------------------
void World::createHeroesForMode() {
    auto add = [this](std::unique_ptr<Unit> u) -> Unit* {
        u->id = nextId_++;
        Unit* raw = u.get();
        units_.push_back(std::move(u));
        return raw;
    };

    // 队友 / 人机的职业顺序表：必须覆盖全部角色，否则新增角色会退化成 0 号（剑影）
    // 30 名英雄按"每 6 人一组、组内覆盖六个职业"排：任何 5 连取都能凑出
    // 前排 + 输出 + 辅助，不会随机到五个法师，也不会五个人抢同一条路。
    static const Role order[ROLE_COUNT] = {
        Role::Blade,   Role::Guard,  Role::Assassin, Role::Mage,  Role::Archer, Role::Druid,
        Role::Bone,    Role::Rock,   Role::Wasp,     Role::Storm, Role::Cannon, Role::Song,
        Role::Blaze,   Role::Aegis,  Role::Raven,    Role::Frost, Role::Wind,   Role::Spring,
        Role::Rend,    Role::Mire,   Role::Wraith,   Role::Star,  Role::Hawk,   Role::Moon,
        Role::Fang,    Role::Colossus, Role::Fox,    Role::Candle, Role::Musket, Role::Vine,
        Role::Pojun,   Role::Boulder, Role::Shade,   Role::Firefly, Role::Bowstring, Role::Windchime,
        Role::Wolf,    Role::Xuanwu, Role::Crescent, Role::Dream, Role::Moonchase, Role::Lingxi,
        Role::Spear,   Role::Ironwall, Role::Owl,    Role::Thunder, Role::Deadeye, Role::Dew
    };
    const int pIdx = static_cast<int>(playerRole_);

    // 多路：英雄按序分配到各条路，每路 1~2 人，出生点落在各自路的中心 x 上。
    // 玩家永远在中路（或左路），队友依次去其余路。
    // 英雄出生在泉水里（水晶后方），而不是水晶前面
    const float blueSpawnY = world_cfg::BLUE_BASE_Y + match_cfg::FOUNTAIN_OFFSET;
    player_ = static_cast<Hero*>(add(std::make_unique<Hero>(
        playerRole_, 0, Vec2(laneCurveX(0, blueSpawnY), blueSpawnY))));
    player_->lane = 0;

    for (int i = 1; i < teamSize_; ++i) {
        const Role r = order[(pIdx + i) % ROLE_COUNT];
        const int lane = i % laneCount_;                 // 循环分配路
        const float jitter = (i / laneCount_) * 52.0f;   // 同路第二人往后错开
        const float spawnY = world_cfg::BLUE_BASE_Y + match_cfg::FOUNTAIN_OFFSET - jitter;
        const float cx = laneCurveX(lane, spawnY);
        Hero* h = static_cast<Hero*>(add(std::make_unique<Hero>(
            r, 0, Vec2(cx, spawnY))));
        h->lane = lane;
        h->summonId = aiSummonId(i);
        h->summonCdMax = summonDef(static_cast<SummonKind>(h->summonId)).cooldown;
        allies_.push_back(h);
    }

    // 冒险模式不生成敌方英雄，敌人是刷出来的怪
    if (mode_ == GameMode::Adventure) {
        enemy_ = nullptr;
        enemies_.clear();
        aiPool_.assign(allies_.size() + 1, EnemyAI());
        return;
    }

    for (int i = 0; i < teamSize_; ++i) {
        // 联机时 1 号敌人是远端玩家，职业由他自己选
        const bool isRemote = (netRole_ == NetRole::Host && i == 0);
        const Role r = isRemote ? netGuestRole_ : order[(pIdx + 3 + i) % ROLE_COUNT];
        const int lane = i % laneCount_;
        const float jitter = (i / laneCount_) * 52.0f;
        const float spawnY = world_cfg::RED_BASE_Y - match_cfg::FOUNTAIN_OFFSET + jitter;
        const float cx = laneCurveX(lane, spawnY);
        Hero* h = static_cast<Hero*>(add(std::make_unique<Hero>(
            r, 1, Vec2(cx, spawnY))));
        h->face = Vec2(0.0f, 1.0f);
        h->lane = lane;
        h->summonId = aiSummonId(i + 3);
        h->summonCdMax = summonDef(static_cast<SummonKind>(h->summonId)).cooldown;
        enemies_.push_back(h);
        if (isRemote) remoteHero_ = h;
    }
    enemy_ = enemies_.empty() ? nullptr : enemies_[0];
    enemyRole_ = (enemy_ != nullptr) ? enemy_->role : Role::Archer;

    // 每个 AI 英雄一个独立大脑：队友在前，敌人在后
    aiPool_.assign(allies_.size() + enemies_.size(), EnemyAI());
}

// -----------------------------------------------------------------------------
//  每帧驱动所有 AI 英雄
//  队友和敌人共用同一套 EnemyAI，只是"对手"不同——这样队友不会显得比敌人笨。
// -----------------------------------------------------------------------------
void World::updateHeroAI(float dt) {
    for (size_t i = 0; i < allies_.size(); ++i) {
        Hero* h = allies_[i];
        if (h == nullptr || !h->isAlive()) continue;
        aiPool_[i].think(*this, *h, nearestEnemyHero(*h), dt);
    }
    const size_t base = allies_.size();
    for (size_t i = 0; i < enemies_.size(); ++i) {
        Hero* h = enemies_[i];
        if (h == nullptr || !h->isAlive()) continue;
        if (h == remoteHero_) continue;   // 远端玩家不交给 AI，由输入驱动
        aiPool_[base + i].think(*this, *h, nearestEnemyHero(*h), dt);
    }

    // HUD 的"敌方英雄"取最近的可见敌人；都隐身时退回到 0 号，至少还能看到血量
    if (player_ != nullptr) {
        Hero* near = nearestEnemyHero(*player_);
        enemy_ = (near != nullptr) ? near : (enemies_.empty() ? nullptr : enemies_[0]);
    }
}

Hero* World::nearestEnemyHero(const Hero& self) const {
    Hero* best = nullptr;
    float bestD = 1e9f;
    for (auto& up : units_) {
        Unit* u = up.get();
        if (u->kind != UnitKind::Hero || u->team == self.team || !u->isAlive()) continue;
        Hero* h = static_cast<Hero*>(u);
        if (h->isStealthed()) continue;
        const float d = distance(self.pos, h->pos);
        if (d < bestD) { bestD = d; best = h; }
    }
    return best;
}

// -----------------------------------------------------------------------------
//  冒险模式（闯关版）
//  12 关，第 4 / 8 / 12 关是首领关；关卡越深，怪越多、越硬、跑得越快。
//  每关都是一整队主动追击的怪从玩家前方压过来，清完进下一关、拿补给。
// -----------------------------------------------------------------------------
void World::spawnAdventureWave() {
    ++advWave_;
    if (advWave_ > advWaveTotal_) advWave_ = advWaveTotal_;
    advState_ = 1;
    advBossHp_ = 0.0f;
    advBossMax_ = 0.0f;
    advCleared_ = advWave_ - 1;

    const int stage = advWave_;
    const bool bossStage = (stage % 4 == 0);          // 4 / 8 / 12 关有首领
    const int count = std::min(2 + stage / 2, 6);     // 2 → 6 只，单关 15~25 秒
    // 成长曲线：血量线性、攻击更平缓，靠数量与首领制造压力，
    // 单人靠走位 + 技能仍然能一站站往前推。
    const float hpBase  = 80.0f + static_cast<float>(stage) * 30.0f;
    const float atkBase = 5.0f + static_cast<float>(stage) * 1.4f;

    // 刷怪点跟着玩家走：固定在玩家前方约 620 单位（走近一点就接战，别让玩家空跑）。
    // 如果从地图顶端刷，怪要走三十多秒才到面前，节奏会完全散掉。
    const float anchorY = (player_ != nullptr)
        ? clampf(player_->pos.y - 620.0f, world_cfg::RED_BASE_Y + 60.0f,
                 world_cfg::WORLD_H - 300.0f)
        : world_cfg::RED_BASE_Y + 200.0f;

    for (int i = 0; i < count; ++i) {
        const float lane = static_cast<float>(i % 5) - 2.0f;   // -2..2
        const float x = world_cfg::LANE_CENTER_X + lane * 92.0f
                      + globalRng().range(-24.0f, 24.0f);
        const float y = anchorY + static_cast<float>(i / 5) * 74.0f;

        auto m = std::make_unique<Minion>(1, Vec2(x, y), lane * 30.0f);
        m->maxHp = hpBase;
        m->hp = m->maxHp;
        m->attack = atkBase;
        m->attackRange = 104.0f;
        m->attackSpeed = 0.72f;
        m->moveSpeed = 84.0f + static_cast<float>(stage) * 2.4f;
        m->radius = 20.0f;
        m->hunter = true;
        m->id = nextId_++;
        units_.push_back(std::move(m));
    }

    if (bossStage) {
        const int bossIdx = stage / 4;                        // 1 / 2 / 3
        auto b = std::make_unique<Minion>(1,
            Vec2(world_cfg::LANE_CENTER_X, anchorY + 40.0f), 0.0f);
        b->maxHp = 700.0f + 220.0f * static_cast<float>(bossIdx);
        b->hp = b->maxHp;
        b->attack = 34.0f + 8.0f * static_cast<float>(bossIdx);
        b->attackRange = 132.0f;
        b->attackSpeed = 0.68f - 0.02f * static_cast<float>(bossIdx);
        b->moveSpeed = 72.0f;
        b->radius = 44.0f + 4.0f * static_cast<float>(bossIdx);
        b->hunter = true;
        b->boss = true;
        b->id = nextId_++;
        advBossMax_ = b->maxHp;
        advBossHp_ = b->hp;
        units_.push_back(std::move(b));
        addSfx(Sfx::Ultimate);
    }

    spawnParticles(Vec2(world_cfg::LANE_CENTER_X, anchorY + 40.0f),
                   pal::RED, 30, 260.0f, 6.5f, 0.9f);
    shake_ = std::max(shake_, 4.0f);

    // 关卡播报：前端按 feed 弹出"第 N 关"，首领关额外提示
    pushFeed(4, nullptr, nullptr, bossStage ? 1 : 0, stage);
}

void World::updateAdventure(float dt) {
    if (advState_ == 0) {
        // 开局给 2 秒喘息，让玩家看清第一关从哪来
        advTimer_ -= dt;
        if (advTimer_ <= 0.0f) spawnAdventureWave();
        return;
    }

    // 统计场上还剩多少怪
    int alive = 0;
    for (auto& up : units_) {
        const Unit* u = up.get();
        if (u->team != 1 || u->kind != UnitKind::Minion || !u->isAlive()) continue;
        ++alive;
        if (static_cast<const Minion*>(u)->boss) {
            advBossHp_ = u->hp;
            advBossMax_ = u->maxHp;
        }
    }

    if (advState_ == 1) {
        if (alive == 0) {
            advState_ = 2;
            advTimer_ = 2.8f;              // 关卡之间喘口气
            advCleared_ = advWave_;
            // 清关补给：回血回蓝 + 金币，冒险模式没有兵线经济，
            // 不补这一下，后面几关连装备都买不起。
            if (player_ != nullptr) {
                player_->hp = std::min(player_->maxHp,
                                       player_->hp + player_->maxHp * 0.20f);
                player_->mana = std::min(player_->maxMana,
                                         player_->mana + player_->maxMana * 0.25f);
                const float clearBonus = 70.0f + static_cast<float>(advWave_) * 30.0f;
                player_->gold += clearBonus;
                addGoldText(player_->pos, clearBonus);   // 清关奖励也弹金币
                player_->healGlow = 1.0f;
            }
            if (advWave_ >= advWaveTotal_) {
                state_ = 1;          // 全部通关
                endFlash_ = 1.0f;
                addSfx(Sfx::Victory);
            } else {
                addSfx(Sfx::LevelUp);
            }
        }
        return;
    }

    if (advState_ == 2) {
        advTimer_ -= dt;
        if (advTimer_ <= 0.0f && advWave_ < advWaveTotal_) spawnAdventureWave();
    }
}

// -----------------------------------------------------------------------------
//  兵线
// -----------------------------------------------------------------------------
void World::spawnWave() {
    ++waveIndex_;
    const bool elite = (waveIndex_ % 3 == 0);

    for (int team = 0; team < 2; ++team) {
        const float baseY = (team == 0) ? world_cfg::BLUE_BASE_Y - 78.0f
                                        : world_cfg::RED_BASE_Y + 78.0f;
        // 多路：每条路各刷一波小兵。单路时 laneCount_=1，等价旧行为。
        for (int lane = 0; lane < laneCount_; ++lane) {
            const float cx = laneCurveX(lane, baseY);   // 出生点也在弯道上
            const int count = match_cfg::WAVE_SIZE + (elite ? 1 : 0);
            for (int k = 0; k < count; ++k) {
                const float offset = (static_cast<float>(k) - (count - 1) * 0.5f) * 46.0f;
                auto m = std::make_unique<Minion>(team, Vec2(cx + offset, baseY), offset);
                m->lane = lane;
                // 每三波带一个攻城兵：血厚、伤害高，逼玩家回防
                if (elite && k == count - 1) {
                    m->maxHp = unit_cfg::MINION_HP * 1.75f;
                    m->hp = m->maxHp;
                    m->attack = unit_cfg::MINION_ATK * 1.45f;
                    m->radius = unit_cfg::MINION_RADIUS * 1.22f;
                    m->moveSpeed = unit_cfg::MINION_SPEED * 0.88f;
                }
                m->id = nextId_++;
                units_.push_back(std::move(m));
            }

            // 超级兵：本路对方防御塔被破后，该路每波额外带一个重装兵。
            const Structure* enemyTower = (team == 0) ? redTowers_[lane] : blueTowers_[lane];
            if (enemyTower != nullptr && enemyTower->hp <= 0.0f) {
                auto sup = std::make_unique<Minion>(team, Vec2(cx, baseY), 0.0f);
                sup->lane = lane;
                sup->maxHp = unit_cfg::MINION_HP * 3.2f;
                sup->hp = sup->maxHp;
                sup->attack = unit_cfg::MINION_ATK * 2.1f;
                sup->radius = unit_cfg::MINION_RADIUS * 1.5f;
                sup->moveSpeed = unit_cfg::MINION_SPEED * 0.92f;
                sup->id = nextId_++;
                units_.push_back(std::move(sup));
            }
        }
    }
}

void World::spawnCamp(int index) {
    if (index < 0 || index >= map_cfg::CAMP_COUNT) return;
    if (!campActive_[index]) return;
    const map_cfg::CampDef& c = map_cfg::kCamps[index];

    // 每种野怪的数值：血 / 攻 / 射程 / 攻速 / 体积
    struct CampStat { float hp, atk, range, speed, radius; };
    static const CampStat kStat[11] = {
        {  880.0f, 58.0f, 124.0f, 0.85f, 27.0f },   // 0 战狼
        {  660.0f, 42.0f, 124.0f, 1.15f, 27.0f },   // 1 灵鹿
        { 1500.0f, 62.0f, 150.0f, 0.80f, 34.0f },   // 2 红 buff（1 级带惩戒可单吃）
        { 1400.0f, 54.0f, 142.0f, 1.00f, 32.0f },   // 3 蓝 buff
        {  520.0f, 38.0f, 110.0f, 1.10f, 22.0f },   // 4 双狼
        {  900.0f, 62.0f, 128.0f, 0.95f, 28.0f },   // 5 蜥蜴
        {  320.0f, 24.0f, 100.0f, 1.20f, 18.0f },   // 6 三猪
        { 1100.0f,  0.0f,   0.0f, 1.00f, 26.0f },   // 7 河道蟹（不还手）
        { 3200.0f, 90.0f, 170.0f, 0.75f, 46.0f },   // 8 暴君（全队输出增益）
        { 3800.0f,100.0f, 175.0f, 0.72f, 52.0f },   // 9 主宰（全队增益 + 先锋）
        {  760.0f, 46.0f, 118.0f, 0.95f, 30.0f },   // 10 石甲虫
    };
    const CampStat& st = kStat[(c.kind >= 0 && c.kind < 11) ? c.kind : 0];

    for (int i = 0; i < c.count; ++i) {
        // 多只的营地围成一个小圈，避免完全重叠
        Vec2 p(c.x, c.y);
        if (c.count > 1) {
            const float a = 6.28318f * static_cast<float>(i) / static_cast<float>(c.count) - 1.5708f;
            p = Vec2(c.x + std::cos(a) * 34.0f, c.y + std::sin(a) * 27.0f);
        }

        // 保险：营地坐标若落在防御塔射程里，就沿远离塔的方向推出来。
        // 野怪一出生就被塔打会直接废掉这片野区，所以这条约束是硬性的。
        const float minTowerD = unit_cfg::TOWER_RANGE + st.radius + 36.0f;
        auto pushOutOfTowers = [&p, minTowerD](const std::vector<Structure*>& towers) {
            for (Structure* tw : towers) {
                if (tw == nullptr) continue;
                Vec2 d = p - tw->pos;
                float dist = d.length();
                if (dist >= minTowerD) continue;
                if (dist < 0.01f) { d = Vec2(0.0f, -1.0f); dist = 1.0f; }
                p = tw->pos + d.normalized() * minTowerD;
            }
        };
        pushOutOfTowers(blueTowers_);
        pushOutOfTowers(redTowers_);
        p = clampToWorld(p, st.radius + 8.0f);

        auto m = std::make_unique<Minion>(2, p, 0.0f);
        m->maxHp = st.hp;
        m->hp = m->maxHp;
        m->attack = st.atk;
        m->attackRange = st.range;
        m->attackSpeed = st.speed;
        m->moveSpeed = 0.0f;
        m->radius = st.radius;
        m->stationary = true;
        m->campIndex = index;
        m->campKind = c.kind;
        // 暴君 / 主宰用首领外观与首领血条
        if (c.kind == 8 || c.kind == 9) m->boss = true;
        m->id = nextId_++;
        units_.push_back(std::move(m));
    }
}

void World::updateCamps(float dt) {
    for (int i = 0; i < map_cfg::CAMP_COUNT; ++i) {
        if (!campActive_[i]) continue;
        if (campRespawn_[i] > 0.0f) {
            campRespawn_[i] -= dt;
            if (campRespawn_[i] <= 0.0f) {
                campRespawn_[i] = 0.0f;
                spawnCamp(i);
            }
        }
    }
}

void World::updateWaves(float dt) {
    waveTimer_ -= dt;
    if (waveTimer_ <= 0.0f) {
        spawnWave();
        waveTimer_ = match_cfg::WAVE_INTERVAL;
    }
}

// -----------------------------------------------------------------------------
//  输入
// -----------------------------------------------------------------------------
void World::setMoveInput(float x, float y) {
    joyX_ = x;
    joyY_ = y;
    joyActive_ = (x * x + y * y) > 0.0025f;
}

bool World::pressSkill(int idx) {
    if (state_ != 0 || intro_ > 0.0f || player_ == nullptr || !player_->isAlive()) return false;
    if (player_->recallChannel > 0.0f) return false;   // 回城吟唱期间不能施法
    aimSkill_ = -1;
    return castSkill(*player_, idx, computeAim(*player_));
}

// -----------------------------------------------------------------------------
//  召唤师技能：恢复
//  王者荣耀里"恢复"是续航的核心，没有它残血就只能回城，
//  而回城要站桩 4 秒，节奏一断就丢一波兵。这里给 30% 最大生命 + 2.5 秒移速。
// -----------------------------------------------------------------------------
bool World::useHeal() {
    if (state_ != 0 || intro_ > 0.0f || player_ == nullptr) return false;
    if (!player_->isAlive() || player_->healCd > 0.0f) return false;

    Hero& h = *player_;
    const float amount = h.maxHp * 0.30f;
    const float before = h.hp;
    h.hp = std::min(h.maxHp, h.hp + amount);
    h.healGlow = 1.0f;
    h.moveSpeedBuffTimer = std::max(h.moveSpeedBuffTimer, 2.5f);

    // 治疗数字：绿色，比伤害数字更大，让玩家清楚"这一下救回来了"
    addHealText(h.pos, h.hp - before, 1.3f);

    spawnParticles(h.pos, pal::NATURE, 26, 190.0f, 5.5f, 0.85f);
    h.healCd = h.healCdMax = 60.0f;
    addSfx(Sfx::LevelUp);
    return true;
}

// -----------------------------------------------------------------------------
//  召唤师技能：回城
// -----------------------------------------------------------------------------
bool World::useRecall() {
    if (state_ != 0 || intro_ > 0.0f || player_ == nullptr) return false;
    if (!player_->isAlive() || player_->recallCd > 0.0f) return false;
    if (player_->recallChannel > 0.0f) return false;

    player_->recallTotal = 4.0f;
    player_->recallChannel = player_->recallTotal;
    player_->wantMove = false;
    addSfx(Sfx::Blink);
    return true;
}

// -----------------------------------------------------------------------------
//  召唤师技能：十个技能共用一个入口
//  castSummoner 返回 false 表示"这次没放出去"（没目标 / 被控 / 冷却中），
//  这种情况下不扣冷却，前端也不会进冷却表现。
// -----------------------------------------------------------------------------
bool World::useSummon(float dx, float dy) {
    if (state_ != 0 || intro_ > 0.0f || player_ == nullptr) return false;
    return castSummoner(*player_, Vec2(dx, dy));
}

bool World::castSummoner(Hero& h, Vec2 aim) {
    if (!h.isAlive() || state_ != 0) return false;
    if (h.recallChannel > 0.0f) return false;
    if (h.stunTimer > 0.0f) return false;
    if (h.summonCd > 0.0f) return false;

    int sid = h.summonId;
    if (sid <= 0 || sid >= static_cast<int>(SummonKind::Count)) {
        sid = static_cast<int>(SUMMON_DEFAULT);
    }
    const SummonKind k = static_cast<SummonKind>(sid);
    const SummonDef& d = summonDef(k);

    // 没给方向时自动瞄准：优先最近的敌方英雄，其次最近的可打单位
    if (aim.lengthSq() < 0.01f) {
        Unit* t = findClosestHero(h.pos, 1 - h.team, 760.0f);
        if (t == nullptr) t = findNearestEnemy(h.pos, 1 - h.team, d.range, false);
        aim = (t != nullptr) ? (t->pos - h.pos).normalized()
                             : (h.face.lengthSq() > 0.1f ? h.face : Vec2(0.0f, -1.0f));
    }
    if (aim.lengthSq() < 0.01f) aim = Vec2(0.0f, -1.0f);
    aim = aim.normalized();

    // ---- 需要目标才能放的技能：先找目标，找不到就不放（不扣冷却）----
    Unit*      tgt        = nullptr;
    Structure* enemyTower = nullptr;
    Structure* ownTower   = nullptr;

    if (k == SummonKind::Execute) {
        float bd = 1e9f;
        for (auto& up : units_) {
            Unit* u = up.get();
            if (u->team == h.team || !u->isAlive()) continue;
            if (u->kind == UnitKind::Tower || u->kind == UnitKind::Base) continue;
            if (u->kind == UnitKind::Hero && static_cast<Hero*>(u)->isStealthed()) continue;
            const float dd = distance(h.pos, u->pos);
            if (dd <= d.range + u->radius && dd < bd) { bd = dd; tgt = u; }
        }
        if (tgt == nullptr) return false;
    } else if (k == SummonKind::Smite) {
        float bd = 1e9f;
        for (auto& up : units_) {
            Unit* u = up.get();
            if (!u->isAlive()) continue;
            const bool monster  = (u->team == 2);
            const bool foeMinion = (u->kind == UnitKind::Minion && u->team != h.team && u->team != 2);
            if (!monster && !foeMinion) continue;
            const float dd = distance(h.pos, u->pos);
            if (dd <= d.range + u->radius && dd < bd) { bd = dd; tgt = u; }
        }
        if (tgt == nullptr) return false;
    } else if (k == SummonKind::Interfere) {
        float bd = 1e9f;
        auto scan = [&](std::vector<Structure*>& vec, Structure*& out) {
            for (Structure* t : vec) {
                if (t == nullptr || !t->isAlive()) continue;
                const float dd = distance(h.pos, t->pos);
                if (dd <= d.range && dd < bd) { bd = dd; out = t; }
            }
        };
        if (h.team == 0) { scan(redTowers_, enemyTower); scan(blueTowers_, ownTower); }
        else             { scan(blueTowers_, enemyTower); scan(redTowers_, ownTower); }
        if (enemyTower == nullptr && ownTower == nullptr) return false;
    }

    h.summonCd = d.cooldown;
    h.summonCdMax = d.cooldown;
    h.revealTimer = std::max(h.revealTimer, 1.2f);
    addSfx(Sfx::SkillCast);

    switch (k) {
    // ---------------- 闪现 ----------------
    case SummonKind::Flash: {
        const Vec2 from = h.pos;
        h.pos = clampToWorld(h.pos + aim * d.range, h.radius);
        for (int i = 0; i <= 8; ++i) {
            spawnParticles(Vec2::lerp(from, h.pos, static_cast<float>(i) / 8.0f),
                           pal::ARCANE, 2, 40.0f, 5.0f, 0.30f);
        }
        spawnParticles(h.pos, pal::FROST, 20, 200.0f, 6.0f, 0.55f);
        addSfx(Sfx::Blink);
        break;
    }
    // ---------------- 净化 ----------------
    case SummonKind::Purify: {
        h.stunTimer = 0.0f;
        h.silenceTimer = 0.0f;
        h.slowTimer = 0.0f;
        h.slowAmount = 0.0f;
        h.purifyTimer = d.duration;
        spawnParticles(h.pos, pal::FROST, 28, 220.0f, 6.0f, 0.85f);
        addSfx(Sfx::Shield);
        break;
    }
    // ---------------- 终结 ----------------
    case SummonKind::Execute: {
        float dmg = 90.0f + 18.0f * static_cast<float>(h.level);
        if (tgt->kind == UnitKind::Hero) {
            // 王者荣耀的终结：按已损生命值补真实伤害，越残血越疼
            dmg += (tgt->maxHp - tgt->hp) * d.value;
        }
        for (int i = 0; i <= 8; ++i) {
            spawnParticles(Vec2::lerp(h.pos, tgt->pos, static_cast<float>(i) / 8.0f),
                           pal::RED, 2, 70.0f, 4.5f, 0.35f);
        }
        spawnParticles(tgt->pos, pal::BLOOD, 22, 230.0f, 6.0f, 0.7f);
        shake_ = std::max(shake_, 3.0f);
        dealDamage(tgt, dmg, &h, true, true);
        break;
    }
    // ---------------- 疾跑 ----------------
    case SummonKind::Sprint: {
        h.sprintTimer = d.duration;
        h.slowTimer = 0.0f;
        h.slowAmount = 0.0f;
        spawnParticles(h.pos, pal::NATURE, 24, 190.0f, 5.5f, 0.75f);
        addSfx(Sfx::Blink);
        break;
    }
    // ---------------- 惩戒 ----------------
    case SummonKind::Smite: {
        // 打野刀的味道：对野怪额外 50% 伤害
        const float dmg = d.value + 40.0f * static_cast<float>(h.level - 1);
        const float mul = (tgt->team == 2) ? 1.5f : 1.0f;
        spawnParticles(tgt->pos, pal::FROST, 22, 230.0f, 6.0f, 0.7f);
        dealDamage(tgt, dmg * mul, &h, true, true);
        addSfx(Sfx::Ultimate);
        break;
    }
    // ---------------- 狂暴 ----------------
    case SummonKind::Rampage: {
        h.rampageTimer = d.duration;
        h.lifesteal = 0.22f;
        spawnParticles(h.pos, pal::BLOOD, 28, 240.0f, 6.5f, 0.9f);
        addSfx(Sfx::ResOn);
        break;
    }
    // ---------------- 弱化 ----------------
    case SummonKind::Weaken: {
        for (auto& up : units_) {
            Unit* u = up.get();
            if (u->kind != UnitKind::Hero || u->team == h.team || !u->isAlive()) continue;
            if (distance(h.pos, u->pos) > d.range + u->radius) continue;
            Hero* eh = static_cast<Hero*>(u);
            eh->weakenTimer = std::max(eh->weakenTimer, d.duration);
            spawnParticles(eh->pos, pal::ARCANE, 12, 150.0f, 5.0f, 0.6f);
        }
        spawnParticles(h.pos, pal::ARCANE, 22, 190.0f, 6.0f, 0.75f);
        break;
    }
    // ---------------- 晕眩 ----------------
    case SummonKind::Stun: {
        for (auto& up : units_) {
            Unit* u = up.get();
            if (u == &h || u->team == h.team || !u->isAlive()) continue;
            if (u->kind == UnitKind::Tower || u->kind == UnitKind::Base) continue;
            if (distance(h.pos, u->pos) > d.range + u->radius) continue;
            u->applyStun(d.value);
            spawnParticles(u->pos, pal::GOLD, 10, 140.0f, 5.0f, 0.5f);
        }
        // 一圈冲击波，把作用范围画出来
        for (int ring = 0; ring < 2; ++ring) {
            for (int i = 0; i < 20; ++i) {
                const float a = static_cast<float>(i) * 0.31416f;
                const float rr = d.range * (0.55f + 0.35f * static_cast<float>(ring));
                spawnParticles(h.pos + Vec2(std::cos(a), std::sin(a)) * rr,
                               pal::GOLD, 1, 40.0f, 6.0f, 0.5f);
            }
        }
        shake_ = std::max(shake_, 5.0f);
        addSfx(Sfx::Ultimate);
        break;
    }
    // ---------------- 干扰 ----------------
    case SummonKind::Interfere: {
        if (enemyTower != nullptr) {
            enemyTower->silenceTimer = d.value;
            spawnParticles(enemyTower->pos, pal::ARCANE, 26, 210.0f, 6.5f, 0.85f);
        }
        if (ownTower != nullptr) {
            ownTower->invulnTimer = d.value;
            spawnParticles(ownTower->pos, pal::FROST, 26, 210.0f, 6.5f, 0.85f);
        }
        break;
    }
    // ---------------- 治疗 ----------------
    case SummonKind::Heal: {
        for (auto& up : units_) {
            Unit* u = up.get();
            if (u->team != h.team || !u->isAlive() || u->kind != UnitKind::Hero) continue;
            if (distance(h.pos, u->pos) > d.range) continue;
            Hero& ally = static_cast<Hero&>(*u);
            const float amount = ally.maxHp * d.value + 70.0f;
            const float before = ally.hp;
            ally.hp = std::min(ally.maxHp, ally.hp + amount);
            ally.healGlow = 1.0f;
            ally.moveSpeedBuffTimer = std::max(ally.moveSpeedBuffTimer, d.duration);
            if (ally.hp > before + 1.0f) {
                addHealText(ally.pos, ally.hp - before, 1.15f);
            }
        }
        spawnParticles(h.pos, pal::NATURE, 32, 210.0f, 6.0f, 0.95f);
        addSfx(Sfx::LevelUp);
        break;
    }
    default:
        return false;
    }
    return true;
}

// -----------------------------------------------------------------------------
//  普攻键：让玩家能"自己按一下"
//  竖屏 MOBA 不能只靠自动索敌——想补最后一刀、想强行点塔时，
//  玩家需要一个明确的出手动作。这里只把等待时间压到 0.25 秒，
//  而不是清零，避免连点变成无限攻速。
// -----------------------------------------------------------------------------
void World::pressAttack() {
    if (state_ != 0 || intro_ > 0.0f || player_ == nullptr || !player_->isAlive()) return;
    player_->recallChannel = 0.0f;      // 出手即取消回城
    if (player_->atkTimer > 0.25f) player_->atkTimer = 0.25f;
    player_->revealTimer = std::max(player_->revealTimer, 0.35f);
}

void World::finishRecall(Hero& h) {
    h.recallCd = h.recallCdMax;
    // 只有本机玩家回城才播报；联机时远端玩家回城不该让主机弹提示
    if (&h == player_) recallDone_ = 2;
}

// -----------------------------------------------------------------------------
//  装备商店
//  玩家在「装备」面板手动买；敌方人机由 updateAIShopping 按职业代买。
//  大装备可以用便宜小件合成：材料齐全时只补差价，材料被消耗并腾出格子。
// -----------------------------------------------------------------------------
int World::itemCountOwned(const Hero& h) const {
    int n = 0;
    for (int i = 0; i < item_cfg::COUNT; ++i) n += h.items[i];
    return n;
}

float World::itemPriceFor(const Hero& h, int id, bool* outUpgrade) const {
    if (outUpgrade != nullptr) *outUpgrade = false;
    if (id < 0 || id >= item_cfg::COUNT) return -1.0f;
    const item_cfg::ItemDef& it = item_cfg::itemDef(id);

    bool upgrade = item_cfg::isUpgrade(id);
    if (upgrade) {
        // 同一材料重复出现时按累计数量检查（例如两把短剑）
        for (int k = 0; k < item_cfg::MAX_PARTS; ++k) {
            const int p = it.part[k];
            if (p < 0 || p >= item_cfg::COUNT) continue;
            int need = 0;
            for (int q = 0; q <= k; ++q) if (it.part[q] == p) ++need;
            if (h.items[p] < need) { upgrade = false; break; }
        }
    }
    // 直接购买要占一个格子；合成是 +1 − 材料数，净变化 <= 0，不受格子限制
    if (!upgrade && itemCountOwned(h) >= item_cfg::MAX_SLOTS) return -1.0f;
    if (outUpgrade != nullptr) *outUpgrade = upgrade;
    return upgrade ? item_cfg::upgradePrice(id) : it.cost;
}

bool World::buyItemFor(Hero& h, int id) {
    bool upgrade = false;
    const float price = itemPriceFor(h, id, &upgrade);
    if (price < 0.0f || h.gold + 0.01f < price) return false;

    const item_cfg::ItemDef& it = item_cfg::itemDef(id);
    if (upgrade) {
        for (int k = 0; k < item_cfg::MAX_PARTS; ++k) {
            const int p = it.part[k];
            if (p >= 0 && p < item_cfg::COUNT) --h.items[p];
        }
    }
    h.gold -= price;
    h.items[id] += 1;
    h.itemCount = itemCountOwned(h);
    h.itemLevel = h.itemCount;          // 经济面板的"装备"列
    h.recalcBonus();
    h.recalcMaxHp();
    h.hp = std::min(h.maxHp, h.hp + it.hp * 0.35f);   // 买血装立刻回一点

    if (h.team == viewTeam()) {
        addSfx(Sfx::LevelUp);
        spawnParticles(h.pos, pal::GOLD, 18, 150.0f, 5.0f, 0.7f);
    }
    return true;
}

bool World::buyItem(int id) {
    if (player_ == nullptr || state_ != 0) return false;
    return buyItemFor(*player_, id);
}

// 卖装备只退 60%（向下取整）；合成装按它自身的原价折算，
// 玩家当初只补了差价，所以拿回来的金币必然低于投入。
float World::itemSellPrice(int id) const {
    if (id < 0 || id >= item_cfg::COUNT) return 0.0f;
    return std::floor(item_cfg::itemDef(id).cost * 0.60f);
}

bool World::sellItemFor(Hero& h, int id) {
    if (state_ != 0 || id < 0 || id >= item_cfg::COUNT) return false;
    if (h.items[id] <= 0) return false;

    const float refund = itemSellPrice(id);
    --h.items[id];
    h.gainGold(*this, refund);          // 金币飘字唯一入口
    h.itemCount = itemCountOwned(h);
    h.itemLevel = h.itemCount;
    h.recalcBonus();
    h.recalcMaxHp();
    // 买血装时补过一点血，卖掉时对应扣回去，别让反复买卖白嫖血量
    const float hpBack = item_cfg::itemDef(id).hp * 0.35f;
    h.hp = std::max(1.0f, std::min(h.maxHp, h.hp - hpBack));

    if (&h == player_ || &h == remoteHero_) {
        spawnParticles(h.pos, pal::GOLD, 10, 120.0f, 4.0f, 0.6f);
    }
    return true;
}

bool World::sellItem(int id) {
    if (player_ == nullptr || state_ != 0) return false;
    return sellItemFor(*player_, id);
}

// 人机出装：优先把手里的小件升级成大件（只补差价最划算），
// 其次买符合职业的便宜小件；重复持同款会降权，保证材料能凑齐。
bool World::autoShopFor(Hero& h) {
    const bool magic = magicRole(h.role);
    const bool tank  = tankRole(h.role);
    int best = -1;
    float bestScore = -1e9f;

    for (int id = 0; id < item_cfg::COUNT; ++id) {
        bool upgrade = false;
        const float price = itemPriceFor(h, id, &upgrade);
        if (price < 0.0f || h.gold + 0.01f < price) continue;
        const item_cfg::ItemDef& it = item_cfg::itemDef(id);

        // 职业适配：法师/辅助吃法强，其余吃物攻；坦克额外看重生命
        float fit = magic ? (it.magic * 2.0f + it.phys * 0.30f)
                          : (it.phys * 2.0f + it.magic * 0.30f);
        fit += it.hp * (tank ? 0.09f : 0.025f);
        // 合成优先；已持有同款降权，逼它去买别的小件凑材料
        float score = fit + (upgrade ? 55.0f : 0.0f)
                          - static_cast<float>(h.items[id]) * 14.0f
                          - price * 0.012f;
        if (score > bestScore) { bestScore = score; best = id; }
    }
    return (best >= 0) ? buyItemFor(h, best) : false;
}

bool World::buyBestFor(Hero& h) {
    return autoShopFor(h);
}

void World::updateAIShopping(float dt) {
    // 客机不跑模拟，完全不出装；主机替"AI"出装，但跳过自己和对面的真人。
    // 联机 3v3 / 5v5 里队友和另一侧都有人机，不给他们出装会一片"未出装"。
    if (netRole_ == NetRole::Guest) return;
    aiShopTimer_ += dt;
    if (aiShopTimer_ < 1.0f) return;
    aiShopTimer_ = 0.0f;
    // 玩家自己的英雄永远不自动买（要自己买装备）；
    // 己方队友与对面人机都按各自的职业自动出装（2026-11-14 用户要求补上队友）。
    for (Hero* h : allies_) {
        if (h == nullptr || h == player_) continue;
        autoShopFor(*h);
    }
    for (Hero* h : enemies_) {
        if (h == nullptr || h == remoteHero_) continue;   // 对面真人自己买
        autoShopFor(*h);
    }
}

void World::setTargetMode(int mode) {
    if (mode < 0 || mode > 2) return;
    if (player_ != nullptr) player_->targetMode = mode;
}

// -----------------------------------------------------------------------------
//  按优先级索敌
//  mode 0：英雄 > 小兵 > 建筑（默认，适合打架）
//  mode 1：建筑 > 小兵 > 英雄（推塔，解决"有兵线时永远打不到塔"）
//  mode 2：小兵 > 英雄 > 建筑（补刀，经济最大化）
// -----------------------------------------------------------------------------
Unit* World::findTargetMode(const Unit& self, float range, int mode) {
    if (mode <= 0) return findTarget(self, range, true, true);

    Unit* best = nullptr;
    float bestScore = 1e9f;

    for (auto& up : units_) {
        Unit* u = up.get();
        if (u == &self || !u->isAlive() || u->team == self.team) continue;
        if (u->kind == UnitKind::Base && static_cast<Structure*>(u)->invulnerable) continue;
        if (u->team == 2 && distance(self.pos, u->pos) > 240.0f) continue;
        if (u->kind == UnitKind::Hero && static_cast<Hero*>(u)->isStealthed()
            && distance(self.pos, u->pos) > 120.0f) continue;

        const float d = distance(self.pos, u->pos);
        if (d > range + u->radius) continue;

        int prio = 2;
        if (mode == 1) {
            prio = (u->kind == UnitKind::Tower || u->kind == UnitKind::Base) ? 0
                 : (u->kind == UnitKind::Minion && u->team != 2) ? 1 : 2;
        } else {
            prio = (u->kind == UnitKind::Minion && u->team != 2) ? 0
                 : (u->kind == UnitKind::Hero) ? 1 : 2;
        }

        const float score = prio * 10000.0f + d;
        if (score < bestScore) { bestScore = score; best = u; }
    }
    return best;
}

void World::setSkillAim(int idx, float dx, float dy) {
    if (idx < 0 || idx > 2) return;
    aimSkill_ = idx;
    const Vec2 d(dx, dy);
    // 拖动距离太短就保持上一次朝向，避免手指抖动导致指示器乱跳
    if (d.lengthSq() > 0.04f) aimDir_ = d.normalized();
}

void World::clearSkillAim() {
    aimSkill_ = -1;
}

bool World::pressSkillDirected(int idx, float dx, float dy) {
    setSkillAim(idx, dx, dy);
    bool ok = false;
    if (state_ == 0 && intro_ <= 0.0f && player_ != nullptr && player_->isAlive()
        && player_->recallChannel <= 0.0f) {
        ok = castSkill(*player_, idx, aimDir_);
    }
    aimSkill_ = -1;
    return ok;
}

Vec2 World::computeAim(const Hero& h) const {
    // 摇杆优先：玩家的指向就是技能方向
    if (joyActive_) {
        Vec2 d(joyX_, joyY_);
        if (d.lengthSq() > 0.09f) return d.normalized();
    }
    // 否则自动锁定最近的可见敌人
    Unit* t = const_cast<World*>(this)->findClosestHero(h.pos, 1 - h.team, 620.0f);
    if (t == nullptr) {
        t = const_cast<World*>(this)->findNearestEnemy(h.pos, 1 - h.team, 620.0f, false);
    }
    if (t != nullptr) return (t->pos - h.pos).normalized();
    return h.face.lengthSq() > 0.1f ? h.face : Vec2(0.0f, -1.0f);
}

Vec2 World::pickSkillPoint(const Hero& h, float range, Vec2 aim) const {
    // 有目标就砸在脚下，没有就砸在前方 range 处
    Unit* t = const_cast<World*>(this)->findClosestHero(h.pos, 1 - h.team, range + 80.0f);
    if (t == nullptr) {
        t = const_cast<World*>(this)->findNearestEnemy(h.pos, 1 - h.team, range + 60.0f, false);
    }
    if (t != nullptr) return t->pos;
    return clampToWorld(h.pos + aim * range, 0.0f);
}

void World::updatePlayerInput(float /*dt*/) {
    if (player_ == nullptr) return;
    player_->wantMove = joyActive_;
    player_->moveDir = Vec2(joyX_, joyY_);
}

// -----------------------------------------------------------------------------
//  技能
// -----------------------------------------------------------------------------
bool World::castSkill(Hero& h, int idx, Vec2 aim) {
    if (!h.isAlive() || idx < 0 || idx > 2) return false;

    const SkillDef& s = skillDef(h.role, idx);
    if (!h.skillUnlocked(idx)) return false;   // 手动加点：没点过这个技能就放不出来
    if (h.skillCd[idx] > 0.0f) return false;
    if (h.silenceTimer > 0.0f) return false;      // 沉默：不能放英雄技能
    if (h.stunTimer > 0.0f) return false;         // 眩晕：什么都不能做

    // 法力不足就放不出来（蓝 buff 只提升回蓝与冷却，不减少消耗）
    const float manaCost = h.skillManaCost(idx);
    if (h.mana + 0.01f < manaCost) {
        if (&h == player_) addSfx(Sfx::Shield);   // 一声闷响提示"没蓝了"
        return false;
    }

    if (aim.lengthSq() < 0.01f) aim = Vec2(0.0f, -1.0f);
    aim = aim.normalized();

    // 共鸣：满能量时本次技能被强化
    const bool boosted = h.resonance >= resonance_cfg::MAX - 0.01f;
    const float dmgMul = boosted ? (1.0f + resonance_cfg::BOOST_DAMAGE) : 1.0f;
    const float radMul = boosted ? (1.0f + resonance_cfg::BOOST_RADIUS) : 1.0f;
    // 装备加成：法师吃法强，其余吃物攻
    // 技能伤害 / 护盾按【技能等级】成长，和英雄等级解耦：加点才有意义
    const int rank = std::max(1, h.skillRank[idx]);
    const float rankSteps = static_cast<float>(rank - 1);
    const float dmg = (s.damage + s.damagePerLevel * rankSteps * 1.35f
                     + h.skillPower()) * dmgMul * h.damageMul();
    const float radius = s.radius * radMul;

    h.mana = std::max(0.0f, h.mana - manaCost);
    // 蓝 buff 的 20% 冷却缩减；技能每升一级额外 -4.5% 冷却
    h.skillCd[idx] = s.cooldown * (1.0f - h.cdr())
                     * (1.0f - mana_cfg::COOLDOWN_PER_RANK * rankSteps);
    h.castAnim[idx] = 1.0f;
    h.revealTimer = 1.4f;          // 施法即显形，草丛不能无风险偷袭
    h.skillCasts[idx]++;
    h.face = aim;

    if (boosted) {
        h.resonance = 0.0f;
        spawnParticles(h.pos, pal::GOLD, 24, 220.0f, 6.5f, 0.85f);
        shake_ = std::max(shake_, 3.0f);
        addSfx(Sfx::ResOn);
    }
    addSfx(idx == 2 ? Sfx::Ultimate : Sfx::SkillCast);

    switch (s.kind) {
    // ---------------- 冲刺斩 ----------------
    case SkillKind::SlashDash: {
        const Vec2 from = h.pos;
        const Vec2 to = clampToWorld(h.pos + aim * s.range, h.radius);
        // 冲刺残影：少量、短命、带阵营色，避免糊成一串"爆米花"
        for (int i = 0; i <= 5; ++i) {
            spawnParticles(Vec2::lerp(from, to, i / 5.0f), teamColor(h.team),
                           2, 40.0f, 4.0f, 0.22f);
        }
        h.pos = to;
        // 判定：以冲刺轨迹为轴的胶囊范围
        const Vec2 seg = to - from;
        const float segLen2 = std::max(seg.lengthSq(), 1.0f);
        for (auto& up : units_) {
            Unit* u = up.get();
            if (!u->isAlive() || u->team == h.team) continue;
            if (u->kind == UnitKind::Base && static_cast<Structure*>(u)->invulnerable) continue;
            const float t = clampf((u->pos - from).dot(seg) / segLen2, 0.0f, 1.0f);
            const Vec2 closest = from + seg * t;
            if (distance(closest, u->pos) <= radius + u->radius) {
                dealDamage(u, dmg, &h, true, true);
                // 冲刺撞击附带 0.3 秒硬控：给后续普攻/连招一个起手窗口
                if (u->kind == UnitKind::Hero || u->kind == UnitKind::Minion) {
                    u->applyStun(0.30f);
                }
            }
        }
        spawnParticles(to, teamColor(h.team), 16, 240.0f, 5.5f, 0.45f);
        shake_ = std::max(shake_, 3.2f);
        break;
    }
    // ---------------- 护盾 ----------------
    case SkillKind::Guard: {
        h.shield = (s.shield + s.shieldPerLevel * static_cast<float>(std::max(0, h.skillRank[idx] - 1)) * 1.35f)
                 * (boosted ? 1.45f : 1.0f);
        h.shieldTimer = s.duration;
        spawnParticles(h.pos, pal::GOLD, 20, 170.0f, 6.0f, 0.75f);
        addSfx(Sfx::Shield);
        break;
    }
    // ---------------- 剑刃风暴 ----------------
    case SkillKind::Whirlwind: {
        Zone z;
        z.pos = h.pos;
        z.radius = radius;
        z.duration = s.duration;
        z.total = s.duration;
        z.life = s.duration;
        z.tickInterval = std::max(0.12f, s.tickInterval);
        z.tickTimer = 0.0f;
        z.damage = dmg;
        z.team = h.team;
        z.kind = 2;
        z.ownerId = h.id;
        z.followOwner = true;
        z.slowAmount = std::max(s.slowAmount, 0.22f);   // 剑刃擦过会被减速
        z.slowTime = std::max(s.slowTime, 0.9f);
        z.color = pal::BLADE;
        zones_.push_back(z);
        shake_ = std::max(shake_, 5.0f);
        break;
    }
    // ---------------- 霜锥 ----------------
    case SkillKind::Bolt: {
        Projectile p;
        p.pos = h.pos + aim * (h.radius + 10.0f);
        p.vel = aim * s.speed;
        p.radius = radius;
        p.damage = dmg;
        p.team = h.team;
        p.isSkill = true;
        p.ownerId = h.id;
        p.life = 1.35f;
        p.slowAmount = s.slowAmount;
        p.slowTime = s.slowTime;
        p.color = pal::FROST;
        p.visual = 1.3f;
        projectiles_.push_back(p);
        break;
    }
    // ---------------- 幻步 ----------------
    case SkillKind::Blink: {
        const Vec2 from = h.pos;
        spawnParticles(from, pal::ARCANE, 18, 190.0f, 6.0f, 0.55f);
        h.pos = clampToWorld(from + aim * s.range, h.radius);
        spawnParticles(h.pos, pal::ARCANE, 18, 190.0f, 6.0f, 0.55f);
        addSfx(Sfx::Blink);
        break;
    }
    // ---------------- 陨星术 ----------------
    case SkillKind::Meteor: {
        Zone z;
        z.pos = pickSkillPoint(h, s.range, aim);
        z.radius = radius;
        z.delay = s.duration;          // 0.85 秒预警，给对手走位空间
        z.duration = 0.28f;
        z.total = z.delay + z.duration + 0.3f;
        z.life = z.total;
        z.damage = dmg;
        z.team = h.team;
        z.kind = 0;
        z.singleHit = true;
        // 陨石落地至少 45% 减速 1.8 秒：法师唯一的大范围控制
        z.slowAmount = std::max(s.slowAmount, 0.45f);
        z.slowTime = std::max(s.slowTime, 1.8f);
        z.color = pal::ARCANE;
        zones_.push_back(z);
        addSfx(Sfx::Meteor);
        break;
    }
    // ---------------- 穿云箭 ----------------
    case SkillKind::PierceShot: {
        Projectile p;
        p.pos = h.pos + aim * (h.radius + 10.0f);
        p.vel = aim * s.speed;
        p.radius = radius;
        p.damage = dmg;
        p.team = h.team;
        p.pierce = true;
        p.isSkill = true;
        p.ownerId = h.id;
        p.life = s.range / s.speed + 0.15f;
        p.slowAmount = std::max(s.slowAmount, 0.30f);   // 贯穿箭附带减速
        p.slowTime = std::max(s.slowTime, 1.5f);
        p.color = pal::NATURE;
        p.visual = 1.8f;
        projectiles_.push_back(p);
        break;
    }
    // ---------------- 疾风 ----------------
    case SkillKind::Frenzy: {
        h.atkSpeedBuffTimer = s.duration;
        h.moveSpeedBuffTimer = s.duration;
        spawnParticles(h.pos, pal::NATURE, 22, 200.0f, 5.5f, 0.8f);
        break;
    }
    // ---------------- 处决：对残血目标追加伤害 ----------------
    // 刺客的收尾技能。打满血只是普通一击，打残血最多 2.2 倍，
    // 所以它的价值在"等对手血线下来再交"，和攻速爆发形成连招。
    case SkillKind::Execute: {
        Unit* best = nullptr;
        float lowest = 2.0f;
        for (auto& up : units_) {
            Unit* u = up.get();
            if (u->team == h.team || !u->isAlive()) continue;
            if (u->kind == UnitKind::Base) continue;
            if (distance(h.pos, u->pos) > radius + u->radius) continue;
            if (u->kind == UnitKind::Hero && static_cast<Hero*>(u)->isStealthed()) continue;
            if (u->hpPct() < lowest) { lowest = u->hpPct(); best = u; }
        }
        if (best != nullptr) {
            const float mul = 1.0f + (1.0f - clampf(best->hpPct(), 0.0f, 1.0f)) * 1.2f;
            // 处决命中后短眩晕：刺客收掉残血后能从塔下安全撤出
            // 一道红色斩线，把"从哪儿斩到哪儿"画清楚
            for (int i = 0; i <= 8; ++i) {
                spawnParticles(Vec2::lerp(h.pos, best->pos, i / 8.0f), pal::RED,
                               2, 70.0f, 4.5f, 0.35f);
            }
            spawnParticles(best->pos, pal::RED, 22, 230.0f, 6.0f, 0.7f);
            shake_ = std::max(shake_, 2.5f);
            dealDamage(best, dmg * mul, &h, true, true);
            if (best->isAlive() &&
                (best->kind == UnitKind::Hero || best->kind == UnitKind::Minion)) {
                best->applyStun(0.45f);
            }
        }
        break;
    }
    // ---------------- 治疗：以自身为中心治疗友军 ----------------
    case SkillKind::Heal: {
        for (auto& up : units_) {
            Unit* u = up.get();
            if (u->team != h.team || !u->isAlive() || u->kind != UnitKind::Hero) continue;
            if (distance(h.pos, u->pos) > radius) continue;
            Hero& ally = static_cast<Hero&>(*u);
            const float before = ally.hp;
            ally.hp = std::min(ally.maxHp, ally.hp + dmg);
            ally.healGlow = 1.0f;
            if (ally.hp > before + 1.0f) {
                addHealText(ally.pos, ally.hp - before, 1.15f);
            }
        }
        // 地面上一圈扩散的绿色法阵
        for (int ring = 0; ring < 3; ++ring) {
            for (int i = 0; i < 16; ++i) {
                const float a = static_cast<float>(i) * 0.3927f + static_cast<float>(ring) * 0.2f;
                const float rr = radius * (0.35f + 0.22f * static_cast<float>(ring));
                spawnParticles(h.pos + Vec2(std::cos(a), std::sin(a)) * rr,
                               pal::NATURE, 1, 30.0f, 5.0f, 0.55f + 0.1f * static_cast<float>(ring));
            }
        }
        break;
    }
    // ---------------- 连锁闪电（霜灵）----------------
    // 瞬发：先打落点最近的敌人，再向它附近弹两次，每跳伤害 ×0.75。
    // 不做弹道，视觉用一条粒子折线把"电到了谁"画清楚，团战里也能看清跳了几个人。
    case SkillKind::ChainBolt: {
        const Vec2 hit = pickSkillPoint(h, s.range, aim);
        Vec2 cur = hit;
        std::vector<int> hitIds;
        float mul = 1.0f;
        bool any = false;
        for (int jump = 0; jump < 3; ++jump) {
            Unit* best = nullptr;
            float bestD = (jump == 0) ? radius : 150.0f;
            for (auto& up : units_) {
                Unit* u = up.get();
                if (!u->isAlive() || u->team == h.team) continue;
                if (u->kind != UnitKind::Hero && u->kind != UnitKind::Minion) continue;
                if (u->kind == UnitKind::Hero &&
                    static_cast<Hero*>(u)->isStealthed()) continue;
                if (std::find(hitIds.begin(), hitIds.end(), u->id) != hitIds.end()) continue;
                const float d = distance(cur, u->pos);
                if (d <= bestD + u->radius) { bestD = d; best = u; }
            }
            if (best == nullptr) break;
            for (int i = 0; i <= 10; ++i) {
                spawnParticles(Vec2::lerp(cur, best->pos, static_cast<float>(i) / 10.0f),
                               pal::FROST, 1, 26.0f, 4.2f, 0.28f);
            }
            spawnParticles(best->pos, pal::FROST, 12, 170.0f, 5.0f, 0.5f);
            dealDamage(best, dmg * mul, &h, true, true);
            if (s.slowAmount > 0.0f) best->applySlow(s.slowAmount, s.slowTime);
            hitIds.push_back(best->id);
            cur = best->pos;
            mul *= 0.75f;
            any = true;
        }
        if (any) shake_ = std::max(shake_, 2.2f);
        break;
    }
    // ---------------- 盾击（岩盾）----------------
    // 身周一圈伤害 + 眩晕 + 减速：坦克唯一的先手，把人钉住让队友跟上。
    case SkillKind::ShieldBash: {
        spawnParticles(h.pos, pal::GOLD, 26, 260.0f, 7.0f, 0.6f);
        for (auto& up : units_) {
            Unit* u = up.get();
            if (!u->isAlive() || u->team == h.team) continue;
            if (u->kind != UnitKind::Hero && u->kind != UnitKind::Minion) continue;
            if (distance(h.pos, u->pos) > radius + u->radius) continue;
            if (u->kind == UnitKind::Hero && static_cast<Hero*>(u)->isStealthed()) continue;
            dealDamage(u, dmg, &h, true, true);
            u->applyStun(s.duration);
            if (s.slowAmount > 0.0f) u->applySlow(s.slowAmount, s.slowTime);
        }
        shake_ = std::max(shake_, 3.5f);
        break;
    }
    // ---------------- 箭雨 ----------------
    case SkillKind::ArrowRain: {
        Zone z;
        z.pos = pickSkillPoint(h, s.range, aim);
        z.radius = radius;
        z.delay = 0.0f;
        z.duration = s.duration;
        z.total = s.duration + 0.3f;
        z.life = z.total;
        z.tickInterval = s.tickInterval;
        z.damage = dmg;
        z.team = h.team;
        z.kind = 1;
        z.slowAmount = std::max(s.slowAmount, 0.26f);   // 箭雨覆盖区里跑不快
        z.slowTime = std::max(s.slowTime, 1.1f);
        z.color = pal::NATURE;
        zones_.push_back(z);
        addSfx(Sfx::ArrowRain);
        break;
    }
    // ---------------- 潜行 ----------------
    case SkillKind::Stealth: {
        const float dur = s.duration * (boosted ? 1.25f : 1.0f);
        h.stealthTimer = std::max(h.stealthTimer, dur);
        h.moveSpeedBuffTimer = std::max(h.moveSpeedBuffTimer, dur);
        // 起步一圈烟：告诉玩家"我进隐身了"
        for (int i = 0; i < 18; ++i) {
            const float a = static_cast<float>(i) * (6.28318f / 18.0f);
            spawnParticles(Vec2(h.pos.x + std::cos(a) * h.radius,
                                h.pos.y + std::sin(a) * h.radius),
                           Color(0.62f, 0.55f, 0.92f, 0.9f), 1, 60.0f, 4.0f, 0.55f);
        }
        spawnParticles(h.pos, Color(0.45f, 0.40f, 0.78f, 0.85f), 10, 90.0f, 5.0f, 0.5f);
        addSfx(Sfx::Blink);
        break;
    }
    // ---------------- 战歌：群体护盾 + 攻速/移速 ----------------
    case SkillKind::Warcry: {
        const float amt = (s.shield + s.shieldPerLevel * static_cast<float>(std::max(0, h.skillRank[idx] - 1)) * 1.35f)
                        * (boosted ? 1.35f : 1.0f);
        const float dur = s.duration;
        for (auto& up : units_) {
            Unit* u = up.get();
            if (u == nullptr || !u->isAlive()) continue;
            if (u->kind != UnitKind::Hero || u->team != h.team) continue;
            if (u != &h && distance(u->pos, h.pos) > radius) continue;
            Hero& mate = *static_cast<Hero*>(u);
            mate.shield = std::max(mate.shield, amt);
            mate.shieldTimer = std::max(mate.shieldTimer, dur);
            mate.atkSpeedBuffTimer = std::max(mate.atkSpeedBuffTimer, dur);
            mate.moveSpeedBuffTimer = std::max(mate.moveSpeedBuffTimer, dur * 0.8f);
            spawnParticles(mate.pos, Color(1.0f, 0.86f, 0.46f, 0.9f), 8, 90.0f, 4.0f, 0.5f);
        }
        // 脚下的战歌环，让"范围"看得见（kind 3 只画不结算）
        Zone z;
        z.pos = h.pos;
        z.radius = radius;
        z.duration = 0.75f;
        z.total = 0.75f;
        z.life = 0.75f;
        z.tickInterval = 0.75f;
        z.damage = 0.0f;
        z.team = h.team;
        z.kind = 3;
        z.color = Color(1.0f, 0.84f, 0.42f, 1.0f);
        zones_.push_back(z);
        addSfx(Sfx::LevelUp);
        break;
    }
    }
    return true;
}

// -----------------------------------------------------------------------------
//  单位推进
// -----------------------------------------------------------------------------
void World::updateUnits(float dt) {
    // 单水晶：任意一座高地塔还活着就无敌（三座全拆才能打水晶）
    auto anyHighAlive = [](const std::vector<Structure*>& v) {
        for (Structure* s : v) if (s != nullptr && s->isAlive()) return true;
        return false;
    };
    const bool blueHighUp = anyHighAlive(blueHighs_);
    const bool redHighUp  = anyHighAlive(redHighs_);
    for (Structure* b : blueBases_) b->invulnerable = blueHighUp;
    for (Structure* b : redBases_)  b->invulnerable = redHighUp;

    for (auto& up : units_) {
        if (up != nullptr) up->update(*this, dt);
    }

    // 单位互相挤开，避免完全重叠导致"一个圆"的观感。
    // 5v5 场上小兵最多的时候这里是全量 O(n²) 且每对都开方；
    // 改成平方距离短路，并让英雄只跟建筑碰撞（英雄本来就不被小兵挤动），
    // 建筑列表也只收集一次，手机上每帧能省掉几千次开方。
    const size_t un = units_.size();
    std::vector<Unit*> buildings;
    buildings.reserve(8);
    for (const auto& u : units_) {
        if (u->isAlive() && (u->kind == UnitKind::Tower || u->kind == UnitKind::Base))
            buildings.push_back(u.get());
    }
    for (size_t ai = 0; ai < un; ++ai) {
        Unit* a = units_[ai].get();
        if (!a->isAlive()) continue;
        if (a->kind == UnitKind::Tower || a->kind == UnitKind::Base) continue;
        const bool aHero = (a->kind == UnitKind::Hero);

        for (Unit* b : buildings) {
            const Vec2 d = a->pos - b->pos;
            const float minD = a->radius + b->radius;
            const float distSq = d.lengthSq();
            if (distSq < minD * minD && distSq > 0.0001f) {
                const float dist = std::sqrt(distSq);
                const Vec2 n = d / dist;
                a->pos = b->pos + n * minD;
                // 正对着建筑往里走时，纯径向推回会形成"原地锁死"，
                // 补一点切向位移让它顺着建筑滑过去
                if (a->face.dot(n) < -0.55f) {
                    const Vec2 tangent = n.perp();
                    const float side = (a->face.dot(tangent) >= 0.0f) ? 1.0f : -1.0f;
                    a->pos += tangent * (side * 1.8f);
                }
            }
        }
        if (aHero) continue;   // 英雄不被小兵挤动，保证操作手感
        // 野怪（营地里的 stationary 怪）不能被人推着走：它们只在自己营地
        // 附近活动，被小兵/英雄挤开会让整片野区漂移。
        if (a->kind == UnitKind::Minion &&
            static_cast<Minion*>(a)->stationary) continue;

        for (size_t bi = 0; bi < un; ++bi) {
            Unit* b = units_[bi].get();
            if (b == a || !b->isAlive()) continue;
            if (b->kind == UnitKind::Tower || b->kind == UnitKind::Base) continue;
            const Vec2 d = a->pos - b->pos;
            const float minD = a->radius + b->radius;
            const float distSq = d.lengthSq();
            if (distSq < minD * minD && distSq > 0.0001f) {
                const float dist = std::sqrt(distSq);
                const Vec2 n = d / dist;                 // b -> a
                const float push = (minD - dist) * 0.5f;
                // 友军挡路：切向让开为主、回推为辅。以前一律沿法线回推，
                // 小兵会被前面的英雄/友军顶回原地，整波兵堆成一团推不动。
                if (a->team == b->team && a->kind == UnitKind::Minion) {
                    Vec2 t = n.perp();
                    if (a->face.dot(t) < 0.0f) t = t * -1.0f;
                    a->pos += t * (push * 0.95f) + n * (push * 0.2f);
                } else {
                    a->pos = a->pos + n * push;
                }
            }
        }
    }

    // 清理已经播完死亡动画的小兵
    units_.erase(std::remove_if(units_.begin(), units_.end(),
        [](const std::unique_ptr<Unit>& u) {
            return u->kind == UnitKind::Minion && !u->isAlive() && !u->isDying();
        }), units_.end());
}

// -----------------------------------------------------------------------------
//  弹道
// -----------------------------------------------------------------------------
void World::updateProjectiles(float dt) {
    for (auto& p : projectiles_) {
        if (!p.alive) continue;
        p.pos += p.vel * dt;
        p.life -= dt;

        p.trailTimer -= dt;
        if (p.trailTimer <= 0.0f) {
            p.trailTimer = 0.035f;
            spawnParticles(p.pos, p.color.withAlpha(0.75f), 1, 24.0f,
                           p.isSkill ? 5.0f : 3.4f, 0.26f);
        }

        if (p.life <= 0.0f ||
            p.pos.x < -60.0f || p.pos.x > world_cfg::WORLD_W + 60.0f ||
            p.pos.y < -60.0f || p.pos.y > world_cfg::WORLD_H + 60.0f) {
            p.alive = false;
            continue;
        }

        for (auto& up : units_) {
            Unit* u = up.get();
            if (!u->isAlive() || u->team == p.team) continue;
            if (u->kind == UnitKind::Base && static_cast<Structure*>(u)->invulnerable) continue;
            if (std::find(p.hitIds.begin(), p.hitIds.end(), u->id) != p.hitIds.end()) continue;

            if (distance(p.pos, u->pos) <= p.radius + u->radius) {
                // 找到施法者：远程普攻/弹道技能也要能拿金币、经验与击杀
                Unit* src = nullptr;
                if (p.ownerId != 0) {
                    for (auto& uu : units_) {
                        if (uu->id == p.ownerId) { src = uu.get(); break; }
                    }
                }
                dealDamage(u, p.damage, src, p.isSkill, true);
                if (p.trueDmg > 0.0f) dealDamage(u, p.trueDmg, src, true, false);
                if (p.slowAmount > 0.0f) u->applySlow(p.slowAmount, p.slowTime);
                spawnHitParticles(p.pos, p.color, 8, 160.0f);
                p.hitIds.push_back(u->id);
                if (!p.pierce) { p.alive = false; break; }
            }
        }
    }

    projectiles_.erase(std::remove_if(projectiles_.begin(), projectiles_.end(),
        [](const Projectile& p) { return !p.alive; }), projectiles_.end());
}

// -----------------------------------------------------------------------------
//  伤害区域
// -----------------------------------------------------------------------------
void World::updateZones(float dt) {
    for (auto& z : zones_) {
        if (!z.alive) continue;
        z.life -= dt;
        z.spin += dt * 2.4f;
        z.flash = std::max(0.0f, z.flash - dt * 3.0f);

        if (z.followOwner) {
            bool found = false;
            for (auto& up : units_) {
                if (up->id == z.ownerId && up->kind == UnitKind::Hero) {
                    if (up->isAlive()) { z.pos = up->pos; found = true; }
                    break;
                }
            }
            if (!found) { z.alive = false; continue; }
        }

        // kind 3 = 纯视觉环（战歌的范围提示），不结算伤害，只按时间淡出
        if (z.kind == 3) {
            if (z.life <= 0.0f) z.alive = false;
            continue;
        }

        const float elapsed = z.total - z.life;
        if (elapsed >= z.delay) {
            if (z.singleHit) {
                if (!z.fired) {
                    z.fired = true;
                    z.flash = 1.0f;
                    damageArea(z.pos, z.radius, z.team, z.damage, nullptr, true);
                    spawnParticles(z.pos, z.color, 34, 320.0f, 8.0f, 0.85f);
                    shake_ = std::max(shake_, 6.5f);
                }
            } else {
                z.tickTimer += dt;
                while (z.tickTimer >= z.tickInterval) {
                    z.tickTimer -= z.tickInterval;
                    z.flash = 1.0f;
                    damageArea(z.pos, z.radius, z.team, z.damage, nullptr, true);
                    spawnParticles(z.pos, z.color, 6, 190.0f, 5.5f, 0.45f);
                }
            }
        }

        if (z.life <= 0.0f) z.alive = false;
    }

    zones_.erase(std::remove_if(zones_.begin(), zones_.end(),
        [](const Zone& z) { return !z.alive; }), zones_.end());
}

void World::damageArea(const Vec2& center, float radius, int team, float damage,
                       Hero* source, bool skill) {
    for (auto& up : units_) {
        Unit* u = up.get();
        if (!u->isAlive() || u->team == team) continue;
        if (u->kind == UnitKind::Base && static_cast<Structure*>(u)->invulnerable) continue;
        if (distance(center, u->pos) <= radius + u->radius) {
            dealDamage(u, damage, source, skill, true);
        }
    }
}

// -----------------------------------------------------------------------------
//  粒子 / 飘字
// -----------------------------------------------------------------------------
void World::spawnParticles(const Vec2& p, const Color& c, int count, float speed,
                           float size, float life, float kind) {
    // 硬上限：同屏粒子超过 260 就不再生成。
    // 团战时单位重叠，粒子再多也只会把英雄糊成一团色块。
    if (particles_.size() > 260) return;

    for (int i = 0; i < count; ++i) {
        if (static_cast<int>(particles_.size()) > 900) return;
        Particle pt;
        const float ang = globalRng().range(0.0f, 6.28318f);
        const float sp = speed * globalRng().range(0.35f, 1.0f);
        pt.pos = p + Vec2::fromAngle(ang) * globalRng().range(0.0f, 8.0f);
        pt.vel = Vec2::fromAngle(ang) * sp;
        pt.maxLife = life * globalRng().range(0.7f, 1.25f);
        pt.life = pt.maxLife;
        pt.size = size * globalRng().range(0.65f, 1.2f);
        pt.kind = kind;
        pt.rot = ang;
        pt.color = c;
        particles_.push_back(pt);
    }
}

void World::spawnHitParticles(const Vec2& p, const Color& c, int count, float speed) {
    spawnParticles(p, c, count, speed, 5.0f, 0.4f);
}

void World::updateParticles(float dt) {
    for (auto& p : particles_) {
        p.life -= dt;
        p.pos += p.vel * dt;
        p.vel *= std::exp(-p.drag * dt);
    }
    particles_.erase(std::remove_if(particles_.begin(), particles_.end(),
        [](const Particle& p) { return p.life <= 0.0f; }), particles_.end());
}

void World::updateTexts(float dt) {
    for (auto& t : texts_) {
        t.life -= dt;
        t.y -= t.vy * dt;
        t.vy *= std::exp(-2.6f * dt);
    }
    texts_.erase(std::remove_if(texts_.begin(), texts_.end(),
        [](const FloatText& t) { return t.life <= 0.0f; }), texts_.end());
}

// -----------------------------------------------------------------------------
//  摄像机
// -----------------------------------------------------------------------------
// -----------------------------------------------------------------------------
//  泉水：水晶后方的独立补给区（复活、回城都落在这里）
// -----------------------------------------------------------------------------
void World::updateFountain(float dt) {
    auto applyTo = [this, dt](Hero* h, bool showText) {
        if (h == nullptr || !h->isAlive()) return;
        const Vec2 f = fountainPos(h->team);
        if (distance(h->pos, f) > world_cfg::FOUNTAIN_RADIUS) return;
        const float before = h->hp;
        h->hp = std::min(h->maxHp, h->hp +
                         h->maxHp * world_cfg::FOUNTAIN_HP_REGEN * dt);
        h->mana = std::min(h->maxMana, h->mana +
                           h->maxMana * world_cfg::FOUNTAIN_MP_REGEN * dt);
        h->healGlow = std::max(h->healGlow, 0.55f);
        if (!showText) return;
        // 泉水每秒回 11%，逐帧弹字会糊成一片：攒够 12 点、每 0.9 秒弹一条
        h->healAccum += h->hp - before;
        h->healTextCd -= dt;
        if (h->healTextCd <= 0.0f && h->healAccum >= 12.0f) {
            addHealText(h->pos, h->healAccum, 0.95f);
            h->healAccum = 0.0f;
            h->healTextCd = 0.9f;
        }
    };
    applyTo(player_, true);
    for (Hero* h : allies_) applyTo(h, false);
    for (Hero* h : enemies_) applyTo(h, false);
}

// -----------------------------------------------------------------------------
//  塔后血包：走上去就捡，回一截血与蓝，然后进冷却
//
//  规则（2026-11-14 用户确认）：
//    - 自家血包：满血不吃，留在原地等残血，避免浪费；
//    - **敌方塔下的血包也能吃**，而且满血也能吃 —— 这是"抢补给"：
//      吃掉后该血包同样进入冷却，对面短时间内也没得回。
//  塔被拆掉后，这一路的血包一起失效。
// -----------------------------------------------------------------------------
void World::updateHealPacks(float dt) {
    if (healPacks_.empty()) return;

    auto pickFor = [this](HealPack& p, Hero* h) -> bool {
        if (h == nullptr || !h->isAlive()) return false;
        if (distance(h->pos, p.pos) > world_cfg::HEAL_PACK_RADIUS) return false;
        // 自家血包才要求"不满血"；抢对面的血包满血也照吃
        const bool ownPack = (h->team == p.team);
        if (ownPack && h->hp >= h->maxHp - 0.5f) return false;
        const float beforeHp = h->hp;
        h->hp = std::min(h->maxHp, h->hp + h->maxHp * world_cfg::HEAL_PACK_HP);
        h->mana = std::min(h->maxMana, h->mana + h->maxMana * world_cfg::HEAL_PACK_MP);
        h->healGlow = 1.0f;
        addHealText(h->pos, h->hp - beforeHp, 1.2f);
        spawnParticles(p.pos, ownPack ? pal::NATURE : pal::GOLD, 22, 190.0f, 6.0f, 0.8f);
        spawnParticles(h->pos, pal::NATURE, 10, 120.0f, 4.5f, 0.6f);
        addSfx(Sfx::LevelUp);   // 拾取音效没有专门的，复用升级的清脆提示
        p.cd = world_cfg::HEAL_PACK_CD;
        return true;
    };

    // 本队优先（自家血包先给自家残血英雄），没人要再让对面来抢
    auto tryPick = [&](HealPack& p, bool myTeam) -> bool {
        if (myTeam) {
            if (pickFor(p, player_)) return true;
            for (Hero* h : allies_) { if (pickFor(p, h)) return true; }
        } else {
            for (Hero* h : enemies_) { if (pickFor(p, h)) return true; }
        }
        return false;
    };

    for (HealPack& p : healPacks_) {
        if (p.cd > 0.0f) {
            p.cd = std::max(0.0f, p.cd - dt);
            continue;
        }
        // 塔没了，这个血包也失效（不再刷新）
        Structure* tower = towerOfLane(p.team, p.lane);
        if (tower == nullptr || !tower->isAlive()) continue;

        // p.team == 0 是蓝方（本地视角的"我方"）的血包
        const bool ownIsMine = (p.team == viewTeam());
        if (tryPick(p, ownIsMine)) continue;
        tryPick(p, !ownIsMine);      // 抢对面的血包：满血也能吃
    }
}

void World::panCamera(float dx, float dy) {
    if (!camFree_) return;
    const float stageW = std::max(0.0f, world_cfg::WORLD_W - viewW_);
    camX_ = clampf(camX_ + dx, 0.0f, stageW);
    camY_ = clampf(camY_ + dy, cameraMinY(), cameraMaxY());
}

void World::centerCamera(float wx, float wy) {
    if (!camFree_) return;
    const float stageW = std::max(0.0f, world_cfg::WORLD_W - viewW_);
    camX_ = clampf(wx - viewW_ * 0.5f, 0.0f, stageW);
    camY_ = clampf(wy - viewH_ * 0.5f, cameraMinY(), cameraMaxY());
}

void World::updateCamera(float dt) {
    // 阵亡后镜头脱离英雄：停在原地看着战场，玩家可以自由拖动
    if (isPlayerDead()) {
        camFree_ = true;
        shake_ = std::max(0.0f, shake_ - dt * 22.0f);
        shakeX_ = globalRng().range(-1.0f, 1.0f) * shake_;
        shakeY_ = globalRng().range(-1.0f, 1.0f) * shake_;
        return;
    }
    camFree_ = false;

    const float focusY = (player_ != nullptr) ? player_->pos.y : world_cfg::WORLD_H * 0.5f;
    const float focusX = (player_ != nullptr) ? player_->pos.x : world_cfg::WORLD_W * 0.5f;
    // 朝移动方向做一点前瞻，竖屏下视野窄，前瞻能弥补"看不到前面"的问题。
    // 镜像视角里 face 是"视图方向"，纵向前瞻要翻回世界方向。
    const float vs = viewFlipped() ? -1.0f : 1.0f;
    const float leadY = (player_ != nullptr) ? player_->face.y * 70.0f * vs : 0.0f;
    const float leadX = (player_ != nullptr) ? player_->face.x * 80.0f * vs : 0.0f;

    const float camLo = cameraMinY();
    const float camHi = cameraMaxY();
    const float stageW = std::max(0.0f, world_cfg::WORLD_W - viewW_);

    camY_ = damp(camY_, clampf(focusY - viewCameraOffsetY() + leadY, camLo, camHi), 7.5f, dt);
    camX_ = damp(camX_, clampf(focusX - viewW_ * 0.5f + leadX, 0.0f, stageW), 6.5f, dt);

    shake_ = std::max(0.0f, shake_ - dt * 22.0f);
    shakeX_ = globalRng().range(-1.0f, 1.0f) * shake_;
    shakeY_ = globalRng().range(-1.0f, 1.0f) * shake_;
}

// 击杀结算里延迟生成的单位（主宰先锋）在帧末统一挂入，
// 保证不会在 for (auto& up : units_) 的遍历中间触发 vector 扩容。
void World::flushPendingSpawns() {
    if (pendingSpawns_.empty()) return;
    for (auto& u : pendingSpawns_) {
        if (u != nullptr) units_.push_back(std::move(u));
    }
    pendingSpawns_.clear();
}

// -----------------------------------------------------------------------------
//  主循环
// -----------------------------------------------------------------------------
void World::update(float dt) {
    // 普攻范围指示是纯 UI，客机也要跟着时间淡出
    if (atkRangeFlash_ > 0.0f) atkRangeFlash_ = std::max(0.0f, atkRangeFlash_ - dt);

    // 客机不推进模拟：位置、血量、技能冷却全部来自主机快照。
    // 这样不依赖"两端浮点完全一致"，网络抖动只会表现为短暂的延迟，不会 desync。
    if (netRole_ == NetRole::Guest) {
        // 客机不跑模拟，但仍要防一次超长帧（切后台回来）把插值直接顶到终点；
        // 同时别让这个超长帧污染"快照间隔"的统计。
        dt = clampf(dt, 0.0f, 0.1f);
        netSinceSnap_ += dt;
        netLerp(dt);
        updateTexts(dt);
        updateCamera(dt);
        buildDraw();
        buildUi();
        writeHud();
        return;
    }
    dt = clampf(dt, 0.0f, 1.0f / 30.0f);   // 掉帧保护

    if (state_ == 0) {
        // 开局倒计时：这 3 秒里战场是冻结的，给玩家一个"准备好了"的仪式感
        if (intro_ > 0.0f) {
            intro_ = std::max(0.0f, intro_ - dt);
        } else {
            gameTime_ += dt;
            if (mode_ != GameMode::Adventure) updateWaves(dt);
            updateCamps(dt);
            if (recallDone_ > 0) --recallDone_;
            updatePlayerInput(dt);
            updateHeroAI(dt);
            if (mode_ == GameMode::Adventure) updateAdventure(dt);
            updateUnits(dt);
            updateProjectiles(dt);
            updateZones(dt);
            updateFountain(dt);
            updateHealPacks(dt);
            // 被动金币：补刀差的人也能慢慢攒出装备，不至于全场裸装
            const float pg = match_cfg::PASSIVE_GOLD * dt;
            if (player_ != nullptr) player_->gold += pg;
            for (Hero* h : allies_) { if (h != nullptr) h->gold += pg; }
            for (Hero* h : enemies_) { if (h != nullptr) h->gold += pg; }
            updateAIShopping(dt);
            checkVictory();
        }
    } else {
        // 结算后仍让粒子飞完，画面不会突然定格
        stateTimer_ += dt;
        endFlash_ = std::max(0.0f, endFlash_ - dt * 1.4f);
        for (auto& p : particles_) { p.life -= dt; p.pos += p.vel * dt; }
        particles_.erase(std::remove_if(particles_.begin(), particles_.end(),
            [](const Particle& p) { return p.life <= 0.0f; }), particles_.end());
    }

    // 帧末统一挂入延迟生成的单位，此时所有 units_ 遍历都已经结束。
    flushPendingSpawns();

    updateTexts(dt);
    updateCamera(dt);
    buildDraw();
    buildUi();
    writeHud();
}

void World::checkVictory() {
    if (state_ != 0) return;

    // 冒险模式没有敌方水晶，胜利由 updateAdventure() 在清完最后一波时判定，
    // 这里只负责"守不住就输"。
    if (mode_ == GameMode::Adventure) {
        if (blueBase_ != nullptr && blueBase_->hp <= 0.0f) {
            state_ = 2;
            endFlash_ = 1.0f;
            addSfx(Sfx::Defeat);
        }
        return;
    }

    // 多路：任意一路敌方水晶被击破即胜利（红方水晶共享"基地"语义）
    Structure* redDead = nullptr;
    for (Structure* rb : redBases_) {
        if (rb->hp <= 0.0f) { redDead = rb; break; }
    }
    Structure* blueDead = nullptr;
    for (Structure* bb : blueBases_) {
        if (bb->hp <= 0.0f) { blueDead = bb; break; }
    }

    if (redDead != nullptr) {
        state_ = 1;
        endFlash_ = 1.0f;
        addSfx(Sfx::Victory);
        spawnParticles(redDead->pos, pal::GOLD, 70, 340.0f, 10.0f, 1.6f);
    } else if (blueDead != nullptr) {
        state_ = 2;
        endFlash_ = 1.0f;
        addSfx(Sfx::Defeat);
        spawnParticles(blueDead->pos, pal::RED, 70, 340.0f, 10.0f, 1.6f);
    }
}

// -----------------------------------------------------------------------------
//  目标搜索 / 伤害
// -----------------------------------------------------------------------------
Unit* World::findTarget(const Unit& self, float range, bool preferHero, bool needAttackable) {
    Unit* best = nullptr;
    float bestScore = 1e9f;

    const bool isTower = (self.kind == UnitKind::Tower);

    for (auto& up : units_) {
        Unit* u = up.get();
        if (u == &self || !u->isAlive() || u->team == self.team) continue;
        if (needAttackable && u->kind == UnitKind::Base &&
            static_cast<Structure*>(u)->invulnerable) continue;

        // 中立野怪只在自己营地附近才会被自动锁定，避免对线时误伤
        if (u->team == 2 && self.team != 2 && distance(self.pos, u->pos) > 240.0f) continue;
        // 线上小兵只打英雄 / 建筑 / 对面小兵，绝不去招惹野怪：
        // 否则兵线会被野区拖住，整条路停在野区里打狼，推进节奏完全乱掉。
        if (u->team == 2 && self.kind == UnitKind::Minion) {
            const Minion& sm = static_cast<const Minion&>(self);
            if (!sm.stationary && !sm.hunter) continue;
        }

        // 草丛隐身：距离很近才会被发现
        if (u->kind == UnitKind::Hero) {
            const Hero* hh = static_cast<const Hero*>(u);
            if (hh->isStealthed() && distance(self.pos, u->pos) > 120.0f) continue;
        }

        const float d = distance(self.pos, u->pos);
        if (d > range + u->radius) continue;

        int prio = 2;
        if (isTower) {
            prio = (u->kind == UnitKind::Minion) ? 0 : ((u->kind == UnitKind::Hero) ? 1 : 2);
        } else if (preferHero) {
            prio = (u->kind == UnitKind::Hero) ? 0 : ((u->kind == UnitKind::Minion) ? 1 : 2);
        } else {
            prio = (u->kind == UnitKind::Minion) ? 0 : ((u->kind == UnitKind::Hero) ? 1 : 2);
        }

        const float score = prio * 10000.0f + d;
        if (score < bestScore) { bestScore = score; best = u; }
    }
    return best;
}

Unit* World::findClosestHero(const Vec2& p, int enemyTeam, float range) {
    Unit* best = nullptr;
    float bestD = 1e9f;
    for (auto& up : units_) {
        Unit* u = up.get();
        if (u->kind != UnitKind::Hero || u->team != enemyTeam || !u->isAlive()) continue;
        if (static_cast<Hero*>(u)->isStealthed()) continue;
        const float d = distance(p, u->pos);
        if (d < bestD && d <= range) { bestD = d; best = u; }
    }
    return best;
}

Unit* World::findNearestEnemy(const Vec2& p, int enemyTeam, float range, bool includeStructures) {
    Unit* best = nullptr;
    float bestD = 1e9f;
    for (auto& up : units_) {
        Unit* u = up.get();
        if (u->team != enemyTeam || !u->isAlive()) continue;
        if (u->kind == UnitKind::Base) continue;                      // 水晶不作为普通目标
        if (!includeStructures && u->kind == UnitKind::Tower) continue;
        if (u->kind == UnitKind::Hero && static_cast<Hero*>(u)->isStealthed()) continue;
        const float d = distance(p, u->pos);
        if (d < bestD && d <= range) { bestD = d; best = u; }
    }
    return best;
}

void World::fireProjectile(const Vec2& from, const Vec2& to, float speed, float radius,
                            float damage, int team, const Color& color, bool isSkill,
                            int ownerId, float trueDmg, float slowAmt, float slowT) {
    Vec2 dir = (to - from).normalized();
    if (dir.lengthSq() < 0.01f) return;

    Projectile p;
    p.pos = from + dir * 12.0f;
    p.vel = dir * speed;
    p.radius = radius;
    p.damage = damage;
    p.team = team;
    p.isSkill = isSkill;
    p.ownerId = ownerId;
    p.trueDmg = trueDmg;
    p.slowAmount = slowAmt;
    p.slowTime = slowT;
    p.color = color;
    p.life = 1.4f;
    projectiles_.push_back(p);
}

bool World::isVisibleTo(const Unit& target, int viewerTeam) const {    if (target.team == viewerTeam) return true;
    if (target.kind != UnitKind::Hero) return true;
    const Hero& h = static_cast<const Hero&>(target);
    return !h.isStealthed();
}

// -----------------------------------------------------------------------------
//  视野（战争迷雾）：两个闪现的距离
//
//  视野源是「我方所有存活单位」：英雄、小兵各带 vision_cfg::RADIUS 的圈，
//  防御塔 / 水晶带略小的圈。敌方英雄、小兵、中立野怪只要落进任意一个圈，
//  就会同时出现在主画面和小地图上；圈子外面一律不画。
//
//  这里刻意只做「显示层过滤」：索敌、AI、伤害结算仍使用完整战场信息，
//  两端与单机的战斗规则不会因为视野而分叉，联机也不用改快照布局。
// -----------------------------------------------------------------------------
bool World::pointInVision(const Vec2& p, int team) const {
    const int mine = viewTeam();
    if (team == mine) return true;

    const float rHero = vision_cfg::RADIUS;
    const float rStruct = vision_cfg::STRUCTURE_RADIUS;
    for (const auto& up : units_) {
        const Unit& s = *up;
        if (!s.isAlive() || s.team != mine) continue;
        float r = 0.0f;
        switch (s.kind) {
            case UnitKind::Hero:
            case UnitKind::Minion: r = rHero;   break;
            case UnitKind::Tower:
            case UnitKind::Base:  r = rStruct; break;
            default: continue;
        }
        const float dx = s.pos.x - p.x;
        const float dy = s.pos.y - p.y;
        if (dx * dx + dy * dy <= r * r) return true;
    }
    return false;
}

bool World::unitInVision(const Unit& u) const {
    if (u.team == viewTeam()) return true;
    // 塔与水晶是固定地标，位置本来就人尽皆知，不参与迷雾
    if (u.kind == UnitKind::Tower || u.kind == UnitKind::Base) return true;
    if (!u.isAlive()) return false;
    if (!pointInVision(u.pos, u.team)) return false;

    // 草丛隐身：进了视野圈也还不够，要有我方英雄贴到很近才暴露
    if (u.kind == UnitKind::Hero && static_cast<const Hero&>(u).isStealthed()) {
        for (const auto& up : units_) {
            const Unit& s = *up;
            if (!s.isAlive() || s.team != viewTeam() ||
                s.kind != UnitKind::Hero) continue;
            if (distance(s.pos, u.pos) <= vision_cfg::STEALTH_REVEAL) return true;
        }
        return false;
    }
    return true;
}

void World::rebuildVisibility() {
    visibleCache_.resize(units_.size());
    for (size_t i = 0; i < units_.size(); ++i) {
        const Unit* u = units_[i].get();
        visibleCache_[i] = (u != nullptr && unitInVision(*u)) ? 1 : 0;
    }
}

int World::debugVisibleFoes() const {
    int n = 0;
    for (const Hero* e : enemies_) {
        if (e != nullptr && e->isAlive() && unitInVision(*e)) ++n;
    }
    return n;
}

float World::debugNearestPackDist() const {
    if (player_ == nullptr) return -1.0f;
    float best = 1e9f;
    for (const HealPack& p : healPacks_) {
        const float d = distance(player_->pos, p.pos);
        if (d < best) best = d;
    }
    return (best < 1e8f) ? best : -1.0f;
}

float World::debugNearestPackCd() const {
    if (player_ == nullptr) return -1.0f;
    float best = 1e9f, cd = -1.0f;
    for (const HealPack& p : healPacks_) {
        const float d = distance(player_->pos, p.pos);
        if (d < best) { best = d; cd = p.cd; }
    }
    return cd;
}

void World::dealDamage(Unit* target, float amount, Unit* source, bool skillDamage, bool showText) {
    if (target == nullptr || !target->isAlive() || amount <= 0.0f) return;

    // 英雄技能打不动建筑：塔和水晶只能靠普攻、小兵与召唤物推。
    // 否则法师站在塔外一套技能就能削掉半血，推塔节奏完全变味。
    if (skillDamage && source != nullptr && source->kind == UnitKind::Hero &&
        (target->kind == UnitKind::Tower || target->kind == UnitKind::Base)) {
        return;
    }
    if (target->kind == UnitKind::Base && static_cast<Structure*>(target)->invulnerable) return;
    // 干扰：己方塔短暂无敌
    if (target->kind == UnitKind::Tower && static_cast<Structure*>(target)->invulnTimer > 0.0f) return;

    // 受到伤害会打断回城引导（王者荣耀同样规则，所以回城要挑安全时机）
    if (target->kind == UnitKind::Hero) {
        static_cast<Hero*>(target)->recallChannel = 0.0f;
    }

    // 打到野怪就会把它拉进战斗
    if (target->kind == UnitKind::Minion && target->team == 2) {
        static_cast<Minion*>(target)->aggroTimer = 6.0f;
    }

    // 英雄有物理 / 法术防御：法系职业（法师、辅助）打出来算法术伤害走法防，
    // 其余算物理伤害走物防。塔、小兵、野怪没有防御属性，仍按原数值结算。
    float finalAmount = amount;
    if (target->kind == UnitKind::Hero && source != nullptr && source->kind == UnitKind::Hero) {
        const Hero& th = static_cast<const Hero&>(*target);
        const bool magic = magicRole(static_cast<const Hero&>(*source).role);
        const float def  = magic ? th.magicResist() : th.armor();
        finalAmount = amount * (def_cfg::K / (def_cfg::K + def));
    }

    const float actual = target->takeDamage(*this, finalAmount, source, skillDamage);
    if (actual <= 0.0f) return;

    // 命中积累共鸣
    if (source != nullptr && source->kind == UnitKind::Hero) {
        Hero* sh = static_cast<Hero*>(source);
        sh->damageDealt += actual;
        addResonanceFrom(*sh, skillDamage ? resonance_cfg::GAIN_ON_SKILL : resonance_cfg::GAIN_ON_HIT);

        // 狂暴：造成伤害按 22% 吸血，让它在对拼里真正"扛得住"
        if (sh->lifesteal > 0.0f && target != source) {
            const float heal = actual * sh->lifesteal;
            if (heal > 0.5f) {
                sh->hp = std::min(sh->maxHp, sh->hp + heal);
                sh->healGlow = std::max(sh->healGlow, 0.55f);
            }
        }
    }

    if (showText) {
        FloatText t;
        t.x = target->pos.x + globalRng().range(-16.0f, 16.0f);
        t.y = target->pos.y - target->radius - 14.0f;
        t.vy = 96.0f;
        t.maxLife = 0.9f;
        t.life = t.maxLife;
        t.value = std::round(actual);
        t.size = skillDamage ? 1.2f : 0.95f;
        if (target->team == viewTeam()) {
            t.r = 1.0f; t.g = 0.36f; t.b = 0.34f;      // 自己掉血：红色警示
        } else if (skillDamage) {
            t.r = pal::GOLD.r; t.g = pal::GOLD.g; t.b = pal::GOLD.b;
        } else {
            t.r = 1.0f; t.g = 1.0f; t.b = 1.0f;
        }
        t.a = 1.0f;
        t.style = 0.0f;
        texts_.push_back(t);
    }

    if (target->hp <= 0.0f) onUnitKilled(*target, source);
}

void World::addResonanceFrom(Hero& h, float v) {
    h.addResonance(*this, v);
}

void World::onUnitKilled(Unit& victim, Unit* killer) {
    victim.deathTimer = (victim.kind == UnitKind::Hero) ? 0.85f : 0.4f;

    // ---- 中立野怪：给赏金 + 增益，整座营地清空后才开始计重生 ----
    if (victim.team == 2) {
        const Minion& m = static_cast<const Minion&>(victim);
        const int ci = m.campIndex;
        const int kind = (ci >= 0 && ci < map_cfg::CAMP_COUNT) ? map_cfg::kCamps[ci].kind : 0;

        // 一个营地可能有多只（双狼 / 三猪），全清完才重生
        if (ci >= 0 && ci < map_cfg::CAMP_COUNT) {
            bool anyAlive = false;
            for (auto& up : units_) {
                if (up.get() == &victim) continue;
                if (up->kind != UnitKind::Minion || up->team != 2 || !up->isAlive()) continue;
                if (static_cast<Minion*>(up.get())->campIndex == ci) { anyAlive = true; break; }
            }
            if (!anyAlive) campRespawn_[ci] = map_cfg::kCamps[ci].respawn;
        }

        static const float kGold[11] = { 95.0f, 95.0f, 150.0f, 150.0f, 60.0f, 85.0f, 35.0f, 90.0f,
                                         240.0f, 280.0f, 70.0f };
        const float gold = kGold[(kind >= 0 && kind < 11) ? kind : 0];

        spawnParticles(victim.pos, pal::NATURE, 22, 200.0f, 6.0f, 0.75f);
        addSfx(Sfx::Death);
        if (killer != nullptr && killer->kind == UnitKind::Hero) {
            Hero* kh = static_cast<Hero*>(killer);
            kh->gainGold(*this, gold);
            kh->gainXp(*this, gold * 1.1f);
            // 不同营地给不同增益：红 buff 加攻、蓝 buff 攻速+移速、狼/鹿小幅增益
            switch (kind) {
            case 0: kh->huntBuffTimer = 30.0f; break;      // 战狼：普攻 +18%
            case 1: kh->hasteBuffTimer = 30.0f; break;     // 灵鹿：移速 +14%
            case 2:                                        // 红 buff
                kh->redBuffTimer = buff_cfg::DURATION;
                kh->recalcMaxHp();       // 战士/坦克：最大生命提升（提升的部分直接补进当前血）
                kh->recalcBonus();       // 刺客/法师：物攻与法强提升
                spawnParticles(kh->pos, pal::BLOOD, 26, 220.0f, 6.5f, 0.9f);
                break;
            case 3:                                        // 蓝 buff
                kh->blueBuffTimer = buff_cfg::DURATION;
                spawnParticles(kh->pos, pal::FROST, 26, 220.0f, 6.5f, 0.9f);
                break;
            case 4: kh->huntBuffTimer = 20.0f; break;
            case 5: kh->hasteBuffTimer = 20.0f; break;
            default: break;
            }
            spawnParticles(kh->pos, pal::GOLD, 18, 160.0f, 5.5f, 0.8f);
        }

        // ---- 播报：谁收了这片野怪 ----
        const Hero* feedKiller = (killer != nullptr && killer->kind == UnitKind::Hero)
            ? static_cast<const Hero*>(killer) : nullptr;
        if (kind == 8 || kind == 9) {
            // 暴君 / 主宰：全队增益 + 专属播报。
            // 最后一击偶尔来自防御塔 / 小兵 / 范围伤害，没有英雄击杀者；
            // 旧代码用 victim.team(=2) 当归属，整队增益和先锋会全部落空。
            // 改成按「离首领最近的存活英雄」判定归属，播报也记在他头上。
            const Hero* credit = feedKiller;
            int team = (feedKiller != nullptr) ? feedKiller->team : -1;
            if (team != 0 && team != 1) {
                float best = 1.0e30f;
                for (const auto& up : units_) {
                    if (up->kind != UnitKind::Hero || !up->isAlive()) continue;
                    const float dd = distance(up->pos, victim.pos);
                    if (dd < best) {
                        best = dd;
                        team = up->team;
                        credit = static_cast<const Hero*>(up.get());
                    }
                }
            }
            if (team != 0 && team != 1) team = 0;
            pushFeed(3, credit, nullptr, kind, static_cast<int>(gold));
            grantObjectiveBuff(team, 90.0f, (kind == 8) ? 120.0f : 150.0f);
            shake_ = std::max(shake_, 7.0f);

            // 主宰之力：击杀方每条路立刻刷一只重装先锋，把优势直接推到兵线上
            if (kind == 9) {
                for (int l = 0; l < laneCount_; ++l) {
                    const float baseY = (team == 0) ? world_cfg::BLUE_BASE_Y - 130.0f
                                                    : world_cfg::RED_BASE_Y + 130.0f;
                    auto v = std::make_unique<Minion>(team,
                        Vec2(laneCurveX(l, baseY), baseY), 0.0f);
                    v->lane = l;
                    v->maxHp = unit_cfg::MINION_HP * 4.2f;
                    v->hp = v->maxHp;
                    v->attack = unit_cfg::MINION_ATK * 2.4f;
                    v->attackRange = unit_cfg::MINION_RANGE + 20.0f;
                    v->radius = unit_cfg::MINION_RADIUS * 1.6f;
                    v->moveSpeed = unit_cfg::MINION_SPEED * 0.94f;
                    v->id = nextId_++;
                    // 这里通常正处于 units_ 的遍历中间（近战普攻 / 弹道 / AOE
                    // 触发的最后一击），直接 push_back 会让 range-for 的
                    // begin/end 全部失效。先攒起来，帧末统一挂进世界。
                    pendingSpawns_.push_back(std::move(v));
                }
                addSfx(Sfx::Victory);
            }
        // 普通野怪（战狼/灵鹿/红蓝 buff/双狼/蜥蜴/三猪/河道蟹/石甲虫）不再占用
        // 顶部播报：一局几十次播报会把英雄击杀和暴君消息挤掉，看起来像刷屏。
        // 金币飘字已经足够告诉玩家"这波野怪值多少钱"，暴君 / 主宰仍保留播报。
        }
        return;
    }

    switch (victim.kind) {
    case UnitKind::Minion: {
        spawnParticles(victim.pos, teamColor(victim.team), 9, 130.0f, 4.6f, 0.5f);
        addSfx(Sfx::Death);
        if (killer != nullptr && killer->kind == UnitKind::Hero) {
            Hero* kh = static_cast<Hero*>(killer);
            kh->gainGold(*this, match_cfg::MINION_GOLD);
            kh->gainXp(*this, match_cfg::MINION_XP);
            // 闯关的怪额外给经验：12 关打下来要能升到 8 级左右，
            // 不然技能解锁不全、越打越吃力。
            if (static_cast<const Minion&>(victim).hunter) {
                kh->gainXp(*this, match_cfg::MINION_XP * 1.2f);
            }
        }
        // 附近友方英雄分享经验 + 部分金币，避免"抢不到最后一刀就彻底没经济"，
        // 不然装备商店买不起，整局都在攒第一件装备。
        for (auto& up : units_) {
            if (up->kind != UnitKind::Hero) continue;
            Hero* h = static_cast<Hero*>(up.get());
            if (h->team == victim.team || !h->isAlive()) continue;
            if (distance(h->pos, victim.pos) < match_cfg::XP_SHARE_RANGE) {
                h->gainXp(*this, match_cfg::MINION_XP * 0.4f);
                if (h != killer) h->gainGold(*this, match_cfg::MINION_GOLD * 0.40f);
            }
        }
        break;
    }
    case UnitKind::Hero: {
        Hero& h = static_cast<Hero&>(victim);
        ++h.deaths;
        h.respawnTimer = match_cfg::RESPAWN_BASE + match_cfg::RESPAWN_PER_LV * h.level;
        h.shield = 0.0f;
        h.shieldTimer = 0.0f;
        h.resonance *= 0.4f;
        spawnParticles(h.pos, teamColor(h.team), 44, 280.0f, 8.0f, 1.1f);
        shake_ = std::max(shake_, 8.0f);
        addSfx(Sfx::Death);
        // 赏金：拿多少取决于"被击杀者现在值多少钱"，而不是固定 200。
        // 一个被反复击杀的人赏金会一路掉到 60，击杀者连杀则自己涨到 380，
        // 这样优势方滚雪球会变慢，劣势方翻盘有收益。
        const float reward = clampf(h.bounty, match_cfg::BOUNTY_MIN, match_cfg::BOUNTY_MAX);
        if (killer != nullptr && killer->kind == UnitKind::Hero) {
            Hero* kh = static_cast<Hero*>(killer);
            ++kh->kills;
            kh->gainGold(*this, reward);
            kh->gainXp(*this, 130.0f);
            addResonanceFrom(*kh, resonance_cfg::GAIN_ON_KILL);
            // 自己越杀越值钱（给对面一个"终结他"的理由）
            kh->bounty = std::min(match_cfg::BOUNTY_MAX,
                                  kh->bounty + match_cfg::BOUNTY_STEP_UP);
        }
        // 被击杀者下一次的赏金递减；死了很多次就固定在保底值
        h.bounty = std::max(match_cfg::BOUNTY_MIN, h.bounty * match_cfg::BOUNTY_DECAY);
        // 顶部播报：谁击杀了谁（被塔 / 小兵打死时也播，只是没有击杀者）
        pushFeed(1, (killer != nullptr && killer->kind == UnitKind::Hero)
                        ? static_cast<const Hero*>(killer) : nullptr,
                 &h, -1, static_cast<int>(reward));
        // 助攻：击杀者以外、在 820 范围内且在世的同队英雄各记一次，
        // 并分到一半金币（和王者荣耀一样，参团就有经济），进账同样会弹飘字。
        for (auto& up : units_) {
            if (up->kind != UnitKind::Hero) continue;
            Hero* a = static_cast<Hero*>(up.get());
            if (a->team == h.team || !a->isAlive() || a == killer) continue;
            if (distance(a->pos, h.pos) < 820.0f) {
                ++a->assists;
                a->gainGold(*this, match_cfg::ASSIST_GOLD);
            }
        }
        break;
    }
    case UnitKind::Tower: {
        spawnParticles(victim.pos, teamColor(victim.team), 60, 300.0f, 9.0f, 1.3f);
        shake_ = std::max(shake_, 10.0f);
        addSfx(Sfx::Ultimate);
        // 推塔计数（经济面板用）：被打爆的是红塔就算蓝方推掉一座
        if (victim.team == 1) ++blueTowersDown_;
        else                  ++redTowersDown_;
        // 破塔奖金：击杀者与队友各得一份
        for (auto& up : units_) {
            if (up->kind != UnitKind::Hero) continue;
            Hero* h = static_cast<Hero*>(up.get());
            if (h->team == victim.team || !h->isAlive()) continue;
            h->gainGold(*this, match_cfg::TOWER_GOLD);
        }
        break;
    }
    case UnitKind::Base: {
        spawnParticles(victim.pos, pal::GOLD, 90, 380.0f, 11.0f, 1.8f);
        shake_ = std::max(shake_, 14.0f);
        state_ = (victim.team == 1) ? 1 : 2;
        endFlash_ = 1.0f;
        stateTimer_ = 0.0f;
        addSfx(state_ == 1 ? Sfx::Victory : Sfx::Defeat);
        break;
    }
    }
}

// -----------------------------------------------------------------------------
//  几何辅助
// -----------------------------------------------------------------------------
Vec2 World::laneTarget(int team, float laneOffset) const {
    // 兼容旧调用：默认走中路（lane 1）
    return laneTargetLane(team, 1, laneOffset);
}

// 该路在纵坐标 y 处的中心 x。
// 边路是一条“从泉水出去先外拐、中段贴边、到对面再收回”的弯道，中路始终是直线。
float World::laneCurveX(int lane, float y) const {
    if (laneCount_ <= 0) return world_cfg::LANE_CENTER_X;
    if (lane < 0) lane = 0;
    if (lane >= laneCount_) lane = laneCount_ - 1;

    const float base = laneCenterX_[lane];
    // 单路 / 中路：没有弯道
    if (laneAmp_ <= 0.01f) return base;
    if (std::fabs(base - world_cfg::LANE_CENTER_X) < 1.0f) return base;

    // t：0 = 红方基地，1 = 蓝方基地
    const float t = clampf((y - world_cfg::RED_BASE_Y) /
                           (world_cfg::BLUE_BASE_Y - world_cfg::RED_BASE_Y), 0.0f, 1.0f);

    // 三角波外扩：基地处 0，河道处最大。
    // a 是“离河道有多远”的归一化距离（0 = 河道，1 = 任一端基地）。
    float a = std::fabs(2.0f * t - 1.0f);
    // 河道拐点做个圆角，否则路在这里会是一个硬折角，看着像贴图错位
    if (a < lane_cfg::BEND_ROUND) {
        const float u = a / lane_cfg::BEND_ROUND;
        a = lane_cfg::BEND_ROUND * u * u * (3.0f - 2.0f * u);
    }
    const float f = 1.0f - a;

    const float dir = (base < world_cfg::LANE_CENTER_X) ? -1.0f : 1.0f;   // 左路往外=更小
    return base + dir * laneAmp_ * f;
}

Vec2 World::laneWaypoint(int team, int lane, const Vec2& from,
                         float laneOffset, float lookahead) const {
    // 朝敌方方向看一段距离；走到对面基地附近就夹住，别把目标点算出地图
    const float dirY = (team == 0) ? -1.0f : 1.0f;
    float ty = from.y + dirY * lookahead;
    ty = clampf(ty, world_cfg::RED_BASE_Y + 150.0f, world_cfg::BLUE_BASE_Y - 150.0f);
    return Vec2(laneCurveX(lane, ty) + laneOffset, ty);
}

Vec2 World::laneTargetLane(int team, int lane, float laneOffset) const {
    if (lane < 0) lane = 0;
    if (lane >= laneCount_) lane = laneCount_ - 1;
    if (team == 0) {
        const float y = world_cfg::RED_BASE_Y + 170.0f;
        return Vec2(laneCurveX(lane, y) + laneOffset, y);
    }
    const float y = world_cfg::BLUE_BASE_Y - 170.0f;
    return Vec2(laneCurveX(lane, y) + laneOffset, y);
}

int World::laneForIndex(int i) const {
    if (laneCount_ <= 0) return 0;
    return i % laneCount_;
}

bool World::pointInBush(const Vec2& p) const {
    for (int i = 0; i < map_cfg::BUSH_COUNT; ++i) {
        const map_cfg::BushDef& b = map_cfg::kBushes[i];
        const float dx = (p.x - b.x) / b.rx;
        const float dy = (p.y - b.y) / b.ry;
        if (dx * dx + dy * dy <= 1.0f) return true;
    }
    return false;
}

// -----------------------------------------------------------------------------
//  可穿越墙体：圆形单位 vs 轴对齐矩形，沿最近点法线推出去
//  只有普通行走会调用；冲刺 / 瞬移 / 闪现直接改坐标，能穿过去
// -----------------------------------------------------------------------------
void World::resolveWalls(Vec2& p, float radius) const {
    for (int i = 0; i < map_cfg::WALL_COUNT; ++i) {
        if (!wallActive_[i]) continue;
        const map_cfg::WallDef& wl = map_cfg::kWalls[i];
        const float cx = clampf(p.x, wl.x, wl.x + wl.w);
        const float cy = clampf(p.y, wl.y, wl.y + wl.h);
        Vec2 d(p.x - cx, p.y - cy);
        const float dist = d.length();
        if (dist >= radius) continue;

        if (dist < 0.001f) {
            // 圆心已经在矩形里：往最近的那条边推出去
            const float left  = p.x - wl.x;
            const float right = wl.x + wl.w - p.x;
            const float top   = p.y - wl.y;
            const float bot   = wl.y + wl.h - p.y;
            const float m = std::min(std::min(left, right), std::min(top, bot));
            if (m == left)       p.x = wl.x - radius;
            else if (m == right) p.x = wl.x + wl.w + radius;
            else if (m == top)   p.y = wl.y - radius;
            else                 p.y = wl.y + wl.h + radius;
            continue;
        }
        const Vec2 n = d / dist;
        p = Vec2(cx, cy) + n * radius;
    }
}

Vec2 World::minionAvoid(const Unit& self, const Vec2& dir, float look) const {
    Vec2 push(0.0f, 0.0f);
    const Vec2 perp(-dir.y, dir.x);
    const float reach = self.radius + 8.0f;
    for (const auto& up : units_) {
        const Unit* o = up.get();
        if (o == &self || !o->isAlive() || o->team != self.team) continue;
        if (o->kind != UnitKind::Hero && o->kind != UnitKind::Minion) continue;
        const Vec2 rel = o->pos - self.pos;
        const float fwd = rel.dot(dir);
        if (fwd <= 1.0f || fwd > look) continue;
        const float side = rel.dot(perp);
        const float clear = reach + o->radius - std::fabs(side);
        if (clear <= 0.0f) continue;
        // 越正对着、越近，让得越多；往挡路者的另一侧滑
        const float weight = clear / (reach + o->radius);
        const float s = (side > 0.0f) ? -1.0f : 1.0f;
        push += perp * (s * weight);
    }
    const float len = push.length();
    if (len < 0.001f) return Vec2(0.0f, 0.0f);
    return push / std::max(1.0f, len);
}

bool World::pointInWall(const Vec2& p) const {
    for (int i = 0; i < map_cfg::WALL_COUNT; ++i) {
        if (!wallActive_[i]) continue;
        const map_cfg::WallDef& wl = map_cfg::kWalls[i];
        if (p.x >= wl.x && p.x <= wl.x + wl.w && p.y >= wl.y && p.y <= wl.y + wl.h) return true;
    }
    return false;
}

// -----------------------------------------------------------------------------
//  金币飘字：击杀 / 助攻 / 补刀 / 野怪 / 推塔的所有收入都汇到这里。
//  只弹给本机玩家（AI 满屏冒金币会糊成一片），每秒 1.6 的被动收入
//  因为低于 GOLD_TEXT_MIN 被自然过滤，不需要为它单独开特例。
// -----------------------------------------------------------------------------
void World::addGoldText(const Vec2& p, float amount) {
    if (amount < match_cfg::GOLD_TEXT_MIN) return;

    // 比伤害数字（pos.y - radius - 14 ≈ -44）再高一截，两类飘字不会叠成一行。
    // 合并判断必须扣掉这个偏移，否则 |t.y - p.y| ≈ 76 恒大于阈值，
    // 连续进账永远合并不了（击杀主宰的 280 + 150 会弹两行）。
    static constexpr float kGoldYOffset = 76.0f;

    // 连续进账合并成一条：一波兵 / 清野 / 团战助攻会在半秒内连发
    // 好几笔，各弹一个 +34 会叠成一串看不清的数字。已经快淡出的那条
    // 不续命，避免数字一直跳个不停。
    for (FloatText& t : texts_) {
        if (t.style != 2.0f || t.life <= 0.0f) continue;
        if (t.life < t.maxLife * 0.45f) continue;
        if (std::fabs(t.x - p.x) > 130.0f ||
            std::fabs(t.y - (p.y - kGoldYOffset)) > 70.0f) continue;
        t.value += std::round(amount);
        t.life = t.maxLife;
        return;
    }

    if (texts_.size() >= 64) return;              // 一波团战别把飘字刷满屏
    FloatText t;
    t.x = p.x + globalRng().range(-24.0f, 24.0f);
    t.y = p.y - kGoldYOffset + globalRng().range(-8.0f, 8.0f);
    t.vy = 40.0f;
    // 用户要求金币数字多停一会儿：从 1.15 秒延长到 2.2 秒，
    // 上浮速度同步调慢，避免数字跑得太快看不见。
    t.maxLife = 2.2f;
    t.life = t.maxLife;
    t.value = std::round(amount);
    t.size = 1.15f;
    t.r = pal::GOLD.r; t.g = pal::GOLD.g; t.b = pal::GOLD.b;
    t.a = 1.0f;
    t.style = 2.0f;        // 前端 / 原生端按样式显示 "+N 金"
    texts_.push_back(t);
}

// 绿色治疗数字：和金币飘字同一套合并规则（半秒内连着回血只弹一条），
// 但高度略低、颜色用自然绿，玩家一眼能分清"回血"和"掉血/进账"。
void World::addHealText(const Vec2& p, float amount, float size) {
    if (amount < 2.0f) return;
    static constexpr float kHealYOffset = 58.0f;
    for (FloatText& t : texts_) {
        if (t.style != 1.0f || t.life <= 0.0f) continue;
        if (t.life < t.maxLife * 0.45f) continue;
        if (std::fabs(t.x - p.x) > 120.0f ||
            std::fabs(t.y - (p.y - kHealYOffset)) > 60.0f) continue;
        t.value += std::round(amount);
        t.life = t.maxLife;
        return;
    }
    if (texts_.size() >= 64) return;
    FloatText t;
    t.x = p.x + globalRng().range(-12.0f, 12.0f);
    t.y = p.y - kHealYOffset + globalRng().range(-6.0f, 6.0f);
    t.vy = 54.0f;
    t.maxLife = 1.5f;
    t.life = t.maxLife;
    t.value = std::round(amount);
    t.size = size;
    t.r = pal::NATURE.r; t.g = pal::NATURE.g; t.b = pal::NATURE.b;
    t.a = 1.0f;
    t.style = 1.0f;          // 治疗样式：前端 / 原生端显示绿色 "+N"
    texts_.push_back(t);
}

Vec2 World::fountainPos(int team) const {
    const float y = (team == 0)
        ? world_cfg::BLUE_BASE_Y + match_cfg::FOUNTAIN_OFFSET
        : world_cfg::RED_BASE_Y - match_cfg::FOUNTAIN_OFFSET;
    return Vec2(world_cfg::LANE_CENTER_X, y);
}

// -----------------------------------------------------------------------------
//  顶部播报：只存"最新一条 + 序号"，前端按序号去重，wasm 里不维护字符串
// -----------------------------------------------------------------------------
void World::pushFeed(int type, const Hero* actor, const Hero* victim, int camp, int value) {
    feed_.type       = type;
    feed_.actor      = (actor != nullptr)  ? static_cast<int>(actor->role)  : -1;
    feed_.actorTeam  = (actor != nullptr)  ? actor->team : 0;
    feed_.victim     = (victim != nullptr) ? static_cast<int>(victim->role) : -1;
    feed_.victimTeam = (victim != nullptr) ? victim->team : 1;
    feed_.camp       = camp;
    feed_.value      = value;
    ++feedSeq_;
}

// 击杀暴君 / 主宰：全队赏金 + 90 秒输出增益（Hero::damageMul 里生效）
void World::grantObjectiveBuff(int team, float seconds, float gold) {
    auto buff = [&](Hero* h) {
        if (h == nullptr || h->team != team) return;
        h->objectiveBuffTimer = std::max(h->objectiveBuffTimer, seconds);
        // 必须走统一的金币入口：直接改 gold 主机玩家看不到 +120/+150 飘字，
        // 而客机是靠快照里的金币增量补飘字，两端表现会分叉。
        h->gainGold(*this, gold);
        h->healGlow = std::max(h->healGlow, 0.8f);
        spawnParticles(h->pos, pal::GOLD, 14, 150.0f, 5.0f, 0.8f);
    };
    buff(player_);
    for (Hero* h : allies_)  buff(h);
    for (Hero* h : enemies_) buff(h);
}

float World::debugTargetKind(int mode) {
    if (player_ == nullptr || !player_->isAlive()) return -1.0f;
    Unit* u = findTargetMode(*player_, player_->attackRange, mode);
    return (u == nullptr) ? -1.0f : static_cast<float>(static_cast<int>(u->kind));
}

// 回归专用：按真实结算路径击杀英雄，然后可以立刻复活继续测。
// 不做任何"直接加钱"的捷径，否则测不到赏金递减这类结算逻辑。
void World::debugKillHero(int index, bool revive) {
    if (index < 0) return;
    Hero* target = nullptr;
    if (index == 0) {
        target = player_;
    } else {
        const int a = index - 1;
        if (a < static_cast<int>(allies_.size())) target = allies_[a];
        else {
            const int j = a - static_cast<int>(allies_.size());
            if (j >= 0 && j < static_cast<int>(enemies_.size())) target = enemies_[j];
        }
    }
    if (target == nullptr || !target->isAlive()) return;
    target->hp = 0.0f;
    onUnitKilled(*target, player_);
    if (revive) target->respawn(*this);
}

bool World::campAvailable(int index) const {
    if (index < 0 || index >= map_cfg::CAMP_COUNT) return false;
    if (!campActive_[index]) return false;
    return campRespawn_[index] <= 0.0f;
}

Structure* World::towerOf(int team) const { return team == 0 ? blueTower_ : redTower_; }

Structure* World::towerOfLane(int team, int lane) const {
    const std::vector<Structure*>& v = (team == 0) ? blueTowers_ : redTowers_;
    if (v.empty()) return nullptr;
    if (lane < 0) lane = 0;
    if (lane >= static_cast<int>(v.size())) lane = static_cast<int>(v.size()) - 1;
    return v[lane];
}
Structure* World::baseOf(int team) const  { return team == 0 ? blueBase_ : redBase_; }

// -----------------------------------------------------------------------------
//  HUD 输出
// -----------------------------------------------------------------------------
void World::writeHud() {
    for (int i = 0; i < HUD_SIZE; ++i) hud_[i] = 0.0f;

    if (player_ != nullptr) {
        hud_[HUD_HERO_HP]        = player_->hp;
        hud_[HUD_HERO_MAX_HP]    = player_->maxHp;
        hud_[HUD_HERO_LEVEL]     = static_cast<float>(player_->level);
        hud_[HUD_HERO_XP]        = player_->xp;
        hud_[HUD_XP_NEED]        = player_->xpNeeded();
        hud_[HUD_GOLD]           = player_->gold;
        hud_[HUD_RESONANCE]      = player_->resonance;
        for (int i = 0; i < 3; ++i) {
            const int rank = std::max(1, player_->skillRank[i]);
            const float rankSteps = static_cast<float>(rank - 1);
            hud_[HUD_CD0 + i]    = player_->skillCd[i];
            // 蓝 buff 的冷却缩减 + 技能等级缩减都体现在"上限"上，圆环进度才准确
            hud_[HUD_CDMAX0 + i] = skillDef(playerRole_, i).cooldown
                                 * (1.0f - player_->cdr())
                                 * (1.0f - mana_cfg::COOLDOWN_PER_RANK * rankSteps);
            hud_[HUD_UNLOCK0 + i] = player_->skillUnlocked(i) ? 1.0f : 0.0f;
            hud_[HUD_SKILL_RANK0 + i] = static_cast<float>(player_->skillRank[i]);
            if (player_->canUpgradeSkill(i)) {
                hud_[HUD_CAN_UPGRADE] += (1 << i);
            }
        }
        hud_[HUD_SKILL_POINTS] = static_cast<float>(player_->skillPoints);
        hud_[HUD_MANA]      = player_->mana;
        hud_[HUD_MANA_MAX]  = player_->maxMana;
        hud_[HUD_BLUE_BUFF] = player_->blueBuffTimer;
        hud_[HUD_RED_BUFF]  = player_->redBuffTimer;
        hud_[HUD_PHYS]      = player_->physBonus;
        hud_[HUD_MAGIC]     = player_->magicBonus;
        for (int i = 0; i < item_cfg::COUNT; ++i) {
            hud_[HUD_ITEM0 + i] = static_cast<float>(player_->items[i]);
        }
        hud_[HUD_ITEM_LEVEL] = static_cast<float>(player_->itemCount);
        hud_[HUD_SHIELD]      = player_->shield;
        hud_[HUD_ATK_BUFF]    = player_->atkSpeedBuffTimer;
        hud_[HUD_MOVE_BUFF]   = player_->moveSpeedBuffTimer;
        hud_[HUD_RESPAWN]     = std::max(0.0f, player_->respawnTimer);
        hud_[HUD_PLAYER_ALIVE] = player_->isAlive() ? 1.0f : 0.0f;
        hud_[HUD_KILLS]       = static_cast<float>(player_->kills);
        hud_[HUD_DEATHS]      = static_cast<float>(player_->deaths);
        hud_[HUD_STEALTH]     = player_->isStealthed() ? 1.0f : 0.0f;
    }

    if (enemy_ != nullptr) {
        hud_[HUD_ENEMY_HP]      = enemy_->hp;
        hud_[HUD_ENEMY_MAX_HP]  = enemy_->maxHp;
        hud_[HUD_ENEMY_LEVEL]   = static_cast<float>(enemy_->level);
        hud_[HUD_ENEMY_ROLE]    = static_cast<float>(static_cast<int>(enemy_->role));
        hud_[HUD_ENEMY_ALIVE]   = enemy_->isAlive() ? 1.0f : 0.0f;
        hud_[HUD_ENEMY_RESPAWN] = std::max(0.0f, enemy_->respawnTimer);
        hud_[HUD_ENEMY_STEALTH] = enemy_->isStealthed() ? 1.0f : 0.0f;
        hud_[HUD_ENEMY_KILLS]   = static_cast<float>(enemy_->kills);
    }

    // 建筑血条：多路时聚合所有塔/水晶的总血量，顶部一条血条代表整体防御
    {
        float btHp = 0.0f, btMax = 0.0f;
        for (Structure* t : blueTowers_) { btHp += std::max(0.0f, t->hp); btMax += t->maxHp; }
        for (Structure* t : blueHighs_)  { btHp += std::max(0.0f, t->hp); btMax += t->maxHp; }
        if (btMax > 0.0f) { hud_[HUD_BLUE_TOWER_HP] = btHp; hud_[HUD_BLUE_TOWER_MAX] = btMax; }

        float rtHp = 0.0f, rtMax = 0.0f;
        for (Structure* t : redTowers_) { rtHp += std::max(0.0f, t->hp); rtMax += t->maxHp; }
        for (Structure* t : redHighs_)  { rtHp += std::max(0.0f, t->hp); rtMax += t->maxHp; }
        if (rtMax > 0.0f) { hud_[HUD_RED_TOWER_HP] = rtHp; hud_[HUD_RED_TOWER_MAX] = rtMax; }

        float bbHp = 0.0f, bbMax = 0.0f;
        for (Structure* b : blueBases_) { bbHp += std::max(0.0f, b->hp); bbMax += b->maxHp; }
        if (bbMax > 0.0f) { hud_[HUD_BLUE_BASE_HP] = bbHp; hud_[HUD_BLUE_BASE_MAX] = bbMax; }

        float rbHp = 0.0f, rbMax = 0.0f;
        for (Structure* b : redBases_) { rbHp += std::max(0.0f, b->hp); rbMax += b->maxHp; }
        if (rbMax > 0.0f) { hud_[HUD_RED_BASE_HP] = rbHp; hud_[HUD_RED_BASE_MAX] = rbMax; }
    }

    hud_[HUD_TIME]       = gameTime_;
    hud_[HUD_STATE]      = static_cast<float>(state_);
    // 绘制指令已经映射到「视图坐标系」，摄像机也必须是视图坐标，
    // 否则红方镜像视角会整体偏移一整块地图（表现为画面空一块）。
    hud_[HUD_CAMERA_Y]   = viewFlipped() ? (world_cfg::WORLD_H - camY_ - viewH_) : camY_;
    hud_[HUD_WAVE_CD]    = std::max(0.0f, waveTimer_);
    hud_[HUD_WAVE_INDEX] = static_cast<float>(waveIndex_);
    hud_[HUD_SHAKE]      = shake_;
    hud_[HUD_END_FLASH]  = endFlash_;
    hud_[HUD_PLAYER_ROLE] = static_cast<float>(static_cast<int>(playerRole_));
    hud_[HUD_GAME_TIME]  = gameTime_;
    hud_[HUD_DAMAGE]     = (player_ != nullptr) ? player_->damageDealt : 0.0f;
    hud_[HUD_CAMERA_X]   = viewFlipped() ? (world_cfg::WORLD_W - camX_ - viewW_) : camX_;
    hud_[HUD_HUNT_BUFF]  = (player_ != nullptr) ? player_->huntBuffTimer : 0.0f;
    hud_[HUD_HASTE_BUFF] = (player_ != nullptr) ? player_->hasteBuffTimer : 0.0f;
    hud_[HUD_INTRO]      = intro_;

    hud_[HUD_HEAL_CD]     = (player_ != nullptr) ? player_->healCd : 0.0f;
    hud_[HUD_HEAL_CDMAX]  = (player_ != nullptr) ? player_->healCdMax : 60.0f;
    hud_[HUD_RECALL_CD]   = (player_ != nullptr) ? player_->recallCd : 0.0f;
    hud_[HUD_RECALL_CDMAX] = (player_ != nullptr) ? player_->recallCdMax : 20.0f;
    hud_[HUD_RECALLING]   = (player_ != nullptr) ? player_->recallChannel : 0.0f;
    hud_[HUD_RECALL_T]    = (player_ != nullptr) ? player_->recallTotal : 4.0f;
    hud_[HUD_RECALL_DONE] = static_cast<float>(recallDone_);
    hud_[HUD_TARGET_MODE] = static_cast<float>(targetMode());
    hud_[HUD_ITEM_LEVEL]  = (player_ != nullptr) ? static_cast<float>(player_->itemLevel) : 0.0f;
    hud_[HUD_ENEMY_ITEM_LEVEL] = (enemy_ != nullptr) ? static_cast<float>(enemy_->itemLevel) : 0.0f;
    hud_[HUD_KILLS_TOTAL]   = (player_ != nullptr) ? static_cast<float>(player_->kills) : 0.0f;

    // ---- 模式与队伍 ----
    hud_[HUD_MODE]        = static_cast<float>(static_cast<int>(mode_));
    hud_[HUD_TEAM_SIZE]   = static_cast<float>(teamSize_);
    hud_[HUD_ALLY_COUNT]  = static_cast<float>(allies_.size());
    hud_[HUD_ENEMY_COUNT] = static_cast<float>(enemies_.size());

    hud_[HUD_WAVE_NO]     = static_cast<float>(advWave_);
    hud_[HUD_WAVE_TOTAL]  = static_cast<float>(advWaveTotal_);
    hud_[HUD_ADV_STATE]   = static_cast<float>(advState_);
    hud_[HUD_ADV_TIMER]   = advTimer_;
    hud_[HUD_BOSS_HP]     = advBossHp_;
    hud_[HUD_BOSS_MAX]    = advBossMax_;

    // ---- 顶部播报 ----
    hud_[HUD_FEED_SEQ]         = static_cast<float>(feedSeq_);
    hud_[HUD_FEED_TYPE]        = static_cast<float>(feed_.type);
    hud_[HUD_FEED_ACTOR]       = static_cast<float>(feed_.actor);
    hud_[HUD_FEED_ACTOR_TEAM]  = static_cast<float>(feed_.actorTeam);
    hud_[HUD_FEED_VICTIM]      = static_cast<float>(feed_.victim);
    hud_[HUD_FEED_VICTIM_TEAM] = static_cast<float>(feed_.victimTeam);
    hud_[HUD_FEED_CAMP]        = static_cast<float>(feed_.camp);
    hud_[HUD_FEED_VALUE]       = static_cast<float>(feed_.value);
    hud_[HUD_OBJECTIVE_BUFF]   = (player_ != nullptr) ? player_->objectiveBuffTimer : 0.0f;

    // 暴君 / 主宰刷新倒计时：客机不跑 updateCamps，读快照尾部下发的那份。
    // 0 表示"正在场上"，1v1 / 冒险没有河道营地，也自然恒为 0。
    auto objectiveCdForHud = [this](int kind) -> float {
        for (int i = 0; i < map_cfg::CAMP_COUNT; ++i) {
            if (campActive_[i] && map_cfg::kCamps[i].kind == kind) return campRespawn_[i];
        }
        return 0.0f;
    };
    hud_[HUD_TYRANT_CD]  = (netRole_ == NetRole::Guest) ? netTyrantCd_  : objectiveCdForHud(8);
    hud_[HUD_OVERLORD_CD] = (netRole_ == NetRole::Guest) ? netOverlordCd_ : objectiveCdForHud(9);

    // 最近一个己方塔后血包的冷却，供 UI / 自检读取
    float ownPackCd = 0.0f;
    if (player_ != nullptr) {
        float best = 1.0e30f;
        for (const HealPack& p : healPacks_) {
            if (p.team != player_->team) continue;
            const float dd = distance(p.pos, player_->pos);
            if (dd < best) { best = dd; ownPackCd = p.cd; }
        }
    }
    hud_[HUD_PACK_CD] = ownPackCd;

    // 队友：最多 4 个（5v5 里除自己以外的 4 个）
    for (int i = 0; i < 4; ++i) {
        const int b = HUD_ALLY0_HP + i * 5;
        if (i < static_cast<int>(allies_.size()) && allies_[i] != nullptr) {
            const Hero& a = *allies_[i];
            hud_[b + 0] = a.hp;
            hud_[b + 1] = a.maxHp;
            hud_[b + 2] = static_cast<float>(a.level);
            hud_[b + 3] = a.isAlive() ? 1.0f : 0.0f;
            hud_[b + 4] = static_cast<float>(static_cast<int>(a.role));
        } else {
            for (int k = 0; k < 5; ++k) hud_[b + k] = 0.0f;
        }
    }

    // 敌方英雄：5 组，小地图与人数提示用
    for (int i = 0; i < 5; ++i) {
        const int b = HUD_FOE0_HP + i * 5;
        if (i < static_cast<int>(enemies_.size()) && enemies_[i] != nullptr) {
            const Hero& e = *enemies_[i];
            hud_[b + 0] = e.hp;
            hud_[b + 1] = e.maxHp;
            hud_[b + 2] = static_cast<float>(e.level);
            hud_[b + 3] = e.isAlive() ? 1.0f : 0.0f;
            hud_[b + 4] = static_cast<float>(static_cast<int>(e.role));
        } else {
            for (int k = 0; k < 5; ++k) hud_[b + k] = 0.0f;
        }
    }

    // ---- 召唤师技能 ----
    if (player_ != nullptr) {
        hud_[HUD_SUM_ID]    = static_cast<float>(player_->summonId);
        hud_[HUD_SUM_CD]    = player_->summonCd;
        hud_[HUD_SUM_CDMAX] = (player_->summonCdMax > 0.0f) ? player_->summonCdMax
                                                           : summonDef(SUMMON_DEFAULT).cooldown;
    }

    // ---- 对战数据（经济面板）----
    hud_[HUD_BLUE_TOWER_DOWN] = static_cast<float>(blueTowersDown_);
    hud_[HUD_RED_TOWER_DOWN]  = static_cast<float>(redTowersDown_);

    // 我方 5 组：0 号是玩家自己，1..4 是队友
    for (int i = 0; i < 5; ++i) {
        const int b = HUD_STAT_ALLY0 + i * 6;
        const Hero* h = nullptr;
        if (i == 0) h = player_;
        else if (i - 1 < static_cast<int>(allies_.size())) h = allies_[i - 1];
        if (h == nullptr) continue;
        hud_[b + 0] = h->gold;
        hud_[b + 1] = static_cast<float>(h->kills);
        hud_[b + 2] = static_cast<float>(h->deaths);
        hud_[b + 3] = static_cast<float>(h->assists);
        hud_[b + 4] = h->damageDealt;
        hud_[b + 5] = static_cast<float>(h->itemLevel);
    }
    // 敌方 5 组
    for (int i = 0; i < 5; ++i) {
        const int b = HUD_STAT_FOE0 + i * 6;
        if (i >= static_cast<int>(enemies_.size()) || enemies_[i] == nullptr) continue;
        const Hero& e = *enemies_[i];
        hud_[b + 0] = e.gold;
        hud_[b + 1] = static_cast<float>(e.kills);
        hud_[b + 2] = static_cast<float>(e.deaths);
        hud_[b + 3] = static_cast<float>(e.assists);
        hud_[b + 4] = e.damageDealt;
        hud_[b + 5] = static_cast<float>(e.itemLevel);
    }

    // ---- 每名英雄的装备槽（经济面板里显示"他出了什么"）----
    auto writeLoadout = [this](int base, const Hero* h) {
        for (int i = 0; i < 6; ++i) hud_[base + i] = 0.0f;
        if (h == nullptr) return;
        int slot = 0;
        for (int id = 0; id < item_cfg::COUNT && slot < 6; ++id) {
            for (int n = 0; n < h->items[id] && slot < 6; ++n) {
                hud_[base + slot] = static_cast<float>(id + 1);   // 0 留给"空槽"
                ++slot;
            }
        }
    };
    for (int i = 0; i < 5; ++i) {
        const Hero* h = nullptr;
        if (i == 0) h = player_;
        else if (i - 1 < static_cast<int>(allies_.size())) h = allies_[i - 1];
        writeLoadout(HUD_LOADOUT_ALLY0 + i * 6, h);
    }
    for (int i = 0; i < 5; ++i) {
        const Hero* h = (i < static_cast<int>(enemies_.size())) ? enemies_[i] : nullptr;
        writeLoadout(HUD_LOADOUT_FOE0 + i * 6, h);
    }
}

// =============================================================================
//  联机：主机权威 / 客机回放
//
//  为什么不做"两端各自模拟再同步"？因为 C++ 的浮点、随机数、帧率在
//  两台机器上不可能逐位一致，一旦不同步就彻底错位，而且很难查。
//  所以改成：主机跑完整的 World::update()，把结果打包成 float 快照；
//  客机不 update，只按快照插值显示。代价是客机有约半个 RTT 的延迟，
//  对一款"朋友之间随便玩玩"的竖屏 MOBA 完全可接受。
// =============================================================================

namespace {

// 快照里存每个单位的信息，用固定布局方便按偏移读写
// 第一个字段必须是主机单位 id：客机靠它原地更新镜像，而不是每帧重建整个世界
struct NetUnit {
    int   id;          // 主机侧 Unit::id（稳定标识）
    int   kind;        // UnitKind
    int   team;
    int   role;        // 英雄职业；小兵/建筑填 0
    int   level;
    float x, y;
    float hp, maxHp;
    float shield;
    int   alive;
    float respawn;
    int   itemLevel;
    int   kills;
    int   deaths;
    float gold;
    float xp;
    float resonance;
    float cd0, cd1, cd2;   // 技能冷却（客机 HUD 用）
    int   targetMode;
};

// 头部：2 个 float 标记 + 8 个标量
constexpr int NET_HEADER = 8;

// v8 快照尾部固定附加区（顺序不能变）：
//   8 个播报字段 + 8 个血包冷却槽 + 2 个首领刷新倒计时。
// 固定长度让客机能用「n == 头部 + count*22 + 18」精确校验整包，
// 网关把包截断成 4 的倍数时也不会把单位数据误读成播报。
constexpr int NET_FEED_FLOATS      = 8;
constexpr int NET_PACK_SLOTS       = 8;
constexpr int NET_OBJECTIVE_FLOATS = 2;
constexpr int NET_TAIL_FLOATS      = NET_FEED_FLOATS + NET_PACK_SLOTS + NET_OBJECTIVE_FLOATS;
constexpr int NET_MAX_UNITS        = 512;

// v9：固定 18 float 之后再挂一段「英雄扩展区」，1 个块数 + N 个定长块。
// 客机不跑模拟，法力 / buff / 技能与召唤师冷却 / 装备 / 战绩都只能靠快照带。
// 放在尾部而不是 NetUnit 里，是为了不让 5v5 上百个小兵每包各多背 25 个 float：
// 10 个英雄 ≈ 250 float，所有小兵照旧 22 float，带宽只增加约 1KB/包。
// 每块 25 个 float 的顺序（改动必须两端同步 + 升 NET_VERSION）：
//   0 主机英雄 id
//   1 mana / 2 maxMana
//   3 blueBuff / 4 redBuff / 5 objectiveBuff / 6 stealthTimer
//   7 summonCd / 8 summonCdMax / 9 healCd / 10 healCdMax
//  11 recallCd / 12 recallCdMax / 13 recallChannel / 14 recallTotal
//  15 physBonus / 16 magicBonus / 17 assists / 18 damageDealt
//  19..24 六个装备格（物品 id+1，0 = 空格）
// v10 新增：25..27 三个技能的加点等级 skillRank[0..2]，28 待分配点数 skillPoints
constexpr int NET_HERO_EXT_FLOATS  = 29;
constexpr int NET_MAX_HEROES       = 16;   // 5v5 满编 10 人，留一点余量


} // namespace

void World::startOnlineHost(Role hostRole, Role guestRole, int mode) {
    netRole_ = NetRole::Host;
    netTeam_ = 0;
    const int gri = static_cast<int>(guestRole);
    if (gri < 0 || gri >= ROLE_COUNT) guestRole = static_cast<Role>(0);
    netGuestRole_ = guestRole;
    // 联机只允许 1v1 / 3v3 / 5v5（冒险是单人刷怪，没有对手可等）
    if (mode < 0) mode = 0;
    if (mode > 2) mode = 2;
    netStartPending_ = true;
    start(hostRole, static_cast<GameMode>(mode));
    netStartPending_ = false;
    // 客机选的召唤师技能落到他操控的那个英雄身上
    if (remoteHero_ != nullptr) {
        int sid = netGuestSummon_;
        if (sid <= 0 || sid >= static_cast<int>(SummonKind::Count)) {
            sid = static_cast<int>(SUMMON_DEFAULT);
        }
        remoteHero_->summonId = sid;
        remoteHero_->summonCdMax = summonDef(static_cast<SummonKind>(sid)).cooldown;
        remoteHero_->summonCd = 0.0f;
    }
}

void World::startOnlineGuest(Role myRole, int mode) {
    netRole_ = NetRole::Guest;
    netTeam_ = 1;
    if (mode < 0) mode = 0;
    if (mode > 2) mode = 2;
    netStartPending_ = true;
    start(myRole, static_cast<GameMode>(mode));
    netStartPending_ = false;
}

void World::applyRemoteInput(float moveX, float moveY, int skill,
                             float aimX, float aimY, int flags, int mode) {
    if (netRole_ != NetRole::Host || remoteHero_ == nullptr) return;
    if (!remoteHero_->isAlive()) {
        remoteHero_->wantMove = false;
        // 阵亡期间依然可以分配升级得到的技能点 / 买卖装备，请求不能被整帧丢弃
        if (flags & 16) {
            if (skill >= 0 && skill <= 2) remoteHero_->upgradeSkill(skill);
        }
        if (flags & 32) buyItemFor(*remoteHero_, skill);
        if (flags & 64) sellItemFor(*remoteHero_, skill);
        return;
    }

    Hero& h = *remoteHero_;
    const Vec2 dir(moveX, moveY);
    h.wantMove = (dir.lengthSq() > 0.02f);
    if (h.wantMove) {
        h.moveDir = dir.normalized();
        h.recallChannel = 0.0f;          // 一动就断回城（与本机规则一致）
    }
    h.targetMode = mode;

    // flags：bit0 普攻，bit1 恢复，bit2 回城，bit3 召唤师技能（方向取 aimX/aimY）
    // pressAttack / useHeal / useRecall 内部都以 player_ 为主体，联机里必须
    // 临时把"当前操作的英雄"换成远端英雄，否则客机点恢复会给主机自己回血。
    Hero* savedPlayer = player_;
    player_ = &h;
    if (flags & 1) pressAttack();
    if (flags & 2) useHeal();
    if (flags & 4) useRecall();
    player_ = savedPlayer;
    if (flags & 8) castSummoner(h, Vec2(aimX, aimY));
    // v10：bit4 = 技能加点请求，skill 字段就是要加的技能下标
    if (flags & 16) {
        if (skill >= 0 && skill <= 2) h.upgradeSkill(skill);
        return;   // 加点帧不附带施法，避免同帧误放
    }
    // bit5 = 买装备 / bit6 = 卖装备，skill 字段带装备 id。
    // 客机只发请求，主机用同一个 buyItemFor/sellItemFor 权威结算，
    // 金币与装备随后随快照回传；这里必须 return，否则 item id 会被当成技能下标施法。
    if (flags & 32) {
        if (skill >= 0 && skill < item_cfg::COUNT) buyItemFor(h, skill);
        return;
    }
    if (flags & 64) {
        if (skill >= 0 && skill < item_cfg::COUNT) sellItemFor(h, skill);
        return;
    }

    if (skill >= 0 && skill <= 2 && h.skillCd[skill] <= 0.0f && h.skillUnlocked(skill)) {
        const Vec2 a = (dir.lengthSq() > 0.02f) ? dir.normalized() : h.face;
        if (aimX != 0.0f || aimY != 0.0f) {
            const Vec2 aim(aimX, aimY);
            if (aim.lengthSq() > 0.01f) {
                castSkill(h, skill, aim.normalized());
            }
        } else {
            castSkill(h, skill, a);
        }
    }
}

void World::buildSnapshot() {
    netBuf_.clear();
    // 5v5 满编时 100+ 单位，一次预留够省掉每包十几次 vector 扩容
    netBuf_.reserve(static_cast<size_t>(NET_HEADER + 3 +
                    (units_.size() + 4) * (sizeof(NetUnit) / sizeof(float)) +
                    NET_TAIL_FLOATS + 1 + NET_MAX_HEROES * NET_HERO_EXT_FLOATS));
    netBuf_.push_back(0.0f);                                  // [0] 版本占位，稍后回填（见 netBuf_[0] = 9）
    netBuf_.push_back(0.0f);                                  // [1] 保留

    // 头部标量
    netBuf_.push_back(static_cast<float>(state_));            // [2] 胜负
    netBuf_.push_back(gameTime_);                             // [3]
    netBuf_.push_back(intro_);                                // [4]
    netBuf_.push_back(static_cast<float>(waveIndex_));        // [5]
    netBuf_.push_back(camX_);                                 // [6]
    netBuf_.push_back(camY_);                                 // [7]

    // 我方阵营（供客机画自己的 HUD）
    netBuf_.push_back(static_cast<float>(static_cast<int>(playerRole_)));
    netBuf_.push_back(static_cast<float>(static_cast<int>(netGuestRole_)));
    // [10] 主机里由远端玩家操控的英雄 id，客机据此把 HUD/相机绑到"自己"身上
    netBuf_.push_back(remoteHero_ != nullptr
        ? static_cast<float>(remoteHero_->id) : -1.0f);

    // 单位数量（计数回填到 [1]）
    int count = 0;
    for (auto& up : units_) {
        const Unit& u = *up;
        // 只有「已死且死亡动画播完」的小兵会被主机真正从 units_ 里删掉。
        // 英雄、防御塔、水晶即使倒下也永久留在世界里，必须继续下发 alive=0：
        // 否则客机按 seen 把整个镜像删掉，阵亡期间 player_ 会绑丢（1v1 变
        // nullptr、多人局错绑成队友），复活倒计时、技能 CD、镜头全乱，
        // 被拆掉的塔还会让双方塔血条的分母凭空变小。
        if (u.kind == UnitKind::Minion && !u.isAlive() && !u.isDying()) continue;

        // 值初始化：非 Hero 单位的 deaths/gold/xp/cd 等字段没有赋值分支，
        // 不 zero-init 就会把栈上的随机值（甚至 NaN）写进协议流。
        NetUnit nu{};
        nu.id   = u.id;
        nu.kind = static_cast<int>(u.kind);
        nu.team = u.team;
        nu.role = 0;
        nu.level = 0;
        nu.x = u.pos.x;
        nu.y = u.pos.y;
        nu.hp = u.hp;
        nu.maxHp = u.maxHp;
        nu.shield = 0.0f;
        nu.alive = u.isAlive() ? 1 : 0;
        nu.respawn = 0.0f;
        nu.itemLevel = 0;
        nu.kills = 0;

        if (u.kind == UnitKind::Hero) {
            const Hero& h = static_cast<const Hero&>(u);
            nu.role = static_cast<int>(h.role);
            nu.level = h.level;
            nu.shield = h.shield;
            nu.respawn = h.respawnTimer;
            nu.itemLevel = h.itemLevel;
            nu.kills = h.kills;
            nu.deaths = h.deaths;
            nu.gold = h.gold;
            nu.xp = h.xp;
            nu.resonance = h.resonance;
            nu.cd0 = h.skillCd[0];
            nu.cd1 = h.skillCd[1];
            nu.cd2 = h.skillCd[2];
            nu.targetMode = h.targetMode;
        } else if (u.kind == UnitKind::Tower) {
            // 高地塔用 itemLevel=1 标记，客机重建时据此分到 highs 数组
            nu.itemLevel = static_cast<const Structure&>(u).highTower ? 1 : 0;
        }

        // 关键：int 字段必须 static_cast<float>，不能用 reinterpret_cast。
        // int 的位模式和 float 完全不同，3 会被读成 denormal ≈ 0。
        netBuf_.push_back(static_cast<float>(nu.id));
        netBuf_.push_back(static_cast<float>(nu.kind));
        netBuf_.push_back(static_cast<float>(nu.team));
        netBuf_.push_back(static_cast<float>(nu.role));
        netBuf_.push_back(static_cast<float>(nu.level));
        netBuf_.push_back(nu.x);
        netBuf_.push_back(nu.y);
        netBuf_.push_back(nu.hp);
        netBuf_.push_back(nu.maxHp);
        netBuf_.push_back(nu.shield);
        netBuf_.push_back(static_cast<float>(nu.alive));
        netBuf_.push_back(nu.respawn);
        netBuf_.push_back(static_cast<float>(nu.itemLevel));
        netBuf_.push_back(static_cast<float>(nu.kills));
        netBuf_.push_back(static_cast<float>(nu.deaths));
        netBuf_.push_back(nu.gold);
        netBuf_.push_back(nu.xp);
        netBuf_.push_back(nu.resonance);
        netBuf_.push_back(nu.cd0);
        netBuf_.push_back(nu.cd1);
        netBuf_.push_back(nu.cd2);
        netBuf_.push_back(static_cast<float>(nu.targetMode));
        ++count;
    }

    netBuf_[1] = static_cast<float>(count);

    // 播报：8 个 float。击杀发生在主机的模拟里，客机不模拟，只能靠快照带过去。
    netBuf_.push_back(static_cast<float>(feedSeq_));
    netBuf_.push_back(static_cast<float>(feed_.type));
    netBuf_.push_back(static_cast<float>(feed_.actor));
    netBuf_.push_back(static_cast<float>(feed_.actorTeam));
    netBuf_.push_back(static_cast<float>(feed_.victim));
    netBuf_.push_back(static_cast<float>(feed_.victimTeam));
    netBuf_.push_back(static_cast<float>(feed_.camp));
    netBuf_.push_back(static_cast<float>(feed_.value));

    // 血包冷却：固定 8 个槽，按 createTeams() 的顺序一一对应，不足补 -1。
    // 客机不跑 updateHealPacks，以前 cd 永远是 0，被吃掉的血包在客机画面上
    // 依旧亮着绿盘，"敌方塔下血包可抢"在加入方只剩视觉。
    for (int i = 0; i < NET_PACK_SLOTS; ++i) {
        netBuf_.push_back(i < static_cast<int>(healPacks_.size()) ? healPacks_[i].cd : -1.0f);
    }

    // 暴君 / 主宰刷新倒计时：客机不跑 updateCamps，也要能看到了再去抢。
    auto objectiveCd = [this](int kind) -> float {
        for (int i = 0; i < map_cfg::CAMP_COUNT; ++i) {
            if (campActive_[i] && map_cfg::kCamps[i].kind == kind) return campRespawn_[i];
        }
        return 0.0f;
    };
    netBuf_.push_back(objectiveCd(8));     // 暴君
    netBuf_.push_back(objectiveCd(9));     // 主宰

    // ---- 英雄扩展区（v9）----
    // 只列英雄单位：客机不跑模拟，HUD / 装备商店 / 数据面板全靠这段还原。
    // 以前只同步了技能 CD 和装备件数，客机的法力恒为 0（技能键全被压暗）、
    // 装备栏全空、红蓝 buff 与主宰增益 chip 永不出现，和主机画面明显分叉。
    const int extFlagOff = static_cast<int>(netBuf_.size());
    netBuf_.push_back(0.0f);                       // 块数占位，稍后回填
    int extCount = 0;
    for (const auto& up : units_) {
        if (extCount >= NET_MAX_HEROES) break;
        if (up->kind != UnitKind::Hero) continue;
        const Hero& h = static_cast<const Hero&>(*up);
        netBuf_.push_back(static_cast<float>(h.id));
        netBuf_.push_back(h.mana);
        netBuf_.push_back(h.maxMana);
        netBuf_.push_back(h.blueBuffTimer);
        netBuf_.push_back(h.redBuffTimer);
        netBuf_.push_back(h.objectiveBuffTimer);
        netBuf_.push_back(h.stealthTimer);
        netBuf_.push_back(h.summonCd);
        netBuf_.push_back(h.summonCdMax);
        netBuf_.push_back(h.healCd);
        netBuf_.push_back(h.healCdMax);
        netBuf_.push_back(h.recallCd);
        netBuf_.push_back(h.recallCdMax);
        netBuf_.push_back(h.recallChannel);
        netBuf_.push_back(h.recallTotal);
        netBuf_.push_back(h.physBonus);
        netBuf_.push_back(h.magicBonus);
        netBuf_.push_back(static_cast<float>(h.assists));
        netBuf_.push_back(h.damageDealt);
        int slot = 0;
        for (int id = 0; id < item_cfg::COUNT && slot < 6; ++id) {
            for (int n = 0; n < h.items[id] && slot < 6; ++n) {
                netBuf_.push_back(static_cast<float>(id + 1));
                ++slot;
            }
        }
        for (; slot < 6; ++slot) netBuf_.push_back(0.0f);
        // v10：三个技能的加点等级
        for (int r = 0; r < 3; ++r) netBuf_.push_back(static_cast<float>(h.skillRank[r]));
        netBuf_.push_back(static_cast<float>(h.skillPoints));
        ++extCount;
    }
    netBuf_[extFlagOff] = static_cast<float>(extCount);

    // 版本号：结构或视角语义变化时 +1，客机据此拒绝不兼容的快照
    // v3 = 每个单位多带稳定的主机 id + 头部 [10] 改为远端玩家英雄 id
    // v4 = 红方改为 180° 镜像视角 + 两个闪现范围的视野过滤；
    //      布局未变，但两端版本不一致会出现"一个人往上、一个人往下"的错位。
    // v5 = 前端在快照二进制前加了 4 字节序号（允许 3 个快照在途、按序丢弃旧包），
    //      属于传输层协议变化，必须和 web/rift.js 的 NET_VERSION 同步。
    // v6 = 联机支持 3v3 / 5v5（布局不变，但模式由 hello 下发，版本必须两端一致）。
    // v7 = 快照尾部追加 8 个播报字段 + 大地图 / 主宰暴君。
    // v8 = 尾部改成长度固定的 18 float（播报 8 + 血包 8 + 首领 2），
    //      并保留阵亡英雄 / 已倒建筑在单位表里；客机用整包长度精确校验。
    // v9 = 尾部再挂「英雄扩展区」：法力 / buff / 冷却 / 装备 / 战绩，
    //      只列英雄单位，长度 = 头 + count*22 + 18 + 1 + extCount*29。
    // v10 = 英雄扩展区尾部追加 3 个 skillRank + skillPoints（手动技能加点），25 -> 29 float。
    netBuf_[0] = 10.0f;
}

void World::rebindNetPointers() {
    player_ = nullptr;
    enemy_  = nullptr;
    blueTower_ = blueBase_ = redTower_ = redBase_ = nullptr;
    blueTowers_.clear(); redTowers_.clear(); blueBases_.clear(); redBases_.clear();
    blueHighs_.clear(); redHighs_.clear();
    allies_.clear(); enemies_.clear();

    // 先按主机给的 id 精确找到"自己"，不能靠"第一个 team0 英雄"猜
    if (netSelfId_ >= 0) {
        for (size_t i = 0; i < units_.size() && i < netIds_.size(); ++i) {
            Unit* u = units_[i].get();
            if (netIds_[i] == netSelfId_ && u->kind == UnitKind::Hero) {
                player_ = static_cast<Hero*>(u);
                break;
            }
        }
    }

    // 客机的世界是镜像翻转过的：主机蓝 = 客机眼里的红，所以自己的阵营
    // 可能是 team 1。旧代码按"team==0 就是己方"分类，客机的队友全被塞进
    // enemies_、对手被塞进 allies_（属性面板看不到己方、队友栏显示敌人）。
    const int myTeam = (player_ != nullptr) ? player_->team : 0;
    for (size_t i = 0; i < units_.size(); ++i) {
        Unit* u = units_[i].get();
        if (u->kind == UnitKind::Hero) {
            Hero* h = static_cast<Hero*>(u);
            if (h == player_) continue;
            if (u->team == myTeam) {
                if (player_ == nullptr) player_ = h;
                else allies_.push_back(h);
            } else {
                if (enemy_ == nullptr) enemy_ = h;
                enemies_.push_back(h);
            }
        } else if (u->kind == UnitKind::Tower) {
            Structure* t = static_cast<Structure*>(u);
            if (t->highTower) {
                if (u->team == 0) blueHighs_.push_back(t);
                else redHighs_.push_back(t);
            } else if (u->team == 0) blueTowers_.push_back(t);
            else redTowers_.push_back(t);
        } else if (u->kind == UnitKind::Base) {
            Structure* b = static_cast<Structure*>(u);
            if (u->team == 0) blueBases_.push_back(b);
            else redBases_.push_back(b);
        }
    }
    if (!blueTowers_.empty()) blueTower_ = blueTowers_[0];
    if (!redTowers_.empty())  redTower_  = redTowers_[0];
    if (!blueBases_.empty())  blueBase_  = blueBases_[0];
    if (!redBases_.empty())   redBase_   = redBases_[0];

    // 客机第一包快照才知道"自己是谁"：此时直接把镜头对准自己。
    // 否则开局那两三秒镜头会从本地占位英雄的位置一路滑过来，看着像卡了一下。
    if (!netCameraSnapped_ && netRole_ == NetRole::Guest && player_ != nullptr) {
        camX_ = clampf(player_->pos.x - viewW_ * 0.5f, 0.0f,
                       std::max(0.0f, world_cfg::WORLD_W - viewW_));
        camY_ = clampf(player_->pos.y - viewCameraOffsetY(), cameraMinY(),
                       cameraMaxY());
        netCameraSnapped_ = true;
    }
}

void World::applySnapshot(const float* d, int n) {
    if (d == nullptr || n < NET_HEADER + 3 + NET_TAIL_FLOATS + 1) return;
    if (static_cast<int>(d[0]) != 10) return;      // 版本不匹配直接丢

    const int count = static_cast<int>(d[1]);
    const int unitFloats = sizeof(NetUnit) / sizeof(float);
    const int dataOff = NET_HEADER + 3;
    // 整包长度必须精确吻合。网关把字节流截断成 4 的倍数时 Float32Array
    // 并不会报错，但按 n-8 取尾部会把 x/hp/gold 误读成一条播报；
    // count 也要有上界，否则损坏的包会让 seen.reserve 尝试巨量分配。
    if (count < 0 || count > NET_MAX_UNITS) return;
    const int extFlagOff = dataOff + count * unitFloats + NET_TAIL_FLOATS;
    if (n < extFlagOff + 1) return;
    const int extCount = static_cast<int>(d[extFlagOff]);
    if (extCount < 0 || extCount > NET_MAX_HEROES) return;
    // 整包长度仍要精确吻合：扩展区是按块数定长的，截断/多字节都不会误读成播报。
    if (n != extFlagOff + 1 + extCount * NET_HERO_EXT_FLOATS) return;
    const int tail = dataOff + count * unitFloats;

    // 实测两包快照之间隔了多久，平滑后交给 netLerp 当播放时长。
    // 网络抖一下（比如 70ms 才到）也不会让单位"冲一下再停"。
    if (netSinceSnap_ > 0.008f) {
        netSnapGap_ = damp(netSnapGap_, clampf(netSinceSnap_, 1.0f / 45.0f, 1.0f / 8.0f),
                           6.0f, netSinceSnap_);
        // 峰值只慢慢回落（每包 ×0.985，约 1 秒降 18%）：偶发的一两包晚到
        // 会把播放窗口撑大一点，过去之后自动收回，不会长期抬高延迟。
        netGapPeak_ = std::max(netGapPeak_ * 0.985f,
                               clampf(netSinceSnap_, 0.0f, 0.25f));
    }
    netSinceSnap_ = 0.0f;

    state_     = static_cast<int>(d[2]);
    gameTime_  = d[3];
    intro_     = d[4];
    waveIndex_ = static_cast<int>(d[5]);
    // [6]/[7] 是主机镜头，客机绝不能套用：两端操控的是不同英雄，
    // 每 50ms 把镜头拽回主机位置正是画面上下狂闪、英雄被顶到屏幕顶端的原因。
    // 客机自己由 updateCamera() 跟随 player_ 计算镜头。
    netSelfId_ = static_cast<int>(d[10]);

    int off = dataOff;   // 11 个头部 float 之后才是单位表

    if (!netMirrorReady_) {
        // 只在第一帧丢掉本地开局的占位单位；之后一律按 id 原地更新，
        // 否则每 50ms 销毁重建整个世界会让血条、朝向、粒子全部闪掉，
        // 还会让多路建筑数组里的裸指针变成悬空指针。
        units_.clear();
        netIds_.clear();
        netMirrorReady_ = true;
        // 血包本体是客机本地 createTeams() 建的，位置与归属和主机一一对应，
        // 阵营不再翻转（见下面单位的处理），冷却 cd 由快照尾部同步。
    }

    std::vector<int> seen;
    seen.reserve(static_cast<size_t>(std::max(0, count)));

    for (int i = 0; i < count && off + unitFloats <= n; ++i) {
        const int hid   = static_cast<int>(d[off + 0]);
        const int kind  = static_cast<int>(d[off + 1]);
        // 阵营原样照抄主机：主机永远蓝(0)、客机永远红(1)。
        // 旧版在这里翻过 0/1，结果两边的自己都是蓝的，看不出谁是红方；
        // 现在客机看自己是红、看对手是蓝，反向视角靠 setViewFlip 解决。
        const int team  = static_cast<int>(d[off + 2]);
        int role = static_cast<int>(d[off + 3]);
        // 对端 hello 里的职业号来自网络，损坏/越界时不能让它落进
        // Hero(role) 或前端 HEROES[er]（后者会直接抛 TypeError）。
        if (role < 0 || role >= ROLE_COUNT) role = 0;
        const int level = static_cast<int>(d[off + 4]);
        const float x   = d[off + 5];
        const float y   = d[off + 6];
        const float hp  = d[off + 7];
        const float maxHp = d[off + 8];
        const float shield = d[off + 9];
        const int alive = static_cast<int>(d[off + 10]);
        const float respawn = d[off + 11];
        const int itemLevel = static_cast<int>(d[off + 12]);
        const int kills = static_cast<int>(d[off + 13]);
        const int deaths = static_cast<int>(d[off + 14]);
        const float gold = d[off + 15];
        const float xp = d[off + 16];
        const float resonance = d[off + 17];
        const float cd0 = d[off + 18];
        const float cd1 = d[off + 19];
        const float cd2 = d[off + 20];
        const int targetMode = static_cast<int>(d[off + 21]);
        off += unitFloats;
        seen.push_back(hid);

        size_t idx = units_.size();
        for (size_t k = 0; k < netIds_.size(); ++k) {
            if (netIds_[k] == hid) { idx = k; break; }
        }

        Unit* target = nullptr;
        if (idx >= units_.size()) {
            std::unique_ptr<Unit> nu;
            if (kind == static_cast<int>(UnitKind::Hero)) {
                nu = std::make_unique<Hero>(static_cast<Role>(role), team, Vec2(x, y));
            } else if (kind == static_cast<int>(UnitKind::Tower) ||
                       kind == static_cast<int>(UnitKind::Base)) {
                const float rad = (kind == static_cast<int>(UnitKind::Base))
                    ? world_cfg::BASE_RADIUS * 1.35f
                    : (itemLevel == 1 ? world_cfg::TOWER_RADIUS * 1.18f
                                      : world_cfg::TOWER_RADIUS);
                nu = std::make_unique<Structure>(static_cast<UnitKind>(kind), team,
                                                 Vec2(x, y), maxHp, rad);
                static_cast<Structure*>(nu.get())->highTower =
                    (kind == static_cast<int>(UnitKind::Tower) && itemLevel == 1);
            } else {
                nu = std::make_unique<Minion>(team, Vec2(x, y), 0.0f);
            }
            nu->id = nextId_++;
            nu->pos = Vec2(x, y);
            target = nu.get();
            units_.push_back(std::move(nu));
            netIds_.push_back(hid);
        } else {
            target = units_[idx].get();
        }

        // 位置：以上一帧的渲染位置为起点、新快照为终点，按一个快照间隔
        // 匀速滑过去（netT 0→1）。以前是"指数追赶"，刚收到快照时冲得快、
        // 快追上时又突然变慢，手机上看起来就是一蹦一蹦的。
        const Vec2 np(x, y);
        if (distance(target->pos, np) > 400.0f) {
            target->pos      = np;             // 复活 / 回城等瞬移直接对齐
            target->netPrev  = np;
            target->netTarget = np;
            target->netT     = 1.0f;
        } else {
            target->netPrev  = target->pos;
            target->netTarget = np;
            target->netT     = 0.0f;
        }
        target->netSnap = false;
        target->hp = hp;
        target->maxHp = maxHp;
        target->team = team;
        target->deathTimer = alive ? -1.0f : 0.1f;

        if (kind == static_cast<int>(UnitKind::Hero)) {
            Hero& h = static_cast<Hero&>(*target);
            h.role = static_cast<Role>(role);
            h.level = level;
            h.shield = shield;
            h.respawnTimer = respawn;
            h.itemLevel = itemLevel;
            h.kills = kills;
            h.deaths = deaths;
            const float oldGold = h.gold;
            h.gold = gold;
            // 客机不跑模拟，金币进账只能从快照增量里看出来；
            // 主机已经给自己的玩家弹过飘字，这里只补客机自己那一份。
            if (netRole_ == NetRole::Guest && hid == netSelfId_ &&
                gold - oldGold >= match_cfg::GOLD_TEXT_MIN) {
                addGoldText(h.pos, gold - oldGold);
            }
            h.xp = xp;
            h.resonance = resonance;
            h.skillCd[0] = cd0;
            h.skillCd[1] = cd1;
            h.skillCd[2] = cd2;
            h.targetMode = targetMode;
        }
    }

    // 主机已移除的单位（清场、塔被拆）从镜像里同步删掉
    for (int i = static_cast<int>(units_.size()) - 1; i >= 0; --i) {
        if (std::find(seen.begin(), seen.end(), netIds_[i]) == seen.end()) {
            units_.erase(units_.begin() + i);
            netIds_.erase(netIds_.begin() + i);
        }
    }

    // 单位增删后重绑所有裸指针与多路建筑数组，绝不留悬空指针
    rebindNetPointers();

    // 尾部固定 18 float：8 播报 + 8 血包冷却 + 2 首领倒计时。
    // 阵营要跟着翻转（主机蓝方 = 客机眼里的红方），否则播报队色对不上画面。
    const int b = tail;
    feedSeq_          = static_cast<int>(d[b + 0]);
    feed_.type        = static_cast<int>(d[b + 1]);
    feed_.actor       = static_cast<int>(d[b + 2]);
    feed_.actorTeam   = (static_cast<int>(d[b + 3]) == 0) ? 1 : 0;
    feed_.victim      = static_cast<int>(d[b + 4]);
    feed_.victimTeam  = (static_cast<int>(d[b + 5]) == 0) ? 1 : 0;
    feed_.camp        = static_cast<int>(d[b + 6]);
    feed_.value       = static_cast<int>(d[b + 7]);

    for (int i = 0; i < NET_PACK_SLOTS && i < static_cast<int>(healPacks_.size()); ++i) {
        const float cd = d[b + NET_FEED_FLOATS + i];
        if (cd >= 0.0f) healPacks_[i].cd = cd;   // -1 = 主机没有这个槽
    }
    netTyrantCd_   = d[b + NET_FEED_FLOATS + NET_PACK_SLOTS];
    netOverlordCd_ = d[b + NET_FEED_FLOATS + NET_PACK_SLOTS + 1];

    // ---- 英雄扩展区（v9）----
    // 按主机 id 找到客机镜像里的英雄，把「只有主机在推进」的状态补齐。
    // 上面已经 rebindNetPointers()，player_ / allies_ / enemies_ 都指向这份镜像。
    const int eb = extFlagOff + 1;
    for (int k = 0; k < extCount; ++k) {
        const float* e = d + eb + k * NET_HERO_EXT_FLOATS;
        const int hid = static_cast<int>(e[0]);
        Hero* hero = nullptr;
        for (size_t i = 0; i < netIds_.size() && i < units_.size(); ++i) {
            if (netIds_[i] == hid && units_[i]->kind == UnitKind::Hero) {
                hero = static_cast<Hero*>(units_[i].get());
                break;
            }
        }
        if (hero == nullptr) continue;
        hero->mana              = e[1];
        hero->maxMana           = e[2];
        hero->blueBuffTimer     = e[3];
        hero->redBuffTimer      = e[4];
        hero->objectiveBuffTimer = e[5];
        hero->stealthTimer      = e[6];
        hero->summonCd          = e[7];
        hero->summonCdMax       = e[8];
        hero->healCd            = e[9];
        hero->healCdMax         = e[10];
        hero->recallCd          = e[11];
        hero->recallCdMax       = e[12];
        hero->recallChannel     = e[13];
        hero->recallTotal       = e[14];
        hero->physBonus         = e[15];
        hero->magicBonus        = e[16];
        hero->assists           = static_cast<int>(e[17]);
        hero->damageDealt       = e[18];
        // 6 个装备格反推回 items[] 计数：商店的「可合成 / ×N」、
        // 数据面板的每英雄装备条、物理/法强显示全部依赖它。
        for (int i = 0; i < item_cfg::COUNT; ++i) hero->items[i] = 0;
        int owned = 0;
        for (int s = 0; s < 6; ++s) {
            const int id = static_cast<int>(e[19 + s]) - 1;
            if (id >= 0 && id < item_cfg::COUNT) { ++hero->items[id]; ++owned; }
        }
        hero->itemCount = owned;
        // v10：技能加点等级（客机不跑模拟，面板/技能栏靠这里还原）
        for (int r = 0; r < 3; ++r) {
            hero->skillRank[r] = static_cast<int>(e[25 + r]);
        }
        hero->skillPoints = static_cast<int>(e[28]);
    }
}

void World::netLerp(float dt) {
    // 客机把每个单位从 netPrev 匀速滑到 netTarget，播放时长约一个快照周期。
    // 关键点：t 按时间线性推进，速度恒定；不再用"每帧追 dist 的 16%"这种
    // 指数逼近——那种写法在 20Hz 快照下会忽快忽慢，是手机端"一顿一顿"的主因。
    // 播放时长取实测快照间隔；网络变慢时插值也跟着放慢，位置始终匀速
    // 播放时长取「实测快照间隔 × 1.22」：留一点播放缓冲。
    // 只用一个间隔的话，下一包稍微晚到（手机网络常态）就先播完、停在原地等包，
    // 表现是每隔几帧顿一下；多留 22% 后插值永远在下一包到达前播不完，位置连续。
    // 落后时下一段距离自动变长，速度会补回来，不会越拖越远。
    const float span = clampf(std::max(netSnapGap_ * 1.15f, netGapPeak_ * 1.02f),
                              1.0f / 40.0f, 1.0f / 5.0f);

    for (auto& up : units_) {
        Unit& u = *up;
        if (u.netSnap) {
            u.pos = u.netTarget;
            u.netPrev = u.netTarget;
            u.netT = 1.0f;
            u.netSnap = false;
            continue;
        }
        if (u.netT < 1.0f) {
            u.netT = std::min(1.0f, u.netT + dt / span);
            u.pos = u.netPrev + (u.netTarget - u.netPrev) * u.netT;
        }

        // 客机不跑模拟，朝向只能由位移方向推断。镜像视角里单位自身不旋转，
        // 所以这里要存"视图方向"，否则英雄会朝着自己身后走。
        if (netRole_ == NetRole::Guest) {
            const Vec2 d = u.netTarget - u.netPrev;
            const float len = d.length();
            if (len > 1.0f) {
                const Vec2 dir = d / len;
                u.face = viewFlipped() ? Vec2(-dir.x, -dir.y) : dir;
            }
        }
    }
}

} // namespace vr
