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

    // 按 y 排序，靠下的后画（遮挡关系）
    std::vector<const Unit*> list;
    for (const auto& up : g_world->units()) {
        if (!up->alive()) continue;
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
            case Kind::Base: {
                const int r = static_cast<int>(u->radius() * kScale);
                ringCircle(x, y, r + 18, blue ? RGB(60, 110, 160) : RGB(150, 70, 70), 3);
                fillCircle(x, y, r, dark);
                fillCircle(x, y, r - 8, main);
                fillCircle(x, y, r - 22, RGB(240, 250, 255));
                // 水晶血条
                bar(x - 40, y - r - 22, 80, 7, u->hp() / u->maxHp(), C_HP, C_BACK);
                break;
            }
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
    if (cmdLine) {
        const std::string args = cmdLine;
        if (args.find("--1v1") != std::string::npos) { laneCount = 1; teamSize = 1; }
        else if (args.find("--3v3") != std::string::npos) { laneCount = 2; teamSize = 3; }
    }
    return gui::runGui(laneCount, teamSize);
}

#if defined(UNICODE) || defined(_UNICODE)
int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) { return entryFromArgs(nullptr); }
#else
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR cmdLine, int) { return entryFromArgs(cmdLine); }
#endif

#endif  // _WIN32 && !VR_CONSOLE_ONLY
