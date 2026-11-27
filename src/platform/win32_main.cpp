// =============================================================================
//  win32_main.cpp  ——  原生 Windows 版本（GDI+ 渲染后端）
//
//  这个文件证明了一件事：游戏逻辑（World / Entity / EnemyAI / Render）
//  完全与平台无关，只把"绘制指令列表"换一个后端回放，就能从浏览器搬到桌面。
//
//  操作：
//    WASD / 方向键   移动
//    J K L           三个技能
//    鼠标            左半屏拖拽 = 摇杆，点右下角技能圈 = 放技能
//    R 重开   ESC 退出
//
//  命令行：
//    rift.exe                      正常运行
//    rift.exe --shot out.png 120   无头渲染：模拟 120 秒后输出一张 PNG
// =============================================================================
#define NOMINMAX

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <windowsx.h>   // GET_X_LPARAM / GET_Y_LPARAM：拖出窗口左上不会突变成 65535
#include <shellapi.h>
#include <mmsystem.h>
#include <stdlib.h>
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "../game/World.h"

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "winmm.lib")

using namespace Gdiplus;
using namespace vr;

// -----------------------------------------------------------------------------
//  全局状态
// -----------------------------------------------------------------------------
namespace {

World*       g_world = nullptr;
int          g_width = 480;
int          g_height = 854;
int          g_aimSkill = -1;      // 正在拖拽瞄准的技能
bool         g_aimDragging = false;
POINT        g_aimOrigin = { 0, 0 };
bool         g_mouseDown = false;
POINT        g_mouseOrigin = { 0, 0 };
float        g_joyX = 0.0f, g_joyY = 0.0f;
bool         g_keyLeft = false, g_keyRight = false, g_keyUp = false, g_keyDown = false;
int          g_pendingSkill = -1;
int          g_mode = 0;       // 0=单挑 1=3v3 2=5v5 3=冒险
Role         g_role = Role::Blade;
Bitmap*      g_back = nullptr;
Graphics*    g_backG = nullptr;

const float VIEW_W = 860.0f;    // 摄像机取景框宽（世界单位，与网页版一致）
const float VIEW_H = 1520.0f;

// ---------------- 小工具 ----------------
Gdiplus::Color toColor(const vr::Color& c) {
    return Gdiplus::Color(static_cast<BYTE>(std::min(255.0f, c.a * 255.0f)),
                          static_cast<BYTE>(std::min(255.0f, c.r * 255.0f)),
                          static_cast<BYTE>(std::min(255.0f, c.g * 255.0f)),
                          static_cast<BYTE>(std::min(255.0f, c.b * 255.0f)));
}

void addRoundRect(GraphicsPath& p, float x, float y, float w, float h, float r) {
    if (w <= 0.0f || h <= 0.0f) return;
    if (r > w * 0.5f) r = w * 0.5f;
    if (r > h * 0.5f) r = h * 0.5f;
    if (r < 0.5f) { p.AddRectangle(RectF(x, y, w, h)); return; }
    const float d = r * 2.0f;
    p.AddArc(x, y, d, d, 180.0f, 90.0f);
    p.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    p.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    p.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    p.CloseFigure();
}

std::wstring wide(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring out(static_cast<size_t>(n > 0 ? n - 1 : 0), L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &out[0], n);
    return out;
}

// -----------------------------------------------------------------------------
//  音效：在内存里合成 WAV，用 PlaySound 播放
//  这样 exe 不需要任何外部音频文件，拷到哪里都能响
// -----------------------------------------------------------------------------
namespace {

constexpr int kRate = 22050;

struct Tone { float f0, f1, dur, vol; int type; };   // type 0=正弦 1=锯齿 2=三角

std::vector<unsigned char> synthWav(const std::vector<Tone>& tones) {
    int total = 0;
    for (const Tone& t : tones) total += static_cast<int>(t.dur * kRate) + 1;

    std::vector<short> pcm(static_cast<size_t>(total), 0);
    int cursor = 0;
    for (const Tone& t : tones) {
        const int n = static_cast<int>(t.dur * kRate);
        float phase = 0.0f;
        for (int i = 0; i < n; ++i) {
            const float k = static_cast<float>(i) / static_cast<float>(n);
            const float f = t.f0 + (t.f1 - t.f0) * k;
            phase += f / kRate;
            phase -= std::floor(phase);

            float v = 0.0f;
            if (t.type == 0)      v = std::sin(phase * 6.28318f);
            else if (t.type == 1) v = 2.0f * phase - 1.0f;
            else                  v = 1.0f - 4.0f * std::fabs(phase - 0.5f);

            // 头尾各 6ms 的淡入淡出，避免爆音
            float env = 1.0f;
            const int fade = kRate / 160;
            if (i < fade) env = static_cast<float>(i) / fade;
            else if (i > n - fade) env = static_cast<float>(n - i) / fade;
            env *= (1.0f - k * 0.5f);

            pcm[static_cast<size_t>(cursor + i)] =
                static_cast<short>(v * env * t.vol * 32767.0f);
        }
        cursor += n;
        pcm[static_cast<size_t>(cursor)] = 0;
        ++cursor;
    }

    // WAV 头
    const int dataBytes = static_cast<int>(pcm.size()) * 2;
    std::vector<unsigned char> wav(44 + dataBytes);
    auto put32 = [&](int off, unsigned int v) {
        wav[off] = v & 0xFF; wav[off+1] = (v >> 8) & 0xFF;
        wav[off+2] = (v >> 16) & 0xFF; wav[off+3] = (v >> 24) & 0xFF;
    };
    auto put16 = [&](int off, unsigned int v) {
        wav[off] = v & 0xFF; wav[off+1] = (v >> 8) & 0xFF;
    };
    wav[0]='R'; wav[1]='I'; wav[2]='F'; wav[3]='F';
    put32(4, static_cast<unsigned int>(36 + dataBytes));
    wav[8]='W'; wav[9]='A'; wav[10]='V'; wav[11]='E';
    wav[12]='f'; wav[13]='m'; wav[14]='t'; wav[15]=' ';
    put32(16, 16);
    put16(20, 1);                       // PCM
    put16(22, 1);                       // 单声道
    put32(24, kRate);
    put32(28, kRate * 2);
    put16(32, 2);
    put16(34, 16);
    wav[36]='d'; wav[37]='a'; wav[38]='t'; wav[39]='a';
    put32(40, static_cast<unsigned int>(dataBytes));
    for (int i = 0; i < static_cast<int>(pcm.size()); ++i) {
        const short v = pcm[static_cast<size_t>(i)];
        wav[44 + i * 2] = static_cast<unsigned char>(v & 0xFF);
        wav[45 + i * 2] = static_cast<unsigned char>((v >> 8) & 0xFF);
    }
    return wav;
}

// 音效编号
enum SndId { SND_CAST = 0, SND_ULT, SND_DEATH, SND_TOWER, SND_LEVEL, SND_GOLD,
             SND_VICTORY, SND_DEFEAT, SND_COUNT };

std::vector<unsigned char> g_wav[SND_COUNT];
float g_sndCooldown[SND_COUNT] = { 0.0f };

void initSounds() {
    g_wav[SND_CAST]    = synthWav({ { 520.0f, 820.0f, 0.14f, 0.45f, 0 } });
    g_wav[SND_ULT]     = synthWav({ { 200.0f, 780.0f, 0.34f, 0.55f, 1 },
                                     { 780.0f, 300.0f, 0.16f, 0.35f, 0 } });
    g_wav[SND_DEATH]   = synthWav({ { 180.0f, 60.0f, 0.42f, 0.55f, 2 } });
    g_wav[SND_TOWER]   = synthWav({ { 140.0f, 95.0f, 0.10f, 0.30f, 1 } });
    g_wav[SND_LEVEL]   = synthWav({ { 523.0f, 523.0f, 0.10f, 0.40f, 0 },
                                     { 659.0f, 659.0f, 0.10f, 0.40f, 0 },
                                     { 784.0f, 784.0f, 0.16f, 0.40f, 0 } });
    g_wav[SND_GOLD]    = synthWav({ { 980.0f, 980.0f, 0.05f, 0.22f, 0 },
                                     { 1420.0f, 1420.0f, 0.06f, 0.20f, 0 } });
    g_wav[SND_VICTORY] = synthWav({ { 523.0f, 523.0f, 0.16f, 0.45f, 0 },
                                     { 659.0f, 659.0f, 0.16f, 0.45f, 0 },
                                     { 784.0f, 784.0f, 0.16f, 0.45f, 0 },
                                     { 1046.0f, 1046.0f, 0.42f, 0.45f, 0 } });
    g_wav[SND_DEFEAT]  = synthWav({ { 392.0f, 392.0f, 0.20f, 0.40f, 2 },
                                     { 311.0f, 311.0f, 0.20f, 0.40f, 2 },
                                     { 233.0f, 233.0f, 0.50f, 0.40f, 2 } });
}

int soundForEvent(int ev) {
    switch (static_cast<Sfx>(ev)) {
        case Sfx::SkillCast:  return SND_CAST;
        case Sfx::Ultimate:
        case Sfx::Meteor:
        case Sfx::ArrowRain:  return SND_ULT;
        case Sfx::Death:      return SND_DEATH;
        case Sfx::TowerShot:  return SND_TOWER;
        case Sfx::LevelUp:
        case Sfx::ResOn:      return SND_LEVEL;
        case Sfx::Gold:       return SND_GOLD;
        case Sfx::Victory:    return SND_VICTORY;
        case Sfx::Defeat:     return SND_DEFEAT;
        default:              return -1;
    }
}

void playEvent(int ev, float dt) {
    for (int i = 0; i < SND_COUNT; ++i) {
        if (g_sndCooldown[i] > 0.0f) g_sndCooldown[i] -= dt;
    }
    const int id = soundForEvent(ev);
    if (id < 0 || g_sndCooldown[id] > 0.0f) return;   // 同类音效别叠成噪音
    g_sndCooldown[id] = 0.10f;
    PlaySoundA(reinterpret_cast<LPCSTR>(g_wav[id].data()), nullptr,
               SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

} // namespace

// -----------------------------------------------------------------------------
//  绘制指令回放
// -----------------------------------------------------------------------------
void replayList(Graphics& g, const DrawList& dl) {
    const DrawCmd* cmds = dl.data();
    const int n = dl.count();

    for (int i = 0; i < n; ++i) {
        const DrawCmd& c = cmds[i];
        const Gdiplus::Color col = toColor(vr::Color(c.r, c.g, c.bl, c.alpha));
        SolidBrush brush(col);

        switch (static_cast<DrawType>(static_cast<int>(c.type))) {
        case DrawType::Circle:
            g.FillEllipse(&brush, c.x - c.a, c.y - c.a, c.a * 2.0f, c.a * 2.0f);
            break;
        case DrawType::Ring: {
            Pen pen(col, std::max(0.5f, c.extra));
            g.DrawEllipse(&pen, c.x - c.a, c.y - c.a, c.a * 2.0f, c.a * 2.0f);
            break;
        }
        case DrawType::Rect:
            g.FillRectangle(&brush, c.x, c.y, c.a, c.b);
            break;
        case DrawType::RoundRect: {
            GraphicsPath path;
            addRoundRect(path, c.x, c.y, c.a, c.b, c.extra);
            if (std::fabs(c.rot) > 0.001f) {
                Matrix m;
                m.RotateAt(c.rot, PointF(c.x + c.a * 0.5f, c.y + c.b * 0.5f));
                path.Transform(&m);
            }
            g.FillPath(&brush, &path);
            break;
        }
        case DrawType::Line: {
            Pen pen(col, std::max(0.5f, c.extra));
            pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
            g.DrawLine(&pen, c.x, c.y, c.a, c.b);
            break;
        }
        case DrawType::Glow: {
            GraphicsPath path;
            path.AddEllipse(c.x - c.a, c.y - c.a, c.a * 2.0f, c.a * 2.0f);
            PathGradientBrush pgb(&path);
            pgb.SetCenterColor(col);
            Gdiplus::Color edge(0, col.GetR(), col.GetG(), col.GetB());
            int count = 1;
            pgb.SetSurroundColors(&edge, &count);
            g.FillPath(&pgb, &path);
            break;
        }
        case DrawType::Arc: {
            Pen pen(col, std::max(0.5f, c.extra));
            pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
            const float a0 = c.rot * 180.0f / 3.14159265f;
            const float a1 = c.arc * 180.0f / 3.14159265f;
            g.DrawArc(&pen, c.x - c.a, c.y - c.a, c.a * 2.0f, c.a * 2.0f, a0, a1);
            break;
        }
        case DrawType::Ellipse:
            if (std::fabs(c.rot) > 0.001f) {
                // 旋转椭圆：草丛的叶片靠这个拼轮廓，不旋转会变成一叠扁圆
                GraphicsState st = g.Save();
                g.TranslateTransform(c.x, c.y);
                g.RotateTransform(c.rot * 180.0f / 3.14159265f);
                g.FillEllipse(&brush, -c.a, -c.b, c.a * 2.0f, c.b * 2.0f);
                g.Restore(st);
            } else {
                g.FillEllipse(&brush, c.x - c.a, c.y - c.b, c.a * 2.0f, c.b * 2.0f);
            }
            break;
        case DrawType::Triangle: {
            PointF pts[3] = { PointF(c.x, c.y), PointF(c.a, c.b), PointF(c.rot, c.arc) };
            g.FillPolygon(&brush, pts, 3);
            break;
        }
        case DrawType::Square: {
            PointF pts[4];
            for (int k = 0; k < 4; ++k) {
                const float ang = c.rot + static_cast<float>(k) * 1.5707963f;
                pts[k] = PointF(c.x + std::cos(ang) * c.a * 1.41421f,
                                c.y + std::sin(ang) * c.a * 1.41421f);
            }
            g.FillPolygon(&brush, pts, 4);
            break;
        }
        }
    }

    // 伤害飘字
    const FloatText* texts = dl.texts();
    const int tn = dl.textCount();
    for (int i = 0; i < tn; ++i) {
        const FloatText& t = texts[i];
        const float k = std::max(0.0f, std::min(1.0f, t.life / std::max(t.maxLife, 0.01f)));
        const int alpha = static_cast<int>(std::min(1.0f, k * 2.2f) * 255.0f);
        Font font(L"Microsoft YaHei", 19.0f * t.size, FontStyleBold, UnitPixel);
        SolidBrush tb(Gdiplus::Color(alpha, static_cast<BYTE>(t.r * 255),
                                     static_cast<BYTE>(t.g * 255), static_cast<BYTE>(t.b * 255)));
        StringFormat fmt;
        fmt.SetAlignment(StringAlignmentCenter);
        fmt.SetLineAlignment(StringAlignmentCenter);
        wchar_t buf[32];
        if (t.style > 1.5f)      swprintf(buf, 32, L"+%d 金", static_cast<int>(t.value + 0.5f));
        else if (t.style > 0.5f) swprintf(buf, 32, L"+%d", static_cast<int>(t.value + 0.5f));
        else                     swprintf(buf, 32, L"%d", static_cast<int>(t.value + 0.5f));
        g.DrawString(buf, -1, &font, PointF(t.x, t.y), &fmt, &tb);
    }
}

// -----------------------------------------------------------------------------
//  技能按钮的圆心（HUD 绘制与鼠标命中判定共用同一份坐标）
// -----------------------------------------------------------------------------
// 右下操作区的七个按键，和网页版一一对应：
//   [回城][恢复][目标] 在左列，[技1][技2] 在中列，[奥义][普攻] 在右列
enum BtnId {
    BTN_SKILL0 = 0, BTN_SKILL1, BTN_SKILL2,
    BTN_HEAL, BTN_SUMMON, BTN_RECALL, BTN_TARGET, BTN_ATTACK,
    BTN_COUNT
};

void buttonCenter(int id, int W, int H, float& cx, float& cy, float& r) {
    const float fw = static_cast<float>(W), fh = static_cast<float>(H);
    // 整组离屏幕底部再抬 44px（和网页版同步）：原来普攻键几乎贴着下巴，
    // 480x854 的窗口里鼠标要点最底下一行很别扭。
    switch (id) {
    case BTN_ATTACK:  r = 46.0f; cx = fw - 56.0f;  cy = fh - 140.0f; break;
    case BTN_SKILL0:  r = 29.0f; cx = fw - 160.0f; cy = fh - 160.0f; break;
    case BTN_SKILL1:  r = 29.0f; cx = fw - 160.0f; cy = fh - 234.0f; break;
    case BTN_SKILL2:  r = 36.0f; cx = fw - 74.0f;  cy = fh - 250.0f; break;
    case BTN_HEAL:    r = 23.0f; cx = fw - 248.0f; cy = fh - 174.0f; break;
    case BTN_SUMMON:  r = 23.0f; cx = fw - 248.0f; cy = fh - 230.0f; break;
    case BTN_RECALL:  r = 23.0f; cx = fw - 248.0f; cy = fh - 286.0f; break;
    default:          r = 23.0f; cx = fw - 248.0f; cy = fh - 118.0f; break;
    }
}

int hitButton(int x, int y, int W, int H) {
    for (int i = 0; i < BTN_COUNT; ++i) {
        float cx, cy, r;
        buttonCenter(i, W, H, cx, cy, r);
        const float dx = static_cast<float>(x) - cx;
        const float dy = static_cast<float>(y) - cy;
        if (dx * dx + dy * dy < (r + 6.0f) * (r + 6.0f)) return i;
    }
    return -1;
}

// 手动加点：技能还没学、且此刻能加点时，轻点技能键先加点（返回 true 表示已消费这次点击）
bool tryUpgradeSkillOnTap(int skillIdx) {
    if (g_world == nullptr) return false;
    if (skillIdx < 0 || skillIdx > 2) return false;
    const float* h = g_world->hud();
    const bool learned = h[HUD_UNLOCK0 + skillIdx] > 0.5f;
    const bool canUp = (static_cast<int>(h[HUD_CAN_UPGRADE]) & (1 << skillIdx)) != 0;
    if (!learned && canUp) {
        g_world->upgradePlayerSkill(skillIdx);
        return true;
    }
    return false;
}

// 圆形按键统一外观
void drawRoundButton(Graphics& g, float cx, float cy, float r,
                     COLORREF body, COLORREF rim, float rimW) {
    SolidBrush fill(Gdiplus::Color(GetRValue(body), GetGValue(body), GetBValue(body)));
    g.FillEllipse(&fill, cx - r, cy - r, r * 2, r * 2);
    Pen pen(Gdiplus::Color(GetRValue(rim), GetGValue(rim), GetBValue(rim)), rimW);
    g.DrawEllipse(&pen, cx - r, cy - r, r * 2, r * 2);
}

// 冷却扇形遮罩
void drawCooldownMask(Graphics& g, float cx, float cy, float r, float cd, float cdMax) {
    if (cd <= 0.02f || cdMax <= 0.01f) return;
    SolidBrush mask(Gdiplus::Color(175, 6, 10, 16));
    g.FillPie(&mask, cx - r, cy - r, r * 2, r * 2, -90.0f,
              -360.0f * clampf(cd / cdMax, 0.0f, 1.0f));
}

// -----------------------------------------------------------------------------
//  极简 HUD
// -----------------------------------------------------------------------------
void drawHud(Graphics& g, const World& w, int W, int H) {
    const float* h = w.hud();
    Font font(L"Microsoft YaHei", 13.0f, FontStyleBold, UnitPixel);
    SolidBrush white(Gdiplus::Color(230, 235, 245, 255));
    StringFormat center;
    center.SetAlignment(StringAlignmentCenter);

    // 双方水晶血条
    const float barW = W * 0.30f;
    const float bluePct = h[HUD_BLUE_BASE_MAX] > 0 ? h[HUD_BLUE_BASE_HP] / h[HUD_BLUE_BASE_MAX] : 0.0f;
    const float redPct  = h[HUD_RED_BASE_MAX] > 0 ? h[HUD_RED_BASE_HP] / h[HUD_RED_BASE_MAX] : 0.0f;

    SolidBrush bg(Gdiplus::Color(140, 0, 0, 0));
    g.FillRectangle(&bg, 12.0f, 12.0f, barW, 7.0f);
    SolidBrush blue(Gdiplus::Color(255, 63, 169, 245));
    g.FillRectangle(&blue, 12.0f, 12.0f, barW * bluePct, 7.0f);

    g.FillRectangle(&bg, W - 12.0f - barW, 12.0f, barW, 7.0f);
    SolidBrush red(Gdiplus::Color(255, 255, 90, 95));
    g.FillRectangle(&red, W - 12.0f - barW * redPct, 12.0f, barW * redPct, 7.0f);

    // 计时
    wchar_t clock[32];
    const int total = static_cast<int>(h[HUD_TIME]);
    swprintf(clock, 32, L"%02d:%02d", total / 60, total % 60);
    g.DrawString(clock, -1, &font, PointF(W * 0.5f, 20.0f), &center, &white);

    // 比分：我方击杀 : 敌方击杀
    wchar_t score[24];
    swprintf(score, 24, L"%d  :  %d", static_cast<int>(h[HUD_KILLS]), static_cast<int>(h[HUD_ENEMY_KILLS]));
    Font scoreFont(L"Microsoft YaHei", 16.0f, FontStyleBold, UnitPixel);
    SolidBrush scoreBrush(Gdiplus::Color(255, 200, 225, 255));
    g.DrawString(score, -1, &scoreFont, PointF(W * 0.5f, 40.0f), &center, &scoreBrush);

    // 金币 + 装备格
    {
        wchar_t goldTxt[16];
        swprintf(goldTxt, 16, L"%d", static_cast<int>(h[HUD_GOLD]));
        Font goldFont(L"Microsoft YaHei", 13.0f, FontStyleBold, UnitPixel);
        SolidBrush goldBrush(Gdiplus::Color(255, 255, 200, 92));
        g.DrawString(goldTxt, -1, &goldFont, PointF(W * 0.5f, 62.0f), &center, &goldBrush);

        const int owned = static_cast<int>(h[HUD_ITEM_LEVEL]);
        for (int i = 0; i < 6; ++i) {
            const float px = W * 0.5f - 27.0f + static_cast<float>(i) * 10.0f;
            SolidBrush pip(i < owned ? Gdiplus::Color(255, 240, 180, 80)
                                     : Gdiplus::Color(90, 140, 170, 200));
            g.FillRectangle(&pip, px, 76.0f, 7.0f, 7.0f);
        }
    }

    // 操作提示（只在开局几秒显示，随后淡出，不干扰画面）
    if (h[HUD_TIME] < 8.0f) {
        Font tipFont(L"Microsoft YaHei", 12.0f, FontStyleRegular, UnitPixel);
        SolidBrush tip(Gdiplus::Color(static_cast<BYTE>(160 * clampf(8.0f - h[HUD_TIME], 0.0f, 1.0f)),
                                      190, 210, 230));
        StringFormat tipFmt;
        tipFmt.SetAlignment(StringAlignmentCenter);
        g.DrawString(L"WASD 移动 · JKL 技能 · 空格普攻 · Q 恢复 · E 回城 · 1/2/3/4 换模式",
                     -1, &tipFont, PointF(W * 0.5f, static_cast<float>(H) - 44.0f), &tipFmt, &tip);
    }

    // ---- 模式名与队友状态 ----
    {
        static const wchar_t* kModeName[4] = { L"1v1 单挑", L"3v3 小队", L"5v5 大乱斗", L"冒险" };
        const int mode = static_cast<int>(h[HUD_MODE]);
        Font modeFont(L"Microsoft YaHei", 11.0f, FontStyleRegular, UnitPixel);
        SolidBrush modeBrush(Gdiplus::Color(190, 160, 190, 215));
        StringFormat left;
        left.SetAlignment(StringAlignmentNear);
        g.DrawString(kModeName[mode % 4], -1, &modeFont, PointF(12.0f, 84.0f), &left, &modeBrush);

        if (mode == 3) {
            wchar_t waveTxt[32];
            swprintf(waveTxt, 32, L"第 %d / %d 波", static_cast<int>(h[HUD_WAVE_NO]),
                     static_cast<int>(h[HUD_WAVE_TOTAL]));
            Font waveFont(L"Microsoft YaHei", 13.0f, FontStyleBold, UnitPixel);
            SolidBrush waveBrush(Gdiplus::Color(255, 255, 217, 160));
            g.DrawString(waveTxt, -1, &waveFont, PointF(12.0f, 99.0f), &left, &waveBrush);
        } else {
            const int allyN = static_cast<int>(h[HUD_ALLY_COUNT]);
            for (int i = 0; i < allyN && i < 4; ++i) {
                const int b = HUD_ALLY0_HP + i * 5;
                const float cx = 22.0f + static_cast<float>(i) * 30.0f;
                const float cy = 104.0f;
                const bool alive = h[b + 3] > 0.5f;
                SolidBrush body(alive ? Gdiplus::Color(230, 34, 62, 96)
                                      : Gdiplus::Color(150, 30, 30, 34));
                g.FillEllipse(&body, cx - 11.0f, cy - 11.0f, 22.0f, 22.0f);
                Pen rim(alive ? Gdiplus::Color(200, 140, 185, 230)
                              : Gdiplus::Color(90, 90, 100, 110), 1.5f);
                g.DrawEllipse(&rim, cx - 11.0f, cy - 11.0f, 22.0f, 22.0f);
                // 血条
                const float pct = (h[b + 1] > 0.0f) ? clampf(h[b] / h[b + 1], 0.0f, 1.0f) : 0.0f;
                SolidBrush hole(Gdiplus::Color(160, 0, 0, 0));
                g.FillRectangle(&hole, cx - 9.0f, cy + 7.0f, 18.0f, 3.0f);
                SolidBrush fill(alive ? Gdiplus::Color(255, 99, 214, 166)
                                      : Gdiplus::Color(255, 107, 114, 128));
                g.FillRectangle(&fill, cx - 9.0f, cy + 7.0f, 18.0f * pct, 3.0f);
            }
        }
    }

    // 开局倒计时
    if (h[HUD_INTRO] > 0.02f) {
        Font cdFont(L"Microsoft YaHei", 92.0f, FontStyleBold, UnitPixel);
        SolidBrush cdBrush(Gdiplus::Color(255, 255, 243, 208));
        wchar_t cd[8];
        swprintf(cd, 8, L"%d", static_cast<int>(std::ceil(h[HUD_INTRO])));
        StringFormat cdFmt;
        cdFmt.SetAlignment(StringAlignmentCenter);
        cdFmt.SetLineAlignment(StringAlignmentCenter);
        g.DrawString(cd, -1, &cdFont, PointF(W * 0.5f, H * 0.42f), &cdFmt, &cdBrush);
    }

    // 自身血条
    const float hpPct = (h[HUD_HERO_MAX_HP] > 0)
        ? std::max(0.0f, std::min(1.0f, h[HUD_HERO_HP] / h[HUD_HERO_MAX_HP])) : 0.0f;
    g.FillRectangle(&bg, 12.0f, static_cast<float>(H) - 26.0f, W - 24.0f, 10.0f);
    SolidBrush hp(Gdiplus::Color(255, 70, 200, 160));
    g.FillRectangle(&hp, 12.0f, static_cast<float>(H) - 26.0f, (W - 24.0f) * hpPct, 10.0f);

    // ---- 右下七个按键 ----
    static const wchar_t* kNames[3][3] = {
        { L"破风", L"铁壁", L"千刃" },
        { L"霜锥", L"幻步", L"陨星" },
        { L"穿云", L"疾风", L"箭雨" },
    };
    const int role = static_cast<int>(h[HUD_PLAYER_ROLE]);
    const int tm = static_cast<int>(h[HUD_TARGET_MODE]);
    static const wchar_t* kModeName[3] = { L"自动", L"推塔", L"清兵" };

    Font capFont(L"Microsoft YaHei", 11.0f, FontStyleBold, UnitPixel);
    Font numFont(L"Microsoft YaHei", 15.0f, FontStyleBold, UnitPixel);
    SolidBrush numBrush(Gdiplus::Color(255, 255, 236, 190));
    SolidBrush labelBrush(Gdiplus::Color(235, 225, 238, 252));
    SolidBrush dimBrush(Gdiplus::Color(130, 160, 180, 200));

    for (int id = 0; id < BTN_COUNT; ++id) {
        float cx, cy, r;
        buttonCenter(id, W, H, cx, cy, r);

        // ---- 普攻键：最大最亮，视觉锚点 ----
        if (id == BTN_ATTACK) {
            SolidBrush halo(Gdiplus::Color(60, 255, 140, 90));
            g.FillEllipse(&halo, cx - r - 6, cy - r - 6, (r + 6) * 2, (r + 6) * 2);
            drawRoundButton(g, cx, cy, r, RGB(96, 26, 20), RGB(255, 170, 130), 2.5f);
            Font atkFont(L"Microsoft YaHei", 15.0f, FontStyleBold, UnitPixel);
            g.DrawString(L"攻击", -1, &atkFont, PointF(cx, cy), &center, &numBrush);
            continue;
        }

        // ---- 召唤师技能 ----
        if (id == BTN_HEAL || id == BTN_SUMMON || id == BTN_RECALL || id == BTN_TARGET) {
            const bool isHeal   = (id == BTN_HEAL);
            const bool isSummon = (id == BTN_SUMMON);
            const float cd = isHeal ? h[HUD_HEAL_CD]
                           : isSummon ? h[HUD_SUM_CD] : h[HUD_RECALL_CD];
            const float cdMax = isHeal ? h[HUD_HEAL_CDMAX]
                              : isSummon ? h[HUD_SUM_CDMAX] : h[HUD_RECALL_CDMAX];
            const bool cooling = (id != BTN_TARGET) && cd > 0.02f;

            COLORREF body = RGB(24, 36, 50);
            COLORREF rim = RGB(120, 165, 205);
            if (isHeal)   { body = RGB(18, 44, 32); rim = RGB(120, 225, 155); }
            if (isSummon) { body = RGB(40, 30, 62); rim = RGB(180, 155, 255); }
            if (id == BTN_RECALL) { body = RGB(18, 34, 54); rim = RGB(120, 190, 255); }
            if (id == BTN_TARGET) {
                body = RGB(26, 38, 54);
                rim = (tm == 1) ? RGB(255, 190, 100) : (tm == 2) ? RGB(120, 225, 155) : RGB(130, 165, 200);
            }
            drawRoundButton(g, cx, cy, r, body, rim, 1.8f);
            drawCooldownMask(g, cx, cy, r, cooling ? cd : 0.0f, cdMax);

            int sumId = static_cast<int>(h[HUD_SUM_ID]);
            if (sumId <= 0 || sumId >= static_cast<int>(SummonKind::Count)) {
                sumId = static_cast<int>(SUMMON_DEFAULT);
            }
            const wchar_t* cap = isHeal   ? L"恢复"
                               : isSummon ? summonDef(static_cast<SummonKind>(sumId)).name
                               : (id == BTN_RECALL) ? L"回城"
                               : kModeName[tm];
            g.DrawString(cap, -1, &capFont, PointF(cx, cy), &center,
                         cooling ? &dimBrush : &labelBrush);

            if (cooling) {
                wchar_t num[8];
                swprintf(num, 8, L"%.0f", std::ceil(cd));
                g.DrawString(num, -1, &numFont, PointF(cx, cy - 9.0f), &center, &numBrush);
            }

            // 回城吟唱：外圈进度
            if (id == BTN_RECALL && h[HUD_RECALLING] > 0.02f) {
                const float k = 1.0f - clampf(h[HUD_RECALLING] / std::max(0.01f, h[HUD_RECALL_T]), 0.0f, 1.0f);
                Pen ring(Gdiplus::Color(220, 130, 205, 255), 3.0f);
                g.DrawArc(&ring, cx - r - 4, cy - r - 4, (r + 4) * 2, (r + 4) * 2, -90.0f, 360.0f * k);
            }
            continue;
        }

        // ---- 三个技能 ----
        const int si = id;                 // BTN_SKILL0..2
        const bool unlocked = h[HUD_UNLOCK0 + si] > 0.5f;
        const float cd = h[HUD_CD0 + si];
        const float cdMax = std::max(1.0f, h[HUD_CDMAX0 + si]);

        drawRoundButton(g, cx, cy, r,
                        unlocked ? RGB(30, 42, 58) : RGB(18, 22, 30),
                        unlocked ? RGB(150, 195, 235) : RGB(70, 110, 140), 2.0f);
        drawCooldownMask(g, cx, cy, r, unlocked ? cd : 0.0f, cdMax);

        if (unlocked && cd > 0.02f) {
            wchar_t num[8];
            swprintf(num, 8, L"%.0f", std::ceil(cd));
            Font bigNum(L"Microsoft YaHei", 18.0f, FontStyleBold, UnitPixel);
            g.DrawString(num, -1, &bigNum, PointF(cx, cy), &center, &numBrush);
        } else {
            const wchar_t* label = unlocked ? kNames[role % 3][si]
                                            : ((si == 2) ? L"Lv3" : L"Lv1");
            Font nameFont(L"Microsoft YaHei", (si == 2) ? 15.0f : 13.0f, FontStyleBold, UnitPixel);
            g.DrawString(label, -1, &nameFont, PointF(cx, cy), &center,
                         unlocked ? &labelBrush : &dimBrush);
        }

        if (g_aimSkill == si) {
            Pen aimPen(Gdiplus::Color(220, 255, 200, 92), 3.0f);
            g.DrawEllipse(&aimPen, cx - r - 5, cy - r - 5, (r + 5) * 2, (r + 5) * 2);
        }
    }

    // 摇杆提示（和右下按键组一起上抬 44px，保持两侧拇指落在同一水平线）
    Pen joyPen(Gdiplus::Color(90, 140, 190, 235), 1.5f);
    g.DrawEllipse(&joyPen, 28.0f, static_cast<float>(H) - 222.0f, 130.0f, 130.0f);
    SolidBrush knob(Gdiplus::Color(200, 46, 123, 181));
    g.FillEllipse(&knob, 93.0f + g_joyX * 38.0f - 25.0f,
                  static_cast<float>(H) - 157.0f + g_joyY * 38.0f - 25.0f, 50.0f, 50.0f);
}

// -----------------------------------------------------------------------------
//  渲染一帧到指定 Graphics（世界坐标 → 屏幕坐标）
// -----------------------------------------------------------------------------
void renderFrame(Graphics& g, int W, int H) {
    SolidBrush bg(Gdiplus::Color(255, 5, 8, 13));
    g.FillRectangle(&bg, 0, 0, W, H);
    if (g_world == nullptr || W <= 0 || H <= 0) return;

    // 视口跟着窗口比例走：宽度固定 VIEW_W，高度按窗口实际宽高比换算。
    // 这样摄像机居中、边界 clamp 都用当前视口，画面精确铺满窗口且不变形；
    // 窗口被拉伸时也不会在上下留黑边（网页版也是按容器尺寸设 view 的）。
    const float viewH = VIEW_W * static_cast<float>(H) / static_cast<float>(W);
    g_world->setViewport(VIEW_W, viewH);

    const float scale = static_cast<float>(W) / VIEW_W;
    const float camX = g_world->hud()[HUD_CAMERA_X];
    const float camY = g_world->hud()[HUD_CAMERA_Y];
    const float shake = g_world->hud()[HUD_SHAKE];
    const float ox = shake > 0.05f ? (std::rand() / static_cast<float>(RAND_MAX) - 0.5f) * shake * scale : 0.0f;
    const float oy = shake > 0.05f ? (std::rand() / static_cast<float>(RAND_MAX) - 0.5f) * shake * scale : 0.0f;

    // 世界层：跟随摄像机
    g.ResetTransform();
    g.TranslateTransform(ox - camX * scale, -camY * scale + oy);
    g.ScaleTransform(scale, scale);
    replayList(g, g_world->drawList());

    // UI 层：不跟随摄像机（小地图）
    g.ResetTransform();
    g.ScaleTransform(scale, scale);
    replayList(g, g_world->uiList());

    g.ResetTransform();
    drawHud(g, *g_world, W, H);
}

} // namespace

// -----------------------------------------------------------------------------
//  F11：把窗口拉到屏幕可用高度（竖屏游戏的"伪全屏"），再按一次还原
//  保持 9:16 比例，HUD 就不会被拉变形
// -----------------------------------------------------------------------------
void fitToWorkArea(HWND hwnd, bool restore) {
    static RECT saved = { 0, 0, 0, 0 };
    static bool fitted = false;

    if (!restore && !fitted) {
        GetWindowRect(hwnd, &saved);
        RECT work = { 0, 0, 0, 0 };
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const int availH = work.bottom - work.top;
        const int availW = work.right - work.left;

        int h = availH;
        int w = h * 9 / 16;
        if (w > availW) { w = availW; h = w * 16 / 9; }
        const int x = work.left + (availW - w) / 2;
        const int y = work.top + (availH - h) / 2;
        SetWindowPos(hwnd, nullptr, x, y, w, h, SWP_NOZORDER);
        fitted = true;
    } else if (restore && fitted) {
        SetWindowPos(hwnd, nullptr, saved.left, saved.top,
                     saved.right - saved.left, saved.bottom - saved.top, SWP_NOZORDER);
        fitted = false;
    }
}

void toggleFitToScreen(HWND hwnd) {
    static bool on = false;
    fitToWorkArea(hwnd, on);
    on = !on;
}

// -----------------------------------------------------------------------------
//  窗口过程
// -----------------------------------------------------------------------------
LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_SIZING: {
        // 拖动边框时锁定 9:16，避免画面被拉扁
        RECT* r = reinterpret_cast<RECT*>(lp);
        const int w = r->right - r->left;
        r->bottom = r->top + static_cast<LONG>(w * 16 / 9);
        return TRUE;
    }

    case WM_SIZE:
        g_width = GET_X_LPARAM(lp);
        g_height = GET_Y_LPARAM(lp);
        // 视口跟随客户区比例，摄像机与边界 clamp 立刻用新视口，画面始终铺满窗口
        if (g_world != nullptr && g_width > 0 && g_height > 0) {
            g_world->setViewport(VIEW_W, VIEW_W * static_cast<float>(g_height) / g_width);
        }
        if (g_width > 0 && g_height > 0) {
            delete g_backG;
            delete g_back;
            g_back = new Bitmap(g_width, g_height, PixelFormat32bppARGB);
            g_backG = new Graphics(g_back);
        }
        return 0;

    case WM_LBUTTONDOWN: {
        const int mx = GET_X_LPARAM(lp);
        const int my = GET_Y_LPARAM(lp);
        SetCapture(hwnd);
        const int hit = hitButton(mx, my, g_width, g_height);
        if (hit >= 0) {
            g_mouseDown = false;
            if (hit <= BTN_SKILL2) {
                // 技能键：按住拖动瞄准，松手释放
                g_aimSkill = hit;
                g_aimDragging = false;
                g_aimOrigin.x = mx;
                g_aimOrigin.y = my;
            } else if (hit == BTN_ATTACK) {
                g_world->pressAttack();
            } else if (hit == BTN_HEAL) {
                g_world->useHeal();
            } else if (hit == BTN_SUMMON) {
                g_world->useSummon(0.0f, 0.0f);
            } else if (hit == BTN_RECALL) {
                g_world->useRecall();
            } else if (hit == BTN_TARGET) {
                g_world->setTargetMode((g_world->targetMode() + 1) % 3);
            }
            if (hit > BTN_SKILL2) ReleaseCapture();
            return 0;
        }
        g_mouseDown = true;
        g_mouseOrigin.x = mx;
        g_mouseOrigin.y = my;
        return 0;
    }

    case WM_MOUSEMOVE:
        if (g_aimSkill >= 0) {
            const float dx = static_cast<float>(GET_X_LPARAM(lp) - g_aimOrigin.x);
            const float dy = static_cast<float>(GET_Y_LPARAM(lp) - g_aimOrigin.y);
            const float len = std::sqrt(dx * dx + dy * dy);
            if (len > 14.0f) {
                g_aimDragging = true;
                g_world->setSkillAim(g_aimSkill, dx / len, dy / len);
            }
            return 0;
        }
        if (g_mouseDown) {
            const float dx = static_cast<float>(GET_X_LPARAM(lp) - g_mouseOrigin.x);
            const float dy = static_cast<float>(GET_Y_LPARAM(lp) - g_mouseOrigin.y);
            const float len = std::sqrt(dx * dx + dy * dy);
            const float maxLen = 52.0f;
            const float k = (len > maxLen) ? maxLen / len : 1.0f;
            g_joyX = dx * k / maxLen;
            g_joyY = dy * k / maxLen;
            if (std::fabs(g_joyX) < 0.14f) g_joyX = 0.0f;
            if (std::fabs(g_joyY) < 0.14f) g_joyY = 0.0f;
        }
        return 0;

    case WM_LBUTTONUP:
        if (g_aimSkill >= 0) {
            const float dx = static_cast<float>(GET_X_LPARAM(lp) - g_aimOrigin.x);
            const float dy = static_cast<float>(GET_Y_LPARAM(lp) - g_aimOrigin.y);
            const float len = std::sqrt(dx * dx + dy * dy);
            if (len > 14.0f) {
                g_world->pressSkillDirected(g_aimSkill, dx / len, dy / len);
            } else {
                if (!tryUpgradeSkillOnTap(g_aimSkill)) {
                    g_world->pressSkill(g_aimSkill);   // 轻点 = 自动索敌
                }
            }
            g_world->clearSkillAim();
            g_aimSkill = -1;
            g_aimDragging = false;
            ReleaseCapture();
            return 0;
        }
        g_mouseDown = false;
        g_joyX = g_joyY = 0.0f;
        ReleaseCapture();
        return 0;

    case WM_KEYDOWN:
        switch (wp) {
        case 'A': case VK_LEFT:  g_keyLeft = true; break;
        case 'D': case VK_RIGHT: g_keyRight = true; break;
        case 'W': case VK_UP:    g_keyUp = true; break;
        case 'S': case VK_DOWN:  g_keyDown = true; break;
        case 'J': g_pendingSkill = 0; break;
        case 'K': g_pendingSkill = 1; break;
        case 'L': g_pendingSkill = 2; break;
        case 'Q': g_world->useHeal(); break;              // 恢复
        case 'F': g_world->useSummon(0.0f, 0.0f); break;  // 召唤师技能
        case 'B': {                                      // 买最合适的装备
            Hero* ph = g_world->playerHero();
            if (ph != nullptr) g_world->buyBestFor(*ph);
            break;
        }
        case 'E': g_world->useRecall(); break;           // 回城
        case VK_SPACE: g_world->pressAttack(); break;    // 普攻
        case VK_TAB: g_world->setTargetMode((g_world->targetMode() + 1) % 3); break;
        case '1': g_mode = 0; g_world->start(g_role, GameMode::Duel); break;
        case '2': g_mode = 1; g_world->start(g_role, GameMode::Team3v3); break;
        case '3': g_mode = 2; g_world->start(g_role, GameMode::Team5v5); break;
        case '4': g_mode = 3; g_world->start(g_role, GameMode::Adventure); break;
        case 'R': g_world->start(g_role, static_cast<GameMode>(g_mode)); break;
        case VK_F11: toggleFitToScreen(hwnd); break;
        case VK_ESCAPE: PostQuitMessage(0); break;
        }
        return 0;

    case WM_KEYUP:
        switch (wp) {
        case 'A': case VK_LEFT:  g_keyLeft = false; break;
        case 'D': case VK_RIGHT: g_keyRight = false; break;
        case 'W': case VK_UP:    g_keyUp = false; break;
        case 'S': case VK_DOWN:  g_keyDown = false; break;
        }
        return 0;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        if (g_backG != nullptr) {
            renderFrame(*g_backG, g_width, g_height);
            Graphics screen(hdc);
            screen.DrawImage(g_back, 0, 0);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// -----------------------------------------------------------------------------
//  无头渲染：给 CI / 截图用
// -----------------------------------------------------------------------------
static int runShot(const wchar_t* path, int seconds, int W = 540, int H = 960) {
    World world;
    world.start(g_role);
    world.setViewport(VIEW_W, VIEW_H);

    // 一个简单的"自动玩家"，让画面里真的在打仗
    for (int i = 0; i < seconds * 60; ++i) {
        const float t = i / 60.0f;
        world.setMoveInput(0.0f, t < 5.5f ? -1.0f : 0.0f);
        if (i % 40 == 0) world.pressSkill(0);
        if (i % 90 == 0) world.pressSkill(1);
        if (i % 150 == 0) world.pressSkill(2);
        world.update(1.0f / 60.0f);
    }
    world.setMoveInput(0.0f, 0.0f);

    g_world = &world;
    Bitmap bmp(W, H, PixelFormat32bppARGB);
    Graphics g(&bmp);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    renderFrame(g, W, H);

    CLSID pngClsid;
    CLSIDFromString(L"{557CF406-1A04-11D3-9A73-0000F81EF32E}", &pngClsid);
    const Status st = bmp.Save(path, &pngClsid, nullptr);
    g_world = nullptr;
    return st == Ok ? 0 : 1;
}

// -----------------------------------------------------------------------------
//  入口
// -----------------------------------------------------------------------------
int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, LPWSTR, int) {
    GdiplusStartupInput gdiIn;
    ULONG_PTR token = 0;
    GdiplusStartup(&token, &gdiIn, nullptr);
    SetProcessDPIAware();

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc >= 3 && wcscmp(argv[1], L"--shot") == 0) {
        const int secs = (argc >= 4) ? _wtoi(argv[3]) : 30;
        // 可选宽高：--shot out.png 30 W H，用来验证任意窗口比例下画面铺满
        const int shotW = (argc >= 6) ? _wtoi(argv[4]) : 540;
        const int shotH = (argc >= 6) ? _wtoi(argv[5]) : 960;
        const int rc = runShot(argv[2], secs, shotW, shotH);
        GdiplusShutdown(token);
        return rc;
    }

    initSounds();
    g_world = new World();
    g_world->start(g_role);
    g_world->setViewport(VIEW_W, VIEW_H);

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wndProc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"VerticalRiftWindow";
    RegisterClassExW(&wc);

    // 默认窗口：铺满屏幕可用高度、保持 9:16 并居中，画面一打开就占满窗口。
    // 视口/viewW_、渲染 scale 都用 VIEW_W/VIEW_H，与 9:16 精确对应，不留黑边。
    RECT work = { 0, 0, 0, 0 };
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const int availH = work.bottom - work.top;
    const int availW = work.right - work.left;
    // 客户区目标高度 = 可用高度扣掉标题栏，让整个窗口刚好落在工作区内
    RECT probe = { 0, 0, 0, 0 };
    AdjustWindowRect(&probe, WS_OVERLAPPEDWINDOW & ~WS_MAXIMIZEBOX, FALSE);
    const int chromeH = (probe.bottom - probe.top);
    const int chromeW = (probe.right - probe.left);
    int winH = availH - chromeH;
    int winW = static_cast<int>(static_cast<float>(winH) * VIEW_W / VIEW_H);
    if (winW + chromeW > availW) {
        winW = availW - chromeW;
        winH = static_cast<int>(static_cast<float>(winW) * VIEW_H / VIEW_W);
    }

    RECT rc = { 0, 0, winW, winH };
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW & ~WS_MAXIMIZEBOX, FALSE);
    const int outerW = rc.right - rc.left;
    const int outerH = rc.bottom - rc.top;
    const int winX = work.left + (availW - outerW) / 2;
    const int winY = work.top + (availH - outerH) / 2;
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"竖屏峡谷 · Vertical Rift",
                                WS_OVERLAPPEDWINDOW,
                                winX, winY, outerW, outerH,
                                nullptr, nullptr, hinst, nullptr);
    // 默认最大化铺满屏幕：画面用动态视口等比铺满、不变形；
    // 想要竖屏 9:16 的取景可随时按 F11 切回。
    ShowWindow(hwnd, SW_MAXIMIZE);

    LARGE_INTEGER freq, prev;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&prev);

    MSG msg;
    for (;;) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                delete g_backG;
                delete g_back;
                delete g_world;
                GdiplusShutdown(token);
                return 0;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        // 输入合成
        float ix = g_joyX, iy = g_joyY;
        if (g_keyLeft)  ix -= 1.0f;
        if (g_keyRight) ix += 1.0f;
        if (g_keyUp)    iy -= 1.0f;
        if (g_keyDown)  iy += 1.0f;
        g_world->setMoveInput(ix, iy);

        if (g_pendingSkill >= 0) {
            g_world->pressSkill(g_pendingSkill);
            g_pendingSkill = -1;
        }

        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        float dt = static_cast<float>(now.QuadPart - prev.QuadPart) / static_cast<float>(freq.QuadPart);
        prev = now;
        dt = clampf(dt, 0.0f, 0.05f);

        g_world->update(dt);

        // 音效：C++ 只发事件码，这里翻译成内存 WAV 播出去
        for (int ev : g_world->sfxEvents()) playEvent(ev, dt);
        g_world->clearSfx();

        InvalidateRect(hwnd, nullptr, FALSE);
        Sleep(1);
    }
}
