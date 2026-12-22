// SPDX-License-Identifier: LGPL-2.1-or-later
// Copyright (C) 2026 PR3DAT0R. Part of C4Widescreen; see LICENSE and NOTICE.md.
// C4Widescreen - high-resolution HUD and map art (v42).
//
// The game's HUD pictures are 16-64 pixel images that it stretches 2-8x on a modern screen. These are
// new drawings of the same pictures, made of lines, boxes, discs and rings in the original's pixel
// coordinates, rendered at 4x or 8x when the game creates the texture. The drawings are laid out exactly
// like the originals (several of these images are atlases the game cuts pieces from), so nothing else
// changes. Self-contained: no Windows or Direct3D here, so it also builds for previews.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace art {

struct P { float x, y; };

// Rendered with 4x4 samples per output pixel; colour is white (1) or black (0), alpha "over".
class Canvas
{
public:
    Canvas(int srcW, int srcH, int scale) : sw(srcW), sh(srcH), m(scale), W(srcW * scale), H(srcH * scale),
        L((size_t)W * H * 3, 0.0f), A((size_t)W * H, 0.0f) {}
    // colour for shapes drawn with col = kRGB (otherwise col is a grey level, 1 = white)
    void Colour(int r, int g, int b) { cr = r / 255.0f; cg = g / 255.0f; cb = b / 255.0f; }
    int Width() const { return W; }
    int Height() const { return H; }

    void Line(std::initializer_list<P> pts, float w, float a, float col = 1.0f) { Path(std::vector<P>(pts), false, w, a, col); }
    void Loop(std::initializer_list<P> pts, float w, float a, float col = 1.0f) { Path(std::vector<P>(pts), true, w, a, col); }
    void Path(const std::vector<P>& p, bool closed, float w, float a, float col = 1.0f)
    {
        if (p.size() < 2) return;
        float r = w * 0.5f;
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        for (const P& q : p) { x0 = fminf(x0, q.x); y0 = fminf(y0, q.y); x1 = fmaxf(x1, q.x); y1 = fmaxf(y1, q.y); }
        size_t n = p.size(), segs = closed ? n : n - 1;
        Shade(x0 - r, y0 - r, x1 + r, y1 + r, a, col, [&](float x, float y) {
            for (size_t i = 0; i < segs; ++i)
                if (SegDist2(x, y, p[i], p[(i + 1) % n]) <= r * r) return true;
            return false; });
    }
    void Fill(std::initializer_list<P> pts, float a, float col = 1.0f) { FillV(std::vector<P>(pts), a, col); }
    void FillV(const std::vector<P>& p, float a, float col = 1.0f)
    {
        if (p.size() < 3) return;
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        for (const P& q : p) { x0 = fminf(x0, q.x); y0 = fminf(y0, q.y); x1 = fmaxf(x1, q.x); y1 = fmaxf(y1, q.y); }
        Shade(x0, y0, x1, y1, a, col, [&](float x, float y) {
            bool in = false;
            for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
                if (((p[i].y > y) != (p[j].y > y)) && (x < (p[j].x - p[i].x) * (y - p[i].y) / (p[j].y - p[i].y) + p[i].x)) in = !in;
            return in; });
    }
    void Rect(float x0, float y0, float x1, float y1, float a, float col = 1.0f)
    {
        Shade(x0, y0, x1, y1, a, col, [&](float x, float y) { return x >= x0 && x < x1 && y >= y0 && y < y1; });
    }
    // outline centred on the rectangle's edges
    void Box(float x0, float y0, float x1, float y1, float w, float a, float col = 1.0f)
    {
        Loop({ { x0, y0 }, { x1, y0 }, { x1, y1 }, { x0, y1 } }, w, a, col);
    }
    void Disc(float cx, float cy, float rx, float ry, float a, float col = 1.0f)
    {
        Shade(cx - rx, cy - ry, cx + rx, cy + ry, a, col, [&](float x, float y) {
            float dx = (x - cx) / rx, dy = (y - cy) / ry; return dx * dx + dy * dy <= 1.0f; });
    }
    // circle outline; optional arc from a0 to a1 degrees (0 = right, 90 = down)
    void Ring(float cx, float cy, float rad, float w, float a, float col = 1.0f, float a0 = 0.0f, float a1 = 360.0f)
    {
        float r = w * 0.5f;
        bool full = a1 - a0 >= 359.9f;
        const float d2r = 3.14159265f / 180.0f;
        P e0 = { cx + rad * cosf(a0 * d2r), cy + rad * sinf(a0 * d2r) }, e1 = { cx + rad * cosf(a1 * d2r), cy + rad * sinf(a1 * d2r) };
        Shade(cx - rad - r, cy - rad - r, cx + rad + r, cy + rad + r, a, col, [&](float x, float y) {
            float dx = x - cx, dy = y - cy;
            if (full) return fabsf(sqrtf(dx * dx + dy * dy) - rad) <= r;
            float ang = atan2f(dy, dx) / d2r; if (ang < 0) ang += 360.0f;
            float t = ang; while (t < a0) t += 360.0f;
            if (t <= a1) return fabsf(sqrtf(dx * dx + dy * dy) - rad) <= r;
            float d0 = (x - e0.x) * (x - e0.x) + (y - e0.y) * (y - e0.y), d1 = (x - e1.x) * (x - e1.x) + (y - e1.y) * (y - e1.y);
            return fminf(d0, d1) <= r * r; });
    }

    // A8R8G8B8 pixels, top row first. premul: colour scaled by alpha (for images stored that way).
    std::vector<uint32_t> Pixels(bool premul) const
    {
        std::vector<uint32_t> out((size_t)W * H);
        for (size_t i = 0; i < out.size(); ++i)
        {
            float a = A[i] > 1.0f ? 1.0f : A[i];
            uint32_t ch[3];
            for (int k = 0; k < 3; ++k)
            {
                float c = a > 1e-4f ? L[i * 3 + k] / A[i] : 1.0f;
                if (premul) c *= a;
                ch[k] = (uint32_t)(fminf(c, 1.0f) * 255.0f + 0.5f);
            }
            uint32_t ai = (uint32_t)(a * 255.0f + 0.5f);
            out[i] = (ai << 24) | (ch[0] << 16) | (ch[1] << 8) | ch[2];
        }
        return out;
    }

private:
    int sw, sh, m, W, H;
    std::vector<float> L, A;          // L: colour x alpha, 3 per pixel
    float cr = 1, cg = 1, cb = 1;

    static float SegDist2(float x, float y, P a, P b)
    {
        float vx = b.x - a.x, vy = b.y - a.y, wx = x - a.x, wy = y - a.y;
        float l2 = vx * vx + vy * vy, t = l2 > 0 ? (wx * vx + wy * vy) / l2 : 0.0f;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        float dx = wx - t * vx, dy = wy - t * vy;
        return dx * dx + dy * dy;
    }
    template <class F> void Shade(float x0, float y0, float x1, float y1, float a, float col, F inside)
    {
        int px0 = (int)floorf(x0 * m) - 1, py0 = (int)floorf(y0 * m) - 1, px1 = (int)ceilf(x1 * m) + 1, py1 = (int)ceilf(y1 * m) + 1;
        px0 = px0 < 0 ? 0 : px0; py0 = py0 < 0 ? 0 : py0; px1 = px1 > W ? W : px1; py1 = py1 > H ? H : py1;
        const float inv = 1.0f / m;
        for (int py = py0; py < py1; ++py)
            for (int px = px0; px < px1; ++px)
            {
                int hits = 0;
                for (int sy = 0; sy < 4; ++sy)
                    for (int sx = 0; sx < 4; ++sx)
                        hits += inside((px + (sx + 0.5f) * 0.25f) * inv, (py + (sy + 0.5f) * 0.25f) * inv) ? 1 : 0;
                if (!hits) continue;
                float ca = a * hits / 16.0f;
                size_t i = (size_t)py * W + px;
                float c3[3] = { col, col, col };
                if (col < 0) { c3[0] = cr; c3[1] = cg; c3[2] = cb; }
                for (int k = 0; k < 3; ++k) L[i * 3 + k] = L[i * 3 + k] * (1.0f - ca) + c3[k] * ca;
                A[i] = A[i] * (1.0f - ca) + ca;
            }
    }
};

static const float kRGB = -1.0f;      // col value: use the canvas colour

// mirror helper for the symmetric atlas pieces
inline std::vector<P> MirrorX(std::vector<P> p, float axis2) { for (P& q : p) q.x = axis2 - q.x; return p; }

// ---------------------------------------------------------------------------
// The pictures
// ---------------------------------------------------------------------------
static const float kOut = 1.0f, kBody = 0.28f;

// Map symbols: 8 icons of 16x16 stacked vertically (TSDicon.tga). White, stored premultiplied.
inline void DrawTsdIcons(Canvas& c)
{
    for (int i = 0; i < 8; ++i)
    {
        float o = 16.0f * i;
        auto F = [&](std::initializer_list<P> pts) { std::vector<P> v(pts); for (P& q : v) q.y += o; c.FillV(v, 1.0f); };
        switch (i)
        {
        case 0: c.Rect(4, o + 4, 12, o + 12, 1); break;                                       // square
        case 1: c.Rect(7, o + 1, 9, o + 5, 1); c.Disc(8, o + 8, 4, 4, 1); break;                  // pin + disc
        case 2: c.Rect(7, o + 1, 9, o + 6, 1); F({ { 8, 4.6f }, { 12.2f, 12 }, { 3.8f, 12 } }); break;   // pin + triangle
        case 3: c.Rect(7, o + 1, 9, o + 12, 1); c.Rect(4, o + 7, 12, o + 9, 1); break;          // cross
        case 4: c.Rect(7, o + 1, 9, o + 6, 1);                                                  // pin + diamond
                F({ { 8, 4.4f }, { 11, 7 }, { 14, 7 }, { 14, 9 }, { 8, 14.6f }, { 2, 9 }, { 2, 7 }, { 5, 7 } }); break;
        case 5: c.Rect(4, o + 4, 6, o + 12, 1); c.Rect(10, o + 4, 12, o + 12, 1); c.Rect(4, o + 7, 12, o + 9, 1); break;   // H
        case 6: c.Ring(8, o + 8, 7.2f, 1.45f, 1); break;                                        // ring
        case 7: c.Line({ { 3.6f, o + 12.6f }, { 8, o + 4.2f }, { 12.4f, o + 12.6f } }, 1.75f, 1); break;   // chevron
        }
    }
}

// Weapon pictures (64x16, white on transparent, alpha only)
inline void DrawCannon(Canvas& c)        // c_hud_20: M197 20 mm cannon
{
    c.Rect(1, 7, 38, 12, 0.2f);
    c.Line({ { 1, 7.5f }, { 38, 7.5f } }, 0.8f, 0.5f);
    c.Line({ { 8, 8.5f }, { 37.5f, 8.5f } }, 0.9f, 0.8f);
    c.Line({ { 8, 10.5f }, { 37.5f, 10.5f } }, 0.8f, 0.6f);
    c.Line({ { 1, 11.6f }, { 38, 11.6f } }, 0.8f, 0.5f);
    for (float x : { 1.5f, 4.5f, 8.5f }) c.Line({ { x, 7 }, { x, 12 } }, 0.9f, 0.8f);
    c.Line({ { 38.6f, 6 }, { 38.6f, 13 } }, 1.1f, kOut);
    c.Box(40, 6.6f, 52, 12.4f, 0.8f, 0.65f);
    c.Ring(44, 9.5f, 1.8f, 0.8f, 0.85f);
    c.Line({ { 46.5f, 9.5f }, { 51.5f, 9.5f } }, 0.7f, 0.5f);
    c.Line({ { 39.5f, 13.5f }, { 52, 13.5f } }, 0.9f, 0.6f);
    c.Rect(53, 5, 62.5f, 12.5f, 0.3f);
    c.Box(52.6f, 4.6f, 62.9f, 13, 1.0f, kOut);
    c.Line({ { 53.8f, 6 }, { 53.8f, 12.6f } }, 0.9f, 0.9f);
    c.Line({ { 56, 2.6f }, { 61, 2.6f } }, 0.8f, 0.45f);
    c.Line({ { 54.5f, 13.6f }, { 60.5f, 13.6f } }, 1.0f, kOut);
    c.Line({ { 55.5f, 14.6f }, { 59.5f, 14.6f } }, 0.8f, 0.55f);
}

inline void DrawArtillery(Canvas& c)     // c_hud_ar: artillery shell
{
    c.Rect(9, 6, 57, 11, kBody);
    c.Line({ { 9, 6.5f }, { 57, 6.5f } }, 0.9f, 0.95f);
    c.Line({ { 9, 10.5f }, { 57, 10.5f } }, 0.9f, 0.75f);
    c.Line({ { 12, 8.5f }, { 50, 8.5f } }, 0.7f, 0.35f);
    c.Fill({ { 0.6f, 8.5f }, { 3, 7.1f }, { 6.5f, 6.1f }, { 10.5f, 6 }, { 10.5f, 11 }, { 6.5f, 10.9f }, { 3, 9.9f } }, 0.92f);
    c.Line({ { 51.5f, 6 }, { 51.5f, 11 } }, 0.9f, 0.8f);
    c.Line({ { 53.6f, 6 }, { 53.6f, 11 } }, 0.8f, 0.6f);
    c.Rect(55, 6, 63, 11, 0.55f);
    c.Rect(57, 4, 61, 12, 0.85f);
    c.Box(57, 4, 61, 12, 0.7f, kOut);
}

inline void DrawHellfire(Canvas& c)      // c_hud_hf: AGM-114 Hellfire
{
    c.Rect(1, 5, 63, 11, kBody);
    c.Line({ { 4, 4.6f }, { 2, 5.2f }, { 0.7f, 7.0f }, { 0.7f, 9.0f }, { 2, 10.8f }, { 4, 11.4f } }, 1.0f, kOut);   // seeker
    c.Line({ { 4, 4.6f }, { 11, 4.6f } }, 0.9f, 0.9f);
    c.Line({ { 4, 11.4f }, { 11, 11.4f } }, 0.9f, 0.9f);
    c.Line({ { 3.4f, 5.5f }, { 3.4f, 10.5f } }, 0.7f, 0.55f);
    c.Line({ { 12.3f, 3.6f }, { 12.3f, 12.4f } }, 1.2f, kOut);
    for (float s : { 1.0f, -1.0f })    // forward fins (top, then mirrored to the bottom)
    {
        auto Y = [&](float y) { return s > 0 ? y : 16.0f - y; };
        c.Loop({ { 10.6f, Y(4) }, { 10.8f, Y(2.4f) }, { 12.5f, Y(1.9f) }, { 14.8f, Y(2.5f) }, { 15.5f, Y(4) } }, 0.8f, 0.65f);
        c.Line({ { 38.5f, Y(3.6f) }, { 42.5f, Y(0.6f) }, { 62.5f, Y(0.6f) }, { 62.5f, Y(4) } }, 1.0f, kOut);   // rear fin
        c.Line({ { 55.6f, Y(0.8f) }, { 55.6f, Y(3.6f) } }, 0.8f, 0.6f);
    }
    c.Line({ { 13, 4.6f }, { 40, 4.6f } }, 0.9f, 0.75f);
    c.Line({ { 13, 11.4f }, { 40, 11.4f } }, 0.9f, 0.75f);
    c.Line({ { 36.6f, 3.6f }, { 36.6f, 12.4f } }, 1.0f, 0.95f);
    c.Line({ { 38.6f, 4 }, { 38.6f, 12 } }, 0.8f, 0.55f);
    c.Line({ { 40, 4.6f }, { 63, 4.6f } }, 0.8f, 0.5f);
    c.Line({ { 40, 11.4f }, { 63, 11.4f } }, 0.8f, 0.5f);
    c.Line({ { 50.6f, 4.5f }, { 50.6f, 11.5f } }, 0.8f, 0.6f);
    c.Line({ { 56.6f, 4.5f }, { 56.6f, 11.5f } }, 0.9f, 0.85f);
    c.Line({ { 62.6f, 3.5f }, { 62.6f, 12.5f } }, 0.9f, 0.85f);
}

inline void DrawHydra(Canvas& c)         // c_hud_hy: Hydra 70 rocket
{
    c.Rect(4.5f, 5.5f, 63, 9.5f, kBody);
    c.Fill({ { 2.2f, 7.5f }, { 5, 5.5f }, { 5, 9.5f } }, kBody);
    c.Line({ { 5, 5.6f }, { 63, 5.6f } }, 0.9f, 0.95f);
    c.Line({ { 4, 9.5f }, { 63, 9.5f } }, 0.9f, 0.95f);
    c.Line({ { 5, 5.6f }, { 2.0f, 7.5f }, { 4, 9.5f } }, 1.0f, kOut);
    c.Line({ { 3.5f, 7.6f }, { 13, 7.6f } }, 0.7f, 0.35f);
    c.Line({ { 15.6f, 5 }, { 15.6f, 10 } }, 0.9f, 0.9f);
    c.Line({ { 18.6f, 5 }, { 18.6f, 10 } }, 1.2f, kOut);
    c.Line({ { 20.8f, 5 }, { 20.8f, 10 } }, 0.9f, 0.85f);
    c.Line({ { 55.6f, 5 }, { 55.6f, 10 } }, 1.0f, kOut);
    c.Box(58.6f, 2.6f, 63.4f, 12.4f, 0.9f, kOut);
}

inline void DrawStinger(Canvas& c)       // c_hud_st: FIM-92 Stinger
{
    c.Rect(1, 6.5f, 63, 9.5f, kBody);
    c.Line({ { 1, 6.6f }, { 63, 6.6f } }, 0.9f, 0.95f);
    c.Line({ { 1, 9.5f }, { 63, 9.5f } }, 0.9f, 0.95f);
    c.Line({ { 0.6f, 6.2f }, { 0.6f, 9.9f } }, 1.0f, kOut);
    for (float x : { 5.6f, 15.6f, 22.6f, 51.6f, 58.6f }) c.Line({ { x, 6.2f }, { x, 9.9f } }, 0.9f, 0.95f);
    c.Line({ { 2, 8 }, { 14, 8 } }, 0.6f, 0.3f);
    c.Ring(11, 3.7f, 1.6f, 0.8f, 0.75f);
    c.Line({ { 11, 5.3f }, { 11, 6.4f } }, 0.8f, 0.75f);
    c.Ring(11, 12.3f, 1.6f, 0.8f, 0.75f);
    c.Line({ { 11, 9.6f }, { 11, 10.7f } }, 0.8f, 0.75f);
    c.Line({ { 7, 10.6f }, { 12, 10.6f } }, 0.9f, 0.85f);
    c.Line({ { 56.6f, 4.2f }, { 56.6f, 6.4f } }, 1.3f, 0.85f);
    c.Line({ { 56.6f, 9.6f }, { 56.6f, 11.8f } }, 1.3f, 0.85f);
}

inline void DrawComancheSide(Canvas& c)  // c_hud_wm: RAH-66 side view (wingman)
{
    c.Fill({ { 5, 12.6f }, { 5.6f, 10.6f }, { 9, 9 }, { 13, 6.6f }, { 20, 5.6f }, { 24, 7 }, { 40, 7.4f }, { 50, 8.4f },
             { 56, 7.6f }, { 56, 11 }, { 48, 12.4f }, { 38, 13 }, { 20, 13.5f }, { 10, 13.8f } }, 0.3f);
    c.Loop({ { 5, 12.6f }, { 5.6f, 10.6f }, { 9, 9 }, { 13, 6.6f }, { 20, 5.6f }, { 24, 7 }, { 40, 7.4f }, { 50, 8.4f },
             { 56, 7.6f }, { 56, 11 }, { 48, 12.4f }, { 38, 13 }, { 20, 13.5f }, { 10, 13.8f } }, 0.8f, 0.8f);
    c.Line({ { 9, 9 }, { 13, 6.4f }, { 19, 5.8f }, { 21.5f, 7.6f } }, 1.0f, kOut);          // canopy
    c.Line({ { 14.5f, 6.4f }, { 15.5f, 9.2f } }, 0.7f, 0.6f);
    c.Disc(29, 5.6f, 6, 1.7f, 0.75f);                                                        // engine fairing / hub
    c.Rect(27.5f, 2.8f, 30.5f, 5, 0.8f);                                                     // mast
    c.Line({ { 2, 3.9f }, { 47.5f, 0.4f } }, 0.8f, 0.55f);                                   // main rotor
    c.Line({ { 13, 10.6f }, { 37, 10.6f } }, 1.2f, 0.85f);                                   // weapons bay door
    c.Ring(59.2f, 8.8f, 3.1f, 1.0f, 0.9f);                                                   // fan-in-fin
    c.Line({ { 58, 6 }, { 61.2f, 0.6f } }, 1.3f, 0.9f);                                      // vertical fin
    c.Line({ { 3, 14.3f }, { 16.5f, 14.3f } }, 1.3f, 0.95f);                                 // chin gun
    c.Line({ { 9, 15.3f }, { 14, 15.3f } }, 0.8f, 0.5f);                                     // wheel
}

// Damage helicopter (front view), cut by the game from these atlases: piece positions must not move.
inline void DrawFrontB(Canvas& c)        // c_frnt_b 64x16: side bodies (left piece, right piece)
{
    for (int side = 0; side < 2; ++side)
    {
        auto M = [&](std::vector<P> v) { return side == 0 ? v : MirrorX(v, 56.1f); };
        if (side == 0) c.Line({ { 12.4f, 1.2f }, { 2.6f, 6.8f }, { 2.6f, 10.6f } }, 0.9f, 0.9f);   // outer roof and wall
        else           c.Line({ { 47.8f, 1.2f }, { 53.5f, 6.4f }, { 53.5f, 10.6f } }, 0.9f, 0.9f);
        c.Path(M({ { 13, 4.4f }, { 5, 8.6f }, { 5.5f, 10.6f } }), false, 0.9f, 0.8f);      // inner roof
        c.Path(M({ { 10, 4.3f }, { 13.6f, 4.3f }, { 13.6f, 7.6f } }), false, 0.85f, 0.85f);  // top and wall of the box
        c.Path(M({ { 7.5f, 9 }, { 14.5f, 8.4f } }), false, 0.6f, 0.4f);
        float bx = side == 0 ? 9.9f : 56.1f - 9.9f, sx = side == 0 ? 6.0f : 56.1f - 6.0f;
        c.Disc(bx, 7.9f, 0.95f, 1.15f, 0.95f);
        c.Disc(sx, 9.8f, 0.95f, 0.95f, 0.95f);
    }
}

inline void DrawFrontE(Canvas& c)        // c_frnt_e 128x16: stub wings with missile tubes
{
    for (int side = 0; side < 2; ++side)
    {
        auto X = [&](float x) { return side == 0 ? x : 74.0f - x; };
        float a = fminf(X(4), X(21.5f)), b = fmaxf(X(4), X(21.5f));
        c.Rect(a, 1, b, 4, 0.3f);
        c.Line({ { a, 1.5f }, { b, 1.5f } }, 0.9f, 0.85f);
        c.Line({ { a, 3.5f }, { b, 3.5f } }, 0.9f, 0.85f);
        c.Line({ { X(4.5f), 1.5f }, { X(4.5f), 3.5f } }, 0.9f, 0.9f);
        c.Line({ { X(4.5f), 3.8f }, { X(4.5f), 5.2f } }, 0.8f, 0.7f);
        for (float tx : { 2.0f, 7.0f })
            for (float ty : { 5.0f, 11.0f })
            {
                float x0 = fminf(X(tx - 1.5f), X(tx + 1.5f)), x1 = fmaxf(X(tx - 1.5f), X(tx + 1.5f));
                c.Box(x0, ty + 0.4f, x1, ty + 3.6f, 0.8f, 0.75f);
                c.Rect(x0 + 0.6f, ty + 1.8f, x1 - 0.6f, ty + 3.2f, 0.9f);
            }
        float bx0 = fminf(X(1), X(8)), bx1 = fmaxf(X(1), X(8));
        c.Line({ { bx0, 10.5f }, { bx1, 10.5f } }, 1.0f, 0.9f);
    }
}

inline void DrawFrontG(Canvas& c)        // c_frnt_g 64x16: gear legs / pylons
{
    for (int side = 0; side < 2; ++side)
    {
        auto X = [&](float x) { return side == 0 ? x : 41.0f - x; };
        c.Line({ { X(0.6f), 6.5f }, { X(0.6f), 13.5f } }, 0.8f, 0.7f);
        c.Line({ { X(2.8f), 6.5f }, { X(2.8f), 12.5f } }, 0.8f, 0.75f);
        c.Line({ { X(0.6f), 6.5f }, { X(2.8f), 6.5f } }, 0.6f, 0.5f);
        c.Line({ { X(9.2f), 1 }, { X(5.6f), 5.5f }, { X(5.5f), 7 } }, 0.9f, 0.8f);
        c.Line({ { X(10.8f), 4.6f }, { X(3.8f), 10.4f } }, 1.4f, 0.75f);
        c.Line({ { X(3.4f), 10 }, { X(3.2f), 12.6f } }, 0.8f, 0.6f);
    }
}

inline void DrawFrontR(Canvas& c)        // c_frnt_r 128x16: main rotor (front view)
{
    for (int side = 0; side < 2; ++side)
    {
        auto X = [&](float x) { return side == 0 ? x : 88.0f - x; };
        float a = fminf(X(1), X(37.8f)), b = fmaxf(X(1), X(37.8f));
        c.Rect(a, 1.5f, b, 4.5f, 0.25f);
        c.Line({ { a, 1.6f }, { b, 1.6f } }, 0.8f, 0.4f);
        c.Line({ { a, 4.5f }, { b, 4.5f } }, 0.9f, 0.7f);
        c.Line({ { X(1.6f), 1.6f }, { X(1.6f), 4.5f } }, 1.0f, kOut);
    }
    c.Rect(38.5f, 2, 50.5f, 6, 0.2f);
    c.Box(37.9f, 1.6f, 51, 6.4f, 1.0f, kOut);
}

inline void DrawFrontT(Canvas& c)        // c_frnt_t 64x16: tail (end plates and fin)
{
    c.Line({ { 2.6f, 1 }, { 2.6f, 5 } }, 1.0f, 0.9f);
    c.Line({ { 3.2f, 5 }, { 3.2f, 10.5f } }, 0.9f, 0.85f);
    c.Line({ { 2.6f, 5.6f }, { 36.4f, 5.6f } }, 1.1f, 0.95f);
    c.Line({ { 3.5f, 6.6f }, { 35.5f, 6.6f } }, 0.7f, 0.3f);
    c.Line({ { 18.9f, 5 }, { 18.9f, 11.5f } }, 1.5f, 0.9f);
    c.Line({ { 36.6f, 1 }, { 36.6f, 5 } }, 1.0f, 0.9f);
    c.Line({ { 36.4f, 5 }, { 36.4f, 10.5f } }, 0.9f, 0.85f);
}

inline void DrawFrontC(Canvas& c)        // c_frnt_c 32x64: canopy (top) and chin turret (bottom)
{
    c.Line({ { 9, 1.5f }, { 15.5f, 1.5f } }, 0.8f, 0.55f);
    c.Rect(9, 2.5f, 15.5f, 15, 0.12f);
    c.Loop({ { 8.8f, 2.2f }, { 15.4f, 2.2f }, { 15.4f, 15.4f }, { 8.8f, 15.4f } }, 0.9f, 0.95f);
    c.Line({ { 7.5f, 4.4f }, { 17, 4.4f } }, 0.8f, 0.6f);
    for (int side = 0; side < 2; ++side)
    {
        auto M = [&](std::vector<P> v) { return side == 0 ? v : MirrorX(v, 23.6f); };
        c.Path(M({ { 8.6f, 2.5f }, { 7.3f, 4 }, { 0.8f, 18.5f }, { 0.7f, 21 }, { 2.6f, 22.4f } }), false, 0.9f, 0.9f);
        c.Path(M({ { 8.2f, 5 }, { 2.3f, 18.4f } }), false, 0.7f, 0.55f);
        c.Path(M({ { 8.6f, 15.4f }, { 2.9f, 21.5f } }), false, 0.9f, 0.85f);
    }
    // chin turret
    c.Loop({ { 9, 22.6f }, { 13.5f, 22.6f }, { 15.6f, 24.6f }, { 7.8f, 24.6f } }, 0.9f, 0.9f);
    c.Fill({ { 7.2f, 25.4f }, { 16.4f, 25.4f }, { 19.6f, 29.4f }, { 18, 32 }, { 16, 34.3f }, { 7.6f, 34.3f }, { 5.2f, 32 }, { 3.6f, 29.4f } }, 0.08f);
    c.Loop({ { 7.2f, 25.4f }, { 16.4f, 25.4f }, { 19.6f, 29.4f }, { 18, 32 }, { 16, 34.3f }, { 7.6f, 34.3f }, { 5.2f, 32 }, { 3.6f, 29.4f } }, 1.0f, 0.9f);
    c.Loop({ { 7.6f, 34.6f }, { 16.6f, 34.6f }, { 14.6f, 39.4f }, { 9.6f, 39.4f } }, 0.9f, 0.9f);
}

inline void DrawFrontM(Canvas& c)        // c_frnt_m 64x32: fuselage sides (mirror pieces)
{
    for (int side = 0; side < 2; ++side)
    {
        auto M = [&](std::vector<P> v) { return side == 0 ? v : MirrorX(v, 37.8f); };
        c.Path(M({ { 5.5f, 1 }, { 2.8f, 7.8f }, { 9.3f, 21 } }), false, 0.9f, 0.85f);
        c.Path(M({ { 9.3f, 21.4f }, { 14, 21.4f } }), false, 1.0f, 0.85f);
    }
}

inline void DrawFrontN(Canvas& c)        // c_frnt_n 64x32: lower body and landing gear
{
    c.Line({ { 10.6f, 1.4f }, { 25.6f, 1.4f } }, 0.8f, 0.45f);
    c.Line({ { 10.6f, 1 }, { 9.6f, 6.2f } }, 0.9f, 0.85f);
    c.Line({ { 25.6f, 1 }, { 26.6f, 6.2f } }, 0.9f, 0.85f);
    c.Line({ { 8.4f, 6.5f }, { 28, 6.5f } }, 1.0f, 0.9f);
    c.Line({ { 8, 6.8f }, { 4.6f, 12.2f } }, 0.9f, 0.85f);
    c.Line({ { 28.4f, 6.8f }, { 31, 12.2f } }, 0.9f, 0.85f);
    c.Loop({ { 4.8f, 12.2f }, { 9.5f, 15.4f }, { 4.6f, 19.6f }, { 2.6f, 17 }, { 2.8f, 13.4f } }, 0.9f, 0.85f);
    c.Line({ { 2.4f, 15.5f }, { 9.6f, 15.5f } }, 1.0f, 0.95f);
    c.Loop({ { 30.8f, 12.2f }, { 33.6f, 14.4f }, { 33.6f, 17.6f }, { 31.6f, 19.6f }, { 28.4f, 16.4f }, { 25.6f, 14.6f }, { 28.6f, 13.2f } }, 0.9f, 0.85f);
    c.Line({ { 25.8f, 15.5f }, { 33.6f, 15.5f } }, 1.0f, 0.95f);
}

// Reticles: white lines with a dark shadow to the lower right (alpha 0.75), like the originals.
struct Shadowed
{
    Canvas& c;
    void Line(std::initializer_list<P> p, float w) { std::vector<P> v(p), s(p); for (P& q : s) { q.x += 0.9f; q.y += 0.9f; }
        c.Path(s, false, w + 0.5f, 0.75f, 0.0f); c.Path(v, false, w, 1.0f); }
    void Loop(std::initializer_list<P> p, float w) { std::vector<P> v(p), s(p); for (P& q : s) { q.x += 0.9f; q.y += 0.9f; }
        c.Path(s, true, w + 0.5f, 0.75f, 0.0f); c.Path(v, true, w, 1.0f); }
    void Rect(float x0, float y0, float x1, float y1, bool border = false)
    {
        if (border) c.Rect(x0 - 1, y0 - 1, x1 + 1, y1 + 1, 0.75f, 0.0f);
        else c.Rect(x0 + 0.9f, y0 + 0.9f, x1 + 0.9f, y1 + 0.9f, 0.75f, 0.0f);
        c.Rect(x0, y0, x1, y1, 1.0f);
    }
    void Ring(float cx, float cy, float r, float w, float a0 = 0, float a1 = 360)
    { c.Ring(cx + 0.9f, cy + 0.9f, r, w + 0.5f, 0.75f, 0.0f, a0, a1); c.Ring(cx, cy, r, w, 1.0f, 1.0f, a0, a1); }
};

inline void DrawRet20mm(Canvas& c)       // coma20mm 64x64
{
    Shadowed s{ c };
    s.Rect(32, 9, 34, 25, true); s.Rect(32, 39, 34, 55, true);
    s.Rect(10, 31, 26, 33, true); s.Rect(40, 31, 56, 33, true);
}
inline void DrawRetArti(Canvas& c)       // comaarti 64x64
{
    Shadowed s{ c };
    s.Loop({ { 32.5f, 7.8f }, { 56.6f, 31 }, { 32.5f, 54.4f }, { 8.4f, 31 } }, 2.2f);
    s.Rect(31.5f, 30, 33.5f, 32);
}
inline void DrawRetCent(Canvas& c)       // comacent 64x32
{
    Shadowed s{ c };
    s.Line({ { 2.5f, 11 }, { 24, 11 }, { 24, 20.5f } }, 2.0f);
    s.Line({ { 62.5f, 11 }, { 41, 11 }, { 41, 20.5f } }, 2.0f);
}
inline void DrawRetHydra(Canvas& c)      // comahydr 32x32
{
    Shadowed s{ c };
    s.Line({ { 9.5f, 3 }, { 22.5f, 3 } }, 2.0f); s.Line({ { 16, 3 }, { 16, 12.5f } }, 2.0f);
    s.Line({ { 16, 19.5f }, { 16, 29 } }, 2.0f); s.Line({ { 9.5f, 29 }, { 22.5f, 29 } }, 2.0f);
}
inline void DrawRetLaser(Canvas& c)      // comalasr 64x64
{
    Shadowed s{ c };
    for (float q : { 0.0f, 90.0f, 180.0f, 270.0f }) s.Ring(32.6f, 32, 17.6f, 1.7f, q + 14, q + 78);
    s.Rect(32, 31, 34, 33);
}
inline void DrawRetStinger(Canvas& c)    // comastng 64x64
{
    Shadowed s{ c };
    s.Ring(32.6f, 31.6f, 17.1f, 1.1f);
    s.Ring(32.6f, 31.6f, 14.9f, 1.1f);
    s.Line({ { 32.6f, 20 }, { 32.6f, 25 } }, 1.1f); s.Line({ { 32.6f, 38 }, { 32.6f, 43 } }, 1.1f);
    s.Line({ { 21, 31.6f }, { 26, 31.6f } }, 1.1f); s.Line({ { 39.2f, 31.6f }, { 44.2f, 31.6f } }, 1.1f);
    s.Rect(32, 31, 33.2f, 32.2f);
}
inline void DrawRetWing(Canvas& c)       // comawing 128x32
{
    Shadowed s{ c };
    s.Rect(63, 1, 66, 3); s.Rect(63, 5, 66, 7);
    s.Line({ { 15.5f, 13 }, { 58, 13 }, { 42, 30 } }, 2.2f);
    s.Line({ { 113.5f, 13 }, { 71, 13 }, { 87, 30 } }, 2.2f);
    s.Rect(63, 22, 66, 24); s.Rect(63, 26, 66, 28);
}

// Artificial horizon (v46). c_AH_01 64x64: the attitude frame, white at low alpha (the game tints it).
inline void DrawHorizonFrame(Canvas& c)
{
    const float fa = 0.5f;
    c.Line({ { 5.5f, 1.0f }, { 58.5f, 1.0f } }, 1.3f, 0.38f);                    // top edge
    c.Line({ { 29.5f, 0.2f }, { 29.5f, 1.6f } }, 0.9f, 0.75f);                   // centre marks
    c.Line({ { 33.0f, 0.2f }, { 33.0f, 1.6f } }, 0.9f, 0.75f);
    c.Line({ { 5.6f, 1 }, { 5.6f, 42 } }, 1.0f, fa);                              // sides
    c.Line({ { 58.4f, 1 }, { 58.4f, 42 } }, 1.0f, fa);
    std::vector<P> arc;                                                           // bottom: half an ellipse
    for (int i = 0; i <= 48; ++i)
    {
        float t = 3.14159265f * i / 48.0f;
        arc.push_back({ 32.0f - 26.4f * cosf(t), 42.0f + 20.6f * sinf(t) });
    }
    c.Path(arc, false, 1.0f, fa);
    for (float deg : { 30.0f, 60.0f, 120.0f, 150.0f })                            // ticks on the arc
    {
        float t = deg * 3.14159265f / 180.0f, x = 32.0f - 26.4f * cosf(t), y = 42.0f + 20.6f * sinf(t);
        float nx = -cosf(t) * 20.6f, ny = sinf(t) * 26.4f, l = sqrtf(nx * nx + ny * ny); nx /= l; ny /= l;
        c.Line({ { x, y }, { x + nx * 1.8f, y + ny * 1.8f } }, 0.9f, 0.6f);
    }
    c.Line({ { 32.5f, 61.2f }, { 32.5f, 63.6f } }, 1.6f, 0.85f);                 // bottom centre
    c.Line({ { 1.6f, 31.5f }, { 5, 31.5f } }, 1.1f, 0.6f);                       // side ticks
    c.Line({ { 59, 31.5f }, { 62.4f, 31.5f } }, 1.1f, 0.6f);
    c.Line({ { 13.2f, 31.5f }, { 27, 31.5f }, { 29.6f, 34.0f }, { 32.5f, 31.6f }, { 35.4f, 34.0f }, { 38, 31.5f }, { 52.8f, 31.5f } }, 1.15f, 0.88f);
}

// c_AH_02 128x128: the moving ball: green sky with the pitch ladder, horizon line, black ground.
inline void DrawHorizonLadder(Canvas& c)
{
    c.Colour(63, 163, 88);  c.Rect(0, 0, 128, 63, 1, kRGB);                     // sky
    c.Colour(0, 0, 0);      c.Rect(0, 65, 128, 128, 1, kRGB);                   // ground
    c.Colour(73, 186, 62);  c.Rect(0, 63, 128, 64, 1, kRGB);                    // horizon line
    c.Colour(60, 145, 0);   c.Rect(0, 64, 128, 65, 1, kRGB);
    for (int i = 0; i < 6; ++i)
    {
        float y = 9.5f + 9.0f * i;                                               // above the horizon
        c.Colour(80, 186, 70);   c.Line({ { 47.5f, y + 1 }, { 64.5f, y + 1 } }, 0.8f, 0.7f, kRGB);
        c.Colour(102, 212, 44);  c.Line({ { 55.5f, y }, { 72.5f, y } }, 1.15f, 1, kRGB);
        c.Colour(96, 204, 52);
        c.FillV({ { 49.2f, y - 1.4f }, { 53.8f, y - 1.4f }, { 53.8f, y + 1.4f }, { 49.2f, y + 1.4f } }, 0.85f, kRGB);
        c.FillV({ { 81.2f, y - 1.4f }, { 85.8f, y - 1.4f }, { 85.8f, y + 1.4f }, { 81.2f, y + 1.4f } }, 0.85f, kRGB);
        c.Colour(86, 192, 62);   c.Rect(61.5f, y + 3.6f, 65.5f, y + 5.4f, 0.9f, kRGB);
        float g = 73.5f + 9.0f * i;                                              // below: dimmer, dashed
        c.Colour(66, 121, 3);
        c.Line({ { 58.5f, g }, { 74.5f, g } }, 1.0f, 1, kRGB);
        c.Line({ { 77.0f, g }, { 78.5f, g } }, 1.0f, 1, kRGB);
        c.Line({ { 45.5f, g }, { 47.0f, g } }, 1.0f, 0.9f, kRGB);
        c.Colour(92, 140, 12);
        c.FillV({ { 49.2f, g - 1.4f }, { 53.8f, g - 1.4f }, { 53.8f, g + 1.4f }, { 49.2f, g + 1.4f } }, 0.8f, kRGB);
        c.FillV({ { 81.2f, g - 1.4f }, { 85.8f, g - 1.4f }, { 85.8f, g + 1.4f }, { 81.2f, g + 1.4f } }, 0.8f, kRGB);
        c.Colour(70, 110, 8);    c.Rect(62, g - 4.6f, 66, g - 3.2f, 0.9f, kRGB);
    }
}

// ---------------------------------------------------------------------------
// group: 0 map symbols, 1 weapon pictures, 2 damage helicopter, 3 reticles, 4 menu cursor (upscale only),
// 5 artificial horizon
struct Asset { const char* file; int w, h, scale; bool premul; void (*draw)(Canvas&); int group; };

// Faithful enlargement of the game's own picture (v43): Catmull-Rom in premultiplied alpha, so it keeps
// the translucent fills, glow and shadows but loses the blocky pixels. A8R8G8B8 in and out.
// crispEdge: steepen the alpha edge (for solid pictures like the cursor; keeps colours as they are)
inline std::vector<uint32_t> Upscale(const uint32_t* src, int w, int h, int m, bool crispEdge = false)
{
    int W = w * m, H = h * m;
    std::vector<float> pm((size_t)w * h * 4), mid((size_t)W * h * 4);
    for (size_t i = 0; i < (size_t)w * h; ++i)
    {
        float a = (src[i] >> 24) / 255.0f;
        pm[i * 4 + 0] = ((src[i] >> 16) & 0xFF) / 255.0f * a;
        pm[i * 4 + 1] = ((src[i] >> 8) & 0xFF) / 255.0f * a;
        pm[i * 4 + 2] = (src[i] & 0xFF) / 255.0f * a;
        pm[i * 4 + 3] = a;
    }
    auto weights = [](float t, float* k) {
        float t2 = t * t, t3 = t2 * t;
        k[0] = (-t3 + 2 * t2 - t) * 0.5f; k[1] = (3 * t3 - 5 * t2 + 2) * 0.5f;
        k[2] = (-3 * t3 + 4 * t2 + t) * 0.5f; k[3] = (t3 - t2) * 0.5f; };
    for (int x = 0; x < W; ++x)            // horizontal pass
    {
        float f = (x + 0.5f) / m - 0.5f; int i0 = (int)floorf(f); float k[4]; weights(f - i0, k);
        for (int y = 0; y < h; ++y)
            for (int c = 0; c < 4; ++c)
            {
                float v = 0;
                for (int j = 0; j < 4; ++j) { int sx = i0 - 1 + j; sx = sx < 0 ? 0 : sx >= w ? w - 1 : sx; v += pm[((size_t)y * w + sx) * 4 + c] * k[j]; }
                mid[((size_t)y * W + x) * 4 + c] = v;
            }
    }
    std::vector<uint32_t> out((size_t)W * H);
    for (int y = 0; y < H; ++y)            // vertical pass
    {
        float f = (y + 0.5f) / m - 0.5f; int i0 = (int)floorf(f); float k[4]; weights(f - i0, k);
        for (int x = 0; x < W; ++x)
        {
            float v[4] = { 0, 0, 0, 0 };
            for (int j = 0; j < 4; ++j)
            {
                int sy = i0 - 1 + j; sy = sy < 0 ? 0 : sy >= h ? h - 1 : sy;
                for (int c = 0; c < 4; ++c) v[c] += mid[((size_t)sy * W + x) * 4 + c] * k[j];
            }
            float a = v[3] < 0 ? 0 : v[3] > 1 ? 1 : v[3];
            if (crispEdge)
            {
                float t = (a - 0.12f) / 0.76f; t = t < 0 ? 0 : t > 1 ? 1 : t;
                a = t * t * (3 - 2 * t);
            }
            uint32_t rgb[3];
            for (int c = 0; c < 3; ++c)
            {
                float col = a > 1e-4f ? v[c] / a : 1.0f;
                col = col < 0 ? 0 : col > 1 ? 1 : col;
                rgb[c] = (uint32_t)(col * 255.0f + 0.5f);
            }
            out[(size_t)y * W + x] = ((uint32_t)(a * 255.0f + 0.5f) << 24) | (rgb[0] << 16) | (rgb[1] << 8) | rgb[2];
        }
    }
    return out;
}
inline const Asset* Assets(int& count)
{
    static const Asset k[] = {
        { "tsdicon.tga",  16, 128, 8, true,  DrawTsdIcons, 0 },
        { "c_hud_20.tga", 64, 16, 4, false, DrawCannon, 1 },
        { "c_hud_ar.tga", 64, 16, 4, false, DrawArtillery, 1 },
        { "c_hud_hf.tga", 64, 16, 4, false, DrawHellfire, 1 },
        { "c_hud_hy.tga", 64, 16, 4, false, DrawHydra, 1 },
        { "c_hud_st.tga", 64, 16, 4, false, DrawStinger, 1 },
        { "c_hud_wm.tga", 64, 16, 4, false, DrawComancheSide, 1 },
        { "c_frnt_b.tga", 64, 16, 4, false, DrawFrontB, 2 },
        { "c_frnt_c.tga", 32, 64, 4, false, DrawFrontC, 2 },
        { "c_frnt_e.tga", 128, 16, 4, false, DrawFrontE, 2 },
        { "c_frnt_g.tga", 64, 16, 4, false, DrawFrontG, 2 },
        { "c_frnt_m.tga", 64, 32, 4, false, DrawFrontM, 2 },
        { "c_frnt_n.tga", 64, 32, 4, false, DrawFrontN, 2 },
        { "c_frnt_r.tga", 128, 16, 4, false, DrawFrontR, 2 },
        { "c_frnt_t.tga", 64, 16, 4, false, DrawFrontT, 2 },
        { "coma20mm.tga", 64, 64, 4, false, DrawRet20mm, 3 },
        { "comaarti.tga", 64, 64, 4, false, DrawRetArti, 3 },
        { "comacent.tga", 64, 32, 4, false, DrawRetCent, 3 },
        { "comahydr.tga", 32, 32, 4, false, DrawRetHydra, 3 },
        { "comalasr.tga", 64, 64, 4, false, DrawRetLaser, 3 },
        { "comastng.tga", 64, 64, 4, false, DrawRetStinger, 3 },
        { "comawing.tga", 128, 32, 4, false, DrawRetWing, 3 },
        { "newarow1.tga", 32, 32, 8, false, nullptr, 4 },
        { "c_ah_01.tga",  64, 64, 4, false, DrawHorizonFrame, 5 },
        { "c_ah_02.tga", 128, 128, 4, false, DrawHorizonLadder, 5 },
    };
    count = (int)(sizeof k / sizeof k[0]);
    return k;
}

} // namespace art
