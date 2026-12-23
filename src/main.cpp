// SPDX-License-Identifier: LGPL-2.1-or-later
// Copyright (C) 2026 PR3DAT0R. Part of C4Widescreen; see LICENSE and NOTICE.md.
// C4Widescreen - native high-resolution / Hor+ widescreen plugin for Comanche 4 (NovaLogic, 2001)
//
// Loaded by Ultimate ASI Loader. All game-specific addresses live in C4Widescreen.ini.
//
// How it works:
//   * The Steam c4.exe is wrapped in SteamStub DRM, so its code section is still encrypted
//     when this plugin loads. The plugin therefore hooks the game's Direct3DCreate8 import
//     (resolved by Windows before the DRM runs) and applies its patches the moment the game
//     first calls it - after decryption, but before any video mode is set.
//   * Every patch can carry the original bytes it expects ("Expect="). If the bytes at that
//     address don't match, the patch is skipped instead of corrupting a different build.
//   * [Display] Borderless turns on the renderer's hidden windowed mode and makes the window
//     borderless and monitor-sized, so the game never switches display modes.
//   * [HorPlus] installs a tiny code cave in the camera's FOV calculation so that widescreen
//     shows more to the sides (Hor+) instead of cropping the top and bottom (Vert-).
//
// Build as a 32-bit (x86 / Win32) DLL and rename the output to C4Widescreen.asi.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d8.h>
#include <mmsystem.h>
#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <string>
#include <vector>
#include <algorithm>
#include <map>
#include <unordered_map>
#include "art.h"
#include "bink.h"
#include "models.h"
#include <wincodec.h>

#define C4WS_VERSION "v72"

// ---------------------------------------------------------------------------
// Globals
// ---------------------------------------------------------------------------
static HMODULE      g_self      = nullptr;
static uintptr_t    g_base      = 0;   // where c4.exe actually sits in memory
static uintptr_t    g_prefBase  = 0;   // ImageBase from the PE header (what Ghidra shows)
static uint32_t     g_imageSize = 0;
static std::wstring g_iniPath;
static std::wstring g_artDir;     // <mod folder>\art\  (v44: your own drawings)
static std::wstring g_fontsDir;   // <mod folder>\fonts\ (v48: real TTFs for menu fonts, e.g. Serpentine)
static bool         g_haveSerpentine = false;
static FILE*        g_log       = nullptr;
static int          g_resX      = 1920;
static int          g_resY      = 1080;
static double       g_aspect    = 16.0 / 9.0;
static float        g_fovScale  = 1.0f;          // read by the Hor+ code cave
static float        g_cockpitFovMul = 1.0f;      // v63: Cockpit FOV option (cockpit view only)
static float        g_thirdFovMul   = 1.0f;      // v63h: Third person FOV option (outside views)
static int          g_stingerIdx    = 0;         // v64: AI Stinger turn rate: 120 (the game), 60, 25, 10 degrees a second
static bool         g_hudCenter     = true;      // v63n: HUD numbers and letters centred in their boxes and circles
static bool         g_aimLow        = false;     // v63m: cockpit cursor down to the bottom of the screen
static void ApplyAimLimit();
static int          g_hudOpacity    = 10;        // v72: HUD and reticle opacity, in steps of 10%
static int          g_retOpacity    = 10;
static bool         g_fadeOk        = false;     // the HUD's drawing code was recognised
static int          g_fadeNow       = 255;       // what is being drawn now gets this much of its opacity (255 = all)
static bool         g_mapRelief     = true;      // v63k: height colours on the HUD map (outside views)
static int          g_reliefAlpha   = 200;       // 0..255
static bool         g_reliefDraw    = false;     // drawing them now
static int          g_reliefDraws   = 0;
static int          g_camHeight     = 0;         // v63j: Third person height (outside chase view); v63l: in half metres
static float        g_viewFovMul    = 1.0f;      // v63h: the one in use now (the terrain cones follow it)
static volatile LONG g_applied  = 0;
static CRITICAL_SECTION g_lock;
static volatile bool g_ovOpen = false;       // in-game settings panel open
static volatile int  g_ovKeyVk = VK_F10;     // panel key (copy for the window procedure)
static volatile DWORD g_ovCloseDik = 0;      // DirectInput code of the key that closed the panel
static volatile DWORD g_ovCloseTime = 0;     // when it was closed (blocking that key times out)
static volatile int   g_ovCloseVk = 0;       // same key as a virtual-key code (window messages)
static volatile int g_rtScreen = 0;     // v63b: drawing into a cockpit screen texture (square render target) now
static int   g_rtScale = 1;              // scale of the current render target (1 = normal; MFD targets are bigger)
static DWORD g_fvf = 0;                  // vertex format last set by the game
// v29: the settings panel also shows beside the game's Esc screen (mouse driven, game paused)
static volatile bool  g_escPanel = false;        // the pause menu is showing (the game's Esc prompt is open)
static bool g_menuOpenPrev = false;
static volatile int32_t g_menuMouse = 0;   // menu open: the game must not grab and recentre the mouse
static volatile int32_t g_escPaused = 0;         // we paused the game for the Esc screen (read by code caves)
static volatile int g_refreshFrames = 0;
static bool g_livePreview = true;                 // v63b: [Overlay] LivePreview          // run the game a frame so a changed setting shows (v63b: haze, view distance)
static bool g_ovEnabled = true;
static volatile DWORD g_feTick = 0;              // v68: last time the game's own menus were drawn
static volatile DWORD g_hudTick = 0;             // last time the in-mission HUD was drawn
static volatile int   g_panelW = 0;              // panel width in back-buffer pixels (0 = not on screen)
static volatile LONG g_wheelAcc = 0;                     // v56: mouse wheel while the pause menu is open
static volatile int   g_mouseX = -1, g_mouseY = -1;  // cursor in back-buffer pixels
static volatile LONG  g_clickNext = 0, g_clickPrev = 0, g_mouseMoved = 0;
static volatile int   g_clickX = 0, g_clickY = 0;
static volatile bool  g_eatLUp = false, g_eatRUp = false;
static bool g_scaleMouse = true;
static bool g_clipMouse = true, g_clipped = false;   // v33: keep the cursor inside the game window
static void MouseClipTick();

static const double kBaseAspect = 4.0 / 3.0;     // what the game was designed for
static void UpdateFovScale(int w, int h);
static bool WriteMem(uintptr_t addr, const void* data, size_t size);
static void Log(const char* fmt, ...);
static double g_fovMult   = 1.0;
static bool   g_horPlusOn = true;

// Terrain culling (polytrn, 0x004CF670) uses a hard-coded horizontal half-angle of 32.5 degrees
// (= the default 65 degree 4:3 view) stored at 0x00583290. We widen it with the same scale.
static uintptr_t g_terrainAngle = 0;     // live address, 0 = not installed
static double    g_terrainBase  = 32.5;
static double    g_terrainMargin = 2.0;
static uintptr_t g_terrainAngleV = 0;    // v63h: vertical half-angle (27.5, 0x00583294), 0 = not found
static double    g_terrainBaseV  = 27.5;

// v63i: the game turns the two half-angles into sines and cosines once, when a mission's terrain is built
// (0x004CF670); its culling reads only those eight floats. So an FOV changed in flight must write them too.
// Order: cos H, sin H, -cos H, sin H, cos V, sin V, -cos V, sin V. Addresses are read from the game's code.
static float* g_coneF[8] = {};
static bool   g_coneLive = false;
static void WriteTerrainCone(double h, double v)
{
    if (!g_coneLive) return;
    const double rad = 3.14159265358979323846 / 180.0;
    const double a[2] = { h * rad, v * rad };
    for (int i = 0; i < 2; ++i)
    {
        float c = (float)cos(a[i]), s = (float)sin(a[i]);
        *g_coneF[i * 4] = c; *g_coneF[i * 4 + 1] = s; *g_coneF[i * 4 + 2] = -c; *g_coneF[i * 4 + 3] = s;
    }
}
static void UpdateTerrainAngle()
{
    if (!g_terrainAngle) return;
    const double rad = 3.14159265358979323846 / 180.0;
    double s = g_fovScale > 0.0f ? g_fovScale : 1.0;
    // v63h: Cockpit / Third person FOV above 100% shows more ground on all four sides (never narrower than 100%)
    double m = g_viewFovMul > 1.0f ? g_viewFovMul : 1.0;
    if (!g_coneLive && g_terrainAngleV) m = 1.5;        // v63i: can't follow live: always wide enough for 150%
    s *= m;
    double vert = g_terrainBaseV;
    if (g_terrainAngleV)
    {
        float v = m > 1.0 ? (float)(atan(tan(g_terrainBaseV * rad) * m) / rad) : (float)g_terrainBaseV;
        if (memcmp((const void*)g_terrainAngleV, &v, 4) != 0) WriteMem(g_terrainAngleV, &v, 4);
        vert = v;
    }
    double a = atan(tan(g_terrainBase * rad) * s) / rad + g_terrainMargin;
    if (a < g_terrainBase) a = g_terrainBase;
    if (a > 85.0) a = 85.0;
    float f = (float)a;
    WriteTerrainCone(f, vert);
    if (memcmp((const void*)g_terrainAngle, &f, 4) != 0) WriteMem(g_terrainAngle, &f, 4);
    static float last = -1.0f;
    static int logs = 0;
    if (f != last) { if (logs++ < 20) Log("[Terrain] culling half-angle %.2f deg (was %.1f)", f, g_terrainBase); last = f; }
}

// ---------------------------------------------------------------------------
// Logging and ini helpers
// ---------------------------------------------------------------------------
static void Log(const char* fmt, ...)
{
    if (!g_log) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

static int IniInt(const wchar_t* section, const wchar_t* key, int def)
{
    return (int)GetPrivateProfileIntW(section, key, def, g_iniPath.c_str());
}

static std::wstring IniStr(const wchar_t* section, const wchar_t* key, const wchar_t* def)
{
    wchar_t buf[512] = {};
    GetPrivateProfileStringW(section, key, def, buf, 512, g_iniPath.c_str());
    return buf;
}

static uintptr_t IniAddr(const wchar_t* section, const wchar_t* key)
{
    std::wstring s = IniStr(section, key, L"");
    return s.empty() ? 0 : (uintptr_t)wcstoul(s.c_str(), nullptr, 0);
}

static std::string Narrow(const std::wstring& w)
{
    std::string s;
    for (wchar_t c : w) s.push_back(c < 128 ? (char)c : '?');
    return s;
}

static bool IEquals(const std::wstring& a, const wchar_t* b)
{
    return _wcsicmp(a.c_str(), b) == 0;
}

static std::string Hex(const uint8_t* p, size_t n)
{
    std::string s;
    char b[4];
    for (size_t i = 0; i < n; ++i) { snprintf(b, sizeof b, i ? " %02X" : "%02X", p[i]); s += b; }
    return s;
}

// "90 90 C3" -> {0x90, 0x90, 0xC3}
static std::vector<uint8_t> ParseBytes(const std::wstring& v)
{
    std::vector<uint8_t> out;
    const wchar_t* p = v.c_str();
    while (*p)
    {
        while (*p == L' ' || *p == L',') ++p;
        if (!*p) break;
        wchar_t* end = nullptr;
        unsigned long b = wcstoul(p, &end, 16);
        if (end == p) break;
        out.push_back((uint8_t)b);
        p = end;
    }
    return out;
}

// ---------------------------------------------------------------------------
// Memory helpers
// ---------------------------------------------------------------------------
static uintptr_t VaToLive(uintptr_t va)
{
    if (va < g_prefBase || va >= g_prefBase + g_imageSize) return 0;
    return g_base + (va - g_prefBase);
}

static uintptr_t LiveToVa(uintptr_t live)
{
    return g_prefBase + (live - g_base);
}

static bool WriteMem(uintptr_t addr, const void* data, size_t size)
{
    DWORD oldProtect = 0;
    if (!VirtualProtect((void*)addr, size, PAGE_EXECUTE_READWRITE, &oldProtect)) return false;
    memcpy((void*)addr, data, size);
    VirtualProtect((void*)addr, size, oldProtect, &oldProtect);
    FlushInstructionCache(GetCurrentProcess(), (void*)addr, size);
    return true;
}

static bool BytesEqual(uintptr_t addr, const std::vector<uint8_t>& want)
{
    return memcmp((const void*)addr, want.data(), want.size()) == 0;
}

// ---------------------------------------------------------------------------
// Patches from the ini
// ---------------------------------------------------------------------------
struct Patch
{
    int                  index    = 0;
    uintptr_t            va       = 0;
    uintptr_t            live     = 0;
    std::wstring         type;
    std::wstring         value;
    std::vector<uint8_t> expect;      // original bytes; empty = don't check
    std::vector<uint8_t> newBytes;    // what we will write
    bool                 done     = false;
};

static std::vector<Patch> g_patches;

static double ParseValue(const std::wstring& v)
{
    if (IEquals(v, L"ResX"))   return g_resX;
    if (IEquals(v, L"ResY"))   return g_resY;
    if (IEquals(v, L"Aspect")) return g_aspect;
    return wcstod(v.c_str(), nullptr);
}

// Work out the bytes a patch will write. Types that depend on the original value read it now.
static bool BuildBytes(Patch& p)
{
    const double scale = g_aspect / kBaseAspect;
    auto put = [&](const void* src, size_t n) {
        p.newBytes.assign((const uint8_t*)src, (const uint8_t*)src + n);
        return true;
    };
    auto origFloat = [&]() { float f; memcpy(&f, (void*)p.live, 4); return f; };

    if (IEquals(p.type, L"int32"))  { int32_t v = (int32_t)ParseValue(p.value); return put(&v, 4); }
    if (IEquals(p.type, L"int16"))  { int16_t v = (int16_t)ParseValue(p.value); return put(&v, 2); }
    if (IEquals(p.type, L"float"))  { float   v = (float)ParseValue(p.value);   return put(&v, 4); }
    if (IEquals(p.type, L"double")) { double  v = ParseValue(p.value);          return put(&v, 8); }
    if (IEquals(p.type, L"aspect")) { float   v = (float)g_aspect;              return put(&v, 4); }
    if (IEquals(p.type, L"invaspect"))      { float v = (float)(1.0 / g_aspect);       return put(&v, 4); }
    if (IEquals(p.type, L"aspect_scale"))   { float v = (float)(origFloat() * scale);  return put(&v, 4); }
    if (IEquals(p.type, L"aspect_unscale")) { float v = (float)(origFloat() / scale);  return put(&v, 4); }
    if (IEquals(p.type, L"bytes"))  { p.newBytes = ParseBytes(p.value); return !p.newBytes.empty(); }
    if (IEquals(p.type, L"label"))
    {
        // Text such as "1920x1080". Size = room available including the terminating zero.
        size_t room = p.expect.empty() ? 10 : p.expect.size();
        char buf[64] = {};
        if (IEquals(p.value, L"Res")) snprintf(buf, sizeof buf, "%dx%d", g_resX, g_resY);
        else snprintf(buf, sizeof buf, "%s", Narrow(p.value).c_str());
        std::vector<uint8_t> b(room, 0);
        memcpy(b.data(), buf, (strlen(buf) < room - 1) ? strlen(buf) : room - 1);
        p.newBytes = b;
        return true;
    }
    return false;
}

static void LoadPatches()
{
    for (int i = 1; i <= 256; ++i)
    {
        wchar_t section[32];
        swprintf(section, 32, L"Patch%d", i);
        std::wstring addr = IniStr(section, L"Address", L"");
        if (addr.empty()) continue;
        if (IniInt(section, L"Enabled", 1) == 0) continue;

        Patch p;
        p.index  = i;
        p.va     = (uintptr_t)wcstoul(addr.c_str(), nullptr, 0);
        p.type   = IniStr(section, L"Type", L"int32");
        p.value  = IniStr(section, L"Value", L"0");
        p.expect = ParseBytes(IniStr(section, L"Expect", L""));
        p.live   = VaToLive(p.va);
        if (!p.live)
        {
            Log("[Patch%d] address 0x%08X is outside c4.exe - skipped", i, (unsigned)p.va);
            continue;
        }
        g_patches.push_back(p);
    }
    Log("Loaded %u patch(es) from the ini.", (unsigned)g_patches.size());
}

// final = this is the last chance (code is decrypted); log anything that still doesn't fit.
static void ApplyPatches(bool final)
{
    for (Patch& p : g_patches)
    {
        if (p.done) continue;

        if (!p.expect.empty() && !BytesEqual(p.live, p.expect))
        {
            if (final)
                Log("[Patch%d] 0x%08X  original bytes don't match (found %s, expected %s) - skipped. "
                    "Different game version?", p.index, (unsigned)p.va,
                    Hex((const uint8_t*)p.live, p.expect.size()).c_str(),
                    Hex(p.expect.data(), p.expect.size()).c_str());
            if (final) p.done = true;
            continue;
        }

        if (p.newBytes.empty() && !BuildBytes(p))
        {
            Log("[Patch%d] unknown Type '%s' - skipped", p.index, Narrow(p.type).c_str());
            p.done = true;
            continue;
        }

        bool ok = WriteMem(p.live, p.newBytes.data(), p.newBytes.size());
        Log("[Patch%d] 0x%08X  %-10s %s -> %s", p.index, (unsigned)p.va, Narrow(p.type).c_str(),
            ok ? "written:" : "WRITE FAILED", Hex(p.newBytes.data(), p.newBytes.size()).c_str());
        p.done = true;
    }
}

// ---------------------------------------------------------------------------
// Hor+ code cave
//
// The game computes the vertical FOV from a horizontal one:
//     vfov = 2 * atan( tan(hfov/2) * H / W )
// so a wider screen keeps the same horizontal view and crops vertically (Vert-).
// At each site the FPU holds st0 = tan(hfov/2), st1 = H, st2 = W, followed by:
//     fxch st(1) / fdiv st, st(2) / fmulp st(1)      (6 bytes, D9 C9 D8 F2 DE C9)
// We jump to a cave that first multiplies st0 by g_fovScale = (aspect / 4:3), then runs the
// same three instructions and jumps back. Result: the vertical FOV equals the 4:3 one and the
// extra width shows more of the world.
// ---------------------------------------------------------------------------
static bool InstallHorPlusSite(int n, uintptr_t siteVa, uintptr_t returnVa, const std::vector<uint8_t>& expect)
{
    uintptr_t site = VaToLive(siteVa), ret = VaToLive(returnVa);
    if (!site || !ret || returnVa - siteVa < 5)
    {
        Log("[HorPlus] site %d: bad addresses - skipped", n);
        return false;
    }
    size_t len = (size_t)(returnVa - siteVa);
    if (!expect.empty() && !BytesEqual(site, expect))
    {
        Log("[HorPlus] site %d at 0x%08X: original bytes don't match (found %s) - skipped",
            n, (unsigned)siteVa, Hex((const uint8_t*)site, expect.size()).c_str());
        return false;
    }

    uint8_t* cave = (uint8_t*)VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!cave) { Log("[HorPlus] site %d: VirtualAlloc failed", n); return false; }

    size_t i = 0;
    cave[i++] = 0xD8; cave[i++] = 0x0D;                       // fmul dword ptr [&g_fovScale]
    uint32_t addr = (uint32_t)(uintptr_t)&g_fovScale;
    memcpy(cave + i, &addr, 4); i += 4;
    memcpy(cave + i, (const void*)site, len); i += len;       // the original instructions
    cave[i++] = 0xE9;                                         // jmp back
    int32_t rel = (int32_t)(ret - ((uintptr_t)cave + i + 4));
    memcpy(cave + i, &rel, 4); i += 4;
    FlushInstructionCache(GetCurrentProcess(), cave, i);

    std::vector<uint8_t> jump(len, 0x90);                     // jmp cave + nop padding
    jump[0] = 0xE9;
    rel = (int32_t)((uintptr_t)cave - (site + 5));
    memcpy(&jump[1], &rel, 4);
    bool ok = WriteMem(site, jump.data(), jump.size());
    Log("[HorPlus] site %d at 0x%08X %s", n, (unsigned)siteVa, ok ? "installed" : "WRITE FAILED");
    return ok;
}


// Generic code cave: [prefix] + [original instructions] + [suffix] + jmp back.
// The byte 0xFF,0xFF,0xFF,0xFF inside prefix/suffix is replaced with the address of g_fovScale.
static bool InstallCave(const char* name, uintptr_t siteVa, uintptr_t returnVa, const std::vector<uint8_t>& expect,
                        std::vector<uint8_t> prefix, std::vector<uint8_t> suffix)
{
    uintptr_t site = VaToLive(siteVa), ret = VaToLive(returnVa);
    size_t len = (size_t)(returnVa - siteVa);
    if (!site || !ret || len < 5 || len > 32) { Log("[%s] bad addresses - skipped", name); return false; }
    if (!expect.empty() && !BytesEqual(site, expect))
    {
        Log("[%s] original bytes at 0x%08X don't match (found %s) - skipped", name, (unsigned)siteVa,
            Hex((const uint8_t*)site, len).c_str());
        return false;
    }
    uint32_t scaleAddr = (uint32_t)(uintptr_t)&g_fovScale;
    auto fix = [&](std::vector<uint8_t>& v) {
        for (size_t i = 0; i + 4 <= v.size(); ++i)
            if (v[i] == 0xFF && v[i+1] == 0xFF && v[i+2] == 0xFF && v[i+3] == 0xFF)
                memcpy(&v[i], &scaleAddr, 4);
    };
    fix(prefix); fix(suffix);

    uint8_t* cave = (uint8_t*)VirtualAlloc(nullptr, 128, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!cave) { Log("[%s] VirtualAlloc failed", name); return false; }
    size_t i = 0;
    memcpy(cave + i, prefix.data(), prefix.size()); i += prefix.size();
    memcpy(cave + i, (const void*)site, len);       i += len;
    memcpy(cave + i, suffix.data(), suffix.size()); i += suffix.size();
    cave[i++] = 0xE9;
    int32_t rel = (int32_t)(ret - ((uintptr_t)cave + i + 4));
    memcpy(cave + i, &rel, 4); i += 4;
    FlushInstructionCache(GetCurrentProcess(), cave, i);

    std::vector<uint8_t> jump(len, 0x90);
    jump[0] = 0xE9;
    rel = (int32_t)((uintptr_t)cave - (site + 5));
    memcpy(&jump[1], &rel, 4);
    bool ok = WriteMem(site, jump.data(), jump.size());
    Log("[%s] installed at 0x%08X: %s", name, (unsigned)siteVa, ok ? "ok" : "FAILED");
    return ok;
}

// Visibility culling: the engine builds its frustum for a fixed 4:3 view (0x00419150).
//   Side planes:   angle a -> atan(tan(a) * scale)    so objects at the wide edges are drawn
//   Pixel focal:   (W/2)/tan(a) -> divided by scale  so 3D->2D markers line up with the Hor+ view
static void InstallCullingFix()
{
    if (!IniInt(L"HorPlus", L"FixCulling", 1)) { Log("[Culling] fix disabled in the ini"); return; }
    uintptr_t cs = IniAddr(L"HorPlus", L"CullSite"),  cr = IniAddr(L"HorPlus", L"CullReturn");
    uintptr_t fs = IniAddr(L"HorPlus", L"FocalSite"), fr = IniAddr(L"HorPlus", L"FocalReturn");
    if (cs && cr)
        InstallCave("Culling: side planes", cs, cr, ParseBytes(IniStr(L"HorPlus", L"CullExpect", L"")),
            // fptan / fstp st(0) / fmul dword [scale] / fld1 / fpatan
            { 0xD9, 0xF2, 0xDD, 0xD8, 0xD8, 0x0D, 0xFF, 0xFF, 0xFF, 0xFF, 0xD9, 0xE8, 0xD9, 0xF3 }, {});
    if (fs && fr)
        InstallCave("Culling: pixel focal", fs, fr, ParseBytes(IniStr(L"HorPlus", L"FocalExpect", L"")),
            {}, { 0xD8, 0x35, 0xFF, 0xFF, 0xFF, 0xFF });   // fdiv dword [scale]
}

// ---------------------------------------------------------------------------
// Hor+ at the source: widen the camera's horizontal FOV.
//
// 0x00419150 builds the active camera (0x00C0D260) from an input struct whose +0x3C holds the
// horizontal FOV in 16.16 degrees. It reads that value twice: once to build the visibility
// frustum, once to copy it into the camera (+0x3C = 0x00C0D29C), where the projection, terrain,
// compass tape and 3D->2D markers all read it. Widening it here keeps every system consistent:
//     hfov' = 2 * atan( tan(hfov/2) * scale ),  scale = (aspect / 4:3) * FOVMultiplier
// The projection derives the vertical FOV from hfov' and the real aspect, which gives exactly
// the 4:3 vertical FOV - i.e. Hor+.
// ---------------------------------------------------------------------------
// Crash fix: the point projection at 0x004ABD6F computes (focal << 32) / depth and overflows (the
// game crashes with "integer overflow") when depth < 2 * focal. The game only skips points closer
// than [0x00C0D2DC], which was fine at 640x480-1024x768 but not at 1600x1200 and above (focal is
// bigger). We make that check (0x004ABD64) compare against max(game limit, 4 * focal) instead.
static volatile int32_t g_safeMinZ = 0x7FFF;
static uintptr_t g_nearVar = 0, g_focalVar = 0;
static void UpdateSafeMinZ()
{
    if (!g_nearVar || !g_focalVar) return;
    int32_t nearZ = *(int32_t*)g_nearVar, focal = *(int32_t*)g_focalVar;
    int32_t want = focal > 0 && focal < 100000 ? focal * 4 + 16 : 0x7FFF;
    g_safeMinZ = want > nearZ ? want : nearZ;
}

// v63: the cockpit view: view flags 0x00894BCC bit 0 (set by "cockpit view", cleared by "HUD view")
// and the first-person camera (0x00BC9620 == 0)
static bool InCockpitView()
{
    const int32_t* f = (const int32_t*)VaToLive(0x00894BCC); const int32_t* c = (const int32_t*)VaToLive(0x00BC9620);
    return f && c && (*f & 1) && *c == 0;
}
static bool InMission();
// v63h: an outside view during a mission: any camera but the first-person one, while the mission HUD is
// being drawn (so menus, and cutscenes without a HUD, keep the game's own FOV)
static bool InThirdPersonView()
{
    const int32_t* c = (const int32_t*)VaToLive(0x00BC9620);
    return c && *c != 0 && InMission();
}
static int32_t __cdecl WidenFov(int32_t fov16)
{
    UpdateSafeMinZ();
    bool cockpit = InCockpitView(), third = !cockpit && InThirdPersonView();
    float view = cockpit ? g_cockpitFovMul : third ? g_thirdFovMul : 1.0f;
    if (view != g_viewFovMul) { g_viewFovMul = view; UpdateTerrainAngle(); }
    if (third)
    {   // which outside cameras the game uses, once each
        static int32_t seen[12]; static int n = 0;
        int32_t cam = *(const int32_t*)VaToLive(0x00BC9620); bool had = false;
        for (int i = 0; i < n; ++i) had |= seen[i] == cam;
        if (!had && n < 12) { seen[n++] = cam; Log("[View] outside camera %d: game FOV %.1f, third person FOV %.0f%%", (int)cam, fov16 / 65536.0, g_thirdFovMul * 100.0f); }
    }
    double deg = fov16 / 65536.0;
    float sc = g_fovScale;
    if (cockpit || (third && !g_rtScreen)) sc *= view;      // not a cockpit camera screen
    if (deg <= 0.5 || deg >= 179.0 || sc == 1.0f) return fov16;
    const double rad = 3.14159265358979323846 / 180.0;
    double wide = 2.0 * atan(tan(deg * rad / 2.0) * sc) / rad;
    if (wide > 170.0) wide = 170.0;
    return (int32_t)(wide * 65536.0 + 0.5);
}

static bool InstallFovCallCave(const char* name, uintptr_t siteVa, uintptr_t returnVa,
                               const std::vector<uint8_t>& expect, const std::vector<uint8_t>& tail)
{
    uintptr_t site = VaToLive(siteVa), ret = VaToLive(returnVa);
    size_t len = (size_t)(returnVa - siteVa);
    if (!site || !ret || len < 5) { Log("[%s] bad addresses - skipped", name); return false; }
    if (!expect.empty() && !BytesEqual(site, expect))
    {
        Log("[%s] original bytes at 0x%08X don't match (found %s) - skipped", name, (unsigned)siteVa,
            Hex((const uint8_t*)site, len).c_str());
        return false;
    }
    uint8_t* cave = (uint8_t*)VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!cave) return false;
    size_t i = 0;
    // push eax / push ecx / push dword [edi+0x3C] / call WidenFov / add esp,4 / mov edx,eax / pop ecx / pop eax
    const uint8_t a[] = { 0x50, 0x51, 0xFF, 0x77, 0x3C, 0xE8 };
    memcpy(cave, a, sizeof a); i = sizeof a;
    int32_t rel = (int32_t)((uintptr_t)&WidenFov - ((uintptr_t)cave + i + 4));
    memcpy(cave + i, &rel, 4); i += 4;
    const uint8_t b[] = { 0x83, 0xC4, 0x04, 0x8B, 0xD0, 0x59, 0x58 };
    memcpy(cave + i, b, sizeof b); i += sizeof b;
    memcpy(cave + i, tail.data(), tail.size()); i += tail.size();   // rest of the original code
    cave[i++] = 0xE9;
    rel = (int32_t)(ret - ((uintptr_t)cave + i + 4));
    memcpy(cave + i, &rel, 4); i += 4;
    FlushInstructionCache(GetCurrentProcess(), cave, i);

    std::vector<uint8_t> jump(len, 0x90);
    jump[0] = 0xE9;
    rel = (int32_t)((uintptr_t)cave - (site + 5));
    memcpy(&jump[1], &rel, 4);
    bool ok = WriteMem(site, jump.data(), jump.size());
    Log("[%s] installed at 0x%08X: %s", name, (unsigned)siteVa, ok ? "ok" : "FAILED");
    return ok;
}

static void InstallCameraFov()
{
    uintptr_t s1 = IniAddr(L"HorPlus", L"CamFovSite1"), r1 = IniAddr(L"HorPlus", L"CamFovReturn1");
    uintptr_t s2 = IniAddr(L"HorPlus", L"CamFovSite2"), r2 = IniAddr(L"HorPlus", L"CamFovReturn2");
    std::vector<uint8_t> e1 = ParseBytes(IniStr(L"HorPlus", L"CamFovExpect1", L""));
    std::vector<uint8_t> e2 = ParseBytes(IniStr(L"HorPlus", L"CamFovExpect2", L""));
    if (!s1 || !r1 || !s2 || !r2 || e1.size() != 5 || e2.size() != 7)
    {
        Log("[HorPlus] camera FOV addresses missing in the ini - skipped");
        return;
    }
    // Check both first so we never install only half.
    if (!BytesEqual(VaToLive(s1), e1) || !BytesEqual(VaToLive(s2), e2))
    {
        Log("[HorPlus] camera FOV: original bytes don't match - skipped (different game version?)");
        return;
    }
    InstallFovCallCave("HorPlus: frustum FOV", s1, r1, e1, { 0xD1, 0xFA });              // sar edx,1
    InstallFovCallCave("HorPlus: camera FOV",  s2, r2, e2, { 0x50, 0x89, 0x56, 0x3C });  // push eax / mov [esi+3C],edx
}

static void InstallTerrainFix()
{
    if (!IniInt(L"HorPlus", L"FixTerrain", 1)) { Log("[Terrain] fix disabled in the ini"); return; }
    uintptr_t a = VaToLive(IniAddr(L"HorPlus", L"TerrainAngle"));
    std::vector<uint8_t> e = ParseBytes(IniStr(L"HorPlus", L"TerrainAngleExpect", L""));
    if (!a || e.size() != 4 || !BytesEqual(a, e))
    {
        Log("[Terrain] culling angle not found - skipped (different game version?)");
        return;
    }
    float base; memcpy(&base, (void*)a, 4);
    g_terrainBase = base;
    g_terrainMargin = wcstod(IniStr(L"HorPlus", L"TerrainMargin", L"2.0").c_str(), nullptr);
    g_terrainAngle = a;
    {   // v63h: the vertical half-angle sits right behind it; only touched when an FOV option is above 100%
        uintptr_t v = VaToLive(0x00583294);
        float bv = 0; if (v) memcpy(&bv, (const void*)v, 4);
        if (v && v == a + 4 && bv == 27.5f) { g_terrainBaseV = bv; g_terrainAngleV = v; }
        else Log("[Terrain] vertical culling angle not found - left alone");
        // v63i: the constructor: fld [H] at +0, then the stores of its sines and cosines at fixed distances
        const uint8_t* c = (const uint8_t*)VaToLive(0x004CF670);
        const uint8_t* p = nullptr;
        for (int i = 0; c && g_terrainAngleV && i < 0x60 && !p; ++i)
            if (c[i] == 0xD9 && c[i + 1] == 0x05 && *(const uint32_t*)(c + i + 2) == (uint32_t)a) p = c + i;
        if (p && p[0xC2] == 0xD9 && p[0xC3] == 0x05 && *(const uint32_t*)(p + 0xC4) == (uint32_t)v)
        {
            static const uint8_t off[8] = { 0xA2, 0xAA, 0xB6, 0xBC, 0xD6, 0xDE, 0xEA, 0xF0 };
            static const uint8_t op[8]  = { 0x1D, 0x15, 0x1D, 0x1D, 0x1D, 0x15, 0x1D, 0x1D };
            int n = 0;
            for (int i = 0; i < 8; ++i)
            {
                uintptr_t t = *(const uint32_t*)(p + off[i] + 2);
                if (p[off[i]] == 0xD9 && p[off[i] + 1] == op[i] && t >= g_base + 0x15D000 && t + 4 <= g_base + g_imageSize)
                { g_coneF[i] = (float*)t; ++n; }
            }
            g_coneLive = n == 8;
        }
        Log("[Terrain] culling cone follows the FOV options %s", g_coneLive ? "at once" : "- not found: kept wide enough for 150%");
    }
    UpdateTerrainAngle();
}

// ---------------------------------------------------------------------------
// Terrain detail slots. The terrain keeps high-detail meshes (15x15 vertices, 40-byte vertices) for
// the nearest tiles in one vertex buffer with room for exactly 32 tiles (0x004D6C0F creates it with
// 0x46500 bytes). Tiles beyond the nearest 32 flash white. The wider Hor+ view sees more tiles at
// once, so we raise the limit: bigger buffer, the slot-in-use array (0x007E67D0, 32 dwords) moved
// into our own memory, and the "keep the nearest 32" limits in the sort/evict code.
// The sorted tile list (0x007E17C8, 8-byte entries) already has room for 256 entries.
// ---------------------------------------------------------------------------
static int32_t g_terrainSlots[256];

static void InstallTerrainSlots()
{
    int n = IniInt(L"HorPlus", L"TerrainDetailSlots", 32);
    if (n <= 32) { Log("[Terrain] detail slots left at 32"); return; }
    if (n > 256) n = 256;

    struct Site { uintptr_t va; const char* expect; int off; int kind; };
    // kind: 0 = buffer bytes, 1 = slot count, 2 = slot array, 3 = slot array end, 4 = sorted-list end
    static const Site sites[] = {
        { 0x004D6C0F, "68 00 65 04 00",                      1, 0 },
        { 0x004D6E4B, "B9 20 00 00 00",                      1, 1 },
        { 0x004D6E52, "BF D0 67 7E 00",                      1, 2 },
        { 0x004D6F32, "C7 04 95 D0 67 7E 00 00 00 00 00",    3, 2 },
        { 0x004D70D0, "B9 20 00 00 00",                      1, 1 },
        { 0x004D70DC, "BA C8 18 7E 00",                      1, 4 },
        { 0x004D70EF, "89 34 BD D0 67 7E 00",                3, 2 },
        { 0x004D7133, "BA D0 67 7E 00",                      1, 2 },
        { 0x004D7141, "81 FA 50 68 7E 00",                   2, 3 },
        { 0x004D7160, "C7 04 85 D0 67 7E 00 01 00 00 00",    3, 2 },
        { 0x004D716F, "81 FE C8 18 7E 00",                   2, 4 },
        { 0x004D7191, "81 FE C8 18 7E 00",                   2, 4 },
    };
    // Check every site first; install all or nothing.
    for (const Site& st : sites)
    {
        std::wstring w; for (const char* c = st.expect; *c; ++c) w.push_back((wchar_t)*c);
        uintptr_t live = VaToLive(st.va);
        if (!live || !BytesEqual(live, ParseBytes(w)))
        {
            Log("[Terrain] detail slots: code at 0x%08X doesn't match - left at 32", (unsigned)st.va);
            return;
        }
    }
    uint32_t arr = (uint32_t)(uintptr_t)g_terrainSlots;
    for (const Site& st : sites)
    {
        uint32_t v = 0;
        switch (st.kind)
        {
            case 0: v = (uint32_t)n * 9000u; break;
            case 1: v = (uint32_t)n; break;
            case 2: v = arr; break;
            case 3: v = arr + (uint32_t)n * 4u; break;
            case 4: v = 0x007E17C8u + (uint32_t)n * 8u; break;
        }
        WriteMem(VaToLive(st.va) + st.off, &v, 4);
    }
    Log("[Terrain] detail slots raised from 32 to %d (vertex buffer %d bytes)", n, n * 9000);
}

// ---------------------------------------------------------------------------
// Terrain draw list. Visible terrain patches are collected in a list at 0x007C7408 (28-byte entries)
// with room for only 224 (cmp edx,0xE0 at 0x004D0768); extra patches are silently skipped. The
// wider Hor+ terrain cone pushes the count past 224, so the last patches each frame vanish - the
// white flashing. We move the list into our own memory with more room. Every other access is
// relative to the three loop base pointers patched below.
// ---------------------------------------------------------------------------
static uint8_t* g_terrainList = nullptr;

static void InstallTerrainList()
{
    int n = IniInt(L"HorPlus", L"TerrainPatchLimit", 2048);
    if (n <= 224) { Log("[Terrain] draw list left at 224 patches"); return; }
    if (n > 8192) n = 8192;
    struct Site { uintptr_t va; const char* expect; int off; int add; };   // add = field offset, -1 = count
    static const Site sites[] = {
        { 0x004D0768, "81 FA E0 00 00 00", 2, -1   },
        { 0x004D078F, "89 81 08 74 7C 00", 2, 0x00 },
        { 0x004D0798, "89 81 0C 74 7C 00", 2, 0x04 },
        { 0x004D07A1, "89 99 10 74 7C 00", 2, 0x08 },
        { 0x004D07A7, "89 81 14 74 7C 00", 2, 0x0C },
        { 0x004D07B1, "89 81 18 74 7C 00", 2, 0x10 },
        { 0x004D07B7, "89 B1 20 74 7C 00", 2, 0x18 },
        { 0x004D0FB3, "BE 14 74 7C 00",    1, 0x0C },
        { 0x004D1184, "BA 08 74 7C 00",    1, 0x00 },
        { 0x004D11E8, "BF 20 74 7C 00",    1, 0x18 },
    };
    for (const Site& st : sites)
    {
        std::wstring w; for (const char* c = st.expect; *c; ++c) w.push_back((wchar_t)*c);
        uintptr_t live = VaToLive(st.va);
        if (!live || !BytesEqual(live, ParseBytes(w)))
        {
            Log("[Terrain] draw list: code at 0x%08X doesn't match - left at 224", (unsigned)st.va);
            return;
        }
    }
    g_terrainList = (uint8_t*)VirtualAlloc(nullptr, (size_t)n * 28 + 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!g_terrainList) { Log("[Terrain] draw list: out of memory"); return; }
    uint32_t base = (uint32_t)(uintptr_t)g_terrainList;
    for (const Site& st : sites)
    {
        uint32_t v = st.add < 0 ? (uint32_t)n : base + (uint32_t)st.add;
        WriteMem(VaToLive(st.va) + st.off, &v, 4);
    }
    Log("[Terrain] draw list raised from 224 to %d patches", n);
}

// Per-detail-level terrain lists: 7 lists at 0x007CA5B0, spaced 32 entries apart (0x80 bytes) and
// capped at 32 entries each (0x004D067B, 0x004D07D7). The wider view overflows these too. We move
// them into our memory with 128-entry spacing and a cap of 127 (the largest an imm8 compare holds).
static int32_t g_terrainLevelLists[7 * 256 + 16];   // v61: 256 entries a level (was 128)

static void InstallTerrainLevelLists()
{
    if (!IniInt(L"HorPlus", L"RaiseTerrainLevelLists", 1)) { Log("[Terrain] per-level lists left at 32"); return; }
    // v61: 256 entries a level. An imm8 compare can't hold 256, so the cap "cmp eax, 0x20 / jge" becomes
    // "cmp ah, 1 / jge" (skip once the count reaches 256), same length.
    struct Site { uintptr_t va; const char* expect; int off; int size; uint32_t value; };   // value 0xFFFFFFFF = base
    const uint32_t B = 0xFFFFFFFFu, CAP_EAX = 0xFFFFFFFEu, CAP_ECX = 0xFFFFFFFDu;
    static const Site sites[] = {
        { 0x004D067B, "83 F8 20",             0, 3, CAP_EAX },   // cap -> cmp ah, 1
        { 0x004D069E, "C1 E2 07",             2, 1, 10    },   // level * 0x400 bytes
        { 0x004D06A1, "81 C2 B0 A5 7C 00",    2, 4, B     },
        { 0x004D06CB, "C1 E7 05",             2, 1, 8     },   // level * 256 entries
        { 0x004D06D5, "89 0C BD B0 A5 7C 00", 3, 4, B     },
        { 0x004D07D7, "83 F9 20",             0, 3, CAP_ECX },   // cap -> cmp ch, 1
        { 0x004D07EB, "C1 E0 05",             2, 1, 8     },
        { 0x004D07F4, "89 14 85 B0 A5 7C 00", 3, 4, B     },
        { 0x004D09F6, "BB B0 A5 7C 00",       1, 4, B     },
        { 0x004D0A1B, "81 C3 80 00 00 00",    2, 4, 0x400 },
        { 0x004D0C27, "C7 45 FC B0 A5 7C 00", 3, 4, B     },
        { 0x004D0C5A, "81 C1 80 00 00 00",    2, 4, 0x400 },
        { 0x004D0F5D, "BB B0 A5 7C 00",       1, 4, B     },
        { 0x004D0F82, "81 C3 80 00 00 00",    2, 4, 0x400 },
    };
    for (const Site& st : sites)
    {
        std::wstring w; for (const char* c = st.expect; *c; ++c) w.push_back((wchar_t)*c);
        uintptr_t live = VaToLive(st.va);
        if (!live || !BytesEqual(live, ParseBytes(w)))
        {
            Log("[Terrain] per-level lists: code at 0x%08X doesn't match - left at 32", (unsigned)st.va);
            return;
        }
    }
    uint32_t base = (uint32_t)(uintptr_t)g_terrainLevelLists;
    for (const Site& st : sites)
    {
        if (st.value == CAP_EAX || st.value == CAP_ECX)
        {
            const uint8_t c[3] = { 0x80, (uint8_t)(st.value == CAP_EAX ? 0xFC : 0xFD), 0x01 };
            WriteMem(VaToLive(st.va), c, 3);
            continue;
        }
        uint32_t v = (st.value == B) ? base : st.value;
        if (st.size == 1) { uint8_t b = (uint8_t)v; WriteMem(VaToLive(st.va) + st.off, &b, 1); }
        else WriteMem(VaToLive(st.va) + st.off, &v, 4);
    }
    Log("[Terrain] per-level lists raised from 32 to 256 entries");
}

static void InstallHorPlus()
{
    g_horPlusOn = IniInt(L"HorPlus", L"Enabled", 1) != 0;
    g_fovMult = wcstod(IniStr(L"HorPlus", L"FOVMultiplier", L"1.0").c_str(), nullptr);
    if (g_fovMult <= 0.0) g_fovMult = 1.0;
    UpdateFovScale(g_resX, g_resY);
    if (!g_horPlusOn && g_fovMult == 1.0) { Log("[HorPlus] disabled in the ini"); return; }
    Log("[HorPlus] on (%s, FOV multiplier %.2f); follows the selected resolution's shape",
        g_horPlusOn ? "Hor+" : "Vert-", g_fovMult);

    if (!IEquals(IniStr(L"HorPlus", L"Method", L"Camera"), L"Projection"))
    {
        Log("[HorPlus] method: widen the camera FOV at the source");
        InstallCameraFov();
        InstallTerrainFix();
        InstallTerrainSlots();
        InstallTerrainList();
        InstallTerrainLevelLists();
        return;
    }
    Log("[HorPlus] method: projection + culling caves (old method)");
    std::vector<uint8_t> expect = ParseBytes(IniStr(L"HorPlus", L"Expect", L""));
    for (int n = 1; n <= 8; ++n)
    {
        wchar_t s[16], r[16];
        swprintf(s, 16, L"Site%d", n);
        swprintf(r, 16, L"Return%d", n);
        uintptr_t site = IniAddr(L"HorPlus", s), ret = IniAddr(L"HorPlus", r);
        if (site && ret) InstallHorPlusSite(n, site, ret, expect);
    }
    InstallCullingFix();
    InstallTerrainFix();
    InstallTerrainSlots();
    InstallTerrainList();
    InstallTerrainLevelLists();
}


// ---------------------------------------------------------------------------
// Mouse scaling. In borderless mode the window always covers the monitor, but the game may render
// at a different size (e.g. 1280x720, or a DSR mode above the desktop). The game reads the cursor
// from window messages (WM_MOUSEMOVE / buttons, handled at 0x004DFC00) and moves/confines it with
// SetCursorPos / ClipCursor, all in its own resolution. We translate between the two.
// ---------------------------------------------------------------------------
static volatile LONG g_bbW = 0, g_bbH = 0;      // the game's current render size
static WNDPROC g_origWndProc = nullptr;
static HWND    g_gameWnd = nullptr;
typedef BOOL (WINAPI* SetCursorPos_t)(int, int);
typedef BOOL (WINAPI* ClipCursor_t)(const RECT*);
static SetCursorPos_t g_realSetCursorPos = nullptr;
static ClipCursor_t   g_realClipCursor = nullptr;

// v40: rounded, not truncated. The game puts the cursor at 320,240 and reads it back every frame;
// truncating both ways turned 320 into 319 at e.g. 1920x1080 or 1366x768 on a 2560 monitor: a steady
// one-pixel offset, which the game reads as turning left.
static int ScaleRound(int v, int num, int den)
{
    long long t = (long long)v * num;
    return (int)(t >= 0 ? (t + den / 2) / den : -((-t + den / 2) / den));
}

static bool MouseScale(int& cw, int& ch, int& bw, int& bh)
{
    if (!g_gameWnd || !g_scaleMouse) return false;
    RECT rc;
    if (!GetClientRect(g_gameWnd, &rc)) return false;
    cw = rc.right - rc.left; ch = rc.bottom - rc.top;
    bw = g_bbW; bh = g_bbH;
    return cw > 0 && ch > 0 && bw > 0 && bh > 0 && (cw != bw || ch != bh);
}

static const UINT WM_C4WS_MISSION = WM_APP + 0x4C4;   // restart (1) / quit (2), run where the game runs its keys
static const UINT WM_C4WS_RES = WM_APP + 0x4C5;       // v63l: change the resolution now
static void MissionCommandNow(bool restart);
static void LiveResolution(int slot);
static LRESULT CALLBACK MyWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_C4WS_MISSION) { MissionCommandNow(wp == 1); return 0; }
    if (msg == WM_C4WS_RES) { LiveResolution((int)wp); return 0; }
    if (msg == WM_ACTIVATEAPP && !wp && g_clipped) { ClipCursor(nullptr); g_clipped = false; }
    if (msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP || msg == WM_CHAR || msg == WM_SYSCHAR)
    {
        bool isPanelKey = (msg != WM_CHAR && msg != WM_SYSCHAR) && (int)wp == g_ovKeyVk;
        if (isPanelKey) return 0;                                   // never let F10 start Windows menu mode
        // a key that just closed a page of the menu: keep its repeats and release from the game
        if (g_ovCloseVk && (msg == WM_KEYDOWN || msg == WM_KEYUP) && (int)wp == g_ovCloseVk)
        {
            if (msg == WM_KEYUP || GetTickCount() - g_ovCloseTime > 1500) g_ovCloseVk = 0;
            return 0;
        }
        if (g_ovCloseVk && msg == WM_CHAR && ((g_ovCloseVk == VK_ESCAPE && wp == 27) || (g_ovCloseVk == VK_RETURN && wp == 13))) return 0;
        if (g_ovOpen && msg != WM_SYSKEYDOWN && msg != WM_SYSKEYUP && msg != WM_SYSCHAR) return 0;   // Alt+F4 always works
    }
    if (msg == WM_MOUSEWHEEL && g_panelW > 0) { InterlockedExchangeAdd(&g_wheelAcc, GET_WHEEL_DELTA_WPARAM(wp)); return 0; }
    if (msg >= WM_MOUSEMOVE && msg <= WM_MBUTTONDBLCLK)   // client coordinates
    {
        int cw, ch, bw, bh;
        if (g_scaleMouse && MouseScale(cw, ch, bw, bh))
        {
            int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
            x = ScaleRound(x, bw, cw);
            y = ScaleRound(y, bh, ch);
            lp = MAKELPARAM((WORD)(short)x, (WORD)(short)y);
        }
        int mx = (short)LOWORD(lp), my = (short)HIWORD(lp);
        if (msg == WM_MOUSEMOVE && (mx != g_mouseX || my != g_mouseY)) { g_mouseX = mx; g_mouseY = my; g_mouseMoved = 1; }
        bool inside = g_panelW > 0;          // the pause menu owns the whole screen while it is drawn
        if ((msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) && inside) { g_eatLUp = true; return 0; }   // the menu polls the mouse
        if ((msg == WM_RBUTTONDOWN || msg == WM_RBUTTONDBLCLK) && inside) { g_eatRUp = true; return 0; }
        if (msg == WM_LBUTTONUP && g_eatLUp) { g_eatLUp = false; return 0; }
        if (msg == WM_RBUTTONUP && g_eatRUp) { g_eatRUp = false; return 0; }
    }
    return CallWindowProcA(g_origWndProc, hwnd, msg, wp, lp);
}

static void SubclassGameWindow(HWND hwnd)
{
    if (g_gameWnd == hwnd) return;
    g_scaleMouse = IniInt(L"Display", L"ScaleMouse", 1) != 0;
    WNDPROC old = (WNDPROC)(LONG_PTR)SetWindowLongA(hwnd, GWL_WNDPROC, (LONG)(LONG_PTR)&MyWndProc);
    if (old)
    {
        g_origWndProc = old;
        g_gameWnd = hwnd;
        Log("[Mouse] scaling cursor between window and game resolution");
    }
}

static void GameToScreen(int& x, int& y)    // screen coords computed in game space -> real screen
{
    int cw, ch, bw, bh;
    if (!MouseScale(cw, ch, bw, bh)) return;
    POINT o = { 0, 0 };
    ClientToScreen(g_gameWnd, &o);
    x = o.x + ScaleRound(x - o.x, cw, bw);
    y = o.y + ScaleRound(y - o.y, ch, bh);
}

static BOOL WINAPI HookedSetCursorPos(int x, int y)
{
    GameToScreen(x, y);
    return g_realSetCursorPos(x, y);
}

static BOOL WINAPI HookedClipCursor(const RECT* r)
{
    if (!r) return g_realClipCursor(nullptr);
    RECT c = *r;
    int l = c.left, t = c.top, rr = c.right, b = c.bottom;
    GameToScreen(l, t); GameToScreen(rr, b);
    c.left = l; c.top = t; c.right = rr; c.bottom = b;
    return g_realClipCursor(&c);
}

// ---------------------------------------------------------------------------
// Borderless windowed mode
//
// The renderer has a complete windowed mode that NovaLogic never exposed: two flags that are
// always 0 (one for the first mode set at startup, one for every later mode change). With them
// set to 1 the game creates a windowed Direct3D device instead of taking exclusive fullscreen,
// so Windows never changes display modes - no blanking of every monitor on alt-tab or focus loss.
// We also hook the game's MoveWindow import so the window has no border and covers the monitor.
// ---------------------------------------------------------------------------
typedef BOOL (WINAPI* MoveWindow_t)(HWND, int, int, int, int, BOOL);
static MoveWindow_t g_realMoveWindow = nullptr;
static bool g_borderless = false;
// v38: aspect ratio of the resolution list (0 = the monitor's shape, 1 = 4:3, 2 = 16:9, 3 = 21:9)
static int g_aspectSel = 0;
static HWND g_backdrop = nullptr;          // black window behind the game for bars (letterbox/pillarbox)
static bool g_bars = false;
static RECT g_monRect = {};

// The window gets the render size's shape, centred on the monitor; the rest is covered by a black
// backdrop window. (Stretching was the old behaviour.)
static RECT FitToMonitor(const RECT& mon)
{
    RECT r = mon;
    int mw = mon.right - mon.left, mh = mon.bottom - mon.top;
    LONG bw = g_bbW, bh = g_bbH;
    if (bw <= 0 || bh <= 0 || mw <= 0 || mh <= 0) return r;
    double a = (double)bw / bh, m = (double)mw / mh;
    if (fabs(a - m) < 0.01) return r;
    if (a > m) { int h = (int)(mw / a + 0.5); r.top = mon.top + (mh - h) / 2; r.bottom = r.top + h; }
    else       { int w = (int)(mh * a + 0.5); r.left = mon.left + (mw - w) / 2; r.right = r.left + w; }
    return r;
}

static LRESULT CALLBACK BackdropProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcA(h, m, w, l);
}
static DWORD WINAPI BackdropThread(LPVOID)
{
    WNDCLASSA wc = {};
    wc.lpfnWndProc = BackdropProc; wc.hInstance = GetModuleHandleA(nullptr);
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH); wc.lpszClassName = "C4WSBackdrop";
    wc.hCursor = nullptr;
    RegisterClassA(&wc);
    HWND h = CreateWindowExA(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, "C4WSBackdrop", "", WS_POPUP,
                             0, 0, 16, 16, nullptr, nullptr, wc.hInstance, nullptr);
    g_backdrop = h;
    MSG msg;
    while (GetMessageA(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageA(&msg); }
    return 0;
}
static void UpdateBackdrop(HWND game)
{
    if (!g_backdrop) return;
    bool show = g_bars && game && IsWindowVisible(game) && !IsIconic(game);
    if (show)
        SetWindowPos(g_backdrop, game, g_monRect.left, g_monRect.top, g_monRect.right - g_monRect.left,
                     g_monRect.bottom - g_monRect.top, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    else if (IsWindowVisible(g_backdrop)) ShowWindow(g_backdrop, SW_HIDE);
}
static int  g_moveLogCount = 0;

static BOOL WINAPI HookedMoveWindow(HWND hwnd, int x, int y, int w, int h, BOOL repaint)
{
    if (g_borderless && hwnd && !GetParent(hwnd))
    {
        HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi = {};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoA(mon, &mi))
        {
            LONG ex = GetWindowLongA(hwnd, GWL_EXSTYLE);
            SetWindowLongA(hwnd, GWL_STYLE, (LONG)(WS_POPUP | WS_VISIBLE | WS_SYSMENU));
            SetWindowLongA(hwnd, GWL_EXSTYLE,
                ex & ~(WS_EX_DLGMODALFRAME | WS_EX_CLIENTEDGE | WS_EX_STATICEDGE | WS_EX_WINDOWEDGE));
            g_monRect = mi.rcMonitor;
            RECT r = FitToMonitor(mi.rcMonitor);
            g_bars = !EqualRect(&r, &mi.rcMonitor);
            if (g_bars && !g_backdrop)
            {
                CloseHandle(CreateThread(nullptr, 0, BackdropThread, nullptr, 0, nullptr));
                for (int i = 0; i < 100 && !g_backdrop; ++i) Sleep(5);
            }
            int mw = r.right - r.left, mh = r.bottom - r.top;
            if (g_moveLogCount++ < 10)
                Log("[Borderless] game asked for window %d,%d %dx%d -> borderless %d,%d %dx%d%s",
                    x, y, w, h, (int)r.left, (int)r.top, mw, mh, g_bars ? " (black bars)" : "");
            BOOL ok = g_realMoveWindow(hwnd, r.left, r.top, mw, mh, repaint);
            UpdateBackdrop(hwnd);
            SubclassGameWindow(hwnd);
            SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
            return ok;
        }
    }
    return g_realMoveWindow ? g_realMoveWindow(hwnd, x, y, w, h, repaint) : FALSE;
}

static bool HookImport(const wchar_t* key, const char* dll, const char* func, void* hook, void** real)
{
    uintptr_t slotVa = IniAddr(L"Display", key);
    uintptr_t slot = VaToLive(slotVa);
    HMODULE m = GetModuleHandleA(dll);
    FARPROC target = m ? GetProcAddress(m, func) : nullptr;
    if (!slot || !target || *(uintptr_t*)slot != (uintptr_t)target)
    {
        Log("[Borderless] %s import slot 0x%08X doesn't hold %s - not hooking", func, (unsigned)slotVa, func);
        return false;
    }
    *real = (void*)target;
    uintptr_t h = (uintptr_t)hook;
    return WriteMem(slot, &h, sizeof h);
}

static void SetupBorderless()
{
    if (!IniInt(L"Display", L"Borderless", 1)) { Log("[Borderless] off - exclusive fullscreen"); return; }

    uintptr_t f1 = VaToLive(IniAddr(L"Display", L"WindowedFlag1"));
    uintptr_t f2 = VaToLive(IniAddr(L"Display", L"WindowedFlag2"));
    if (!f1 || !f2 || *(uint32_t*)f1 != 0 || *(uint32_t*)f2 != 0)
    {
        Log("[Borderless] windowed flags missing or not 0 - skipped (different game version?)");
        return;
    }
    if (!HookImport(L"MoveWindowSlot", "user32.dll", "MoveWindow",
                    (void*)&HookedMoveWindow, (void**)&g_realMoveWindow))
        return;

    if (IniInt(L"Display", L"ScaleMouse", 1))
    {
        HookImport(L"SetCursorPosSlot", "user32.dll", "SetCursorPos", (void*)&HookedSetCursorPos, (void**)&g_realSetCursorPos);
        HookImport(L"ClipCursorSlot",   "user32.dll", "ClipCursor",   (void*)&HookedClipCursor,   (void**)&g_realClipCursor);
    }
    uint32_t one = 1;
    WriteMem(f1, &one, 4);
    WriteMem(f2, &one, 4);
    g_borderless = true;
    Log("[Borderless] on - the game will run in a borderless window (no display mode changes)");
}


// ---------------------------------------------------------------------------
// Native resolution menu
//
// The game keeps 10 resolution "slots". Four places decide what they mean:
//   0x00404810  rebuilds the slot on/off flags (0x00A7B1C0, 10 dwords) and validates game_res
//   0x0040F890  returns the menu label for a slot
//   0x0045E2DA  switch inside set-video-mode that turns a slot into width/height
//   0x00FE4FE0  game_res, the selected slot (saved in c4.cfg)
// We take over all of them so the menu offers your monitor's real resolutions (slots 1..8).
// ---------------------------------------------------------------------------
struct Mode { int w, h; char label[16]; };
static Mode      g_modes[10];          // index 1..g_modeCount
static int       g_modeCount   = 0;
static uintptr_t g_slotFlags   = 0;    // live address of the 10 slot flags
static uintptr_t g_gameRes     = 0;    // live address of game_res
static bool      g_cfgRead     = false;
static bool      g_listMode    = false;   // false = only replace one slot (1280x1024)
static int       g_replaceSlot = 7;
static const char kUnknown[]   = "Unknown";

// Water reflections of the scene (v40): the mirrored view (0x004CF390) is rendered into a square target
// with 0x004A5630(camera, fov, 1.0, 0.75): a projection with the 4:3 shape, which is what the water
// expects only at 4:3 (the reflection is laid onto the water in screen space). The 0.75 (= 1 / aspect)
// becomes 1 / the real render shape, so the mirrored view matches the main view at any aspect ratio.
static void UpdateMirrorAspect(double a)
{
    uint8_t* p = (uint8_t*)VaToLive(0x004CF52B);
    if (!p || p[0] != 0x68 || a <= 0.1) return;
    float y = (float)(1.0 / a);
    if (memcmp(p + 1, &y, 4) != 0) WriteMem((uintptr_t)(p + 1), &y, 4);
}

static void UpdateFovScale(int w, int h)
{
    double a = (w > 0 && h > 0) ? (double)w / (double)h : g_aspect;
    g_fovScale = g_horPlusOn ? (float)((a / kBaseAspect) * g_fovMult) : (float)g_fovMult;
    UpdateTerrainAngle();
    UpdateMirrorAspect(a);
}

static void AddMode(std::vector<Mode>& v, int w, int h)
{
    for (const Mode& m : v) if (m.w == w && m.h == h) return;
    Mode m = { w, h, {} };
    snprintf(m.label, sizeof m.label, "%dx%d", w, h);
    v.push_back(m);
}

static void BuildModeList()
{
    std::vector<Mode> v;
    std::wstring list = IniStr(L"Resolutions", L"List", L"");
    if (!list.empty())
    {
        const wchar_t* p = list.c_str();
        while (*p)
        {
            wchar_t* end;
            long w = wcstol(p, &end, 10);
            if (end != p && (*end == L'x' || *end == L'X'))
            {
                const wchar_t* q = end + 1;
                long h = wcstol(q, &end, 10);
                if (end != q && w >= 320 && h >= 200) AddMode(v, (int)w, (int)h);
            }
            p = end;
            while (*p && *p != L',') ++p;
            if (*p == L',') ++p;
        }
        Log("[Resolutions] using the list from the ini");
    }
    else if (g_aspectSel > 0)
    {
        // a chosen shape: the usual sizes of that shape that fit the monitor (any size works in a window;
        // in exclusive fullscreen only the monitor's own modes of that shape)
        static const int k43[][2]  = { {800,600}, {1024,768}, {1152,864}, {1280,960}, {1440,1080}, {1600,1200}, {1920,1440}, {2048,1536}, {2880,2160} };
        static const int k169[][2] = { {1280,720}, {1366,768}, {1600,900}, {1920,1080}, {2048,1152}, {2560,1440}, {3200,1800}, {3840,2160} };
        static const int k219[][2] = { {1720,720}, {1920,800}, {2560,1080}, {3440,1440}, {5120,2160} };
        const int (*t)[2] = g_aspectSel == 1 ? k43 : g_aspectSel == 2 ? k169 : k219;
        int n = g_aspectSel == 1 ? 9 : g_aspectSel == 2 ? 8 : 5;
        double want = g_aspectSel == 1 ? 4.0 / 3 : g_aspectSel == 2 ? 16.0 / 9 : 21.0 / 9;
        bool larger = IniInt(L"Resolutions", L"IncludeLarger", 0) != 0;
        if (g_borderless)
        {
            for (int i = 0; i < n; ++i)
                if (larger || (t[i][0] <= g_resX && t[i][1] <= g_resY)) AddMode(v, t[i][0], t[i][1]);
        }
        else
        {
            DEVMODEW dm = {}; dm.dmSize = sizeof dm;
            for (DWORD i = 0; EnumDisplaySettingsW(nullptr, i, &dm); ++i)
            {
                int w = (int)dm.dmPelsWidth, h = (int)dm.dmPelsHeight;
                if (dm.dmBitsPerPel != 32 || w < 640 || h < 480) continue;
                if (fabs((double)w / h - want) < 0.06) AddMode(v, w, h);
            }
        }
        if (v.empty()) AddMode(v, t[0][0], t[0][1]);
        static const char* const names[4] = { "", "4:3", "16:9", "21:9" };
        Log("[Resolutions] %s sizes", names[g_aspectSel]);
    }
    else
    {
        bool others = IniInt(L"Resolutions", L"IncludeOtherAspects", 0) != 0;
        int minW = IniInt(L"Resolutions", L"MinWidth", 800);
        bool larger = IniInt(L"Resolutions", L"IncludeLarger", 0) != 0;   // e.g. NVIDIA DSR / AMD VSR modes
        DEVMODEW dm = {};
        dm.dmSize = sizeof dm;
        for (DWORD i = 0; EnumDisplaySettingsW(nullptr, i, &dm); ++i)
        {
            int w = (int)dm.dmPelsWidth, h = (int)dm.dmPelsHeight;
            if (dm.dmBitsPerPel != 32 || w < minW || h < 480) continue;
            if (!larger && (w > g_resX || h > g_resY)) continue;
            double a = (double)w / h;
            if (!others && fabs(a - g_aspect) > 0.02) continue;
            AddMode(v, w, h);
        }
        AddMode(v, g_resX, g_resY);   // always offer the desktop resolution
        Log("[Resolutions] built from your monitor's modes%s", others ? " (all shapes)" : " (same shape as the desktop)");
    }
    // Smallest first; keep the 9 largest if there are more.
    for (size_t i = 0; i < v.size(); ++i)
        for (size_t j = i + 1; j < v.size(); ++j)
            if ((long long)v[j].w * v[j].h < (long long)v[i].w * v[i].h ||
                ((long long)v[j].w * v[j].h == (long long)v[i].w * v[i].h && v[j].w < v[i].w))
                std::swap(v[i], v[j]);
    if (v.size() > 8 && g_aspectSel > 0) v.erase(v.begin(), v.end() - 8);
    if (v.size() > 8)   // the menu has names for slots 1..8: keep the 8 largest, but always the desktop
    {
        Mode desk = { g_resX, g_resY, {} };
        snprintf(desk.label, sizeof desk.label, "%dx%d", g_resX, g_resY);
        bool hasDesk = false;
        v.erase(v.begin(), v.end() - 8);
        for (const Mode& m : v) if (m.w == g_resX && m.h == g_resY) hasDesk = true;
        if (!hasDesk)
        {
            v.erase(v.begin());
            size_t pos = 0;
            while (pos < v.size() && (long long)v[pos].w * v[pos].h < (long long)desk.w * desk.h) ++pos;
            v.insert(v.begin() + pos, desk);
        }
    }
    if (v.empty()) AddMode(v, g_resX, g_resY);

    g_modeCount = (int)v.size();
    for (int i = 0; i < g_modeCount; ++i)
    {
        g_modes[i + 1] = v[i];
        Log("[Resolutions] menu slot %d = %s", i + 1, v[i].label);
    }
}

static int DesktopSlot()
{
    for (int i = 1; i <= g_modeCount; ++i)
        if (g_modes[i].w == g_resX && g_modes[i].h == g_resY) return i;
    return g_modeCount;
}

// The game's own config loader may clamp game_res before our hooks exist, so read c4.cfg once.
static int ReadCfgGameRes()
{
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring dir = path;
    dir = dir.substr(0, dir.find_last_of(L"\\/") + 1);
    FILE* f = _wfopen((dir + L"c4.cfg").c_str(), L"r");
    if (!f) return -1;
    char line[256];
    int val = -1;
    while (fgets(line, sizeof line, f))
    {
        const char* p = line;
        while (*p == ' ' || *p == '\t') ++p;
        if (strncmp(p, "game_res", 8) == 0 && (p[8] == ' ' || p[8] == '\t' || p[8] == '='))
        {
            const char* eq = strchr(p, '=');
            if (eq) val = atoi(eq + 1);
        }
    }
    fclose(f);
    return val;
}

// Replaces 0x00404810: rebuild the slot flags and validate the selected slot.
static void __cdecl MyRebuildSlots()
{
    int32_t* flags = (int32_t*)g_slotFlags;
    for (int i = 0; i < 10; ++i) flags[i] = (i >= 1 && i <= g_modeCount) ? 1 : 0;

    int32_t* gameRes = (int32_t*)g_gameRes;
    if (!g_cfgRead)
    {
        g_cfgRead = true;
        int cfg = ReadCfgGameRes();
        if (cfg >= 1 && cfg <= g_modeCount) *gameRes = cfg;
    }
    if (*gameRes < 1 || *gameRes > g_modeCount)
    {
        Log("[Resolutions] game_res %d isn't a valid slot - using %s", *gameRes, g_modes[DesktopSlot()].label);
        *gameRes = DesktopSlot();
    }
}

static void SetSlotText(int slot, const char* text);
// Aspect ratio changed in the options: new list of sizes, same menu names (rewritten in place), and the
// size of the new shape closest in height to the current one is selected.
static void RebuildForAspect()
{
    if (!g_listMode || !g_gameRes) return;
    int32_t* gameRes = (int32_t*)g_gameRes;
    int oldH = (*gameRes >= 1 && *gameRes <= g_modeCount) ? g_modes[*gameRes].h : g_resY;
    BuildModeList();
    for (int i = 1; i <= 8; ++i) SetSlotText(i, i <= g_modeCount ? g_modes[i].label : "-");
    int best = 1;
    for (int i = 1; i <= g_modeCount; ++i)
        if (abs(g_modes[i].h - oldH) < abs(g_modes[best].h - oldH)) best = i;
    *gameRes = best;
    MyRebuildSlots();
    Log("[Resolutions] aspect changed: %d sizes, selected %s", g_modeCount, g_modes[best].label);
}

// Replaces 0x0040F890: menu label for a slot.
static const char* __cdecl MySlotLabel(int slot)
{
    return (slot >= 1 && slot <= g_modeCount) ? g_modes[slot].label : kUnknown;
}

// Called from the cave in set-video-mode: slot -> width (eax) / height (edx).
static int g_liveRevertW = 0, g_liveRevertH = 0;
static uint64_t __cdecl MyResolveMode(int slot)
{
    int w, h;
    static const int orig[11][2] = { {0,0}, {320,240}, {400,300}, {512,384}, {640,480}, {800,600},
                                     {1024,768}, {1280,1024}, {1600,1200}, {1920,1440}, {2048,1536} };
    if (g_listMode && slot >= 1 && slot <= g_modeCount) { w = g_modes[slot].w; h = g_modes[slot].h; }
    else if (!g_listMode && slot == g_replaceSlot)      { w = g_resX; h = g_resY; }
    else if (slot >= 1 && slot <= 10)                   { w = orig[slot][0]; h = orig[slot][1]; }
    else                                                { w = g_resX; h = g_resY; }
    if (g_liveRevertW > 0) { w = g_liveRevertW; h = g_liveRevertH; }      // v63l: back to the size before a failed change
    UpdateFovScale(w, h);
    InterlockedExchange(&g_bbW, w);
    InterlockedExchange(&g_bbH, h);
    static int logged = 0;
    if (logged++ < 20) Log("[Resolutions] game set video mode: slot %d -> %dx%d", slot, w, h);
    return ((uint64_t)(uint32_t)h << 32) | (uint32_t)w;
}

static bool InstallJmp(const char* name, uintptr_t siteVa, size_t len, const std::vector<uint8_t>& expect, void* target)
{
    uintptr_t site = VaToLive(siteVa);
    if (!site || len < 5) { Log("[%s] bad address", name); return false; }
    if (!expect.empty() && !BytesEqual(site, expect))
    {
        Log("[%s] original bytes at 0x%08X don't match (found %s) - skipped", name, (unsigned)siteVa,
            Hex((const uint8_t*)site, expect.size()).c_str());
        return false;
    }
    std::vector<uint8_t> j(len, 0x90);
    j[0] = 0xE9;
    int32_t rel = (int32_t)((uintptr_t)target - (site + 5));
    memcpy(&j[1], &rel, 4);
    bool ok = WriteMem(site, j.data(), j.size());
    Log("[%s] hooked at 0x%08X: %s", name, (unsigned)siteVa, ok ? "ok" : "FAILED");
    return ok;
}

// v42: point one "call fnVa" at siteVa to target (checked first). Returns false if the call isn't there.
static bool RedirectCall(uintptr_t siteVa, uintptr_t fnVa, void* target)
{
    uintptr_t site = VaToLive(siteVa), fn = VaToLive(fnVa);
    const uint8_t* p = (const uint8_t*)site;
    if (!p || p[0] != 0xE8 || site + 5 + *(const int32_t*)(p + 1) != fn) return false;
    int32_t rel = (int32_t)((uintptr_t)target - (site + 5));
    return WriteMem(site + 1, &rel, 4);
}

// v42: hook a whole function. The first instructions (expect, no relative jumps or calls in them) are
// copied to a trampoline that continues after them; returns the trampoline (call it for the original).
static void* HookFunc(const char* name, uintptr_t va, const char* expectHex, void* target)
{
    std::vector<uint8_t> ex;
    for (const char* q = expectHex; *q; )
    {
        while (*q == ' ') ++q;
        if (!q[0] || !q[1]) break;
        char h[3] = { q[0], q[1], 0 }; ex.push_back((uint8_t)strtoul(h, nullptr, 16)); q += 2;
    }
    uintptr_t site = VaToLive(va);
    if (!site || ex.size() < 5 || !BytesEqual(site, ex)) { Log("[%s] code at 0x%08X doesn't match - skipped", name, (unsigned)va); return nullptr; }
    uint8_t* tr = (uint8_t*)VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tr) return nullptr;
    memcpy(tr, ex.data(), ex.size());
    tr[ex.size()] = 0xE9;
    int32_t rel = (int32_t)((site + ex.size()) - ((uintptr_t)tr + ex.size() + 5));
    memcpy(tr + ex.size() + 1, &rel, 4);
    FlushInstructionCache(GetCurrentProcess(), tr, ex.size() + 5);
    if (!InstallJmp(name, va, ex.size(), ex, target)) { VirtualFree(tr, 0, MEM_RELEASE); return nullptr; }
    return tr;
}

static bool Readable(const void* p, size_t n)
{
    MEMORY_BASIC_INFORMATION m;
    if (!p || VirtualQuery(p, &m, sizeof m) != sizeof m || m.State != MEM_COMMIT || (m.Protect & (PAGE_NOACCESS | PAGE_GUARD)) || !m.Protect) return false;
    return (uintptr_t)p + n <= (uintptr_t)m.BaseAddress + m.RegionSize;
}
// ---------------------------------------------------------------------------
// Menu names. The video menu (c4menus.mnu) shows the text of
//   ELEMENT=OPT_TEXTRES,TEXT,<slot>,RES_320x240 ... RES_1600x1200   (slots 1..8)
// looked up in c4mnutxt.bin through 0x004DD700(table, section, id), which returns a record whose
// first field is the text. We answer those eight IDs with the names of our resolutions.
// ---------------------------------------------------------------------------
struct ExtraText;
static const char* ExtraTextFor(const char* id);
static void* ExtraRecordFor(const char* id);
typedef void* (__cdecl* TextLookup_t)(void*, const char*, const char*);
static TextLookup_t g_realLookup = nullptr;
static const char* const kSlotIds[9] = { nullptr, "RES_320x240", "RES_400x320", "RES_512x384", "RES_640x480",
                                         "RES_800x600", "RES_1024x768", "RES_1280x1024", "RES_1600x1200" };
struct TextRecord { const char* text; uint32_t pad[3]; };
static TextRecord g_slotText[9];
static char       g_slotTextBuf[9][24];

static void* __cdecl MyTextLookup(void* table, const char* section, const char* id)
{
    if (id) { if (void* r = ExtraRecordFor(id)) return r; }
    if (id && id[0] == 'R' && id[1] == 'E' && id[2] == 'S' && id[3] == '_')
        for (int i = 1; i <= 8; ++i)
            if (g_slotText[i].text && strcmp(id, kSlotIds[i]) == 0)
                return &g_slotText[i];
    return g_realLookup(table, section, id);
}

// v47: the menus keep their own copy of every text (0x004EAEE9 copies each into a buffer exactly as long
// as the string). For the resolution names we hand them 32-byte buffers instead and remember them, so
// a change of aspect ratio can update the open Options screen at once.
static char* g_menuSlotPtr[9] = {};
// v63j: fast menu labels. Every frame, for every button and arrow of a screen, the game searches its lists of
// elements and texts name by name (string compares through a list of more than a thousand) - about 16 ms a
// frame on Options > Video. We know the same lists, so after a button's first frame its label is written
// into the button's own text buffer and its name is emptied, which makes the game skip the search.
static std::unordered_map<std::string, const char*> g_menuDict;                 // text id -> the menus' text
static std::unordered_map<std::string, std::map<int, std::string>> g_menuElem;  // element -> value -> text id
static std::unordered_map<uint8_t*, std::string> g_fastBtn;                     // button -> its element name
static std::string LowerStr(const char* p, size_t mx) { std::string o; for (size_t i = 0; i < mx && p[i]; ++i) o += (char)tolower((unsigned char)p[i]); return o; }
static void NoteMenuText(const uint8_t* e) { const char* t = *(const char* const*)(e + 0x24); if (t) g_menuDict[LowerStr((const char*)e, 31)] = t; }
static void ReadMenuElements(const std::string& s)
{
    g_menuDict.clear(); g_menuElem.clear(); g_fastBtn.clear();
    size_t p = 0;
    while ((p = s.find("\nELEMENT=", p)) != std::string::npos)
    {
        p += 9; size_t e = s.find('\n', p); if (e == std::string::npos) e = s.size();
        std::string f[4]; int k = 0;
        for (size_t i = p; i < e && k < 4; ++i)
        {
            char c = s[i];
            if (c == ',') ++k;
            else if (c == '/' && i + 1 < e && s[i + 1] == '/') break;
            else if (c != ' ' && c != '\t' && c != '\r') f[k] += (char)tolower((unsigned char)c);
        }
        if (f[1] == "text" && !f[3].empty()) { auto& m = g_menuElem[f[0]]; int v = atoi(f[2].c_str()); if (!m.count(v)) m[v] = f[3]; }
        p = e;
    }
}
static void FastMenuLabel(uint8_t* b)
{
    char* name = (char*)b + 0x60;                    // element or text id (32 bytes)
    if (!*(void**)(b + 0x198) || !*(int32_t*)(b + 0x2CC) || (*(uint32_t*)(b + 0x2B4) & 0x10)) return;   // needs its picture and a first frame
    if (name[0])
    {
        std::string n = LowerStr(name, 31);
        if (n != "null" && !g_menuElem.count(n)) return;       // something else: leave it to the game
        if (n != "null")
        {
            auto& m = g_menuElem[n]; auto it = m.find(*(int32_t*)(b + 0x2A8));
            if (it == m.end() || !g_menuDict.count(it->second)) return;
        }
        g_fastBtn[b] = n;
        name[0] = 0;
        *(void**)(b + 0x19C) = nullptr;
        b[0x1A4] = 0;
    }
    auto q = g_fastBtn.find(b);
    if (q == g_fastBtn.end() || q->second == "null") return;
    auto& m = g_menuElem[q->second]; auto it = m.find(*(int32_t*)(b + 0x2A8));
    const char* t = "";
    if (it != m.end()) { auto d = g_menuDict.find(it->second); if (d != g_menuDict.end()) t = d->second; }
    snprintf((char*)b + 0x1A4, 0x100, "%s", t);
}
typedef int (__cdecl* MenuCb_t)(uint8_t*, int);
static int __cdecl MenuCbRun(MenuCb_t real, uint8_t* button, int activated)
{
    int res = real(button, activated);
    if (!activated && button) FastMenuLabel(button);
    return res;
}
static void* MenuCbThunk(void* real)               // push [esp+8] / push [esp+8] / push real / call MenuCbRun / add esp,12 / ret
{
    static uint8_t* page = nullptr; static size_t used = 0;
    if (!page || used + 32 > 4096) { page = (uint8_t*)VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE); used = 0; }
    if (!page) return real;
    uint8_t* c = page + used; used += 32;
    const uint8_t a[] = { 0xFF, 0x74, 0x24, 0x08, 0xFF, 0x74, 0x24, 0x08, 0x68 };
    memcpy(c, a, sizeof a); uint32_t r = (uint32_t)(uintptr_t)real; memcpy(c + 9, &r, 4);
    c[13] = 0xE8; int32_t rel = (int32_t)((uintptr_t)&MenuCbRun - (uintptr_t)(c + 18)); memcpy(c + 14, &rel, 4);
    c[18] = 0x83; c[19] = 0xC4; c[20] = 0x0C; c[21] = 0xC3;
    FlushInstructionCache(GetCurrentProcess(), c, 32);
    return c;
}
static void SetSlotText(int slot, const char* text)
{
    if (slot < 1 || slot > 8) return;
    snprintf(g_slotTextBuf[slot], sizeof g_slotTextBuf[slot], "%s", text);
    g_slotText[slot].text = g_slotTextBuf[slot];
    if (g_menuSlotPtr[slot] && !InMission()) snprintf(g_menuSlotPtr[slot], 32, "%s", text);   // v63l: in a mission the menus' memory is gone
}

typedef int  (__cdecl* MenuDictAdd_t)(uint8_t*, int);
typedef void (__cdecl* MenuAlloc_t)(char**, int, int, const char*, uint32_t);
// v61: the menus only know the texts of the game's text table: they copy every entry into their own
// dictionary (0x004EAF02 loop -> 0x004EADE0), and an ID that isn't there shows as an empty label. Our own
// IDs (C4WS_...) are added to that dictionary the same way when it is built: a 0x2C-byte entry (ID at
// +0, index +0x20, text +0x24 from the menus' own allocator, {hot} position +0x28 = -1).
static volatile bool g_menuDictPending = false;
struct ET { const char* id; const char* text; };
static const ET* OwnMenuTexts(int& n);
static char* g_unlText = nullptr;           // v63o: the live line of the "unlock all missions?" screen (160 bytes)
static void AddOwnMenuTexts()
{
    int n = 0; const ET* t = OwnMenuTexts(n);
    MenuDictAdd_t add = (MenuDictAdd_t)VaToLive(0x004EADE0);
    MenuAlloc_t   alloc = (MenuAlloc_t)VaToLive(0x004E8110);
    int added = 0;
    for (int i = 0; i < n + 8; ++i)
    {
        char idb[32]; const char* id; const char* text;
        if (i < n) { id = t[i].id; text = t[i].text; }
        else { snprintf(idb, sizeof idb, "C4WS_DEV%d", i - n); id = idb; text = ExtraTextFor(idb); }
        if (!id || !text) continue;
        uint8_t e[0x2C] = {};
        snprintf((char*)e, 31, "%s", id);
        *(int32_t*)(e + 0x20) = 0x7F00 + i;
        char* p = nullptr;
        size_t len = strlen(text) + 1; if (len < 32) len = 32;      // room for live names (stick)
        const bool unl = strcmp(id, "C4WS_UNL_T") == 0; if (unl) len = 160;
        alloc(&p, (int)len, 4, (const char*)VaToLive(0x00585FD4), 0x1000C100);
        if (!p) continue;
        snprintf(p, len, "%s", text);
        if (unl) g_unlText = p;
        *(char**)(e + 0x24) = p;
        *(int32_t*)(e + 0x28) = -1;
        NoteMenuText(e);
        if (add(e, 3)) ++added;
    }
    static int logs = 0;
    if (logs++ < 3) Log("[Options] %d of the mod's own texts added to the menus", added);
}
static int __cdecl MenuDictAddWrap(uint8_t* entry, int type)
{
    if (g_menuDictPending && type == 3) { g_menuDictPending = false; AddOwnMenuTexts(); }
    if (entry && type == 3)
        for (int i = 1; i <= 8; ++i)
            if (strncmp((const char*)entry, kSlotIds[i], 31) == 0)
            {
                char* p = nullptr;
                ((MenuAlloc_t)VaToLive(0x004E8110))(&p, 32, 4, (const char*)VaToLive(0x00585FD4), 0x1000C100);
                if (p)
                {
                    const char* cur = *(const char**)(entry + 0x24);
                    snprintf(p, 32, "%s", g_slotText[i].text ? g_slotText[i].text : (cur ? cur : ""));
                    *(char**)(entry + 0x24) = p;     // (the game's own short copy is left unused)
                    g_menuSlotPtr[i] = p;
                }
                break;
            }
    if (entry && type == 3) NoteMenuText(entry);
    return ((MenuDictAdd_t)VaToLive(0x004EADE0))(entry, type);
}
static void InstallLiveResNames()
{
    bool ok = RedirectCall(0x004EAFDD, 0x004EADE0, (void*)&MenuDictAddWrap);
    Log("[Resolutions] list follows the aspect ratio at once in Options: %s", ok ? "ok" : "call not found - shows after OK");
}

// The menu doesn't look names up one by one: right after loading a text table (0x004DD5D0) it walks
// every entry with 0x004DD640 (ID by index) and 0x004DD620 (record by index) and copies them into
// its own dictionary. So we also hook the loader and rewrite the RES_ records' text pointers in
// every table as soon as it is loaded.
typedef void* (__cdecl* TextLoad_t)(const char*, int);
typedef void* (__cdecl* TextAt_t)(void*, uint32_t);
static TextLoad_t g_realTextLoad = nullptr;
static TextAt_t   g_textRecord = nullptr;    // 0x004DD620: record (first field = text) by index
static TextAt_t   g_textId     = nullptr;    // 0x004DD640: ID string by index

static void PatchResRecords(void* table)
{
    if (!table || !g_textRecord || !g_textId) return;
    uint32_t count = *(uint32_t*)((uint8_t*)table + 0xC);
    int patched = 0;
    for (uint32_t i = 0; i < count && i < 100000; ++i)
    {
        const char* id = (const char*)g_textId(table, i);
        if (!id) continue;
        if (const char* t = ExtraTextFor(id)) { TextRecord* rec = (TextRecord*)g_textRecord(table, i); if (rec) rec->text = t; continue; }
        if (id[0] != 'R' || id[1] != 'E' || id[2] != 'S' || id[3] != '_') continue;
        for (int k = 1; k <= 8; ++k)
            if (g_slotText[k].text && strcmp(id, kSlotIds[k]) == 0)
            {
                TextRecord* rec = (TextRecord*)g_textRecord(table, i);
                if (rec) { rec->text = g_slotText[k].text; ++patched; }
            }
    }
    if (patched) Log("[Resolutions] menu text table: renamed %d resolution entries", patched);
}

static void* __cdecl MyTextLoad(const char* name, int flags)
{
    g_menuDictPending = true;                 // v61: the menus' dictionary is built from it next
    void* t = g_realTextLoad(name, flags);
    PatchResRecords(t);
    return t;
}

static void InstallMenuTableHook()
{
    uintptr_t lv = IniAddr(L"Resolutions", L"TextLoad");
    uintptr_t rv = IniAddr(L"Resolutions", L"TextRecord");
    uintptr_t iv = IniAddr(L"Resolutions", L"TextId");
    std::vector<uint8_t> le = ParseBytes(IniStr(L"Resolutions", L"TextLoadExpect", L""));
    std::vector<uint8_t> re = ParseBytes(IniStr(L"Resolutions", L"TextRecordExpect", L""));
    std::vector<uint8_t> ie = ParseBytes(IniStr(L"Resolutions", L"TextIdExpect", L""));
    uintptr_t l = VaToLive(lv), r = VaToLive(rv), i = VaToLive(iv);
    if (!l || !r || !i || le.size() < 5 || !BytesEqual(l, le) || !BytesEqual(r, re) || !BytesEqual(i, ie))
    {
        Log("[Resolutions] menu text table loader not found - menu may keep the old names");
        return;
    }
    g_textRecord = (TextAt_t)(void*)r;
    g_textId     = (TextAt_t)(void*)i;
    uint8_t* tr = (uint8_t*)VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tr) return;
    memcpy(tr, le.data(), le.size());               // mov eax,[esp+4] / push esi
    tr[le.size()] = 0xE9;
    int32_t rel = (int32_t)((l + le.size()) - ((uintptr_t)tr + le.size() + 5));
    memcpy(tr + le.size() + 1, &rel, 4);
    FlushInstructionCache(GetCurrentProcess(), tr, le.size() + 5);
    g_realTextLoad = (TextLoad_t)(void*)tr;
    InstallJmp("Resolutions: menu text table", lv, le.size(), le, (void*)&MyTextLoad);
}

static void InstallMenuNames()
{
    uintptr_t va = IniAddr(L"Resolutions", L"TextLookup");
    uintptr_t site = VaToLive(va);
    std::vector<uint8_t> ex = ParseBytes(IniStr(L"Resolutions", L"TextLookupExpect", L""));
    if (!site || ex.size() < 5 || !BytesEqual(site, ex))
    {
        Log("[Resolutions] menu text lookup not found - menu keeps the old names");
        return;
    }
    // Trampoline: the original first instructions, then jump back after them.
    uint8_t* tr = (uint8_t*)VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tr) return;
    memcpy(tr, ex.data(), ex.size());
    tr[ex.size()] = 0xE9;
    int32_t rel = (int32_t)((site + ex.size()) - ((uintptr_t)tr + ex.size() + 5));
    memcpy(tr + ex.size() + 1, &rel, 4);
    FlushInstructionCache(GetCurrentProcess(), tr, ex.size() + 5);
    g_realLookup = (TextLookup_t)(void*)tr;
    InstallJmp("Resolutions: menu names", va, ex.size(), ex, (void*)&MyTextLookup);
    InstallMenuTableHook();
}

static void InstallResolutionMenu()
{
    if (!IniInt(L"Resolutions", L"Enabled", 1)) { Log("[Resolutions] disabled in the ini"); return; }

    g_slotFlags = VaToLive(IniAddr(L"Resolutions", L"SlotFlags"));
    g_gameRes   = VaToLive(IniAddr(L"Resolutions", L"GameRes"));
    uintptr_t rebuildVa = IniAddr(L"Resolutions", L"RebuildFunc");
    uintptr_t labelVa   = IniAddr(L"Resolutions", L"LabelFunc");
    uintptr_t switchVa  = IniAddr(L"Resolutions", L"ModeSwitch");
    uintptr_t returnVa  = IniAddr(L"Resolutions", L"ModeSwitchReturn");
    std::vector<uint8_t> exRebuild = ParseBytes(IniStr(L"Resolutions", L"RebuildExpect", L""));
    std::vector<uint8_t> exLabel   = ParseBytes(IniStr(L"Resolutions", L"LabelExpect", L""));
    std::vector<uint8_t> exSwitch  = ParseBytes(IniStr(L"Resolutions", L"ModeSwitchExpect", L""));
    uintptr_t sw = VaToLive(switchVa), ret = VaToLive(returnVa);
    if (!g_slotFlags || !g_gameRes || !sw || !ret || exSwitch.empty())
    {
        Log("[Resolutions] addresses missing in the ini - skipped");
        return;
    }
    // Check everything first so we never install half of it.
    if (!BytesEqual(sw, exSwitch) || !BytesEqual(VaToLive(rebuildVa), exRebuild) ||
        !BytesEqual(VaToLive(labelVa), exLabel))
    {
        Log("[Resolutions] original bytes don't match - skipped (different game version?)");
        return;
    }

    g_listMode = IEquals(IniStr(L"Resolutions", L"Mode", L"Replace"), L"List");
    {
        std::wstring a = IniStr(L"Resolutions", L"Aspect", L"Auto");
        g_aspectSel = a == L"4:3" ? 1 : a == L"16:9" ? 2 : a == L"21:9" ? 3 : 0;
    }
    g_replaceSlot = IniInt(L"Resolutions", L"ReplaceSlot", 7);
    if (g_listMode)
    {
        BuildModeList();
        for (int i = 1; i <= 8; ++i) SetSlotText(i, i <= g_modeCount ? g_modes[i].label : "-");
    }
    else
    {
        char t[24];
        snprintf(t, sizeof t, "%dx%d", g_resX, g_resY);
        SetSlotText(g_replaceSlot, t);
        Log("[Resolutions] menu option slot %d renders at %s", g_replaceSlot, t);
    }
    InstallMenuNames();

    // Cave for the mode switch:
    //   add esp,4 (from the original) / push [ebp+8] / call MyResolveMode / add esp,4
    //   mov edi,eax / mov esi,edx / jmp <after the switch>
    uint8_t* cave = (uint8_t*)VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!cave) { Log("[Resolutions] VirtualAlloc failed"); return; }
    size_t i = 0;
    const uint8_t pre[] = { 0x83, 0xC4, 0x04, 0xFF, 0x75, 0x08, 0xE8 };
    memcpy(cave, pre, sizeof pre); i = sizeof pre;
    int32_t rel = (int32_t)((uintptr_t)&MyResolveMode - ((uintptr_t)cave + i + 4));
    memcpy(cave + i, &rel, 4); i += 4;
    const uint8_t post[] = { 0x83, 0xC4, 0x04, 0x8B, 0xF8, 0x8B, 0xF2, 0xE9 };
    memcpy(cave + i, post, sizeof post); i += sizeof post;
    rel = (int32_t)(ret - ((uintptr_t)cave + i + 4));
    memcpy(cave + i, &rel, 4); i += 4;
    FlushInstructionCache(GetCurrentProcess(), cave, i);

    InstallJmp("Resolutions: mode switch", switchVa, exSwitch.size(), exSwitch, cave);
    if (g_listMode)
    {
        // Experimental: the menu's visible labels come from its HTML pages, not from the game,
        // so in this mode the menu cycles the right sizes but shows the old names.
        InstallJmp("Resolutions: slot rebuild", rebuildVa, 5, exRebuild, (void*)&MyRebuildSlots);
        InstallJmp("Resolutions: menu labels", labelVa, 5, exLabel, (void*)&MySlotLabel);
        MyRebuildSlots();   // in case the game already built its list
    }
}

// ---------------------------------------------------------------------------
// Version label: the main menu's version line (tCOMP_Version) shows a 32-byte buffer at 0x00A7B480
// that the game fills with sprintf(buf, "V%i.%i.%i.%i", ...) at 0x0045D2E5. We point that one call
// at our own format string so the menu shows which mod version is running. (The identical call just
// before it fills another buffer that may be used for online version checks - left alone.)
// ---------------------------------------------------------------------------
static const char g_versionFormat[] = "V%i.%i.%i.%i - Widescreen " C4WS_VERSION;

static void InstallVersionLabel()
{
    if (!IniInt(L"Main", L"ShowVersionInMenu", 1)) return;
    uintptr_t va = IniAddr(L"Main", L"VersionFormatPush");
    uintptr_t site = VaToLive(va);
    std::vector<uint8_t> e = ParseBytes(IniStr(L"Main", L"VersionFormatPushExpect", L""));
    if (!site || e.size() != 5 || !BytesEqual(site, e)) { Log("[Version] menu label site not found - skipped"); return; }
    uint32_t a = (uint32_t)(uintptr_t)g_versionFormat;
    bool ok = WriteMem(site + 1, &a, 4);    // push imm32 -> our format string
    Log("[Version] main menu shows \"... - Widescreen %s\": %s", C4WS_VERSION, ok ? "ok" : "FAILED");
}

// ---------------------------------------------------------------------------
// Anti-aliasing at startup. When the main menu first opens, the renderer start-up routine rebuilds
// the display (0x004016C4) with every setting except anti-aliasing, which is hard-coded to 0:
//     004016A2  mov eax, [0x00A7B218]     ; height
//     004016A7  push 0                    ; argument 9 = anti-aliasing level   <-- here
// ghw.txt confirms it: "aa4" at startup, then "aa0" right after. We make that push use the saved
// setting (0x00FE508C), the same value the menu's own set-video-mode path passes.
// ---------------------------------------------------------------------------
static void InstallStartupAA()
{
    if (!IniInt(L"Display", L"KeepAntiAliasAtStartup", 1)) return;
    uintptr_t va = IniAddr(L"Display", L"StartupAASite");
    uintptr_t ret = IniAddr(L"Display", L"StartupAAReturn");
    uintptr_t aaVar = IniAddr(L"Display", L"AASetting");
    std::vector<uint8_t> e = ParseBytes(IniStr(L"Display", L"StartupAAExpect", L""));
    uintptr_t site = VaToLive(va), back = VaToLive(ret), var = VaToLive(aaVar);
    if (!site || !back || !var || e.size() != 7 || !BytesEqual(site, e))
    {
        Log("[AntiAlias] startup site not found - skipped");
        return;
    }
    uint8_t* cave = (uint8_t*)VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!cave) return;
    size_t i = 0;
    memcpy(cave, e.data(), 5); i = 5;                       // mov eax, [height]  (original)
    cave[i++] = 0xFF; cave[i++] = 0x35;                     // push dword [AA setting]
    uint32_t a = (uint32_t)var; memcpy(cave + i, &a, 4); i += 4;
    cave[i++] = 0xE9;
    int32_t rel = (int32_t)(back - ((uintptr_t)cave + i + 4));
    memcpy(cave + i, &rel, 4); i += 4;
    FlushInstructionCache(GetCurrentProcess(), cave, i);
    std::vector<uint8_t> jump(7, 0x90);
    jump[0] = 0xE9;
    rel = (int32_t)((uintptr_t)cave - (site + 5));
    memcpy(&jump[1], &rel, 4);
    bool ok = WriteMem(site, jump.data(), jump.size());
    Log("[AntiAlias] startup display now keeps the saved anti-aliasing level: %s", ok ? "ok" : "FAILED");
}

static void InstallProjectionCrashFix()
{
    if (!IniInt(L"Main", L"FixProjectionCrash", 1)) return;
    uintptr_t site = VaToLive(0x004ABD64);
    if (!site || !BytesEqual(site, ParseBytes(L"3B 05 DC D2 C0 00 7C 5E")))
    { Log("[CrashFix] projection site not found - skipped"); return; }
    g_nearVar = VaToLive(0x00C0D2DC);
    g_focalVar = VaToLive(0x00C0D2A0);
    UpdateSafeMinZ();
    uint32_t a = (uint32_t)(uintptr_t)&g_safeMinZ;
    bool ok = WriteMem(site + 2, &a, 4);    // cmp eax, [g_safeMinZ]
    Log("[CrashFix] near-point check at 0x004ABD64 now guards the overflow at 0x004ABD7F: %s", ok ? "ok" : "FAILED");
}


static std::wstring Widen(const char* s) { std::wstring w; while (*s) w.push_back((wchar_t)(unsigned char)*s++); return w; }

// ---------------------------------------------------------------------------
// Draw distance and object detail (v19)
//
// View distance lives in [0x0083EC28] (target, 16.16 units) and [0x0083EC20] (current, eased toward
// the target every frame). The fog end, object culling (0x004195B5), terrain distance (0x005832B0,
// via 0x004D822A) all follow [0x0083EC20]. We scale every value written into the target, the caps
// that clamp it ([0x0083ECCC] = 1024/2048), the camera far plane (2048) and the 6x6 grid of
// 1024-unit terrain tiles drawn around the camera (three loops in polytrn).
//
// Object detail: 0x004397E0 and 0x004C5170 pick a model's LOD by comparing its projected size in
// pixels (16.16) against the thresholds in the .3di header (+0x20/+0x24/+0x28), and skip objects
// smaller than 0.75 px. Multiplying the projected size keeps the detailed models further out.
// ---------------------------------------------------------------------------
static double  g_ddMult = 1.0, g_lodMult = 1.0;
static volatile int32_t g_ddMult16 = 0x10000, g_lodMult16 = 0x10000;
static volatile float   g_lodMultF = 1.0f;

static void Emit8(std::vector<uint8_t>& v, std::initializer_list<int> b) { for (int x : b) v.push_back((uint8_t)x); }
static void Emit32(std::vector<uint8_t>& v, uint32_t x) { for (int i = 0; i < 4; ++i) v.push_back((uint8_t)(x >> (8 * i))); }

// reg = reg * [mult16] >> 16   (reg: 0 = eax, 1 = ecx, 6 = esi). Keeps every other register.
static void EmitScale(std::vector<uint8_t>& v, int reg, const volatile int32_t* mult16)
{
    uint32_t a = (uint32_t)(uintptr_t)mult16;
    if (reg == 0)
    {
        v.push_back(0x52);                                    // push edx
        v.push_back(0xF7); v.push_back(0x2D); Emit32(v, a);   // imul dword [mult16]
        v.insert(v.end(), { 0x0F, 0xAC, 0xD0, 0x10 });        // shrd eax, edx, 16
        v.push_back(0x5A);                                    // pop edx
        return;
    }
    v.push_back(0x50); v.push_back(0x52);                     // push eax / push edx
    v.push_back(0x8B); v.push_back((uint8_t)(0xC0 | reg));    // mov eax, reg
    v.push_back(0xF7); v.push_back(0x2D); Emit32(v, a);       // imul dword [mult16]
    v.insert(v.end(), { 0x0F, 0xAC, 0xD0, 0x10 });            // shrd eax, edx, 16
    v.push_back(0x8B); v.push_back((uint8_t)(0xC0 | (reg << 3)));  // mov reg, eax
    v.push_back(0x5A); v.push_back(0x58);                     // pop edx / pop eax
}

// Replace len bytes at siteVa (checked against expect) with a jump to body + jmp back to siteVa+len.
// v61: settings that can be switched in the menus (shared by the pause menu and Options > Mod)
static bool g_hiResArt = true, g_hiResFont = true;
static int  g_mfdMult = 3;              // current cockpit screen scale (1 = the game's)
static int  g_mfdCap = 1;               // the scale "High-res MFDs" uses (MfdResolution)
static bool g_mfdWant = true;           // High-res MFDs chosen (applied outside missions)
static bool g_gaugesUser = true;        // Live MFD gauges switched on
static bool g_reflOn = true;            // Sharp water reflections
static int  g_reflCap = 1024;
static bool g_menu43Want = true, g_menu43Start = true;
static int  g_masterVol = 10;           // 0..10, the game's whole audio session
static bool g_flirLod = true;           // v63b: FLIR LOD fix (full detail in the cockpit camera screens)
static int  g_paperdoll = 1;            // v63: art\\paperdoll1 or art\\paperdoll2
static int  g_grassIdx = 0;             // v63: grass distance 1x / 2x / 4x / Unlimited
static float g_grassDist = 128.0f;
static int  ModGet(int item);
static void ModSet(int item, int idx);
static const char* ModNote(int item);
static void ApplyMasterVolume();

// v63: extra options: grass distance, cockpit FOV (+ hotkeys), mouse sensitivity, map icon size
static const int kFovCount = 9, kSensCount = 9;
static const float kFovVals[kFovCount]  = { 0.7f, 0.8f, 0.9f, 1.0f, 1.1f, 1.2f, 1.3f, 1.4f, 1.5f };
static const float kSensVals[kSensCount] = { 0.25f, 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f, 2.5f, 3.0f };
static const float kIconVals[4] = { 0.5f, 0.75f, 1.0f, 1.25f };   // v63c
static int g_fovIdx = 3, g_fov3Idx = 3, g_sensIdx = 3, g_iconIdx = 2;   // the ini defaults (read in InstallExtras)
static float g_mouseSens = 1.0f, g_mapIconHud = 1.0f;
static bool g_mapIconUnify = true;              // v63b: [HUD] MapIconUnify
static int g_modKey[3] = { VK_ADD, VK_SUBTRACT, 0 };   // FOV wider / narrower, v67: pause menu (keyboard)
static int g_modBtn[3] = { 0, 0, -1 };                  // ... and stick codes (as the game's: 1..128 buttons, 0x81.. hat)
static const char* const* FovLabels()  { static const char* const t[kFovCount] = { "70%", "80%", "90%", "100%", "110%", "120%", "130%", "140%", "150%" }; return t; }
static const int kCamHCount = 17, kCamHMin = -6;     // v63l: -3 .. +5 m in half metres
static const char* const* CamHeightLabels() { static const char* const t[kCamHCount] = { "-3 m", "-2.5 m", "-2 m", "-1.5 m", "-1 m", "-0.5 m", "Default",
    "+0.5 m", "+1 m", "+1.5 m", "+2 m", "+2.5 m", "+3 m", "+3.5 m", "+4 m", "+4.5 m", "+5 m" }; return t; }
static const char* const* SensLabels() { static const char* const t[kSensCount] = { "25%", "50%", "75%", "100%", "125%", "150%", "200%", "250%", "300%" }; return t; }
static void IniW(const wchar_t* sec, const wchar_t* key, const wchar_t* val);
static void IniWInt(const wchar_t* sec, const wchar_t* key, int v) { wchar_t b[16]; swprintf(b, 16, L"%d", v); IniW(sec, key, b); }
static void ApplyGrass()
{
    static const float m[4] = { 1.0f, 1.5f, 2.0f, 3.0f };   // v63b: the engine holds 128 grass patches at most
    g_grassDist = 128.0f * m[g_grassIdx & 3];
}
static int ExtraGet(int item);
static void ExtraSet(int item, int idx);
static bool InstallBodyCave(const char* name, uintptr_t siteVa, const char* expect, std::vector<uint8_t> body)
{
    std::vector<uint8_t> e = ParseBytes(Widen(expect));
    size_t len = e.size();
    uintptr_t site = VaToLive(siteVa);
    if (!site || len < 5 || !BytesEqual(site, e))
    {
        Log("[%s] original bytes at 0x%08X don't match - skipped", name, (unsigned)siteVa);
        return false;
    }
    uint8_t* cave = (uint8_t*)VirtualAlloc(nullptr, body.size() + 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!cave) { Log("[%s] VirtualAlloc failed", name); return false; }
    memcpy(cave, body.data(), body.size());
    size_t i = body.size();
    cave[i++] = 0xE9;
    int32_t rel = (int32_t)((site + len) - ((uintptr_t)cave + i + 4));
    memcpy(cave + i, &rel, 4); i += 4;
    FlushInstructionCache(GetCurrentProcess(), cave, i);
    std::vector<uint8_t> j(len, 0x90);
    j[0] = 0xE9;
    rel = (int32_t)((uintptr_t)cave - (site + 5));
    memcpy(&j[1], &rel, 4);
    bool ok = WriteMem(site, j.data(), j.size());
    Log("[%s] 0x%08X: %s", name, (unsigned)siteVa, ok ? "ok" : "FAILED");
    return ok;
}


static uint32_t Live32(uintptr_t va) { return (uint32_t)VaToLive(va); }

static const double kUnlimitedView = 7.5;    // 15360 units: the most the 16.16 maths allows (0x0047943F doubles it)
static const double kUnlimitedLod  = 1000.0; // sizes saturate: every model always at full detail
static uint32_t g_tilesNow = 6;

static double ParseMult(const wchar_t* key, double def, double unlimited)
{
    std::wstring v = IniStr(L"Graphics", key, L"");
    if (v.empty()) return def;
    if (v[0] == L'u' || v[0] == L'U') return unlimited;
    return wcstod(v.c_str(), nullptr);
}

// Writes every immediate that depends on the draw distance. live = the game is running: also
// rescale the current target/cap and the far plane so the change shows straight away.
// v63i: the reflecting water starts at the screen line of a point a fixed 2000 units ahead (the constant
// 2000.0 at 0x00556ADC, used twice in the water code and nowhere else): follow the draw distance.
static uintptr_t g_waterFar = 0;
static void FindWaterDistance()
{
    uintptr_t a = VaToLive(0x00556ADC);
    if (!a || *(const float*)a != 2000.0f) { Log("[Water] reflection distance not found - left at the game's 2000"); return; }
    int refs = 0;
    const uint8_t* t = (const uint8_t*)VaToLive(0x00401000);
    for (size_t i = 0; i < 0x12A000; ++i) if (*(const uint32_t*)(t + i) == (uint32_t)a) ++refs;
    if (refs == 2) g_waterFar = a;
    Log("[Water] reflections %s", g_waterFar ? "reach as far as the view distance" : "left at the game's 2000 (used elsewhere too)");
}
static void ApplyDrawDistance(double m, bool live)
{
    if (m < 1.0) m = 1.0;
    if (m > kUnlimitedView) m = kUnlimitedView;
    double old = g_ddMult;
    g_ddMult = m;
    g_ddMult16 = (int32_t)(m * 65536.0 + 0.5);
    if (g_waterFar) { float wf = (float)(2000.0 * m); WriteMem(g_waterFar, &wf, 4); }
    uint32_t cap2048 = (uint32_t)(0x8000000 * m), cap1024 = (uint32_t)(0x4000000 * m);
    auto W32 = [](uintptr_t va, size_t off, uint32_t v) { uintptr_t l = VaToLive(va); if (l) WriteMem(l + off, &v, 4); };
    auto W8  = [](uintptr_t va, size_t off, uint8_t v)  { uintptr_t l = VaToLive(va); if (l) WriteMem(l + off, &v, 1); };
    W32(0x004CB179, 6, cap2048);
    W32(0x004D7FFE, 2, cap1024);
    W32(0x004D8004, 2, cap1024);
    W32(0x004CBA9E, 1, cap2048);
    W32(0x0048A1B7, 1, (uint32_t)(2048 * m + 0.5));
    int tiles = (int)ceil(2.0 * 2048.0 * m / 1024.0) + 1;
    if (tiles < 6) tiles = 6;
    if (tiles > 33) tiles = 33;
    uint32_t back = (uint32_t)((tiles - 1) * 512);
    W32(0x004D0919, 2, back); W32(0x004D092A, 1, back); W32(0x004D0944, 3, (uint32_t)tiles); W8(0x004D09E8, 2, (uint8_t)(tiles - 1));
    W32(0x004D0B47, 2, back); W32(0x004D0B58, 1, back); W32(0x004D0B72, 3, (uint32_t)tiles); W8(0x004D0C16, 2, (uint8_t)(tiles - 1));
    W32(0x004D0E76, 2, back); W32(0x004D0E87, 1, back); W32(0x004D0EA5, 3, (uint32_t)tiles); W8(0x004D0F51, 2, (uint8_t)(tiles - 1));
    g_tilesNow = (uint32_t)tiles;
    if (live && old > 0.0 && old != m)
    {
        double r = m / old;
        int32_t* target = (int32_t*)VaToLive(0x0083EC28);
        int32_t* cap    = (int32_t*)VaToLive(0x0083ECCC);
        float*   farp   = (float*)VaToLive(0x0057EA64);
        if (cap)    *cap    = (int32_t)(*cap * r);
        if (target) *target = (int32_t)(*target * r);   // the current distance eases toward it
        if (farp)   *farp   = (float)(2048.0 * m);
    }
}

static bool g_ddInstalled = false;
static void InstallDrawDistance()
{
    double m = ParseMult(L"DrawDistance", 2.0, kUnlimitedView);
    const uint32_t ec28 = Live32(0x0083EC28);
    int n = 0;
    {
        std::vector<uint8_t> b = { 0xC1, 0xE0, 0x10, 0x83, 0xC4, 0x04, 0x3D, 0x00, 0x00, 0x00, 0x08,
                                   0x7E, 0x05, 0xB8, 0x00, 0x00, 0x00, 0x08 };
        EmitScale(b, 0, &g_ddMult16);
        b.insert(b.end(), { 0x39, 0xC0 });
        n += InstallBodyCave("DrawDistance: .ENV fog_level", 0x004CB89A, "C1 E0 10 83 C4 04 3D 00 00 00 08", b);
    }
    {
        std::vector<uint8_t> b = { 0xC1, 0xE1, 0x10 };
        EmitScale(b, 1, &g_ddMult16);
        b.push_back(0x89); b.push_back(0x0D); Emit32(b, ec28);
        n += InstallBodyCave("DrawDistance: script fog", 0x00478848, "C1 E1 10 89 0D 28 EC 83 00", b);
    }
    {
        std::vector<uint8_t> b = { 0x8B, 0x0D }; Emit32(b, Live32(0x00F9D3DC));
        EmitScale(b, 1, &g_ddMult16);
        b.push_back(0x89); b.push_back(0x0D); Emit32(b, ec28);
        n += InstallBodyCave("DrawDistance: mission fog", 0x0048A5F2, "8B 0D DC D3 F9 00 89 0D 28 EC 83 00", b);
    }
    static const struct { uintptr_t va; const char* e; } imm[] = {
        { 0x004CB179, "C7 05 CC EC 83 00 00 00 00 08" }, { 0x004D7FFE, "81 E1 00 00 00 04" }, { 0x004D8004, "81 C1 00 00 00 04" },
        { 0x004CBA9E, "B8 00 00 00 08" }, { 0x0048A1B7, "68 00 08 00 00" },
        { 0x004D0919, "81 EF 00 0A 00 00" }, { 0x004D092A, "2D 00 0A 00 00" }, { 0x004D0944, "C7 45 08 06 00 00 00" }, { 0x004D09E8, "83 FB 05" },
        { 0x004D0B47, "81 EE 00 0A 00 00" }, { 0x004D0B58, "2D 00 0A 00 00" }, { 0x004D0B72, "C7 45 F8 06 00 00 00" }, { 0x004D0C16, "83 FF 05" },
        { 0x004D0E76, "81 EE 00 0A 00 00" }, { 0x004D0E87, "2D 00 0A 00 00" }, { 0x004D0EA5, "C7 45 FC 06 00 00 00" }, { 0x004D0F51, "83 FB 05" },
    };
    for (auto& i : imm)
    {
        uintptr_t l = VaToLive(i.va);
        if (!l || !BytesEqual(l, ParseBytes(Widen(i.e)))) { Log("[DrawDistance] code at 0x%08X doesn't match - draw distance left alone", (unsigned)i.va); return; }
    }
    if (n != 3) { Log("[DrawDistance] only %d of 3 caves installed - left alone", n); return; }
    g_ddMult = 1.0;
    FindWaterDistance();
    ApplyDrawDistance(m, false);
    g_ddInstalled = true;
    Log("[DrawDistance] x%.2f%s: terrain grid %ux%u tiles, far plane %d (changeable in Options > Video)",
        g_ddMult, g_ddMult >= kUnlimitedView ? " (unlimited)" : "", g_tilesNow, g_tilesNow, (int)(2048 * g_ddMult + 0.5));
}

// ---------------------------------------------------------------------------
// Haze distance (v42). The haze is the game's linear distance fog, set through 0x004A5810(start, end,
// colour) from three places (0x004CBACD/0x004CBB0C/0x004CBBFD), always with end = the current view
// distance. So a longer draw distance also thins the haze. Here the fog end follows the original
// distance times g_hazeMult instead (each mission's own fog level still scales it), capped at the draw
// distance so the edge of the terrain stays hidden. 0 = Auto: the game's own behaviour.
// ---------------------------------------------------------------------------
typedef void (__cdecl* FogSet_t)(float start, float end, uint32_t colour);
static double g_hazeMult = 0.0;
static bool   g_hazeInstalled = false;
static int HazeIndex() { return g_hazeMult <= 0.0 ? 0 : g_hazeMult < 1.5 ? 1 : g_hazeMult < 2.5 ? 2 : g_hazeMult < 3.5 ? 3 : 4; }

static void __cdecl FogSetWrap(float start, float end, uint32_t colour)
{
    float e = end;
    if (g_hazeMult > 0.0 && g_ddMult > 0.0)
    {
        float h = (float)(end / g_ddMult * g_hazeMult);
        if (h < e) e = h;
        if (e < start + 1.0f) e = start + 1.0f;
    }
    ((FogSet_t)VaToLive(0x004A5810))(start, e, colour);
}

static bool InMission();
static void ApplyHaze(double m, bool live)
{
    g_hazeMult = m < 0.0 ? 0.0 : m;
    if (!live || !g_hazeInstalled || !InMission()) return;
    // the game only sets the fog while the distance eases toward its target: set it now
    const int32_t* cur = (const int32_t*)VaToLive(0x0083EC20);
    const uint32_t* col = (const uint32_t*)VaToLive(0x0083EC00);
    if (cur && col && *cur >= 0x10000) FogSetWrap(0.5f, (float)(*cur * (1.0 / 65536.0)), *col);
}

static void InstallHaze()
{
    std::wstring v = IniStr(L"Graphics", L"Haze", L"Auto");
    double m = (v.empty() || v[0] == L'A' || v[0] == L'a') ? 0.0 : wcstod(v.c_str(), nullptr);
    if (m > 0.0 && m < 1.0) m = 1.0;
    int n = 0;
    static const uintptr_t sites[3] = { 0x004CBACD, 0x004CBB0C, 0x004CBBFD };
    for (uintptr_t s : sites) n += RedirectCall(s, 0x004A5810, (void*)&FogSetWrap) ? 1 : 0;
    g_hazeInstalled = n == 3;
    ApplyHaze(m, false);
    Log("[Haze] %s (%d of 3 fog calls; changeable in Options > Video)",
        m <= 0.0 ? "Auto: follows the draw distance" : m < 1.5 ? "1x (original)" : m < 2.5 ? "2x" : m < 3.5 ? "3x" : "4x", n);
}

// ---------------------------------------------------------------------------
// Terrain patch cache (v20) - the cause of the white flashing terrain.
//
// polytrn keeps, for each of 8 detail levels, a cache of built terrain patches (0x00767A38, 8 x
// 0x2EF0 bytes: 0x30-byte header + up to 44 slots of 0x110). Level L gets min(3 * 4^L, 12 + 32 *
// terrain detail) slots, so the coarse levels used for distant ground get only 3 and 12 slots.
// When more distinct patches of a level are visible than it has slots (wider Hor+ view, longer draw
// distance), they evict each other within the frame and the evicted ones aren't drawn: white sky
// shows through. We move the 8 caches to a bigger block and give every level the same slot count.
// The per-frame "missing patches" array in 0x004CC230 is on the stack (64 entries); it is enlarged
// to 192 so the raised per-level lists (127) can't overrun it.
// ---------------------------------------------------------------------------
static uint8_t*  g_terrainCache = nullptr;
static uint32_t  g_tcStride = 0x2EF0;
static int       g_tcSlots = 0;
static volatile LONG g_tcMax[8];
static volatile LONG g_tcCalls = 0;
static int       g_tcLogs = 0;

static void __cdecl RecordTerrainLevel(int level, int count)
{
    if (level < 0 || level >= 8) return;
    if (count > g_tcMax[level]) g_tcMax[level] = count;
    if (InterlockedIncrement(&g_tcCalls) % 4000 != 0 || g_tcLogs >= 12) return;
    ++g_tcLogs;
    char buf[400]; int n = 0;
    const uint8_t* base = g_terrainCache ? g_terrainCache : (const uint8_t*)VaToLive(0x00767A38);
    for (int l = 0; l < 7; ++l)
    {
        int slots = base ? *(const int32_t*)(base + l * g_tcStride + 0x1C) : -1;
        n += snprintf(buf + n, sizeof buf - n, " L%d %ld/%d", l, (long)g_tcMax[l], slots);
        g_tcMax[l] = 0;
    }
    Log("[Terrain] most patches needed per level / cache slots:%s", buf);
}

static void InstallTerrainCache()
{
    int slots = IniInt(L"HorPlus", L"TerrainCacheSlots", 256);
    if (slots < 44) { Log("[Terrain] patch cache left at the game's size"); }
    else
    {
        if (slots > 256) slots = 256;
        struct S { uintptr_t va; const char* expect; };
        static const S check[] = {
            { 0x004CC233, "81 EC 18 01 00 00" }, { 0x004CC277, "8D 8D E8 FE FF FF" },
            { 0x004CC2B0, "8D 8D E8 FE FF FF" }, { 0x004CC302, "8D 85 E8 FE FF FF" },
            { 0x004CC4C2, "8D 34 49 C1 E6 04 2B F1 C1 E6 04 2B F1 C1 E6 04" }, { 0x004CC4D2, "81 C6 38 7A 76 00" },
            { 0x004CC511, "8D 0C 40 C1 E1 04 2B C8 C1 E1 04 2B C8 C1 E1 04" }, { 0x004CC521, "81 C1 38 7A 76 00" },
            { 0x004CC034, "BE 38 7A 76 00" }, { 0x004CC04E, "81 C6 F0 2E 00 00" }, { 0x004CC055, "81 FE B8 F1 77 00" },
            { 0x004CC071, "BE 38 7A 76 00" }, { 0x004CC07D, "81 C6 F0 2E 00 00" }, { 0x004CC083, "81 FE B8 F1 77 00" },
            { 0x004CC0ED, "B9 BC 0B 00 00" }, { 0x004CC163, "8B 0D CC 91 78 00" }, { 0x004CC16B, "8D 04 40" },
            { 0x004CC180, "3D FF FF 00 00" },
        };
        bool ok = true;
        for (const S& s : check)
        {
            uintptr_t live = VaToLive(s.va);
            if (!live || !BytesEqual(live, ParseBytes(Widen(s.expect))))
            { Log("[Terrain] patch cache: code at 0x%08X doesn't match - left alone", (unsigned)s.va); ok = false; break; }
        }
        uint32_t stride = (0x30 + (uint32_t)slots * 0x110 + 15) & ~15u;
        if (ok) g_terrainCache = (uint8_t*)VirtualAlloc(nullptr, stride * 8 + 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (ok && g_terrainCache)
        {
            g_tcStride = stride; g_tcSlots = slots;
            uint32_t base = (uint32_t)(uintptr_t)g_terrainCache, end = base + stride * 8;
            auto W = [](uintptr_t va, size_t off, const void* p, size_t n) { WriteMem(VaToLive(va) + off, p, n); };
            uint32_t frame = 0x518, disp = (uint32_t)-0x518;     // v61: room for 320 (lists hold up to 256)
            W(0x004CC233, 2, &frame, 4);                        // sub esp, 0x518
            W(0x004CC277, 2, &disp, 4); W(0x004CC2B0, 2, &disp, 4); W(0x004CC302, 2, &disp, 4);
            uint8_t m1[16] = { 0x69, 0xF1 }; memcpy(m1 + 2, &stride, 4); memset(m1 + 6, 0x90, 10);   // imul esi, ecx, stride
            uint8_t m2[16] = { 0x69, 0xC8 }; memcpy(m2 + 2, &stride, 4); memset(m2 + 6, 0x90, 10);   // imul ecx, eax, stride
            W(0x004CC4C2, 0, m1, 16); W(0x004CC4D2, 2, &base, 4);
            W(0x004CC511, 0, m2, 16); W(0x004CC521, 2, &base, 4);
            W(0x004CC034, 1, &base, 4); W(0x004CC04E, 2, &stride, 4); W(0x004CC055, 2, &end, 4);
            W(0x004CC071, 1, &base, 4); W(0x004CC07D, 2, &stride, 4); W(0x004CC083, 2, &end, 4);
            uint32_t dw = stride / 4; W(0x004CC0ED, 1, &dw, 4);  // zeroing on release
            uint8_t ms[6] = { 0xB9 }; memcpy(ms + 1, &slots, 4); ms[5] = 0x90;   // mov ecx, slots
            W(0x004CC163, 0, ms, 6);
            uint8_t me[3] = { 0x8B, 0xC1, 0x90 };               // every level gets the full count
            W(0x004CC16B, 0, me, 3);
            uint32_t vlim = 0x80000; W(0x004CC180, 1, &vlim, 4); // vertices per level (indices are per-slot)
            Log("[Terrain] patch cache moved: %d slots for every detail level (was 3/12/44)", slots);
        }
    }
    // diagnostic: log the most patches each level needs
    std::vector<uint8_t> b = { 0x55, 0x8B, 0xEC, 0x8B, 0x4D, 0x08,   // original: push ebp / mov ebp,esp / mov ecx,[ebp+8]
                               0x60, 0xFF, 0x75, 0x10, 0x51,          // pushad / push [ebp+0x10] / push ecx
                               0xE8, 0, 0, 0, 0,                      // call RecordTerrainLevel (fixed below)
                               0x83, 0xC4, 0x08, 0x61 };              // add esp,8 / popad
    // InstallBodyCave copies the body, so the call is made absolute through eax instead.
    b.resize(11);
    b.push_back(0xB8); Emit32(b, (uint32_t)(uintptr_t)&RecordTerrainLevel);  // mov eax, fn
    b.push_back(0xFF); b.push_back(0xD0);                                   // call eax
    b.insert(b.end(), { 0x83, 0xC4, 0x08, 0x61 });                         // add esp,8 / popad
    InstallBodyCave("Terrain: level usage log", 0x004CC4B0, "55 8B EC 8B 4D 08", b);
}

// ---------------------------------------------------------------------------
// Terrain texture cache (v21) - what actually made distant ground white.
//
// Ground textures are rendered on demand into a cache of 72 entries at 0x007CCAF0 (0x18 bytes each:
// 4-dword key, last-used frame, 256x256 texture). An entry can only be reused if it wasn't used in
// the last frame (0x004D1F57); if all 72 are in use the patch is drawn with no texture bound, which
// shows as white. Camera cuts and fades in cutscenes need many new textures at once, and the wider
// and longer view needs more than 72 per frame. We move the table to a bigger block; every one of the
// 29 instructions that addresses it is re-pointed (table base and end values alike).
// ---------------------------------------------------------------------------
static void InstallTerrainTextureCache()
{
    int n = IniInt(L"HorPlus", L"TerrainTextureCache", 1024);
    if (n <= 72) { Log("[Terrain] texture cache left at 72"); return; }
    if (n > 1024) n = 1024;
    struct S { uintptr_t va; const char* expect; };
    static const S sites[] = {
        { 0x004D1A7A, "B8 F4 CA 7C 00" },          { 0x004D1A99, "3D B4 D1 7C 00" },
        { 0x004D1AC0, "8B 86 04 CB 7C 00" },       { 0x004D1AD8, "89 8E 00 CB 7C 00" },
        { 0x004D1F1E, "B8 F4 CA 7C 00" },          { 0x004D1F3E, "3D B4 D1 7C 00" },
        { 0x004D1F57, "B9 00 CB 7C 00" },          { 0x004D1F6E, "81 F9 C0 D1 7C 00" },
        { 0x004D1F92, "89 97 F0 CA 7C 00" },       { 0x004D1FA1, "89 B7 F4 CA 7C 00" },
        { 0x004D1FA7, "89 8F F8 CA 7C 00" },       { 0x004D1FAD, "89 87 FC CA 7C 00" },
        { 0x004D1FB3, "89 9F 00 CB 7C 00" },       { 0x004D1FD5, "8B 87 F4 CA 7C 00" },
        { 0x004D1FF3, "8B 97 04 CB 7C 00" },       { 0x004D2021, "89 0C C5 00 CB 7C 00" },
        { 0x004D252C, "8B 88 04 CB 7C 00" },       { 0x004D2AA3, "BE 04 CB 7C 00" },
        { 0x004D2AD7, "81 FE C4 D1 7C 00" },       { 0x004D2C02, "BE F0 CA 7C 00" },
        { 0x004D2C64, "81 FE B0 D1 7C 00" },       { 0x004D3EA9, "BF F4 CA 7C 00" },
        { 0x004D3F16, "81 FF B4 D1 7C 00" },       { 0x004D3F7F, "BF F4 CA 7C 00" },
        { 0x004D3FEB, "81 FF B4 D1 7C 00" },       { 0x004D436D, "B8 F0 CA 7C 00" },
        { 0x004D437F, "3D B0 D1 7C 00" },          { 0x004D444A, "B8 00 CB 7C 00" },
        { 0x004D445E, "3D C0 D1 7C 00" },
    };
    const uint32_t oldBase = 0x007CCAF0, oldEnd = oldBase + 72 * 0x18;   // 0x007CD1B0
    for (const S& s : sites)
    {
        uintptr_t live = VaToLive(s.va);
        if (!live || !BytesEqual(live, ParseBytes(Widen(s.expect))))
        { Log("[Terrain] texture cache: code at 0x%08X doesn't match - left at 72", (unsigned)s.va); return; }
    }
    uint8_t* table = (uint8_t*)VirtualAlloc(nullptr, (size_t)n * 0x18 + 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!table) { Log("[Terrain] texture cache: out of memory"); return; }
    uint32_t newBase = (uint32_t)(uintptr_t)table, newEnd = newBase + (uint32_t)n * 0x18;
    int done = 0;
    for (const S& s : sites)
    {
        std::vector<uint8_t> b = ParseBytes(Widen(s.expect));
        uintptr_t live = VaToLive(s.va);
        for (size_t i = 1; i + 4 <= b.size(); ++i)
        {
            uint32_t v; memcpy(&v, &b[i], 4);
            if (v < oldBase || v > oldEnd + 0x14) continue;
            uint32_t nv = (v >= oldEnd) ? newEnd + (v - oldEnd) : newBase + (v - oldBase);
            if (WriteMem(live + i, &nv, 4)) ++done;
            break;
        }
    }
    Log("[Terrain] texture cache raised from 72 to %d ground textures (%d of 29 references moved)", n, done);
}

static bool g_lodInstalled = false;
static void ApplyObjectLod(double m)
{
    if (m < 1.0) m = 1.0;
    if (m > kUnlimitedLod) m = kUnlimitedLod;
    g_lodMult = m;
    g_lodMult16 = (int32_t)(m * 65536.0 + 0.5);
    g_lodMultF = (float)m;
    uint32_t minSize = (uint32_t)(0xC000 / m); if (minSize < 1) minSize = 1;
    uintptr_t l = VaToLive(0x004C6A25);
    if (l) WriteMem(l + 6, &minSize, 4);
}

// reg = min(reg * [mult16] >> 16, 0x7FFFFFFF) for positive sizes (object LOD can be huge)
static void EmitScaleSat(std::vector<uint8_t>& v, int reg, const volatile int32_t* mult16)
{
    uint32_t a = (uint32_t)(uintptr_t)mult16;
    v.push_back(0x50); v.push_back(0x52);                                  // push eax / push edx
    if (reg != 0) { v.push_back(0x8B); v.push_back((uint8_t)(0xC0 | reg)); } // mov eax, reg
    v.push_back(0xF7); v.push_back(0x2D); Emit32(v, a);                    // imul dword [mult16]
    v.insert(v.end(), { 0x81, 0xFA, 0xFF, 0x7F, 0x00, 0x00 });             // cmp edx, 0x7FFF
    v.insert(v.end(), { 0x7E, 0x07 });                                     // jle +7
    v.insert(v.end(), { 0xB8, 0xFF, 0xFF, 0xFF, 0x7F });                   // mov eax, 0x7FFFFFFF
    v.insert(v.end(), { 0xEB, 0x04 });                                     // jmp +4
    v.insert(v.end(), { 0x0F, 0xAC, 0xD0, 0x10 });                         // shrd eax, edx, 16
    if (reg != 0) { v.push_back(0x8B); v.push_back((uint8_t)(0xC0 | (reg << 3))); v.push_back(0x5A); v.push_back(0x58); }  // mov reg,eax / pop edx / pop eax
    else { v.push_back(0x5A); v.push_back(0x83); v.push_back(0xC4); v.push_back(0x04); }  // pop edx / add esp,4 (keep new eax)
}

static void InstallObjectLod()
{
    double m = ParseMult(L"ObjectLOD", 4.0, kUnlimitedLod);
    int n = 0;
    {   // scenery list (0x004397E0): size factor = detail*0.33 + 0.34, then * ObjectLOD
        std::vector<uint8_t> b = { 0xD8, 0x05 }; Emit32(b, Live32(0x00556578));
        b.push_back(0xD8); b.push_back(0x0D); Emit32(b, (uint32_t)(uintptr_t)&g_lodMultF);
        n += InstallBodyCave("ObjectLOD: scenery", 0x004397F8, "D8 05 78 65 55 00", b);
    }
    {   // the float->int of a huge size gives 0x80000000 (negative = "too small"): saturate it instead
        std::vector<uint8_t> b = { 0x3D, 0x00, 0x00, 0x00, 0x80,       // cmp eax, 0x80000000
                                   0x75, 0x05,                         // jne +5
                                   0xB8, 0xFF, 0xFF, 0xFF, 0x7F,       // mov eax, 0x7FFFFFFF
                                   0x3D, 0x00, 0xC0, 0x00, 0x00 };     // cmp eax, 0.75 (original)
        n += InstallBodyCave("ObjectLOD: scenery size limit", 0x00439833, "3D 00 C0 00 00", b);
    }
    {   // units/vehicles (0x004C5170): esi = projected size
        std::vector<uint8_t> b;
        EmitScaleSat(b, 6, &g_lodMult16);
        b.insert(b.end(), { 0x81, 0xFE, 0x00, 0xC0, 0x00, 0x00 });
        n += InstallBodyCave("ObjectLOD: units", 0x004C527E, "81 FE 00 C0 00 00", b);
    }
    uintptr_t l = VaToLive(0x004C6A25);
    bool immOk = l && BytesEqual(l, ParseBytes(L"81 3D F8 D3 C0 00 00 C0 00 00"));
    if (n != 3 || !immOk) { Log("[ObjectLOD] %d of 3 caves - %s", n, immOk ? "partial" : "code doesn't match"); }
    g_lodInstalled = n == 3 && immOk;
    if (immOk) ApplyObjectLod(m);
    Log("[ObjectLOD] x%.0f%s (changeable in Options > Video)", g_lodMult, g_lodMult >= kUnlimitedLod ? " (unlimited)" : "");
}

// ---------------------------------------------------------------------------
// HUD (v23). The flight HUD lives in a 1024x768 virtual space; 0x004C9330(ctx, &x, &y) turns a point
// into pixels with x*W/1024 and y*H/768 (stretched sideways on wide screens), 0x004C9380 does the
// reverse, and the HUD fonts are scaled by W/1024 (0x00488210, called with the HUD width at
// 0x0048AA66). We scale uniformly by H/768 instead:
//   Edges    - elements on the left stay on the left edge, right ones on the right edge, centre
//              ones (crosshair, compass centre) in the centre. Narrow blend bands keep the mapping
//              continuous and reversible (some code converts to pixels and back).
//   Centered - the whole HUD in the middle 4:3 of the screen.
//   Stretched - the game's original.
// Positions that the game computes in pixels (3D target markers, compass tape ticks) are unchanged.
// ---------------------------------------------------------------------------
static int       g_hudMode = 1;          // 0 = stretched, 1 = edges, 2 = centered
static uintptr_t g_hudCtx = 0;
static const double kHudL = 300, kHudC1 = 400, kHudC2 = 624, kHudR = 724;

static volatile int32_t g_hud43W = 1024;          // the HUD's 4:3 width in pixels
static volatile int32_t g_hud43Off = 0;          // v63i: its left edge on the screen
static bool HudWide(const int32_t* ctx, double& W, double& s)
{
    if (!g_hudMode || (uintptr_t)ctx != g_hudCtx || ctx[0] <= 0 || ctx[1] <= 0) return false;
    W = ctx[0];
    double Wv = ctx[1] * 4.0 / 3.0;
    if (W <= Wv * 1.01) return false;
    s = Wv / 1024.0;
    return true;
}

// The cockpit control screen (FARP reload menu, F8; [0x00895430]) is one 4:3 layout: while it is open
// the HUD uses the centred mapping, so its boxes, bars and text keep their places relative to each other.
static volatile int g_hudPanel = 0;     // drawing one of the 4:3 text panels (briefing, mission text)
static volatile int g_hudMapDraw = 0;   // v47: drawing the map (0x004B1AA0 / 0x004B2AD0)
static int HudModeNow()
{
    // the map mixes HUD points with positions it works out in pixels from the right screen edge: only the
    // edge-pinned mapping keeps the two together (with Centered it ended up across the middle of the screen)
    if (g_hudMode == 2 && g_hudMapDraw) return 1;
    if (g_hudMode == 1)
    {
        if (g_hudPanel) return 2;
        const int32_t* cs = (const int32_t*)VaToLive(0x00895430);
        if (cs && *cs) return 2;
    }
    return g_hudMode;
}

// The HUD's full-size text panels (box 128..896 wide: briefing / mission text, 0x004BBEA0, 0x004BAC80, and
// 0x004BBC00) are 4:3 layouts: their calls are wrapped so they use the centred mapping, like at 4:3.
typedef void (__cdecl* HudPanel_t)(void*);
static HudPanel_t g_panelFn[6] = {};
template <int N> static void __cdecl HudPanelWrap(void* ctx) { ++g_hudPanel; g_panelFn[N](ctx); --g_hudPanel; }
// v39: the FARP reload / loadout menus ([0x00895424] / [0x00895428], numbered rows, drawn by 0x004BA860)
typedef void (__cdecl* HudMenu_t)(void*, int);
static HudMenu_t g_farpFn = nullptr;
static void __cdecl FarpMenuWrap(void* ctx, int which) { ++g_hudPanel; g_farpFn(ctx, which); --g_hudPanel; }
// v63d: the recent-messages box (R, [0x0089543C] bit 0, 0x004BB650(ctx, 1000, y)): its box and lines
typedef void (__cdecl* HudMsgs_t)(void*, int, int);
static void __cdecl RecentMsgWrap(void* ctx, int a, int b) { ++g_hudPanel; ((HudMsgs_t)VaToLive(0x004BB650))(ctx, a, b); --g_hudPanel; }
// v40: the FARP screen itself (reload/loadout, open while [0x005A7F98]) is drawn by 0x0043CAE0, called
// from the HUD at 0x004AB265 (it returns non-zero when it drew, and the HUD then stops)
typedef int (__cdecl* FarpScreen_t)();
static FarpScreen_t g_farpScreenFn = nullptr;
static int __cdecl FarpScreenWrap() { ++g_hudPanel; int r = g_farpScreenFn(); --g_hudPanel; if (r) g_hudTick = GetTickCount(); return r; }
typedef void (__cdecl* MapA_t)();
typedef void (__cdecl* MapB_t)(int, int, int, int, int);
static void __cdecl MapDrawWrapA() { ++g_hudMapDraw; ((MapA_t)VaToLive(0x004B1AA0))(); --g_hudMapDraw; }
struct FadeScope { int was; explicit FadeScope(int tenths) : was(g_fadeNow) { g_fadeNow = g_fadeOk ? tenths * 255 / 10 : 255; } ~FadeScope() { g_fadeNow = was; } };
static void __cdecl MapDrawWrapB(int a, int b, int c, int d, int e) { FadeScope fs(g_hudOpacity); ++g_hudMapDraw; ((MapB_t)VaToLive(0x004B2AD0))(a, b, c, d, e); --g_hudMapDraw; }
// v63i: the message review (R, 0x004BBC00): the box is a HUD panel (4:3, centred), but the text's place,
// columns and line spacing are worked out in pixels from the full screen width, so on a wide screen it sat
// left of the box. The width it reads becomes the 4:3 one, and both columns move by the side offset.
// v63j: c4.exe is compiled differently from the LAN build, so no byte patterns: the function gets a copy of
// the HUD's screen record with the 4:3 width in it, and its two text calls (the only function it calls twice
// besides the point conversion 0x004C9380) go through ReviewText, which adds the side offset.
struct CallScan { uintptr_t target; int n; uintptr_t site[4]; };
static std::vector<CallScan> ScanCalls(uintptr_t va, size_t len)
{
    std::vector<CallScan> v;
    const uint8_t* b = (const uint8_t*)VaToLive(va);
    for (size_t i = 0; b && i + 5 <= len; ++i)
    {
        if (b[i] != 0xE8) continue;
        uintptr_t t = va + i + 5 + *(const int32_t*)(b + i + 1);
        if (t < 0x00401000 || t >= 0x0052B060) continue;
        bool had = false;
        for (CallScan& c : v) if (c.target == t) { if (c.n < 4) c.site[c.n] = va + i; ++c.n; had = true; }
        if (!had) { CallScan c = { t, 1, { va + i } }; v.push_back(c); }
    }
    return v;
}
static void LogCode(const char* what, uintptr_t va, size_t len)      // for the next version, when code isn't recognised
{
    const uint8_t* b = (const uint8_t*)VaToLive(va);
    for (size_t i = 0; b && i < len; i += 32) Log("[Code] %s %08X: %s", what, (unsigned)(va + i), Hex(b + i, 32).c_str());
}
typedef int (__cdecl* ReviewText_t)(void*, int, int, int, const char*, void*, uint32_t, int);
static ReviewText_t g_reviewText = nullptr;
static bool g_inReview = false;
static int __cdecl ReviewText(void* ctx, int x, int y, int a, const char* text, void* font, uint32_t col, int align)
{
    if (g_inReview) { ctx = (void*)g_hudCtx; x += g_hud43Off; }
    return g_reviewText(ctx, x, y, a, text, font, col, align);
}
static void __cdecl ReviewWrap(void* ctx)
{
    ++g_hudPanel;
    if (g_reviewText && g_hud43Off > 0 && (uintptr_t)ctx == g_hudCtx)
    {
        int32_t copy[16]; memcpy(copy, ctx, sizeof copy);
        copy[0] = g_hud43W;
        g_inReview = true; g_panelFn[2](copy); g_inReview = false;
    }
    else g_panelFn[2](ctx);
    --g_hudPanel;
}
static void InstallMessageReview()
{
    size_t len = 0x2A0;                                              // at most up to the next panel, 0x004BBEA0
    const uint8_t* code = (const uint8_t*)VaToLive(0x004BBC00);
    for (size_t i = 0x100; code && i < 0x2A0; ++i)                   // its end: ret and padding
        if (code[i] == 0xC3 && ((code[i + 1] == 0x90 && code[i + 2] == 0x90) || (code[i + 1] == 0xCC && code[i + 2] == 0xCC))) { len = i + 1; break; }
    std::vector<CallScan> v = ScanCalls(0x004BBC00, len);
    const CallScan* hit = nullptr; int n = 0;
    for (const CallScan& c : v) if (c.n == 2 && c.target != 0x004C9380 && c.target != 0x004C9330) { hit = &c; ++n; }
    if (n == 1 && RedirectCall(hit->site[0], hit->target, (void*)&ReviewText) && RedirectCall(hit->site[1], hit->target, (void*)&ReviewText))
        g_reviewText = (ReviewText_t)VaToLive(hit->target);
    Log("[HUD] message review (R) text inside its box: %s", g_reviewText ? "ok" : "text calls not recognised - left alone");
    if (!g_reviewText)
    {
        for (const CallScan& c : v) Log("[Code] review calls 0x%08X x%d", (unsigned)c.target, c.n);
        LogCode("review", 0x004BBC00, 0x200);
    }
}
static void InstallHudPanels()
{
    InstallMessageReview();
    {
        bool a = RedirectCall(0x004AB208, 0x004B1AA0, (void*)&MapDrawWrapA);
        bool b = RedirectCall(0x004AB4F1, 0x004B2AD0, (void*)&MapDrawWrapB);
        Log("[HUD] map kept together in the Centered layout: %s", a && b ? "ok" : a || b ? "partly" : "calls not found");
    }
    static const struct { uintptr_t site, fn; int n; } k[] = {
        { 0x004BC122, 0x004BBEA0, 0 }, { 0x004BC146, 0x004BAC80, 1 }, { 0x004BC158, 0x004BBC00, 2 }, { 0x0048113A, 0x004BBC00, 2 },
        // v63b: the message log (R, box 170..854: its text ended up outside the box), and two more boxed panels
        { 0x004BC10E, 0x004BBB20, 3 }, { 0x004BC134, 0x004BB460, 4 }, { 0x004BC16A, 0x004BAAC0, 5 } };
    static void* const wraps[6] = { (void*)&HudPanelWrap<0>, (void*)&HudPanelWrap<1>, (void*)&ReviewWrap,
                                    (void*)&HudPanelWrap<3>, (void*)&HudPanelWrap<4>, (void*)&HudPanelWrap<5> };
    int n = 0;
    for (auto& e : k)
    {
        uintptr_t site = VaToLive(e.site), fn = VaToLive(e.fn);
        const uint8_t* p = (const uint8_t*)site;
        if (!p || p[0] != 0xE8 || site + 5 + *(const int32_t*)(p + 1) != fn) continue;
        g_panelFn[e.n] = (HudPanel_t)fn;
        int32_t rel = (int32_t)((uintptr_t)wraps[e.n] - (site + 5));
        if (WriteMem(site + 1, &rel, 4)) ++n;
    }
    if (RedirectCall(0x004BC0FD, 0x004BB650, (void*)&RecentMsgWrap)) ++n;
    {
        uintptr_t site = VaToLive(0x004BC18B), fn = VaToLive(0x004BA860);
        const uint8_t* p = (const uint8_t*)site;
        if (p && p[0] == 0xE8 && site + 5 + *(const int32_t*)(p + 1) == fn)
        {
            g_farpFn = (HudMenu_t)fn;
            int32_t rel = (int32_t)((uintptr_t)&FarpMenuWrap - (site + 5));
            if (WriteMem(site + 1, &rel, 4)) ++n;
        }
    }
    {
        uintptr_t site = VaToLive(0x004AB265), fn = VaToLive(0x0043CAE0);
        const uint8_t* p = (const uint8_t*)site;
        if (p && p[0] == 0xE8 && site + 5 + *(const int32_t*)(p + 1) == fn)
        {
            g_farpScreenFn = (FarpScreen_t)fn;
            int32_t rel = (int32_t)((uintptr_t)&FarpScreenWrap - (site + 5));
            if (WriteMem(site + 1, &rel, 4)) ++n;
        }
    }
    Log("[HUD] text panels and FARP screens kept at 4:3 in the centre (%d of 10 calls)", n);
}

static double HudMapX(double x, double W, double s)
{
    auto left   = [&](double v) { return v * s; };
    auto right  = [&](double v) { return W - (1024.0 - v) * s; };
    auto centre = [&](double v) { return W * 0.5 + (v - 512.0) * s; };
    if (HudModeNow() == 2) return centre(x);
    if (x <= kHudL) return left(x);
    if (x >= kHudR) return right(x);
    if (x >= kHudC1 && x <= kHudC2) return centre(x);
    if (x < kHudC1) { double a = left(kHudL), b = centre(kHudC1); return a + (x - kHudL) * (b - a) / (kHudC1 - kHudL); }
    double a = centre(kHudC2), b = right(kHudR); return a + (x - kHudC2) * (b - a) / (kHudR - kHudC2);
}

static double HudUnmapX(double px, double W, double s)
{
    if (HudModeNow() == 2) return 512.0 + (px - W * 0.5) / s;
    double pL = kHudL * s, pC1 = W * 0.5 + (kHudC1 - 512.0) * s, pC2 = W * 0.5 + (kHudC2 - 512.0) * s, pR = W - (1024.0 - kHudR) * s;
    if (px <= pL) return px / s;
    if (px >= pR) return 1024.0 - (W - px) / s;
    if (px >= pC1 && px <= pC2) return 512.0 + (px - W * 0.5) / s;
    if (px < pC1) return kHudL + (px - pL) * (kHudC1 - kHudL) / (pC1 - pL);
    return kHudC2 + (px - pC2) * (kHudR - kHudC2) / (pR - pC2);
}

static int RoundI(double v) { return (int)(v < 0 ? v - 0.5 : v + 0.5); }

// Image quads convert their two corners separately: 0x004AB570(cx, cy, w, h, ...) converts at
// 0x004AB65C/0x004AB66E, 0x004AB790(x, y, ?, ?, w, h, ...) at 0x004AB7DC/0x004AB7EE. We place the
// image's centre with the layout mapping and size it uniformly, so a moving image (the free-look
// crosshair) never stretches and stays on its aim point.
static volatile int32_t g_q570cx = 0, g_q790x = 0, g_q790w = 0;
static uintptr_t g_retQ570a = 0, g_retQ570b = 0, g_retQ790a = 0, g_retQ790b = 0;
// Text sizes measured in pixels and converted to HUD units as if they were points (objectives list
// 0x00491420, 0x004BAC80, 0x004BBEA0): converted with plain scaling instead.
static uintptr_t g_sizeRet[16];
static int g_sizeRetCount = 0;
// Sizes passed through the point conversion (AGL radius, landing width, TI box, damage bar width):
// they must be scaled, not placed (placing adds the centred layout's side offset to the size).
static uintptr_t g_fwdSizeRet[12];
static int g_fwdSizeRetCount = 0;

static uintptr_t g_mapArrowRet = 0;   // 0x004B1E0F: map arrow size (2, 10) converted like a HUD point
static void __cdecl HudToScreen(int32_t* ctx, int32_t* x, int32_t* y)
{
    double W, s;
    g_hudTick = GetTickCount();
    // The map arrows are drawn into the cockpit screen's own render target, but the game sizes them with
    // the HUD point conversion, so they grew with the screen height. Keep them at the 1024x768 size.
    if (g_mapArrowRet && (uintptr_t)__builtin_return_address(0) == g_mapArrowRet) return;
    if (HudWide(ctx, W, s))
    {
        uintptr_t ret = (uintptr_t)__builtin_return_address(0);
        for (int i = 0; i < g_fwdSizeRetCount; ++i)
            if (g_fwdSizeRet[i] == ret) { *x = RoundI(*x * s); *y = (ctx[1] * *y + 0x180) / 768; return; }
        double c = 0; bool quad = false;
        if (ret == g_retQ570a || ret == g_retQ570b) { c = g_q570cx; quad = true; }
        else if (ret == g_retQ790a || ret == g_retQ790b) { c = g_q790x + g_q790w * 0.5; quad = true; }
        *x = quad ? RoundI(HudMapX(c, W, s) + (*x - c) * s) : RoundI(HudMapX(*x, W, s));
    }
    else *x = (ctx[0] * *x + 0x180) / 1024;
    *y = (ctx[1] * *y + 0x180) / 768;
}

static void __cdecl ScreenToHud(int32_t* ctx, int32_t* x, int32_t* y)
{
    double W, s;
    if (HudWide(ctx, W, s))
    {
        uintptr_t ret = (uintptr_t)__builtin_return_address(0);
        bool size = false;
        for (int i = 0; i < g_sizeRetCount; ++i) if (g_sizeRet[i] == ret) { size = true; break; }
        *x = size ? RoundI(*x / s) : RoundI(HudUnmapX(*x, W, s));
    }
    else *x = ctx[0] ? (*x << 10) / ctx[0] : 0;
    *y = ctx[1] ? (*y * 768) / ctx[1] : 0;
}

// "Targeting [Cycle]" / "View [Locked]": the box is placed after the label with gaps written in pixels
// (+8, +6, +1, -2) that were meant for 1024x768 and get tiny at high resolutions. Scaled with the HUD.
static void ScaleLabelGaps(int h)
{
    static const struct { uintptr_t va; int at; int base; } k[] = {
        { 0x004AC6B3, 3, 8 }, { 0x004AC6D8, 2, 2 }, { 0x004AC6F8, 3, 1 }, { 0x004AC703, 3, 6 },
        { 0x004AC8B3, 3, 8 }, { 0x004AC907, 2, 2 }, { 0x004AC927, 3, 1 }, { 0x004AC932, 3, 6 } };
    static const uint8_t lead[8][2] = { {0x8D,0x44}, {0x83,0xE9}, {0x8D,0x4C}, {0x8D,0x54}, {0x8D,0x54}, {0x83,0xEA}, {0x8D,0x54}, {0x8D,0x54} };
    double f = (g_hudMode && h > 0) ? h / 768.0 : 1.0;
    for (int i = 0; i < 8; ++i)
    {
        uint8_t* p = (uint8_t*)VaToLive(k[i].va);
        if (!p || p[0] != lead[i][0] || p[1] != lead[i][1]) continue;
        int v = (int)(k[i].base * f + 0.5); if (v < k[i].base) v = k[i].base; if (v > 100) v = 100;
        uint8_t b = (uint8_t)v;
        if (p[k[i].at] != b) WriteMem((uintptr_t)(p + k[i].at), &b, 1);
    }
}

// Radio/message lines at the bottom (0x004B3840): the line spacing is width * 12 / 640, so on a wide
// screen the lines spread out and the newest one slides off the bottom. It reads this 4:3 width instead.
static void FixMessageSpacing()
{
    static bool done = false;
    if (done) return;
    done = true;
    uint8_t* p = (uint8_t*)VaToLive(0x004B3846);
    static const uint8_t want[5] = { 0xA1, 0xA0, 0x82, 0x89, 0x00 };
    if (!p || memcmp(p, want, 5) != 0) { Log("[HUD] message line spacing: code not found"); return; }
    uint32_t a = (uint32_t)(uintptr_t)&g_hud43W;
    WriteMem((uintptr_t)(p + 1), &a, 4);
    Log("[HUD] message lines spaced for the HUD's 4:3 width: ok");
}

static int __cdecl HudFontWidth()
{
    const int32_t* ctx = (const int32_t*)g_hudCtx;
    int w = ctx[0], h = ctx[1];
    ScaleLabelGaps(h);
    g_hud43W = (g_hudMode && h > 0 && w * 3 > h * 4) ? h * 4 / 3 : w;
    g_hud43Off = (w - g_hud43W) / 2;
    FixMessageSpacing();
    if (g_hudMode && h > 0 && w * 3 > h * 4) w = h * 4 / 3;
    // 0x00488210 only has fonts for widths <= 640, exactly 800 and >= 1024; anything else loads
    // no font file and crashes (1280x720 -> 960). Snap to the nearest size it knows.
    if (w > 640 && w < 1024 && w != 800) w = w < 900 ? 800 : 1024;
    return w;
}

static void InstallHud()
{
    std::wstring m = IniStr(L"HUD", L"Layout", L"Edges");
    g_hudMode = (m[0] == L'S' || m[0] == L's') ? 0 : (m[0] == L'C' || m[0] == L'c') ? 2 : 1;

    g_hudCtx = VaToLive(0x008982A0);
    bool a = InstallJmp("HUD: point to screen", 0x004C9330, 6, ParseBytes(L"55 8B EC 8B 4D 08"), (void*)&HudToScreen);
    bool b = InstallJmp("HUD: screen to point", 0x004C9380, 6, ParseBytes(L"55 8B EC 8B 4D 0C"), (void*)&ScreenToHud);
    // image quads: remember the centre arguments at entry
    g_retQ570a = VaToLive(0x004AB661); g_retQ570b = VaToLive(0x004AB673);
    g_retQ790a = VaToLive(0x004AB7E1); g_retQ790b = VaToLive(0x004AB7F3);
    {
        std::vector<uint8_t> q = { 0x50, 0x8B, 0x44, 0x24, 0x08, 0xA3, 0, 0, 0, 0, 0x58,   // push eax / mov eax,[esp+8] / mov [cx],eax / pop eax
                                   0x55, 0x8B, 0xEC, 0x81, 0xEC, 0xA8, 0x00, 0x00, 0x00 };  // original
        uint32_t p = (uint32_t)(uintptr_t)&g_q570cx; memcpy(&q[6], &p, 4);
        InstallBodyCave("HUD: image quad A", 0x004AB570, "55 8B EC 81 EC A8 00 00 00", q);
    }
    {
        std::vector<uint8_t> q = { 0x50, 0x8B, 0x44, 0x24, 0x08, 0xA3, 0, 0, 0, 0,          // push eax / mov eax,[esp+8] (x) / mov [x],eax
                                   0x8B, 0x44, 0x24, 0x18, 0xA3, 0, 0, 0, 0, 0x58,          // mov eax,[esp+0x18] (w) / mov [w],eax / pop eax
                                   0x55, 0x8B, 0xEC, 0x81, 0xEC, 0xA4, 0x00, 0x00, 0x00 };  // original
        uint32_t p = (uint32_t)(uintptr_t)&g_q790x; memcpy(&q[6], &p, 4);
        p = (uint32_t)(uintptr_t)&g_q790w; memcpy(&q[15], &p, 4);
        InstallBodyCave("HUD: image quad B", 0x004AB790, "55 8B EC 81 EC A4 00 00 00", q);
    }
    static const uintptr_t sizeCalls[] = { 0x00491472, 0x0049149D, 0x004914C9, 0x00491505, 0x0049154B, 0x00491591, 0x004915D7,
                                           0x0049161D, 0x00491663, 0x004916A9, 0x004916EF, 0x004BAD3B, 0x004BBEE6,
                                           0x004ABF34 /* HUDCHLINE */ };
    g_sizeRetCount = 0;
    for (uintptr_t c : sizeCalls) g_sizeRet[g_sizeRetCount++] = VaToLive(c + 5);
    static const uintptr_t fwdSizeCalls[] = { 0x004AC971 /* HUDAGLRADIUS */, 0x004AD22F /* HUDLANDWIDTH */,
                                              0x004B3608 /* HUDHLTHXS */,
                                              0x004B2EB0 /* map ring width (map drawn on the screen) */,
                                              0x004AD0B2 /* v48: hover indicator: spacing of its four small dots */,
                                              0x004ACFA1 /* v51: hover indicator: the big circle's radius ([0x88EA54], x = y) */ };
    g_fwdSizeRetCount = 0;
    for (uintptr_t c : fwdSizeCalls)
    {
        const uint8_t* p = (const uint8_t*)VaToLive(c);
        if (p && p[0] == 0xE8 && (uintptr_t)(p + 5 + *(const int32_t*)(p + 1)) == VaToLive(0x004C9330))
            g_fwdSizeRet[g_fwdSizeRetCount++] = VaToLive(c + 5);
    }
    std::vector<uint8_t> f = { 0x51, 0x52, 0xB8, 0, 0, 0, 0, 0xFF, 0xD0, 0x5A, 0x59 };   // push ecx/edx, call HudFontWidth, pop
    uint32_t fn = (uint32_t)(uintptr_t)&HudFontWidth; memcpy(&f[3], &fn, 4);
    bool c = InstallBodyCave("HUD: font size", 0x0048AA66, "A1 A0 82 89 00", f);
    Log("[HUD] layout: %s (%s)", g_hudMode == 2 ? "centered 4:3" : g_hudMode == 1 ? "pinned to the screen edges" : "stretched (game's original)",
        a && b && c ? "ok" : "partly installed");
}

// ---------------------------------------------------------------------------
// Menus at 4:3 (v25). The menu system works on an 800x600 grid: [0x00FEE134] = W/800 and
// [0x00FEE138] = H/600 turn menu coordinates into pixels, [0x00FEE0AC] = 800/W turns the mouse back.
// On a wide screen that stretches menus sideways and, because text is sized by the width but spaced
// by the height, makes lines of text overlap (briefing and objectives overlays). We scale both ways by
// H/600 and centre the 800x600 area:
//   12 position sites:  x * W/800        ->  x * s + offset
//    3 size sites:      W/800            ->  s   (text glyph scale, sprite scale, a line length)
//    4 mouse sites:     x * 800/W        ->  (x - offset) / s
// The values are refreshed whenever the game sets up the menu scale (0x004E7F4B).
// ---------------------------------------------------------------------------
static volatile float g_menuS = 1.0f, g_menuOff = 0.0f, g_menuInvS = 1.0f;
static const float kMenuMin = 0.0f, kMenuMax = 799.5f;
static bool g_menu43 = true;

static void __cdecl UpdateMenuScale()
{
    const float* sx = (const float*)VaToLive(0x00FEE134);
    const float* sy = (const float*)VaToLive(0x00FEE138);
    if (!sx || !sy) return;
    double W = *sx * 800.0, H = *sy * 600.0;
    double s = *sx, off = 0.0;
    if (g_menu43 && W > H * 4.0 / 3.0 * 1.01) { s = H / 600.0; off = (W - 800.0 * s) * 0.5; }
    g_menuS = (float)s; g_menuOff = (float)off; g_menuInvS = s > 0 ? (float)(1.0 / s) : 1.0f;
    static int logged = 0;
    if (logged++ < 6) Log("[Menus] %dx%d: menu scale %.3f, %s", (int)(W + 0.5), (int)(H + 0.5), s,
                          off > 0 ? "centred 4:3" : "full screen (game's own)");
}

static void InstallMenuScale()
{
    g_menu43 = IniInt(L"Display", L"Menus43", 1) != 0;
    g_menu43Want = g_menu43Start = g_menu43;
    if (!g_menu43) { Log("[Menus] left stretched (Menus43=0)"); return; }
    static const uintptr_t posSites[] = { 0x004014D2, 0x004E9900, 0x004E9917, 0x004E9F25, 0x004EC68C, 0x004EC6A5,
                                          0x004EC7F1, 0x004ED74F, 0x004ED78A, 0x004ED840, 0x004ED87B };
    static const uintptr_t mouseSites[] = { 0x004089E8, 0x004E8F2B, 0x004EC37B, 0x004EDD9A };
    // check everything first
    for (uintptr_t a : posSites)   if (!BytesEqual(VaToLive(a), ParseBytes(L"D8 0D 34 E1 FE 00"))) { Log("[Menus] code at 0x%08X doesn't match - menus left alone", (unsigned)a); return; }
    for (uintptr_t a : mouseSites) if (!BytesEqual(VaToLive(a), ParseBytes(L"D8 0D AC E0 FE 00"))) { Log("[Menus] code at 0x%08X doesn't match - menus left alone", (unsigned)a); return; }
    if (!BytesEqual(VaToLive(0x004EC7BE), ParseBytes(L"D8 0D 34 E1 FE 00")) ||
        !BytesEqual(VaToLive(0x004014F9), ParseBytes(L"8B 0D 34 E1 FE 00")) ||
        !BytesEqual(VaToLive(0x004E9F74), ParseBytes(L"D9 05 34 E1 FE 00")) ||
        !BytesEqual(VaToLive(0x004E7F4B), ParseBytes(L"FF 15 D4 B5 A7 00")))
    { Log("[Menus] size sites don't match - menus left alone"); return; }

    const uint32_t aS = (uint32_t)(uintptr_t)&g_menuS, aOff = (uint32_t)(uintptr_t)&g_menuOff, aInv = (uint32_t)(uintptr_t)&g_menuInvS;
    int n = 0;
    for (uintptr_t a : posSites)
    {
        std::vector<uint8_t> b = { 0xD8, 0x0D }; Emit32(b, aS);          // fmul [s]
        b.push_back(0xD8); b.push_back(0x05); Emit32(b, aOff);           // fadd [offset]
        n += InstallBodyCave("Menus: position", a, "D8 0D 34 E1 FE 00", b);
    }
    for (uintptr_t a : mouseSites)
    {
        std::vector<uint8_t> b = { 0xD8, 0x25 }; Emit32(b, aOff);        // fsub [offset]
        b.push_back(0xD8); b.push_back(0x0D); Emit32(b, aInv);           // fmul [1/s]
        // clamp to the 800-wide menu area: the game never expected the mouse outside it
        b.push_back(0xD9); b.push_back(0x05); Emit32(b, (uint32_t)(uintptr_t)&kMenuMin);   // fld [0]
        b.insert(b.end(), { 0xD9, 0xC9, 0xDB, 0xF1, 0xDA, 0xC1, 0xDD, 0xD9 });          // fxch / fcomi st1 / fcmovb / fstp st1
        b.push_back(0xD9); b.push_back(0x05); Emit32(b, (uint32_t)(uintptr_t)&kMenuMax);   // fld [799.5]
        b.insert(b.end(), { 0xD9, 0xC9, 0xDB, 0xF1, 0xDB, 0xC1, 0xDD, 0xD9 });          // fxch / fcomi st1 / fcmovnb / fstp st1
        n += InstallBodyCave("Menus: mouse", a, "D8 0D AC E0 FE 00", b);
    }
    WriteMem(VaToLive(0x004EC7BE) + 2, &aS, 4);                         // a line length
    WriteMem(VaToLive(0x004014F9) + 2, &aS, 4);                         // sprite scale
    WriteMem(VaToLive(0x004E9F74) + 2, &aS, 4);                         // text glyph scale
    std::vector<uint8_t> u = { 0x60, 0xB8, 0, 0, 0, 0, 0xFF, 0xD0, 0x61,  // pushad / call UpdateMenuScale / popad
                               0xFF, 0x15, 0xD4, 0xB5, 0xA7, 0x00 };      // original: call [0x00A7B5D4]
    uint32_t fn = (uint32_t)(uintptr_t)&UpdateMenuScale; memcpy(&u[2], &fn, 4);
    InstallBodyCave("Menus: scale setup", 0x004E7F4B, "FF 15 D4 B5 A7 00", u);
    UpdateMenuScale();
    Log("[Menus] kept at 4:3 in the centre: %d of 15 sites + 3 sizes", n);
}

// ---------------------------------------------------------------------------
// In-game options (v22): Options > Video gets "View Distance" and "Object LOD" rows that cycle
// 1x / 2x / 4x / Unlimited, change the game straight away and are saved to the ini.
//
//  - Text: six text IDs that neither the menu script nor the code use are renamed when the text
//    table loads (the same hook that names the resolutions).
//  - Rows: lines are inserted into the [TEXT], [ELEMENT] and [BUTTON] sections of c4menus.mnu right
//    after the game reads the file (0x004DC4A7 in 0x004DC410), before it parses it.
//  - Callbacks: the game copies callback pointers into buttons from a name table (0x0055D4D0, 0x28
//    bytes per entry, empty name ends it). We pass it a copy with our two entries added.
// ---------------------------------------------------------------------------
struct ExtraText { const char* id; const char* text; };
static const ExtraText kExtraText[] = {
    { "OPT_TerrainGeo",   "View Distance" },
    { "OPT_FlightModel",  "Object LOD" },
    { "OPT_Fantail",      "1x" },
    { "OPT_GroundEffect", "2x" },
    { "OPT_Rudder",       "4x" },
    { "OPT_CHNGDRVR",     "Unlimited" },
    // v34: more rows (text IDs that neither the menus nor the game use)
    { "OPT_AVOptions",    "Anisotropic Filter" },
    { "OPT_Additional",   "Trilinear Filter" },
    { "OPT_Axis",         "Texture Sharpness" },
    { "OPT_ClrDpth",      "HUD Layout" },
    { "OPT_Colordepth",   "Menu FPS Limit" },
    { "OPT_Driver",       "In-game FPS Limit" },
    { "OPT_FXVol",        "Clamp Mouse to Window" },
    { "OPT_Gameplay",     "Off" },
    { "OPT_HatSwitch",    "On" },
    { "C4WS_8X",          "8x" },               // v61: was OPT_JOYSTICK, which the game uses for "Joystick"
    { "C4WS_16X",         "16x*" },             // v63i: * = the highest (Options > Video)
    { "C4WS_MX_UNL",      "Unlimited*" }, { "C4WS_MX_ON", "On*" }, { "C4WS_DEF64", "Default (64)" }, { "C4WS_MX_HI", "High*" }, { "C4WS_L_MAX", "* = maximum" },
    { "OPT_MVola",        "Soft" },
    { "OPT_Music",        "Default" },
    { "OPT_NH",           "Sharp" },
    { "OPT_OnOff",        "Sharper" },
    { "OPT_Targ_Device",  "Stretched" },
    { "OPT_Throttle",     "Edges" },
    { "OPT_YesNo",        "Centered" },
    { "PSET_INTRO",       "30" },
    { "PSET_Key",         "60" },
    { "PSET_Macros",      "120" },
    { "PLAYER_ATTEMPTS",  "144" },
    { "PLAYER_FAILURES",  "165" },
    { "PLAYER_GAMES_LOST","240" },
    { "PLAYER_GAMES_WON", "Aspect Ratio" },
    { "PLAYER_SHOTS",     "Auto" },
    { "PLAYER_SPK",       "4:3" },
    { "PLAYER_RANK",      "16:9" },
    { "CHOICENO",         "21:9" },
    { "CHOICEYES",        "Haze Distance" },
    { "C4WS_3X",          "3x" },                 // v61 (answered by our lookup, not in the game's table)
    // v61: Options > Mod, Options > Audio, Options > Controls > Joystick
    { "C4WS_TAB_MOD",     "Mod" },              { "C4WS_TAB_SET",     "Settings" },              { "C4WS_TAB_STICK",   "Joystick" },
    { "C4WS_L_HDART",     "HD HUD" },           { "C4WS_L_HDFONT",    "HD Main Menu Fonts" },
    { "C4WS_L_MFD",       "HD MFD" },           { "C4WS_L_GAUGE",     "Live MFD Gauges" },
    { "C4WS_L_REFL",      "HD Water Reflections" },{ "C4WS_L_M43",    "4:3 Centred Menus" },
    { "C4WS_L_PDOLL",     "Paperdoll" },        { "C4WS_L_FOV",       "Cockpit FOV" },
    { "C4WS_L_FOV3",      "Third Person FOV" },
    { "C4WS_L_MREL",      "Map Height Colours" }, { "C4WS_L_AIM", "Cockpit Cursor Limit" }, { "C4WS_L_CTR", "Centred HUD Text" }, { "C4WS_L_STG", "AI Stinger Tracking" }, { "C4WS_L_HOP", "HUD Opacity" }, { "C4WS_L_ROP", "Reticle Opacity" },
    { "C4WS_STG0", "Default (120)" }, { "C4WS_STG1", "Reduced (60)" }, { "C4WS_STG2", "Fair (25)" }, { "C4WS_STG3", "Original (10)" }, { "C4WS_UPD", "MOD UPDATES" }, { "C4WS_AIM0", "Default" }, { "C4WS_AIM1", "Full screen" }, { "C4WS_L_CAMH",      "Third Person Height" },
   { "C4WS_H0", "-3 m" }, { "C4WS_H1", "-2.5 m" }, { "C4WS_H2", "-2 m" }, { "C4WS_H3", "-1.5 m" }, { "C4WS_H4", "-1 m" }, { "C4WS_H5", "-0.5 m" }, { "C4WS_H6", "Default" }, { "C4WS_H7", "+0.5 m" }, { "C4WS_H8", "+1 m" }, { "C4WS_H9", "+1.5 m" }, { "C4WS_H10", "+2 m" }, { "C4WS_H11", "+2.5 m" }, { "C4WS_H12", "+3 m" }, { "C4WS_H13", "+3.5 m" }, { "C4WS_H14", "+4 m" }, { "C4WS_H15", "+4.5 m" }, { "C4WS_H16", "+5 m" },
    { "C4WS_L_ICON",      "Map Icon Size" },    { "C4WS_L_SENS",      "Mouse Sensitivity" },
    { "C4WS_L_GRASS",     "Grass Distance" },   { "C4WS_L_FLIR",      "FLIR Model Fix" },   { "C4WS_L_CRED",      "Mod by PR3DAT0R" },
    { "C4WS_N1", "1" }, { "C4WS_N2", "2" }, { "C4WS_15X", "1.5x" }, { "C4WS_05X", "0.5x" }, { "C4WS_075X", "0.75x" }, { "C4WS_125X", "1.25x" },
    { "C4WS_F0", "70%" }, { "C4WS_F1", "80%" }, { "C4WS_F2", "90%" }, { "C4WS_F3", "100%" }, { "C4WS_F4", "110%" },
    { "C4WS_F5", "120%" }, { "C4WS_F6", "130%" }, { "C4WS_F7", "140%" }, { "C4WS_F8", "150%" },
    { "C4WS_S0", "25%" }, { "C4WS_S1", "50%" }, { "C4WS_S2", "75%" }, { "C4WS_S3", "100%" }, { "C4WS_S4", "125%" },
    { "C4WS_S5", "150%" }, { "C4WS_S6", "200%" }, { "C4WS_S7", "250%" }, { "C4WS_S8", "300%" },
    { "C4WS_L_TERR",      "Terrain Detail" },   { "C4WS_L_SHAD",      "Shadows" },
    { "C4WS_L_NOTE",      "HD HUD, HD MFD, paperdoll and HD water reflections take effect from the next mission; HD main menu fonts when you next open a menu. 4:3 centred menus: after restarting the game. FOV keys (cockpit or third person, whichever view you are in): pause menu > Options > Controls > Bindings, Numpad + and - by default." },
    { "C4WS_L_MASTER",    "Master Volume" },    { "C4WS_L_MENUSND",   "Menu Sounds Volume" },
    { "C4WS_L_DEV",       "Joystick" },     { "C4WS_L_THRA",      "Throttle Axis" },
    { "C4WS_L_RUDA",      "Rudder Axis" },  { "C4WS_L_PITA", "Pitch Axis" }, { "C4WS_MV", "MODEL VIEWER" }, { "C4WS_L_ROLA", "Roll Axis" },      { "C4WS_L_INVT",      "Invert Throttle" },
    { "C4WS_L_INVR",      "Invert Rudder" },    { "C4WS_L_INVP",      "Invert Pitch" },
    { "C4WS_L_INVL",      "Invert Roll" },      { "C4WS_L_USET",      "Use Throttle" },
    { "C4WS_L_USER",      "Use Rudder" },       { "C4WS_L_HOLD",      "Throttle Hold" },
    { "C4WS_CRS0", "Reset to Default" }, { "C4WS_CRS1", "Click again to reset" }, { "C4WS_CRS2", "Done" },
    { "C4WS_L_STKNOTE",   "Keys and stick buttons: Options > Remap. Throttle Hold: up and down raise and lower the throttle, which then stays (for gamepads)." },
    // v63o: Single Player > Unlock All Missions
    { "C4WS_UNL_0", "Unlock All Missions" }, { "C4WS_UNL_1", "All Missions Unlocked" }, { "C4WS_UNL_2", "Unlock failed (see log)" },
    { "C4WS_UNL_H", "Unlock all missions?" }, { "C4WS_UNL_T", "This will unlock every mission for the current pilot." },
    { "C4WS_UNL_A", "You'll find them under Mission Archives." }, { "C4WS_UNL_U", "This cannot be undone!" }, { "C4WS_UNL_Y", "Yes" }, { "C4WS_UNL_N", "No" },
    { "C4WS_V_LOW",       "Low" },  { "C4WS_V_NORMAL", "Normal" }, { "C4WS_V_HIGH", "High" },
    { "C4WS_V_ULTRA",     "Ultra" },{ "C4WS_V_EXTREME", "Extreme*" }, { "C4WS_V_EXTRA", "Extra*" },
    { "C4WS_P0", "0%" }, { "C4WS_P1", "10%" }, { "C4WS_P2", "20%" }, { "C4WS_P3", "30%" }, { "C4WS_P4", "40%" }, { "C4WS_P5", "50%" },
    { "C4WS_P6", "60%" }, { "C4WS_P7", "70%" }, { "C4WS_P8", "80%" }, { "C4WS_P9", "90%" }, { "C4WS_P10", "100%" },
    { "C4WS_AX0", "Default" }, { "C4WS_AX1", "X" }, { "C4WS_AX2", "Y" }, { "C4WS_AX3", "Z" }, { "C4WS_AX4", "Rx" },
    { "C4WS_AX5", "Ry" }, { "C4WS_AX6", "Rz" }, { "C4WS_AX7", "Slider 1" }, { "C4WS_AX8", "Slider 2" },
};
static const int kExtraCount = (int)(sizeof kExtraText / sizeof kExtraText[0]);
static const ET* OwnMenuTexts(int& n)   // v61: the IDs that aren't in the game's table (added by AddOwnMenuTexts)
{
    static std::vector<ET> v;
    if (v.empty()) for (const ExtraText& e : kExtraText) if (strncmp(e.id, "C4WS_", 5) == 0) v.push_back({ e.id, e.text });
    n = (int)v.size(); return v.data();
}
static TextRecord g_extraRec[sizeof kExtraText / sizeof kExtraText[0]];
static const char* JoyNameForMenu(int k);   // v61: Options > Controls > Joystick
static TextRecord g_devRec[8];
static void* ExtraRecordFor(const char* id)
{
    if (strncmp(id, "C4WS_DEV", 8) == 0 && id[8] >= '0' && id[8] <= '7' && !id[9])
    { int k = id[8] - '0'; g_devRec[k].text = JoyNameForMenu(k); return &g_devRec[k]; }
    for (int k = 0; k < kExtraCount; ++k)
        if (strcmp(id, kExtraText[k].id) == 0) { g_extraRec[k].text = kExtraText[k].text; return &g_extraRec[k]; }
    return nullptr;
}

static const char* ExtraTextFor(const char* id)
{
    if (strncmp(id, "C4WS_DEV", 8) == 0 && id[8] >= '0' && id[8] <= '7' && !id[9]) return JoyNameForMenu(id[8] - '0');
    for (const ExtraText& e : kExtraText) if (strcmp(id, e.id) == 0) return e.text;
    return nullptr;
}

static const char kMenuText[] =
    "TEXT=tC4uTtl\t,wC4UNL_BG,C4WS_UNL_0\t,Serpn36T,LEFT\t,23,10,0,0,1.0,1.0\r\n"         // v63o
    "TEXT=tC4uHdr\t,wC4UNL,C4WS_UNL_H\t,Serpen36,CENTER\t,400,190,0,0,1.0,1.0\r\n"
    "TEXT=tC4uTxt\t,wC4UNL,C4WS_UNL_T\t,ARIAL22w,CENTER\t,400,255,0,0,1.0,1.0\r\n"
    "TEXT=tC4uArc\t,wC4UNL,C4WS_UNL_A\t,ARIAL22w,CENTER\t,400,283,0,0,1.0,1.0\r\n"
    "TEXT=tC4uUnd\t,wC4UNL,C4WS_UNL_U\t,ARIAL22w,CENTER\t,400,311,0,0,1.0,1.0\r\n"
    "TEXT=tC4wsView\t,OPT_VIDEO,OPT_TerrainGeo\t,ARIAL22w,RIGHT\t,180,249,0,0,1.0,1.0\r\n"
    "TEXT=tC4wsHaz\t,OPT_VIDEO,CHOICEYES\t,ARIAL22w,RIGHT\t,180,285,0,0,1.0,1.0\r\n"
    "TEXT=tC4wsShp\t,OPT_VIDEO,OPT_Axis\t,ARIAL22w,RIGHT\t,180,321,0,0,1.0,1.0\r\n"
    "TEXT=tC4wsFpm\t,OPT_VIDEO,OPT_Colordepth\t,ARIAL22w,RIGHT\t,180,357,0,0,1.0,1.0\r\n"
    "TEXT=tC4wsMou\t,OPT_C4MOD,OPT_FXVol\t,ARIAL22w,RIGHT\t,560,241,0,0,1.0,1.0\r\n"      // v63m: from Video to Mod
    "TEXT=tC4mCtr\t,OPT_C4MOD,C4WS_L_CTR\t,ARIAL22w,RIGHT\t,180,277,0,0,1.0,1.0\r\n"
    "TEXT=tC4mStg\t,OPT_C4MOD,C4WS_L_STG\t,ARIAL22w,RIGHT\t,560,277,0,0,1.0,1.0\r\n"
    "TEXT=tC4mHop\t,OPT_C4MOD,C4WS_L_HOP\t,ARIAL22w,RIGHT\t,180,313,0,0,1.0,1.0\r\n"
    "TEXT=tC4mRop\t,OPT_C4MOD,C4WS_L_ROP\t,ARIAL22w,RIGHT\t,560,313,0,0,1.0,1.0\r\n"
    "TEXT=tC4mAim\t,OPT_C4MOD,C4WS_L_AIM\t,ARIAL22w,RIGHT\t,560,205,0,0,1.0,1.0\r\n"
    "TEXT=tC4wsAni\t,OPT_VIDEO,OPT_AVOptions\t,ARIAL22w,RIGHT\t,560,105,0,0,1.0,1.0\r\n"
    "TEXT=tC4wsTri\t,OPT_VIDEO,OPT_Additional\t,ARIAL22w,RIGHT\t,560,141,0,0,1.0,1.0\r\n"
    "TEXT=tC4wsLod\t,OPT_VIDEO,OPT_FlightModel\t,ARIAL22w,RIGHT\t,560,285,0,0,1.0,1.0\r\n"
    "TEXT=tC4wsHud\t,OPT_VIDEO,OPT_ClrDpth\t,ARIAL22w,RIGHT\t,560,321,0,0,1.0,1.0\r\n"
    "TEXT=tC4wsFpg\t,OPT_VIDEO,OPT_Driver\t,ARIAL22w,RIGHT\t,560,357,0,0,1.0,1.0\r\n"
    "TEXT=tC4wsAsp\t,OPT_VIDEO,PLAYER_GAMES_WON\t,ARIAL22w,RIGHT\t,180,25,0,0,1.0,1.0\r\n"
    "TEXT=tC4wsMax\t,OPT_VIDEO,C4WS_L_MAX\t,ARIAL22w,RIGHT\t,714,393,0,0,1.0,1.0\r\n"      // v63i
    // v61: Options > Mod
    "TEXT=tC4mHda\t,OPT_C4MOD,C4WS_L_HDART\t,ARIAL22w,RIGHT\t,180,25,0,0,1.0,1.0\r\n"
    "TEXT=tC4mMfr\t,OPT_C4MOD,C4WS_L_MFD\t,ARIAL22w,RIGHT\t,180,61,0,0,1.0,1.0\r\n"
    "TEXT=tC4mHdf\t,OPT_C4MOD,C4WS_L_HDFONT\t,ARIAL22w,RIGHT\t,180,97,0,0,1.0,1.0\r\n"
    "TEXT=tC4mRfl\t,OPT_C4MOD,C4WS_L_REFL\t,ARIAL22w,RIGHT\t,180,133,0,0,1.0,1.0\r\n"
    "TEXT=tC4mM43\t,OPT_C4MOD,C4WS_L_M43\t,ARIAL22w,RIGHT\t,180,169,0,0,1.0,1.0\r\n"
    "TEXT=tC4mPdl\t,OPT_C4MOD,C4WS_L_PDOLL\t,ARIAL22w,RIGHT\t,180,205,0,0,1.0,1.0\r\n"
    "TEXT=tC4mFlr\t,OPT_C4MOD,C4WS_L_FLIR\t,ARIAL22w,RIGHT\t,180,241,0,0,1.0,1.0\r\n"
    "TEXT=tC4mFov\t,OPT_C4MOD,C4WS_L_FOV\t,ARIAL22w,RIGHT\t,560,25,0,0,1.0,1.0\r\n"
    "TEXT=tC4mFo3\t,OPT_C4MOD,C4WS_L_FOV3\t,ARIAL22w,RIGHT\t,560,61,0,0,1.0,1.0\r\n"
    "TEXT=tC4mCmh\t,OPT_C4MOD,C4WS_L_CAMH\t,ARIAL22w,RIGHT\t,560,97,0,0,1.0,1.0\r\n"
    "TEXT=tC4mMrl\t,OPT_C4MOD,C4WS_L_MREL\t,ARIAL22w,RIGHT\t,560,169,0,0,1.0,1.0\r\n"
    "TEXT=tC4mIco\t,OPT_C4MOD,C4WS_L_ICON\t,ARIAL22w,RIGHT\t,560,133,0,0,1.0,1.0\r\n"
    "TEXT=tC4sSen\t,wOPT_C4STICK,C4WS_L_SENS\t,ARIAL22w,RIGHT\t,560,219,0,0,1.0,1.0\r\n"
    "TEXT=tC4Cred\t,OPT_CREDITS,C4WS_L_CRED\t,ARIAL22w,LEFT\t,40,250,0,0,1.0,1.0\r\n"
    "TEXT=tC4mNote\t,OPT_C4MOD,C4WS_L_NOTE\t,ARIAL22w,MULTI_LEFT\t,40,321,640,100,1.0,1.0\r\n"
    // v61: Options > Audio
    "TEXT=tC4aMas\t,OPT_AUDIO,C4WS_L_MASTER\t,ARIAL22w,LEFT\t,130,370,0,0,1.0,1.0\r\n"
    "TEXT=tC4aMsv\t,OPT_AUDIO,C4WS_L_MENUSND\t,ARIAL22w,LEFT\t,130,410,0,0,1.0,1.0\r\n"
    // v61: Options > Controls > Joystick
    "TEXT=tC4sDev\t,wOPT_C4STICK,C4WS_L_DEV\t,ARIAL22w,RIGHT\t,180,25,0,0,1.0,1.0\r\n"
    "TEXT=tC4sThA\t,wOPT_C4STICK,C4WS_L_THRA\t,ARIAL22w,RIGHT\t,180,75,0,0,1.0,1.0\r\n"
    "TEXT=tC4sRuA\t,wOPT_C4STICK,C4WS_L_RUDA\t,ARIAL22w,RIGHT\t,180,111,0,0,1.0,1.0\r\n"
    "TEXT=tC4sUsT\t,wOPT_C4STICK,C4WS_L_USET\t,ARIAL22w,RIGHT\t,180,147,0,0,1.0,1.0\r\n"
    "TEXT=tC4sUsR\t,wOPT_C4STICK,C4WS_L_USER\t,ARIAL22w,RIGHT\t,180,183,0,0,1.0,1.0\r\n"
    "TEXT=tC4sHld\t,wOPT_C4STICK,C4WS_L_HOLD\t,ARIAL22w,RIGHT\t,180,219,0,0,1.0,1.0\r\n"
    "TEXT=tC4sInT\t,wOPT_C4STICK,C4WS_L_INVT\t,ARIAL22w,RIGHT\t,560,75,0,0,1.0,1.0\r\n"
    "TEXT=tC4sInR\t,wOPT_C4STICK,C4WS_L_INVR\t,ARIAL22w,RIGHT\t,560,111,0,0,1.0,1.0\r\n"
    "TEXT=tC4sInP\t,wOPT_C4STICK,C4WS_L_INVP\t,ARIAL22w,RIGHT\t,560,147,0,0,1.0,1.0\r\n"
    "TEXT=tC4sInL\t,wOPT_C4STICK,C4WS_L_INVL\t,ARIAL22w,RIGHT\t,560,183,0,0,1.0,1.0\r\n"
    "TEXT=tC4sPiA\t,wOPT_C4STICK,C4WS_L_PITA\t,ARIAL22w,RIGHT\t,180,255,0,0,1.0,1.0\r\n"
    "TEXT=tC4sRoA\t,wOPT_C4STICK,C4WS_L_ROLA\t,ARIAL22w,RIGHT\t,560,255,0,0,1.0,1.0\r\n"
    "TEXT=tC4sNote\t,wOPT_C4STICK,C4WS_L_STKNOTE\t,ARIAL22w,MULTI_LEFT\t,40,290,640,100,1.0,1.0\r\n";
static const char kMenuElement[] =
    "ELEMENT=C4WS_CRS\t,TEXT,0,C4WS_CRS0\r\n" "ELEMENT=C4WS_CRS\t,TEXT,1,C4WS_CRS1\r\n" "ELEMENT=C4WS_CRS\t,TEXT,2,C4WS_CRS2\r\n"
    "ELEMENT=C4WS_UNL\t,TEXT,0,C4WS_UNL_0\r\n" "ELEMENT=C4WS_UNL\t,TEXT,1,C4WS_UNL_1\r\n" "ELEMENT=C4WS_UNL\t,TEXT,2,C4WS_UNL_2\r\n"
    "ELEMENT=OPT_C4WSX\t,TEXT,0,OPT_Fantail\r\n"
    "ELEMENT=OPT_C4WSX\t,TEXT,1,OPT_GroundEffect\r\n"
    "ELEMENT=OPT_C4WSX\t,TEXT,2,C4WS_3X\r\n"
    "ELEMENT=OPT_C4WSX\t,TEXT,3,OPT_Rudder\r\n"
    "ELEMENT=OPT_C4WSX\t,TEXT,4,C4WS_MX_UNL\r\n"
    // v63i: the game's Low / Normal / High rows of the Video page, with the highest marked
    "ELEMENT=C4WS_TRIL\t,TEXT,0,OPT_Gameplay\r\n"  "ELEMENT=C4WS_TRIL\t,TEXT,1,C4WS_MX_ON\r\n"
    "ELEMENT=C4WS_LMH\t,TEXT,0,C4WS_V_LOW\r\n" "ELEMENT=C4WS_LMH\t,TEXT,1,C4WS_V_NORMAL\r\n" "ELEMENT=C4WS_LMH\t,TEXT,2,C4WS_MX_HI\r\n"
    "ELEMENT=C4WS_HML\t,TEXT,0,C4WS_MX_HI\r\n" "ELEMENT=C4WS_HML\t,TEXT,1,C4WS_V_NORMAL\r\n" "ELEMENT=C4WS_HML\t,TEXT,2,C4WS_V_LOW\r\n"
    "ELEMENT=C4WS_WLMH\t,TEXT,1,C4WS_V_LOW\r\n" "ELEMENT=C4WS_WLMH\t,TEXT,2,C4WS_V_NORMAL\r\n" "ELEMENT=C4WS_WLMH\t,TEXT,3,C4WS_MX_HI\r\n"
    "ELEMENT=C4WS_ANI\t,TEXT,0,OPT_Gameplay\r\n"  "ELEMENT=C4WS_ANI\t,TEXT,1,OPT_GroundEffect\r\n"
    "ELEMENT=C4WS_ANI\t,TEXT,2,OPT_Rudder\r\n"    "ELEMENT=C4WS_ANI\t,TEXT,3,C4WS_8X\r\n"
    "ELEMENT=C4WS_ANI\t,TEXT,4,C4WS_16X\r\n"
    // v61
    "ELEMENT=C4WS_TERR\t,TEXT,0,C4WS_V_LOW\r\n" "ELEMENT=C4WS_TERR\t,TEXT,1,C4WS_V_NORMAL\r\n" "ELEMENT=C4WS_TERR\t,TEXT,2,C4WS_V_HIGH\r\n"
    "ELEMENT=C4WS_TERR\t,TEXT,3,C4WS_V_ULTRA\r\n" "ELEMENT=C4WS_TERR\t,TEXT,4,C4WS_V_EXTREME\r\n"
    "ELEMENT=C4WS_SHAD\t,TEXT,0,OPT_Gameplay\r\n" "ELEMENT=C4WS_SHAD\t,TEXT,1,C4WS_V_NORMAL\r\n" "ELEMENT=C4WS_SHAD\t,TEXT,2,C4WS_V_HIGH\r\n"
    "ELEMENT=C4WS_SHAD\t,TEXT,3,C4WS_V_EXTRA\r\n"
    "ELEMENT=C4WS_PCT\t,TEXT,0,C4WS_P0\r\n" "ELEMENT=C4WS_PCT\t,TEXT,1,C4WS_P1\r\n" "ELEMENT=C4WS_PCT\t,TEXT,2,C4WS_P2\r\n"
    "ELEMENT=C4WS_PCT\t,TEXT,3,C4WS_P3\r\n" "ELEMENT=C4WS_PCT\t,TEXT,4,C4WS_P4\r\n" "ELEMENT=C4WS_PCT\t,TEXT,5,C4WS_P5\r\n"
    "ELEMENT=C4WS_PCT\t,TEXT,6,C4WS_P6\r\n" "ELEMENT=C4WS_PCT\t,TEXT,7,C4WS_P7\r\n" "ELEMENT=C4WS_PCT\t,TEXT,8,C4WS_P8\r\n"
    "ELEMENT=C4WS_PCT\t,TEXT,9,C4WS_P9\r\n" "ELEMENT=C4WS_PCT\t,TEXT,10,C4WS_P10\r\n"
    "ELEMENT=C4WS_AXIS\t,TEXT,0,C4WS_AX0\r\n" "ELEMENT=C4WS_AXIS\t,TEXT,1,C4WS_AX1\r\n" "ELEMENT=C4WS_AXIS\t,TEXT,2,C4WS_AX2\r\n"
    "ELEMENT=C4WS_AXIS\t,TEXT,3,C4WS_AX3\r\n" "ELEMENT=C4WS_AXIS\t,TEXT,4,C4WS_AX4\r\n" "ELEMENT=C4WS_AXIS\t,TEXT,5,C4WS_AX5\r\n"
    "ELEMENT=C4WS_AXIS\t,TEXT,6,C4WS_AX6\r\n" "ELEMENT=C4WS_AXIS\t,TEXT,7,C4WS_AX7\r\n" "ELEMENT=C4WS_AXIS\t,TEXT,8,C4WS_AX8\r\n"
    "ELEMENT=C4WS_DEV\t,TEXT,0,C4WS_DEV0\r\n" "ELEMENT=C4WS_DEV\t,TEXT,1,C4WS_DEV1\r\n" "ELEMENT=C4WS_DEV\t,TEXT,2,C4WS_DEV2\r\n"
    "ELEMENT=C4WS_DEV\t,TEXT,3,C4WS_DEV3\r\n" "ELEMENT=C4WS_DEV\t,TEXT,4,C4WS_DEV4\r\n" "ELEMENT=C4WS_DEV\t,TEXT,5,C4WS_DEV5\r\n"
    "ELEMENT=C4WS_DEV\t,TEXT,6,C4WS_DEV6\r\n" "ELEMENT=C4WS_DEV\t,TEXT,7,C4WS_DEV7\r\n"
    "ELEMENT=C4WS_ONOFF\t,TEXT,0,OPT_Gameplay\r\n" "ELEMENT=C4WS_ONOFF\t,TEXT,1,OPT_HatSwitch\r\n"
    "ELEMENT=C4WS_SHARP\t,TEXT,0,OPT_MVola\r\n"   "ELEMENT=C4WS_SHARP\t,TEXT,1,OPT_Music\r\n"
    "ELEMENT=C4WS_SHARP\t,TEXT,2,OPT_NH\r\n"      "ELEMENT=C4WS_SHARP\t,TEXT,3,OPT_OnOff\r\n"
    "ELEMENT=C4WS_HUD\t,TEXT,0,OPT_Targ_Device\r\n" "ELEMENT=C4WS_HUD\t,TEXT,1,OPT_Throttle\r\n"
    "ELEMENT=C4WS_HUD\t,TEXT,2,OPT_YesNo\r\n"
    "ELEMENT=C4WS_FPSM\t,TEXT,0,C4WS_DEF64\r\n"  "ELEMENT=C4WS_FPSM\t,TEXT,1,PSET_INTRO\r\n"
    "ELEMENT=C4WS_FPSM\t,TEXT,2,PSET_Key\r\n"     "ELEMENT=C4WS_FPSM\t,TEXT,3,PSET_Macros\r\n"
    "ELEMENT=C4WS_FPSM\t,TEXT,4,PLAYER_ATTEMPTS\r\n" "ELEMENT=C4WS_FPSM\t,TEXT,5,PLAYER_GAMES_LOST\r\n"
    "ELEMENT=C4WS_FPSM\t,TEXT,6,OPT_CHNGDRVR\r\n"
    "ELEMENT=C4WS_FPSG\t,TEXT,0,OPT_CHNGDRVR\r\n" "ELEMENT=C4WS_FPSG\t,TEXT,1,PSET_INTRO\r\n"
    "ELEMENT=C4WS_FPSG\t,TEXT,2,PSET_Key\r\n"     "ELEMENT=C4WS_FPSG\t,TEXT,3,PSET_Macros\r\n"
    "ELEMENT=C4WS_FPSG\t,TEXT,4,PLAYER_ATTEMPTS\r\n" "ELEMENT=C4WS_FPSG\t,TEXT,5,PLAYER_FAILURES\r\n"
    "ELEMENT=C4WS_FPSG\t,TEXT,6,PLAYER_GAMES_LOST\r\n"
    "ELEMENT=C4WS_ASPECT\t,TEXT,0,PLAYER_SHOTS\r\n" "ELEMENT=C4WS_ASPECT\t,TEXT,1,PLAYER_SPK\r\n"
    "ELEMENT=C4WS_ASPECT\t,TEXT,2,PLAYER_RANK\r\n" "ELEMENT=C4WS_ASPECT\t,TEXT,3,CHOICENO\r\n"
    "ELEMENT=C4WS_HAZE\t,TEXT,0,PLAYER_SHOTS\r\n" "ELEMENT=C4WS_HAZE\t,TEXT,1,OPT_Fantail\r\n"
    "ELEMENT=C4WS_HAZE\t,TEXT,2,OPT_GroundEffect\r\n" "ELEMENT=C4WS_HAZE\t,TEXT,3,C4WS_3X\r\n"
    "ELEMENT=C4WS_HAZE\t,TEXT,4,OPT_Rudder\r\n"
    // v63
    "ELEMENT=C4WS_PDL\t,TEXT,0,C4WS_N1\r\n" "ELEMENT=C4WS_PDL\t,TEXT,1,C4WS_N2\r\n"
    "ELEMENT=C4WS_ICO\t,TEXT,0,OPT_Fantail\r\n" "ELEMENT=C4WS_ICO\t,TEXT,1,C4WS_15X\r\n"
    "ELEMENT=C4WS_ICO\t,TEXT,2,OPT_GroundEffect\r\n" "ELEMENT=C4WS_ICO\t,TEXT,3,C4WS_3X\r\n"
    "ELEMENT=C4WS_ICN\t,TEXT,0,C4WS_05X\r\n" "ELEMENT=C4WS_ICN\t,TEXT,1,C4WS_075X\r\n"
    "ELEMENT=C4WS_ICN\t,TEXT,2,OPT_Fantail\r\n" "ELEMENT=C4WS_ICN\t,TEXT,3,C4WS_125X\r\n"
    "ELEMENT=C4WS_FOV\t,TEXT,0,C4WS_F0\r\n" "ELEMENT=C4WS_FOV\t,TEXT,1,C4WS_F1\r\n" "ELEMENT=C4WS_FOV\t,TEXT,2,C4WS_F2\r\n"
    "ELEMENT=C4WS_FOV\t,TEXT,3,C4WS_F3\r\n" "ELEMENT=C4WS_FOV\t,TEXT,4,C4WS_F4\r\n" "ELEMENT=C4WS_FOV\t,TEXT,5,C4WS_F5\r\n"
    "ELEMENT=C4WS_FOV\t,TEXT,6,C4WS_F6\r\n" "ELEMENT=C4WS_FOV\t,TEXT,7,C4WS_F7\r\n" "ELEMENT=C4WS_FOV\t,TEXT,8,C4WS_F8\r\n"
    "ELEMENT=C4WS_STG\t,TEXT,0,C4WS_STG0\r\n" "ELEMENT=C4WS_STG\t,TEXT,1,C4WS_STG1\r\n" "ELEMENT=C4WS_STG\t,TEXT,2,C4WS_STG2\r\n" "ELEMENT=C4WS_STG\t,TEXT,3,C4WS_STG3\r\n"
    "ELEMENT=C4WS_AIM\t,TEXT,0,C4WS_AIM0\r\n" "ELEMENT=C4WS_AIM\t,TEXT,1,C4WS_AIM1\r\n"
    "ELEMENT=C4WS_CMH\t,TEXT,0,C4WS_H0\r\n"
    "ELEMENT=C4WS_CMH\t,TEXT,1,C4WS_H1\r\n"
    "ELEMENT=C4WS_CMH\t,TEXT,2,C4WS_H2\r\n"
    "ELEMENT=C4WS_CMH\t,TEXT,3,C4WS_H3\r\n"
    "ELEMENT=C4WS_CMH\t,TEXT,4,C4WS_H4\r\n"
    "ELEMENT=C4WS_CMH\t,TEXT,5,C4WS_H5\r\n"
    "ELEMENT=C4WS_CMH\t,TEXT,6,C4WS_H6\r\n"
    "ELEMENT=C4WS_CMH\t,TEXT,7,C4WS_H7\r\n"
    "ELEMENT=C4WS_CMH\t,TEXT,8,C4WS_H8\r\n"
    "ELEMENT=C4WS_CMH\t,TEXT,9,C4WS_H9\r\n"
    "ELEMENT=C4WS_CMH\t,TEXT,10,C4WS_H10\r\n"
    "ELEMENT=C4WS_CMH\t,TEXT,11,C4WS_H11\r\n"
    "ELEMENT=C4WS_CMH\t,TEXT,12,C4WS_H12\r\n"
    "ELEMENT=C4WS_CMH\t,TEXT,13,C4WS_H13\r\n"
    "ELEMENT=C4WS_CMH\t,TEXT,14,C4WS_H14\r\n"
    "ELEMENT=C4WS_CMH\t,TEXT,15,C4WS_H15\r\n"
    "ELEMENT=C4WS_CMH\t,TEXT,16,C4WS_H16\r\n"
    "ELEMENT=C4WS_SEN\t,TEXT,0,C4WS_S0\r\n" "ELEMENT=C4WS_SEN\t,TEXT,1,C4WS_S1\r\n" "ELEMENT=C4WS_SEN\t,TEXT,2,C4WS_S2\r\n"
    "ELEMENT=C4WS_SEN\t,TEXT,3,C4WS_S3\r\n" "ELEMENT=C4WS_SEN\t,TEXT,4,C4WS_S4\r\n" "ELEMENT=C4WS_SEN\t,TEXT,5,C4WS_S5\r\n"
    "ELEMENT=C4WS_SEN\t,TEXT,6,C4WS_S6\r\n" "ELEMENT=C4WS_SEN\t,TEXT,7,C4WS_S7\r\n" "ELEMENT=C4WS_SEN\t,TEXT,8,C4WS_S8\r\n";
#define MENU_ROW(tag, elem, cb, xb, xr, xl, y) \
    "BUTTON=bC4WS_" tag "\t,OPT_VIDEO,BTN_MED\t," elem ",ARIAL22w\t," cb "\t,NULL,NULL,CENTER,0," xb "," y ",1.0,1.0,CLICK_VALUE,NULL,NULL,1\r\n" \
    "BUTTON=bC4WS_" tag "r\t,OPT_VIDEO,RT_ARROW\t,NULL\t,NULL\t," cb "\t,NULL,NULL,CENTER,0," xr "," y ",1.0,1.0,CLICK_VALUE,NULL,NULL,1\r\n" \
    "BUTTON=bC4WS_" tag "l\t,OPT_VIDEO,LT_ARROW\t,NULL\t,NULL\t," cb "\t,NULL,NULL,CENTER,0," xl "," y ",1.0,1.0,CLICK_VALUE,NULL,NULL,-1\r\n"
#define MENU_ROWW(tag, wnd, elem, cb, xb, xr, xl, y) \
    "BUTTON=bC4WS_" tag "\t," wnd ",BTN_MED\t," elem ",ARIAL22w\t," cb "\t,NULL,NULL,CENTER,0," xb "," y ",1.0,1.0,CLICK_VALUE,NULL,NULL,1\r\n" \
    "BUTTON=bC4WS_" tag "r\t," wnd ",RT_ARROW\t,NULL\t,NULL\t," cb "\t,NULL,NULL,CENTER,0," xr "," y ",1.0,1.0,CLICK_VALUE,NULL,NULL,1\r\n" \
    "BUTTON=bC4WS_" tag "l\t," wnd ",LT_ARROW\t,NULL\t,NULL\t," cb "\t,NULL,NULL,CENTER,0," xl "," y ",1.0,1.0,CLICK_VALUE,NULL,NULL,-1\r\n"
static const char kMenuButton[] =
    "BUTTON=bC4WS_MV\t,MAIN_BUTTONS,NULL\t,C4WS_MV,Serpen36,CB_C4wsMv\t,NULL,NULL,CENTER,0,0,240,1.0,1.0,NULL,NULL,NULL\r\n"      // v70
    MENU_ROW("VIEW", "OPT_C4WSX", "CB_C4wsView", "208", "334", "190", "244")
    MENU_ROW("HAZ", "C4WS_HAZE", "CB_C4wsHaz", "208", "334", "190", "280")
    MENU_ROW("SHP", "C4WS_SHARP", "CB_C4wsShp", "208", "334", "190", "316")
    MENU_ROW("FPM", "C4WS_FPSM", "CB_C4wsFpm", "208", "334", "190", "352")
    MENU_ROW("ANI", "C4WS_ANI", "CB_C4wsAni", "588", "714", "570", "100")
    MENU_ROW("TRI", "C4WS_TRIL", "CB_C4wsTri", "588", "714", "570", "136")
    MENU_ROW("LOD", "OPT_C4WSX", "CB_C4wsLod", "588", "714", "570", "280")
    MENU_ROW("HUD", "C4WS_HUD", "CB_C4wsHud", "588", "714", "570", "316")
    MENU_ROW("FPG", "C4WS_FPSG", "CB_C4wsFpg", "588", "714", "570", "352")
    MENU_ROW("ASP", "C4WS_ASPECT", "CB_C4wsAsp", "208", "334", "190", "20")
    // v61: the Mod tab and its page, the Joystick sub-tab and its page, two Audio rows
    "BUTTON=bOPT_C4ModSet\t,wOPT_C4MODTABS,BTN_5TAB\t,C4WS_TAB_SET\t,ARIAL22w\t,change_screen\t,NULL,NULL,CENTER\t,17,  0,  0,1.0,1.0,NULL,NULL,NULL,OPT_C4Mod,NO_DISABLE\r\n"
    "BUTTON=bOPT_C4Cred\t,wOPT_C4MODTABS,BTN_5TAB\t,OPT_Credits\t,ARIAL22w\t,change_screen\t,NULL,NULL,CENTER\t,17,152,  0,1.0,1.0,NULL,NULL,NULL,OPT_Credits,NO_DISABLE\r\n"
    "BUTTON=bOPT_C4Stick\t,wOPT_CONTROLS,BTN_5TAB\t,C4WS_TAB_STICK\t,ARIAL22w\t,change_screen\t,NULL,NULL,CENTER\t,16,304,  0,1.0,1.0,NULL,NULL,NULL,OPT_C4Stick,NO_DISABLE\r\n"
    MENU_ROWW("MHDA", "OPT_C4MOD", "C4WS_ONOFF", "CB_C4wsHda", "208", "334", "190", "20")
    MENU_ROWW("MMFR", "OPT_C4MOD", "C4WS_ONOFF", "CB_C4wsMfr", "208", "334", "190", "56")
    MENU_ROWW("MHDF", "OPT_C4MOD", "C4WS_ONOFF", "CB_C4wsHdf", "208", "334", "190", "92")
    MENU_ROWW("MRFL", "OPT_C4MOD", "C4WS_ONOFF", "CB_C4wsRfl", "208", "334", "190", "128")
    MENU_ROWW("MM43", "OPT_C4MOD", "C4WS_ONOFF", "CB_C4wsM43", "208", "334", "190", "164")
    MENU_ROWW("MPDL", "OPT_C4MOD", "C4WS_PDL", "CB_C4wsPdl", "208", "334", "190", "200")
    MENU_ROWW("MFLR", "OPT_C4MOD", "C4WS_ONOFF", "CB_C4wsFlr", "208", "334", "190", "236")
    MENU_ROWW("MFOV", "OPT_C4MOD", "C4WS_FOV", "CB_C4wsFov", "588", "714", "570", "20")
    MENU_ROWW("MFO3", "OPT_C4MOD", "C4WS_FOV", "CB_C4wsFo3", "588", "714", "570", "56")
    MENU_ROWW("MCMH", "OPT_C4MOD", "C4WS_CMH", "CB_C4wsCmh", "588", "714", "570", "92")
    MENU_ROWW("MMRL", "OPT_C4MOD", "C4WS_ONOFF", "CB_C4wsMrl", "588", "714", "570", "164")
    MENU_ROWW("MCTR", "OPT_C4MOD", "C4WS_ONOFF", "CB_C4wsCtr", "208", "334", "190", "272")
    MENU_ROWW("MSTG", "OPT_C4MOD", "C4WS_STG", "CB_C4wsStg", "588", "714", "570", "272")
    MENU_ROWW("MHOP", "OPT_C4MOD", "C4WS_PCT", "CB_C4wsHop", "208", "334", "190", "308")
    MENU_ROWW("MROP", "OPT_C4MOD", "C4WS_PCT", "CB_C4wsRop", "588", "714", "570", "308")
    MENU_ROWW("MAIM", "OPT_C4MOD", "C4WS_AIM", "CB_C4wsAim", "588", "714", "570", "200")
    MENU_ROWW("MOU", "OPT_C4MOD", "C4WS_ONOFF", "CB_C4wsMou", "588", "714", "570", "236")
    MENU_ROWW("MICO", "OPT_C4MOD", "C4WS_ICN", "CB_C4wsIco", "588", "714", "570", "128")

    MENU_ROWW("AMAS", "OPT_AUDIO", "C4WS_PCT", "CB_C4wsMvl", "420", "546", "402", "365")
    MENU_ROWW("AMSV", "OPT_AUDIO", "C4WS_PCT", "CB_C4wsMsv", "420", "546", "402", "405")
    // v63c: the game draws a button's picture at its own size whatever the scale (only the text gets
    // stretched), so the box is the large button (156 wide) and the name a smaller text-only button on it
    "BUTTON=bC4WS_SDEVb\t,wOPT_C4STICK,BTN_LG\t,NULL\t,NULL\t,CB_C4wsDev\t,NULL,NULL,CENTER,0,208,20,1.0,1.0,CLICK_VALUE,NULL,NULL,1\r\n"
    "BUTTON=bC4WS_SDEV\t,wOPT_C4STICK,NULL\t,C4WS_DEV,ARIAL18w\t,CB_C4wsDev\t,NULL,NULL,CENTER,0,286,24,1.0,1.0,CLICK_VALUE,NULL,NULL,1\r\n"
    "BUTTON=bC4WS_SDEVr\t,wOPT_C4STICK,RT_ARROW\t,NULL\t,NULL\t,CB_C4wsDev\t,NULL,NULL,CENTER,0,366,20,1.0,1.0,CLICK_VALUE,NULL,NULL,1\r\n"
    "BUTTON=bC4WS_SDEVl\t,wOPT_C4STICK,LT_ARROW\t,NULL\t,NULL\t,CB_C4wsDev\t,NULL,NULL,CENTER,0,190,20,1.0,1.0,CLICK_VALUE,NULL,NULL,-1\r\n"
    MENU_ROWW("SPIA", "wOPT_C4STICK", "C4WS_AXIS", "CB_C4wsPiA", "208", "334", "190", "250")
    MENU_ROWW("SROA", "wOPT_C4STICK", "C4WS_AXIS", "CB_C4wsRoA", "588", "714", "570", "250")
    MENU_ROWW("STHA", "wOPT_C4STICK", "C4WS_AXIS", "CB_C4wsThA", "208", "334", "190", "70")
    MENU_ROWW("SRUA", "wOPT_C4STICK", "C4WS_AXIS", "CB_C4wsRuA", "208", "334", "190", "106")
    "BUTTON=bC4WS_SCRS\t,wOPT_C4STICK,BTN_LG_3D,C4WS_CRS,ARIAL22w,CB_C4wsCrs\t,NULL,NULL,CENTER,0,232,345,1.0,1.0,CLICK_VALUE,NULL,NULL\r\n"
    MENU_ROWW("SUST", "wOPT_C4STICK", "C4WS_ONOFF", "CB_C4wsUsT", "208", "334", "190", "142")
    MENU_ROWW("SUSR", "wOPT_C4STICK", "C4WS_ONOFF", "CB_C4wsUsR", "208", "334", "190", "178")
    MENU_ROWW("SHLD", "wOPT_C4STICK", "C4WS_ONOFF", "CB_C4wsHld", "208", "334", "190", "214")
    MENU_ROWW("SINT", "wOPT_C4STICK", "C4WS_ONOFF", "CB_C4wsInT", "588", "714", "570", "70")
    MENU_ROWW("SINR", "wOPT_C4STICK", "C4WS_ONOFF", "CB_C4wsInR", "588", "714", "570", "106")
    MENU_ROWW("SINP", "wOPT_C4STICK", "C4WS_ONOFF", "CB_C4wsInP", "588", "714", "570", "142")
    MENU_ROWW("SINL", "wOPT_C4STICK", "C4WS_ONOFF", "CB_C4wsInL", "588", "714", "570", "178")
    MENU_ROWW("SSEN", "wOPT_C4STICK", "C4WS_SEN", "CB_C4wsSen", "588", "714", "570", "214")
    // v63o: under the ten mission buttons (the last one ends at 426), and the question's Yes / No
    "BUTTON=bC4WS_UNL\t,CAMP_MISSIONLIST,BTN_LG_3D,C4WS_UNL,ARIAL22w,CB_C4wsUnl\t,NULL,NULL,CENTER,0,10,440,1.0,1.0,CLICK_NEWPAGE,NULL,NULL,SP_C4Unlock\r\n"
    "BUTTON=bC4WS_UNLY\t,wC4UNL,BTN_MED_3D,C4WS_UNL_Y,ARIAL22w,CB_C4wsUnlYes,NULL,NULL,CENTER,0,256,365,1.0,1.0,CLICK_NEWPAGE,NULL,NULL\r\n"
    "BUTTON=bC4WS_UNLN\t,wC4UNL,BTN_MED_3D,C4WS_UNL_N,ARIAL22w,menus_Back\t,NULL,NULL,CENTER,0,420,365,1.0,1.0,CLICK_NEWPAGE,NULL,NULL\r\n";
static const char kMenuEscape[] =
    "ESCAPECB=ESC_C4UNL\t,wC4UNL\t,menus_back\r\n";
// v61: windows and screens of the new pages (added at the end of their sections)
static const char kMenuWnd[] =
    "WND=wC4UNL_BG\t,BG_OPT1\t\t,  0,  0,1\t// Unlock all missions? (C4Widescreen)\r\n"
    "WND=wC4UNL\t\t,NULL\t\t,  0,  0,3\r\n"
    "WND=OPT_C4MOD\t\t,NULL\t\t, 40,130,3\t// OPTION Mod settings (C4Widescreen)\r\n"
    "WND=wOPT_C4STICK\t,NULL\t\t, 40,140,3\t// OPTION Joystick settings (C4Widescreen)\r\n"
    "WND=wOPT_C4MODTABS\t,NULL\t\t, 24, 98,3\t// OPTION Mod sub-tabs (C4Widescreen)\r\n";
static const char kMenuScreen[] =
    "SCREEN=SP_C4Unlock,CURSOR,CURSOR_1\r\n"          // v63o
    "SCREEN=SP_C4Unlock,MUSICVAR,0,4\r\n"
    "SCREEN=SP_C4Unlock,WINDOW,wC4UNL_BG\r\n"
    "SCREEN=SP_C4Unlock,WINDOW,wC4UNL\r\n"
    "SCREEN=OPT_C4Mod,CURSOR,CURSOR_1\r\n"
    "SCREEN=OPT_C4Mod,INITGROUP,4,bOPT_Credits\r\n"
    "SCREEN=OPT_C4Mod,INITGROUP,17,bOPT_C4ModSet\r\n"
    "SCREEN=OPT_Credits,INITGROUP,17,bOPT_C4Cred\r\n"
    "SCREEN=OPT_Credits,WINDOW,wOPT_C4MODTABS\r\n"
    "SCREEN=OPT_C4Mod,MUSICVAR,0,1\r\n"
    "SCREEN=OPT_C4Mod,WINDOW,OPT_BG\r\n"
    "SCREEN=OPT_C4Mod,WINDOW,OPT_TABS\r\n"
    "SCREEN=OPT_C4Mod,WINDOW,wOPT_C4MODTABS\r\n"
    "SCREEN=OPT_C4Mod,WINDOW,OPT_C4MOD\r\n"
    "SCREEN=OPT_C4Mod,WINDOW,NAV_BA_OPT\r\n"
    "SCREEN=OPT_C4Stick,CURSOR,CURSOR_1\r\n"
    "SCREEN=OPT_C4Stick,INITGROUP,4,bOPT_Controls\r\n"
    "SCREEN=OPT_C4Stick,INITGROUP,16,bOPT_C4Stick\r\n"
    "SCREEN=OPT_C4Stick,MUSICVAR,0,1\r\n"
    "SCREEN=OPT_C4Stick,WINDOW,OPT_BG\r\n"
    "SCREEN=OPT_C4Stick,WINDOW,OPT_TABS\r\n"
    "SCREEN=OPT_C4Stick,WINDOW,wOPT_CONTROLS\r\n"
    "SCREEN=OPT_C4Stick,WINDOW,wOPT_C4STICK\r\n"
    "SCREEN=OPT_C4Stick,WINDOW,NAV_BA_CONTROLS\r\n";

typedef void* (__cdecl* EngAlloc_t)(uint32_t);
typedef void  (__cdecl* EngFree_t)(void*);

static void InsertAfterHeader(std::string& s, const char* header, const char* lines)
{
    // the section names also appear in comments: only a header at the start of a line counts
    std::string h = std::string("\n") + header;
    size_t p = s.find(h);
    if (p == std::string::npos) return;
    ++p;
    size_t eol = s.find('\n', p);
    if (eol == std::string::npos) return;
    s.insert(eol + 1, lines);
}

// v61: lines at the end of the section before <nextHeader>
static void InsertBeforeHeader(std::string& s, const char* nextHeader, const char* lines)
{
    std::string h = std::string("\n") + nextHeader;
    size_t p = s.find(h);
    if (p == std::string::npos) return;
    s.insert(p + 1, lines);
}
static bool SetMenuField(std::string& s, const char* key, int field, int value);
static bool SetMenuFieldStr(std::string& s, const char* key, int field, const char* value);

// v42: set one comma-separated field of the script line that starts with "<key>" followed by a tab,
// space or comma (so bOPT_RESO doesn't also match bOPT_RESOr). Fields count from 0 (the KEY=name part).
static bool SetMenuField(std::string& s, const char* key, int field, int value)
{
    std::string k = std::string("\n") + key;
    size_t p = 0;
    for (;;)
    {
        p = s.find(k, p);
        if (p == std::string::npos) return false;
        char c = p + k.size() < s.size() ? s[p + k.size()] : 0;
        if (c == '\t' || c == ' ' || c == ',') break;
        p += k.size();
    }
    size_t start = p + 1, eol = s.find('\n', start);
    if (eol == std::string::npos) eol = s.size();
    size_t f = start;
    for (int i = 0; i < field; ++i)
    {
        f = s.find(',', f);
        if (f == std::string::npos || f >= eol) return false;
        ++f;
    }
    size_t e = s.find(',', f);
    if (e == std::string::npos || e > eol) e = eol;
    char num[16]; snprintf(num, sizeof num, "%d", value);
    return SetMenuFieldStr(s, key, field, num);
}
static bool SetMenuFieldStr(std::string& s, const char* key, int field, const char* num)
{
    std::string k = std::string("\n") + key;
    size_t p = 0;
    for (;;)
    {
        p = s.find(k, p);
        if (p == std::string::npos) return false;
        char c = p + k.size() < s.size() ? s[p + k.size()] : 0;
        if (c == '\t' || c == ' ' || c == ',') break;
        p += k.size();
    }
    size_t start = p + 1, eol = s.find('\n', start);
    if (eol == std::string::npos) eol = s.size();
    size_t f = start;
    for (int i = 0; i < field; ++i)
    {
        f = s.find(',', f);
        if (f == std::string::npos || f >= eol) return false;
        ++f;
    }
    size_t e = s.find(',', f);
    if (e == std::string::npos || e > eol) e = eol;
    // keep the field's padding (the script lines up columns with spaces/tabs)
    size_t a = f; while (a < e && (s[a] == ' ' || s[a] == '\t')) ++a;
    size_t b = a; while (b < e && s[b] != ' ' && s[b] != '\t' && s[b] != '\r') ++b;
    s.replace(a, b - a, num);
    return true;
}

// v42 layout of Options > Video: Aspect Ratio on top of Resolution, the rest on a 36-unit grid from y=100.
static int RelayoutVideoPage(std::string& s)
{
    const int R0 = 100, D = 36;
    static const char* const sfx[3] = { "", "r", "l" };
    struct Row { const char* base; int col; int y; } rows[] = {
        { "bOPT_RESO", 0, 60 },
        { "bOPT_FSAA", 0, R0 },        { "bOPT_TRND", 0, R0 + D },     { "bOPT_TRNS", 0, R0 + 2 * D }, { "bOPT_TEXQ", 0, R0 + 3 * D },
        { "bOPT_WATER", 1, R0 + 2 * D }, { "bOPT_SHADOW", 1, R0 + 3 * D }, { "bOPT_PART", 1, R0 + 4 * D } };
    static const int bx[2][3] = { { 208, 334, 190 }, { 588, 714, 570 } };
    int n = 0;
    for (auto& r : rows)
        for (int i = 0; i < 3; ++i)
        {
            char k[48]; snprintf(k, sizeof k, "BUTTON=%s%s", r.base, sfx[i]);
            n += SetMenuField(s, k, 10, bx[r.col][i]) && SetMenuField(s, k, 11, r.y);
        }
    struct { const char* name; int x, y; } texts[] = {
        { "TEXT=tResolution", 180, 65 }, { "TEXT=tFSAntiAlias", 180, R0 + 5 },
        { "TEXT=tTrnDetail", 180, R0 + D + 5 }, { "TEXT=tObjDetail", 180, R0 + 2 * D + 5 }, { "TEXT=tTextureQuality", 180, R0 + 3 * D + 5 },
        { "TEXT=tWaterQuality", 560, R0 + 2 * D + 5 }, { "TEXT=tShadowQuality", 560, R0 + 3 * D + 5 }, { "TEXT=tParticles", 560, R0 + 4 * D + 5 } };
    for (auto& t : texts) n += SetMenuField(s, t.name, 5, t.x) && SetMenuField(s, t.name, 6, t.y);
    return n;   // 24 buttons + 8 labels
}

static volatile int32_t g_menuLoads = 0;   // counts loads of c4menus.mnu (the menus are rebuilt each time)
static volatile LONG g_mvAsk = 0;                 // v70: open the Model Viewer
static bool g_updateHook = false;                 // v64: the main menu's Update Game opens the mod's page
static void __cdecl AddMenuRows(const char* name, uint32_t* script)
{
    if (!name || !script) return;
    size_t nl = strlen(name);
    if (nl < 11 || _stricmp(name + nl - 11, "c4menus.mnu") != 0) return;
    ++g_menuLoads;
    for (char*& q : g_menuSlotPtr) q = nullptr;     // a new set of menu texts follows
    g_unlText = nullptr;
    char* old = (char*)(uintptr_t)script[0];
    uint32_t size = script[1];
    if (!old || !size || size > 8 * 1024 * 1024) return;
    std::string s(old, size);
    if (s.find("bC4WS_VIEW") != std::string::npos) return;
    if (s.find("\n[TEXT]") == std::string::npos || s.find("\n[ELEMENT]") == std::string::npos || s.find("\n[BUTTON]") == std::string::npos)
    { Log("[Options] menu script sections not found - options not added"); return; }
    InsertAfterHeader(s, "[TEXT]", kMenuText);
    InsertAfterHeader(s, "[ELEMENT]", kMenuElement);
    InsertAfterHeader(s, "[ESCAPECB]", kMenuEscape);     // v63o
    InsertAfterHeader(s, "[BUTTON]", kMenuButton);
    InsertBeforeHeader(s, "[SCREEN]", kMenuWnd);        // v61: end of [WND]
    InsertBeforeHeader(s, "[TEXT]", kMenuScreen);       // v61: end of [SCREEN]
    {   // v61: the fifth tab becomes Mod (the game has no picture for six tabs); Credits is a sub-tab of it
        bool a = SetMenuFieldStr(s, "BUTTON=bOPT_Credits", 3, "C4WS_TAB_MOD") && SetMenuFieldStr(s, "BUTTON=bOPT_Credits", 17, "OPT_C4Mod");
        if (!a) Log("[Options] Mod tab: Credits tab line not found");
    }
    if (!g_ovEnabled || !SetMenuField(s, "BUTTON=bMAIN_EXIT", 11, 280))          // v70: room for Model Viewer above Exit
    {
        const size_t a = s.find("BUTTON=bC4WS_MV"), e = a == std::string::npos ? a : s.find('\n', a);
        if (e != std::string::npos) s.erase(a, e + 1 - a);
        Log("[Options] Model Viewer button left out");
    }
    if (g_updateHook && !SetMenuFieldStr(s, "BUTTON=bMAIN_UPDATE", 3, "C4WS_UPD")) Log("[Options] Update Game button not found");     // v64
    {   // v62: Video's Terrain Detail / Shadows rows: all levels (Ultra, Extreme / Extra) in one place
        int r = 0;
        r += SetMenuFieldStr(s, "BUTTON=bOPT_TRND", 3, "C4WS_TERR");
        r += SetMenuFieldStr(s, "BUTTON=bOPT_SHADOW", 3, "C4WS_SHAD");
        static const char* const cb[6][2] = { { "BUTTON=bOPT_TRND", "CB_C4wsTrn" }, { "BUTTON=bOPT_TRNDr", "CB_C4wsTrn" }, { "BUTTON=bOPT_TRNDl", "CB_C4wsTrn" },
                                              { "BUTTON=bOPT_SHADOW", "CB_C4wsShd" }, { "BUTTON=bOPT_SHADOWr", "CB_C4wsShd" }, { "BUTTON=bOPT_SHADOWl", "CB_C4wsShd" } };
        for (auto& c : cb) r += SetMenuFieldStr(s, c[0], 5, c[1]);
        if (r != 8) Log("[Options] Terrain/Shadows rows: %d of 8 fields changed", r);
        // v63i: "*" on the highest value of the game's other rows
        r = SetMenuFieldStr(s, "BUTTON=bOPT_TRNS", 3, "C4WS_LMH") + SetMenuFieldStr(s, "BUTTON=bOPT_PART", 3, "C4WS_LMH") +
            SetMenuFieldStr(s, "BUTTON=bOPT_TEXQ", 3, "C4WS_HML") + SetMenuFieldStr(s, "BUTTON=bOPT_WATER", 3, "C4WS_WLMH");
        if (r != 4) Log("[Options] maximum marks: %d of 4 rows changed", r);
    }
    int moved = RelayoutVideoPage(s);
    if (moved != 32) Log("[Options] Video page layout: %d of 32 lines moved", moved);
    ReadMenuElements(s);
    EngAlloc_t alloc = (EngAlloc_t)VaToLive(0x004DAAF0);
    EngFree_t  efree = (EngFree_t)VaToLive(0x004DAC50);
    char* nb = (char*)alloc((uint32_t)s.size() + 2);
    if (!nb) { Log("[Options] couldn't allocate the menu script"); return; }
    memcpy(nb, s.data(), s.size());
    nb[s.size()] = '\n'; nb[s.size() + 1] = 0;
    script[0] = (uint32_t)(uintptr_t)nb;
    script[1] = (uint32_t)s.size();
    efree(old);
    Log("[Options] rows added to Options > Video; Options > Mod, Controls > Joystick and two Audio rows added");
}

// v61: 1x / 2x / 3x / 4x / Unlimited
static int MultIndex(double m, double unl) { return m >= unl - 0.01 ? 4 : m >= 3.5 ? 3 : m >= 2.5 ? 2 : m >= 1.5 ? 1 : 0; }
static int ViewIndex() { return MultIndex(g_ddMult, kUnlimitedView); }
static int LodIndex()  { return MultIndex(g_lodMult, kUnlimitedLod); }

static int StepIndex(int cur, const uint8_t* button)
{
    int d = atoi((const char*)button + 0x148);
    if (d == 0) d = 1;
    int n = cur + (d > 0 ? 1 : -1);
    if (n < 0) n = 4;
    if (n > 4) n = 0;
    return n;
}

static void SaveSetting(const wchar_t* key, int idx)
{
    static const wchar_t* names[5] = { L"1.0", L"2.0", L"3.0", L"4.0", L"Unlimited" };
    WritePrivateProfileStringW(L"Graphics", key, names[idx < 0 ? 0 : idx > 4 ? 4 : idx], g_iniPath.c_str());
}

static int __cdecl CB_C4wsView(uint8_t* button, int activated)
{
    if (!button) return 0;
    int idx = ViewIndex();
    if (activated && g_ddInstalled)
    {
        idx = StepIndex(idx, button);
        static const double v[5] = { 1.0, 2.0, 3.0, 4.0, kUnlimitedView };
        ApplyDrawDistance(v[idx], true);
        SaveSetting(L"DrawDistance", idx);
        Log("[Options] View Distance -> %d", idx);
    }
    *(int32_t*)(button + 0x2A8) = idx;
    return 0;
}

static int __cdecl CB_C4wsLod(uint8_t* button, int activated)
{
    if (!button) return 0;
    int idx = LodIndex();
    if (activated && g_lodInstalled)
    {
        idx = StepIndex(idx, button);
        static const double v[5] = { 1.0, 2.0, 3.0, 4.0, kUnlimitedLod };
        ApplyObjectLod(v[idx]);
        SaveSetting(L"ObjectLOD", idx);
        Log("[Options] Object LOD -> %d", idx);
    }
    *(int32_t*)(button + 0x2A8) = idx;
    return 0;
}

struct CallbackEntry { char name[32]; void* fn; int32_t flag; };
static std::vector<CallbackEntry> g_callbacks;
static void AddItemCallbacks(std::vector<CallbackEntry>& v);
static void HookGameCallbacks(std::vector<CallbackEntry>& v);

static void InstallOptionsMenu()
{
    if (!IniInt(L"Main", L"OptionsInMenu", 1)) return;
    // 1. callback table copy with our entries
    uintptr_t push = VaToLive(0x00401704);
    const CallbackEntry* orig = (const CallbackEntry*)VaToLive(0x0055D4D0);
    if (!push || !orig || !BytesEqual(push, ParseBytes(L"68 D0 D4 55 00"))) { Log("[Options] callback table push not found - skipped"); return; }
    size_t n = 0;
    while (n < 2000 && orig[n].name[0]) ++n;
    g_callbacks.assign(orig, orig + n);
    CallbackEntry e = {};
    snprintf(e.name, sizeof e.name, "CB_C4wsView"); e.fn = (void*)&CB_C4wsView; e.flag = 1; g_callbacks.push_back(e);
    snprintf(e.name, sizeof e.name, "CB_C4wsLod");  e.fn = (void*)&CB_C4wsLod;  e.flag = 1; g_callbacks.push_back(e);
    AddItemCallbacks(g_callbacks);
    if (IniInt(L"Display", L"FastMenus", 1))           // v63j: the option rows' callbacks (all are (button, activated))
    {
        int k = 0;
        for (CallbackEntry& c : g_callbacks) if (strncmp(c.name, "CB_", 3) == 0 && c.fn) { c.fn = MenuCbThunk(c.fn); ++k; }
        Log("[Menus] fast labels on %d option callbacks", k);
    }
    HookGameCallbacks(g_callbacks);                    // v64
    g_callbacks.push_back(CallbackEntry{});
    uint32_t tbl = (uint32_t)(uintptr_t)g_callbacks.data();
    WriteMem(push + 1, &tbl, 4);
    // 2. menu script rows: after the file is read, before it's parsed
    std::vector<uint8_t> b = { 0x60, 0x56, 0x53,                        // pushad / push esi (script) / push ebx (name)
                               0xB8, 0, 0, 0, 0, 0xFF, 0xD0,            // mov eax, AddMenuRows / call eax
                               0x83, 0xC4, 0x08, 0x61,                  // add esp,8 / popad
                               0x8B, 0x06, 0xB9, 0x01, 0x00, 0x00, 0x00 };  // original: mov eax,[esi] / mov ecx,1
    uint32_t fn = (uint32_t)(uintptr_t)&AddMenuRows; memcpy(&b[4], &fn, 4);
    InstallBodyCave("Options: menu rows", 0x004DC4A7, "8B 06 B9 01 00 00 00", b);
    // 3. Safety net (v39): a button's callback can switch the video mode, which rebuilds every menu while
    //    0x004E8E70 is still walking the old screen's button list (a crash in that loop). If the menus were
    //    reloaded during the callback, raise the loop's own "screen changed" flag [0x00FEE12C] so it stops.
    if (IniInt(L"Main", L"MenuReloadGuard", 1))
    {
        static uint32_t retAfter = 0;
        retAfter = Live32(0x004E913B);
        std::vector<uint8_t> c;
        Emit8(c, { 0xFF, 0x35 }); Emit32(c, (uint32_t)(uintptr_t)&g_menuLoads);       // push [g_menuLoads]
        Emit8(c, { 0x8B, 0x96, 0x94, 0x01, 0x00, 0x00, 0x52, 0x56 });                  // mov edx,[esi+194h] / push edx / push esi
        Emit8(c, { 0xFF, 0x96, 0x88, 0x01, 0x00, 0x00 });                              // call [esi+188h]
        Emit8(c, { 0x83, 0xC4, 0x08, 0x59 });                                          // add esp,8 / pop ecx
        Emit8(c, { 0x3B, 0x0D }); Emit32(c, (uint32_t)(uintptr_t)&g_menuLoads);        // cmp ecx,[g_menuLoads]
        Emit8(c, { 0x74, 0x0A });                                                      // je +10
        Emit8(c, { 0xC7, 0x05 }); Emit32(c, Live32(0x00FEE12C)); Emit32(c, 1);         // mov dword [screen changed],1
        Emit8(c, { 0xFF, 0x25 }); Emit32(c, (uint32_t)(uintptr_t)&retAfter);           // jmp 0x004E913B
        InstallBodyCave("Options: menu reload guard", 0x004E912A, "8B 96 94 01 00 00 52 56 FF 96 88 01 00 00", c);
    }
    Log("[Options] %u game callbacks + 10 for the new options", (unsigned)n);
}

// ---------------------------------------------------------------------------
// Optional scanner (for exploring other builds of the game)
// ---------------------------------------------------------------------------
static void ScanModule()
{
    auto nt = (IMAGE_NT_HEADERS*)(g_base + ((IMAGE_DOS_HEADER*)g_base)->e_lfanew);
    IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    static const int kRes[][2] = { {640,480}, {800,600}, {1024,768}, {1280,1024}, {1600,1200} };
    int count = 0;

    Log("==== Scan (addresses as Ghidra shows them) ====");
    for (unsigned s = 0; s < nt->FileHeader.NumberOfSections; ++s, ++sec)
    {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_READ)) continue;
        char name[9] = {};
        memcpy(name, sec->Name, 8);
        uint32_t size = sec->Misc.VirtualSize ? sec->Misc.VirtualSize : sec->SizeOfRawData;
        const uint8_t* p = (const uint8_t*)(g_base + sec->VirtualAddress);
        for (uint32_t i = 0; i + 20 <= size && count < 300; ++i)
        {
            int32_t v; memcpy(&v, p + i, 4);
            for (auto& r : kRes)
            {
                if (v != r[0]) continue;
                for (uint32_t d = 4; d <= 16; d += 4)
                {
                    int32_t h; memcpy(&h, p + i + d, 4);
                    if (h == r[1])
                    {
                        Log("int32 %dx%d  width at 0x%08X, height at +%u [%s]", r[0], r[1],
                            (unsigned)LiveToVa((uintptr_t)(p + i)), d, name);
                        ++count;
                    }
                }
            }
        }
    }
    Log("==== End of scan ====");
}

// ---------------------------------------------------------------------------
// Trigger: Direct3DCreate8 import hook
// ---------------------------------------------------------------------------
typedef void* (WINAPI* Direct3DCreate8_t)(UINT);
static Direct3DCreate8_t g_realD3DCreate8 = nullptr;

static void InstallOverlayInput();
static void InstallMfdResolution();
static void FixTargetCameraModel();
static void InstallEscPause();
static void InstallMapIcons();
static void InstallExtras();
static void InstallMenuCursor();
static void InstallLiveResNames();
static void InstallCustomFonts();
static void InstallTerrainExtra();
static void SnapshotBindDefaults();
static void InstallJoystickPick();
static void InstallBriefingSpacing();
static void InstallHiResArt();
static void InstallGauges();
static void GaugeTick();
static void InstallLoadScreen();
static void InstallClipCursorFix();
static void InstallHudPanels();
static void InstallReflections();
static void InstallShadows();
static void ApplyEverything(const char* why)
{
    EnterCriticalSection(&g_lock);
    if (InterlockedCompareExchange(&g_applied, 1, 0) == 0)
    {
        Log("");
        Log("Applying patches (%s).", why);
        if (IniInt(L"Scan", L"Enabled", 0)) ScanModule();
        SnapshotBindDefaults();
        InstallCustomFonts();
        InstallTerrainExtra();
        InstallJoystickPick();
        ApplyPatches(true);
        InstallHorPlus();
        InstallResolutionMenu();
        InstallVersionLabel();
        InstallStartupAA();
        InstallProjectionCrashFix();
        InstallDrawDistance();
        InstallHaze();
        InstallLiveResNames();
        InstallObjectLod();
        InstallTerrainCache();
        InstallTerrainTextureCache();
        InstallOptionsMenu();
        InstallHud();
        InstallMenuScale();
        InstallOverlayInput();
        InstallMfdResolution();
        FixTargetCameraModel();
        InstallLoadScreen();
        InstallClipCursorFix();
        InstallHudPanels();
        InstallReflections();
        InstallShadows();
        g_clipMouse = IniInt(L"Display", L"ClipMouse", 1) != 0;
        Log("[Mouse] kept inside the game window: %s", g_clipMouse ? "on" : "off");
        InstallEscPause();
        InstallMapIcons();
        InstallExtras();
        InstallMenuCursor();
        InstallBriefingSpacing();
        InstallHiResArt();
        InstallGauges();
        Log("Done.");
    }
    LeaveCriticalSection(&g_lock);
}


// ---------------------------------------------------------------------------
// Anisotropic filtering. We get the IDirect3D8 object from the game's Direct3DCreate8 call, hook its
// CreateDevice (vtable 15), and on the new device hook SetTextureStageState (vtable 63). Whenever the
// game sets a LINEAR (or better) minify/magnify filter we switch it to ANISOTROPIC and set the
// anisotropy level. POINT filters (used for crisp UI and fonts) are left alone.
// The vtable indices match the game's own calls (e.g. CreateDevice = [vtbl+0x3C], SetRenderState = +0xC8).
// ---------------------------------------------------------------------------
typedef HRESULT (WINAPI* CreateDevice_t)(void*, UINT, UINT, HWND, DWORD, void*, void**);
typedef HRESULT (WINAPI* SetTSS_t)(void*, DWORD, DWORD, DWORD);
static CreateDevice_t g_realCreateDevice = nullptr;
static SetTSS_t       g_realSetTSS = nullptr;
static int            g_aniso = 0;
enum { TSS_MAGFILTER = 16, TSS_MINFILTER = 17, TSS_MAXANISOTROPY = 21, TEXF_LINEAR = 2, TEXF_ANISOTROPIC = 3 };

static bool  g_noLodBias = true;
static bool  g_trilinear = true;
static bool  g_biasSet = false;
static float g_lodBias = 0.0f;
static long g_tssCalls = 0;
static long g_seenMin[8], g_seenMag[8], g_seenMip[8], g_seenAniso = 0, g_seenBias = 0, g_lastBias = 0;
enum { TSS_MIPFILTER = 18, TSS_MIPMAPLODBIAS = 19 };

static void LogFilterSummary()
{
    Log("[Anisotropic] game filter calls so far: MIN linear+ %ld, point %ld | MAG linear+ %ld, point %ld | "
        "MIP none %ld, point %ld, linear %ld | max-anisotropy sets %ld | LOD-bias sets %ld (last 0x%08lX)",
        g_seenMin[2] + g_seenMin[3] + g_seenMin[4] + g_seenMin[5], g_seenMin[1],
        g_seenMag[2] + g_seenMag[3] + g_seenMag[4] + g_seenMag[5], g_seenMag[1],
        g_seenMip[0], g_seenMip[1], g_seenMip[2], g_seenAniso, g_seenBias, (unsigned long)g_lastBias);
}

static HRESULT WINAPI HookedSetTSS(void* dev, DWORD stage, DWORD type, DWORD value)
{
    if (type == TSS_MINFILTER && value < 8) g_seenMin[value]++;
    if (type == TSS_MAGFILTER && value < 8) g_seenMag[value]++;
    if (type == TSS_MIPFILTER && value < 8) g_seenMip[value]++;
    if (type == TSS_MAXANISOTROPY) g_seenAniso++;
    if (type == TSS_MIPMAPLODBIAS) { g_seenBias++; g_lastBias = (long)value; }
    long n = InterlockedIncrement(&g_tssCalls);
    if (n == 5000 || n == 100000) LogFilterSummary();

    if (g_aniso > 1)
    {
        if ((type == TSS_MINFILTER || type == TSS_MAGFILTER) && value >= TEXF_LINEAR)
        {
            g_realSetTSS(dev, stage, TSS_MAXANISOTROPY, (DWORD)g_aniso);
            value = TEXF_ANISOTROPIC;
        }
        else if (type == TSS_MAXANISOTROPY)
            value = (DWORD)g_aniso;                       // the game resetting it to 1 would undo AF
    }
    if (type == TSS_MIPFILTER && g_trilinear && value == 1 /* POINT */)
        value = TEXF_LINEAR;                               // trilinear: blend between mip levels
    if (type == TSS_MIPMAPLODBIAS)
    {
        float f; memcpy(&f, &value, 4);
        if (g_biasSet) f = g_lodBias;                      // user-chosen sharpness
        else if (g_noLodBias && f > 0.0f) f = 0.0f;        // positive bias = blurrier textures
        memcpy(&value, &f, 4);
    }
    return g_realSetTSS(dev, stage, type, value);
}

static void ForceAnisoOnDevice(void* dev)
{
    if (!g_realSetTSS || g_aniso <= 1) return;
    for (DWORD st = 0; st < 4; ++st)
    {
        g_realSetTSS(dev, st, TSS_MAXANISOTROPY, (DWORD)g_aniso);
        g_realSetTSS(dev, st, TSS_MINFILTER, TEXF_ANISOTROPIC);
        g_realSetTSS(dev, st, TSS_MAGFILTER, TEXF_ANISOTROPIC);
        if (g_trilinear) g_realSetTSS(dev, st, TSS_MIPFILTER, TEXF_LINEAR);
        if (g_biasSet) { DWORD v; memcpy(&v, &g_lodBias, 4); g_realSetTSS(dev, st, TSS_MIPMAPLODBIAS, v); }
    }
}

static bool PatchVtable(void* obj, int index, void* hook, void** real)
{
    void** vtbl = *(void***)obj;
    if (vtbl[index] == hook) return true;
    if (!*real) *real = vtbl[index];
    void* h = hook;
    return WriteMem((uintptr_t)&vtbl[index], &h, sizeof h);
}

// ---------------------------------------------------------------------------
// In-game settings overlay (v26). F10 (configurable) opens a panel over the game; Up/Down select,
// Left/Right change, F10 or Esc close. Drawn in the device's Present (vtable 15) from a texture that
// GDI renders, with the game's state saved and restored (state block). While it is open the game's
// DirectInput keyboard reads are blanked so the keys don't fly the helicopter.
//
// Mod settings change live and are saved to the ini. The game's own video options are written to its
// settings (the menu copy 0x00FE5074.. that it saves, and the in-mission copy 0x00894B54..):
//   terrain detail -> 0x004D4000 (sets the terrain LOD globals the renderer reads every frame)
//   object detail, particles -> read every frame / at spawn
//   water, shadows -> live when lowering; raising above what the mission loaded with applies next mission
//   texture quality -> textures are loaded per mission: next mission
// ---------------------------------------------------------------------------
static IDirect3DDevice8* g_dev = nullptr;
static IDirect3DTexture8* g_curTex = nullptr;   // pause menu cursor
typedef HRESULT (STDMETHODCALLTYPE* Present_t)(IDirect3DDevice8*, CONST RECT*, CONST RECT*, HWND, CONST RGNDATA*);
static Present_t g_realPresent = nullptr;
static int  g_ovKey = VK_F10;
static bool g_ovDirty = true;
static IDirect3DTexture8* g_ovTex = nullptr;
static int  g_ovTexW = 0, g_ovTexH = 0, g_ovW = 0, g_ovH = 0, g_ovForH = 0;

typedef void (__cdecl* TerrainDetail_t)(float, int, int, int);

// v53: terrain detail past High. 0x004D4000 clamps its factor to 0..1 and sets the terrain LOD scale
// [0x0058329C] = factor * 0.75 + 0.25 (Low 0.50, Normal 0.75, High 0.99); the renderers multiply each tile's
// distance threshold by it (0x004D08AF, 0x004D0ADD, 0x004D10A0 -> [0x007CCA08]), so a bigger scale keeps
// the ground detailed further out. The game's own setting stays at High (2); the mod's extra level is
// applied after every call to 0x004D4000, so it survives mission loads and the main menu's own option.
static int g_terrainExtra = 0;                     // 0 = none, 1 = Ultra, 2 = Extreme  ([Graphics] TerrainDetail)
static const float kTerrainExtraScale[3] = { 0.0f, 2.0f, 3.0f };   // v61: Ultra 2x (was 1.5), Extreme 3x (was 2x)
static TerrainDetail_t g_realTerrainDetail = nullptr;
static void __cdecl TerrainDetailHook(float f, int hi, int shadows, int mode)
{
    g_realTerrainDetail(f, hi, shadows, mode);
    if (g_terrainExtra > 0 && g_terrainExtra < 3 && f >= 0.98f)
        if (float* sc = (float*)VaToLive(0x0058329C)) *sc = kTerrainExtraScale[g_terrainExtra];
}
static void InstallTerrainExtra()
{
    std::wstring v = IniStr(L"Graphics", L"TerrainDetail", L"");
    g_terrainExtra = !_wcsicmp(v.c_str(), L"Extreme") ? 2 : !_wcsicmp(v.c_str(), L"Ultra") ? 1 : 0;
    g_realTerrainDetail = (TerrainDetail_t)HookFunc("Terrain detail past High", 0x004D4000, "55 8B EC D9 45 08", (void*)&TerrainDetailHook);
    Log("[Graphics] terrain detail extra: %s", g_terrainExtra == 2 ? "Extreme (3.0x)" : g_terrainExtra == 1 ? "Ultra (2.0x)" : "off");
}

// v54: which flight stick the game uses. The game lists every attached game controller (DirectInput
// EnumDevices, callback 0x004E0E90 -> 0x004E12E0, a linked list from [0x007E9B50]) and then simply takes
// the FIRST attached one (0x004E1BE0, called once at 0x004E1C6C) - there is no setting for it. On a modern
// PC a throttle, pedals, a gamepad or a virtual controller (vJoy, Steam) listed first wins, and the stick is
// ignored. The game itself reads all 128 buttons and 8 axes (DIJOYSTATE2), so that part is fine.
// The mod logs every controller and picks: [Input] Joystick = part of a name, or else the best guess
// (a real joystick / flight stick over gamepads, other devices and vJoy; then more axes and buttons).
// Game controller record: +0 next, +8 kind (1 = DirectInput), +0x0C name, +0x10 product name,
// +0x38 flags (bit 0 = attached), +0x80 IDirectInputDevice8A*. 0x004E1170(dev) makes one the active one.
struct GameJoy { uint8_t* rec; char name[64]; int axes, buttons, povs, type; };
static GameJoy g_joys[16];
static int g_joyCount = 0;
static const char* g_joyLabels[16];
typedef void (__cdecl* JoySelect_t)(uint8_t*);
static bool ContainsI(const char* hay, const char* needle)
{
    if (!hay || !needle || !*needle) return false;
    for (const char* h = hay; *h; ++h)
    {
        const char* a = h; const char* b = needle;
        while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) { ++a; ++b; }
        if (!*b) return true;
    }
    return false;
}
static bool g_pickNamed = false;                  // v70: the one from [Input] Joystick is there
static uint8_t* __cdecl PickJoystick()
{
    g_joyCount = 0;
    std::wstring want = IniStr(L"Input", L"Joystick", L"");
    char wantA[64] = {}; WideCharToMultiByte(CP_ACP, 0, want.c_str(), -1, wantA, sizeof wantA, nullptr, nullptr);
    uint8_t* best = nullptr; int bestScore = -1; uint8_t* named = nullptr;
    int i = 0;
    for (uint8_t* rec = *(uint8_t**)VaToLive(0x007E9B50); rec && i < 64; rec = *(uint8_t**)rec, ++i)
    {
        bool attached = (*(uint32_t*)(rec + 0x38) & 1) != 0;
        const char* nm = *(const char**)(rec + 0x0C);
        const char* pr = *(const char**)(rec + 0x10);
        int kind = *(int*)(rec + 8), axes = -1, buttons = -1, povs = -1, type = 0;
        if (kind == 1)
            if (void* dev = *(void**)(rec + 0x80))
            {
                uint32_t caps[11] = { 0x2C };                 // DIDEVCAPS
                typedef long (__stdcall* GetCaps_t)(void*, void*);
                GetCaps_t gc = (GetCaps_t)(*(void***)dev)[3];
                if (gc(dev, caps) >= 0) { type = caps[2] & 0xFF; axes = caps[3]; buttons = caps[4]; povs = caps[5]; }
            }
        bool virt = ContainsI(nm, "vjoy") || ContainsI(pr, "vjoy") || ContainsI(nm, "virtual") || ContainsI(pr, "virtual");
        int score = !attached ? -1 : (virt ? 0 : 10000) + (type == 0x14 || type == 0x17 ? 5000 : type == 0x15 ? 1000 : 0)
                                     + (axes > 0 ? axes * 100 : 0) + (buttons > 0 ? (buttons > 128 ? 128 : buttons) : 0);
        Log("[Joystick] %d: \"%s\" (%s) %s, type 0x%02X, %d axes, %d buttons, %d hats%s", i, nm ? nm : "?", pr ? pr : "?",
            attached ? "attached" : "not attached", type, axes, buttons, povs, virt ? ", virtual" : "");
        if (attached && g_joyCount < 16)
        {
            GameJoy& j = g_joys[g_joyCount++];
            j.rec = rec; j.axes = axes; j.buttons = buttons; j.povs = povs; j.type = type;
            const char* src = nm && *nm ? nm : pr ? pr : "Controller";
            while (*src == ' ' || *src == '\t') ++src;                    // VKB pads its name with spaces
            snprintf(j.name, sizeof j.name, "%s", src);
            for (size_t k = strlen(j.name); k > 0 && (j.name[k - 1] == ' ' || j.name[k - 1] == '\t'); --k) j.name[k - 1] = 0;
            g_joyLabels[g_joyCount - 1] = j.name;
        }
        if (attached && !named && (ContainsI(nm, wantA) || ContainsI(pr, wantA))) named = rec;
        if (score > bestScore) { bestScore = score; best = rec; }
    }
    uint8_t* pick = named ? named : best;
    g_pickNamed = named && wantA[0];
    const char* pn = pick ? *(const char**)(pick + 0x0C) : nullptr;
    Log("[Joystick] using: %s%s", pn ? pn : "none", named ? " (from [Input] Joystick)" : wantA[0] ? " ([Input] Joystick matched nothing; best guess)" : " (best guess)");
    return pick;
}
static int JoyIndexNow()
{
    uint8_t* cur = *(uint8_t**)VaToLive(0x007E9B5C);
    for (int i = 0; i < g_joyCount; ++i) if (g_joys[i].rec == cur) return i;
    return 0;
}
static void JoySelect(int idx)
{
    if (idx < 0 || idx >= g_joyCount) return;
    ((JoySelect_t)VaToLive(0x004E1170))(g_joys[idx].rec);
    wchar_t w[64]; MultiByteToWideChar(CP_ACP, 0, g_joys[idx].name, -1, w, 64);
    WritePrivateProfileStringW(L"Input", L"Joystick", w, g_iniPath.c_str());
    Log("[Joystick] switched to \"%s\"", g_joys[idx].name);
}
// v55: throttle and rudder axes. The game reads the stick into a DIJOYSTATE2 (0x004E1900; GetDeviceState
// at 0x004E19B7) and always takes the throttle from rglSlider[0] (+0x18) and the rudder/twist from lRz
// (+0x14). Which physical control is on which axis differs per stick, so the mod sits between the read
// and the game: the 6-byte call "mov edx,[eax] / push eax / call [edx+0x24]" at 0x004E19B4 becomes
// "push eax / call JoyStateWrap", which reads the stick and copies the chosen axes into those two places.
// It also remembers every axis for the pause menu's live display.
static const char* const kAxisNames[8] = { "X", "Y", "Z", "Rx", "Ry", "Rz", "Slider 1", "Slider 2" };
static int g_throttleAxis = -1, g_rudderAxis = -1;          // -1 = the game's own (Slider 1 / Rz)
static int g_pitchAxis = -1, g_rollAxis = -1;               // v68: -1 = the game's own (Y / X)
// v56: invert switches, and the stick's buttons / first hat for the bindings page
static bool g_invThrottle = false, g_invRudder = false, g_invPitch = false, g_invRoll = false;
static void* g_rangeDev = nullptr;
static LONG g_rMin[8], g_rMax[8];
static volatile uint8_t g_btnNow[128];
static volatile DWORD g_povNow = 0xFFFFFFFF;
static void JoyRanges(void* dev)                              // DIPROP_RANGE of every axis (inverting needs it)
{
    if (dev == g_rangeDev) return;
    g_rangeDev = dev;
    typedef long (__stdcall* GetProp_t)(void*, const void*, void*);
    GetProp_t gp = (GetProp_t)(*(void***)dev)[5];
    for (int i = 0; i < 8; ++i)
    {
        struct { DWORD size, hsize, obj, how; LONG mn, mx; } pr = { 24, 16, (DWORD)(i * 4), 1 /* DIPH_BYOFFSET */, 0, 65535 };
        if (gp(dev, (const void*)(uintptr_t)4 /* DIPROP_RANGE */, &pr) < 0 || pr.mx <= pr.mn) { pr.mn = 0; pr.mx = 65535; }
        g_rMin[i] = pr.mn; g_rMax[i] = pr.mx;
    }
}
static volatile LONG g_axisNow[8];
static LONG g_axisMin[8], g_axisMax[8];
static volatile int g_axisMoved = -1;
static bool g_axisSeen = false;
// ---------------------------------------------------------------------------
// v66: gamepads. An Xbox pad has no slider and no Rz in DirectInput (X, Y, Rx, Ry, and both triggers on Z).
// The game notes at connection whether a controller has a slider (record +0x38 bit 1) and an Rz axis (bit 2)
// and otherwise keeps the pilot's "enable throttle" (+0xF1C) and "twisting stick" (+0xF2C) off. At mission
// start they go to [0x00894B9C] and [0x00894BA4], and from there into the mask of axes that may fly the
// helicopter, [0x00B5D8E4]: 0xFF000 without 0x4000 (throttle) / 0x8000 (rudder). So an
// axis chosen in the mod reached the right place and was then ignored. JoyUseTick keeps the settings, and
// in a mission the mask, as the mod's two switches say.
// ---------------------------------------------------------------------------
static const uint32_t kAxisMask = 0x00B5D8E4;
static int  g_useAxis[2] = { -1, -1 };          // throttle, rudder: 0 off, 1 on, -1 = the pilot's setting (on if an axis was chosen)
static bool g_thrHold = false;                  // the throttle axis raises and lowers the throttle, which then stays
static double g_heldThr = 0.5;                  // 0..1 of the axis
static bool g_joyLook = false;                  // read for the pause menu only: the held throttle doesn't move
static bool g_trigOn = true;                    // [Input] TriggerButtons
static bool g_trigLive = false;                 // an XInput pad is in use: its triggers are read apart
static uint8_t g_trigL = 0, g_trigR = 0;
static bool g_xpad = false;                     // v67: the stick in use is an Xbox (XInput) pad: its buttons have names
static bool g_btnMute[128]; static bool g_povMute = false;     // pressed in the menu: the game doesn't see them until let go
static bool g_farpPad = false;                  // v68: the FARP screen is open and an Xbox pad works it
static bool g_padMenu = false;                  // a menu of ours is open: the pad belongs to it
static DWORD g_joyRead = 0, g_gameRead = 0;     // when the stick was last read, and by the game itself
static int ModBtn(int k);
// without a choice of the player's, on an Xbox pad: v71: fly with the right stick (pitch Ry, roll Rx), collective and
// turning on the left one (Y, X), as in War Thunder; g_flyLeft = the other way round (v66..v70, the game's own way)
static bool g_flyLeft = false;
static int AxisSel(int k) { int a = k ? g_rudderAxis : g_throttleAxis; return a >= 0 && a < 8 ? a : g_xpad ? (g_flyLeft ? 4 : 1) - (k ? 1 : 0) : -1; }
// v68: the axis a control really uses. k: 0 throttle, 1 rudder, 2 pitch, 3 roll
static int* const kAxisSel[4] = { &g_throttleAxis, &g_rudderAxis, &g_pitchAxis, &g_rollAxis };
static int AxisLive(int k)
{
    if (k < 2) { const int a = AxisSel(k); return a >= 0 ? a : k ? 5 : 6; }
    const int a = *kAxisSel[k]; return a >= 0 && a < 8 ? a : (g_xpad && !g_flyLeft ? 4 : 1) - (k == 3 ? 1 : 0);
}
static bool AxesChosen() { for (int* a : kAxisSel) if (*a >= 0) return true; return false; }
static const int kTrigBtn = 30;                 // the triggers are buttons 31 and 32
struct XiState { DWORD packet; WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; };
typedef DWORD (WINAPI* XiGet_t)(DWORD, XiState*);
static XiGet_t g_xiGet = nullptr;
static int g_joyGen = 0;                          // v70: counts the controller lists: device pointers from before are worthless
static int JoyDevType(void* dev)
{
    uint32_t caps[11] = { 0x2C };
    typedef long (__stdcall* GetCaps_t)(void*, void*);
    return ((GetCaps_t)(*(void***)dev)[3])(dev, caps) >= 0 ? (int)(caps[2] & 0xFF) : 0;
}
static void XiLoad()
{
    static bool tried = false;
    if (tried || g_xiGet) return;
    tried = true;
    for (const wchar_t* n : { L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll" })
        if (HMODULE m = LoadLibraryW(n)) if ((g_xiGet = (XiGet_t)(void*)GetProcAddress(m, "XInputGetState"))) break;
    if (!g_xiGet) Log("[Joystick] XInput isn't on this PC - triggers only as the Z axis");
}
static void ReadTriggers(void* dev)
{
    static bool loaded = false; static int gen = 0; static void* lastDev = nullptr; static bool pad = false; static int idx = -1; static DWORD next = 0;
    if (!loaded) { loaded = true; XiLoad(); }
    if (dev != lastDev || gen != g_joyGen) { lastDev = dev; gen = g_joyGen; int t = JoyDevType(dev); pad = t == 0x15 || t == 0x18; idx = -1; next = 0; g_trigLive = g_xpad = false; }   // gamepad / first person
    if (!pad || !g_xiGet) { g_trigLive = g_xpad = false; return; }
    XiState st = {};
    if (idx >= 0 && g_xiGet((DWORD)idx, &st) != 0) idx = -1;
    if (idx < 0)
    {
        const DWORD now = GetTickCount();
        if ((int)(now - next) >= 0)
        {
            next = now + 3000;
            for (int i = 0; i < 4 && idx < 0; ++i) if (g_xiGet((DWORD)i, &st) == 0) idx = i;
            if (idx >= 0) Log("[Joystick] Xbox pad %d%s", idx + 1, g_trigOn ? ": triggers read separately, as buttons 31 (left) and 32 (right)" : "");
        }
    }
    g_xpad = idx >= 0;
    g_trigLive = g_xpad && g_trigOn;
    g_trigL = g_trigLive ? st.lt : 0; g_trigR = g_trigLive ? st.rt : 0;
}
static double HoldThrottle(double v)             // v and the result: 0..1 of the axis
{
    static LARGE_INTEGER f = {}, last = {};
    LARGE_INTEGER now; QueryPerformanceCounter(&now);
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    double dt = last.QuadPart ? (double)(now.QuadPart - last.QuadPart) / f.QuadPart : 0;
    last = now;
    if (dt > 0.1) dt = 0.1;
    double d = (v - 0.5) * 2, a = d < 0 ? -d : d;
    if (a > 0.2) g_heldThr += (d < 0 ? -1 : 1) * (a - 0.2) / 0.8 * dt / 1.5;    // full travel in 1.5 seconds
    if (g_heldThr < 0) g_heldThr = 0; if (g_heldThr > 1) g_heldThr = 1;
    return g_heldThr;
}
static bool UseAxis(int k);
static long __stdcall JoyStateWrap(void* dev, DWORD size, void* buf)
{
    typedef long (__stdcall* GetState_t)(void*, DWORD, void*);
    long hr = ((GetState_t)(*(void***)dev)[9])(dev, size, buf);
    if (hr < 0 && size >= 0x110) { memset((void*)g_btnNow, 0, sizeof g_btnNow); g_povNow = 0xFFFFFFFF; }    // v70: unplugged: nothing is held
    if (hr < 0 || size < 0x20 || !buf) return hr;
    LONG* ax = (LONG*)buf;
    for (int i = 0; i < 8; ++i)
    {
        LONG v = ax[i];
        if (!g_axisSeen) { g_axisMin[i] = g_axisMax[i] = v; }
        else
        {
            LONG range = g_axisMax[i] - g_axisMin[i];
            LONG d = v - g_axisNow[i]; if (d < 0) d = -d;
            if (range > 1000 && d > range / 20) g_axisMoved = i;     // a real movement, not noise
            if (v < g_axisMin[i]) g_axisMin[i] = v;
            if (v > g_axisMax[i]) g_axisMax[i] = v;
        }
        g_axisNow[i] = v;
    }
    g_axisSeen = true;
    ReadTriggers(dev);
    LONG src[8]; memcpy(src, ax, sizeof src);
    if (g_trigLive && size >= 0x110)
    {   // v66: pressed from a quarter, let go below a sixth
        static bool down[2] = {};
        const uint8_t t[2] = { g_trigL, g_trigR };
        for (int i = 0; i < 2; ++i)
        {
            down[i] = t[i] >= (down[i] ? 42 : 64);
            if (down[i]) ((uint8_t*)buf + 0x30)[kTrigBtn + i] = 0x80;
        }
    }
    const int ts = AxisLive(0), rs = AxisLive(1), ps = AxisLive(2), ls = AxisLive(3);
    ax[6] = src[ts];
    ax[5] = src[rs];
    if (ps != 1 || ls != 0)                      // v68: pitch and roll from other axes, brought to the range of Y and X
    {
        JoyRanges(dev);
        auto conv = [&](int from, int to) -> LONG {
            if (from == to || (g_rMin[from] == g_rMin[to] && g_rMax[from] == g_rMax[to])) return src[from];
            return (LONG)(g_rMin[to] + (double)(src[from] - g_rMin[from]) * (g_rMax[to] - g_rMin[to]) / (g_rMax[from] - g_rMin[from]) + 0.5);
        };
        ax[1] = conv(ps, 1); ax[0] = conv(ls, 0);
    }
    if (g_invThrottle || g_invRudder || g_invPitch || g_invRoll)
    {
        JoyRanges(dev);
        if (g_invThrottle) ax[6] = g_rMin[ts] + g_rMax[ts] - src[ts];
        if (g_invRudder)   ax[5] = g_rMin[rs] + g_rMax[rs] - src[rs];
        if (g_invPitch)    ax[1] = g_rMin[1] + g_rMax[1] - ax[1];
        if (g_invRoll)     ax[0] = g_rMin[0] + g_rMax[0] - ax[0];
    }
    if (g_trigLive && rs == 2)                   // v66: rudder on the triggers: left trigger = left (Z runs the other way)
    {
        JoyRanges(dev);
        double v = 0.5 + (g_trigR - g_trigL) / 510.0; if (g_invRudder) v = 1 - v;
        ax[5] = g_rMin[2] + (LONG)(v * (g_rMax[2] - g_rMin[2]));
    }
    if (g_thrHold && UseAxis(0))
    {
        JoyRanges(dev);
        const double lo = g_rMin[ts], w = (double)g_rMax[ts] - lo;
        const double v = g_joyLook || (g_padMenu && g_xpad) ? g_heldThr : HoldThrottle((ax[6] - lo) / w);
        ax[6] = (LONG)(lo + v * w);
    }
    if (size >= 0x110)
    {
        const uint8_t* b = (const uint8_t*)buf + 0x30;
        for (int i = 0; i < 128; ++i) g_btnNow[i] = b[i] & 0x80;
        g_povNow = *(const DWORD*)((const uint8_t*)buf + 0x20);
        if (!g_joyLook)
        {   // v67: what was pressed in the menu isn't for the game, not even when the menu closes
            uint8_t* w = (uint8_t*)buf + 0x30;
            for (int i = 0; i < 128; ++i) { if (!g_btnNow[i]) g_btnMute[i] = false; if (g_padMenu || g_btnMute[i]) w[i] = 0; }
            { const int mb = ModBtn(2); if (mb >= 1 && mb <= 128) w[mb - 1] = 0; }             // the pause menu's button is ours
            if (LOWORD(g_povNow) == 0xFFFF) g_povMute = false;
            if (g_padMenu || g_povMute) *(DWORD*)((uint8_t*)buf + 0x20) = 0xFFFFFFFF;
            if (g_padMenu && g_xpad) { JoyRanges(dev); for (int i : { 0, 1, 5 }) ax[i] = (LONG)(((long long)g_rMin[i] + g_rMax[i]) / 2); if (!g_thrHold) ax[6] = (LONG)(((long long)g_rMin[ts] + g_rMax[ts]) / 2); }
        }
    }
    g_joyRead = GetTickCount(); if (!g_joyLook) g_gameRead = g_joyRead;
    return hr;
}
static bool UseAxis(int k)                       // k: 0 throttle, 1 rudder
{
    if (g_useAxis[k] >= 0) return g_useAxis[k] != 0;
    if (AxisSel(k) >= 0) return true;
    uint8_t* prof = *(uint8_t**)VaToLive(0x0058E8F8);
    return prof && *(int*)(prof + (k ? 0xF2C : 0xF1C)) != 0;
}
static void SetUseAxis(int k, bool on)
{
    g_useAxis[k] = on ? 1 : 0;
    IniW(L"Input", k ? L"UseRudder" : L"UseThrottle", on ? L"1" : L"0");
    Log("[Joystick] use stick %s -> %s", k ? "rudder" : "throttle", on ? "on" : "off");
}
// v66b: when a mission loads the game lists the actions the stick can trigger: those with one of the mask's
// axes (action +4: flags) or a stick button (+0xE), first the ones with a modifier (+0x10 key, +0x14 button),
// and without the hat's codes when the hat turns the view. Only listed actions are looked at in flight
// ([0x00B649C0], [0x00B5E9A4] long), so an axis turned on or a button bound during the mission did nothing
// until the next one. JoyListTick makes the same list again when something changed. It first has to make the
// very list the game made; otherwise the game's is left alone.
static const uint32_t kActTable = 0x00567138, kJoyList = 0x00B649C0, kJoyCount = 0x00B5E9A4, kHatActs = 0x00894BAC;
static std::vector<int32_t> JoyListFor(uint32_t mask)
{
    std::vector<int32_t> v;
    const uint8_t* t = (const uint8_t*)VaToLive(kActTable);
    const bool hat = *(const int*)VaToLive(kHatActs) != 0;
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < 512; ++i)
        {
            const uint8_t* e = t + i * 0x58;
            if (!*(const uint16_t*)e) continue;
            const uint8_t btn = e[0xE];
            if (!(*(const uint32_t*)(e + 4) & mask) && !btn) continue;
            const bool mod = *(const uint16_t*)(e + 0x10) || e[0x14];
            if (mod != (pass == 0)) continue;
            if (!hat && btn >= 0x81 && btn <= 0x84) continue;
            v.push_back(i);
        }
    return v;
}
static bool JoyListIs(const std::vector<int32_t>& v)
{
    return *(const int32_t*)VaToLive(kJoyCount) == (int32_t)v.size() && (v.empty() || memcmp((void*)VaToLive(kJoyList), v.data(), v.size() * 4) == 0);
}
static int g_joyList = 0;                         // 0 not looked at in this mission, 1 known, -1 not recognised
static void JoyListCheck(uint32_t mask)          // before our first change in a mission: is the list where and what we think?
{
    if (g_joyList) return;
    g_joyList = JoyListIs(JoyListFor(mask)) ? 1 : -1;
    Log("[Joystick] the game's list of stick actions: %d, %s", *(const int32_t*)VaToLive(kJoyCount), g_joyList > 0 ? "recognised - changes in a mission work at once" : "not as expected - changes count from the next mission");
}
static void JoyListTick(uint32_t mask)
{
    static DWORD next = 0;
    if (g_joyList != 1 || (int)(GetTickCount() - next) < 0) return;
    next = GetTickCount() + 200;
    const std::vector<int32_t> v = JoyListFor(mask);
    if (JoyListIs(v)) return;
    const int was = *(const int32_t*)VaToLive(kJoyCount);
    if (!v.empty()) memcpy((void*)VaToLive(kJoyList), v.data(), v.size() * 4);
    *(int32_t*)VaToLive(kJoyCount) = (int32_t)v.size();
    Log("[Joystick] stick actions listed again: %d -> %d", was, (int)v.size());
}
static void JoyFlightLog()                        // what the game takes from the stick in flight, a few times
{
    static int n = 0; static DWORD next = 0; static int lt = 0, lr = 0;
    if (n >= 16 || (int)(GetTickCount() - next) < 0 || g_ovOpen) return;
    const int t = (int16_t)*(const int32_t*)VaToLive(0x007E9B10), r = (int16_t)*(const int32_t*)VaToLive(0x007E9B14);
    if (abs(t - lt) < 300 && abs(r - lr) < 300) return;
    next = GetTickCount() + 700; ++n; lt = t; lr = r;
    Log("[Joystick] flight gets throttle %d, rudder %d (joystick %s)", t, r, *(const int*)VaToLive(0x00894B94) ? "on" : "off");
}
static void JoyUseTick()                          // every frame
{
    uint8_t* prof = *(uint8_t**)VaToLive(0x0058E8F8);
    if (!prof) return;
    uint32_t* mask = (uint32_t*)VaToLive(kAxisMask);
    static int told = -1;
    static DWORD seen = 0;                        // the held throttle starts in the middle in a new mission, but survives pauses and cutscenes
    if (InMission() || g_ovOpen) seen = GetTickCount();
    else if (GetTickCount() - seen > 4000) g_heldThr = 0.5;
    // v66b: the mission's own list and mask are made while it loads; look once it flies
    static DWORD flying = 0;
    if (!InMission()) { if (!g_ovOpen && GetTickCount() - seen > 4000) { flying = 0; g_joyList = 0; } }
    else if (!flying) { flying = GetTickCount(); if (!flying) flying = 1; }
    const bool ready = InMission() && flying && (int)(GetTickCount() - flying) > 1500 && (*mask & ~0xC000u) == 0xF3000u;
    if (ready) JoyListCheck(*mask);
    for (int k = 0; k < 2; ++k)
    {
        if (g_useAxis[k] < 0 && AxisSel(k) < 0) continue;       // the pilot's own setting
        const int on = UseAxis(k) ? 1 : 0;
        int* set = (int*)(prof + (k ? 0xF2C : 0xF1C));
        if (*set != on) *set = on;
        if (!ready) continue;
        *(int*)VaToLive(k ? 0x00894BA4 : 0x00894B9C) = on;
        const uint32_t bit = k ? 0x8000u : 0x4000u;
        if (((*mask & bit) != 0) != (on != 0)) *mask = on ? *mask | bit : *mask & ~bit;
    }
    if (InMission() && flying && !ready && (int)(GetTickCount() - flying) > 5000 && told != -2)
    { told = -2; Log("[Joystick] the game's axis mask isn't where expected (0x%08X) - throttle / rudder changes count from the next mission", (unsigned)*mask); }
    if (ready) { JoyListTick(*mask); JoyFlightLog(); }
    if (ready)
    {
        const int now = (UseAxis(0) ? 1 : 0) | (UseAxis(1) ? 2 : 0) | (g_thrHold ? 4 : 0);
        if (now != told) { told = now; Log("[Joystick] in flight: throttle %s%s, rudder %s (axis mask 0x%05X)", now & 1 ? "on" : "off", now & 4 ? " (hold)" : "", now & 2 ? "on" : "off", (unsigned)*mask); }
    }
    else if (told != -2 && !InMission()) told = -1;
}
static int AxisFromIni(const wchar_t* key)
{
    std::wstring v = IniStr(L"Input", key, L"");
    for (int i = 0; i < 8; ++i)
    {
        wchar_t w[16]; MultiByteToWideChar(CP_ACP, 0, kAxisNames[i], -1, w, 16);
        if (!_wcsicmp(v.c_str(), w)) return i;
    }
    if (!_wcsicmp(v.c_str(), L"Slider1")) return 6;
    if (!_wcsicmp(v.c_str(), L"Slider2")) return 7;
    return -1;
}
static void SaveAxis(const wchar_t* key, int a)
{
    wchar_t w[16] = L"";
    if (a >= 0 && a < 8) MultiByteToWideChar(CP_ACP, 0, kAxisNames[a], -1, w, 16);
    WritePrivateProfileStringW(L"Input", key, w, g_iniPath.c_str());
}
static void InstallJoyAxes()
{
    g_throttleAxis = AxisFromIni(L"ThrottleAxis");
    g_rudderAxis = AxisFromIni(L"RudderAxis");
    g_pitchAxis = AxisFromIni(L"PitchAxis"); g_rollAxis = AxisFromIni(L"RollAxis");
    {   // v71: who chose axes before this version keeps the sticks as they were
        const int v = IniInt(L"Input", L"FlyLeftStick", -1);
        g_flyLeft = v >= 0 ? v != 0 : g_throttleAxis >= 0 || g_rudderAxis >= 0 || g_pitchAxis >= 0 || g_rollAxis >= 0;
    }
    g_invThrottle = IniInt(L"Input", L"InvertThrottle", 0) != 0;
    for (int k = 0; k < 2; ++k) { int v = IniInt(L"Input", k ? L"UseRudder" : L"UseThrottle", -1); g_useAxis[k] = v < 0 ? -1 : v ? 1 : 0; }
    g_thrHold = IniInt(L"Input", L"ThrottleHold", 0) != 0;
    g_trigOn = IniInt(L"Input", L"TriggerButtons", 1) != 0;
    g_invRudder = IniInt(L"Input", L"InvertRudder", 0) != 0;
    g_invPitch = IniInt(L"Input", L"InvertPitch", 0) != 0;
    g_invRoll = IniInt(L"Input", L"InvertRoll", 0) != 0;
    uintptr_t site = VaToLive(0x004E19B4);
    if (!site || !BytesEqual(site, { 0x8B, 0x10, 0x50, 0xFF, 0x52, 0x24 })) { Log("[Joystick] axis choice: FAILED (unexpected code)"); return; }
    uint8_t code[6] = { 0x50, 0xE8 };
    int32_t rel = (int32_t)((uintptr_t)&JoyStateWrap - (site + 6)); memcpy(code + 2, &rel, 4);
    bool ok = WriteMem(site, code, 6);
    Log("[Joystick] axis choice: %s (throttle: %s%s, rudder: %s%s, pitch%s, roll%s)", ok ? "ok" : "FAILED",
        g_throttleAxis >= 0 ? kAxisNames[g_throttleAxis] : "game's own, Slider 1", g_invThrottle ? " inverted" : "",
        g_rudderAxis >= 0 ? kAxisNames[g_rudderAxis] : "game's own, Rz", g_invRudder ? " inverted" : "",
        g_invPitch ? " inverted" : " normal", g_invRoll ? " inverted" : " normal");
    Log("[Joystick] Xbox pad: fly with the %s stick", g_flyLeft ? "left" : "right");
    if (g_pitchAxis >= 0 || g_rollAxis >= 0) Log("[Joystick] pitch on %s, roll on %s", kAxisNames[AxisLive(2)], kAxisNames[AxisLive(3)]);
}

// v56: key and stick bindings, edited in the pause menu (Options > Controls > Bindings).
// The pilot profile [0x0058E8F8] holds them: count at +0x1084, 0x3C-byte entries at +0x1088:
//   +0x04 action id, +0x08 flags (0x800 = rebindable, 0x20 = hidden), +0x10 key (Windows virtual key),
//   +0x12 modifier key, +0x14/+0x16 mouse, +0x18/+0x19 stick (1..128 = button, 0x81..0x84 = hat up/down/
//   left/right), +0x1A text id of the action's name (0x00487A80 "Text", fallback table 0x0056714D + id*0x58).
// In a mission the game reads a live copy (0x00567138, 0x58 bytes per action id); 0x00408D40 copies the
// profile into it, so a change works at once. 0x004039C0 saves the pilots (c4plyr.sav). The checks are the
// game's: 0x0040A670 (key) / 0x0040A550 (stick) refuse a code a fixed action uses. Assigning mirrors
// 0x00409200 / 0x004093B0 (clear the code from every other action, then set it) without their refresh of the
// main menu's remap screen, which isn't there during a mission.
static uint8_t* ProfEntry(int i)
{
    uint8_t* prof = *(uint8_t**)VaToLive(0x0058E8F8);
    return prof ? prof + 0x1088 + i * 0x3C : nullptr;
}
static int ProfCount()
{
    uint8_t* prof = *(uint8_t**)VaToLive(0x0058E8F8);
    if (!prof) return 0;
    int n = *(int*)(prof + 0x1084);
    return n < 0 || n > 256 ? 0 : n;
}
struct BindRow { int entry; char name[64]; bool alt; int cat; };   // v63: entry -1 = category heading
static std::vector<BindRow> g_bindRows;
static int g_bindScroll = 0, g_bindFocus = 0, g_bindCol = 0;
static volatile int g_bindCapture = 0;               // 0 = none, 1 = waiting for a key, 2 = for a stick button
static int g_bindCapEntry = -1;
static DWORD g_bindCapStart = 0;
static bool g_bindDirty = false;
static char g_bindMsg[96] = "";
static DWORD g_bindMsgTime = 0;
static uint8_t g_capKeyHeld[256], g_capBtnHeld[128];
static bool g_capPovHeld = false;
static std::string g_bindPosText;
static int g_bindVisible = 20;
static void BindMsg(const char* m) { snprintf(g_bindMsg, sizeof g_bindMsg, "%s", m); g_bindMsgTime = GetTickCount(); }

static const char* BindActionName(uint8_t* e)
{
    typedef const char* (__cdecl* Txt_t)(const char*, const char*, const char*);
    int id = *(int*)(e + 4);
    const char* def = id >= 0 && id < 130 ? (const char*)VaToLive(0x0056714D + id * 0x58) : "";
    const char* r = ((Txt_t)VaToLive(0x00487A80))((const char*)VaToLive(0x00560B6C), (const char*)(e + 0x1A), def);
    if (!r || !*r) r = def;
    while (r && *r == '!') ++r;
    return r && *r ? r : "?";
}
static void BindKeyText(uint8_t* e, char* out, size_t n)
{
    if (*(uint16_t*)(e + 0x10) == 0) { snprintf(out, n, "-"); return; }
    char buf[256] = {};
    ((void (__cdecl*)(uint8_t*, char*))VaToLive(0x00408B00))(e, buf);
    buf[sizeof buf - 1] = 0;
    snprintf(out, n, "%s", buf[0] ? buf : "?");
}
static void StickCodeText(int c, char* out, size_t n);
static void BindStickText(uint8_t* e, char* out, size_t n) { StickCodeText(e[0x18], out, n); }
static void VkText(int vk, char* out, size_t n)
{
    if (!vk) { snprintf(out, n, "-"); return; }
    UINT sc = MapVirtualKeyA((UINT)vk, 0);
    LONG lp = (LONG)(sc << 16);
    if (vk == VK_INSERT || vk == VK_DELETE || vk == VK_HOME || vk == VK_END || vk == VK_PRIOR || vk == VK_NEXT ||
        (vk >= VK_LEFT && vk <= VK_DOWN) || vk == VK_DIVIDE || vk == VK_RCONTROL || vk == VK_RMENU) lp |= 1 << 24;
    char b[64] = {};
    if (!GetKeyNameTextA(lp, b, sizeof b) || !b[0]) snprintf(b, sizeof b, "Key %d", vk);
    snprintf(out, n, "%s", b);
}
static void StickCodeText(int c, char* out, size_t n)
{
    static const char* const hat[4] = { "Hat up", "Hat down", "Hat left", "Hat right" };
    if (!c) snprintf(out, n, "-");
    else if (g_xpad && c <= 10)
    {
        static const char* const pad[10] = { "A", "B", "X", "Y", "LB", "RB", "Back", "Start", "L stick", "R stick" };
        snprintf(out, n, "%s", pad[c - 1]);
    }
    else if (g_trigLive && (c == kTrigBtn + 1 || c == kTrigBtn + 2)) snprintf(out, n, "%s", c == kTrigBtn + 1 ? "L trigger" : "R trigger");
    else if (c <= 128) snprintf(out, n, "Button %d", c);
    else if (c >= 0x81 && c <= 0x84) { static const char* const dpad[4] = { "D-pad up", "D-pad down", "D-pad left", "D-pad right" }; snprintf(out, n, "%s", (g_xpad ? dpad : hat)[c - 0x81]); }
    else snprintf(out, n, "Code %d", c);
}
// v63: categories, by the action's ID (entry +4, the index into the live table 0x00567138)
static const char* const kBindCats[] = { "FLIGHT", "WEAPONS", "TARGETING", "WINGMAN", "VIEWS AND CAMERA", "NAVIGATION AND MAP",
                                         "COMMUNICATION", "GENERAL", "MOD" };
// v63: the mod's own keys: rows with entry kModBind0 - k (k = 0 FOV wider, 1 FOV narrower)
static const int kModBind0 = -10;
static void ModBindSave();
static const char* const kModBindName[3] = { "View FOV wider", "View FOV narrower", "Pause menu" };
static int ModBtn(int k);
static bool IsModBind(int entry) { return entry <= kModBind0 && entry > kModBind0 - 3; }
// v63c: by the action's name. The profile entries' +4 isn't the action number for every entry (they all
// landed in GENERAL), the names are what the player sees anyway.
static int BindCategory(const char* name)
{
    char n[96]; size_t k = 0;
    for (; name[k] && k + 1 < sizeof n; ++k) n[k] = (char)tolower((unsigned char)name[k]);
    n[k] = 0;
    auto has = [&](const char* w) { return strstr(n, w) != nullptr; };
    if (has("wingman") || has("wingmen")) return 3;
    if (has("target") || has("lock") || has("handoff")) return 2;
    if (has("map") || has("waypoint") || has("objective") || has("radar") || has("tsd") || has("navigat")) return 5;
    if (has("cannon") || has("rocket") || has("hydra") || has("stinger") || has("hellfire") || has("artillery") || has("weapon") ||
        has("fire") || has("flare") || has("bay") || has("grenade") || has("efam") || has("missile") || has("gun")) return 1;
    if (has("view") || has("camera") || has("look") || has("hud") || has("zoom")) return 4;
    if (has("chat") || has("message") || has("talk") || has("player") || has("command") || has("radio")) return 6;
    if (has("pitch") || has("turn") || has("strafe") || has("collective") || has("altitude") || has("rudder") || has("engine") ||
        has("gear") || has("jump") || has("throttle") || has("climb") || has("descend") || has("hover") || has("roll") ||
        has("forward") || has("backward") || has("speed") || has("nose")) return 0;
    return 7;
}
static void BuildBindRows()
{
    g_bindRows.clear();
    int n = ProfCount();
    std::vector<BindRow> rows;
    for (int i = 0; i < n; ++i)
    {
        uint8_t* e = ProfEntry(i);
        uint32_t f = *(uint32_t*)(e + 8);
        if (!(f & 0x800) || (f & 0x20)) continue;
        BindRow r; r.entry = i; r.alt = false;
        snprintf(r.name, sizeof r.name, "%s", BindActionName(e));
        r.cat = BindCategory(r.name);
        rows.push_back(r);
    }
    std::stable_sort(rows.begin(), rows.end(), [](const BindRow& a, const BindRow& b)
                     { return a.cat != b.cat ? a.cat < b.cat : _stricmp(a.name, b.name) < 0; });
    // v57: the game gives some actions a second entry (a second key): shown as "alternate" under the first
    for (size_t k = 1; k < rows.size(); ++k)
        rows[k].alt = rows[k].cat == rows[k - 1].cat && !_stricmp(rows[k].name, rows[k - 1].name);
    int cat = -1;
    for (const BindRow& r : rows)
    {
        if (r.cat != cat)
        {   // a heading row before each category
            cat = r.cat;
            BindRow h; h.entry = -1; h.alt = false; h.cat = cat;
            snprintf(h.name, sizeof h.name, "%s", kBindCats[cat]);
            g_bindRows.push_back(h);
        }
        g_bindRows.push_back(r);
    }
    {
        BindRow h; h.entry = -1; h.alt = false; h.cat = 8; snprintf(h.name, sizeof h.name, "%s", kBindCats[8]);
        g_bindRows.push_back(h);
        for (int k = 0; k < 3; ++k)
        {
            BindRow r; r.entry = kModBind0 - k; r.alt = false; r.cat = 8; snprintf(r.name, sizeof r.name, "%s", kModBindName[k]);
            g_bindRows.push_back(r);
        }
    }
    if (g_bindFocus >= (int)g_bindRows.size()) g_bindFocus = -1;
}
static void BindApplyLive() { ((void (__cdecl*)())VaToLive(0x00408D40))(); g_bindDirty = true; }

// v61: "Reset to default". The game's default controls are the live table as built into c4.exe (0x0040A304
// makes a new pilot's table from it). We copy that table when the mod starts, before any pilot is loaded
// into it, and write its keys and stick codes back into the pilot's entries (same fields as 0x00408D80).
static std::vector<uint8_t> g_bindDefaults;
static void SnapshotBindDefaults()
{
    uintptr_t live = VaToLive(0x00567138);
    if (!live || !g_bindDefaults.empty()) return;
    g_bindDefaults.assign((const uint8_t*)live, (const uint8_t*)live + 0x200 * 0x58);
    uint8_t* prof = *(uint8_t**)VaToLive(0x0058E8F8);
    Log("[Bindings] game's default controls noted%s", prof ? " (a pilot was already loaded - defaults may be his)" : "");
}
// v67: the pause menu's button: the player's choice, or Start on an Xbox pad unless an action has it
static int ModBtn(int k)
{
    if (g_modBtn[k] >= 0) return g_modBtn[k];
    if (k != 2 || !g_xpad) return 0;
    for (int i = 0, n = ProfCount(); i < n; ++i) if (ProfEntry(i)[0x18] == 8) return 0;
    return g_modBtn[0] == 8 || g_modBtn[1] == 8 ? 0 : 8;
}
// v67: default buttons for an Xbox pad. The game's own defaults know nine buttons and the hat (A fire, B target
// lock, X next weapon, Y break lock, LB look lock, left stick pause); these use all of the pad. By the names in
// the pilot's entries (+0x1A). Used by "Reset to default", and once for a pilot who still has the game's.
struct PadBind { const char* act; uint8_t code; };
static const PadBind kPadLayout[] = {             // v71b: views and gear on the D-pad
    { "attack_1", 32 }, { "locktarget", 31 }, { "move_jump", 1 }, { "lockbreak_alt", 2 }, { "cycleweaponN", 3 }, { "cycleweaponP", 4 },
    { "viewlookturnlock", 5 }, { "flare", 6 }, { "Objectives", 7 }, { "bayDoors", 9 }, { "8releaseefams", 10 },
    { "viewcockpit", 0x81 }, { "gear", 0x82 }, { "view1st", 0x83 }, { "viewchase", 0x84 } };
// what a pilot has who never changed his buttons: the game's own, or one of this mod's earlier layouts
static const PadBind kPadGame[] = {
    { "attack_1", 1 }, { "locktarget", 2 }, { "cycleweaponN", 3 }, { "lockbreak_alt", 4 }, { "viewlookturnlock", 5 }, { "pause", 9 },
    { "collective_inc", 0x81 }, { "collective_dec", 0x82 }, { "turn_left", 0x83 }, { "turn_right", 0x84 } };
#define PAD_OLD { "attack_1", 32 }, { "locktarget", 31 }, { "move_jump", 1 }, { "lockbreak_alt", 2 }, { "cycleweaponN", 3 }, { "cycleweaponP", 4 }, \
    { "viewlookturnlock", 5 }, { "flare", 6 }, { "Objectives", 7 }, { "viewcockpit", 9 }, { "viewchase", 10 }
static const PadBind kPad67[] = { PAD_OLD, { "collective_inc", 0x81 }, { "collective_dec", 0x82 }, { "turn_left", 0x83 }, { "turn_right", 0x84 } };
static const PadBind kPad68[] = { PAD_OLD, { "gear", 0x81 }, { "bayDoors", 0x82 }, { "radarout", 0x83 }, { "radarin", 0x84 } };
static void BindApplyLive();
static int EntryOf(const char* act) { for (int i = 0, n = ProfCount(); i < n; ++i) if (strncmp((const char*)ProfEntry(i) + 0x1A, act, 0x22) == 0) return i; return -1; }
static bool PadLayout()
{
    const int n = ProfCount(); int done = 0;
    int at[sizeof kPadLayout / sizeof kPadLayout[0]];
    for (size_t k = 0; k < sizeof at / sizeof at[0]; ++k)
        if ((at[k] = EntryOf(kPadLayout[k].act)) < 0) { Log("[Bindings] pad defaults: \"%s\" isn't there - left as it is", kPadLayout[k].act); return false; }
    for (int i = 0; i < n; ++i) if (!(*(uint32_t*)(ProfEntry(i) + 8) & 0x20)) ProfEntry(i)[0x18] = ProfEntry(i)[0x19] = 0;
    for (size_t k = 0; k < sizeof at / sizeof at[0]; ++k) { ProfEntry(at[k])[0x18] = kPadLayout[k].code; ++done; }
    BindApplyLive();
    Log("[Bindings] %d actions on the pad's buttons (the mod's defaults for Xbox pads)", done);
    return true;
}
// v71b: the game's pilot setting "Turn with Joystick (Disable Joystick Strafe)" (+0xF60, on for new pilots) gives the
// stick's X axis (flag 0x1000) to the rudder action (id 0x10B) instead of strafe (0x10D). With turning on an axis of
// its own both sticks turned and none rolled. The same change as the game's Fantail option makes (0x00409670 in c4lan).
static bool RollOnStick()
{
    uint8_t* prof = *(uint8_t**)VaToLive(0x0058E8F8);
    const int ru = EntryOf("rudder"), st = EntryOf("strafe");
    if (!prof || !g_xpad || !UseAxis(1) || ru < 0 || st < 0) return false;
    uint32_t& fr = *(uint32_t*)(ProfEntry(ru) + 8); uint32_t& fs = *(uint32_t*)(ProfEntry(st) + 8);
    if (*(int*)(prof + 0xF60) == 0 && !(fr & 0x1000) && (fs & 0x1000)) return false;
    *(int*)(prof + 0xF60) = 0; fr &= ~0x1000u; fs |= 0x1000u;
    BindApplyLive();
    Log("[Joystick] the roll axis rolls now (the game's \"Turn with Joystick\" is off for this pilot)");
    return true;
}
static void PadLayoutNote(const uint8_t* prof) { char nm[33] = {}; memcpy(nm, prof + 4, 32); if (nm[0]) IniW(L"PadLayout", Widen(nm).c_str(), L"3"); }
static bool PadIs(const PadBind* l, size_t cnt, bool pauseFree)     // exactly these buttons, by the actions' names
{
    for (int i = 0, n = ProfCount(); i < n; ++i)
    {
        const char* act = (const char*)ProfEntry(i) + 0x1A; const uint8_t has = ProfEntry(i)[0x18]; uint8_t want = 0;
        for (size_t k = 0; k < cnt; ++k) if (strncmp(act, l[k].act, 0x22) == 0) want = l[k].code;
        if (pauseFree && strncmp(act, "pause", 0x22) == 0 && has == 8) continue;       // Start put there by hand
        if (has != want || ProfEntry(i)[0x19]) return false;
    }
    return true;
}
static void PadLayoutOnce()                       // in a mission, once per pilot who hasn't changed his stick buttons
{
    static uint8_t* seen = nullptr; static char seenName[33] = "";
    uint8_t* prof = *(uint8_t**)VaToLive(0x0058E8F8);
    if (!g_trigLive || !prof || ProfCount() <= 0) return;
    char nm[33] = {}; memcpy(nm, prof + 4, 32);
    if (prof == seen && !strcmp(nm, seenName)) return;             // the same place can hold another pilot
    seen = prof; memcpy(seenName, nm, sizeof seenName);
    if (nm[0] && IniInt(L"PadLayout", Widen(nm).c_str(), 0) >= 3) { Log("[Bindings] pad buttons: this pilot has been set up before"); return; }
    RollOnStick();
    const bool old = PadIs(kPad67, sizeof kPad67 / sizeof kPad67[0], true) || PadIs(kPad68, sizeof kPad68 / sizeof kPad68[0], true);
    if (old || PadIs(kPadGame, sizeof kPadGame / sizeof kPadGame[0], false))
    {
        const int pa = EntryOf("pause"); const bool start = old && pa >= 0 && ProfEntry(pa)[0x18] == 8;
        if (PadLayout() && start) { ProfEntry(pa)[0x18] = 8; BindApplyLive(); }
    }
    else
    {
        std::string l; for (int i = 0, n = ProfCount(); i < n; ++i) if (ProfEntry(i)[0x18]) { char b[60]; snprintf(b, sizeof b, " %.34s=%d", (const char*)ProfEntry(i) + 0x1A, ProfEntry(i)[0x18]); l += b; }
        Log("[Bindings] pad buttons left alone, the pilot has his own:%s", l.empty() ? " none" : l.c_str());
    }
    PadLayoutNote(prof);
}
static bool BindResetDefaults()
{   // v63: exactly what Options > Remap > "Use Defaults" does (Key_default, 0x0040A3E0): copy every entry
    // except hidden ones (flag 0x20) from the game's default table 0x00FCFFA0 (0x3C bytes an entry, built
    // by 0x0040A304), then the live table is refreshed
    uint8_t* prof = *(uint8_t**)VaToLive(0x0058E8F8);
    const uint8_t* def = (const uint8_t*)VaToLive(0x00FCFFA0);
    if (!prof || !def) return false;
    int n = ProfCount(), done = 0;
    for (int i = 0; i < n; ++i)
    {
        uint8_t* e = ProfEntry(i);
        const uint8_t* d = def + (size_t)i * 0x3C;
        uint32_t fl = *(const uint32_t*)(d + 8);
        if (!e || (fl & 0x20)) continue;
        *(uint32_t*)(e + 0x08) = fl;
        *(uint32_t*)(e + 0x0C) = *(const uint32_t*)(d + 0x0C);
        memcpy(e + 0x10, d + 0x10, 8);                // key, modifier, mouse x2
        e[0x18] = d[0x18]; e[0x19] = d[0x19];          // stick codes
        ++done;
    }
    BindApplyLive();
    g_modKey[0] = VK_ADD; g_modKey[1] = VK_SUBTRACT; g_modBtn[0] = g_modBtn[1] = 0; g_modKey[2] = 0; g_modBtn[2] = -1; ModBindSave();
    if (g_trigLive && PadLayout()) { RollOnStick(); PadLayoutNote(prof); }
    Log("[Bindings] %d actions reset to the game's defaults (as Options > Remap > Use Defaults)", done);
    return done > 0;
}
static void BindSetKey(int entry, int vk)
{
    int n = ProfCount();
    if (entry < 0 || entry >= n) return;
    if (vk)
        for (int i = 0; i < n; ++i)
        {
            uint8_t* e = ProfEntry(i);
            if (*(uint16_t*)(e + 0x12) == vk) *(uint16_t*)(e + 0x12) = 0;
            if (*(uint16_t*)(e + 0x10) == vk) *(uint16_t*)(e + 0x10) = 0;
        }
    *(uint16_t*)(ProfEntry(entry) + 0x10) = (uint16_t)vk;
    BindApplyLive();
}
static void BindSetStick(int entry, int code)
{
    int n = ProfCount();
    if (entry < 0 || entry >= n) return;
    if (code)
        for (int i = 0; i < n; ++i)
        {
            uint8_t* e = ProfEntry(i);
            if (e[0x19] == code) e[0x19] = 0;
            if (e[0x18] == code) e[0x18] = 0;
        }
    ProfEntry(entry)[0x18] = (uint8_t)code;
    BindApplyLive();
}
static void ModBindSave()
{
    IniWInt(L"Keys", L"FovWider", g_modKey[0]); IniWInt(L"Keys", L"FovNarrower", g_modKey[1]);
    IniWInt(L"Keys", L"PauseMenu", g_modKey[2]); IniWInt(L"Keys", L"PauseMenuStick", g_modBtn[2]);
    IniWInt(L"Keys", L"FovWiderStick", g_modBtn[0]); IniWInt(L"Keys", L"FovNarrowerStick", g_modBtn[1]);
}
static void BindStartCapture(int entry, int kind)
{
    if (!IsModBind(entry) && (entry < 0 || entry >= ProfCount())) return;
    g_bindCapEntry = entry; g_bindCapStart = GetTickCount();
    for (int vk = 0; vk < 256; ++vk) g_capKeyHeld[vk] = (GetAsyncKeyState(vk) & 0x8000) ? 1 : 0;
    for (int b = 0; b < 128; ++b) g_capBtnHeld[b] = g_btnNow[b] ? 1 : 0;
    g_capPovHeld = LOWORD(g_povNow) != 0xFFFF;
    g_bindCapture = kind;
    g_bindMsg[0] = 0;
}
// on the render thread, every frame while the menu is open
static void BindTick(int ovKeyVk)
{
    if (!g_bindCapture) return;
    if (GetTickCount() - g_bindCapStart > 10000) { g_bindCapture = 0; BindMsg("Nothing pressed - binding unchanged"); return; }
    bool modRow = IsModBind(g_bindCapEntry);
    int mk = kModBind0 - g_bindCapEntry;
    uint8_t* e = modRow ? nullptr : ProfEntry(g_bindCapEntry);
    if (!e && !modRow) { g_bindCapture = 0; return; }
    char act[64]; snprintf(act, sizeof act, "%s", modRow ? kModBindName[mk] : BindActionName(e));
    if (g_bindCapture == 1)
    {
        int found = 0;
        for (int vk = 0x08; vk <= 0xFE && !found; ++vk)
        {
            if (vk == VK_ESCAPE || vk == ovKeyVk || (vk >= 0xA0 && vk <= 0xA5)) continue;   // L/R Shift/Ctrl/Alt: the plain ones count
            bool d = (GetAsyncKeyState(vk) & 0x8000) != 0;
            if (!d) g_capKeyHeld[vk] = 0;
            else if (!g_capKeyHeld[vk]) found = vk;
        }
        if (!found) return;
        g_bindCapture = 0;
        if (!((int (__cdecl*)(int))VaToLive(0x0040A670))(found)) { BindMsg("That key belongs to a fixed control"); return; }
        if (modRow)
        {
            for (int& q : g_modKey) if (q == found) q = 0; g_modKey[mk] = found;
            ModBindSave();
            char t[64]; VkText(found, t, sizeof t);
            char m[96]; snprintf(m, sizeof m, "%s: %s", act, t); BindMsg(m);
            Log("[Bindings] %s -> key 0x%02X (%s)", act, found, t);
            return;
        }
        BindSetKey(g_bindCapEntry, found);
        char t[64]; BindKeyText(e, t, sizeof t);
        char m[96]; snprintf(m, sizeof m, "%s: %s", act, t); BindMsg(m);
        Log("[Bindings] %s -> key 0x%02X (%s)", act, found, t);
    }
    else
    {
        int code = 0;
        for (int b = 0; b < 128 && !code; ++b)
        {
            if (!g_btnNow[b]) g_capBtnHeld[b] = 0;
            else if (!g_capBtnHeld[b]) code = b + 1;
        }
        DWORD pov = g_povNow;
        bool centred = LOWORD(pov) == 0xFFFF;
        if (centred) g_capPovHeld = false;
        else if (!code && !g_capPovHeld)
        {
            DWORD a = pov % 36000;
            code = (a >= 31500 || a < 4500) ? 0x81 : a < 13500 ? 0x84 : a < 22500 ? 0x82 : 0x83;
        }
        if (!code) return;
        g_bindCapture = 0;
        if (!((int (__cdecl*)(int))VaToLive(0x0040A550))(code)) { BindMsg("That button belongs to a fixed control"); return; }
        if (modRow)
        {
            if (mk != 2 && ModBtn(2) == code) g_modBtn[2] = 0; for (int& q : g_modBtn) if (q == code) q = 0; g_modBtn[mk] = code;
            ModBindSave();
            char t[32]; StickCodeText(code, t, sizeof t);
            char m[96]; snprintf(m, sizeof m, "%s: %s", act, t); BindMsg(m);
            Log("[Bindings] %s -> stick code %d (%s)", act, code, t);
            return;
        }
        BindSetStick(g_bindCapEntry, code);
        char t[32]; BindStickText(e, t, sizeof t);
        char m[96]; snprintf(m, sizeof m, "%s: %s", act, t); BindMsg(m);
        Log("[Bindings] %s -> stick code %d (%s)", act, code, t);
    }
}
// v57: the game's own "joystick on" (profile +0xF14, Quick Setup) setting. At mission start the game copies it
// (0x004040D8): [0x00894B94] = joystick on, [0x00894BB8] = joystick on and force feedback on (+0xF20; until v65
// taken for the throttle switch, which is +0xF1C). Both copies are written too, so a change works at once.
static bool StickSetting(int off)
{
    uint8_t* prof = *(uint8_t**)VaToLive(0x0058E8F8);
    return prof && *(int*)(prof + off) != 0;
}
static void SetStickSetting(int off, bool on)
{
    uint8_t* prof = *(uint8_t**)VaToLive(0x0058E8F8);
    if (!prof) return;
    *(int*)(prof + off) = on ? 1 : 0;
    bool stick = *(int*)(prof + 0xF14) != 0, thr = *(int*)(prof + 0xF20) != 0;
    *(int*)VaToLive(0x00894B94) = stick ? 1 : 0;
    *(int*)VaToLive(0x00894BB8) = stick && thr ? 1 : 0;
    g_bindDirty = true;                                  // saved with the pilot, like the bindings
    Log("[Joystick] %s -> %s", off == 0xF14 ? "use flight stick" : "force feedback", on ? "on" : "off");
}

static void BindSaveIfDirty()
{
    if (!g_bindDirty) return;
    g_bindDirty = false;
    ((void (__cdecl*)())VaToLive(0x004039C0))();
    Log("[Bindings] pilot profile saved");
}

static void InstallJoystickPick()
{
    bool ok = RedirectCall(0x004E1C6C, 0x004E1BE0, (void*)&PickJoystick);
    Log("[Joystick] choose the stick instead of the first controller listed: %s", ok ? "ok" : "FAILED");
    InstallJoyAxes();
}

// v60: "Extra" shadows: the shadow picture (one 256x256 render target, redrawn per helicopter) made bigger
static bool g_shadowHook = false;      // the target's creation is hooked
static bool g_shadowExtra = false;     // chosen (applies when a mission loads)
static bool g_shadowExtraLoaded = false;
static int  g_shadowRes = 1024;        // size for Extra
static int  g_shadowScale = 1;         // current target size / 256
static IDirect3DSurface8* g_shadowSurf = nullptr;
static IDirect3DTexture8* g_shadowTex = nullptr;
static uint8_t* g_shadowObj = nullptr;             // the game's target object; its texture is at +8
static bool g_shadowAgain = false;                 // v63l: the device was reset and the game made the texture again
static volatile bool g_shadowCapture = false;
enum { OV_VIEW, OV_HAZE, OV_LOD, OV_ANISO, OV_TRI, OV_SHARP, OV_HUD, OV_TERRAIN, OV_OBJDET, OV_TEXQ, OV_WATER, OV_SHADOW, OV_PART, OV_FPSMENU, OV_FPSGAME, OV_MOUSE, OV_STICK, OV_ASPECT,
       OV_HDART, OV_HDFONT, OV_MFDRES, OV_GAUGES, OV_REFL, OV_MENU43, OV_PAPERDOLL, OV_GRASS, OV_FOV, OV_MOUSESENS, OV_MAPICON, OV_FLIRLOD, OV_FOV3, OV_CAMH, OV_RELIEF, OV_RES, OV_ASPLIVE, OV_AIMLOW, OV_CENTER, OV_STINGER, OV_HUDOP, OV_RETOP, OV_COUNT };
static const int OV_MENU_COUNT = OV_STICK + 1;    // the flight stick is on the Controls page; v63l: resolution and aspect ratio too
// v50: the Esc menu's graphics page lists the settings in groups; rows, keyboard focus and clicks all use the
// position in this list, and RunSettingChange turns it back into the setting
static const int kGfxOrder[OV_MENU_COUNT] = { OV_RES, OV_ASPLIVE, OV_HUD, OV_FPSMENU, OV_FPSGAME,
                                              OV_VIEW, OV_HAZE, OV_LOD,
                                              OV_TEXQ, OV_ANISO, OV_TRI, OV_SHARP,
                                              OV_TERRAIN, OV_OBJDET, OV_WATER, OV_SHADOW, OV_PART };
static const struct { const char* name; int count; } kGfxGroups[] = { { "DISPLAY", 5 }, { "VIEW", 3 }, { "TEXTURES", 4 }, { "DETAIL", 5 } };
// v61: the pause menu's MOD page (and Options > Mod in the main menu)
static const int kModOrder[] = { OV_HDART, OV_MFDRES, OV_HDFONT, OV_REFL, OV_MENU43, OV_PAPERDOLL, OV_FLIRLOD, OV_CENTER,
                                 OV_FOV, OV_FOV3, OV_CAMH, OV_HUDOP, OV_RETOP, OV_MAPICON, OV_RELIEF, OV_AIMLOW, OV_MOUSE, OV_STINGER };
static const int kModFirstView = 8;     // v63: second section of the pause menu's MOD page
static const int kModCount = (int)(sizeof kModOrder / sizeof kModOrder[0]);
static const char* const kOvNames[OV_COUNT] = { "View distance", "Haze distance", "Object LOD", "Anisotropic filtering", "Trilinear filtering",
    "Texture sharpness", "HUD layout", "Terrain detail", "Object detail", "Texture quality", "Water quality", "Shadows", "Particles", "Menu FPS limit", "In-game FPS limit", "Clamp mouse to window", "Flight stick", "Aspect ratio",
    "HD HUD", "HD main menu fonts", "HD MFD", "Live MFD gauges", "HD water reflections", "4:3 centred menus",
    "Paperdoll", "Grass distance", "Cockpit FOV", "Mouse sensitivity", "Map icon size", "FLIR model fix", "Third person FOV", "Third person height", "Map height colours", "Resolution", "Aspect ratio", "Cockpit cursor limit", "Centred HUD text", "AI Stinger tracking", "HUD opacity", "Reticle opacity" };
static const char* const kLblMult[]  = { "1x", "2x", "3x", "4x", "Unlimited" };
static const char* const kLblHaze[]  = { "Auto", "1x", "2x", "3x", "4x" };
static const char* const kLblAniso[] = { "Off", "2x", "4x", "8x", "16x" };
static const char* const kLblOnOff[] = { "Off", "On" };
static const char* const kLblSharp[] = { "Soft", "Game default", "Sharp", "Sharper" };
static const char* const kLblHud[]   = { "Stretched", "Pinned to edges", "Centered 4:3" };
static const char* const kLblLMH[]   = { "Low", "Normal", "High" };
static const char* const kLblHML[]   = { "High", "Normal", "Low" };
static const char* const kLblOLH[]   = { "Off", "Normal", "High" };
// FPS limits (v32). The game's frame loop (0x0048CC51) waits until at least 16 ms have passed when
// [0x0058E7DC] (front end) is set: the menus run at ~64 fps (GetTickCount steps). Missions are uncapped.
static const char* const kLblFpsMenu[] = { "Default (64)", "30", "60", "120", "144", "240", "Unlimited" };
static const int kFpsMenu[] = { 0, 30, 60, 120, 144, 240, 0 };
static const char* const kLblFpsGame[] = { "Unlimited", "30", "60", "120", "144", "165", "240" };
static const int kFpsGame[] = { 0, 30, 60, 120, 144, 165, 240 };
static int g_fpsMenuIdx = 0, g_fpsGameIdx = 0;
static void ApplyMenuCap()
{
    uintptr_t site = VaToLive(0x0048CCB6);
    static const uint8_t orig[5] = { 0xA1, 0xDC, 0xE7, 0x58, 0x00 }, off[5] = { 0x33, 0xC0, 0x90, 0x90, 0x90 };
    if (!site || (!BytesEqual(site, std::vector<uint8_t>(orig, orig + 5)) && !BytesEqual(site, std::vector<uint8_t>(off, off + 5)))) return;
    WriteMem(site, g_fpsMenuIdx == 0 ? orig : off, 5);
}
static int g_waterLoaded = -1, g_waterLast = -1, g_shadowLoaded = -1, g_shadowLast = -1;

static int32_t* GV(uintptr_t va) { return (int32_t*)VaToLive(va); }
static int Clamp3(int v) { return v < 0 ? 0 : v > 2 ? 2 : v; }

static void LiveLabels(int item, const char* const** labels, int* count);     // v63l: resolution in the pause menu
static int  LiveIndex(int item);
static bool LiveSet(int item, int idx);
static void OvLabels(int item, const char* const** labels, int* count)
{
    switch (item)
    {
    case OV_VIEW: case OV_LOD: *labels = kLblMult;  *count = 5; break;
    case OV_HAZE:              *labels = kLblHaze;  *count = 5; break;
    case OV_ANISO:             *labels = kLblAniso; *count = 5; break;
    case OV_TRI:               *labels = kLblOnOff; *count = 2; break;
    case OV_SHARP:             *labels = kLblSharp; *count = 4; break;
    case OV_HUD:               *labels = kLblHud;   *count = 3; break;
    case OV_TEXQ:              *labels = kLblHML;   *count = 3; break;
    case OV_TERRAIN:           { static const char* const t[5] = { "Low", "Normal", "High", "Ultra", "Extreme" };
                                 *labels = t; *count = g_realTerrainDetail ? 5 : 3; break; }
    case OV_SHADOW:            { static const char* const t[4] = { "Off", "Normal", "High", "Extra" };
                                 *labels = t; *count = g_shadowHook ? 4 : 3; break; }
    case OV_FPSMENU:           *labels = kLblFpsMenu; *count = 7; break;
    case OV_FPSGAME:           *labels = kLblFpsGame; *count = 7; break;
    case OV_MOUSE:             *labels = kLblOnOff; *count = 2; break;
    case OV_HDART: case OV_HDFONT: case OV_MFDRES: case OV_GAUGES: case OV_REFL: case OV_MENU43: case OV_FLIRLOD: case OV_RELIEF: case OV_CENTER:
                               *labels = kLblOnOff; *count = 2; break;
    case OV_PAPERDOLL:         { static const char* const t[2] = { "1", "2" }; *labels = t; *count = 2; break; }
    case OV_GRASS:             { static const char* const t[4] = { "1x", "1.5x", "2x", "3x" }; *labels = t; *count = 4; break; }
    case OV_FOV: case OV_FOV3: *labels = FovLabels(); *count = kFovCount; break;
    case OV_STINGER:           { static const char* const t[4] = { "Default (120)", "Reduced (60)", "Fair (25)", "Original (10)" }; *labels = t; *count = 4; break; }
    case OV_HUDOP: case OV_RETOP: { static const char* const t[11] = { "0% (hidden)", "10%", "20%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%" }; *labels = t; *count = 11; break; }
    case OV_AIMLOW:            { static const char* const t[2] = { "Default", "Full screen" }; *labels = t; *count = 2; break; }
    case OV_CAMH:              *labels = CamHeightLabels(); *count = kCamHCount; break;
    case OV_MOUSESENS:         *labels = SensLabels(); *count = kSensCount; break;
    case OV_MAPICON:           { static const char* const t[4] = { "0.5x", "0.75x", "1x", "1.25x" }; *labels = t; *count = 4; break; }
    case OV_ASPECT:            { static const char* const a[4] = { "Auto", "4:3", "16:9", "21:9" }; *labels = a; *count = 4; break; }
    case OV_RES: case OV_ASPLIVE: LiveLabels(item, labels, count); break;
    case OV_STICK:             if (g_joyCount > 0) { *labels = g_joyLabels; *count = g_joyCount; }
                               else { static const char* const n[1] = { "None found" }; *labels = n; *count = 1; } break;
    default:                   *labels = kLblLMH;   *count = 3; break;
    }
}

static int OvGet(int item)
{
    switch (item)
    {
    case OV_VIEW:    return ViewIndex();
    case OV_HAZE:    return HazeIndex();
    case OV_LOD:     return LodIndex();
    case OV_ANISO:   return g_aniso >= 16 ? 4 : g_aniso >= 8 ? 3 : g_aniso >= 4 ? 2 : g_aniso >= 2 ? 1 : 0;
    case OV_TRI:     return g_trilinear ? 1 : 0;
    case OV_SHARP:   return !g_biasSet ? 1 : g_lodBias >= -0.1f ? 0 : g_lodBias >= -0.75f ? 2 : 3;
    case OV_HUD:     return g_hudMode;
    case OV_TERRAIN: { int t = Clamp3(*GV(0x00FE5074)); return t == 2 && g_realTerrainDetail ? 2 + g_terrainExtra : t; }
    case OV_OBJDET:  return Clamp3(*GV(0x00FE5078));
    case OV_TEXQ:    return Clamp3(*GV(0x00FE507C));
    case OV_WATER:   return Clamp3(*GV(0x00FE5080) - 1);
    case OV_SHADOW:  { int v = Clamp3(*GV(0x00FE5084)); return v == 2 && g_shadowHook && g_shadowExtra ? 3 : v; }
    case OV_PART:    return Clamp3(*GV(0x00FE5088));
    case OV_FPSMENU: return g_fpsMenuIdx;
    case OV_FPSGAME: return g_fpsGameIdx;
    case OV_MOUSE:   return g_clipMouse ? 1 : 0;
    case OV_ASPECT:  return g_aspectSel;
    case OV_RES: case OV_ASPLIVE: return LiveIndex(item);
    case OV_STICK:   return g_joyCount > 0 ? JoyIndexNow() : 0;
    case OV_HDART: case OV_HDFONT: case OV_MFDRES: case OV_GAUGES: case OV_REFL: case OV_MENU43: case OV_PAPERDOLL: case OV_FLIRLOD: return ModGet(item);
    case OV_GRASS: case OV_FOV: case OV_FOV3: case OV_CAMH: case OV_RELIEF: case OV_AIMLOW: case OV_CENTER: case OV_STINGER: case OV_HUDOP: case OV_RETOP: case OV_MOUSESENS: case OV_MAPICON: return ExtraGet(item);
    }
    return 0;
}

// v63i: is a graphics setting at its highest? (only settings that have one: not the haze, HUD, FPS limits...)
static bool OvIsMax(int item)
{
    switch (item)
    {
    case OV_TEXQ: return OvGet(item) == 0;                               // High comes first here
    case OV_VIEW: case OV_LOD: case OV_ANISO: case OV_TRI: case OV_TERRAIN:
    case OV_OBJDET: case OV_WATER: case OV_SHADOW: case OV_PART:
    { const char* const* l; int c; OvLabels(item, &l, &c); return OvGet(item) == c - 1; }
    }
    return false;
}
static const char* OvNote(int item)
{
    if (item >= OV_GRASS) return nullptr;                 // v63: immediate (FLIR LOD fix too)
    if (item >= OV_HDART) return ModNote(item);
    if (item == OV_TEXQ && *GV(0x00FE507C) != *GV(0x00894B5C)) return "next mission";
    if (item == OV_WATER && *GV(0x00FE5080) != *GV(0x00894B60)) return "next mission";
    if (item == OV_SHADOW && (*GV(0x00FE5084) != *GV(0x00894B64) || g_shadowExtra != g_shadowExtraLoaded)) return "next mission";
    return nullptr;
}

static void IniW(const wchar_t* sec, const wchar_t* key, const wchar_t* val) { WritePrivateProfileStringW(sec, key, val, g_iniPath.c_str()); }

static void ApplyFiltersNow()
{
    if (!g_dev || !g_realSetTSS) return;
    float bias = g_biasSet ? g_lodBias : -0.25f;
    DWORD b; memcpy(&b, &bias, 4);
    for (DWORD st = 0; st < 4; ++st)
    {
        if (g_aniso > 1)
        {
            g_realSetTSS(g_dev, st, TSS_MAXANISOTROPY, (DWORD)g_aniso);
            g_realSetTSS(g_dev, st, TSS_MINFILTER, TEXF_ANISOTROPIC);
            g_realSetTSS(g_dev, st, TSS_MAGFILTER, TEXF_ANISOTROPIC);
        }
        else
        {
            g_realSetTSS(g_dev, st, TSS_MAXANISOTROPY, 1);
            g_realSetTSS(g_dev, st, TSS_MINFILTER, TEXF_LINEAR);
            g_realSetTSS(g_dev, st, TSS_MAGFILTER, TEXF_LINEAR);
        }
        g_realSetTSS(g_dev, st, TSS_MIPFILTER, g_trilinear ? TEXF_LINEAR : 1);
        g_realSetTSS(g_dev, st, TSS_MIPMAPLODBIAS, b);
    }
}

typedef void (__cdecl* LoadHudFonts_t)(int);

static void ApplyTerrainDetail(int td)
{
    int shadows = *GV(0x00894B64) != 0;
    int mode = 0;
    if (*GV(0x00894B74)) mode = td == 1 ? 1 : td == 2 ? 2 : 0;
    ((TerrainDetail_t)VaToLive(0x004D4000))((td + 1) * 0.33f, td >= 2, shadows, mode);
}

// water/shadows: lowering is always safe; raising only up to what the current mission loaded with
static void SetLimited(int value, uintptr_t gameVa, int& loaded, int& last)
{
    if (!InMission()) { *GV(gameVa) = value; loaded = last = value; return; }   // v61: menus: the next mission loads it
    int cur = *GV(gameVa);
    if (cur != last) loaded = cur;          // a mission (re)loaded the value since we last wrote it
    if (value <= loaded) { *GV(gameVa) = value; last = value; }
    else last = cur;
}

static void OvSet(int item, int idx)
{
    wchar_t buf[32];
    switch (item)
    {
    case OV_VIEW: { static const double v[5] = { 1.0, 2.0, 3.0, 4.0, kUnlimitedView };
        if (g_ddInstalled) { ApplyDrawDistance(v[idx], true); SaveSetting(L"DrawDistance", idx); }
        if (g_escPaused && g_livePreview) g_refreshFrames = 1;   // v63b: let the paused world redraw once
        break; }
    case OV_HAZE: { static const double v[5] = { 0.0, 1.0, 2.0, 3.0, 4.0 };
        ApplyHaze(v[idx], true);
        if (g_escPaused && g_livePreview) g_refreshFrames = 1;
        IniW(L"Graphics", L"Haze", idx == 0 ? L"Auto" : idx == 1 ? L"1" : idx == 2 ? L"2" : idx == 3 ? L"3" : L"4"); break; }
    case OV_LOD: { static const double v[5] = { 1.0, 2.0, 3.0, 4.0, kUnlimitedLod };
        if (g_lodInstalled) { ApplyObjectLod(v[idx]); SaveSetting(L"ObjectLOD", idx); } break; }
    case OV_ANISO: { static const int v[5] = { 1, 2, 4, 8, 16 };
        g_aniso = v[idx]; ApplyFiltersNow(); swprintf(buf, 32, L"%d", idx ? v[idx] : 0); IniW(L"Graphics", L"Anisotropic", buf); break; }
    case OV_TRI:
        g_trilinear = idx != 0; ApplyFiltersNow(); IniW(L"Graphics", L"Trilinear", idx ? L"1" : L"0"); break;
    case OV_SHARP: { static const float v[4] = { 0.0f, 0.0f, -0.5f, -1.0f };
        g_biasSet = idx != 1; g_lodBias = v[idx]; ApplyFiltersNow();
        IniW(L"Graphics", L"LodBias", idx == 1 ? L"" : idx == 0 ? L"0.0" : idx == 2 ? L"-0.5" : L"-1.0"); break; }
    case OV_HUD:
        g_hudMode = idx;
        if (g_hudCtx && *(const int32_t*)g_hudCtx > 0) ((LoadHudFonts_t)VaToLive(0x00488210))(HudFontWidth());
        IniW(L"HUD", L"Layout", idx == 0 ? L"Stretched" : idx == 1 ? L"Edges" : L"Centered"); break;
    case OV_TERRAIN: {
        int game = idx > 2 ? 2 : idx;
        g_terrainExtra = idx > 2 && g_realTerrainDetail ? idx - 2 : 0;
        IniW(L"Graphics", L"TerrainDetail", g_terrainExtra == 2 ? L"Extreme" : g_terrainExtra == 1 ? L"Ultra" : L"");
        *GV(0x00FE5074) = game; *GV(0x00894B54) = game; ApplyTerrainDetail(game); break; }
    case OV_OBJDET:  *GV(0x00FE5078) = idx; *GV(0x00894B58) = idx; break;
    case OV_TEXQ:    *GV(0x00FE507C) = idx; break;
    case OV_WATER:   *GV(0x00FE5080) = idx + 1; SetLimited(idx + 1, 0x00894B60, g_waterLoaded, g_waterLast); break;
    case OV_SHADOW: {
        g_shadowExtra = idx == 3 && g_shadowHook;
        if (idx > 2) idx = 2;
        IniW(L"Graphics", L"ShadowQuality", g_shadowExtra ? L"Extra" : L"");
        *GV(0x00FE5084) = idx; SetLimited(idx, 0x00894B64, g_shadowLoaded, g_shadowLast); break; }
    case OV_PART:    *GV(0x00FE5088) = idx; *GV(0x00894B68) = idx; break;
    case OV_FPSMENU: g_fpsMenuIdx = idx; ApplyMenuCap();
        IniW(L"Graphics", L"MenuFPS", idx == 0 ? L"Default" : idx == 6 ? L"Unlimited" : Widen(kLblFpsMenu[idx]).c_str()); break;
    case OV_FPSGAME: g_fpsGameIdx = idx;
        IniW(L"Graphics", L"GameFPS", idx == 0 ? L"Unlimited" : Widen(kLblFpsGame[idx]).c_str()); break;
    case OV_MOUSE:   g_clipMouse = idx != 0; IniW(L"Display", L"ClipMouse", g_clipMouse ? L"1" : L"0"); break;
    case OV_STICK:   if (g_joyCount > 0) JoySelect(idx); break;
    case OV_RES: case OV_ASPLIVE: if (!LiveSet(item, idx)) return; break;
    case OV_HDART: case OV_HDFONT: case OV_MFDRES: case OV_GAUGES: case OV_REFL: case OV_MENU43: case OV_PAPERDOLL: case OV_FLIRLOD: ModSet(item, idx); break;
    case OV_GRASS: case OV_FOV: case OV_FOV3: case OV_CAMH: case OV_RELIEF: case OV_AIMLOW: case OV_CENTER: case OV_STINGER: case OV_HUDOP: case OV_RETOP: case OV_MOUSESENS: case OV_MAPICON: ExtraSet(item, idx); break;
    case OV_ASPECT:  { static const wchar_t* const a[4] = { L"Auto", L"4:3", L"16:9", L"21:9" };
        g_aspectSel = idx; IniW(L"Resolutions", L"Aspect", a[idx]); RebuildForAspect(); break; }
    }
    const char* const* l; int c; OvLabels(item, &l, &c);
    Log("[Overlay] %s -> %s", kOvNames[item], l[idx]);
}

static void OvStep(int item, int dir)
{
    const char* const* l; int c; OvLabels(item, &l, &c);
    int idx = OvGet(item) + dir;
    if (idx < 0) idx = c - 1;
    if (idx >= c) idx = 0;
    OvSet(item, idx);
    g_ovDirty = true;
}

// Options > Video rows for the other settings (v34): one game callback per row
template <int ITEM> static int __cdecl CB_Item(uint8_t* button, int activated)
{
    if (!button) return 0;
    if (activated) OvStep(ITEM, atoi((const char*)button + 0x148) < 0 ? -1 : +1);
    *(int32_t*)(button + 0x2A8) = OvGet(ITEM);
    return 0;
}
// v61: Options > Audio volume rows and Options > Controls > Joystick rows
static int AudioGet(int i);
static void AudioSet(int i, int step);
static void CtrlStep(int arg, int dir);
static int CtrlIndex(int arg);
template <int I> static int __cdecl CB_Vol(uint8_t* button, int activated)
{
    if (!button) return 0;
    if (activated) AudioSet(I, AudioGet(I) + (atoi((const char*)button + 0x148) < 0 ? -1 : +1));
    *(int32_t*)(button + 0x2A8) = AudioGet(I);
    return 0;
}
template <int ROW> static int __cdecl CB_Ctrl(uint8_t* button, int activated)
{
    if (!button) return 0;
    if (activated) CtrlStep(ROW, atoi((const char*)button + 0x148) < 0 ? -1 : +1);
    *(int32_t*)(button + 0x2A8) = CtrlIndex(ROW);
    return 0;
}
static const char* JoyNameForMenu(int k)
{
    if (g_joyCount <= 0) return k == 0 ? "None found" : "";
    // v63c: the main menu's box takes about 24 letters at ARIAL18
    static char shortName[8][32];
    const char* n = k < g_joyCount && g_joyLabels[k] ? g_joyLabels[k] : "";
    if (k >= 0 && k < 8 && strlen(n) > 24) { snprintf(shortName[k], sizeof shortName[k], "%.22s..", n); return shortName[k]; }
    return n;
}
// ---------------------------------------------------------------------------
// v63o: Single Player > Unlock All Missions
// The pilot record ([0x0058E8F8], five of 0x3AB8 bytes in c4plyr.sav after an 8-byte header) has one byte per
// campaign at +0xB3+campaign: the number of the last mission won in it. A win only ever raises it, and we do
// the same. Campaign 1 is Training (C00, one mission), 2 to 7 are C01 to C06 (five each). The mission score
// records (+0xD4) stay as they are. The menus read c4plyr.sav again whenever Back is used, so the file is
// what counts: it is changed first, and the memory only when that worked.
// ---------------------------------------------------------------------------
static const uint32_t kPilotSize = 0x3AB8;
static const uint8_t  kMissions[7] = { 1, 5, 5, 5, 5, 5, 5 };
static const uint32_t kMovieSeen = 0xFF0;        // v64: 1 = the victory film was shown (the game sets it; its own unlock-all pilot name does too)
static bool g_unlFailed = false;
static uint8_t* CurrentPilot()
{
    uint8_t* p = *(uint8_t**)VaToLive(0x0058E8F8);
    return p && !IsBadReadPtr(p, kPilotSize) && memcmp(p, "0044", 4) == 0 ? p : nullptr;
}
static std::string PilotName(const uint8_t* p) { return std::string((const char*)p + 4, strnlen((const char*)p + 4, 0x20)); }
static bool AllUnlocked(const uint8_t* p) { for (int i = 0; i < 7; ++i) if (p[0xB4 + i] < kMissions[i]) return false; return true; }
static std::string PilotCounts(const uint8_t* p) { std::string o; char b[8]; for (int i = 0; i < 7; ++i) { snprintf(b, sizeof b, "%s%u", i ? " " : "", p[0xB4 + i]); o += b; } return o; }
static bool UnlockInFile(const uint8_t* pilot, int index, const std::wstring& dir)
{
    const std::wstring file = dir + L"c4plyr.sav", back = dir + L"c4plyr_backup.sav";
    HANDLE h = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) { Log("[Missions] c4plyr.sav can't be opened (error %lu)", GetLastError()); return false; }
    std::vector<uint8_t> d(8 + 5 * kPilotSize); DWORD n = 0;
    bool ok = ReadFile(h, d.data(), (DWORD)d.size(), &n, nullptr) && n == d.size() && memcmp(d.data(), "FPBC0044", 8) == 0;
    if (!ok) { Log("[Missions] c4plyr.sav isn't in the known format"); CloseHandle(h); return false; }
    uint8_t* r = nullptr;
    if (index >= 0 && index < 5) r = &d[8 + index * kPilotSize];
    if (!r || memcmp(r, "0044", 4) != 0 || PilotName(r) != PilotName(pilot)) { Log("[Missions] pilot \"%s\" (%d) isn't the one in c4plyr.sav", PilotName(pilot).c_str(), index); CloseHandle(h); return false; }
    if (!CopyFileW(file.c_str(), back.c_str(), TRUE) && GetLastError() != ERROR_FILE_EXISTS)
    { Log("[Missions] no backup could be made (error %lu) - nothing changed", GetLastError()); CloseHandle(h); return false; }
    uint8_t b[7], c[7];
    for (int i = 0; i < 7; ++i) b[i] = std::max({ r[0xB4 + i], pilot[0xB4 + i], kMissions[i] });
    const LONG at = (LONG)(r - d.data()) + 0xB4, mv = (LONG)(r - d.data()) + kMovieSeen;
    const uint32_t one = 1; uint32_t seen = 0;
    ok = SetFilePointer(h, mv, nullptr, FILE_BEGIN) == (DWORD)mv && WriteFile(h, &one, 4, &n, nullptr) && n == 4 &&
         SetFilePointer(h, at, nullptr, FILE_BEGIN) == (DWORD)at && WriteFile(h, b, 7, &n, nullptr) && n == 7 && FlushFileBuffers(h) &&
         SetFilePointer(h, at, nullptr, FILE_BEGIN) == (DWORD)at && ReadFile(h, c, 7, &n, nullptr) && n == 7 && memcmp(b, c, 7) == 0 &&
         SetFilePointer(h, mv, nullptr, FILE_BEGIN) == (DWORD)mv && ReadFile(h, &seen, 4, &n, nullptr) && n == 4 && seen == 1;
    if (!ok) Log("[Missions] c4plyr.sav couldn't be written (error %lu)", GetLastError());
    CloseHandle(h);
    return ok;
}
static bool UnlockAllMissions(const std::wstring& dir)
{
    uint8_t* p = CurrentPilot();
    if (!p) { Log("[Missions] the current pilot wasn't found"); return false; }
    const uint32_t off = (uint32_t)(p - (uint8_t*)VaToLive(0x00FD29E0));       // the five records
    const int index = off % kPilotSize == 0 && off / kPilotSize < 5 ? (int)(off / kPilotSize) : -1;
    const std::string was = PilotCounts(p);
    if (!UnlockInFile(p, index, dir)) return false;
    for (int i = 0; i < 7; ++i) if (p[0xB4 + i] < kMissions[i]) p[0xB4 + i] = kMissions[i];
    *(uint32_t*)(p + kMovieSeen) = 1;
    Log("[Missions] all unlocked for pilot \"%s\" (slot %d): %s -> %s", PilotName(p).c_str(), index + 1, was.c_str(), PilotCounts(p).c_str());
    return true;
}
static std::wstring GameDirW()
{
    wchar_t w[MAX_PATH] = {}; GetModuleFileNameW(nullptr, w, MAX_PATH);
    std::wstring d = w; size_t sl = d.find_last_of(L"\\/");
    return sl == std::wstring::npos ? std::wstring() : d.substr(0, sl + 1);
}
static MenuCb_t GameMenuCallback(const char* name)
{
    for (const CallbackEntry& c : g_callbacks) if (_stricmp(c.name, name) == 0) return (MenuCb_t)c.fn;
    return nullptr;
}
static void LogMissionList()                       // what the game lists (the log then shows whether the unlock took effect)
{
    static int last = -1, logs = 0;
    const uint8_t* e = (const uint8_t*)VaToLive(0x00FB6300);
    int n = 0; std::string t;
    for (int i = 0; i < 128; ++i, e += 0x334)
        if (e[0]) { char b[24]; snprintf(b, sizeof b, " %d.%d", *(const int32_t*)(e + 0x104), *(const int32_t*)(e + 0x108)); ++n; if (t.size() < 240) t += b; }
    if (n == last || logs >= 8) return;
    last = n; ++logs;
    Log("[Missions] the game lists %d missions:%s", n, t.c_str());
}
static int __cdecl CB_Unlock(uint8_t* button, int activated)
{
    if (!button) return 0;
    const uint8_t* p = CurrentPilot();
    const bool done = p && AllUnlocked(p);
    if (activated)
    {
        MenuCb_t go = GameMenuCallback("change_screen");
        if (activated == 1 && p && !done && go) return go(button, activated);
        return 0;
    }
    LogMissionList();
    if (done) g_unlFailed = false;
    *(int32_t*)(button + 0x2A8) = done ? 1 : g_unlFailed ? 2 : 0;
    int32_t& state = *(int32_t*)(button + 0x2C4);  // 3 = greyed out
    if (done || !p) state = 3; else if (state == 3) state = 0;
    if (p && g_unlText && !InMission()) snprintf(g_unlText, 160, "This will unlock every mission for pilot %s.", PilotName(p).c_str());
    return 0;
}
static int __cdecl CB_UnlockYes(uint8_t* button, int activated)
{
    if (!button || activated != 1) return 0;
    g_unlFailed = !UnlockAllMissions(GameDirW());
    MenuCb_t back = GameMenuCallback("menus_back");
    return back ? back(button, activated) : 0;     // Back lists the missions anew
}
// v64: the briefing text of the Single Player and Mission Archives screens (TEXT tCAMP_MisBrief, tARC_MisBrief)
// keeps a pointer (+0x88) to the text of the mission last chosen. A pilot without a last campaign has no
// mission chosen when the screen opens, so the text would be drawn from the previous visit's mission, whose
// data is gone. The pointer is cleared when the screens are left and before they are filled again; the game
// then looks up the screen's own text ("Select a campaign to begin.") by its id. Texts are a list at
// 0x00FEE050 (next at +0, the text at +0x2C, its name first).
static void ClearBriefings(const char* when)
{
    uint8_t* node = *(uint8_t**)VaToLive(0x00FEE050);
    for (int i = 0; node && i < 5000; ++i)
    {
        if (!Readable(node, 0x30)) return;
        uint8_t* t = *(uint8_t**)(node + 0x2C);
        if (t && Readable(t, 0xCC) && (_strnicmp((const char*)t, "tCAMP_MisBrief", 15) == 0 || _strnicmp((const char*)t, "tARC_MisBrief", 14) == 0))
        {
            const void* old = *(void**)(t + 0x88);
            if (old)
            {
                static int logs = 0;
                if (logs++ < 10) Log("[Missions] %s: %s's old briefing let go%s", when, (const char*)t, Readable(old, 1) ? "" : " (its text was already gone)");
                *(void**)(t + 0x88) = nullptr; *(uint32_t*)(t + 0x8C) = 0; *(uint32_t*)(t + 0xC8) = 0;
            }
        }
        node = *(uint8_t**)node;
    }
}
typedef int (__cdecl* ScreenCb_t)(uintptr_t, uintptr_t, uintptr_t);
static ScreenCb_t g_realInitCamp = nullptr, g_realInitArch = nullptr, g_realUninit = nullptr;
static int __cdecl MyInitCamp(uintptr_t a, uintptr_t b, uintptr_t c) { ClearBriefings("Single Player opened"); return g_realInitCamp(a, b, c); }
static int __cdecl MyInitArch(uintptr_t a, uintptr_t b, uintptr_t c) { ClearBriefings("Mission Archives opened"); return g_realInitArch(a, b, c); }
static int __cdecl MyUninit(uintptr_t a, uintptr_t b, uintptr_t c) { int r = g_realUninit(a, b, c); ClearBriefings("missions left"); return r; }
static int __cdecl CB_ModelView(uint8_t*, int activated)      // v70: the main menu's Model Viewer
{
    if (activated) g_mvAsk = 1;                               // opened from the next frame, not from inside the menus' own loop
    return 0;
}
static int __cdecl MyUpdateGame(uint8_t*, int activated)
{
    static DWORD last = 0;
    if (activated != 1 || (last && GetTickCount() - last < 1500)) return 0;
    last = GetTickCount();
    typedef HINSTANCE (WINAPI* Shell_t)(HWND, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, INT);
    HMODULE m = LoadLibraryW(L"shell32.dll");
    Shell_t sh = m ? (Shell_t)GetProcAddress(m, "ShellExecuteW") : nullptr;
    INT_PTR r = sh ? (INT_PTR)sh(nullptr, L"open", L"https://github.com/preds-01/Comanche-4-Widescreen-Fix", nullptr, nullptr, SW_SHOWNORMAL) : 0;
    Log("[Menus] the mod's GitHub page: %s", r > 32 ? "opened" : "couldn't be opened");
    return 0;
}
static void HookGameCallbacks(std::vector<CallbackEntry>& v)
{
    int n = 0;
    for (CallbackEntry& c : v)
    {
        if (!c.fn) continue;
        if (_stricmp(c.name, "initcampaign") == 0)       { g_realInitCamp = (ScreenCb_t)c.fn; c.fn = (void*)&MyInitCamp; ++n; }
        else if (_stricmp(c.name, "initarchive") == 0)   { g_realInitArch = (ScreenCb_t)c.fn; c.fn = (void*)&MyInitArch; ++n; }
        else if (_stricmp(c.name, "uninitnewgame") == 0) { g_realUninit = (ScreenCb_t)c.fn; c.fn = (void*)&MyUninit; ++n; }
        else if (_stricmp(c.name, "update_game") == 0)   { c.fn = (void*)&MyUpdateGame; g_updateHook = true; ++n; }
    }
    Log("[Menus] mission screens and Update Game: %d of 4 callbacks taken over", n);
}
static void CtrlReset();
static int __cdecl CB_CtrlReset(uint8_t* button, int activated)
{
    static DWORD asked = 0, done = 0;
    if (!button) return 0;
    const DWORD now = GetTickCount();
    if (activated == 1)
    {
        if (asked && now - asked < 5000) { CtrlReset(); asked = 0; done = now; }
        else { asked = now; done = 0; }
    }
    if (asked && now - asked >= 5000) asked = 0;
    if (done && now - done >= 2000) done = 0;
    *(int32_t*)(button + 0x2A8) = asked ? 1 : done ? 2 : 0;
    return 0;
}
static void AddItemCallbacks(std::vector<CallbackEntry>& v)
{
    static const struct { const char* name; void* fn; } k[] = {
        { "CB_C4wsMv", (void*)&CB_ModelView },          { "CB_C4wsStg", (void*)&CB_Item<OV_STINGER> },  { "CB_C4wsCrs", (void*)&CB_CtrlReset },
        { "CB_C4wsUnl", (void*)&CB_Unlock },           { "CB_C4wsUnlYes", (void*)&CB_UnlockYes },     // v63o
        { "CB_C4wsHda", (void*)&CB_Item<OV_HDART> },   { "CB_C4wsHdf", (void*)&CB_Item<OV_HDFONT> },
        { "CB_C4wsMfr", (void*)&CB_Item<OV_MFDRES> },  { "CB_C4wsGau", (void*)&CB_Item<OV_GAUGES> },
        { "CB_C4wsRfl", (void*)&CB_Item<OV_REFL> },    { "CB_C4wsM43", (void*)&CB_Item<OV_MENU43> },
        { "CB_C4wsPdl", (void*)&CB_Item<OV_PAPERDOLL> }, { "CB_C4wsFov", (void*)&CB_Item<OV_FOV> }, { "CB_C4wsFo3", (void*)&CB_Item<OV_FOV3> }, { "CB_C4wsCmh", (void*)&CB_Item<OV_CAMH> }, { "CB_C4wsMrl", (void*)&CB_Item<OV_RELIEF> }, { "CB_C4wsAim", (void*)&CB_Item<OV_AIMLOW> }, { "CB_C4wsCtr", (void*)&CB_Item<OV_CENTER> }, { "CB_C4wsHop", (void*)&CB_Item<OV_HUDOP> }, { "CB_C4wsRop", (void*)&CB_Item<OV_RETOP> },
        { "CB_C4wsIco", (void*)&CB_Item<OV_MAPICON> }, { "CB_C4wsSen", (void*)&CB_Item<OV_MOUSESENS> },
        { "CB_C4wsGrs", (void*)&CB_Item<OV_GRASS> },   { "CB_C4wsFlr", (void*)&CB_Item<OV_FLIRLOD> },
        { "CB_C4wsTrn", (void*)&CB_Item<OV_TERRAIN> }, { "CB_C4wsShd", (void*)&CB_Item<OV_SHADOW> },
        { "CB_C4wsMvl", (void*)&CB_Vol<5> },           { "CB_C4wsMsv", (void*)&CB_Vol<4> },
        { "CB_C4wsDev", (void*)&CB_Ctrl<1> },          { "CB_C4wsThA", (void*)&CB_Ctrl<3> },
        { "CB_C4wsPiA", (void*)&CB_Ctrl<12> },         { "CB_C4wsRoA", (void*)&CB_Ctrl<13> },
        { "CB_C4wsRuA", (void*)&CB_Ctrl<5> },          { "CB_C4wsInT", (void*)&CB_Ctrl<4> },
        { "CB_C4wsInR", (void*)&CB_Ctrl<6> },          { "CB_C4wsInP", (void*)&CB_Ctrl<7> },
        { "CB_C4wsInL", (void*)&CB_Ctrl<8> },          { "CB_C4wsUsT", (void*)&CB_Ctrl<2> },
        { "CB_C4wsUsR", (void*)&CB_Ctrl<10> },         { "CB_C4wsHld", (void*)&CB_Ctrl<11> },
        { "CB_C4wsAni", (void*)&CB_Item<OV_ANISO> },   { "CB_C4wsTri", (void*)&CB_Item<OV_TRI> },
        { "CB_C4wsShp", (void*)&CB_Item<OV_SHARP> },   { "CB_C4wsHud", (void*)&CB_Item<OV_HUD> },
        { "CB_C4wsFpm", (void*)&CB_Item<OV_FPSMENU> }, { "CB_C4wsFpg", (void*)&CB_Item<OV_FPSGAME> },
        { "CB_C4wsMou", (void*)&CB_Item<OV_MOUSE> },   { "CB_C4wsAsp", (void*)&CB_Item<OV_ASPECT> },
        { "CB_C4wsHaz", (void*)&CB_Item<OV_HAZE> } };
    for (auto& x : k)
    {
        CallbackEntry e = {};
        snprintf(e.name, sizeof e.name, "%s", x.name); e.fn = x.fn; e.flag = 1; v.push_back(e);
    }
}

// ---------------------------------------------------------------------------
// Pause menu (v34). Replaces the game's "End Mission? (Y/N/R)" prompt with a menu drawn in the style of
// the game's own option screens: Resume / Options / Restart Mission / Quit Mission, and under Options the
// Graphics and Audio pages. It opens when the game opens its prompt ([0x00895418], Esc) and the game is
// paused while it is open. F10 opens the Options page anywhere (also in the front-end menus).
// Drawn with GDI into a 32-bit DIB, uploaded to a managed texture and drawn 1:1 in Present, over a
// darkened screen. Mouse: buttons, the arrows and the value boxes (left = next, right = previous).
// Keys: Up/Down, Left/Right, Enter; Esc goes back one page.
// ---------------------------------------------------------------------------
// v66: the Controls page's rows from top to bottom, as CtrlStep's ids
static const int kCtrlRows = 15, kCtrlFocus = 17;        // v67: + the bindings and reset buttons
static const int kCtrlAt[kCtrlRows] = { 0, 1, 14, 2, 3, 4, 11, 10, 5, 6, 12, 7, 13, 8, 9 };
enum { PG_MAIN, PG_GFX, PG_AUDIO, PG_CONF_RESTART, PG_CONF_QUIT, PG_CTRL, PG_BIND, PG_CONF_RESET, PG_MOD, PG_CONF_CTRL, PG_VIEW };
static bool g_padUsed = false;                  // v67: the menu was last used with the pad (hints)
enum { A_NONE, A_RESUME, A_OPTIONS, A_RESTART, A_QUIT, A_YES, A_NO, A_TAB_GFX, A_TAB_AUDIO, A_BACK, A_TAB_CTRL, A_BIND_OPEN, A_BIND_UP, A_BIND_DN, A_TAB_MOD,
       A_BIND_RESET, A_CTRL_RESET, A_MV_ITEM, A_PREV, A_NEXT, A_BOX, A_VPREV, A_VNEXT, A_VBOX, A_BIND_KEY, A_BIND_JOY };
// v63f: the pause menu's buttons: Resume, Restart, Options, Quit in a mission; Close, Options outside
static const int kMainActsMission[4] = { A_RESUME, A_RESTART, A_OPTIONS, A_QUIT };
static const int kMainActsMenu[2] = { A_RESUME, A_OPTIONS };
static const int* MainActs(bool mission, int& n) { n = mission ? 4 : 2; return mission ? kMainActsMission : kMainActsMenu; }
// v61: the bindings scrollbar's thumb (set when drawn) and dragging it
static int  g_sbX0 = 0, g_sbX1 = 0, g_sbTop = 0, g_sbBot = 0, g_sbThumbY = 0, g_sbThumbH = 0, g_sbMax = 0;
static bool g_sbDrag = false;
static int  g_sbGrab = 0;
struct Hit { RECT r; int act, arg; };
static Hit   g_hits[160];
static volatile int g_hitCount = 0;
static volatile int g_menuPage = PG_MAIN;
static volatile bool g_menuF10 = false;          // opened with the panel key (not the game's prompt)
static volatile int g_hoverAct = -1, g_hoverArg = -1;
static int   g_focus = 0;                         // keyboard focus: button index / item index
static volatile int g_uiX = 0, g_uiY = 0;         // panel position on screen
static bool  g_pauseOnEsc = true, g_escPanelOn = true;
static DWORD g_ovRenderTick = 0;
static int   g_ovForW = 0;

// queued actions from the window procedure, run in Present
static volatile LONG g_qHead = 0, g_qTail = 0;
static int g_qAct[32], g_qArg[32], g_qDir[32];
static void QueueAction(int act, int arg, int dir)
{
    LONG h = g_qHead;
    if (h - g_qTail >= 32) return;
    g_qAct[h & 31] = act; g_qArg[h & 31] = arg; g_qDir[h & 31] = dir;
    MemoryBarrier();
    g_qHead = h + 1;
}

// --- audio: the option screen's volumes (0..255); the mission copies of SFX and dialogue too ---
static const char* const kAudioNames[6] = { "Sound FX Volume", "Dialog Volume", "Music Volume", "Rotor Volume", "Menu Sounds Volume", "Master Volume" };
static const int kAudioOrder[6] = { 5, 0, 1, 2, 3, 4 };   // v61: pause menu rows: master first, menu sounds under INTERFACE
static int  g_menuSoundVol = 10;                 // v51: the pause menu's own sounds, 0..10, [Overlay] MenuSoundVolume
static bool g_menuSounds = true;
static int AudioGet(int i)
{
    if (i == 4) return g_menuSoundVol;
    if (i == 5) return g_masterVol;
    static const uintptr_t va[4] = { 0x00FE512C, 0x00FE5130, 0x00FE5128, 0x00FE5134 };
    int v = *GV(va[i]); if (v < 0) v = 0; if (v > 255) v = 255;
    return (v * 10 + 127) / 255;                  // 0..10
}
static void AudioSet(int i, int step)
{
    if (step < 0) step = 0;
    if (step > 10) step = 10;
    int v = step * 255 / 10;
    switch (i)
    {
    case 0: *GV(0x00FE512C) = v; *GV(0x00894BDC) = v; break;
    case 1: *GV(0x00FE5130) = v; *GV(0x00894BD8) = v; break;
    case 2: *GV(0x00FE5128) = v; ((void (__cdecl*)(int))VaToLive(0x004D94C0))(v); break;
    case 3: *GV(0x00FE5134) = v; break;
    case 4: { g_menuSoundVol = step; wchar_t b[8]; swprintf(b, 8, L"%d", step); IniW(L"Overlay", L"MenuSoundVolume", b); } break;
    case 5: { g_masterVol = step; wchar_t b[8]; swprintf(b, 8, L"%d", step); IniW(L"Audio", L"MasterVolume", b); ApplyMasterVolume(); } break;
    }
    Log("[Menu] %s -> %d%%", kAudioNames[i], step * 10);
}

static bool InMission() { return GetTickCount() - g_hudTick < 400; }

static void FillBox(HDC dc, int l, int t, int r, int b, COLORREF c)
{
    RECT rc = { l, t, r, b }; HBRUSH br = CreateSolidBrush(c); FillRect(dc, &rc, br); DeleteObject(br);
}
static void Frame(HDC dc, int l, int t, int r, int b, int w, COLORREF c)
{
    FillBox(dc, l, t, r, t + w, c); FillBox(dc, l, b - w, r, b, c);
    FillBox(dc, l, t, l + w, b, c); FillBox(dc, r - w, t, r, b, c);
}
static void Dot(HDC dc, int cx, int cy, int d, COLORREF c)
{
    HBRUSH br = CreateSolidBrush(c); HPEN pen = CreatePen(PS_SOLID, 1, c);
    HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, pen);
    Ellipse(dc, cx - d / 2, cy - d / 2, cx - d / 2 + d, cy - d / 2 + d);
    SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(br); DeleteObject(pen);
}
static void Tri(HDC dc, int l, int t, int r, int b, bool left, COLORREF fill, COLORREF edge)
{
    POINT p[3];
    if (left) { p[0] = { r, t }; p[1] = { l, (t + b) / 2 }; p[2] = { r, b }; }
    else      { p[0] = { l, t }; p[1] = { r, (t + b) / 2 }; p[2] = { l, b }; }
    HBRUSH br = CreateSolidBrush(fill); HPEN pen = CreatePen(PS_SOLID, 2, edge);
    HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, pen);
    Polygon(dc, p, 3);
    SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(br); DeleteObject(pen);
}
// v49b: Serpentine.ttf's own letter spacing is about 1.6x each letter's width (an old Mac conversion), so
// GDI spreads it out. Serpentine text is laid out letter by letter instead: each letter's ink width plus a
// gap of 0.22 of the capital height, which matches the game's own main menu.
static bool IsSerpentine(HDC dc)
{
    char face[LF_FACESIZE] = {};
    return GetTextFaceA(dc, sizeof face, face) && _stricmp(face, "Serpentine") == 0;
}
static int TightWidth(HDC dc, const char* t, int* gapOut = nullptr, int* spaceOut = nullptr)
{
    TEXTMETRICA tm = {};
    GetTextMetricsA(dc, &tm);
    int em = tm.tmHeight - tm.tmInternalLeading; if (em < 1) em = 1;
    int gap = (int)(em * 0.73f * 0.22f + 0.5f), space = (int)(em * 0.32f + 0.5f);
    int w = 0, n = 0;
    for (const char* q = t; *q; ++q)
    {
        if (*q == ' ') { w += space; continue; }
        ABC abc; UINT ch = (unsigned char)*q;
        if (!GetCharABCWidthsA(dc, ch, ch, &abc)) { SIZE sz; GetTextExtentPoint32A(dc, q, 1, &sz); abc.abcB = sz.cx; }
        if (n++) w += gap;
        w += (int)abc.abcB;
    }
    if (gapOut) *gapOut = gap;
    if (spaceOut) *spaceOut = space;
    return w;
}
static void TightDraw(HDC dc, const char* t, int x, int y)
{
    int gap = 0, space = 0, n = 0;
    TightWidth(dc, "", &gap, &space);
    for (const char* q = t; *q; ++q)
    {
        if (*q == ' ') { x += space; continue; }
        ABC abc; UINT ch = (unsigned char)*q;
        if (!GetCharABCWidthsA(dc, ch, ch, &abc)) { SIZE sz; GetTextExtentPoint32A(dc, q, 1, &sz); abc.abcA = 0; abc.abcB = sz.cx; }
        if (n++) x += gap;
        TextOutA(dc, x - abc.abcA, y, q, 1);
        x += (int)abc.abcB;
    }
}

static void Text(HDC dc, const char* t, int l, int top, int r, int b, UINT fmt, COLORREF c)
{
    RECT rc = { l, top, r, b }; SetTextColor(dc, c);
    // v49: text wider than its box is drawn with a smaller copy of the font instead of spilling out
    HFONT cur = (HFONT)GetCurrentObject(dc, OBJ_FONT), small = nullptr;
    bool tight = IsSerpentine(dc);
    int avail = (r - l) * 90 / 100;
    int w = 0;
    if (tight) w = TightWidth(dc, t);
    else { SIZE sz = {}; if (GetTextExtentPoint32A(dc, t, (int)strlen(t), &sz)) w = sz.cx; }
    if (cur && avail > 0 && w > avail)
    {
        LOGFONTA lf;
        if (GetObjectA(cur, sizeof lf, &lf))
        {
            lf.lfHeight = (LONG)((double)lf.lfHeight * avail / w);
            lf.lfWidth = 0;
            small = CreateFontIndirectA(&lf);
            if (small) { SelectObject(dc, small); if (tight) w = TightWidth(dc, t); }
        }
    }
    if (tight)
    {
        TEXTMETRICA tm = {}; GetTextMetricsA(dc, &tm);
        int x = (fmt & DT_CENTER) ? l + (r - l - w) / 2 : (fmt & DT_RIGHT) ? r - w : l;
        UINT oldAlign = SetTextAlign(dc, TA_LEFT | TA_TOP);
        int em = tm.tmHeight - tm.tmInternalLeading, cap = (int)(em * 0.73f + 0.5f);
        int baseline = top + (b - top + cap) / 2;          // capitals centred in the box
        TightDraw(dc, t, x, baseline - tm.tmAscent);
        SetTextAlign(dc, oldAlign);
    }
    else DrawTextA(dc, t, -1, &rc, fmt | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    if (small) { SelectObject(dc, cur); DeleteObject(small); }
}

static void AddHit(int l, int t, int r, int b, int act, int arg)
{
    if (g_hitCount >= 80) return;
    Hit& h = g_hits[g_hitCount];
    h.r = { l + g_uiX, t + g_uiY, r + g_uiX, b + g_uiY }; h.act = act; h.arg = arg;
    g_hitCount = g_hitCount + 1;
}
static bool Hovered(int act, int arg) { return g_hoverAct == act && g_hoverArg == arg; }

// colours of the game's option screens
static const COLORREF kPanel = RGB(14, 34, 66), kEdge = RGB(70, 150, 215), kBox = RGB(24, 46, 104),
                      kBoxHi = RGB(38, 74, 150), kBoxEdge = RGB(86, 150, 220), kArrow = RGB(36, 98, 196),
                      kArrowHi = RGB(70, 150, 245), kArrowEdge = RGB(130, 190, 255), kLabel = RGB(222, 230, 240),
                      kDim = RGB(140, 165, 195), kOrange = RGB(255, 150, 40);

static void Button(HDC dc, HFONT f, int l, int t, int r, int b, const char* text, int act, int arg, bool focus, bool active = false)
{
    bool hi = focus || Hovered(act, arg);
    FillBox(dc, l, t, r, b, active ? kBoxHi : hi ? RGB(30, 60, 128) : kBox);
    Frame(dc, l, t, r, b, 2, hi || active ? kArrowEdge : kBoxEdge);
    SelectObject(dc, f);
    Text(dc, text, l, t, r, b, DT_CENTER, hi || active ? RGB(255, 255, 255) : kLabel);
    AddHit(l, t, r, b, act, arg);
}

// --- v50 layout helpers ---
static void TextCut(HDC dc, const char* t, int l, int top, int r, int b, COLORREF c)   // v57: "..." instead of shrinking
{
    RECT rc = { l, top, r, b }; SetTextColor(dc, c);
    DrawTextA(dc, t, -1, &rc, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
}
static int MeasureText(HDC dc, const char* t)
{
    if (IsSerpentine(dc)) return TightWidth(dc, t);
    SIZE sz = {}; GetTextExtentPoint32A(dc, t, (int)strlen(t), &sz); return sz.cx;
}
static bool PadState(XiState& st);
static bool RowHovered(int a, int b, int c, int arg) { return Hovered(a, arg) || Hovered(b, arg) || Hovered(c, arg); }
static const COLORREF kAccent = RGB(110, 170, 255), kRule = RGB(50, 80, 140), kRowHi = RGB(30, 60, 120);

// a text tab (OPTIONS: GRAPHICS / AUDIO) with a line under the active one
static int Tab(HDC dc, HFONT f, int x, int t, int b, int u, const char* text, int act, bool active)
{
    SelectObject(dc, f);
    int w = MeasureText(dc, text);
    bool hi = active || Hovered(act, 0);
    Text(dc, text, x, t, x + w * 2, b, DT_LEFT, hi ? RGB(255, 255, 255) : kDim);
    if (active) FillBox(dc, x, b + u, x + w, b + u * 2, kAccent);
    AddHit(x - u * 2, t, x + w + u * 2, b + u * 2, act, 0);
    return w;
}
// a small group heading with a rule after it
static void Section(HDC dc, HFONT f, int l, int r, int t, int b, const char* text)
{
    SelectObject(dc, f);
    int w = MeasureText(dc, text);
    Text(dc, text, l, t, l + w * 2, b, DT_LEFT, kAccent);
    FillBox(dc, l + w + (b - t), (t + b) / 2, r, (t + b) / 2 + 1, kRule);
}
// "label ........ [< value >]": the whole row is clickable (left third of the box: previous, right third:
// next, the rest: next / right click previous)
static const COLORREF kMaxGold = RGB(255, 205, 70);
static void OptRow(HDC dc, HFONT lf, HFONT vf, int l, int r, int y, int h, int boxW, const char* label, const char* value,
                   int actPrev, int actBox, int actNext, int arg, bool focus, bool note, double fill = -1, bool maxed = false)
{
    bool hi = focus || RowHovered(actPrev, actBox, actNext, arg);
    int u = h / 10 > 1 ? h / 10 : 1;
    if (hi) FillBox(dc, l - h / 3, y - u, r + h / 3, y + h + u, kRowHi);
    int bl = r - boxW;
    SelectObject(dc, lf);
    Text(dc, label, l, y, bl - h / 2, y + h, DT_LEFT, hi ? RGB(255, 255, 255) : kLabel);
    if (note && !maxed) Dot(dc, bl - h / 3, y + h / 2, h / 4, kOrange);
    FillBox(dc, bl, y, r, y + h, hi ? kBoxHi : kBox);
    if (fill >= 0) FillBox(dc, bl + 3, y + 3, bl + 3 + (int)((boxW - 6) * fill), y + h - 3, hi ? RGB(60, 120, 210) : RGB(44, 92, 172));
    Frame(dc, bl, y, r, y + h, 2, hi ? kArrowEdge : kBoxEdge);
    int aw = h * 3 / 10, am = h / 3, ac = hi ? kArrowEdge : kArrowHi;
    bool hp = Hovered(actPrev, arg), hn = Hovered(actNext, arg);
    Tri(dc, bl + am / 2, y + am, bl + am / 2 + aw, y + h - am, true, hp ? RGB(255, 255, 255) : ac, hp ? RGB(255, 255, 255) : ac);
    Tri(dc, r - am / 2 - aw, y + am, r - am / 2, y + h - am, false, hn ? RGB(255, 255, 255) : ac, hn ? RGB(255, 255, 255) : ac);
    SelectObject(dc, vf);
    Text(dc, value, bl + am + aw, y, r - am - aw, y + h, DT_CENTER, maxed ? kMaxGold : RGB(255, 255, 255));
    if (maxed)
    {   // v63i: small MAX tag left of the box (the "next mission" dot moves left of it)
        int tw = h * 11 / 8, tr = bl - h / 6, tt = y + h / 5, tb = y + h - h / 5;
        Frame(dc, tr - tw, tt, tr, tb, 1, kMaxGold);
        SelectObject(dc, vf);
        Text(dc, "MAX", tr - tw + 2, tt, tr - 2, tb, DT_CENTER, kMaxGold);
        if (note) Dot(dc, tr - tw - h / 4, y + h / 2, h / 4, kOrange);
    }
    int third = boxW * 3 / 10;
    AddHit(l, y, bl, y + h, actBox, arg);
    AddHit(bl, y, bl + third, y + h, actPrev, arg);
    AddHit(bl + third, y, r - third, y + h, actBox, arg);
    AddHit(r - third, y, r, y + h, actNext, arg);
}

static bool ReadGameFile(const char* name, std::vector<uint8_t>& out);
// ---------------------------------------------------------------------------
// v70: Model Viewer (main menu). A page of the mod's own menu (PG_VIEW) on the left, the model on the right.
// Models are the game's .3di files, read with the game's file reader. Their layout, from the loader (0x004B5600
// in c4lan.exe): "GPM" (vertex 44 bytes) or "GPS" (48, people: + a weight word after the position), a 0xEC byte
// header (+0x1C detail levels, +0x88 vertices, +0xB0 attach points), attach points (0x30 each), a count and
// texture entries (0x3C), the collision model (0x88 bytes, its size at +4, and that many more), the vertices, then
// per detail level 0x88 bytes (+0 size, +8 materials, +0x10 parts, +0x18 bones, +0x50 flags) and: bones (12), parts
// (0x48: +4 groups, +0x1C pivot), for people one more record (0x1C), groups (0x20: +4 / +0xC runs, solid and
// see-through), runs (0x28 or 0x30: +0 material, +8 indices, +0xC 1 = strip, +0x10 first vertex, +0x14 last one),
// materials (0x98: +0 texture, +0x10 flags, 2 = alpha test, +0x2C colour, +0x3A opacity, +0x3B test level, +0x3C 2 = blended).
// Vertices: x across, y up, z forward, in metres.
// ---------------------------------------------------------------------------
struct MvVert { float x, y, z, nx, ny, nz, u, v; };
struct MvRun { int part, mat; DWORD base, count; bool strip; std::vector<uint16_t> idx; };
struct MvMat { IDirect3DTexture8* tex; bool blend, test, skip; uint8_t ref; DWORD colour; };
struct MvPart { float piv[3]; int axis; float speed, tilt; int show; };          // axis: -1 none, 0 x, 1 y, 2 z; show: 0 always, 1 rotors still, 2 turning
struct MvData
{
    std::vector<MvVert> v; std::vector<MvRun> runs; std::vector<MvMat> mats; std::vector<MvPart> parts;
    float lo[3] = {}, hi[3] = {}, mid[3] = {}, radius = 1; int tris = 0; bool rotors = false, ok = false; std::string file;
};
static MvData g_mv;
static int g_mvCat = 0, g_mvSel = 0, g_mvState = 0, g_mvScroll = 0, g_mvRows = 10;
static bool g_mvSpin = true, g_mvTurn = true;
static std::vector<int> g_mvList;                 // the category's models
static float g_mvYaw = 0.7f, g_mvPitch = 0.28f, g_mvZoom = 1.0f, g_mvPanX = 0, g_mvPanY = 0; static double g_mvAngle = 0; static DWORD g_mvTouched = 0;
static void MvFree() { for (MvMat& m : g_mv.mats) if (m.tex) m.tex->Release(); g_mv = MvData(); }

static IDirect3DTexture8* MvTexture(const char* name)
{
    if (!g_dev) return nullptr;
    char base[32]; snprintf(base, sizeof base, "%s", name); if (char* p = strrchr(base, '.')) *p = 0;
    std::vector<uint8_t> d; IDirect3DTexture8* t = nullptr;
    const std::string b = base;
    if (ReadGameFile((b + ".dds").c_str(), d) && d.size() > 144 && !memcmp(d.data(), "DDS ", 4))
    {
        uint32_t h, w, mips, cc; memcpy(&h, &d[12], 4); memcpy(&w, &d[16], 4); memcpy(&mips, &d[28], 4); memcpy(&cc, &d[84], 4);
        const int block = cc == 0x31545844 ? 8 : cc == 0x33545844 || cc == 0x35545844 ? 16 : 0;
        if (block && w && h && w <= 2048 && h <= 2048)
        {
            if (!mips || mips > 12) mips = 1;
            size_t need = 128; UINT have = 0;
            for (uint32_t i = 0, x = w, y = h; i < mips; ++i) { need += (size_t)((x + 3) / 4) * ((y + 3) / 4) * block; if (need > d.size()) break; ++have; x = x > 1 ? x / 2 : 1; y = y > 1 ? y / 2 : 1; }
            // levels smaller than a block can't be made by every driver: stop there
            UINT use = 0; for (uint32_t x = w, y = h; use < have && x >= 4 && y >= 4; x /= 2, y /= 2) ++use;
            if (use && SUCCEEDED(g_dev->CreateTexture(w, h, use, 0, (D3DFORMAT)cc, D3DPOOL_MANAGED, &t)))
            {
                size_t o = 128;
                for (UINT i = 0; i < use; ++i)
                {
                    const uint32_t bw = ((w >> i) + 3) / 4, bh = ((h >> i) + 3) / 4; D3DLOCKED_RECT lr;
                    if (SUCCEEDED(t->LockRect(i, &lr, nullptr, 0)))
                    { for (uint32_t y = 0; y < bh; ++y) memcpy((uint8_t*)lr.pBits + y * lr.Pitch, &d[o + (size_t)y * bw * block], bw * block); t->UnlockRect(i); }
                    o += (size_t)bw * bh * block;
                }
                return t;
            }
            t = nullptr;
        }
    }
    // Targa (24 / 32 bits) and 8-bit PCX
    std::vector<uint32_t> px; int w = 0, h = 0;
    if (ReadGameFile((b + ".tga").c_str(), d) && d.size() > 34 && d[2] == 2 && (d[16] == 24 || d[16] == 32))
    {
        w = d[12] | d[13] << 8; h = d[14] | d[15] << 8; const int n = d[16] / 8; const size_t o = 18 + d[0];
        if (w > 0 && h > 0 && w <= 2048 && h <= 2048 && o + (size_t)w * h * n <= d.size())
        {
            px.resize((size_t)w * h);
            for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x)
            { const uint8_t* s = &d[o + ((size_t)(d[17] & 0x20 ? y : h - 1 - y) * w + x) * n]; px[(size_t)y * w + x] = (n == 4 ? (uint32_t)s[3] : 255u) << 24 | s[2] << 16 | s[1] << 8 | s[0]; }
        }
    }
    else if (ReadGameFile((b + ".pcx").c_str(), d) && d.size() > 128 + 769 && d[0] == 10 && d[3] == 8 && d[65] == 1)
    {
        w = (d[8] | d[9] << 8) - (d[4] | d[5] << 8) + 1; h = (d[10] | d[11] << 8) - (d[6] | d[7] << 8) + 1; const int line = d[66] | d[67] << 8;
        const size_t end = d.size() - 768; const uint8_t* pal = &d[end];
        if (w > 0 && h > 0 && w <= 2048 && h <= 2048 && line >= w)
        {
            px.assign((size_t)w * h, 0xFF000000); size_t o = 128;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < line && o < end; )
                { int c = 1; uint8_t q = d[o++]; if ((q & 0xC0) == 0xC0 && o < end) { c = q & 0x3F; q = d[o++]; } for (; c > 0 && x < line; --c, ++x) if (x < w) px[(size_t)y * w + x] = 0xFF000000u | pal[q * 3] << 16 | pal[q * 3 + 1] << 8 | pal[q * 3 + 2]; }
        }
    }
    // the Comanche's tail fan is a white shape on black: how solid it is, not its colour
    if (!_stricmp(base, "krotort")) for (uint32_t& c : px) c = (c & 255) << 24 | 0x2A2C2E;
    if (px.empty() || (w & (w - 1)) || (h & (h - 1)) || FAILED(g_dev->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t))) return nullptr;
    D3DLOCKED_RECT lr;
    if (SUCCEEDED(t->LockRect(0, &lr, nullptr, 0))) { for (int y = 0; y < h; ++y) memcpy((uint8_t*)lr.pBits + y * lr.Pitch, &px[(size_t)y * w], w * 4); t->UnlockRect(0); }
    return t;
}
static bool MvParse(const std::vector<uint8_t>& d, size_t n, MvData& m, std::vector<std::string>& names)
{
    bool bad = false;
    auto u = [&](size_t o) -> uint32_t { uint32_t v = 0; if (o + 4 > n) bad = true; else memcpy(&v, &d[o], 4); return v; };
    auto fl = [&](size_t o) -> float { float v = 0; if (o + 4 > n) bad = true; else memcpy(&v, &d[o], 4); return v == v && fabsf(v) < 1e6f ? v : 0.0f; };
    if (n < 0x200 || d[0] != 'G' || d[1] != 'P' || (d[2] != 'M' && d[2] != 'S')) return false;
    const bool people = d[2] == 'S'; const size_t st = people ? 48 : 44;
    const uint32_t nv = u(0x88), att = u(0xB0);
    if (att > 1000 || nv > 65000 || !u(0x1C)) return false;
    size_t o = 0xEC + (size_t)att * 48; const uint32_t nt = u(o); if (nt > 1000) return false;
    o += 4 + (size_t)nt * 60; const uint32_t cs = u(o + 4); if (bad || cs > n) return false;
    o += 0x88 + cs; if (o + (size_t)nv * st + 0x88 > n) return false;
    m.v.resize(nv);
    for (uint32_t i = 0; i < nv; ++i)
    {
        const size_t p = o + i * st, q = p + (people ? 16 : 12); MvVert& v = m.v[i];
        v.x = fl(p); v.y = fl(p + 4); v.z = fl(p + 8); v.nx = fl(q); v.ny = fl(q + 4); v.nz = fl(q + 8); v.u = fl(q + 16); v.v = fl(q + 20);
    }
    o += (size_t)nv * st;
    const uint32_t nm = u(o + 8), np = u(o + 0x10), nb = u(o + 0x18), flags = u(o + 0x50);
    if (nm > 200 || np > 400 || nb > 2000) return false;
    o += 0x88 + (size_t)nb * 12;
    struct Grp { int part; uint32_t a, b; }; std::vector<Grp> g;
    std::vector<uint32_t> cnt(np);
    for (uint32_t i = 0; i < np; ++i, o += 0x48) { MvPart p = { { fl(o + 0x1C), fl(o + 0x20), fl(o + 0x24) }, -1, 0, 0, 0 }; m.parts.push_back(p); cnt[i] = u(o + 4); }
    if (flags & 1) { cnt.assign(1, u(o + 4)); o += 0x1C; if (m.parts.empty()) return false; }
    for (size_t i = 0; i < cnt.size(); ++i) { if (cnt[i] > 500) return false; for (uint32_t j = 0; j < cnt[i]; ++j, o += 32) g.push_back({ (int)i, u(o + 4), u(o + 12) }); }
    const size_t hd = flags & 1 ? 0x30 : 0x28;
    for (const Grp& q : g)
    {
        if (q.a + q.b > 2000 || bad) return false;
        for (uint32_t t = 0; t < q.a + q.b; ++t)
        {
            MvRun r; r.part = q.part; r.mat = (int)u(o); const uint32_t c = u(o + 8) & 0xFFFF; r.strip = u(o + 12) == 1; r.base = u(o + 0x10); r.count = 0;
            if (bad || o + hd + c * 2 > n || (uint32_t)r.mat >= nm) return false;
            r.idx.resize(c); if (c) memcpy(r.idx.data(), &d[o + hd], c * 2);
            for (uint16_t x : r.idx) { if (r.base + x >= nv) return false; if (x + 1u > r.count) r.count = x + 1u; }
            if (c >= 3) m.runs.push_back(r);
            o += hd + c * 2;
        }
    }
    if (o + (size_t)nm * 0x98 > n) return false;
    for (uint32_t i = 0; i < nm; ++i, o += 0x98)
    {
        char nmz[17] = {}; memcpy(nmz, &d[o], 16); for (char* c = nmz; *c; ++c) *c = (char)tolower((unsigned char)*c);
        MvMat t = {}; t.blend = d[o + 0x3C] == 2; t.test = (d[o + 0x10] & 2) != 0; t.ref = d[o + 0x3B];
        const std::string s = nmz; auto has = [&](const char* w) { return s.compare(0, strlen(w), w) == 0; };
        const bool glow = has("kflash") || has("qflash") || has("fglare");          // muzzle flashes and the like
        t.skip = glow || has("nodraw");
        if (has("noname"))
        {   // plain colour (tinted glass)
            if (!d[o + 0x2C] && !d[o + 0x2D] && !d[o + 0x2E]) t.skip = true;
            t.colour = (DWORD)(t.blend ? d[o + 0x3A] : 255) << 24 | d[o + 0x2E] << 16 | d[o + 0x2D] << 8 | d[o + 0x2C];
            names.push_back("");
        }
        else names.push_back(t.skip ? "" : s);
        m.mats.push_back(t);
    }
    return !bad;
}
// Rotors and propellers. The models have each of them twice: solid blades for a rotor that stands still, blurred ones
// for a fast one. Part numbers of both, the axis they turn around, its lean forward (radians), radians a second.
struct MvRotor { const char* file; int still, fast, axis; float tilt, speed; };
static const MvRotor kMvRotors[] = {
    { "coma", 14, 15, 1, 0.0873f, 5 }, { "coma", 16, 17, 0, 0, 14 }, { "coma2", 14, 15, 1, 0.0873f, 5 }, { "coma2", 16, 17, 0, 0, 14 },
    { "coma3", 14, 15, 1, 0.0873f, 5 }, { "coma3", 16, 17, 0, 0, 14 }, { "comaai", 14, 15, 1, 0.0873f, 5 }, { "comaai", 16, 17, 0, 0, 14 },
    { "fapache", 4, 1, 1, 0, 5 }, { "fapache", 5, 2, 0, 0, 14 }, { "eah6a", 1, 2, 1, 0, 5 }, { "eah6a", 3, 4, 0, 0, 14 },
    { "fblkhawk", 1, 2, 1, 0, 5 }, { "fblkhawk", 3, 4, 0, 0, 14 }, { "fseahawk", 1, 2, 1, 0, 5 }, { "fseahawk", 3, 4, 0, 0, 14 },
    { "fchnook", 1, 2, 1, 0, 5 }, { "fchnook", 3, 4, 1, 0, -5 }, { "ehind", 1, 2, 1, 0, 5 }, { "ehind", 3, 4, 0, 0, 14 },
    { "ehavoc", 1, 2, 1, 0, 5 }, { "ehavoc", 3, 4, 0, 0, 14 }, { "ehoakum", 1, 7, 1, 0, 5 }, { "ehoakum", 2, 8, 1, 0, -5 },
    { "ehelix", 1, 3, 1, 0, 5 }, { "ehelix", 2, 4, 1, 0, -5 }, { "ecessna", 1, 2, 2, 0, 14 }, { "flcac", 2, 3, 2, 0, 14 }, { "flcac", 4, 5, 2, 0, -14 } };
static void MvMeasure(MvData& m)
{
    const size_t np = m.parts.size(); std::vector<float> lo(np * 3, 1e9f), hi(np * 3, -1e9f);
    float L[3] = { 1e9f, 1e9f, 1e9f }, H[3] = { -1e9f, -1e9f, -1e9f }; m.tris = 0;
    for (const MvRun& r : m.runs)
    {
        if (m.mats[r.mat].skip) continue;
        m.tris += r.strip ? (int)r.idx.size() - 2 : (int)r.idx.size() / 3;
        for (uint16_t x : r.idx)
        {
            const float* p = &m.v[r.base + x].x;
            for (int k = 0; k < 3; ++k) { float& a = lo[r.part * 3 + k]; float& b = hi[r.part * 3 + k]; if (p[k] < a) a = p[k]; if (p[k] > b) b = p[k]; if (p[k] < L[k]) L[k] = p[k]; if (p[k] > H[k]) H[k] = p[k]; }
        }
    }
    if (H[0] < L[0]) for (int k = 0; k < 3; ++k) L[k] = H[k] = 0;
    float rr = 0; for (int k = 0; k < 3; ++k) { m.lo[k] = L[k]; m.hi[k] = H[k]; m.mid[k] = (L[k] + H[k]) / 2; rr += (H[k] - L[k]) * (H[k] - L[k]); }
    m.radius = sqrtf(rr) / 2; if (m.radius < 0.05f) m.radius = 0.05f;
    // v71: rotors and propellers, from the list (guessing by shape also found wheels and torn-off wings)
    for (const MvRotor& q : kMvRotors)
        if (!_stricmp(q.file, m.file.c_str()) && q.still < (int)np && q.fast < (int)np)
            for (int f = 0; f < 2; ++f) { MvPart& t = m.parts[f ? q.fast : q.still]; t.axis = q.axis; t.speed = q.speed; t.tilt = q.tilt; t.show = 1 + f; m.rotors = true; }
}
static const MvModel* MvCur() { return g_mvSel >= 0 && g_mvSel < (int)g_mvList.size() ? &kMvModels[g_mvList[g_mvSel]] : nullptr; }
static const char* MvFileFor(const MvModel* k, int state) { return !k ? nullptr : state == 1 ? k->damaged : state == 2 ? k->destroyed : k->file; }
static void MvLoad(bool keepView)
{
    const MvModel* k = MvCur(); const char* f = MvFileFor(k, g_mvState);
    if (!f) { g_mvState = 0; f = MvFileFor(k, 0); }
    if (!f) return;
    if (g_mv.ok && g_mv.file == f) return;
    const float oldR = g_mv.radius;
    MvFree(); g_mv.file = f;
    std::vector<uint8_t> d; std::vector<std::string> names;
    if (!ReadGameFile((std::string(f) + ".3di").c_str(), d) || !MvParse(d, d.size(), g_mv, names))
    { MvFree(); g_mv.file = f; Log("[Viewer] %s.3di: %s", f, d.empty() ? "not found" : "couldn't be read"); g_ovDirty = true; return; }
    MvMeasure(g_mv);
    int miss = 0;
    for (size_t i = 0; i < names.size(); ++i)
        if (!names[i].empty())
        {
            for (size_t j = 0; j < i; ++j) if (names[j] == names[i] && g_mv.mats[j].tex) { g_mv.mats[i].tex = g_mv.mats[j].tex; g_mv.mats[i].tex->AddRef(); break; }
            if (!g_mv.mats[i].tex) g_mv.mats[i].tex = MvTexture(names[i].c_str());
            if (!g_mv.mats[i].tex) { ++miss; g_mv.mats[i].colour = 0xFF808080; if (g_mv.mats[i].blend) g_mv.mats[i].skip = true; }
        }
    g_mv.ok = true;
    if (!keepView) { g_mvZoom = 1.0f; g_mvPanX = g_mvPanY = 0; }
    else if (oldR > 0) { g_mvPanX *= g_mv.radius / oldR; g_mvPanY *= g_mv.radius / oldR; }
    static int logs = 0; if (logs++ < 60 || miss) Log("[Viewer] %s: %d triangles, %d materials%s", f, g_mv.tris, (int)g_mv.mats.size(), miss ? " (a texture is missing)" : "");
    g_ovDirty = true;
}
static void MvShowSel() { if (g_mvSel < g_mvScroll) g_mvScroll = g_mvSel; if (g_mvSel >= g_mvScroll + g_mvRows) g_mvScroll = g_mvSel - g_mvRows + 1; if (g_mvScroll < 0) g_mvScroll = 0; g_ovDirty = true; }
static void MvSetCat(int c)
{
    const int n = (int)(sizeof kMvCats / sizeof kMvCats[0]); g_mvCat = (c % n + n) % n;
    g_mvList.clear(); for (int i = 0; i < (int)(sizeof kMvModels / sizeof kMvModels[0]); ++i) if (kMvModels[i].cat == g_mvCat) g_mvList.push_back(i);
    g_mvSel = g_mvScroll = 0; MvLoad(false); MvShowSel();
}
static void MvSelect(int i) { const int n = (int)g_mvList.size(); if (!n) return; g_mvSel = (i % n + n) % n; MvLoad(false); MvShowSel(); }
static void MvCondition(int dir)
{
    for (int k = 0; k < 3; ++k) { g_mvState = (g_mvState + dir + 3) % 3; if (MvFileFor(MvCur(), g_mvState)) break; }
    MvLoad(true); g_ovDirty = true;
}
static void MvStep(int row, int dir)              // the four rows above the list
{
    if (row == 0) MvSetCat(g_mvCat + dir);
    else if (row == 1) MvCondition(dir);
    else if (row == 2) g_mvSpin = !g_mvSpin;
    else if (row == 3) g_mvTurn = !g_mvTurn;
    g_ovDirty = true;
}
static void MvDraw(IDirect3DDevice8* dev, UINT W, UINT H, UINT left)     // in OvDraw's scene, before the panel
{
    if (left + 64 > W) return;
    static LARGE_INTEGER hz = {}, last = {}; LARGE_INTEGER now; QueryPerformanceCounter(&now); if (!hz.QuadPart) QueryPerformanceFrequency(&hz);
    double dt = last.QuadPart ? (double)(now.QuadPart - last.QuadPart) / hz.QuadPart : 0; last = now; if (dt > 0.1) dt = 0.1;
    if (g_mvSpin) g_mvAngle += dt;
    if (g_mvTurn && GetTickCount() - g_mvTouched > 2500) g_mvYaw += (float)(dt * 0.35);
    D3DVIEWPORT8 vp = { left, 0, W - left, H, 0.0f, 1.0f };
    dev->SetViewport(&vp);
    IDirect3DSurface8* zs = nullptr; const bool depth = SUCCEEDED(dev->GetDepthStencilSurface(&zs)) && zs; if (zs) zs->Release();
    dev->Clear(0, nullptr, D3DCLEAR_TARGET | (depth ? D3DCLEAR_ZBUFFER : 0), 0xFF1C2838, 1.0f, 0);
    struct V { float x, y, z, rhw; DWORD c; };
    const float L = left - 0.5f, R = W - 0.5f, B = H - 0.5f;
    V bg[4] = { { L, -0.5f, 1, 1, 0xFF16202E }, { R, -0.5f, 1, 1, 0xFF16202E }, { L, B, 1, 1, 0xFF4A5A70 }, { R, B, 1, 1, 0xFF4A5A70 } };
    for (DWORD i = 0; i < 2; ++i) dev->SetTexture(i, nullptr);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG2); dev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG2); dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    dev->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, bg, sizeof(V));
    if (!g_mv.ok || g_mv.runs.empty()) return;

    const float r = g_mv.radius, asp = (float)(W - left) / H, fov = 0.62f, tv = tanf(fov / 2), th = tv * asp;
    // far enough back for the whole model from every side: half its width all round, and its height
    const float dx = g_mv.hi[0] - g_mv.lo[0], dy = g_mv.hi[1] - g_mv.lo[1], dz = g_mv.hi[2] - g_mv.lo[2], round = sqrtf(dx * dx + dz * dz) / 2;
    const float up = dy / 2 * cosf(g_mvPitch) + round * fabsf(sinf(g_mvPitch)), fit = up / tv > round / th ? up / tv : round / th;
    const float dist = (fit * 0.98f + round * 0.35f) * g_mvZoom, zn = dist - r * 3 > r * 0.02f ? dist - r * 3 : r * 0.02f, zf = dist + r * 12;
    const float cy = cosf(g_mvYaw), sy = sinf(g_mvYaw), cp = cosf(g_mvPitch), sp = sinf(g_mvPitch);
    // camera on a sphere around the middle, looking at it
    const float fx = -sy * cp, fy = -sp, fz = -cy * cp, rx = -cy, rz = sy;        // forward, right
    const float ux = fy * rz, uy = fz * rx - fx * rz, uz = -fy * rx;              // up = forward x right
    const float tx = g_mv.mid[0] - rx * g_mvPanX - ux * g_mvPanY, ty = g_mv.mid[1] - uy * g_mvPanY, tz = g_mv.mid[2] - rz * g_mvPanX - uz * g_mvPanY;
    const float ex = tx - fx * dist, ey = ty - fy * dist, ez = tz - fz * dist;
    D3DMATRIX id = {}; id._11 = id._22 = id._33 = id._44 = 1;
    D3DMATRIX vw = id; vw._11 = rx; vw._21 = 0; vw._31 = rz; vw._12 = ux; vw._22 = uy; vw._32 = uz; vw._13 = fx; vw._23 = fy; vw._33 = fz;
    vw._41 = -(rx * ex + rz * ez); vw._42 = -(ux * ex + uy * ey + uz * ez); vw._43 = -(fx * ex + fy * ey + fz * ez);
    D3DMATRIX pj = {}; pj._22 = 1 / tanf(fov / 2); pj._11 = pj._22 / asp; pj._33 = zf / (zf - zn); pj._34 = 1; pj._43 = -zn * zf / (zf - zn);
    dev->SetTransform(D3DTS_WORLD, &id); dev->SetTransform(D3DTS_VIEW, &vw); dev->SetTransform(D3DTS_PROJECTION, &pj);
    dev->SetRenderState(D3DRS_ZENABLE, depth ? D3DZB_TRUE : D3DZB_FALSE); dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE); dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    dev->SetRenderState(D3DRS_ZBIAS, 0); dev->SetRenderState(D3DRS_SHADEMODE, D3DSHADE_GOURAUD); dev->SetRenderState(D3DRS_CLIPPING, TRUE); dev->SetRenderState(D3DRS_VERTEXBLEND, D3DVBF_DISABLE);
    dev->SetRenderState(D3DRS_CLIPPLANEENABLE, 0); dev->SetRenderState(D3DRS_INDEXEDVERTEXBLENDENABLE, FALSE);
    // a grid on the ground, in round metres
    {
        float s = powf(10.0f, floorf(log10f(r))); if (r / s > 5) s *= 2; else if (r / s < 2) s *= 0.5f;
        struct G { float x, y, z; DWORD c; }; std::vector<G> g; const int n = 12; const float y = g_mv.lo[1], x0 = floorf(g_mv.mid[0] / s) * s, z0 = floorf(g_mv.mid[2] / s) * s;
        for (int i = -n; i <= n; ++i)
            for (int j = -n; j < n; ++j)                            // in pieces, so that it can fade out
            {
                auto c = [&](int a, int b) { const float q = sqrtf((float)(a * a + b * b)) / n; const DWORD al = q >= 1 ? 0 : (DWORD)((1 - q) * (i % 5 == 0 ? 110 : 60)); return al << 24 | 0xA8C4E8; };
                g.push_back({ x0 + i * s, y, z0 + j * s, c(i, j) }); g.push_back({ x0 + i * s, y, z0 + (j + 1) * s, c(i, j + 1) });
                g.push_back({ x0 + j * s, y, z0 + i * s, c(i, j) }); g.push_back({ x0 + (j + 1) * s, y, z0 + i * s, c(i, j + 1) });
            }
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE); dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        dev->SetVertexShader(D3DFVF_XYZ | D3DFVF_DIFFUSE);
        dev->DrawPrimitiveUP(D3DPT_LINELIST, (UINT)g.size() / 2, g.data(), sizeof(G));
        dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
    }
    dev->SetVertexShader(D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_TEX1);
    dev->SetRenderState(D3DRS_LIGHTING, TRUE); dev->SetRenderState(D3DRS_NORMALIZENORMALS, TRUE); dev->SetRenderState(D3DRS_COLORVERTEX, FALSE); dev->SetRenderState(D3DRS_SPECULARENABLE, FALSE);
    dev->SetRenderState(D3DRS_LOCALVIEWER, FALSE); dev->SetRenderState(D3DRS_AMBIENT, 0xFF62666E);
    D3DLIGHT8 l = {}; l.Type = D3DLIGHT_DIRECTIONAL; l.Diffuse = { 0.95f, 0.92f, 0.85f, 1 };
    l.Direction = { fx * 0.55f + rx * 0.55f, -0.75f, fz * 0.55f + rz * 0.55f }; dev->SetLight(0, &l); dev->LightEnable(0, TRUE);      // over the left shoulder
    l.Diffuse = { 0.22f, 0.26f, 0.34f, 1 }; l.Direction = { -rx * 0.8f, 0.25f, -rz * 0.8f }; dev->SetLight(1, &l); dev->LightEnable(1, TRUE);
    for (DWORD i = 2; i < 8; ++i) dev->LightEnable(i, FALSE);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE); dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    dev->SetTextureStageState(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR); dev->SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR); dev->SetTextureStageState(0, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
    dev->SetTextureStageState(0, D3DTSS_ADDRESSU, D3DTADDRESS_WRAP); dev->SetTextureStageState(0, D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);
    dev->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0); dev->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    dev->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL);
    for (int pass = 0; pass < 2; ++pass)                             // solid, then see-through
    {
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, pass ? TRUE : FALSE); dev->SetRenderState(D3DRS_ZWRITEENABLE, pass ? FALSE : TRUE);
        int part = -2;
        for (const MvRun& q : g_mv.runs)
        {
            const MvMat& m = g_mv.mats[q.mat];
            if (m.skip || m.blend != (pass == 1)) continue;
            { const int sh = g_mv.parts[q.part].show; if (sh && sh != (g_mvSpin ? 2 : 1)) continue; }
            if (q.part != part)
            {
                part = q.part; const MvPart& p = g_mv.parts[part]; D3DMATRIX w = id;
                if (p.axis >= 0 && p.show == 2)
                {
                    const float a = (float)fmod(g_mvAngle * p.speed, 6.283185307), c = cosf(a), s = sinf(a);
                    if (p.axis == 0) { w._22 = c; w._23 = s; w._32 = -s; w._33 = c; } else if (p.axis == 1)
                    {   // around the mast, which may lean forward: n = (0, cos, sin) of the lean
                        const float ny = cosf(p.tilt), nz = sinf(p.tilt), t = 1 - c;
                        w._11 = c; w._12 = nz * s; w._13 = -ny * s; w._21 = -nz * s; w._22 = c + ny * ny * t; w._23 = ny * nz * t; w._31 = ny * s; w._32 = ny * nz * t; w._33 = c + nz * nz * t;
                    }
                    else { w._11 = c; w._12 = s; w._21 = -s; w._22 = c; }
                    const float* v = p.piv;
                    w._41 = v[0] - (v[0] * w._11 + v[1] * w._21 + v[2] * w._31); w._42 = v[1] - (v[0] * w._12 + v[1] * w._22 + v[2] * w._32); w._43 = v[2] - (v[0] * w._13 + v[1] * w._23 + v[2] * w._33);
                }
                dev->SetTransform(D3DTS_WORLD, &w);
            }
            D3DMATERIAL8 mt = {}; const DWORD c = m.tex ? 0xFFFFFFFF : m.colour;
            mt.Diffuse = { (c >> 16 & 255) / 255.0f, (c >> 8 & 255) / 255.0f, (c & 255) / 255.0f, (c >> 24) / 255.0f }; mt.Ambient = mt.Diffuse;
            dev->SetMaterial(&mt); dev->SetTexture(0, m.tex);
            { const DWORD ad = pass && g_mv.parts[q.part].show == 2 ? D3DTADDRESS_CLAMP : D3DTADDRESS_WRAP; dev->SetTextureStageState(0, D3DTSS_ADDRESSU, ad); dev->SetTextureStageState(0, D3DTSS_ADDRESSV, ad); }   // a blurred disc reaches past its picture
            dev->SetTextureStageState(0, D3DTSS_COLOROP, m.tex ? D3DTOP_MODULATE : D3DTOP_SELECTARG2); dev->SetTextureStageState(0, D3DTSS_ALPHAOP, m.tex ? D3DTOP_SELECTARG1 : D3DTOP_SELECTARG2);
            dev->SetRenderState(D3DRS_ALPHATESTENABLE, m.test || pass ? TRUE : FALSE); dev->SetRenderState(D3DRS_ALPHAREF, m.test && m.ref ? m.ref : 4);
            dev->DrawIndexedPrimitiveUP(q.strip ? D3DPT_TRIANGLESTRIP : D3DPT_TRIANGLELIST, 0, q.count, q.strip ? (UINT)q.idx.size() - 2 : (UINT)q.idx.size() / 3, q.idx.data(), D3DFMT_INDEX16, &g_mv.v[q.base], sizeof(MvVert));
        }
    }
    // back to what the panel expects
    dev->SetRenderState(D3DRS_LIGHTING, FALSE); dev->SetRenderState(D3DRS_ZENABLE, FALSE); dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE); dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE); dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetTransform(D3DTS_WORLD, &id);
}

static void OvRender(int screenW, int screenH)
{
    double k = screenH / 1080.0; if (k < 0.6) k = 0.6;
    auto K = [&](double v) { int r = (int)(v * k + 0.5); return r < 1 ? 1 : r; };
    int page = g_menuPage;
    bool mission = InMission();
    int w, h;
    w = K(560); h = screenH;                       // v50: every page is a sidebar on the left
    if (w > screenW - 8) w = screenW - 8;
    const bool solid = page == PG_VIEW;             // v71: over the main menu, which mustn't be seen behind it
    if (h > screenH - 8 && !solid) h = screenH - 8;
    int tw = 1, th = 1; while (tw < w) tw <<= 1; while (th < h) th <<= 1;
    if (!g_ovTex || tw != g_ovTexW || th != g_ovTexH)
    {
        if (g_ovTex) { g_ovTex->Release(); g_ovTex = nullptr; }
        if (FAILED(g_dev->CreateTexture(tw, th, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_ovTex))) { g_ovTex = nullptr; return; }
        g_ovTexW = tw; g_ovTexH = th;
    }
    g_ovForH = screenH; g_ovForW = screenW;
    g_ovW = w; g_ovH = h;
    g_uiX = 0; g_uiY = 0;
    g_hitCount = 0;

    BITMAPINFO bi = {}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bmp = dc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    if (!dc || !bmp || !bits) { if (bmp) DeleteObject(bmp); if (dc) DeleteDC(dc); return; }
    HGDIOBJ oldBmp = SelectObject(dc, bmp);
    // v49: headings and buttons in the game's own menu font (Serpentine) when fonts\Serpentine.ttf is loaded,
    // like the main menu; option rows stay Arial, as in the game's option screens
    const char* headFace = g_haveSerpentine ? "Serpentine" : "Arial";
    int headWeight = g_haveSerpentine ? FW_NORMAL : FW_BOLD;
    HFONT title = CreateFontA(-K(40), 0, 0, 0, headWeight, 0, 0, 0, ANSI_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, headFace);
    HFONT big   = CreateFontA(-K(28), 0, 0, 0, headWeight, 0, 0, 0, ANSI_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, headFace);
    HFONT tab   = CreateFontA(-K(24), 0, 0, 0, headWeight, 0, 0, 0, ANSI_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, headFace);
    HFONT tabS  = CreateFontA(-K(21), 0, 0, 0, headWeight, 0, 0, 0, ANSI_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, headFace);
    HFONT sect  = CreateFontA(-K(16), 0, 0, 0, headWeight, 0, 0, 0, ANSI_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, headFace);
    HFONT lab   = CreateFontA(-K(21), 0, 0, 0, FW_NORMAL, 0, 0, 0, ANSI_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Arial");
    HFONT val   = CreateFontA(-K(20), 0, 0, 0, FW_BOLD,   0, 0, 0, ANSI_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Arial");
    HFONT small = CreateFontA(-K(17), 0, 0, 0, FW_NORMAL, 0, 0, 0, ANSI_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Arial");
    HGDIOBJ oldFont = SelectObject(dc, title);
    SetBkMode(dc, TRANSPARENT);

    FillBox(dc, 0, 0, w, h, kPanel);
    for (int gy = K(40); gy < h; gy += K(40)) FillBox(dc, 0, gy, w, gy + 1, RGB(20, 44, 82));   // faint grid like the game's
    for (int gx = K(40); gx < w; gx += K(40)) FillBox(dc, gx, 0, gx + 1, h, RGB(20, 44, 82));
    Frame(dc, 0, 0, w, h, K(3) > 2 ? K(3) : 2, kEdge);
    int pad = K(40);
    auto Header = [&](const char* t) {
        SelectObject(dc, title);
        Text(dc, t, pad, K(26), w - pad, K(86), DT_LEFT, RGB(255, 255, 255));
        FillBox(dc, pad, K(96), w - pad, K(98), kEdge);
    };

    if (page == PG_MAIN)
    {
        Header(mission ? "PAUSED" : "C4 WIDESCREEN");
        int n; const int* acts = MainActs(mission, n);
        int y = K(132);
        for (int i = 0; i < n; ++i)
        {
            int a = acts[i];
            const char* name = a == A_RESUME ? (mission ? "RESUME" : "CLOSE") : a == A_OPTIONS ? "OPTIONS" : a == A_RESTART ? "RESTART MISSION" : "QUIT MISSION";
            Button(dc, big, pad, y, w - pad, y + K(64), name, a, 0, g_focus == i);
            y += K(84);
        }
        SelectObject(dc, small);
        Text(dc, "WIDESCREEN MOD " C4WS_VERSION, pad, h - K(60), w - pad, h - K(28), DT_LEFT, kDim);
    }
    else if (page == PG_CONF_RESTART || page == PG_CONF_QUIT || page == PG_CONF_RESET || page == PG_CONF_CTRL)
    {
        Header(page == PG_CONF_RESTART ? "RESTART MISSION?" : page == PG_CONF_QUIT ? "QUIT MISSION?" : page == PG_CONF_CTRL ? "RESET CONTROLS?" : "RESET BINDINGS?");
        SelectObject(dc, lab);
        Text(dc, page == PG_CONF_RESTART ? "Progress in this mission will be lost." : page == PG_CONF_QUIT ? "You will leave the mission." : page == PG_CONF_CTRL ? "Axes, inverts, throttle hold and mouse. Bindings stay." :
             "Every key and button goes back to its default.",
             pad, K(112), w - pad, K(150), DT_LEFT, kLabel);
        int bw = (w - pad * 2 - K(20)) / 2;
        Button(dc, big, pad, K(172), pad + bw, K(236), "YES", A_YES, 0, g_focus == 0);
        Button(dc, big, w - pad - bw, K(172), w - pad, K(236), "NO", A_NO, 0, g_focus == 1);
    }
    else if (page == PG_VIEW)                                   // v70
    {
        Header("MODEL VIEWER");
        const MvModel* cur = MvCur();
        int boxW = K(290), rowH = K(32), step = K(37), y = K(116); char b[96];
        snprintf(b, sizeof b, "%s", kMvCats[g_mvCat]);
        OptRow(dc, lab, val, pad, w - pad, y, rowH, boxW, "Category", b, A_VPREV, A_VBOX, A_VNEXT, 0, false, false); y += step;
        const bool alt = cur && (cur->damaged || cur->destroyed);
        OptRow(dc, lab, val, pad, w - pad, y, rowH, boxW, "Condition", !alt ? "Intact (only)" : g_mvState == 1 ? "Damaged" : g_mvState == 2 ? "Destroyed" : "Intact", A_VPREV, A_VBOX, A_VNEXT, 1, false, false); y += step;
        OptRow(dc, lab, val, pad, w - pad, y, rowH, boxW, "Rotors", !g_mv.rotors ? "None" : g_mvSpin ? "Turning" : "Still", A_VPREV, A_VBOX, A_VNEXT, 2, false, false); y += step;
        OptRow(dc, lab, val, pad, w - pad, y, rowH, boxW, "Turntable", g_mvTurn ? "On" : "Off", A_VPREV, A_VBOX, A_VNEXT, 3, false, false); y += step + K(6);
        const int n = (int)g_mvList.size(); snprintf(b, sizeof b, "%d OF %d", n ? g_mvSel + 1 : 0, n);
        Section(dc, sect, pad, w - pad, y, y + K(20), b); y += K(28);
        const int foot = h - K(210), rs = K(31), sbW = K(10), sbX = w - pad - sbW, x1 = sbX - K(8);
        int vis = (foot - y) / rs; if (vis < 1) vis = 1;
        g_mvRows = vis; const int maxS = n > vis ? n - vis : 0;
        if (g_mvScroll > maxS) g_mvScroll = maxS; if (g_mvScroll < 0) g_mvScroll = 0;
        SelectObject(dc, lab);
        for (int i = 0; i < vis && g_mvScroll + i < n; ++i)
        {
            const int k = g_mvScroll + i, t = y + i * rs; const bool on = k == g_mvSel, hv = Hovered(A_MV_ITEM, k);
            if (on || hv) FillBox(dc, pad - K(10), t, x1, t + rs - 1, on ? RGB(44, 92, 172) : kRowHi);
            TextCut(dc, kMvModels[g_mvList[k]].name, pad, t, x1 - K(6), t + rs - 1, on || hv ? RGB(255, 255, 255) : kLabel);
            AddHit(pad - K(10), t, x1, t + rs, A_MV_ITEM, k);
        }
        g_sbMax = maxS;
        if (maxS > 0)
        {
            const int sh = vis * rs, th = sh * vis / n > K(24) ? sh * vis / n : K(24), ty = y + (int)((long long)(sh - th) * g_mvScroll / maxS);
            FillBox(dc, sbX, y, sbX + sbW, y + sh, kBox);
            FillBox(dc, sbX, ty, sbX + sbW, ty + th, g_sbDrag ? RGB(255, 255, 255) : kAccent);
            g_sbX0 = sbX - K(6); g_sbX1 = sbX + sbW + K(6); g_sbTop = y; g_sbBot = y + sh; g_sbThumbY = ty; g_sbThumbH = th;
        }
        FillBox(dc, pad, foot + K(8), w - pad, foot + K(9), kRule);
        SelectObject(dc, small);
        if (g_mv.ok)
        {
            const float* a = g_mv.lo; const float* c = g_mv.hi; const float len = c[2] - a[2], wid = c[0] - a[0], hgt = c[1] - a[1]; const char* f = len < 10 && wid < 10 && hgt < 10 ? "%.2f m long, %.2f m wide, %.2f m high" : "%.1f m long, %.1f m wide, %.1f m high";
            snprintf(b, sizeof b, f, len, wid, hgt); Text(dc, b, pad, foot + K(16), w - pad, foot + K(40), DT_LEFT, kLabel);
            snprintf(b, sizeof b, "%d triangles   (%s.3di)", g_mv.tris, g_mv.file.c_str()); Text(dc, b, pad, foot + K(40), w - pad, foot + K(64), DT_LEFT, kDim);
        }
        else Text(dc, "This model couldn't be loaded.", pad, foot + K(16), w - pad, foot + K(40), DT_LEFT, kOrange);
        FillBox(dc, pad, foot + K(72), w - pad, foot + K(73), kRule);
        Text(dc, g_padUsed ? "Right stick: turn    Triggers: zoom" : "Drag: turn    Right drag: move    Wheel: zoom", pad, foot + K(80), w - pad, foot + K(104), DT_LEFT, kDim);
        Text(dc, g_padUsed ? "LB / RB: category    A: condition    X: rotors" : "Arrow keys: list, category    Enter: condition", pad, foot + K(104), w - pad, foot + K(128), DT_LEFT, kDim);
        Button(dc, tab, pad, h - K(72), pad + K(170), h - K(26), "BACK", A_BACK, 0, false);
    }
    else
    {
        // settings sidebar: the game stays visible next to it
        if (page == PG_BIND) Header("BINDINGS");
        else
        {
            Header("OPTIONS");
            int tx = pad;
            tx += Tab(dc, tabS, tx, K(118), K(148), K(3), "GRAPHICS", A_TAB_GFX, page == PG_GFX) + K(26);
            tx += Tab(dc, tabS, tx, K(118), K(148), K(3), "AUDIO", A_TAB_AUDIO, page == PG_AUDIO) + K(26);
            tx += Tab(dc, tabS, tx, K(118), K(148), K(3), "CONTROLS", A_TAB_CTRL, page == PG_CTRL) + K(26);
            Tab(dc, tabS, tx, K(118), K(148), K(3), "MOD", A_TAB_MOD, page == PG_MOD);
        }
        bool anyNote = false;
        int boxW = K(236), rowH = K(34), step = K(38), secH = K(26), secGap = K(10), y = K(172);
        int footer = h - K(124);
        if (page == PG_GFX)
        {
            int groups = (int)(sizeof kGfxGroups / sizeof kGfxGroups[0]);
            int need = OV_MENU_COUNT * step + groups * (secH + secGap);
            if (y + need > footer && OV_MENU_COUNT > 0)       // short screens: squeeze the rows a little
            {
                int s2 = (footer - y - groups * (secH + secGap)) / OV_MENU_COUNT;
                if (s2 < step) { step = s2 < K(28) ? K(28) : s2; rowH = step * 9 / 10; }
            }
            int pos = 0;
            for (int gi = 0; gi < groups; ++gi)
            {
                Section(dc, sect, pad, w - pad, y, y + secH - K(6), kGfxGroups[gi].name);
                y += secH;
                for (int j = 0; j < kGfxGroups[gi].count && pos < OV_MENU_COUNT; ++j, ++pos)
                {
                    int item = kGfxOrder[pos];
                    const char* const* l; int c; OvLabels(item, &l, &c);
                    bool note = OvNote(item) != nullptr; anyNote |= note;
                    OptRow(dc, lab, val, pad, w - pad, y, rowH, boxW, kOvNames[item], l[OvGet(item)],
                           A_PREV, A_BOX, A_NEXT, pos, g_focus == pos, note, -1, OvIsMax(item));
                    y += step;
                }
                y += secGap;
            }
        }
        else if (page == PG_MOD)                                    // v61
        {
            Section(dc, sect, pad, w - pad, y, y + secH - K(6), "ENHANCEMENTS");
            y += secH;
            for (int pos = 0; pos < kModCount; ++pos)
            {
                if (pos == kModFirstView)
                {
                    y += secGap;
                    Section(dc, sect, pad, w - pad, y, y + secH - K(6), "VIEW");
                    y += secH;
                }
                int item = kModOrder[pos];
                const char* const* l; int c; OvLabels(item, &l, &c);
                bool note = OvNote(item) != nullptr; anyNote |= note;
                OptRow(dc, lab, val, pad, w - pad, y, rowH - K(3), boxW, kOvNames[item], l[OvGet(item)],
                       A_PREV, A_BOX, A_NEXT, pos, g_focus == pos, note);
                y += step - K(3);                                    // v72: two more rows
            }
            y += secGap;
            SelectObject(dc, small);
            Text(dc, "HD HUD, HD MFD, paperdoll and reflections change from the next mission.", pad, y, w - pad, y + K(26), DT_LEFT, kDim);
            Text(dc, "4:3 centred menus: after restarting. FOV keys: Bindings > Mod.", pad, y + K(26), w - pad, y + K(52), DT_LEFT, kDim);
        }
        else if (page == PG_CTRL)                                   // v55..v57
        {
            auto Norm = [](int a) -> double {
                if (a < 0 || a > 7 || g_axisMax[a] <= g_axisMin[a]) return 0.5;
                return (double)(g_axisNow[a] - g_axisMin[a]) / (g_axisMax[a] - g_axisMin[a]);
            };
            auto Row = [&](int id, const char* label, const char* value, double fill) {
                int r = 0; while (r < kCtrlRows - 1 && kCtrlAt[r] != id) ++r;            // v66: ids aren't in screen order
                OptRow(dc, lab, val, pad, w - pad, y, rowH - K(8), boxW, label, value, A_VPREV, A_VBOX, A_VNEXT, r, g_focus == r, false, fill);
                y += step - K(9);
            };
            auto Sec = [&](const char* name) { Section(dc, sect, pad, w - pad, y, y + secH - K(6), name); y += secH; };
            bool stickOn = StickSetting(0xF14), thrOn = UseAxis(0);
            char defT[24]; auto Def = [&](int a) -> const char* { snprintf(defT, sizeof defT, "Default (%s)", kAxisNames[a]); return defT; };
            Sec("JOYSTICK");
            Row(0, "Use joystick", stickOn ? "On" : "Off", -1);
            { const char* const* l; int c; OvLabels(OV_STICK, &l, &c); Row(1, "Device", l[OvGet(OV_STICK)], -1); }
            Row(14, "Fly with", !g_xpad ? "(Xbox pads only)" : AxesChosen() ? "Own axes" : g_flyLeft ? "Left stick" : "Right stick", -1);
            y += secGap - K(7);
            Sec("THROTTLE");
            Row(2, "Use stick throttle", thrOn ? "On" : "Off", -1);
            {
                int a = g_throttleAxis, live = AxisLive(0);
                double f = g_axisSeen ? Norm(live) : -1; if (f >= 0 && g_invThrottle) f = 1.0 - f;
                Row(3, "Axis", a >= 0 ? kAxisNames[a] : g_xpad ? Def(live) : "Game (Slider 1)", f);
            }
            Row(4, "Invert", g_invThrottle ? "On" : "Off", -1);
            Row(11, "Throttle hold", g_thrHold ? "On" : "Off", g_thrHold ? 1.0 - g_heldThr : -1);
            y += secGap - K(7);
            Sec("RUDDER");
            Row(10, "Use stick rudder", UseAxis(1) ? "On" : "Off", -1);
            {
                int a = g_rudderAxis, live = AxisLive(1);
                double f = g_axisSeen ? Norm(live) : -1; if (f >= 0 && g_invRudder) f = 1.0 - f;
                Row(5, "Axis", a >= 0 ? kAxisNames[a] : g_xpad ? Def(live) : "Game (Rz)", f);
            }
            Row(6, "Invert", g_invRudder ? "On" : "Off", -1);
            y += secGap - K(7);
            Sec("PITCH AND ROLL");
            for (int k = 2; k < 4; ++k)                             // v68
            {
                const bool pit = k == 2, inv = pit ? g_invPitch : g_invRoll; const int a = *kAxisSel[k];
                double f = g_axisSeen ? Norm(AxisLive(k)) : -1; if (f >= 0 && inv) f = 1.0 - f;
                Row(pit ? 12 : 13, pit ? "Pitch axis" : "Roll axis", a >= 0 ? kAxisNames[a] : Def(AxisLive(k)), f);
                Row(pit ? 7 : 8, pit ? "Invert pitch" : "Invert roll", inv ? "On" : "Off", -1);
            }
            y += secGap - K(7);
            Sec("MOUSE");
            Row(9, "Sensitivity", SensLabels()[g_sensIdx], -1);
            y += secGap - K(7);
            Sec("AXIS MONITOR");
            SelectObject(dc, small);
            if (!g_axisSeen) Text(dc, "No stick input yet - move the stick.", pad, y, w - pad, y + K(26), DT_LEFT, kDim);
            else
            {
                int colW = (w - pad * 2 - K(16)) / 2, bh = K(11), bstep = K(19), lw = K(64);
                for (int a = 0; a < 8; ++a)
                {
                    int cx = pad + (a / 4) * (colW + K(16)), cy = y + (a % 4) * bstep;
                    bool hot = g_axisMoved == a;
                    Text(dc, kAxisNames[a], cx, cy, cx + lw, cy + bstep, DT_LEFT, hot ? RGB(255, 255, 255) : kLabel);
                    int bl = cx + lw, br = cx + colW, bt = cy + (bstep - bh) / 2;
                    FillBox(dc, bl, bt, br, bt + bh, kBox);
                    FillBox(dc, bl + 2, bt + 2, bl + 2 + (int)((br - bl - 4) * Norm(a)), bt + bh - 2, hot ? kOrange : RGB(44, 92, 172));
                    Frame(dc, bl, bt, br, bt + bh, 1, hot ? kOrange : kBoxEdge);
                }
            }
            // the bindings button sits above the footer
            FillBox(dc, pad, h - K(198), w - pad, h - K(197), kRule);
            Button(dc, tabS, pad, h - K(182), w - pad, h - K(136), "KEY AND BUTTON BINDINGS", A_BIND_OPEN, 0, g_focus == kCtrlRows);
        }
        else if (page == PG_BIND)                                   // v56 / v57
        {
            HFONT rowf = CreateFontA(-K(19), 0, 0, 0, FW_NORMAL, 0, 0, 0, ANSI_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Arial");
            HFONT cellf = CreateFontA(-K(17), 0, 0, 0, FW_BOLD, 0, 0, 0, ANSI_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Arial");
            int sbW = K(10), sbX = w - pad - sbW;                         // scrollbar on the right
            int stR = sbX - K(10), stL = stR - K(108), kR = stL - K(8), kL = kR - K(108);
            int hy = K(150);
            SelectObject(dc, sect);
            Text(dc, "ACTION", pad, K(112), kL, hy - K(6), DT_LEFT, kAccent);
            Text(dc, "KEY", kL, K(112), kR, hy - K(6), DT_CENTER, kAccent);
            Text(dc, "STICK", stL, K(112), stR, hy - K(6), DT_CENTER, kAccent);
            FillBox(dc, pad, hy, w - pad, hy + 1, kRule);
            int y0 = hy + K(10), rstep = K(31), rh = K(27), listBottom = h - K(130);
            int visible = (listBottom - y0) / rstep; if (visible < 1) visible = 1;
            int n = (int)g_bindRows.size();
            int maxScroll = n > visible ? n - visible : 0;
            g_bindVisible = visible;
            if (g_bindScroll > maxScroll) g_bindScroll = maxScroll;
            if (g_bindScroll < 0) g_bindScroll = 0;
            if (n == 0) { SelectObject(dc, lab); Text(dc, "No pilot loaded.", pad, y0, w - pad, y0 + K(30), DT_LEFT, kDim); }
            for (int vi = 0; vi < visible && g_bindScroll + vi < n; ++vi)
            {
                int ri = g_bindScroll + vi, ry = y0 + vi * rstep;
                const BindRow& br = g_bindRows[ri];
                if (br.entry == -1)
                {   // v63: category heading
                    SelectObject(dc, sect);
                    Text(dc, br.name, pad, ry + K(4), stR, ry + rh, DT_LEFT, kAccent);
                    FillBox(dc, pad, ry + rh, stR, ry + rh + 1, kRule);
                    continue;
                }
                bool modRow = IsModBind(br.entry);
                uint8_t* e = modRow ? nullptr : ProfEntry(br.entry);
                if (!e && !modRow) break;
                bool hk = Hovered(A_BIND_KEY, ri), hj = Hovered(A_BIND_JOY, ri), foc = ri == g_bindFocus;
                bool rowHi = hk || hj || foc;
                if (rowHi) FillBox(dc, pad - K(10), ry - 2, stR + K(6), ry + rh + 2, kRowHi);
                SelectObject(dc, rowf);
                if (br.alt) TextCut(dc, "alternate", pad + K(18), ry, kL - K(10), ry + rh, rowHi ? RGB(200, 210, 230) : kDim);
                else TextCut(dc, br.name, pad, ry, kL - K(10), ry + rh, rowHi ? RGB(255, 255, 255) : kLabel);
                for (int col = 0; col < 2; ++col)
                {
                    int l = col ? stL : kL, r = col ? stR : kR;
                    bool cap = g_bindCapture == (col ? 2 : 1) && g_bindCapEntry == br.entry;
                    bool hi = (col ? hj : hk) || (foc && g_bindCol == col);
                    char t[64];
                    if (cap) snprintf(t, sizeof t, "%s", col ? "Press button" : "Press key");
                    else if (modRow) { int k = kModBind0 - br.entry; if (col) StickCodeText(ModBtn(k), t, sizeof t); else VkText(g_modKey[k], t, sizeof t); }
                    else if (col) BindStickText(e, t, sizeof t);
                    else BindKeyText(e, t, sizeof t);
                    FillBox(dc, l, ry, r, ry + rh, cap ? RGB(90, 50, 10) : hi ? kBoxHi : kBox);
                    Frame(dc, l, ry, r, ry + rh, cap ? 2 : 1, cap ? kOrange : hi ? kArrowEdge : kBoxEdge);
                    SelectObject(dc, cellf);
                    Text(dc, t, l + K(3), ry, r - K(3), ry + rh, DT_CENTER, cap ? kOrange : RGB(255, 255, 255));
                    AddHit(l, ry, r, ry + rh, col ? A_BIND_JOY : A_BIND_KEY, ri);
                }
            }
            // scrollbar: track the height of the list, thumb = the visible part; click above/below the thumb
            // to page up/down (the mouse wheel and the keyboard scroll too)
            if (maxScroll > 0)
            {
                int tTop = y0, tBot = y0 + visible * rstep - (rstep - rh);
                int th = (tBot - tTop) * visible / n; if (th < K(24)) th = K(24);
                int ty = tTop + (int)((long long)(tBot - tTop - th) * g_bindScroll / maxScroll);
                FillBox(dc, sbX, tTop, sbX + sbW, tBot, RGB(20, 40, 85));
                Frame(dc, sbX, tTop, sbX + sbW, tBot, 1, kRule);
                FillBox(dc, sbX + 1, ty, sbX + sbW - 1, ty + th, g_sbDrag ? RGB(255, 255, 255) : kAccent);
                if (ty > tTop) AddHit(sbX - K(4), tTop, sbX + sbW + K(4), ty, A_BIND_UP, 0);
                if (ty + th < tBot) AddHit(sbX - K(4), ty + th, sbX + sbW + K(4), tBot, A_BIND_DN, 0);
                // v61: the thumb can be dragged (PanelMouse)
                g_sbX0 = sbX - K(6); g_sbX1 = sbX + sbW + K(6); g_sbTop = tTop; g_sbBot = tBot; g_sbThumbY = ty; g_sbThumbH = th; g_sbMax = maxScroll;
            }
            else g_sbMax = 0;
            if (n > 0)
            {
                SelectObject(dc, small);
                char pos[48]; snprintf(pos, sizeof pos, "%d-%d of %d", g_bindScroll + 1, g_bindScroll + (visible < n ? visible : n), n);
                g_bindPosText = pos;
            }
            DeleteObject(rowf); DeleteObject(cellf);
        }
        else
        {
            static const char* const names[6] = { "Sound effects", "Dialogue", "Music", "Rotor", "Menu sounds", "Master" };
            Section(dc, sect, pad, w - pad, y, y + secH - K(6), "VOLUME");
            y += secH;
            for (int pos = 0; pos < 6; ++pos)
            {
                int i = kAudioOrder[pos];                           // v61: rows by position, master first
                if (i == 4)                                         // v51: the pause menu's own sounds
                {
                    y += secGap;
                    Section(dc, sect, pad, w - pad, y, y + secH - K(6), "INTERFACE");
                    y += secH;
                }
                int sv = AudioGet(i); char v[16]; snprintf(v, sizeof v, "%d%%", sv * 10);
                OptRow(dc, lab, val, pad, w - pad, y, rowH, boxW, names[i], v, A_VPREV, A_VBOX, A_VNEXT, pos, g_focus == pos, false, sv / 10.0);
                y += step;
            }
        }
        FillBox(dc, pad, h - K(118), w - pad, h - K(117), kRule);
        SelectObject(dc, small);
        if (anyNote) { Dot(dc, pad + K(6), h - K(96), K(11), kOrange);
                       Text(dc, page == PG_MOD && ModNote(OV_MENU43) ? "Takes effect next mission / after a restart" : "Takes effect from the next mission",
                            pad + K(22), h - K(112), w - pad, h - K(80), DT_LEFT, kDim); }
        else if (page == PG_BIND)
        {
            bool fresh = g_bindMsg[0] && GetTickCount() - g_bindMsgTime < 5000;
            Text(dc, g_bindCapture ? (g_padUsed && g_bindCapture == 1 ? "B: cancel" : "Esc: cancel") : fresh ? g_bindMsg : g_padUsed ? "A: change   X: clear   Y: reset all   B: back" : "Click: change    Right click: clear",
                 pad, h - K(112), w - pad, h - K(80), DT_LEFT, fresh && !g_bindCapture ? RGB(255, 255, 255) : kDim);
        }
        else Text(dc, g_padUsed ? (page == PG_CTRL ? "D-pad: choose, change    LB / RB: tabs    B: back" : "Left / right: change    LB / RB: tabs    B: back") : page == PG_CTRL ? "Move a control: its axis lights up orange" : "Click: next value    Right click: previous",
                  pad, h - K(112), w - pad, h - K(80), DT_LEFT, kDim);
        Button(dc, tab, pad, h - K(72), pad + K(170), h - K(26), "BACK", A_BACK, 0, false);
        SelectObject(dc, small);
        if (page == PG_BIND)
        {   // v61: reset button on the right, the position count on the hint line
            Button(dc, tab, w - pad - K(290), h - K(72), w - pad, h - K(26), "RESET TO DEFAULT", A_BIND_RESET, 0, false);
            SelectObject(dc, small);
            if (!g_bindPosText.empty() && !g_bindCapture)
                Text(dc, g_bindPosText.c_str(), w - pad - K(140), h - K(112), w - pad, h - K(80), DT_RIGHT, kDim);
        }
        else if (page == PG_CTRL) Button(dc, tab, w - pad - K(290), h - K(72), w - pad, h - K(26), "RESET TO DEFAULT", A_CTRL_RESET, 0, g_focus == kCtrlRows + 1);
        else Text(dc, C4WS_VERSION, w - pad - K(200), h - K(72), w - pad, h - K(26), DT_RIGHT, kDim);
    }

    GdiFlush();
    D3DLOCKED_RECT lr;
    if (SUCCEEDED(g_ovTex->LockRect(0, &lr, nullptr, 0)))
    {
        for (int yy = 0; yy < h; ++yy)
        {
            const uint32_t* src = (const uint32_t*)bits + (size_t)yy * w;
            uint32_t* dst = (uint32_t*)((uint8_t*)lr.pBits + (size_t)yy * lr.Pitch);
            for (int x = 0; x < w; ++x) dst[x] = (src[x] & 0x00FFFFFF) | (solid ? 0xFF000000u : 0xF0000000u);
        }
        g_ovTex->UnlockRect(0);
    }
    SelectObject(dc, oldFont); SelectObject(dc, oldBmp);
    DeleteObject(title); DeleteObject(big); DeleteObject(tab); DeleteObject(tabS); DeleteObject(sect); DeleteObject(lab); DeleteObject(val); DeleteObject(small);
    DeleteObject(bmp); DeleteDC(dc);
    g_ovDirty = false;
    g_ovRenderTick = GetTickCount();
}

// v42: the game's own menu cursor (newarow1.tga, 32x32, hot spot at the top left), read through the
// game's file loader. Falls back to the arrow below if that fails.
// v44: your own drawing from <mod folder>\art\<name>.png, decoded with Windows' WIC. It must be the
// original's size times a whole number (same for width and height). A8R8G8B8 out.
static bool LoadArtPng(const char* tgaName, int srcW, int srcH, std::vector<uint32_t>& px, int& outW, int& outH, bool premul)
{
    if (g_artDir.empty() || !tgaName || !*tgaName) return false;
    std::wstring name;
    for (const char* q = tgaName; *q && *q != '.'; ++q) name += (wchar_t)tolower((unsigned char)*q);
    // v63: the damage helicopter (c_frnt_*) comes from art\paperdoll1 or art\paperdoll2 first
    std::wstring dirs[2] = { L"", g_artDir };
    if (name.compare(0, 7, L"c_frnt_") == 0) dirs[0] = g_artDir + (g_paperdoll == 2 ? L"paperdoll2\\" : L"paperdoll1\\");
    std::wstring file;
    // v58: .png, or a .jpg/.jpeg (image generators often save those)
    {
        static const wchar_t* const exts[3] = { L".png", L".jpg", L".jpeg" };
        bool found = false;
        for (int d = 0; d < 2 && !found; ++d)
        {
            if (dirs[d].empty()) continue;
            for (int e = 0; e < 3 && !found; ++e)
                if (GetFileAttributesW((dirs[d] + name + exts[e]).c_str()) != INVALID_FILE_ATTRIBUTES) { file = dirs[d] + name + exts[e]; found = true; }
        }
        if (!found) return false;
    }
    HRESULT ci = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool ok = false;
    IWICImagingFactory* f = nullptr; IWICBitmapDecoder* dec = nullptr; IWICBitmapFrameDecode* fr = nullptr; IWICFormatConverter* cv = nullptr;
    UINT w = 0, h = 0;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, (void**)&f)) &&
        SUCCEEDED(f->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) &&
        SUCCEEDED(dec->GetFrame(0, &fr)) && SUCCEEDED(fr->GetSize(&w, &h)) &&
        SUCCEEDED(f->CreateFormatConverter(&cv)) &&
        SUCCEEDED(cv->Initialize(fr, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
    {
        int k = srcW > 0 ? (int)w / srcW : 0;
        if (k >= 1 && k <= 16 && (int)w == srcW * k && (int)h == srcH * k)
        {
            px.resize((size_t)w * h);
            if (SUCCEEDED(cv->CopyPixels(nullptr, w * 4, w * h * 4, (BYTE*)px.data())))
            {
                if (premul)
                    for (uint32_t& p : px)
                    {
                        uint32_t a = p >> 24, r = ((p >> 16) & 0xFF) * a / 255, g = ((p >> 8) & 0xFF) * a / 255, b = (p & 0xFF) * a / 255;
                        p = (a << 24) | (r << 16) | (g << 8) | b;
                    }
                outW = (int)w; outH = (int)h; ok = true;
            }
        }
        else if (k > 16 && (int)w == srcW * k && (int)h == srcH * k)
            Log("[HiRes] art\\%ls is %ux%u: too big - the largest that works is %dx%d (16x) - ignored", file.c_str() + g_artDir.size(), w, h, srcW * 16, srcH * 16);
        else Log("[HiRes] art\\%ls is %ux%u: it must be %dx%d times a whole number (up to 16x) - ignored", file.c_str() + g_artDir.size(), w, h, srcW, srcH);
    }
    if (cv) cv->Release();
    if (fr) fr->Release();
    if (dec) dec->Release();
    if (f) f->Release();
    if (SUCCEEDED(ci)) CoUninitialize();
    return ok;
}

// v63n: a drawing much bigger than it is shown looks jagged (the game's textures have no smaller copies):
// halved with averaging until it is no wider than maxW
static void ShrinkArt(std::vector<uint32_t>& px, int& w, int& h, int maxW)
{
    while (w > maxW && w >= 2 && h >= 2 && !(w & 1) && !(h & 1))
    {
        int W = w / 2, H = h / 2; std::vector<uint32_t> o((size_t)W * H);
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x)
        {
            const uint32_t q[4] = { px[(size_t)(2 * y) * w + 2 * x], px[(size_t)(2 * y) * w + 2 * x + 1], px[(size_t)(2 * y + 1) * w + 2 * x], px[(size_t)(2 * y + 1) * w + 2 * x + 1] };
            uint32_t a = 0, c[3] = {};
            for (uint32_t p : q) { uint32_t k = p >> 24; a += k; for (int i = 0; i < 3; ++i) c[i] += ((p >> (16 - 8 * i)) & 0xFF) * k; }
            uint32_t v = ((a + 2) / 4) << 24;
            if (a) for (int i = 0; i < 3; ++i) v |= ((c[i] + a / 2) / a) << (16 - 8 * i);
            o[(size_t)y * W + x] = v;
        }
        px.swap(o); w = W; h = H;
    }
}
static bool ReadGameFile(const char* name, std::vector<uint8_t>& out);
static bool ParseTga(const std::vector<uint8_t>& d, int& w, int& h, std::vector<uint32_t>& px);
static int  g_curSize = 32;          // source size of the cursor texture's contents
static bool g_curIsGame = false;
static bool MakeGameCursorTexture()
{
    std::vector<uint8_t> f; std::vector<uint32_t> px; int w = 0, h = 0;
    if (!ReadGameFile("newarow1.tga", f) || !ParseTga(f, w, h, px) || w != h || w > 256) return false;
    int up = 1, cw = 0, chh = 0;
    std::vector<uint32_t> mine;
    if (g_hiResArt && LoadArtPng("newarow1", w, h, mine, cw, chh, false))   // your own drawing
    { ShrinkArt(mine, cw, chh, w * 4); up = cw / w; px.swap(mine); w = cw; h = chh; }
    else if (w <= 64 && g_hiResArt && IniInt(L"HUD", L"SharpCursor", 1))
    {   // enlarged 8x (crisp edge, same colours) so it stays sharp at the menu's size on big screens
        up = 8; px = art::Upscale(px.data(), w, h, up, true); w *= up; h *= up;
    }
    if (FAILED(g_dev->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_curTex))) { g_curTex = nullptr; return false; }
    D3DLOCKED_RECT lr;
    if (FAILED(g_curTex->LockRect(0, &lr, nullptr, 0))) { g_curTex->Release(); g_curTex = nullptr; return false; }
    for (int y = 0; y < h; ++y) memcpy((uint8_t*)lr.pBits + (size_t)y * lr.Pitch, &px[(size_t)y * w], (size_t)w * 4);
    g_curTex->UnlockRect(0);
    g_curSize = w / up; g_curIsGame = true;
    return true;
}

// a 32x32 arrow cursor (white, dark outline), drawn once with GDI
static void MakeCursorTexture()
{
    g_curIsGame = false; g_curSize = 32;
    if (g_dev && IniInt(L"Overlay", L"GameCursor", 1) && MakeGameCursorTexture()) return;
    if (!g_dev || FAILED(g_dev->CreateTexture(32, 32, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_curTex))) { g_curTex = nullptr; return; }
    BITMAPINFO bi = {}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = 32; bi.bmiHeader.biHeight = -32;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr; HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bmp = dc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    if (!bmp || !bits) { if (dc) DeleteDC(dc); g_curTex->Release(); g_curTex = nullptr; return; }
    HGDIOBJ ob = SelectObject(dc, bmp);
    FillBox(dc, 0, 0, 32, 32, RGB(255, 0, 255));
    POINT p[7] = { { 1, 1 }, { 1, 24 }, { 7, 18 }, { 11, 27 }, { 15, 25 }, { 11, 17 }, { 19, 17 } };
    HBRUSH br = CreateSolidBrush(RGB(255, 255, 255)); HPEN pen = CreatePen(PS_SOLID, 2, RGB(10, 20, 40));
    HGDIOBJ obr = SelectObject(dc, br), op = SelectObject(dc, pen);
    Polygon(dc, p, 7);
    SelectObject(dc, obr); SelectObject(dc, op); DeleteObject(br); DeleteObject(pen);
    GdiFlush();
    D3DLOCKED_RECT lr;
    if (SUCCEEDED(g_curTex->LockRect(0, &lr, nullptr, 0)))
    {
        for (int y = 0; y < 32; ++y)
        {
            const uint32_t* src = (const uint32_t*)bits + y * 32;
            uint32_t* dst = (uint32_t*)((uint8_t*)lr.pBits + (size_t)y * lr.Pitch);
            for (int x = 0; x < 32; ++x) { uint32_t c = src[x] & 0xFFFFFF; dst[x] = c == 0xFF00FF ? 0 : (c | 0xFF000000u); }
        }
        g_curTex->UnlockRect(0);
    }
    SelectObject(dc, ob); DeleteObject(bmp); DeleteDC(dc);
}

static void OvDraw(IDirect3DDevice8* dev)
{
    IDirect3DSurface8* bb = nullptr;
    if (FAILED(dev->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return;
    D3DSURFACE_DESC d; bb->GetDesc(&d); bb->Release();
    if (g_ovDirty || g_ovForH != (int)d.Height || g_ovForW != (int)d.Width || GetTickCount() - g_ovRenderTick > 500)
        OvRender((int)d.Width, (int)d.Height);
    if (!g_ovTex) { g_panelW = 0; return; }
    if (FAILED(dev->BeginScene())) return;
    DWORD savedFvf = g_fvf; int savedScale = g_rtScale; g_rtScale = 1;
    DWORD sb = 0;
    dev->CreateStateBlock(D3DSBT_ALL, &sb);
    D3DVIEWPORT8 vp = { 0, 0, d.Width, d.Height, 0.0f, 1.0f };
    dev->SetViewport(&vp);
    dev->SetPixelShader(0);
    dev->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
    dev->SetRenderState(D3DRS_ZENABLE, FALSE);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_LIGHTING, FALSE);
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    dev->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    dev->SetTexture(1, nullptr);
    dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    struct V { float x, y, z, rhw; DWORD c; float u, v; };
    bool side = g_menuPage == PG_GFX || g_menuPage == PG_AUDIO || g_menuPage == PG_CTRL || g_menuPage == PG_BIND || g_menuPage == PG_MOD || g_menuPage == PG_VIEW;
    if (g_menuPage == PG_VIEW)
    {
        MvDraw(dev, d.Width, d.Height, (UINT)g_ovW);
        dev->SetViewport(&vp); dev->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
    }
    // darken the game behind the menu (not behind the settings sidebar: the changes should be visible)
    dev->SetTexture(0, nullptr);
    dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG2);
    dev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG2);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    {
        float W = (float)d.Width, H = (float)d.Height; DWORD c = 0x78000000;
        V q[4] = { { -0.5f, -0.5f, 0, 1, c, 0, 0 }, { W - 0.5f, -0.5f, 0, 1, c, 0, 0 },
                   { -0.5f, H - 0.5f, 0, 1, c, 0, 0 }, { W - 0.5f, H - 0.5f, 0, 1, c, 0, 0 } };
        if (!side) dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(V));
    }
    dev->SetTexture(0, g_ovTex);
    dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    dev->SetTextureStageState(0, D3DTSS_MINFILTER, D3DTEXF_POINT);
    dev->SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
    dev->SetTextureStageState(0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
    dev->SetTextureStageState(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
    dev->SetTextureStageState(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
    dev->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
    dev->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    float x0 = g_uiX - 0.5f, y0 = g_uiY - 0.5f;
    float x1 = x0 + g_ovW, y1 = y0 + g_ovH, u1 = (float)g_ovW / g_ovTexW, v1 = (float)g_ovH / g_ovTexH;
    V q[4] = { { x0, y0, 0, 1, 0xFFFFFFFF, 0, 0 }, { x1, y0, 0, 1, 0xFFFFFFFF, u1, 0 },
               { x0, y1, 0, 1, 0xFFFFFFFF, 0, v1 }, { x1, y1, 0, 1, 0xFFFFFFFF, u1, v1 } };
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(V));
    // mouse cursor (the game hides the Windows cursor in missions)
    if (!g_curTex) MakeCursorTexture();
    if (g_curTex && g_mouseX >= 0 && (InMission() || g_menuPage == PG_VIEW))
    {
        // the game's cursor at the size the front-end menus draw it (800x600 grid scaled by H/600)
        double k = g_curIsGame ? d.Height / 600.0 : d.Height / 1080.0; if (k < 0.75) k = 0.75;
        float cs = (float)(g_curSize * k), cx = g_mouseX - 0.5f, cy = g_mouseY - 0.5f;
        dev->SetTexture(0, g_curTex);
        dev->SetTextureStageState(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
        dev->SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
        V cq[4] = { { cx, cy, 0, 1, 0xFFFFFFFF, 0, 0 }, { cx + cs, cy, 0, 1, 0xFFFFFFFF, 1, 0 },
                    { cx, cy + cs, 0, 1, 0xFFFFFFFF, 0, 1 }, { cx + cs, cy + cs, 0, 1, 0xFFFFFFFF, 1, 1 } };
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, cq, sizeof(V));
    }
    if (sb) { dev->ApplyStateBlock(sb); dev->DeleteStateBlock(sb); }
    g_fvf = savedFvf; g_rtScale = savedScale;
    dev->EndScene();
    g_panelW = (int)d.Width;    // the whole screen belongs to the menu while it is open
}

static bool OvForeground()
{
    DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

// Give the mouse back to the game: drop the mouse messages of the menu time and put the cursor where
// the game expects it (client 320,240, see 0x004DFE58), so the view doesn't jump.
static void MenuMouseRelease()
{
    HWND hw = (HWND)(uintptr_t)*GV(0x00FEDB5C);
    if (!hw) return;
    MSG m;
    while (PeekMessageA(&m, hw, WM_MOUSEFIRST, WM_MOUSELAST, PM_REMOVE)) {}
    POINT pt = { 0, 0 };
    ClientToScreen(hw, &pt);
    SetCursorPos(pt.x + 0x140, pt.y + 0xF0);
    *GV(0x00FEDB20) = 0x140; *GV(0x00FEDB24) = 0xF0;
}

static void OvClosed(int vk);
static void SetPage(int p) { g_menuPage = p; g_focus = 0; g_bindCapture = 0; g_ovDirty = true; }

static void ResumeGame()
{
    if (g_menuF10) { g_menuF10 = false; OvClosed(VK_ESCAPE); }
    *GV(0x00895418) = 0;                          // what 'N' does at the game's prompt
    SetPage(PG_MAIN);
}

typedef void (__cdecl* GameCmd_t)(int, int, int, int, int);
// Restart (the prompt's 'R': queue command 0x0D) or end the mission ('Y': action 3). The game is
// unpaused first so the queued command runs. v39: run from the game's message handling, like its own
// Y/R keys, not from inside Present (ending the mission mid-frame corrupted the front-end menus).
static void MissionCommandNow(bool restart)
{
    if (g_escPaused) { *GV(0x00BF6A44) = 0; ((void (__cdecl*)())VaToLive(0x004E0040))(); g_escPaused = 0; }
    g_menuF10 = false;
    *GV(0x00895418) = 0;
    SetPage(PG_MAIN);
    Log("[Menu] %s mission", restart ? "restart" : "quit");
    if (restart) ((GameCmd_t)VaToLive(0x00454340))(0x0D, 0, 0, 0, 0);
    else         ((GameCmd_t)VaToLive(0x00455010))(3, 0, 0, 0, 0);
}
static void MissionCommand(bool restart)
{
    HWND hw = g_gameWnd ? g_gameWnd : (HWND)(uintptr_t)*GV(0x00FEDB5C);
    if (hw && PostMessageA(hw, WM_C4WS_MISSION, restart ? 1 : 2, 0)) { g_menuF10 = false; SetPage(PG_MAIN); return; }
    MissionCommandNow(restart);
}

// v53: the pause menu's sounds, as chosen by ear (the game's menu files, at normal speed):
//   UI_HOVER   BTN_ROLL.WAV  mouse over anything clickable
//   UI_SELECT  select02.wav  confirmations: Resume, Options, Restart, Quit, Yes, No, Back, Enter
//   UI_VALUE   select01.wav  element clicks: tabs, arrows, values, left/right keys
// Read with the game's file loader and played with PlaySound, scaled by Sound FX x menu sounds volume.
// The game's menu sound bank isn't used: it isn't meant to be live during a mission, and pausing mutes
// the game's own sound.
enum { UI_HOVER, UI_SELECT, UI_VALUE, UI_COUNT };
static const struct { const char* file; int pitch; double vol; } kUiSounds[UI_COUNT] = {
    { "BTN_ROLL.WAV", 100, 1.0 }, { "select02.wav", 100, 1.0 }, { "select01.wav", 100, 1.0 } };
static std::vector<uint8_t> g_uiWav[UI_COUNT];
static size_t g_uiFmt[UI_COUNT], g_uiData[UI_COUNT], g_uiDataLen[UI_COUNT];   // offsets of the fmt and data bodies
static int g_uiBits[UI_COUNT];
static volatile bool g_uiWavLoaded = false;
static std::vector<uint8_t> g_uiPlay[8];                                       // PlaySound keeps reading the one playing
static LONG g_uiPlayNext = 0;
static CRITICAL_SECTION g_uiLock;

static bool UiSoundParse(int i)
{
    std::vector<uint8_t>& d = g_uiWav[i];
    if (d.size() < 44 || memcmp(d.data(), "RIFF", 4) || memcmp(d.data() + 8, "WAVE", 4)) return false;
    size_t off = 12; g_uiFmt[i] = g_uiData[i] = 0;
    while (off + 8 <= d.size())
    {
        uint32_t len; memcpy(&len, d.data() + off + 4, 4);
        size_t body = off + 8;
        if (body + len > d.size()) len = (uint32_t)(d.size() - body);
        if (!memcmp(d.data() + off, "fmt ", 4) && len >= 16) { g_uiFmt[i] = body; uint16_t bt; memcpy(&bt, d.data() + body + 14, 2); g_uiBits[i] = bt; }
        else if (!memcmp(d.data() + off, "data", 4)) { g_uiData[i] = body; g_uiDataLen[i] = len; }
        off = body + len + (len & 1);
    }
    return g_uiFmt[i] && g_uiData[i] && (g_uiBits[i] == 8 || g_uiBits[i] == 16);
}
static void UiSoundLoad()                                    // on the render thread, where the game's loader runs
{
    if (g_uiWavLoaded) return;
    InitializeCriticalSection(&g_uiLock);
    for (int i = 0; i < UI_COUNT; ++i)
        if (!ReadGameFile(kUiSounds[i].file, g_uiWav[i]) || !UiSoundParse(i))
        { g_uiWav[i].clear(); Log("[Menu] sound %s not found or not PCM", kUiSounds[i].file); }
    MemoryBarrier();
    g_uiWavLoaded = true;
}
static void UiSound(int which)
{
    if (!g_menuSounds || !g_uiWavLoaded || which < 0 || which >= UI_COUNT || g_uiWav[which].empty()) return;
    double vol = AudioGet(0) / 10.0 * g_menuSoundVol / 10.0 * kUiSounds[which].vol;
    if (vol <= 0.001) return;
    int pitch = kUiSounds[which].pitch;
    EnterCriticalSection(&g_uiLock);
    std::vector<uint8_t>& d = g_uiPlay[g_uiPlayNext++ & 7];
    d = g_uiWav[which];
    uint8_t* f = d.data() + g_uiFmt[which];
    uint32_t rate, avg; uint16_t align;
    memcpy(&rate, f + 4, 4); memcpy(&align, f + 12, 2);
    rate = (uint32_t)((uint64_t)rate * pitch / 100); avg = rate * align;
    memcpy(f + 4, &rate, 4); memcpy(f + 8, &avg, 4);
    uint8_t* p = d.data() + g_uiData[which]; size_t n = g_uiDataLen[which];
    int g = (int)(vol * 256 + 0.5);
    if (g_uiBits[which] == 8) for (size_t i = 0; i < n; ++i) p[i] = (uint8_t)(128 + (((int)p[i] - 128) * g >> 8));
    else for (size_t i = 0; i + 1 < n; i += 2) { int16_t v; memcpy(&v, p + i, 2); v = (int16_t)(v * g >> 8); memcpy(p + i, &v, 2); }
    typedef BOOL (WINAPI* PlaySound_t)(LPCSTR, HMODULE, DWORD);
    static PlaySound_t ps = nullptr;
    if (!ps) { HMODULE mm = LoadLibraryA("winmm.dll"); ps = mm ? (PlaySound_t)(void*)GetProcAddress(mm, "PlaySoundA") : nullptr; }
    if (ps) ps((LPCSTR)d.data(), nullptr, 0x0004 /* SND_MEMORY */ | 0x0001 /* SND_ASYNC */ | 0x0002 /* SND_NODEFAULT */);
    LeaveCriticalSection(&g_uiLock);
}

// v61: one Controls row (pause menu Controls page and Options > Controls > Joystick)
// rows: 0 use stick, 1 device, 2 use stick throttle, 3 throttle axis, 4 invert throttle,
//       5 rudder axis, 6 invert rudder, 7 invert pitch, 8 invert roll
// v68: next / previous axis for a control. An axis another control uses is swapped: that one gets the axis this
// control had. While you keep clicking through the list, the swap before is taken back first, so that only the
// axis you stop at counts.
static struct { int k, other, otherWas, had; DWORD t; } g_axSwap = { -1, -1, -1, 0, 0 };
static const wchar_t* const kAxisKeys[4] = { L"ThrottleAxis", L"RudderAxis", L"PitchAxis", L"RollAxis" };
static const char* const kAxisCtl[4] = { "throttle", "rudder", "pitch", "roll" };
static void AxisStep(int k, int dir)
{
    const DWORD now = GetTickCount();
    if (g_axSwap.k != k || now - g_axSwap.t > 8000) { g_axSwap.k = k; g_axSwap.other = -1; g_axSwap.had = AxisLive(k); }
    g_axSwap.t = now;
    if (g_axSwap.other >= 0) { *kAxisSel[g_axSwap.other] = g_axSwap.otherWas; SaveAxis(kAxisKeys[g_axSwap.other], g_axSwap.otherWas); g_axSwap.other = -1; }
    int& a = *kAxisSel[k];                                      // -1 (default) .. 7
    a += dir; if (a < -1) a = 7; if (a > 7) a = -1;
    SaveAxis(kAxisKeys[k], a);
    if (k < 2 && a >= 0 && !UseAxis(k)) SetUseAxis(k, true);    // v66: choosing an axis turns it on
    const int live = AxisLive(k);
    for (int o = 0; o < 4 && live != g_axSwap.had; ++o)
        if (o != k && AxisLive(o) == live && (o >= 2 || UseAxis(o)))
        {
            g_axSwap.other = o; g_axSwap.otherWas = *kAxisSel[o];
            *kAxisSel[o] = g_axSwap.had; SaveAxis(kAxisKeys[o], g_axSwap.had);
            break;
        }
    Log("[Joystick] %s axis -> %s%s%s%s%s", kAxisCtl[k], a >= 0 ? kAxisNames[a] : "default", g_axSwap.other >= 0 ? " (" : "",
        g_axSwap.other >= 0 ? kAxisCtl[g_axSwap.other] : "", g_axSwap.other >= 0 ? " takes " : "", g_axSwap.other >= 0 ? kAxisNames[g_axSwap.had] : "");
}
static void CtrlStep(int arg, int dir)
{
        // rows: 0 use stick, 1 device, 2 use stick throttle, 3 throttle axis, 4 invert throttle,
        //       5 rudder axis, 6 invert rudder, 7 invert pitch, 8 invert roll
        if (arg == 9) { ExtraSet(OV_MOUSESENS, g_sensIdx + dir); return; }   // v63
        if (arg == 0) SetStickSetting(0xF14, !StickSetting(0xF14));
        else if (arg == 1) OvStep(OV_STICK, dir);
        else if (arg == 2) SetUseAxis(0, !UseAxis(0));
        else if (arg == 10) SetUseAxis(1, !UseAxis(1));
        else if (arg == 14)                                        // v71: which stick flies; the other one is collective and turning
        {
            if (!g_xpad) return;
            if (AxesChosen()) { for (int k = 0; k < 4; ++k) { *kAxisSel[k] = -1; SaveAxis(kAxisKeys[k], -1); } g_axSwap.k = -1; }
            else g_flyLeft = !g_flyLeft;
            IniW(L"Input", L"FlyLeftStick", g_flyLeft ? L"1" : L"0");
            Log("[Joystick] fly with the %s stick", g_flyLeft ? "left" : "right");
            RollOnStick();
        }
        else if (arg == 11) { g_thrHold = !g_thrHold; g_heldThr = 0.5; IniW(L"Input", L"ThrottleHold", g_thrHold ? L"1" : L"0"); Log("[Joystick] throttle hold -> %s", g_thrHold ? "on" : "off"); }
        else if (arg == 3 || arg == 5 || arg == 12 || arg == 13) AxisStep(arg == 3 ? 0 : arg == 5 ? 1 : arg - 10, dir);
        else if (arg == 4 || (arg >= 6 && arg <= 8))
        {
            bool& v = arg == 4 ? g_invThrottle : arg == 6 ? g_invRudder : arg == 7 ? g_invPitch : g_invRoll;
            const wchar_t* key = arg == 4 ? L"InvertThrottle" : arg == 6 ? L"InvertRudder" : arg == 7 ? L"InvertPitch" : L"InvertRoll";
            v = !v;
            IniW(L"Input", key, v ? L"1" : L"0");
            Log("[Joystick] %ls -> %s", key, v ? "on" : "off");
        }
    }
static void CtrlReset()             // v67: the Controls page's "Reset to default" (not the bindings, the device or its on/off)
{
    for (int k = 0; k < 4; ++k) { *kAxisSel[k] = -1; SaveAxis(kAxisKeys[k], -1); }
    g_axSwap.k = -1; g_flyLeft = false; IniW(L"Input", L"FlyLeftStick", L"0");
    g_useAxis[0] = g_useAxis[1] = -1; IniW(L"Input", L"UseThrottle", L"-1"); IniW(L"Input", L"UseRudder", L"-1");
    g_invThrottle = g_invRudder = g_invPitch = g_invRoll = g_thrHold = false; g_heldThr = 0.5;
    for (const wchar_t* k : { L"InvertThrottle", L"InvertRudder", L"InvertPitch", L"InvertRoll", L"ThrottleHold" }) IniW(L"Input", k, L"0");
    ExtraSet(OV_MOUSESENS, 3);
    RollOnStick();
    Log("[Joystick] controls reset to default%s", g_xpad ? " (Xbox pad: fly with the right stick)" : "");
}
static int CtrlIndex(int arg)       // the row's value as a list index (Options > Controls > Joystick)
{
    switch (arg)
    {
    case 1: return g_joyCount > 0 ? JoyIndexNow() : 0;
    case 3: return g_throttleAxis + 1;
    case 5: return g_rudderAxis + 1;
    case 12: return g_pitchAxis + 1;
    case 13: return g_rollAxis + 1;
    case 4: return g_invThrottle ? 1 : 0;
    case 6: return g_invRudder ? 1 : 0;
    case 7: return g_invPitch ? 1 : 0;
    case 8: return g_invRoll ? 1 : 0;
    case 9: return g_sensIdx;
    case 2: return UseAxis(0) ? 1 : 0;
    case 10: return UseAxis(1) ? 1 : 0;
    case 11: return g_thrHold ? 1 : 0;
    }
    return 0;
}

static void RunSettingChange(int act, int arg, int dir)
{
    if (g_menuPage == PG_VIEW) { if (act == A_MV_ITEM) MvSelect(arg); else MvStep(arg, dir); return; }      // v70
    if (g_menuPage == PG_CTRL && act >= A_VPREV) { if (arg >= 0 && arg < kCtrlRows) CtrlStep(kCtrlAt[arg], dir); }   // v55..v57: Controls page
    else if (g_menuPage == PG_MOD && (act == A_PREV || act == A_NEXT || act == A_BOX)) { if (arg >= 0 && arg < kModCount) OvStep(kModOrder[arg], dir); }
    else if (act == A_PREV || act == A_NEXT || act == A_BOX) { if (arg >= 0 && arg < OV_MENU_COUNT) OvStep(kGfxOrder[arg], dir); }
    else if (arg >= 0 && arg < 6) { int i = kAudioOrder[arg]; AudioSet(i, AudioGet(i) + dir); }
    // v52: no longer un-pauses the game for two frames after a change (it was noticeable: the world and its
    // sounds jumped). Changes apply at once; anything the paused game doesn't redraw shows when you resume.
    g_ovDirty = true;
}

// One click on the menu. Settings changes are queued for Present; page changes and the mission
// commands run here.
static void MenuClick(int x, int y, bool right, bool onWindowThread)
{
    int act = A_NONE, arg = 0;
    for (int i = g_hitCount - 1; i >= 0; --i)
    {
        const RECT& r = g_hits[i].r;
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) { act = g_hits[i].act; arg = g_hits[i].arg; break; }
    }
    if (act >= A_PREV || act == A_MV_ITEM || act == A_TAB_GFX || act == A_TAB_AUDIO || act == A_TAB_CTRL || act == A_TAB_MOD || act == A_BIND_UP || act == A_BIND_DN) UiSound(UI_VALUE);   // element clicks
    else if (act != A_NONE && !right) UiSound(UI_SELECT);                               // confirmations
    switch (act)
    {
    case A_RESUME:    if (!right) ResumeGame(); break;
    case A_OPTIONS:   if (!right) SetPage(PG_GFX); break;
    case A_RESTART:   if (!right) { SetPage(PG_CONF_RESTART); g_focus = 1; } break;
    case A_QUIT:      if (!right) { SetPage(PG_CONF_QUIT); g_focus = 1; } break;
    case A_NO:        if (!right) SetPage(g_menuPage == PG_CONF_RESET ? PG_BIND : g_menuPage == PG_CONF_CTRL ? PG_CTRL : PG_MAIN); break;
    case A_CTRL_RESET: if (!right) { SetPage(PG_CONF_CTRL); g_focus = 1; } break;
    case A_BIND_RESET: if (!right) { g_bindCapture = 0; SetPage(PG_CONF_RESET); g_focus = 1; } break;
    case A_YES:       if (g_menuPage == PG_CONF_CTRL) { if (!right) { CtrlReset(); SetPage(PG_CTRL); } break; }
                      if (!right && g_menuPage == PG_CONF_RESET)
                      {
                          bool ok = BindResetDefaults();
                          BuildBindRows(); SetPage(PG_BIND); g_bindFocus = -1;
                          BindMsg(ok ? "Bindings reset to the game's defaults" : "Couldn't reset - no defaults or no pilot");
                          break;
                      }
                      if (!right) { bool r = g_menuPage == PG_CONF_RESTART;
                                    if (onWindowThread) MissionCommand(r); else QueueAction(A_YES, r, 0); } break;
    case A_MV_ITEM:   g_focus = 0; QueueAction(A_MV_ITEM, arg, +1); break;
    case A_TAB_GFX:   SetPage(PG_GFX); break;
    case A_TAB_AUDIO: SetPage(PG_AUDIO); break;
    case A_TAB_CTRL:  SetPage(PG_CTRL); break;
    case A_TAB_MOD:   SetPage(PG_MOD); break;
    case A_BIND_OPEN: if (!right) { BuildBindRows(); g_bindScroll = 0; g_bindFocus = -1; SetPage(PG_BIND); } break;
    case A_BIND_UP:   g_bindScroll -= 20; break;
    case A_BIND_DN:   g_bindScroll += 20; break;
    case A_BIND_KEY: case A_BIND_JOY:
        g_bindFocus = arg; g_bindCol = act == A_BIND_JOY;
        QueueAction(act, arg, right ? -1 : +1); break;
    case A_BACK:      if (!right) { if (g_menuPage == PG_BIND) SetPage(PG_CTRL); else if (g_menuF10) ResumeGame(); else SetPage(PG_MAIN); } break;
    case A_PREV: case A_VPREV: g_focus = arg; QueueAction(act, arg, -1); break;
    case A_NEXT: case A_VNEXT: g_focus = arg; QueueAction(act, arg, +1); break;
    case A_BOX:  case A_VBOX:  g_focus = arg; QueueAction(act, arg, right ? -1 : +1); break;
    }
    g_ovDirty = true;
}

static void MenuHover(int x, int y)
{
    int act = -1, arg = -1;
    for (int i = g_hitCount - 1; i >= 0; --i)
    {
        const RECT& r = g_hits[i].r;
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) { act = g_hits[i].act; arg = g_hits[i].arg; break; }
    }
    auto RowKey = [](int a, int g) {
        if (a >= A_PREV && a <= A_BOX) return 1000 + g;
        if (a >= A_VPREV && a <= A_VBOX) return 2000 + g;
        return a < 0 ? -1 : a * 100 + g;
    };
    static int lastKey = -1;
    int key = RowKey(act, arg);
    if (key != lastKey) { if (key >= 0) UiSound(UI_HOVER); lastKey = key; }
    if (act != g_hoverAct || arg != g_hoverArg)
    {
        g_hoverAct = act; g_hoverArg = arg;
        int p = g_menuPage;
        if (act >= A_PREV) g_focus = arg;
        else if (p == PG_MAIN && act >= A_RESUME && act <= A_QUIT)
        {
            int n; const int* acts = MainActs(InMission(), n);
            for (int i = 0; i < n; ++i) if (acts[i] == act) g_focus = i;
        }
        else if ((p == PG_CONF_RESTART || p == PG_CONF_QUIT || p == PG_CONF_RESET || p == PG_CONF_CTRL) && (act == A_YES || act == A_NO)) g_focus = act == A_YES ? 0 : 1;
        g_ovDirty = true;
    }
}

// Mouse: polled. In a mission the game takes the mouse messages itself (PeekMessage in 0x004DFDF0)
// and puts the cursor back in the middle every frame; while the menu is open that function is skipped
// (code cave), so the cursor moves freely and we read it with GetCursorPos.
static void MvZoom(float f) { g_mvZoom *= f; if (g_mvZoom < 0.12f) g_mvZoom = 0.12f; if (g_mvZoom > 4) g_mvZoom = 4; }
static void MvInput(IDirect3DDevice8* dev)        // v70: turning, moving and zooming the model
{
    static int drag = 0, lx = 0, ly = 0; static bool pl = true, pr = true; static LARGE_INTEGER last = {}, hz = {};
    LARGE_INTEGER q; QueryPerformanceCounter(&q); if (!hz.QuadPart) QueryPerformanceFrequency(&hz);
    float dt = last.QuadPart ? (float)((double)(q.QuadPart - last.QuadPart) / hz.QuadPart) : 0; last = q; if (dt > 0.05f) dt = 0.05f;
    if (!OvForeground()) { drag = 0; pl = pr = true; return; }
    const bool l = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0, r = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
    const int x = g_mouseX, y = g_mouseY;
    if (!drag && !g_sbDrag && x >= g_ovW && ((l && !pl) || (r && !pr))) { drag = l && !pl ? 1 : 2; lx = x; ly = y; }
    if ((drag == 1 && !l) || (drag == 2 && !r)) drag = 0;
    pl = l; pr = r;
    const float H = g_ovForH > 0 ? (float)g_ovForH : 1080.0f;
    auto turn = [](float a, float b) { g_mvYaw = (float)fmod(g_mvYaw + a, 6.283185307); g_mvPitch += b; if (g_mvPitch > 1.5f) g_mvPitch = 1.5f; if (g_mvPitch < -1.5f) g_mvPitch = -1.5f; g_mvTouched = GetTickCount(); };
    if (drag && (x != lx || y != ly))
    {
        if (drag == 1) turn((x - lx) * 4.5f / H, (y - ly) * 4.5f / H);
        else { const float s = g_mv.radius * 2.6f * g_mvZoom / H; g_mvPanX += (x - lx) * s; g_mvPanY -= (y - ly) * s; g_mvTouched = GetTickCount(); }
        lx = x; ly = y;
    }
    else if (drag) g_mvTouched = GetTickCount();
    XiState st = {}; static WORD was = 0xFFFF;
    if (!PadState(st)) { was = 0xFFFF; return; }
    auto dz = [](int v) { float f = v / 32767.0f, m = fabsf(f); if (m < 0.24f) return 0.0f; m = (m - 0.24f) / 0.76f; if (m > 1) m = 1; return (f < 0 ? -1 : 1) * m * m; };
    const float rx = dz(st.rx), ry = dz(st.ry), tz = ((st.lt > 30 ? st.lt : 0) - (st.rt > 30 ? st.rt : 0)) / 255.0f;
    if (rx != 0 || ry != 0) turn(rx * 2.8f * dt, -ry * 2.2f * dt);
    if (tz != 0) { MvZoom(powf(4.0f, tz * dt)); g_mvTouched = GetTickCount(); }
    const WORD hit = st.buttons & ~was; was = st.buttons;
    if (hit & 0x0100) { MvSetCat(g_mvCat - 1); UiSound(UI_VALUE); }
    if (hit & 0x0200) { MvSetCat(g_mvCat + 1); UiSound(UI_VALUE); }
    if (hit & 0x4000) { g_mvSpin = !g_mvSpin; UiSound(UI_VALUE); g_ovDirty = true; }
    if (hit & 0x8000) { g_mvTurn = !g_mvTurn; UiSound(UI_VALUE); g_ovDirty = true; }
    const bool any = rx != 0 || ry != 0 || tz != 0 || hit;
    static LONG mx = 0, my = 0; const bool mouse = abs(x - mx) + abs(y - my) > 6 || l || r;
    if (any ? !g_padUsed : mouse && g_padUsed) { g_padUsed = any; g_ovDirty = true; }
    if (any || mouse) { mx = x; my = y; }
}
static void PanelMouse(IDirect3DDevice8* dev)
{
    if (g_menuPage == PG_VIEW) MvInput(dev);
    if (OvForeground())
    {
        static bool pl = true, pr = true;
        POINT pt; HWND fw = g_gameWnd ? (HWND)g_gameWnd : GetForegroundWindow(); RECT rc;
        if (GetCursorPos(&pt) && ScreenToClient(fw, &pt) && GetClientRect(fw, &rc) && rc.right > 0 && rc.bottom > 0)
        {
            IDirect3DSurface8* bb = nullptr; D3DSURFACE_DESC d = {};
            if (SUCCEEDED(dev->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb) { bb->GetDesc(&d); bb->Release(); }
            int mx = d.Width ? (int)((long long)pt.x * d.Width / rc.right) : pt.x;
            int my = d.Height ? (int)((long long)pt.y * d.Height / rc.bottom) : pt.y;
            if (mx != g_mouseX || my != g_mouseY) { g_mouseX = mx; g_mouseY = my; g_mouseMoved = 1; }
            bool l = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0, r = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
            // v61: drag the bindings scrollbar's thumb
            const bool lists = g_menuPage == PG_BIND || g_menuPage == PG_VIEW; int& listScroll = g_menuPage == PG_VIEW ? g_mvScroll : g_bindScroll;
            bool onThumb = lists && g_sbMax > 0 && mx >= g_sbX0 && mx < g_sbX1 && my >= g_sbThumbY && my < g_sbThumbY + g_sbThumbH;
            if (l && !pl && onThumb) { g_sbDrag = true; g_sbGrab = my - g_sbThumbY; g_ovDirty = true; }
            else if (l && !pl) MenuClick(mx, my, false, false);
            if (!l || !lists) { if (g_sbDrag) g_ovDirty = true; g_sbDrag = false; }
            if (g_sbDrag && g_sbMax > 0 && g_sbBot - g_sbTop > g_sbThumbH)
            {
                int top = my - g_sbGrab, range = g_sbBot - g_sbTop - g_sbThumbH;
                int sc = (int)(((long long)(top - g_sbTop) * g_sbMax + range / 2) / range);
                if (sc < 0) sc = 0;
                if (sc > g_sbMax) sc = g_sbMax;
                if (sc != listScroll) { listScroll = sc; g_ovDirty = true; }
            }
            if (r && !pr) MenuClick(mx, my, true, false);
            pl = l; pr = r;
        }
    }
    if (InterlockedExchange(&g_mouseMoved, 0)) MenuHover(g_mouseX, g_mouseY);
    if (LONG wh = InterlockedExchange(&g_wheelAcc, 0))
    {
        if (g_menuPage == PG_BIND) { g_bindScroll -= wh / 40; g_ovDirty = true; }   // 3 rows a notch
        else if (g_menuPage == PG_VIEW) { if (g_mouseX < g_ovW) g_mvScroll -= wh / 40; else MvZoom(powf(0.88f, wh / 120.0f)); g_ovDirty = true; }
    }
    while (g_qTail != g_qHead)
    {
        LONG t = g_qTail;
        int act = g_qAct[t & 31], arg = g_qArg[t & 31], dir = g_qDir[t & 31];
        g_qTail = t + 1;
        if (act == A_YES) MissionCommand(arg != 0);
        else if (act == A_BIND_KEY || act == A_BIND_JOY)
        {
            if (arg >= 0 && arg < (int)g_bindRows.size())
            {
                int entry = g_bindRows[arg].entry;
                if (entry == -1) { g_ovDirty = true; continue; }
                if (dir < 0 && IsModBind(entry))
                {
                    int k = kModBind0 - entry;
                    if (act == A_BIND_KEY) g_modKey[k] = 0; else g_modBtn[k] = 0;
                    ModBindSave();
                    char m[96]; snprintf(m, sizeof m, "%s: cleared", g_bindRows[arg].name); BindMsg(m);
                }
                else if (dir < 0)
                {
                    if (act == A_BIND_KEY) BindSetKey(entry, 0); else BindSetStick(entry, 0);
                    char m[96]; snprintf(m, sizeof m, "%s: cleared", g_bindRows[arg].name); BindMsg(m);
                }
                else BindStartCapture(entry, act == A_BIND_KEY ? 1 : 2);
            }
            g_ovDirty = true;
        }
        else RunSettingChange(act, arg, dir);
    }
}

typedef void (__cdecl* GameVoid_t)();

// Pause the game while the menu is open in a mission, with the game's own pause flag (0x00BF6A44, the
// one the pause key toggles at 0x00455517): the simulation, AI, physics and mission clock stop, the
// screens and the mouse keep working. Not in multiplayer ([0x00894C24]). After a setting changes the
// game runs two frames so the change shows (haze, terrain detail).
static void EscTick()
{
    bool flag = *GV(0x00895418) != 0;            // the game's prompt (Esc), drawn by 0x004BB460
    bool inMission = InMission();
    bool vis = flag && inMission && g_escPanelOn && g_ovEnabled;
    if (g_menuF10 && !g_ovEnabled) g_menuF10 = false;
    bool open = vis || g_menuF10;
    if (open && !g_menuOpenPrev) { g_ovDirty = true; UiSoundLoad(); if (!g_menuF10) SetPage(PG_MAIN); }
    if (!open && g_menuOpenPrev) { SetPage(PG_MAIN); g_hoverAct = -1; MenuMouseRelease(); }
    g_menuMouse = open && inMission;
    if (g_menuPage == PG_BIND || !open) { if (open) BindTick(g_ovKeyVk); else g_bindCapture = 0; }
    if (g_bindDirty && (!open || g_menuPage != PG_BIND)) BindSaveIfDirty();      // v56: save when leaving the page
    static bool padMenuPrev = false;
    g_farpPad = inMission && !open && g_xpad && *GV(0x005A7F98) != 0;            // v68: the FARP screen takes the pad
    g_padMenu = (open && inMission) || g_farpPad;
    if (padMenuPrev && !g_padMenu) { for (int i = 0; i < 128; ++i) g_btnMute[i] = g_btnNow[i] != 0; g_povMute = LOWORD(g_povNow) != 0xFFFF; }
    padMenuPrev = g_padMenu;
    // v67: any page of the menu, and in flight when the game itself doesn't read the stick
    if (inMission && (open || GetTickCount() - g_gameRead > 100))
    {
        static DWORD last = 0; DWORD now = GetTickCount();
        if (now - last >= 15)
        {
            last = now;
            { static DWORD bars = 0; if (open && g_menuPage == PG_CTRL && now - bars >= 33) { bars = now; g_ovDirty = true; } }
            // the game may not read the stick while paused: read it here too (display only; the remap
            // inside JoyStateWrap changes only this local copy)
            uint8_t* rec = *(uint8_t**)VaToLive(0x007E9B5C);
            if (rec && *(int*)(rec + 8) == 1)
                if (void* dev = *(void**)(rec + 0x80))
                {
                    typedef long (__stdcall* Poll_t)(void*);
                    ((Poll_t)(*(void***)dev)[7])(dev);                   // Acquire (+0x1C), as the game does before reading
                    ((Poll_t)(*(void***)dev)[25])(dev);                  // Poll (+0x64)
                    uint8_t st[0x110];
                    g_joyLook = true; JoyStateWrap(dev, sizeof st, st); g_joyLook = false;
                }
        }
    }
    g_menuOpenPrev = open;
    bool want = open && inMission;
    int mp = *GV(0x00894C24), p1 = *GV(0x00BF6A44), p2 = *GV(0x00BF6A48);
    static bool wanted = false, refreshing = false;
    if (want && !wanted)
    {
        if (g_pauseOnEsc && !g_escPaused && mp == 0 && p1 == 0 && p2 == 0)
        {
            *GV(0x00BF6A44) = 1;
            ((GameVoid_t)VaToLive(0x0048B530))();          // what the pause key does: silence, clear held input
            g_escPaused = 1;
            Log("[Menu] game paused");
        }
    }
    if (g_escPaused)
    {
        if (g_refreshFrames > 0) { *GV(0x00BF6A44) = 0; --g_refreshFrames; refreshing = true; }
        else if (refreshing) { *GV(0x00BF6A44) = 1; refreshing = false; }
        else if (*GV(0x00BF6A44) == 0) g_escPaused = 0;    // the game unpaused by itself
    }
    if (!want && g_escPaused)
    {
        *GV(0x00BF6A44) = 0;
        ((GameVoid_t)VaToLive(0x004E0040))();               // what the pause key does on resume
        g_escPaused = 0; refreshing = false; g_refreshFrames = 0;
        Log("[Menu] game resumed");
    }
    wanted = want;
    g_escPanel = vis;
    // the game gets no keys while a menu page of ours has the keyboard (Esc on the main page is the game's)
    g_ovOpen = open && (g_menuF10 || g_menuPage != PG_MAIN);
}

// ---------------------------------------------------------------------------
// v68: an Xbox pad in the game's own menus and on the FARP screen.
// Menus: each frame 0x004E8E70 goes through the windows on the screen ([0x00FEE150]: +0 next, +0x2C window;
// window +0x50 = 1 shown, +0x44/+0x48 position, +0x54 items: +0 next, +0x2C object, +0x30 kind, 9 = button)
// and tests the mouse against every button's rectangle (+0x2D0, in the 800x600 grid; +0x2C4 = 3: greyed out).
// So the pad only has to move the mouse: the D-pad to the next button in that direction, the left stick
// freely; A is the left mouse button (held as long as A is, for sliders) and B is Esc.
// FARP: its screen (open while [0x005A7F98]) is worked with the game's own keys: arrows, Enter, and O for OK.
// ---------------------------------------------------------------------------
static bool g_menuPad = true;                     // [Input] MenuPad
struct PadBtn { float x, y; };
static bool MenuGridToClient(float gx, float gy, POINT& p)       // the menus' 800x600 grid -> the window
{
    const float* kx = (const float*)VaToLive(0x00FEE0AC); const float* ky = (const float*)VaToLive(0x00FEE0B0);
    if (!kx || !ky || *kx <= 0 || *ky <= 0) return false;
    const uint8_t* site = (const uint8_t*)VaToLive(0x004EDD9A);
    float x = site && site[0] == 0xE9 && g_menuInvS > 0 ? gx / g_menuInvS + g_menuOff : gx / *kx, y = gy / *ky;
    int cw, ch, bw, bh;
    if (MouseScale(cw, ch, bw, bh)) { x = x * cw / bw; y = y * ch / bh; }
    p.x = (LONG)(x + 0.5f); p.y = (LONG)(y + 0.5f);
    return true;
}
static bool MenuPtr(const void* p) { return (uintptr_t)p > 0x10000 && ((uintptr_t)p & 3) == 0; }
static void MenuButtons(std::vector<PadBtn>& out)
{
    out.clear();
    const uint8_t* n = *(const uint8_t* const*)VaToLive(0x00FEE150);
    for (int guard = 0; MenuPtr(n) && guard < 64; ++guard, n = *(const uint8_t* const*)n)
    {
        const uint8_t* w = *(const uint8_t* const*)(n + 0x2C);
        if (!MenuPtr(w) || *(const int*)(w + 0x50) != 1) continue;
        const int ox = *(const int*)(w + 0x44), oy = *(const int*)(w + 0x48);
        const uint8_t* it = *(const uint8_t* const*)(w + 0x54);
        for (int g2 = 0; MenuPtr(it) && g2 < 512; ++g2, it = *(const uint8_t* const*)it)
        {
            if (*(const int*)(it + 0x30) != 9) continue;
            const uint8_t* b = *(const uint8_t* const*)(it + 0x2C);
            if (!MenuPtr(b) || *(const int*)(b + 0x2C4) == 3) continue;
            const int* r = (const int*)(b + 0x2D0);
            const int l = r[0] + ox, t = r[1] + oy, rr = r[2] + ox, bt = r[3] + oy;
            if (rr - l < 6 || bt - t < 6 || rr <= 0 || bt <= 0 || l >= 800 || t >= 600) continue;
            PadBtn q = { (l + rr) * 0.5f, (t + bt) * 0.5f };
            bool dup = false;                                    // some rows are two buttons on top of each other
            for (const PadBtn& o : out) if (fabsf(o.x - q.x) < 8 && fabsf(o.y - q.y) < 8) dup = true;
            if (!dup) out.push_back(q);
        }
    }
}
// the next button from (x, y) in a direction (0 up, 1 down, 2 left, 3 right); at the end round to the other side
static int MenuNext(const std::vector<PadBtn>& v, float x, float y, int dir)
{
    int best = -1; float bs = 1e9f;
    for (int wrap = 0; wrap < 2 && best < 0; ++wrap)
        for (size_t i = 0; i < v.size(); ++i)
        {
            const float dx = v[i].x - x, dy = v[i].y - y;
            float along = dir == 0 ? -dy : dir == 1 ? dy : dir == 2 ? -dx : dx, side = fabsf(dir < 2 ? dx : dy);
            if (wrap) { if (along > -10 || side > 60) continue; along += 2000; }
            else if (along < 10 || (dir >= 2 && side > along * 1.5f)) continue;    // sideways: not a row far above or below
            const float sc = along + side * 2.5f;
            if (sc < bs) { bs = sc; best = (int)i; }
        }
    return best;
}
static volatile DWORD g_injected = 0;                             // keys and clicks sent, for the log and the tests
static void SendKey(WORD vk, bool down)
{
    INPUT in = {}; in.type = INPUT_KEYBOARD; in.ki.wVk = vk; in.ki.wScan = (WORD)MapVirtualKeyA(vk, 0);
    in.ki.dwFlags = (down ? 0 : KEYEVENTF_KEYUP) | (vk >= VK_LEFT && vk <= VK_DOWN ? KEYEVENTF_EXTENDEDKEY : 0);
    SendInput(1, &in, sizeof in); ++g_injected;
}
static void SendLeft(bool down)
{
    const bool sw = GetSystemMetrics(SM_SWAPBUTTON) != 0;
    INPUT in = {}; in.type = INPUT_MOUSE;
    in.mi.dwFlags = down ? (sw ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN) : (sw ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_LEFTUP);
    SendInput(1, &in, sizeof in); ++g_injected;
}
static bool PadState(XiState& st)                                 // the first Xbox pad there is
{
    static int idx = -1; static DWORD nextScan = 0;
    XiLoad();
    if (!g_xiGet) return false;
    if (idx >= 0 && g_xiGet((DWORD)idx, &st) != 0) idx = -1;
    if (idx < 0 && (int)(GetTickCount() - nextScan) >= 0)
    {
        nextScan = GetTickCount() + 2000;
        for (int i = 0; i < 4 && idx < 0; ++i) if (g_xiGet((DWORD)i, &st) == 0) idx = i;
        static bool told = false; if (idx >= 0 && !told) { told = true; Log("[Menus] Xbox pad %d works the menus (D-pad, left stick, A, B)", idx + 1); }
    }
    return idx >= 0;
}
static void MenuPad()                                             // every frame
{
    static bool prev[6] = {}; static DWORD hold[4], rep[4]; static bool held = false; static WORD keyDown = 0; static DWORD keyT = 0;
    static int ctxWas = 0; static LARGE_INTEGER last = {}; static float fx = 0, fy = 0;
    const DWORD now = GetTickCount();
    const bool mission = InMission();
    int ctx = !OvForeground() ? 0 : g_farpPad ? 2 : mission ? 0 : g_menuF10 ? 3 : now - g_feTick < 250 ? 1 : 0;     // 1 menus, 2 FARP, 3 our panel over the menus
    if (keyDown && (now - keyT > 60 || !ctx)) { SendKey(keyDown, false); keyDown = 0; }
    if (held && ctx != 1) { SendLeft(false); held = false; }
    bool d[6] = {}; float sx = 0, sy = 0;
    if (ctx == 2)
    {
        const DWORD pov = g_povNow, a = pov % 36000;
        if (LOWORD(pov) != 0xFFFF) d[(a >= 31500 || a < 4500) ? 0 : a < 13500 ? 3 : a < 22500 ? 1 : 2] = true;
        d[4] = g_btnNow[0] != 0; d[5] = g_btnNow[1] != 0;
    }
    else if (ctx)
    {
        XiState st = {};
        if (!PadState(st)) { ctxWas = 0; return; }
        for (int i = 0; i < 4; ++i) d[i] = (st.buttons & (1 << i)) != 0;            // up, down, left, right
        d[4] = (st.buttons & 0x1000) != 0; d[5] = (st.buttons & 0x2000) != 0;
        auto dz = [](int v) { float f = v / 32767.0f, m = fabsf(f); if (m < 0.24f) return 0.0f; m = (m - 0.24f) / 0.76f; if (m > 1) m = 1; return (f < 0 ? -1 : 1) * m * m; };
        sx = dz(st.lx); sy = -dz(st.ly);
        if (ctx == 3 && g_menuPage != PG_CTRL && !(d[0] || d[1] || d[2] || d[3]) && (sx != 0 || sy != 0))
        { if (fabsf(sy) >= fabsf(sx)) d[sy < 0 ? 0 : 1] = fabsf(sy) > 0.25f; else d[sx < 0 ? 2 : 3] = fabsf(sx) > 0.25f; }
    }
    bool f[6];
    for (int i = 0; i < 6; ++i)
    {
        f[i] = d[i] && !prev[i] && ctx == ctxWas;                 // a button still held from before (the mission, another screen) isn't a press
        if (d[i] && !prev[i] && i < 4) hold[i] = rep[i] = now;
        else if (d[i] && i < 4 && ctx == ctxWas && now - hold[i] > 400 && now - rep[i] > 120) { f[i] = true; rep[i] = now; }
        prev[i] = d[i];
    }
    ctxWas = ctx;
    LARGE_INTEGER q, hz; QueryPerformanceCounter(&q); QueryPerformanceFrequency(&hz);
    float dt = last.QuadPart ? (float)((double)(q.QuadPart - last.QuadPart) / hz.QuadPart) : 0; last = q; if (dt > 0.05f) dt = 0.05f;
    if (ctx == 2 || ctx == 3)
    {
        static const WORD k[4] = { VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT };
        WORD vk = 0;
        for (int i = 0; i < 4; ++i) if (f[i]) vk = k[i];
        if (f[4]) vk = VK_RETURN;
        if (f[5]) vk = ctx == 2 ? 'O' : VK_ESCAPE;
        if (vk) { if (keyDown) SendKey(keyDown, false); SendKey(vk, true); keyDown = vk; keyT = now; }
        return;
    }
    if (ctx != 1) return;
    HWND hw = g_gameWnd ? (HWND)g_gameWnd : GetForegroundWindow(); POINT p, o = { 0, 0 }; RECT rc;
    if (!GetCursorPos(&p) || !GetClientRect(hw, &rc) || rc.right <= 0 || rc.bottom <= 0) return;
    ClientToScreen(hw, &o);
    for (int i = 0; i < 4; ++i)
        if (f[i])
        {
            std::vector<PadBtn> v; MenuButtons(v);
            POINT a, b;                                           // the pointer in the grid, by way of two known points
            if (v.empty() || !MenuGridToClient(0, 0, a) || !MenuGridToClient(800, 600, b) || b.x == a.x || b.y == a.y) break;
            const float gx = (p.x - o.x - a.x) * 800.0f / (b.x - a.x), gy = (p.y - o.y - a.y) * 600.0f / (b.y - a.y);
            const int n = MenuNext(v, gx, gy, i);
            POINT c;
            if (n >= 0 && MenuGridToClient(v[n].x, v[n].y, c)) { p.x = c.x + o.x; p.y = c.y + o.y; SetCursorPos(p.x, p.y); fx = fy = 0; }
            break;
        }
    if (sx != 0 || sy != 0)
    {
        fx += sx * dt * rc.bottom * 0.95f; fy += sy * dt * rc.bottom * 0.95f;
        const int mx = (int)fx, my = (int)fy; fx -= mx; fy -= my;
        if (mx || my)
        {
            p.x += mx; p.y += my;
            if (p.x < o.x) p.x = o.x; if (p.y < o.y) p.y = o.y;
            if (p.x > o.x + rc.right - 1) p.x = o.x + rc.right - 1; if (p.y > o.y + rc.bottom - 1) p.y = o.y + rc.bottom - 1;
            SetCursorPos(p.x, p.y);
        }
    }
    if (f[4] && !held) { SendLeft(true); held = true; }
    else if (held && !d[4]) { SendLeft(false); held = false; }
    if (f[5]) { if (keyDown) SendKey(keyDown, false); SendKey(VK_ESCAPE, true); keyDown = VK_ESCAPE; keyT = now; }
}

// ---------------------------------------------------------------------------
// v70: controllers connected while the game runs. The game lists them once, when it starts. Its own function
// for that (0x004E1840: lets the old list go and has DirectInput enumerate again) can be used at any time from
// the game's thread. Windows' raw input list says cheaply whether a game controller came or went.
// ---------------------------------------------------------------------------
static bool g_hotplug = true;
static bool DropMenu();
static uint32_t JoyRawList(int& n)               // a number that changes with the game controllers Windows sees
{
    n = 0; UINT c = 0; uint32_t h = 2166136261u;
    if (GetRawInputDeviceList(nullptr, &c, sizeof(RAWINPUTDEVICELIST)) != 0 || !c) return h;
    std::vector<RAWINPUTDEVICELIST> v(c + 8); c = (UINT)v.size();
    const UINT got = GetRawInputDeviceList(v.data(), &c, sizeof(RAWINPUTDEVICELIST));
    if (got == (UINT)-1) return 0;
    uint32_t sum = 0;
    for (UINT i = 0; i < got; ++i)
    {
        if (v[i].dwType != RIM_TYPEHID) continue;
        RID_DEVICE_INFO di = {}; di.cbSize = sizeof di; UINT sz = sizeof di;
        if ((int)GetRawInputDeviceInfoA(v[i].hDevice, RIDI_DEVICEINFO, &di, &sz) <= 0) continue;
        if (di.hid.usUsagePage != 1 || (di.hid.usUsage != 4 && di.hid.usUsage != 5 && di.hid.usUsage != 8)) continue;
        ++n; sum += ((uint32_t)(uintptr_t)v[i].hDevice + 1) * 2654435761u;     // the order doesn't matter
    }
    return h ^ sum ^ (uint32_t)n;
}
static bool (*g_joyDropMenu)() = nullptr;        // opens the pause menu in a single-player mission
static void JoyRescan(const char* why)
{
    typedef void (__cdecl* Enum_t)();
    uint8_t* cur = *(uint8_t**)VaToLive(0x007E9B5C);
    uint8_t guid[16] = {}; const bool had = cur && *(int*)(cur + 8) == 1; char was[64] = "";
    if (had) { memcpy(guid, cur + 0x14, 16); const char* nm = *(const char**)(cur + 0x0C); snprintf(was, sizeof was, "%s", nm ? nm : "?"); }
    ++g_joyGen; g_rangeDev = nullptr;
    memset((void*)g_btnNow, 0, sizeof g_btnNow); g_povNow = 0xFFFFFFFF; memset(g_btnMute, 0, sizeof g_btnMute); g_povMute = false;
    Log("[Joystick] %s - listing the controllers again", why);
    ((Enum_t)VaToLive(0x004E1840))();
    uint8_t* pick = PickJoystick();
    if (had && pick && !g_pickNamed)              // nothing chosen by name: stay with the one in use if it's still there
        for (int i = 0; i < g_joyCount; ++i) if (memcmp(g_joys[i].rec + 0x14, guid, 16) == 0) pick = g_joys[i].rec;
    ((JoySelect_t)VaToLive(0x004E1170))(pick);
    if (!pick) { g_xpad = g_trigLive = false; g_axisSeen = false; }
    const char* nm = pick ? *(const char**)(pick + 0x0C) : nullptr;
    Log("[Joystick] now using: %s", nm ? nm : "none");
    bool still = false;
    if (had) for (int i = 0; i < g_joyCount; ++i) if (memcmp(g_joys[i].rec + 0x14, guid, 16) == 0) still = true;
    if (had && !still && !pick && StickSetting(0xF14) && g_joyDropMenu && g_joyDropMenu()) Log("[Joystick] \"%s\" is gone - paused", was);
    g_ovDirty = true;
}
static void JoyHotplugTick()                      // every frame
{
    static DWORD next = 0, since = 0, again = 0; static uint32_t known = 0, seen = 0; static bool first = true; static int tries = 0;
    const DWORD now = GetTickCount();
    if (!g_hotplug || (int)(now - next) < 0) return;
    next = now + (since ? 150 : 1000);
    if (first)
    {
        if (!IniInt(L"Input", L"Hotplug", 1)) { g_hotplug = false; Log("[Joystick] connecting while playing: off"); return; }
        g_joyDropMenu = &DropMenu;
        static const uint8_t want[10] = { 0x81, 0xEC, 0x00, 0x02, 0x00, 0x00, 0x55, 0x56, 0x57, 0xE8 };
        const uint8_t* p = (const uint8_t*)VaToLive(0x004E1840);
        if (!p || memcmp(p, want, sizeof want) != 0 || !*(void**)VaToLive(0x007E9B60)) { g_hotplug = false; Log("[Joystick] connecting while playing: the game's code isn't where expected - off"); return; }
    }
    int n; const uint32_t h = JoyRawList(n);
    if (!h) return;
    if (first) { first = false; known = seen = h; if (n > 0 && g_joyCount == 0) again = now + 1500; return; }
    if (h != seen) { seen = h; since = now ? now : 1; return; }                 // let it settle: several devices come one after another
    if (since && now - since >= 600)
    {
        since = 0;
        if (h != known) { known = h; tries = 0; JoyRescan(n ? "a controller came or went" : "the last controller is gone"); if (n > 0 && g_joyCount == 0) again = now + 1500; return; }
    }
    if (again && (int)(now - again) >= 0)                                        // Windows knows it, DirectInput not yet
    {
        again = 0;
        if (n > 0 && g_joyCount == 0 && tries++ < 4) { JoyRescan("a controller DirectInput didn't list yet"); if (g_joyCount == 0) again = now + 2500; }
    }
}
// v68: terrain detail and shadows are partly the game's own settings (c4.cfg), so a new install's defaults
// (Extreme, High) are set once, in the menus. The ini that comes with the mod has FirstRun=1; one from before
// has no such line, and nothing is touched.
static int g_firstRun = -1;
static void FirstRunTick()
{
    if (g_firstRun < 0) { g_firstRun = IniInt(L"Main", L"FirstRun", 0) == 1 ? 1 : 0; g_menuPad = IniInt(L"Input", L"MenuPad", 1) != 0; }
    if (g_firstRun != 1 || GetTickCount() - g_feTick > 250 || !*(uint8_t**)VaToLive(0x0058E8F8)) return;
    g_firstRun = 0;
    OvSet(OV_TERRAIN, g_realTerrainDetail ? 4 : 2); OvSet(OV_SHADOW, 2);
    IniW(L"Main", L"FirstRun", L"0");
    Log("[Graphics] first start: terrain detail Extreme, shadows High");
}
static bool DropMenu()                            // v70: the controller is gone: the pause menu, as Esc would open it
{
    if (!InMission() || !g_escPanelOn || !g_ovEnabled || g_escPanel || *GV(0x00894C24) || *GV(0x00BF6A44) || *GV(0x00895424) || *GV(0x00895428)) return false;
    *GV(0x0089541C) = 0; *GV(0x00895420) = 0; *GV(0x00895418) = 1;
    return true;
}
static bool StickCodeDown(int b)
{
    if (b >= 1 && b <= 128) return g_btnNow[b - 1] != 0;
    if (b < 0x81 || b > 0x84 || LOWORD(g_povNow) == 0xFFFF) return false;
    const DWORD a = g_povNow % 36000;
    return b == ((a >= 31500 || a < 4500) ? 0x81 : a < 13500 ? 0x84 : a < 22500 ? 0x82 : 0x83);
}
static void UnpauseGame() { *GV(0x00BF6A44) = 0; ((GameVoid_t)VaToLive(0x004E0040))(); }      // what the pause key does on resume
static void OvInput()
{
    static bool prev[256];
    static DWORD holdStart[256], lastRepeat[256];
    DWORD now = GetTickCount();
    bool fg = OvForeground();
    auto press = [&](int vk, bool repeat) {
        bool down = fg && vk && (GetAsyncKeyState(vk) & 0x8000) != 0;
        bool fire = false;
        if (down && !prev[vk]) { fire = true; holdStart[vk] = lastRepeat[vk] = now; }
        else if (down && repeat && now - holdStart[vk] > 400 && now - lastRepeat[vk] > 110) { fire = true; lastRepeat[vk] = now; }
        prev[vk] = down;
        return fire;
    };
    bool key = press(g_ovKey, false);
    bool up = press(VK_UP, true), dn = press(VK_DOWN, true), lf = press(VK_LEFT, true), rt = press(VK_RIGHT, true);
    bool ent = press(VK_RETURN, false), esc = press(VK_ESCAPE, false);
    bool open = g_escPanel || g_menuF10;
    // v67: the pad. D-pad or left stick, A select, B back, LB/RB tabs, X clear and Y reset on the bindings page
    static bool pPrev[9]; static DWORD pHold[9], pRep[9]; static int lastCap = 0; static LONG mouseX = 0, mouseY = 0;
    bool pd[9] = {};
    if (fg && InMission() && GetTickCount() - g_joyRead < 500)
    {
        const int mb = ModBtn(2);
        const DWORD pov = g_povNow; const bool hat = LOWORD(pov) != 0xFFFF; const DWORD a = pov % 36000;
        pd[8] = StickCodeDown(mb) || (g_modKey[2] && (GetAsyncKeyState(g_modKey[2]) & 0x8000));
        if (g_xpad)
        {
            // v71: not on the Controls page: there the sticks are moved to see their axes
            const bool noStick = open && g_menuPage == PG_CTRL;
            const int x = noStick ? 0 : g_axisNow[0] - 32768, y = noStick ? 0 : g_axisNow[1] - 32768, lim = 20000;
            const bool vert = abs(y) >= abs(x);
            pd[0] = (hat && (a >= 31500 || a < 4500)) || (vert && y < -lim);  pd[1] = (hat && a >= 13500 && a < 22500) || (vert && y > lim);
            pd[2] = (hat && a >= 22500 && a < 31500) || (!vert && x < -lim);  pd[3] = (hat && a >= 4500 && a < 13500) || (!vert && x > lim);
            pd[4] = g_btnNow[0] != 0; pd[5] = g_btnNow[1] != 0; pd[6] = g_btnNow[4] != 0; pd[7] = g_btnNow[5] != 0;
        }
    }
    else if (fg && g_modKey[2] && InMission()) pd[8] = (GetAsyncKeyState(g_modKey[2]) & 0x8000) != 0;
    static bool xPrev = false, yPrev = false;
    bool xb = g_xpad && fg && g_btnNow[2], yb = g_xpad && fg && g_btnNow[3];
    bool pf[9]; const bool capBusy = g_bindCapture != 0 || lastCap != 0;
    for (int i = 0; i < 9; ++i)
    {
        pf[i] = pd[i] && !pPrev[i];
        if (pf[i]) pHold[i] = pRep[i] = now;
        else if (pd[i] && i < 4 && now - pHold[i] > 400 && now - pRep[i] > 110) { pf[i] = true; pRep[i] = now; }
        pPrev[i] = pd[i];
    }
    bool xf = xb && !xPrev, yf = yb && !yPrev; xPrev = xb; yPrev = yb;
    if (capBusy)
    {   // a button is being bound: it isn't for the menu. While a key is awaited, B cancels.
        const bool cancel = g_bindCapture == 1 && pf[5];
        for (bool& q : pf) q = false;
        xf = yf = false;
        if (cancel) esc = true;
    }
    lastCap = g_bindCapture;
    const bool padNow = pf[0] || pf[1] || pf[2] || pf[3] || pf[4] || pf[5] || pf[6] || pf[7] || xf || yf;
    POINT mp = {}; GetCursorPos(&mp);
    const bool other = up || dn || lf || rt || ent || (GetAsyncKeyState(VK_LBUTTON) & 0x8000) || abs(mp.x - mouseX) + abs(mp.y - mouseY) > 6;
    if (open && (padNow ? !g_padUsed : other && g_padUsed)) { g_padUsed = padNow; g_ovDirty = true; }
    if (padNow || other) { mouseX = mp.x; mouseY = mp.y; }
    if (pf[8] && !g_bindCapture && g_escPanelOn && InMission())
    {
        if (open) { if (*GV(0x00BF6A44) && !g_escPaused) UnpauseGame(); ResumeGame(); return; }
        if (*GV(0x00BF6A44) && !g_escPaused) { UnpauseGame(); Log("[Menu] game unpaused (pause menu button)"); return; }   // the game's own pause key was used
        if (*GV(0x00895424) == 0 && *GV(0x00895428) == 0)       // chat or a FARP screen open: not now
        {
            *GV(0x0089541C) = 0; *GV(0x00895420) = 0; *GV(0x00895418) = 1;     // what Esc does
            g_padUsed = g_xpad; UiSound(UI_SELECT);
        }
        return;
    }
    if (open)
    {
        up |= pf[0]; dn |= pf[1]; lf |= pf[2]; rt |= pf[3]; ent |= pf[4];
        const int pg = g_menuPage;
        if (pf[5]) { if (pg == PG_MAIN && !g_menuF10) { UiSound(UI_SELECT); ResumeGame(); return; } esc = true; }
        if ((pf[6] || pf[7]) && (pg == PG_GFX || pg == PG_AUDIO || pg == PG_CTRL || pg == PG_MOD))
        {
            static const int tabs[4] = { PG_GFX, PG_AUDIO, PG_CTRL, PG_MOD };
            int t = 0; while (tabs[t] != pg) ++t;
            SetPage(tabs[(t + (pf[7] ? 1 : 3)) & 3]); UiSound(UI_VALUE); return;
        }
        if (pg == PG_BIND && yf) { UiSound(UI_SELECT); SetPage(PG_CONF_RESET); g_focus = 1; return; }
        if (pg == PG_BIND && xf && g_bindFocus >= 0 && g_bindFocus < (int)g_bindRows.size()) { UiSound(UI_VALUE); QueueAction(g_bindCol ? A_BIND_JOY : A_BIND_KEY, g_bindFocus, -1); }
        if (pf[4] && (pg == PG_GFX || pg == PG_AUDIO || pg == PG_MOD || (pg == PG_CTRL && g_focus < kCtrlRows))) { ent = false; rt = true; }   // A on a setting: its next value
        if (pg == PG_BIND && padNow && g_bindFocus < 0) g_bindCol = 1;                  // from the pad: the button column first
    }
    if (key && !g_escPanel)
    {
        if (g_menuF10) ResumeGame();
        else { g_menuF10 = true; SetPage(PG_GFX); }
        if (!g_menuF10) OvClosed(g_ovKey);
        return;
    }
    if (!open) return;
    int p = g_menuPage;
    if (p == PG_VIEW)                                           // v70
    {
        if (esc) { UiSound(UI_SELECT); ResumeGame(); MvFree(); return; }
        if (up || dn) { MvSelect(g_mvSel + (dn ? 1 : -1)); UiSound(UI_HOVER); }
        if (lf || rt) { MvSetCat(g_mvCat + (rt ? 1 : -1)); UiSound(UI_VALUE); }
        if (ent) { MvCondition(1); UiSound(UI_VALUE); }
        return;
    }
    if (p == PG_BIND)                                           // v56
    {
        if (esc)
        {
            if (g_bindCapture) { g_bindCapture = 0; BindMsg("Cancelled - binding unchanged"); }
            else SetPage(PG_CTRL);
            OvClosed(VK_ESCAPE);
            g_ovDirty = true;
            return;
        }
        if (g_bindCapture) return;                              // the next key is the new binding
        int n = (int)g_bindRows.size();
        if (n > 0)
        {
            if (g_bindFocus < 0 && (up || dn)) { g_bindFocus = g_bindScroll; up = dn = false; UiSound(UI_HOVER); g_ovDirty = true; }   // first key: show focus
            if (up) { g_bindFocus = (g_bindFocus + n - 1) % n; UiSound(UI_HOVER); }
            if (dn) { g_bindFocus = (g_bindFocus + 1) % n; UiSound(UI_HOVER); }
            for (int guard = 0; g_bindFocus >= 0 && g_bindRows[g_bindFocus].entry == -1 && guard < n; ++guard)   // v63: skip headings
                g_bindFocus = up ? (g_bindFocus + n - 1) % n : (g_bindFocus + 1) % n;
            if (g_bindFocus >= 0 && (lf || rt)) { g_bindCol ^= 1; UiSound(UI_HOVER); }
            if (g_bindFocus >= 0 && ent && g_bindRows[g_bindFocus].entry != -1) { UiSound(UI_VALUE); BindStartCapture(g_bindRows[g_bindFocus].entry, g_bindCol ? 2 : 1); }
            if (up || dn)                                       // keep the focused row in view
            {
                if (g_bindFocus < g_bindScroll) g_bindScroll = g_bindFocus;
                if (g_bindFocus >= g_bindScroll + g_bindVisible) g_bindScroll = g_bindFocus - g_bindVisible + 1;
            }
        }
        if (up || dn || lf || rt || ent) g_ovDirty = true;
        return;
    }
    if (p == PG_CONF_RESET)                                     // v61
    {
        if (esc) { SetPage(PG_BIND); OvClosed(VK_ESCAPE); return; }
        if (lf || rt || up || dn) { g_focus ^= 1; g_ovDirty = true; }
        if (ent)
        {
            bool ok = g_focus == 0 && BindResetDefaults();
            if (g_focus == 0) { BuildBindRows(); BindMsg(ok ? "Bindings reset to the game's defaults" : "Couldn't reset - no defaults or no pilot"); }
            SetPage(PG_BIND); g_bindFocus = -1; OvClosed(VK_RETURN);
        }
        return;
    }
    if (p == PG_CONF_CTRL)                                      // v67
    {
        if (esc) { SetPage(PG_CTRL); g_focus = kCtrlRows + 1; OvClosed(VK_ESCAPE); return; }
        if (lf || rt || up || dn) { g_focus ^= 1; UiSound(UI_HOVER); g_ovDirty = true; }
        if (ent) { if (g_focus == 0) CtrlReset(); UiSound(UI_SELECT); SetPage(PG_CTRL); OvClosed(VK_RETURN); }
        return;
    }
    if (p == PG_CTRL && g_focus >= kCtrlRows && ent)
    {
        UiSound(UI_SELECT); OvClosed(VK_RETURN);
        if (g_focus == kCtrlRows) { BuildBindRows(); g_bindScroll = 0; g_bindFocus = -1; SetPage(PG_BIND); }
        else { SetPage(PG_CONF_CTRL); g_focus = 1; }
        return;
    }
    if (esc && (g_menuF10 || p != PG_MAIN))
    {
        if (g_menuF10 && (p == PG_GFX || p == PG_AUDIO || p == PG_CTRL || p == PG_MOD)) ResumeGame();
        else SetPage(PG_MAIN);
        OvClosed(VK_ESCAPE);
        return;
    }
    if (p == PG_MAIN)
    {
        int n; const int* acts = MainActs(InMission(), n);
        if (up) g_focus = (g_focus + n - 1) % n;
        if (dn) g_focus = (g_focus + 1) % n;
        if (ent && g_focus >= 0 && g_focus < n)
        {
            int a = acts[g_focus];
            if (a == A_RESUME) ResumeGame();
            else if (a == A_OPTIONS) SetPage(PG_GFX);
            else { SetPage(a == A_RESTART ? PG_CONF_RESTART : PG_CONF_QUIT); g_focus = 1; }
            OvClosed(VK_RETURN);
        }
    }
    else if (p == PG_CONF_RESTART || p == PG_CONF_QUIT)
    {
        if (lf || rt || up || dn) g_focus ^= 1;
        if (ent) { if (g_focus == 0) MissionCommand(p == PG_CONF_RESTART); else SetPage(PG_MAIN); OvClosed(VK_RETURN); }
    }
    else
    {
        int n = p == PG_GFX ? OV_MENU_COUNT : p == PG_CTRL ? kCtrlFocus : p == PG_MOD ? kModCount : 6;
        if (up) g_focus = (g_focus + n - 1) % n;
        if (dn) g_focus = (g_focus + 1) % n;
        bool gl = p == PG_GFX || p == PG_MOD;
        if (lf) RunSettingChange(gl ? A_PREV : A_VPREV, g_focus, -1);
        if (rt) RunSettingChange(gl ? A_NEXT : A_VNEXT, g_focus, +1);
    }
    if (up || dn) UiSound(UI_HOVER);
    if ((lf || rt) && (p == PG_GFX || p == PG_AUDIO || p == PG_CTRL || p == PG_MOD)) UiSound(UI_VALUE);
    else if (lf || rt) UiSound(UI_HOVER);
    if (ent) UiSound(UI_SELECT);
    if (up || dn || lf || rt || ent) g_ovDirty = true;
}

static void FrameLimit(int fps)
{
    static LARGE_INTEGER freq = {}, next = {};
    static bool period = false;
    if (fps <= 0) { next.QuadPart = 0; return; }
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    if (!period)
    {
        period = true;
        typedef UINT (WINAPI* TBP_t)(UINT);
        HMODULE mm = LoadLibraryA("winmm.dll");
        if (TBP_t f = mm ? (TBP_t)(void*)GetProcAddress(mm, "timeBeginPeriod") : nullptr) f(1);   // 1 ms Sleep
    }
    LONGLONG step = freq.QuadPart / fps;
    LARGE_INTEGER now; QueryPerformanceCounter(&now);
    if (!next.QuadPart || now.QuadPart - next.QuadPart > step * 4) next.QuadPart = now.QuadPart;   // start / fell behind
    while (true)
    {
        QueryPerformanceCounter(&now);
        LONGLONG left = next.QuadPart - now.QuadPart;
        if (left <= 0) break;
        LONGLONG ms = left * 1000 / freq.QuadPart;
        if (ms > 2) Sleep((DWORD)(ms - 2)); else if (ms >= 1) Sleep(0); else YieldProcessor();
    }
    next.QuadPart += step;
}


// v63i: what holds the menus' frame rate? Every 2 seconds outside a mission (and in the pause menu): the frame
// rate, and how long a frame spends in the driver's Present, in our limiter and in Sleep calls (with the
// address that called Sleep most). Logged when the rate changes, 60 lines at most.
typedef void (WINAPI* Sleep_t)(DWORD);
static Sleep_t g_realSleep = nullptr;
static LONGLONG g_tPresent = 0, g_tLimit = 0, g_tSleep = 0;
static uintptr_t g_sleepFrom = 0;
static DWORD g_mainThread = 0;
static LONGLONG Qpc() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
static void WINAPI SleepHook(DWORD ms)
{
    if (GetCurrentThreadId() != g_mainThread) { g_realSleep(ms); return; }
    LONGLONG t = Qpc(); g_realSleep(ms); g_tSleep += Qpc() - t;
    g_sleepFrom = LiveToVa((uintptr_t)__builtin_return_address(0));
}
static void InstallFpsLog()
{
    uintptr_t slot = VaToLive(0x0055610C);
    HMODULE k = GetModuleHandleA("kernel32.dll");
    FARPROC f = k ? GetProcAddress(k, "Sleep") : nullptr;
    if (slot && f && *(uintptr_t*)slot == (uintptr_t)f)
    { g_realSleep = (Sleep_t)(void*)f; uintptr_t h = (uintptr_t)&SleepHook; WriteMem(slot, &h, 4); }
    Log("[FPS] menu frame rate log on (Sleep calls %s)", g_realSleep ? "included" : "not included");
}
// v63j: once a session, if the menus run clearly below the chosen limit: look 1000 times where the main thread
// is (its address, or the first c4.exe address on its stack when it is elsewhere) and log the top places.
static DWORD WINAPI ProfileThread(LPVOID)
{
    HANDLE th = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, g_mainThread);
    if (!th) return 0;
    static uintptr_t hit[1000]; int n = 0;
    for (int i = 0; i < 1000; ++i)
    {
        Sleep(1);
        if (SuspendThread(th) == (DWORD)-1) break;
        CONTEXT c = {}; c.ContextFlags = CONTEXT_CONTROL;
        uintptr_t a = 0;
        if (GetThreadContext(th, &c))
        {
            a = c.Eip;
            MEMORY_BASIC_INFORMATION mb;
            if ((a < g_base + 0x1000 || a >= g_base + 0x155000) && VirtualQuery((void*)(uintptr_t)c.Esp, &mb, sizeof mb))
            {
                const uint32_t* sp = (const uint32_t*)(uintptr_t)(c.Esp & ~3u); const uint32_t* end = (const uint32_t*)((uintptr_t)mb.BaseAddress + mb.RegionSize);
                for (int k = 0; k < 256 && sp + k < end; ++k) if (sp[k] >= g_base + 0x1000 && sp[k] < g_base + 0x12B000) { a = sp[k]; break; }
            }
        }
        ResumeThread(th);
        if (a) hit[n++] = a & ~(uintptr_t)0x3F;
    }
    CloseHandle(th);
    std::map<uintptr_t, int> m; for (int i = 0; i < n; ++i) ++m[hit[i]];
    std::vector<std::pair<int, uintptr_t>> v; for (auto& q : m) v.push_back({ q.second, q.first });
    std::sort(v.rbegin(), v.rend());
    std::string o; for (size_t i = 0; i < v.size() && i < 10; ++i) { char b[48]; snprintf(b, sizeof b, " 0x%08X %d%%", (unsigned)LiveToVa(v[i].second), v[i].first * 100 / (n ? n : 1)); o += b; }
    Log("[FPS] slow menu, where the time goes (%d looks):%s", n, o.c_str());
    return 0;
}
static void FpsLog()
{
    g_mainThread = GetCurrentThreadId();
    static LONGLONG freq = 0, t0 = 0; static int frames = 0, lines = 0, lastCtx = -1, lastSet = -1; static double lastFps = 0;
    if (!freq) { LARGE_INTEGER q; QueryPerformanceFrequency(&q); freq = q.QuadPart; }
    bool mission = InMission();
    int ctx = !mission ? (g_menuF10 ? 1 : 0) : (g_escPanel || g_menuF10) ? 2 : 3;
    LONGLONG now = Qpc();
    if (ctx != lastCtx || !t0) { lastCtx = ctx; t0 = now; frames = 0; g_tPresent = g_tLimit = g_tSleep = 0; lastFps = 0; return; }
    ++frames;
    double sec = (double)(now - t0) / (double)freq;
    if (sec < 2.0) return;
    double fps = frames / sec;
    int set = mission ? g_fpsGameIdx : g_fpsMenuIdx;
    static bool profiled = false;
    int cap0 = kFpsMenu[g_fpsMenuIdx];
    if (!mission && !profiled && g_fpsMenuIdx > 0 && fps < (cap0 ? cap0 * 0.85 : 100.0) && GetForegroundWindow() == g_gameWnd)
    { profiled = true; HANDLE h = CreateThread(nullptr, 0, ProfileThread, nullptr, 0, nullptr); if (h) CloseHandle(h); }
    if (ctx != 3 && lines < 60 && (set != lastSet || fabs(fps - lastFps) > lastFps * 0.1 + 2))
    {
        ++lines; lastSet = set; lastFps = fps;
        double ms = 1000.0 / (double)freq / frames;
        static const char* const cn[3] = { "main menus", "F10 options in the main menus", "pause menu" };
        const uint8_t* cap = (const uint8_t*)VaToLive(0x0048CCB6);
        Log("[FPS] %s: %.1f fps (limit: %s, game's cap %s); per frame: Present %.2f ms, our limiter %.2f ms, Sleep %.2f ms%s0x%08X", cn[ctx], fps,
            mission ? kLblFpsGame[g_fpsGameIdx] : kLblFpsMenu[g_fpsMenuIdx], cap && cap[0] == 0x33 ? "off" : "on",
            g_tPresent * ms, g_tLimit * ms, g_tSleep * ms, " last from ", (unsigned)g_sleepFrom);
    }
    t0 = now; frames = 0; g_tPresent = g_tLimit = g_tSleep = 0;
}
static void LiveTick();
static void StingerTick();
static HRESULT STDMETHODCALLTYPE HookedPresent(IDirect3DDevice8* dev, CONST RECT* a, CONST RECT* b, HWND w, CONST RGNDATA* c)
{
    g_dev = dev;
    FpsLog();
    GaugeTick();
    LiveTick();
    StingerTick();
    JoyUseTick();
    if (InMission() && g_joyList) PadLayoutOnce();
    JoyHotplugTick();
    if (g_ovEnabled && InterlockedExchange(&g_mvAsk, 0) && !InMission())
    {
        g_menuF10 = true; SetPage(PG_VIEW); g_mvState = 0; g_mvTouched = 0; MvSetCat(g_mvCat);
        Log("[Viewer] opened");
    }
    if (g_mv.ok && g_menuPage != PG_VIEW) MvFree();
    if (g_menuPad) MenuPad();
    FirstRunTick();
    if (!g_ovEnabled) return g_realPresent(dev, a, b, w, c);
    EscTick();
    if (g_ovEnabled)
    {
        OvInput();
        if (g_escPanel || g_menuF10) { PanelMouse(dev); OvDraw(dev); }
        else g_panelW = 0;
    }
    MouseClipTick();
    LONGLONG t1 = Qpc();
    FrameLimit(InMission() ? kFpsGame[g_fpsGameIdx] : kFpsMenu[g_fpsMenuIdx]);
    LONGLONG t2 = Qpc();
    HRESULT hr = g_realPresent(dev, a, b, w, c);
    g_tLimit += t2 - t1; g_tPresent += Qpc() - t2;
    return hr;
}

// Code caves for the Esc pause.
//  0x00455317 (Esc key): when the game is paused, Esc normally just unpauses. While *we* paused it for
//             the Esc screen, Esc must close the screen instead, so it is treated as not paused.
//  0x004BC1C2 (HUD): don't draw the game's own "Game Paused" box over the Esc screen for our pause.
static uint32_t g_ret455333 = 0, g_ret455422 = 0, g_ret4BC1CB = 0, g_ret4BC1D4 = 0;
static void InstallEscPause()
{
    InstallFpsLog();
    g_pauseOnEsc = IniInt(L"Overlay", L"PauseOnEsc", 1) != 0;
    g_livePreview = IniInt(L"Overlay", L"LivePreview", 1) != 0;
    g_escPanelOn = IniInt(L"Overlay", L"EscPanel", 1) != 0;
    g_menuSounds = IniInt(L"Overlay", L"MenuSounds", 1) != 0;
    g_menuSoundVol = IniInt(L"Overlay", L"MenuSoundVolume", 10);
    if (g_menuSoundVol < 0) g_menuSoundVol = 0;
    if (g_menuSoundVol > 10) g_menuSoundVol = 10;
    {
        std::wstring m = IniStr(L"Graphics", L"MenuFPS", L"Default"), gm = IniStr(L"Graphics", L"GameFPS", L"Unlimited");
        int mv = _wtoi(m.c_str()), gv = _wtoi(gm.c_str());
        g_fpsMenuIdx = (m[0] == L'U' || m[0] == L'u') ? 6 : 0;
        for (int i = 1; i <= 5; ++i) if (mv == kFpsMenu[i]) g_fpsMenuIdx = i;
        g_fpsGameIdx = 0;
        for (int i = 1; i <= 6; ++i) if (gv == kFpsGame[i]) g_fpsGameIdx = i;
        ApplyMenuCap();
        Log("[FPS] menus: %s, in game: %s", kLblFpsMenu[g_fpsMenuIdx], kLblFpsGame[g_fpsGameIdx]);
    }
    g_ret455333 = Live32(0x00455333); g_ret455422 = Live32(0x00455422);
    g_ret4BC1CB = Live32(0x004BC1CB); g_ret4BC1D4 = Live32(0x004BC1D4);
    uint32_t paused = (uint32_t)(uintptr_t)&g_escPaused;
    std::vector<uint8_t> a;
    Emit8(a, { 0x83, 0x3D }); Emit32(a, Live32(0x00895418)); Emit8(a, { 0x00 });   // cmp dword [EscMenu], 0
    Emit8(a, { 0x74, 0x11 });                                                      // je orig
    Emit8(a, { 0x83, 0x3D }); Emit32(a, paused); Emit8(a, { 0x00 });               // cmp dword [g_escPaused], 0
    Emit8(a, { 0x74, 0x08 });                                                      // je orig
    Emit8(a, { 0x33, 0xC0 });                                                      // xor eax, eax
    Emit8(a, { 0xFF, 0x25 }); Emit32(a, (uint32_t)(uintptr_t)&g_ret455333);        // jmp 0x00455333 (as if not paused)
    Emit8(a, { 0x8B, 0x0D }); Emit32(a, Live32(0x00BF6A44));                       // orig: mov ecx, [paused]
    Emit8(a, { 0x33, 0xC0, 0x3B, 0xC8 });                                          // xor eax,eax / cmp ecx,eax
    Emit8(a, { 0x74, 0x06 });                                                      // je +6
    Emit8(a, { 0xFF, 0x25 }); Emit32(a, (uint32_t)(uintptr_t)&g_ret455422);        // jmp 0x00455422 (unpause)
    bool ok1 = InstallBodyCave("Esc: close screen while paused by it", 0x00455317,
                               "8B 0D 44 6A BF 00 33 C0 3B C8 0F 85 FB 00 00 00", a);
    std::vector<uint8_t> b;
    Emit8(b, { 0xA1 }); Emit32(b, Live32(0x00BF6A44));                             // mov eax, [paused]
    Emit8(b, { 0x85, 0xC0, 0x74, 0x0F });                                          // test / je skip
    Emit8(b, { 0x83, 0x3D }); Emit32(b, paused); Emit8(b, { 0x00 });               // cmp dword [g_escPaused], 0
    Emit8(b, { 0x75, 0x06 });                                                      // jne skip
    Emit8(b, { 0xFF, 0x25 }); Emit32(b, (uint32_t)(uintptr_t)&g_ret4BC1CB);        // jmp draw box
    Emit8(b, { 0xFF, 0x25 }); Emit32(b, (uint32_t)(uintptr_t)&g_ret4BC1D4);        // skip: jmp past it
    bool ok2 = InstallBodyCave("Esc: no 'Game Paused' box", 0x004BC1C2, "A1 44 6A BF 00 85 C0 74 09", b);
    {
        // 0x004DFDF0 takes the mouse messages and recentres the cursor every frame (mouse look): skipped
        // while the menu is open so the cursor can move over it
        std::vector<uint8_t> c;
        Emit8(c, { 0x83, 0x3D }); Emit32(c, (uint32_t)(uintptr_t)&g_menuMouse); Emit8(c, { 0x00 });   // cmp [g_menuMouse],0
        Emit8(c, { 0x74, 0x01, 0xC3 });                                                                // je +1 / ret
        Emit8(c, { 0x83, 0xEC, 0x24, 0x56, 0x8B, 0x35 }); Emit32(c, Live32(0x005562A8));             // original
        InstallBodyCave("Menu: free mouse", 0x004DFDF0, "83 EC 24 56 8B 35 A8 62 55 00", c);
    }
    if (g_escPanelOn && g_ovEnabled)
    {
        // the pause menu replaces the game's "End Mission? (Y/N/R)" text (drawn by 0x004BB460 from two places)
        static const uintptr_t jcc[2] = { 0x004BC131, 0x00481166 };
        static const uint8_t dist[2] = { 0x09, 0x0D };
        for (int i = 0; i < 2; ++i)
        {
            uintptr_t site = VaToLive(jcc[i]);
            const uint8_t want[2] = { 0x74, dist[i] };
            if (site && BytesEqual(site, std::vector<uint8_t>(want, want + 2))) { uint8_t j = 0xEB; WriteMem(site, &j, 1); }
            else Log("[Menu] prompt draw at 0x%08X not found", (unsigned)jcc[i]);
        }
    }
    Log("[Esc] settings beside the Esc screen: %s, pause while open: %s (%s)", g_escPanelOn ? "on" : "off",
        g_pauseOnEsc ? "on" : "off", ok1 && ok2 ? "ok" : "partly installed");
}

// ---------------------------------------------------------------------------
// Smaller map icons (v29). Every icon of the tactical map (TSDicon.tga, 16x16 cells) is drawn through
// 0x005103E0(texture, float corners[8], colour, cell). Seven calls; we shrink the quad about its centre.
// ---------------------------------------------------------------------------
typedef int (__cdecl* IconQuad_t)(void*, const float*, uint32_t, int);
static IconQuad_t g_realIconQuad = nullptr;
static float g_mapIconScale = 1.0f;
static int __cdecl MapIconQuad(void* tex, const float* p, uint32_t colour, int cell)
{
    // v63b: Map icon size applies everywhere. Icons drawn into a cockpit screen texture are in its 128-unit
    // space and shown blown up (about screen height / 552 pixels a unit in the cockpit); icons drawn straight
    // onto the screen were 1 pixel a unit, so on a big screen they came out much smaller: those are scaled to
    // the cockpit screens' look first, so both match.
    float sc = g_mapIconScale * g_mapIconHud;
    bool onScreen = !g_rtScreen;
    // v63i: the HUD map's two direction arrows (calls at 0x004B3450 and 0x004B3568) already come sized for the
    // screen height by the game (x height / 768), unlike the other icons: take that out so they aren't scaled twice
    uintptr_t from = LiveToVa((uintptr_t)__builtin_return_address(0));
    if (onScreen && g_mapIconUnify && g_bbH > 0 && (from == 0x004B3455 || from == 0x004B356D)) sc *= 768.0f / (float)g_bbH;
    if (onScreen && g_mapIconUnify && g_bbH > 0) sc *= (float)g_bbH / 552.0f;
    {
        static int seen = 0; int k = (InCockpitView() ? 1 : 2) * (onScreen ? 3 : 1);
        if (!(seen & (1 << k))) { seen |= 1 << k; Log("[MapIcons] %s view: icons drawn %s (x%.2f)", InCockpitView() ? "cockpit" : "outside the cockpit",
                                                    onScreen ? "on the screen" : "into a cockpit screen texture", sc); }
    }
    if (!p || sc == 1.0f) return g_realIconQuad(tex, p, colour, cell);
    float cx = (p[0] + p[2] + p[4] + p[6]) * 0.25f, cy = (p[1] + p[3] + p[5] + p[7]) * 0.25f, q[8];
    for (int i = 0; i < 4; ++i) { q[2 * i] = cx + (p[2 * i] - cx) * sc; q[2 * i + 1] = cy + (p[2 * i + 1] - cy) * sc; }
    return g_realIconQuad(tex, q, colour, cell);
}
// ---------------------------------------------------------------------------
// Loading screen at 4:3 (v33). 0x00488850 draws loadscrn.pcx over the whole screen through
// 0x005103C0(image, rect{l,t,r,b}, colour). Replaced: black bars, picture centred at 4:3.
// ---------------------------------------------------------------------------
static bool g_loadScreen43 = true;
static void __cdecl LoadScreenDraw()
{
    int32_t img = *GV(0x00898E5C);
    if (!img) return;
    int32_t W = *GV(0x00A7B214), H = *GV(0x00A7B218);
    int32_t rc[4] = { 0, 0, W, H };
    if (g_loadScreen43 && H > 0 && (int64_t)W * 3 > (int64_t)H * 4 + 3)
    {
        int32_t w = H * 4 / 3;
        rc[0] = (W - w) / 2; rc[2] = rc[0] + w;
        if (g_dev) g_dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF000000, 1.0f, 0);
    }
    ((void (__cdecl*)(int32_t, int32_t*, uint32_t))VaToLive(0x005103C0))(img, rc, (uint32_t)*GV(0x00898EE0));
}
// v63c: the loading screen shown when you leave a mission (mnurelod.pcx, 0x004888A0) draws itself twice
// (both buffers) with the same call: both go through here, centred at 4:3 with black bars
static void __cdecl LoadScreenDraw2(int32_t img, int32_t* rc0, uint32_t colour)
{
    int32_t rc[4] = { rc0[0], rc0[1], rc0[2], rc0[3] };
    int32_t W = rc[2] - rc[0], H = rc[3] - rc[1];
    if (H > 0 && (int64_t)W * 3 > (int64_t)H * 4 + 3)
    {
        int32_t w = H * 4 / 3;
        rc[0] += (W - w) / 2; rc[2] = rc[0] + w;
        if (g_dev) g_dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF000000, 1.0f, 0);
    }
    ((void (__cdecl*)(int32_t, int32_t*, uint32_t))VaToLive(0x005103C0))(img, rc, colour);
}
static void InstallLoadScreen()
{
    g_loadScreen43 = IniInt(L"Display", L"LoadScreen43", 1) != 0;
    if (!g_loadScreen43) { Log("[LoadScreen] stretched (game's own)"); return; }
    InstallJmp("LoadScreen: 4:3", 0x00488850, 6, ParseBytes(Widen("55 8B EC 83 EC 10")), (void*)&LoadScreenDraw);
    bool a = RedirectCall(0x00488938, 0x005103C0, (void*)&LoadScreenDraw2), b = RedirectCall(0x00488963, 0x005103C0, (void*)&LoadScreenDraw2);
    Log("[LoadScreen] leaving-mission screen at 4:3: %s", a && b ? "ok" : a || b ? "partly" : "calls not found");
}

// ---------------------------------------------------------------------------
// Keep the mouse inside the game window (v33): ClipCursor to the client area while the game is in
// front; released when it isn't.
// ---------------------------------------------------------------------------
static void MouseClipTick()
{
    static DWORD last = 0;
    DWORD now = GetTickCount();
    if (now - last < 200) return;
    last = now;
    HWND fw = GetForegroundWindow();
    DWORD pid = 0; GetWindowThreadProcessId(fw, &pid);
    bool ours = fw && pid == GetCurrentProcessId() && !IsIconic(fw);
    if (g_gameWnd) UpdateBackdrop(g_gameWnd);
    if (g_clipMouse && ours)
    {
        RECT rc; POINT a = { 0, 0 }, b;
        if (!GetClientRect(fw, &rc) || rc.right <= 0 || rc.bottom <= 0) return;
        b.x = rc.right; b.y = rc.bottom;
        ClientToScreen(fw, &a); ClientToScreen(fw, &b);
        RECT want = { a.x, a.y, b.x, b.y }, cur;
        if (!GetClipCursor(&cur) || !EqualRect(&cur, &want)) ClipCursor(&want);
        g_clipped = true;
    }
    else if (g_clipped) { ClipCursor(nullptr); g_clipped = false; }
}

// ---------------------------------------------------------------------------
// Mouse look in a window (v36). The game confines the cursor with ClipCursor({0,0,639,479}) in SCREEN
// coordinates (0x00456B61) and recentres it at client 320,240 every frame (0x004DFE58), reading the
// offset as mouse look. That only works when the window starts at the screen's top-left corner. With a
// window placed elsewhere (e.g. 1920x1080 centred on a 2560x1440 desktop) the recentre point lies outside
// the clip rectangle, the cursor stops at its edge and the game reads a constant offset: the helicopter
// turns on its own, or the view jumps. The game's clip rectangle is replaced by its window's client area.
// ---------------------------------------------------------------------------
[[maybe_unused]] static BOOL WINAPI MyClipCursor(const RECT* r)
{
    if (r)
    {
        HWND hw = (HWND)(uintptr_t)*GV(0x00FEDB5C);
        RECT c;
        if (hw && GetClientRect(hw, &c) && c.right > 0 && c.bottom > 0)
        {
            POINT a = { 0, 0 }, b = { c.right, c.bottom };
            ClientToScreen(hw, &a); ClientToScreen(hw, &b);
            RECT w = { a.x, a.y, b.x, b.y };
            return ClipCursor(&w);
        }
    }
    return ClipCursor(r);
}
// v38: the real cause. In borderless mode below the desktop resolution, the mod converts cursor positions
// between the window and the game's resolution: SetCursorPos/ClipCursor (game -> screen) and the window
// procedure's mouse messages (screen -> game). But in flight the game also takes mouse messages itself
// with PeekMessage in 0x004DFDF0 and hands them straight to 0x004DFC00, unconverted. It recentres the
// cursor at (converted) 320,240 and reads the unconverted position back: a constant offset (turning
// left at 1920x1080) or, mixed with converted messages, jumps. That one call now converts too.
typedef void (__cdecl* MouseMsg_t)(WPARAM, LPARAM, UINT, int);
static MouseMsg_t g_realMouseMsg = nullptr;
static void __cdecl PeekedMouseMsg(WPARAM wp, LPARAM lp, UINT msg, int flag)
{
    int cw, ch, bw, bh;
    if (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST && msg != WM_MOUSEWHEEL && MouseScale(cw, ch, bw, bh))
    {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        x = ScaleRound(x, bw, cw);
        y = ScaleRound(y, bh, ch);
        lp = MAKELPARAM((WORD)(short)x, (WORD)(short)y);
    }
    g_realMouseMsg(wp, lp, msg, flag);
}
static void InstallClipCursorFix()
{
    uintptr_t site = VaToLive(0x004DFE32), fn = VaToLive(0x004DFC00);
    const uint8_t* p = (const uint8_t*)site;
    if (p && p[0] == 0xE8 && site + 5 + *(const int32_t*)(p + 1) == fn)
    {
        g_realMouseMsg = (MouseMsg_t)fn;
        int32_t rel = (int32_t)((uintptr_t)&PeekedMouseMsg - (site + 5));
        WriteMem(site + 1, &rel, 4);
        Log("[Mouse] flight mouse messages converted like the others (mouse look at lower resolutions): ok");
    }
    else Log("[Mouse] flight mouse call not found - mouse look fix skipped");
}

// ---------------------------------------------------------------------------
// Sharper water reflections (v39). The water is drawn with a reflection rendered into a 256x256 render
// target (0x004D6B90 -> 0x005123C0(256, 256, 0) -> [0x007E16F0]); its viewport follows the target's
// size, so a bigger target simply gives a sharper reflection. Capped at the render height so the
// target never outgrows the depth buffer.
// ---------------------------------------------------------------------------
typedef void* (__cdecl* MakeTarget_t)(int, int, int);
static MakeTarget_t g_realMakeTarget = nullptr;
static int g_reflRes = 1024;
static void* __cdecl MakeReflectionTarget(int w, int h, int flag)
{
    int want = g_reflRes, lim = (int)(g_bbH > 0 && g_bbW > 0 ? (g_bbH < g_bbW ? g_bbH : g_bbW) : 1024);
    int sz = 256;
    while (sz * 2 <= want && sz * 2 <= lim) sz *= 2;
    if (sz != w) Log("[Water] reflection rendered at %dx%d (was %dx%d)", sz, sz, w, h);
    return g_realMakeTarget(sz, sz, flag);
}
// The scene reflection target itself (0x004CDA00: 256x256, or 512 on some cards) is made at
// ReflectionResolution. It has its own depth buffer, so it isn't limited by the screen size.
typedef void* (__cdecl* MakeTargetZ_t)(int, int);
static void __cdecl MakeSceneReflection()
{
    int want = g_reflRes, sz = 256;
    if (*GV(0x00A7B348)) sz = 512;
    while (sz * 2 <= want && sz < 2048) sz *= 2;
    *GV(0x0083E3B4) = sz;
    *GV(0x0083E3B0) = (int32_t)(uintptr_t)((MakeTargetZ_t)VaToLive(0x00512380))(sz, sz);
    static int logged = 0;
    if (logged++ < 3) Log("[Water] scene reflection rendered at %dx%d", sz, sz);
}

// v66b: cutscene fades. While one shot fades into the next, the game draws the other shot as well, into a
// 512x256 picture with its own depth buffer, and lays it over the screen. Its size is given at the one place
// that makes it (push 256 / push 512 / call 0x00512380) and noted in two variables that the drawing goes by.
static bool g_sharpFades = true;
static uint8_t* g_fadeImm[2] = {};                 // the 512 and 256 in "mov [size], n"
static void* __cdecl MakeFadeTarget(int w, int h)
{
    int bw = 512, bh = 256;
    if (g_sharpFades) while (bh * 2 <= (int)g_bbH && bh < 2048) { bw *= 2; bh *= 2; }     // stays 2:1
    const int32_t n[2] = { bw, bh };
    for (int i = 0; i < 2; ++i)
    {
        WriteMem((uintptr_t)g_fadeImm[i], &n[i], 4);
        *(int32_t*)(uintptr_t)*(uint32_t*)(g_fadeImm[i] - 4) = n[i];
    }
    static int logs = 0;
    if (logs++ < 3) Log("[Fades] the cutscenes' second shot is drawn at %dx%d (was %dx%d)", bw, bh, w, h);
    return ((MakeTargetZ_t)VaToLive(0x00512380))(bw, bh);
}
static void InstallFades()
{
    g_sharpFades = IniInt(L"Graphics", L"SharpFades", 1) != 0;
    if (!g_sharpFades) { Log("[Fades] cutscene fades at the game's 512x256"); return; }
    static const uint8_t push[10] = { 0x68, 0, 1, 0, 0, 0x68, 0, 2, 0, 0 };
    uint32_t site = 0; int hits = 0;
    for (uint32_t va = 0x00494000; va < 0x0049A000; ++va)
    {
        const uint8_t* c = (const uint8_t*)VaToLive(va);
        if (memcmp(c, push, 10) == 0 && c[10] == 0xE8 && (uintptr_t)(c + 15) + *(const int32_t*)(c + 11) == VaToLive(0x00512380)) { site = va; ++hits; }
    }
    if (hits == 1)
    {
        uint8_t* c = (uint8_t*)VaToLive(site); int found[2] = {};
        for (int o = -48; o < 80; ++o)
            if (c[o] == 0xC7 && c[o + 1] == 0x05)
                for (int i = 0; i < 2; ++i) if (*(int32_t*)(c + o + 6) == (i ? 256 : 512)) { g_fadeImm[i] = c + o + 6; ++found[i]; }
        if (found[0] == 1 && found[1] == 1 && RedirectCall(site + 10, 0x00512380, (void*)&MakeFadeTarget)) { Log("[Fades] sharp cutscene fades: ok (0x%08X)", site); return; }
    }
    Log("[Fades] the fade picture's code wasn't recognised (%d) - left at 512x256", hits);
}

// v60: "Extra" shadows. The helicopters' shadows are drawn into one 256x256 render target, made when a
// mission loads (0x004D6B90 -> 0x005123C0(256, 256, 0) at 0x004D6BA1), cleared and redrawn for each
// helicopter (0x004D7370, 0x004D76EA) and projected onto the ground. Its drawing code works in 256x256
// pixels (viewport, clear rectangle), so a plain bigger target came out mostly empty and black (v46).
// With Extra we make it ShadowResolution big and scale that 256x256 space onto it with the same
// machinery as the sharper cockpit screens (viewports, clears, pre-transformed draws), recognised by
// its surface. The shadow is the same shape, only sharper.
static void* __cdecl MakeShadowTarget(int w, int h, int flag)
{
    MakeTarget_t real = (MakeTarget_t)VaToLive(0x005123C0);
    if (g_shadowSurf) { g_shadowSurf->Release(); g_shadowSurf = nullptr; }
    if (g_shadowTex) { g_shadowTex->Release(); g_shadowTex = nullptr; }
    g_shadowAgain = false; g_shadowObj = nullptr;
    g_shadowScale = 1;
    g_shadowExtraLoaded = g_shadowExtra;
    if (!g_shadowExtra || w != 256 || h != 256 || *GV(0x00894B64) < 2) return real(w, h, flag);   // Extra = High + bigger
    int lim = (int)(g_bbH > 0 && g_bbW > 0 ? (g_bbH < g_bbW ? g_bbH : g_bbW) : 1024);
    int sz = 256;
    while (sz * 2 <= g_shadowRes && sz * 2 <= lim && sz < 4096) sz *= 2;
    if (sz == 256) return real(w, h, flag);
    g_shadowCapture = true;
    void* t = real(sz, sz, flag);
    g_shadowCapture = false;
    g_shadowObj = (uint8_t*)t;
    IDirect3DSurface8* surf = nullptr;
    if (t && g_shadowTex && SUCCEEDED(g_shadowTex->GetSurfaceLevel(0, &surf)) && surf)
    {
        g_shadowSurf = surf; g_shadowScale = sz / 256;
        Log("[Shadows] Extra: shadow picture rendered at %dx%d (was 256x256)", sz, sz);
        return t;
    }
    // couldn't recognise it: go back to the game's own size
    Log("[Shadows] Extra: couldn't find the shadow target - left at 256x256");
    if (g_shadowTex) { g_shadowTex->Release(); g_shadowTex = nullptr; }
    return t ? t : real(w, h, flag);
}

static void InstallShadows()
{
    g_shadowRes = IniInt(L"Graphics", L"ShadowResolution", 1024);
    g_shadowExtra = _wcsicmp(IniStr(L"Graphics", L"ShadowQuality", L"").c_str(), L"Extra") == 0;
    if (g_shadowRes <= 256) { Log("[Shadows] Extra off (ShadowResolution %d)", g_shadowRes); return; }
    if (!BytesEqual(VaToLive(0x004D6B97), ParseBytes(Widen("68 00 01 00 00 68 00 01 00 00"))))
    { Log("[Shadows] shadow target code doesn't match - Extra not available"); return; }
    g_shadowHook = RedirectCall(0x004D6BA1, 0x005123C0, (void*)&MakeShadowTarget);
    Log("[Shadows] Extra shadows (%dx%d) available: %s, %s", g_shadowRes, g_shadowRes, g_shadowHook ? "ok" : "FAILED",
        g_shadowExtra ? "on" : "off");
}

static void InstallReflections()
{
    g_reflCap = IniInt(L"Graphics", L"ReflectionResolution", 1024);
    if (g_reflCap <= 256) g_reflCap = 1024;                 // v61: on/off is SharpReflections
    g_reflOn = IniInt(L"Graphics", L"SharpReflections", 1) != 0;
    g_reflRes = g_reflOn ? g_reflCap : 256;
    InstallJmp("Water: scene reflection size", 0x004CDA00, 5, ParseBytes(Widen("A1 48 B3 A7 00")), (void*)&MakeSceneReflection);
    if (g_reflRes <= 256) { Log("[Water] reflection at the original 256x256 (switchable)"); return; }
    // v46: the 256x256 target at 0x004D6BA1 is the helicopter's SHADOW (its silhouette, drawn and
    // projected as 256x256), not a reflection: enlarging it left most of it empty and the shadow black.
    // It stays at the game's size.
    Log("[Water] scene reflection up to %dx%d (helicopter shadow left at 256x256)", g_reflRes, g_reflRes);
    if (g_reflRes > 0) return;
    uintptr_t site = VaToLive(0x004D6BA1), fn = VaToLive(0x005123C0);
    const uint8_t* p = (const uint8_t*)site;
    if (!p || p[0] != 0xE8 || site + 5 + *(const int32_t*)(p + 1) != fn || !BytesEqual(VaToLive(0x004D6B97), ParseBytes(Widen("68 00 01 00 00 68 00 01 00 00"))))
    { Log("[Water] reflection target not found - skipped"); return; }
    g_realMakeTarget = (MakeTarget_t)fn;
    int32_t rel = (int32_t)((uintptr_t)&MakeReflectionTarget - (site + 5));
    WriteMem(site + 1, &rel, 4);
    Log("[Water] reflection up to %dx%d: ok", g_reflRes, g_reflRes);
}

static void InstallMapIcons()
{
    {
        const uint8_t* c = (const uint8_t*)VaToLive(0x004B1E0A);
        if (c && c[0] == 0xE8 && (uintptr_t)(c + 5 + *(const int32_t*)(c + 1)) == VaToLive(0x004C9330))
        { g_mapArrowRet = VaToLive(0x004B1E0F); Log("[MapIcons] map arrows kept at the same size at every resolution"); }
    }
    double s = _wtof(IniStr(L"HUD", L"MapIconScale", L"1.0").c_str());
    if (s < 0.3 || s > 2.0) s = 1.0;
    g_mapIconScale = (float)s;
    g_realIconQuad = (IconQuad_t)VaToLive(0x005103E0);
    static const uintptr_t sites[] = { 0x004B1031, 0x004B105D, 0x004B107B, 0x004B1F2C, 0x004B203C, 0x004B3450, 0x004B3568 };
    int n = 0;
    for (uintptr_t va : sites)
    {
        uintptr_t site = VaToLive(va);
        const uint8_t* p = (const uint8_t*)site;
        if (!p || p[0] != 0xE8 || site + 5 + *(const int32_t*)(p + 1) != (uintptr_t)g_realIconQuad) continue;
        int32_t rel = (int32_t)((uintptr_t)&MapIconQuad - (site + 5));
        if (WriteMem(site + 1, &rel, 4)) ++n;
    }
    Log("[MapIcons] icons drawn at %.2fx in the cockpit, the Map icon size option outside it (%d of 7 calls)", s, n);
}

// ---------------------------------------------------------------------------
// Menu cursor at the full frame rate (v42). The game's frame loop (0x0048CC51) runs a fixed 62.5 Hz
// update (every 4th 4 ms step) and draws once per loop. The front end's update (0x0040EF80) pumps the
// window messages and puts the cursor sprite at the mouse (0x004EDD50); its draw (0x0040EF20) only
// draws it. So with the menu FPS unlocked the screen refreshes faster but the cursor still moves at
// 62.5 Hz. Just before the menus are drawn (call at 0x0040EF6C) we move the sprite to the mouse as
// it is now, with the same maths as 0x004EDD94 (and the 4:3 menu mapping when that is on).
// ---------------------------------------------------------------------------
typedef void (__cdecl* VoidFn_t)();
static bool g_smoothCursor = true;
static void __cdecl MenuDrawWrap()
{
    g_feTick = GetTickCount();                    // v68: the game's own menus are on the screen
    uint8_t* const* pObj = (uint8_t* const*)VaToLive(0x007E9E78);
    uint8_t* obj = pObj ? *pObj : nullptr;
    if (g_smoothCursor && obj && g_gameWnd && GetForegroundWindow() == g_gameWnd)
    {
        POINT p; RECT rc;
        if (GetCursorPos(&p) && ScreenToClient(g_gameWnd, &p) && GetClientRect(g_gameWnd, &rc) &&
            p.x >= 0 && p.y >= 0 && p.x < rc.right && p.y < rc.bottom)
        {
            int x = p.x, y = p.y, cw, ch, bw, bh;
            if (MouseScale(cw, ch, bw, bh)) { x = ScaleRound(x, bw, cw); y = ScaleRound(y, bh, ch); }
            const float* kx = (const float*)VaToLive(0x00FEE0AC);
            const float* ky = (const float*)VaToLive(0x00FEE0B0);
            const uint8_t* site = (const uint8_t*)VaToLive(0x004EDD9A);
            float mx;
            if (site && site[0] == 0xE9)          // the 4:3 menu mapping is installed there
            {
                mx = (x - g_menuOff) * g_menuInvS;
                if (mx < kMenuMin) mx = kMenuMin;
                if (mx > kMenuMax) mx = kMenuMax;
            }
            else mx = kx ? x * *kx : (float)x;
            float my = ky ? y * *ky : (float)y;
            *(int32_t*)(obj + 0xB8) = (int32_t)mx;
            *(int32_t*)(obj + 0xBC) = (int32_t)my;
        }
    }
    ((VoidFn_t)VaToLive(0x004E8070))();
}

static void InstallMenuCursor()
{
    g_smoothCursor = IniInt(L"Display", L"SmoothMenuCursor", 1) != 0;
    if (!g_smoothCursor) Log("[Menus] cursor: game's own (62.5 Hz)");
    bool ok = RedirectCall(0x0040EF6C, 0x004E8070, (void*)&MenuDrawWrap);
    Log("[Menus] cursor moved every frame: %s", ok ? "ok" : "call not found - skipped");
}

// ---------------------------------------------------------------------------
// In-flight briefing text (v42). 0x004A2470 (only caller 0x004BBBE2) word-wraps the briefing into the
// box with the HUD font. It measures widths in the font's own pixels and divides the box width by the
// font scale [font+4], but steps down by the unscaled height of 'I' (0x004A24DD). At 1024x768 the scale
// is 1; at 1440p it's 1.875, so the lines pile onto each other. Scale the step too.
// ---------------------------------------------------------------------------
static void InstallBriefingSpacing()
{
    std::vector<uint8_t> b = { 0xDB, 0x45, 0xE0,          // fild dword [ebp-20h]   line height (font pixels)
                               0x8B, 0x4D, 0x0C,          // mov ecx,[ebp+0Ch]      font
                               0xD8, 0x49, 0x04,          // fmul dword [ecx+4]     font scale
                               0xDB, 0x5D, 0xEC,          // fistp dword [ebp-14h]  line step
                               0x8B, 0x4D, 0xEC };        // mov ecx,[ebp-14h]      (as the original left it)
    bool ok = InstallBodyCave("HUD: briefing line spacing", 0x004A24DD, "8B 4D E0 89 4D EC", b);
    Log("[HUD] briefing lines spaced by the font scale: %s", ok ? "ok" : "skipped");
}

// ---------------------------------------------------------------------------
// Reading the game's own files (v42): 0x004E0BB0(name, buffer) returns the size when buffer is null,
// else reads the file (from the game folder or its .pff archives) and returns non-zero on success.
// ---------------------------------------------------------------------------
typedef int (__cdecl* GameRead_t)(const char*, void*);
static bool ReadGameFile(const char* name, std::vector<uint8_t>& out)
{
    GameRead_t f = (GameRead_t)VaToLive(0x004E0BB0);
    if (!f) return false;
    int n = f(name, nullptr);
    if (n <= 0 || n > 16 * 1024 * 1024) return false;
    out.assign((size_t)n + 16, 0);
    if (!f(name, out.data())) return false;
    out.resize((size_t)n);
    return true;
}

// Uncompressed or RLE true-colour TGA -> A8R8G8B8, top row first.
static bool ParseTga(const std::vector<uint8_t>& d, int& w, int& h, std::vector<uint32_t>& px)
{
    if (d.size() < 18) return false;
    int idLen = d[0], cmap = d[1], type = d[2], bpp = d[16], desc = d[17];
    w = d[12] | (d[13] << 8); h = d[14] | (d[15] << 8);
    if (cmap || (type != 2 && type != 10) || (bpp != 24 && bpp != 32) || w <= 0 || h <= 0 || w > 4096 || h > 4096) return false;
    size_t p = 18 + idLen, bytes = (size_t)bpp / 8, n = (size_t)w * h;
    std::vector<uint32_t> raw(n);
    auto pixel = [&](size_t at) -> uint32_t {
        uint32_t b = d[at], g = d[at + 1], r = d[at + 2], a = bytes == 4 ? d[at + 3] : 255;
        return (a << 24) | (r << 16) | (g << 8) | b; };
    size_t i = 0;
    while (i < n)
    {
        if (type == 2) { if (p + bytes > d.size()) return false; raw[i++] = pixel(p); p += bytes; continue; }
        if (p >= d.size()) return false;
        int c = d[p++], cnt = (c & 0x7F) + 1;
        if (c & 0x80) { if (p + bytes > d.size()) return false; uint32_t v = pixel(p); p += bytes; while (cnt-- && i < n) raw[i++] = v; }
        else while (cnt-- && i < n) { if (p + bytes > d.size()) return false; raw[i++] = pixel(p); p += bytes; }
    }
    px.resize(n);
    bool top = (desc & 0x20) != 0;
    for (int y = 0; y < h; ++y) memcpy(&px[(size_t)y * w], &raw[(size_t)(top ? y : h - 1 - y) * w], (size_t)w * 4);
    return true;
}

// ---------------------------------------------------------------------------
// High-resolution HUD art and HUD fonts (v42).
//
// Every texture made from pixels in memory goes through 0x0050E050(name, pixels, w, h, 0, flags), which
// uploads A8R8G8B8 data with D3DX (managed pool, so nothing keeps the buffer). Images loaded by file
// (0x00490720) pass the file name; sprite images (0x0050F6D0, e.g. the map symbols) pass "GIMG:..." right
// after the TGA reader 0x0041A260 decoded the file, so we remember the last decoded name. The game draws
// all of these with UVs from 0 to 1 and sizes from the image's own width and height, so a texture with the
// same picture at 4x or 8x draws in the same place, only sharper. The pictures themselves are in art.h.
//
// HUD fonts (0x004A2160 -> 0x0050C840) are bitmap fonts: 224 glyph rectangles (UVs) and 256x256 pages
// ("GFONT<object>:<page>"). For the Arial fonts we draw every glyph again with Windows' Arial at 2x or
// 4x into the same rectangles (same baseline, same centre, the same dark half-transparent outline), so
// spacing and layout don't change. Arial is always available; Serpentine (the main menu's titles) is
// redrawn the same way if fonts\Serpentine.ttf is present (v48), otherwise it's smoothly enlarged.
// ---------------------------------------------------------------------------
typedef void* (__cdecl* TexCreate_t)(const char*, const void*, int, int, int, uint32_t);
typedef int   (__cdecl* TgaRead_t)(void*, const char*);
typedef int   (__cdecl* HudFontLoad_t)(const char*, void*, int);
static TexCreate_t   g_realTexCreate = nullptr;
static TgaRead_t     g_realTgaRead = nullptr;
static HudFontLoad_t g_realHudFontLoad = nullptr;
static char  g_lastTga[64] = "";
static char  g_hudFontName[64] = "";
static float g_hudFontScale = 0.0f;
// per group (map symbols, weapon pictures, damage helicopter, reticles): 0 original, 1 upscale, 2 redraw
static int   g_artMode[6] = { 2, 1, 1, 1, 1, 2 };   // [4] = menu cursor: 0 original, 1 upscale; [5] = artificial horizon
static int   g_artCount = 0, g_fontCount = 0;

static void BaseNameLower(const char* path, char* out, size_t n)
{
    const char* b = path;
    for (const char* q = path; *q; ++q) if (*q == '\\' || *q == '/' || *q == ':') b = q + 1;
    size_t i = 0;
    for (; b[i] && i + 1 < n; ++i) out[i] = (char)tolower((unsigned char)b[i]);
    out[i] = 0;
}

static TgaRead_t g_realPcxRead = nullptr;
static int g_lastImgW = 0, g_lastImgH = 0;     // size of the image last read (info+0x1C / +0x1E)
static int g_oldImgW = 0, g_oldImgH = 0;       // what v45..v63m read (nearly always 0): kept for the 4x enlargement below
// v63n: width and height are at +0x20 / +0x22, with their product at +0x10 (read from +0x1C / +0x1E before, so
// your own drawings were skipped for the menus' sprite pictures, like the cursor newarow1)
static void NoteImageSize(const void* info)
{
    g_lastImgW = g_lastImgH = g_oldImgW = g_oldImgH = 0;
    if (!info) return;
    const uint8_t* p = (const uint8_t*)info;
    g_oldImgW = *(const int16_t*)(p + 0x1C); g_oldImgH = *(const int16_t*)(p + 0x1E);
    static const int at[2][2] = { { 0x20, 0x10 }, { 0x1C, 0x0C } };
    for (auto& a : at)
    {
        int w = *(const int16_t*)(p + a[0]), h = *(const int16_t*)(p + a[0] + 2);
        if (w > 0 && h > 0 && w * h == *(const int32_t*)(p + a[1])) { g_lastImgW = w; g_lastImgH = h; return; }
    }
}
static int __cdecl TgaReadHook(void* info, const char* name)
{
    if (name) BaseNameLower(name, g_lastTga, sizeof g_lastTga); else g_lastTga[0] = 0;
    int r = g_realTgaRead(info, name);
    NoteImageSize(info);
    return r;
}
static int __cdecl PcxReadHook(void* info, const char* name)
{
    if (name) BaseNameLower(name, g_lastTga, sizeof g_lastTga); else g_lastTga[0] = 0;
    int r = g_realPcxRead(info, name);
    NoteImageSize(info);
    return r;
}

// v45: menu fonts. The menus read each FONT= file (call 0x004E0A50 at 0x004E9B1E) and build it
// (0x0050D2E0 at 0x004E9B38); we note the file name in between so the pages get redrawn like the HUD's.
typedef void* (__cdecl* FileLoad_t)(const char*);
typedef int   (__cdecl* MenuFontBuild_t)(void*, void*);
static char g_pendingFont[64] = "";
static void* __cdecl MenuFontFileWrap(const char* name)
{
    if (name) BaseNameLower(name, g_pendingFont, sizeof g_pendingFont); else g_pendingFont[0] = 0;
    return ((FileLoad_t)VaToLive(0x004E0A50))(name);
}
static int __cdecl MenuFontBuildWrap(void* font, void* data)
{
    float s = 0.0f;
    const float* sy = (const float*)VaToLive(0x00FEE138);          // screen height / 600
    if (sy && *sy > 0.1f && *sy < 20.0f) s = *sy;
    else if (g_gameWnd) { RECT rc; if (GetClientRect(g_gameWnd, &rc)) s = rc.bottom / 600.0f; }
    if (g_hiResFont) strcpy(g_hudFontName, g_pendingFont); else g_hudFontName[0] = 0;   // v61: HD fonts off -> game's own
    g_hudFontScale = s;
    int r = ((MenuFontBuild_t)VaToLive(0x0050D2E0))(font, data);
    g_hudFontName[0] = 0;
    return r;
}

static int __cdecl HudFontLoadHook(const char* name, void* slot, int scale16)
{
    bool mfdFont = (uintptr_t)slot == VaToLive(0x0088EDA4);
    if (name && (mfdFont ? g_mfdWant : g_hiResArt)) BaseNameLower(name, g_hudFontName, sizeof g_hudFontName); else g_hudFontName[0] = 0;
    g_hudFontScale = scale16 / 65536.0f;
    // v46: the cockpit screens' font (arial12, slot 0x0088EDA4) is drawn at 1x into the screen texture,
    // which the mod renders MfdResolution times larger: redraw it at that size too
    if (mfdFont) g_hudFontScale *= (float)(g_mfdWant && g_mfdCap > 1 ? g_mfdCap : 1);
    int r = g_realHudFontLoad(name, slot, scale16);
    g_hudFontName[0] = 0;
    return r;
}

// bilinear enlargement of A8R8G8B8 pixels; sharpen: steepen the alpha edge (for plain white glyphs)
static std::vector<uint32_t> Enlarge(const uint32_t* src, int w, int h, int m, bool sharpen)
{
    int W = w * m, H = h * m;
    std::vector<uint32_t> out((size_t)W * H);
    for (int y = 0; y < H; ++y)
    {
        float fy = (y + 0.5f) / m - 0.5f; int y0 = (int)floorf(fy); float ty = fy - y0;
        int ya = y0 < 0 ? 0 : y0 >= h ? h - 1 : y0, yb = y0 + 1 < 0 ? 0 : y0 + 1 >= h ? h - 1 : y0 + 1;
        for (int x = 0; x < W; ++x)
        {
            float fx = (x + 0.5f) / m - 0.5f; int x0 = (int)floorf(fx); float tx = fx - x0;
            int xa = x0 < 0 ? 0 : x0 >= w ? w - 1 : x0, xb = x0 + 1 < 0 ? 0 : x0 + 1 >= w ? w - 1 : x0 + 1;
            uint32_t p[4] = { src[(size_t)ya * w + xa], src[(size_t)ya * w + xb], src[(size_t)yb * w + xa], src[(size_t)yb * w + xb] };
            float k[4] = { (1 - tx) * (1 - ty), tx * (1 - ty), (1 - tx) * ty, tx * ty };
            float acc[4] = { 0, 0, 0, 0 }, aw = 0;     // colour weighted by alpha, so transparent pixels don't darken edges
            for (int i = 0; i < 4; ++i)
            {
                float a = (p[i] >> 24) / 255.0f;
                acc[3] += a * k[i]; aw += a * k[i];
                for (int c = 0; c < 3; ++c) acc[c] += ((p[i] >> (16 - 8 * c)) & 0xFF) * a * k[i];
            }
            float a = acc[3];
            if (sharpen) { float t = (a - 0.2f) / 0.6f; t = t < 0 ? 0 : t > 1 ? 1 : t; a = t * t * (3 - 2 * t); }
            uint32_t ai = (uint32_t)(a * 255.0f + 0.5f), r = 255, g = 255, b = 255;
            if (aw > 1e-4f) { r = (uint32_t)(acc[0] / aw + 0.5f); g = (uint32_t)(acc[1] / aw + 0.5f); b = (uint32_t)(acc[2] / aw + 0.5f); }
            out[(size_t)y * W + x] = (ai << 24) | (r << 16) | (g << 8) | b;
        }
    }
    return out;
}

// v48: load a real copy of a font the game only ever drew as a small bitmap. Arial needs nothing (every
// Windows box has it); Serpentine (the main menu's big titles) is a commercial font: the mod doesn't include
// it (since v71). A player who owns it can put it in fonts\Serpentine.ttf; it is then loaded privately (FR_PRIVATE: only this process can see it, nothing is
// installed system-wide) so RedrawFontPage can ask GDI for real "Serpentine" glyphs instead of just
// smoothing the game's blurry original.
static void InstallCustomFonts()
{
    std::wstring f = g_fontsDir + L"Serpentine.ttf";
    DWORD attr = GetFileAttributesW(f.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY))
    {
        Log("[Font] no fonts\\Serpentine.ttf (optional) - menu titles are made from the game's own letters");
        return;
    }
    int n = AddFontResourceExW(f.c_str(), FR_PRIVATE, nullptr);
    g_haveSerpentine = n > 0;
    Log("[Font] fonts\\Serpentine.ttf: %s", g_haveSerpentine ? "loaded (menu titles will be redrawn with it)" : "failed to load");
}

// which real TrueType face (if any) should stand in for one of the game's bitmap fonts, by file name
static const char* FontFaceFor(const char* file, size_t& prefixLen)
{
    if (strncmp(file, "arial", 5) == 0) { prefixLen = 5; return "Arial"; }
    if (strncmp(file, "couri", 5) == 0) { prefixLen = 5; return "Courier New"; }        // v65: the cutscenes' captions
    if (g_haveSerpentine && strncmp(file, "serp", 4) == 0) { prefixLen = 4; return "Serpentine"; }
    prefixLen = 0;
    return nullptr;
}

struct FontGlyph { int32_t page; float u0, v0, u1, v1; };

// ink box of the light (fill) pixels of one glyph cell
static bool InkBox(const uint32_t* page, int x0, int y0, int x1, int y1, int& l, int& t, int& r, int& b)
{
    l = x1; t = y1; r = x0 - 1; b = y0 - 1;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
        {
            uint32_t p = page[(size_t)y * 256 + x];
            if ((p >> 24) >= 0x80 && ((p >> 8) & 0xFF) >= 0x80) { if (x < l) l = x; if (x > r) r = x; if (y < t) t = y; if (y > b) b = y; }
        }
    return r >= l;
}

static std::vector<uint32_t> RedrawFontPage(const uint32_t* page, const FontGlyph* g, int pageNo, const char* file, int m, bool& ok)
{
    ok = false;
    std::vector<uint32_t> out = Enlarge(page, 256, 256, m, false);   // fallback for any glyph we don't redraw
    size_t prefixLen = 0;
    const char* face = FontFaceFor(file, prefixLen);
    if (!face) { out = Enlarge(page, 256, 256, m, true); ok = true; return out; }
    // bold/italic from what follows the family name: arial16b.fnt -> "16b.fnt" has a 'b'; serpbi34.fnt ->
    // "bi34.fnt" has both. The ".fnt" suffix itself never contains either letter, so this is unambiguous.
    const char* suffix = file + prefixLen;
    bool bold = strchr(suffix, 'b') != nullptr;
    bool italic = strchr(suffix, 'i') != nullptr;
    // the original's style: a dark outline around white letters?
    size_t light = 0, dark = 0;
    for (int i = 0; i < 256 * 256; ++i)
        if ((page[i] >> 24) >= 0x40) { if (((page[i] >> 8) & 0xFF) >= 0x80) ++light; else ++dark; }
    bool outline = dark > light / 8;
    // size: Arial's 'H' as tall as the original's
    const FontGlyph& H = g['H' - 0x20];
    if (H.page != pageNo) return out;
    int hl, ht, hr, hb;
    int hx0 = (int)(H.u0 * 256 + 0.5f), hy0 = (int)(H.v0 * 256 + 0.5f), hx1 = (int)(H.u1 * 256 + 0.5f), hy1 = (int)(H.v1 * 256 + 0.5f);
    if (hx1 <= hx0 || hy1 <= hy0 || hx1 > 256 || hy1 > 256 || !InkBox(page, hx0, hy0, hx1, hy1, hl, ht, hr, hb)) return out;
    float capPx = (float)(hb - ht + 1) * m;
    float baseRel = (float)(hb + 1 - hy0);              // baseline below the cell top, original pixels
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) return out;
    MAT2 mat = { { 0, 1 }, { 0, 0 }, { 0, 0 }, { 0, 1 } };
    HFONT font = nullptr;
    int lfh = -(int)(capPx / 0.716f + 0.5f);            // Arial's cap height is 0.716 em
    for (int pass = 0; pass < 2; ++pass)
    {
        if (font) DeleteObject(font);
        font = CreateFontA(lfh, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, italic ? TRUE : FALSE, 0, 0, ANSI_CHARSET, OUT_TT_ONLY_PRECIS, CLIP_DEFAULT_PRECIS,
                           ANTIALIASED_QUALITY, VARIABLE_PITCH | FF_SWISS, face);
        if (!font) break;
        SelectObject(dc, font);
        if (strncmp(file, "couri", 5) == 0)                // v65: no Courier New on this PC: keep the game's letters
        {
            char f[64] = ""; GetTextFaceA(dc, sizeof f, f);
            if (_stricmp(f, face) != 0) { SelectObject(dc, GetStockObject(SYSTEM_FONT)); DeleteObject(font); DeleteDC(dc); return out; }
        }
        GLYPHMETRICS gm;
        if (GetGlyphOutlineA(dc, 'H', GGO_METRICS, &gm, 0, nullptr, &mat) == GDI_ERROR || gm.gmBlackBoxY == 0) break;
        if (pass == 0) lfh = (int)(lfh * capPx / gm.gmBlackBoxY - 0.5f);
    }
    if (!font) { DeleteDC(dc); return out; }
    // v63b: Serpentine's / & + @ [ ] etc. are empty boxes in the TTF (the end-of-mission "31/65" showed a
    // box): those characters come from Arial Bold at the same cap height instead
    HFONT fallback = nullptr;
    if (_stricmp(face, "Serpentine") == 0)
        fallback = CreateFontA(-(int)(capPx / 0.716f + 0.5f), 0, 0, 0, FW_BOLD, italic ? TRUE : FALSE, 0, 0, ANSI_CHARSET, OUT_TT_ONLY_PRECIS,
                               CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, VARIABLE_PITCH | FF_SWISS, "Arial");
    const int W = 256 * m;
    const float rad = 0.95f * m;                         // outline thickness: about one original pixel
    std::vector<float> cov, outl;
    std::vector<uint8_t> bits;
    int drawn = 0;
    for (int c = 0x21; c < 0x100; ++c)
    {
        const FontGlyph& e = g[c - 0x20];
        if (e.page != pageNo) continue;
        int cx0 = (int)(e.u0 * 256 + 0.5f), cy0 = (int)(e.v0 * 256 + 0.5f), cx1 = (int)(e.u1 * 256 + 0.5f), cy1 = (int)(e.v1 * 256 + 0.5f);
        if (cx0 < 0 || cy0 < 0 || cx1 > 256 || cy1 > 256 || cx1 <= cx0 || cy1 <= cy0) continue;
        int il, it, ir, ib;
        if (!InkBox(page, cx0, cy0, cx1, cy1, il, it, ir, ib)) continue;      // nothing drawn there in the original
        // v48: a font without this character (Serpentine has no / & + @ [ ] ...) would give its blank
        // "missing" glyph: keep the game's own (smoothed) letter instead
        bool useFb = fallback && !isalnum(c) && !strchr(" .,:;!?'-\"()", c);
        SelectObject(dc, useFb ? fallback : font);
        {
            char ch = (char)c; WORD gi = 0;
            if (GetGlyphIndicesA(dc, &ch, 1, &gi, GGI_MARK_NONEXISTING_GLYPHS) == GDI_ERROR || gi == 0xFFFF) continue;
        }
        GLYPHMETRICS gm;
        DWORD need = GetGlyphOutlineA(dc, (UINT)c, GGO_GRAY8_BITMAP, &gm, 0, nullptr, &mat);
        if (need == GDI_ERROR || need == 0 || gm.gmBlackBoxX == 0) continue;
        bits.assign(need, 0);
        if (GetGlyphOutlineA(dc, (UINT)c, GGO_GRAY8_BITMAP, &gm, need, bits.data(), &mat) == GDI_ERROR) continue;
        int bw = (int)gm.gmBlackBoxX, bh = (int)gm.gmBlackBoxY, pitch = (bw + 3) & ~3;
        // the cell at the new size, cleared, and the glyph placed on the same baseline and centre
        int X0 = cx0 * m, Y0 = cy0 * m, X1 = cx1 * m, Y1 = cy1 * m, CW = X1 - X0, CH = Y1 - Y0;
        float centre = ((il + ir + 1) * 0.5f - cx0) * m;
        int gx = (int)floorf(centre - bw * 0.5f + 0.5f);
        int gy = (int)floorf(baseRel * m + 0.5f) - gm.gmptGlyphOrigin.y;
        cov.assign((size_t)CW * CH, 0.0f);
        for (int y = 0; y < bh; ++y)
            for (int x = 0; x < bw; ++x)
            {
                int px = gx + x, py = gy + y;
                if (px < 0 || py < 0 || px >= CW || py >= CH) continue;
                cov[(size_t)py * CW + px] = bits[(size_t)y * pitch + x] / 64.0f;
            }
        outl.assign((size_t)CW * CH, 0.0f);
        if (outline)
        {
            int R = (int)ceilf(rad);
            for (int y = 0; y < CH; ++y)
                for (int x = 0; x < CW; ++x)
                {
                    float best = 0.0f;
                    for (int dy = -R; dy <= R && best < 1.0f; ++dy)
                        for (int dx = -R; dx <= R; ++dx)
                        {
                            int sx = x + dx, sy = y + dy;
                            if (sx < 0 || sy < 0 || sx >= CW || sy >= CH) continue;
                            float d = sqrtf((float)(dx * dx + dy * dy)), w = rad + 0.5f - d;
                            if (w <= 0) continue;
                            float v = cov[(size_t)sy * CW + sx] * (w > 1 ? 1 : w);
                            if (v > best) best = v;
                        }
                    outl[(size_t)y * CW + x] = best;
                }
        }
        for (int y = 0; y < CH; ++y)
            for (int x = 0; x < CW; ++x)
            {
                float f = cov[(size_t)y * CW + x], o = outl[(size_t)y * CW + x] * 0.5f;
                float a = f + (1.0f - f) * o;                    // white letter over a 50% black outline
                float lum = a > 1e-4f ? f / a : 1.0f;
                uint32_t ai = (uint32_t)(a * 255.0f + 0.5f), li = (uint32_t)(lum * 255.0f + 0.5f);
                out[(size_t)(Y0 + y) * W + X0 + x] = (ai << 24) | (li << 16) | (li << 8) | li;
            }
        ++drawn;
    }
    SelectObject(dc, GetStockObject(SYSTEM_FONT));
    DeleteObject(font);
    if (fallback) DeleteObject(fallback);
    DeleteDC(dc);
    ok = drawn > 0;
    return out;
}

// v45: other pictures that can be enlarged: 0 = menu buttons, arrows and sliders, 1 = FARP screen,
static int g_miscMode[2] = { 1, 0 };     // 0 original, 1 upscale
static int MiscArtGroup(const char* base)
{
    static const char* const menu[] = { "temp_btn.tga", "tm10_btn.tga", "tmp2_btn.tga", "tmp3_btn.tga", "tmp4_btn.tga", "tmp5_btn.tga",
        "tmp6_btn.tga", "tmp7_btn.tga", "tmp8_btn.tga", "tmp9_btn.tga", "navbtn10.pcx", "lt_arrw.tga", "rt_arrw.tga", "up_arrw.tga",
        "dn_arrw.tga", "sld_aud.tga", "sld_camp.tga", "sld_ctrl.tga", "sld_game.tga", "sld_host.tga", "sld_mis.tga", "sld_pio.tga",
        "sld_vid.tga", "sld_line.tga", "newarow2.tga" };
    static const char* const farp[] = { "farpback.pcx", "farpboxa.pcx", "farpefam.tga", "farpi02.pcx", "farpi03.pcx", "farpi04.pcx",
        "farpiarl.pcx", "farpiarr.pcx", "farpiefa.pcx" };
    for (const char* n : menu) if (strcmp(base, n) == 0) return 0;
    for (const char* n : farp) if (strcmp(base, n) == 0) return 1;
    return -1;
}


// ---------------------------------------------------------------------------
// Live gauges on a cockpit screen picture (v59). The right-hand MFD shows MFD1.PCX (0x004B39B0) as a
// textured polygon in the cockpit (0x004AB49B), not a render target, so we draw live bars straight into
// that texture: when your art\mfd1.png is uploaded we catch the D3D texture it becomes (device
// CreateTexture, during the game's 0x0050E050) and keep the picture; every frame each gauge whose value
// changed restores its rectangle from the picture and fills its share, in every mip level.
// Gauges are listed in the ini ([MfdGauges] Gauge1..Gauge32): source, min, max, the rectangle in pixels of
// a 1024x1024 picture, direction and colour. Sources are the table below - add one there to make a new
// value available to the ini.
//   TRQ     engine torque in percent, the number the HUD's TRQ bar shows (0x0088E748, set by the flight model)
//   DMG     damage in percent: 0 undamaged, 100 destroyed (100 - HEALTH)
//   HEALTH  hit points left in percent, what the HUD's Damage bar shows
// ---------------------------------------------------------------------------
struct GaugeSource { const char* name; float (*get)(); };
static float GaugeTorque() { uintptr_t a = VaToLive(0x0088E748); return a ? (float)*(volatile int*)a : 0.0f; }
// v60: the player's health in percent, worked out like the HUD's Damage bar (0x00431620): hit points
// (object +0xD4) over the helicopter type's maximum (type +0x108), times 3 on Easy (difficulty -1,
// [0x00894C1C]), which is also what the game starts you with (0x004324EA).
static bool PlayerHitPoints(int& hp, int& mx)
{
    uintptr_t pp = VaToLive(0x00A748C0), dp = VaToLive(0x00894C1C);
    if (!pp || !dp) return false;
    uint8_t* obj = *(uint8_t**)pp;
    if (!obj) return false;
    uint8_t* type = *(uint8_t**)(obj + 4);
    if (!type) return false;
    hp = *(volatile int16_t*)(obj + 0xD4);
    mx = *(int16_t*)(type + 0x108);
    if (mx <= 0) mx = 1;
    if (*(int*)dp == -1) mx *= 3;
    return true;
}
static float GaugeHealth()
{
    int hp = 0, mx = 1;
    if (!PlayerHitPoints(hp, mx)) return 100.0f;
    float f = 100.0f * (float)hp / (float)mx;
    return f < 0 ? 0 : f > 100 ? 100 : f;
}
static float GaugeDamage() { return 100.0f - GaugeHealth(); }
static const GaugeSource kGaugeSources[] = {
    { "TRQ", &GaugeTorque },
    { "DMG", &GaugeDamage },
    { "HEALTH", &GaugeHealth },
};
enum { GAUGE_UP, GAUGE_DOWN, GAUGE_RIGHT, GAUGE_LEFT };
struct Gauge { int src; float vmin, vmax, x0, y0, x1, y1; int dir; uint32_t color; int last; };
static std::vector<Gauge> g_gauges;
static char g_gaugeTexName[64] = "mfd1";            // art file (stem) the gauges are drawn on
static bool g_gaugesOn = false;
static volatile bool g_gaugeCapture = false;       // set while the game uploads that picture
static IDirect3DTexture8* g_gaugeTex = nullptr;
static std::vector<std::vector<uint32_t>> g_gaugeBase;   // the picture per mip level (A8R8G8B8)
static std::vector<int> g_gaugeLW, g_gaugeLH;
static D3DFORMAT g_gaugeFmt = D3DFMT_UNKNOWN;

typedef HRESULT (STDMETHODCALLTYPE* CreateTex_t)(IDirect3DDevice8*, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DTexture8**);
static CreateTex_t g_realCreateTex = nullptr;
static HRESULT STDMETHODCALLTYPE HookedCreateTex(IDirect3DDevice8* dev, UINT w, UINT h, UINT lv, DWORD use, D3DFORMAT f, D3DPOOL pool, IDirect3DTexture8** out)
{
    HRESULT hr = g_realCreateTex(dev, w, h, lv, use, f, pool, out);
    if (g_gaugeCapture && SUCCEEDED(hr) && out && *out)
    {   // the last one made during the upload is the one the game keeps
        if (g_gaugeTex) g_gaugeTex->Release();
        g_gaugeTex = *out; g_gaugeTex->AddRef();
    }
    if (g_shadowCapture && SUCCEEDED(hr) && out && *out && (use & D3DUSAGE_RENDERTARGET))
    {
        if (g_shadowTex) g_shadowTex->Release();
        g_shadowTex = *out; g_shadowTex->AddRef();
    }
    return hr;
}

static void InstallGauges()
{
    g_masterVol = IniInt(L"Audio", L"MasterVolume", 10);                  // v61
    if (g_masterVol < 0) g_masterVol = 0;
    if (g_masterVol > 10) g_masterVol = 10;
    ApplyMasterVolume();
    g_gauges.clear();
    g_gaugesUser = IniInt(L"MfdGauges", L"Enabled", 1) != 0;   // v63: HD MFD off also drops them (no HD picture to draw on)
    std::wstring t = IniStr(L"MfdGauges", L"Texture", L"mfd1");
    size_t n = 0;
    for (; n < t.size() && n + 1 < sizeof g_gaugeTexName; ++n) g_gaugeTexName[n] = (char)tolower((int)t[n]);
    g_gaugeTexName[n] = 0;
    for (int i = 1; i <= 32; ++i)
    {
        wchar_t key[16]; swprintf(key, 16, L"Gauge%d", i);
        std::wstring v = IniStr(L"MfdGauges", key, L"");
        if (v.empty()) continue;
        std::string a; for (wchar_t c : v) a += (char)c;
        char src[32] = "", dir[16] = "up", col[16] = "5FDB7E";
        Gauge g = {};
        int got = sscanf(a.c_str(), " %31[^,], %f, %f, %f, %f, %f, %f, %15[^,], %15s", src, &g.vmin, &g.vmax, &g.x0, &g.y0, &g.x1, &g.y1, dir, col);
        if (got < 7) { Log("[Gauges] Gauge%d: can't read \"%s\"", i, a.c_str()); continue; }
        char* e = src + strlen(src); while (e > src && e[-1] == ' ') *--e = 0;
        g.src = -1;
        for (size_t k = 0; k < sizeof kGaugeSources / sizeof kGaugeSources[0]; ++k)
            if (_stricmp(src, kGaugeSources[k].name) == 0) g.src = (int)k;
        if (g.src < 0) { Log("[Gauges] Gauge%d: unknown source \"%s\"", i, src); continue; }
        g.dir = _strnicmp(dir, "down", 4) == 0 ? GAUGE_DOWN : _strnicmp(dir, "right", 5) == 0 ? GAUGE_RIGHT :
                _strnicmp(dir, "left", 4) == 0 ? GAUGE_LEFT : GAUGE_UP;
        g.color = 0xFF000000u | (uint32_t)strtoul(col, nullptr, 16);
        if (g.vmax == g.vmin) g.vmax = g.vmin + 1;
        g.last = -1;
        g_gauges.push_back(g);
    }
    g_gaugesOn = !g_gauges.empty();
    Log("[Gauges] %d live gauge(s) on art\\%s.png", (int)g_gauges.size(), g_gaugeTexName);
}

static bool GaugeTarget(const char* base)   // "mfd1.pcx" -> stem matches?
{
    if (!g_gaugesOn) return false;
    size_t n = strlen(g_gaugeTexName);
    return strncmp(base, g_gaugeTexName, n) == 0 && (base[n] == '.' || base[n] == 0);
}

// The game is about to upload our picture (A8R8G8B8, w x h): note it, and catch its texture.
static void GaugeBeforeUpload(const uint32_t* px, int w, int h)
{
    g_gaugeBase.clear(); g_gaugeLW.clear(); g_gaugeLH.clear();
    g_gaugeBase.push_back(std::vector<uint32_t>(px, px + (size_t)w * h));
    g_gaugeLW.push_back(w); g_gaugeLH.push_back(h);
    g_gaugeCapture = true;
}

static void GaugeAfterUpload()
{
    g_gaugeCapture = false;
    if (!g_gaugeTex) { Log("[Gauges] couldn't find the texture of art\\%s.png - gauges off", g_gaugeTexName); return; }
    D3DSURFACE_DESC d;
    if (FAILED(g_gaugeTex->GetLevelDesc(0, &d)) || d.Pool == D3DPOOL_DEFAULT ||
        !(d.Format == D3DFMT_A8R8G8B8 || d.Format == D3DFMT_X8R8G8B8 || d.Format == D3DFMT_R5G6B5 ||
          d.Format == D3DFMT_A1R5G5B5 || d.Format == D3DFMT_X1R5G5B5 || d.Format == D3DFMT_A4R4G4B4) ||
        (int)d.Width != g_gaugeLW[0] || (int)d.Height != g_gaugeLH[0])
    {
        Log("[Gauges] texture of art\\%s.png can't be drawn on (format %d, pool %d, %ux%u) - gauges off", g_gaugeTexName,
            (int)d.Format, (int)d.Pool, d.Width, d.Height);
        g_gaugeTex->Release(); g_gaugeTex = nullptr; return;
    }
    g_gaugeFmt = d.Format;
    DWORD levels = g_gaugeTex->GetLevelCount();
    for (DWORD l = 1; l < levels; ++l)
    {   // box-filtered copy of the picture for each smaller level
        const std::vector<uint32_t>& up = g_gaugeBase.back();
        int uw = g_gaugeLW.back(), uh = g_gaugeLH.back();
        int lw = uw > 1 ? uw / 2 : 1, lh = uh > 1 ? uh / 2 : 1;
        std::vector<uint32_t> dn((size_t)lw * lh);
        for (int y = 0; y < lh; ++y)
            for (int x = 0; x < lw; ++x)
            {
                uint32_t s[4] = { up[(size_t)(y * 2 % uh) * uw + x * 2 % uw], up[(size_t)(y * 2 % uh) * uw + (x * 2 + 1) % uw],
                                  up[(size_t)((y * 2 + 1) % uh) * uw + x * 2 % uw], up[(size_t)((y * 2 + 1) % uh) * uw + (x * 2 + 1) % uw] };
                uint32_t o = 0;
                for (int c = 0; c < 32; c += 8)
                    o |= (((s[0] >> c & 255) + (s[1] >> c & 255) + (s[2] >> c & 255) + (s[3] >> c & 255) + 2) / 4) << c;
                dn[(size_t)y * lw + x] = o;
            }
        g_gaugeBase.push_back(std::move(dn)); g_gaugeLW.push_back(lw); g_gaugeLH.push_back(lh);
    }
    for (Gauge& g : g_gauges) g.last = -1;
    Log("[Gauges] drawing on art\\%s.png's texture (%ux%u, %lu level(s), format %d)", g_gaugeTexName, d.Width, d.Height,
        (unsigned long)levels, (int)d.Format);
}

static inline void GaugePut(uint8_t* row, int x, uint32_t c)
{
    switch (g_gaugeFmt)
    {
    case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8: ((uint32_t*)row)[x] = c; break;
    case D3DFMT_R5G6B5:   ((uint16_t*)row)[x] = (uint16_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F)); break;
    case D3DFMT_A1R5G5B5: case D3DFMT_X1R5G5B5:
        ((uint16_t*)row)[x] = (uint16_t)(((c >> 31) << 15) | ((c >> 9) & 0x7C00) | ((c >> 6) & 0x03E0) | ((c >> 3) & 0x001F)); break;
    case D3DFMT_A4R4G4B4: ((uint16_t*)row)[x] = (uint16_t)(((c >> 16) & 0xF000) | ((c >> 12) & 0x0F00) | ((c >> 8) & 0x00F0) | ((c >> 4) & 0x000F)); break;
    default: break;
    }
}

// Every frame: redraw the gauges whose value moved by a pixel or more.
static void ModSnapshot();
static void ModHotkeys();
static void GaugeTick()
{
    if (!InMission()) ModSnapshot();                     // v61
    ModHotkeys();                                        // v63
    {   // v62: (re)apply the master volume once the game's sound is running
        static DWORD first = 0; static bool done = false;
        DWORD now = GetTickCount(); if (!first) first = now;
        if (!done && now - first > 3000) { done = true; ApplyMasterVolume(); }
    }
    {   // v60: log the player's hit points once per helicopter (mission start, respawn)
        static void* seen = nullptr;
        uintptr_t pp = VaToLive(0x00A748C0);
        void* obj = pp ? *(void**)pp : nullptr;
        int hp = 0, mx = 0;
        if (obj && obj != seen && InMission() && PlayerHitPoints(hp, mx) && hp > 0)
        {
            seen = obj;
            int d = *(int*)VaToLive(0x00894C1C);
            Log("[Health] player %d/%d hit points (difficulty %s%s)", hp, mx,
                d == -1 ? "Easy" : d == 0 ? "Normal" : d == 1 ? "Advanced" : "?", d == -1 ? ", 3x the helicopter's own" : "");
        }
    }
    if (!g_gaugesOn || !g_gaugeTex || g_gaugeBase.empty()) return;
    const float ref = 1024.0f;
    for (Gauge& g : g_gauges)
    {
        float f = 0.0f;                                    // switched off: draw them empty (the plain picture)
        if (g_gaugesUser)
        {
            float v = kGaugeSources[g.src].get();
            f = (v - g.vmin) / (g.vmax - g.vmin);
            f = f < 0 ? 0 : f > 1 ? 1 : f;
        }
        bool vert = g.dir == GAUGE_UP || g.dir == GAUGE_DOWN;
        float len0 = (vert ? g.y1 - g.y0 : g.x1 - g.x0) * (float)g_gaugeLW[0] / ref;
        int step = (int)(f * len0 + 0.5f);                 // filled length in level-0 pixels
        if (step == g.last) continue;
        g.last = step;
        for (size_t l = 0; l < g_gaugeBase.size(); ++l)
        {
            int lw = g_gaugeLW[l], lh = g_gaugeLH[l];
            float sx = (float)lw / ref, sy = (float)lh / ref;
            int x0 = (int)(g.x0 * sx), y0 = (int)(g.y0 * sy), x1 = (int)(g.x1 * sx + 0.999f), y1 = (int)(g.y1 * sy + 0.999f);
            if (x0 < 0) x0 = 0;
            if (y0 < 0) y0 = 0;
            if (x1 > lw) x1 = lw;
            if (y1 > lh) y1 = lh;
            if (x1 <= x0 || y1 <= y0) continue;
            float len = vert ? g.y1 * sy - g.y0 * sy : g.x1 * sx - g.x0 * sx;
            float fill = f * len;
            RECT r = { x0, y0, x1, y1 };
            D3DLOCKED_RECT lr;
            if (FAILED(g_gaugeTex->LockRect((UINT)l, &lr, &r, 0))) continue;
            for (int y = y0; y < y1; ++y)
            {
                uint8_t* row = (uint8_t*)lr.pBits + (size_t)(y - y0) * lr.Pitch;
                for (int x = x0; x < x1; ++x)
                {
                    // how much of this pixel is inside the filled part (soft edge on the moving end)
                    float a;
                    switch (g.dir)
                    {
                    case GAUGE_UP:    a = ((float)y + 1.0f) - (g.y1 * sy - fill); break;
                    case GAUGE_DOWN:  a = (g.y0 * sy + fill) - (float)y; break;
                    case GAUGE_RIGHT: a = (g.x0 * sx + fill) - (float)x; break;
                    default:          a = ((float)x + 1.0f) - (g.x1 * sx - fill); break;
                    }
                    a = a < 0 ? 0 : a > 1 ? 1 : a;
                    uint32_t b = g_gaugeBase[l][(size_t)y * lw + x], c = b;
                    if (a > 0)
                    {
                        uint32_t ai = (uint32_t)(a * 256.0f);
                        c = 0xFF000000u;
                        for (int s = 0; s < 24; s += 8)
                            c |= ((((g.color >> s) & 255) * ai + ((b >> s) & 255) * (256 - ai)) >> 8) << s;
                    }
                    GaugePut(row, x - x0, c);
                }
            }
            g_gaugeTex->UnlockRect((UINT)l);
        }
    }
}

// v63n: where the visible part of each letter is inside its cell (pixels of the original font page)
struct GlyphInk { int16_t l, t, r, b; };            // r, b: one past the last; l >= r: empty
static std::unordered_map<uint32_t, std::vector<GlyphInk>> g_fontInk;      // font object -> letters from ' '
static void NoteFontInk(const char* name, const uint32_t* page)
{
    unsigned long obj = 0; long pageNo = -1;
    if (sscanf(name + 5, "%8lX:%ld", &obj, &pageNo) != 2 || !obj || pageNo < 0) return;
    std::vector<GlyphInk>& v = g_fontInk[(uint32_t)obj];
    if (v.size() != 224) v.assign(224, GlyphInk{ 0, 0, 0, 0 });
    const FontGlyph* g = (const FontGlyph*)(uintptr_t)(obj + 0x12C);
    for (int i = 0; i < 224; ++i)
    {
        if (g[i].page != pageNo) continue;
        int x0 = (int)(g[i].u0 * 256 + 0.5f), y0 = (int)(g[i].v0 * 256 + 0.5f), x1 = (int)(g[i].u1 * 256 + 0.5f), y1 = (int)(g[i].v1 * 256 + 0.5f), l, t, rr, b;
        GlyphInk k = { 0, 0, 0, 0 };
        if (x0 >= 0 && y0 >= 0 && x1 > x0 && y1 > y0 && x1 <= 256 && y1 <= 256 && InkBox(page, x0, y0, x1, y1, l, t, rr, b) && rr >= l)
            k = { (int16_t)(l - x0), (int16_t)(t - y0), (int16_t)(rr + 1 - x0), (int16_t)(b + 1 - y0) };
        v[i] = k;
    }
}
// v65: the cutscenes' captions (couri20b.fnt) are loaded by the cutscene code itself, not by the HUD's or the
// menus' font loader, so nobody tells us the font's name. Its one page is recognised by its contents.
static bool IsCaptionFont(const uint32_t* page)
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < 256 * 256; i += 37) h = (h ^ page[i]) * 16777619u;
    return h == 0xfa467ca2u;
}
static void CallersText(const uint32_t* sp, char* out, size_t n);
// v65: for the blocky picture of the previous shot in the cutscenes' fades: which pictures the game draws into
static void NotePicture(const char* what, unsigned w, unsigned h, const uint32_t* sp)
{
    static uint32_t seen[24]; static int count = 0;
    const uint32_t k = (w << 16 | h) * 31u + (uint32_t)what[0];
    for (int i = 0; i < count; ++i) if (seen[i] == k) return;
    if (count >= 24) return;
    seen[count++] = k;
    char t[200]; CallersText(sp, t, sizeof t);
    Log("[Pictures] %s %ux%u%s, from%s", what, w, h, InMission() ? " in a mission" : "", t);
}
static void* __cdecl TexCreateHook(const char* name, const void* data, int w, int h, int z, uint32_t flags)
{
    if (name && data && w == 256 && h == 256 && strncmp(name, "GFONT", 5) == 0) NoteFontInk(name, (const uint32_t*)data);
    if (!data && name) { uint32_t here = 0; NotePicture("empty texture", (unsigned)w, (unsigned)h, &here); }
    const bool caption = g_hiResArt && !g_hudFontName[0] && name && data && w == 256 && h == 256 && strncmp(name, "GFONT", 5) == 0 && IsCaptionFont((const uint32_t*)data);
    const char* fontName = caption ? "couri20b.fnt" : g_hudFontName;
    const float fontScale = caption ? (g_bbH > 720 ? 4.0f : 2.0f) : g_hudFontScale;
    if (name && data && w > 0 && h > 0)
    {
        // HUD font pages
        if (fontName[0] && strncmp(name, "GFONT", 5) == 0 && w == 256 && h == 256 && fontScale > 1.05f)
        {
            unsigned long obj = 0; long pageNo = -1;
            if (sscanf(name + 5, "%8lX:%ld", &obj, &pageNo) == 2 && obj && pageNo >= 0 && pageNo < 16)
            {
                int m = fontScale > 2.0f ? 4 : 2;
                bool ok = false;
                std::vector<uint32_t> px = RedrawFontPage((const uint32_t*)data, (const FontGlyph*)(uintptr_t)(obj + 0x12C), (int)pageNo, fontName, m, ok);
                if (ok)
                {
                    if (g_fontCount++ < 12 || caption)
                    {
                        size_t pfx = 0;
                        const char* face = FontFaceFor(fontName, pfx);
                        char how[32];
                        if (face) snprintf(how, sizeof how, "redrawn with %s", face); else strcpy(how, "smoothed");
                        Log("[HiRes] font %s page %ld at %dx (%s)", fontName, pageNo, m, how);
                    }
                    return g_realTexCreate(name, px.data(), w * m, h * m, z, flags);
                }
                if (caption) Log("[HiRes] the cutscenes' caption font couldn't be redrawn - left as it is");
            }
        }
        // HUD and map pictures (v63: the cockpit screens' pictures follow HD MFD, the rest HD HUD)
        if (g_hiResArt || g_mfdWant)
        {
            char base[64];
            bool gimg = strncmp(name, "GIMG:", 5) == 0;
            if (gimg) strcpy(base, g_lastTga);
            else
            {   // v58: some HUD loaders (0x004A3500 and friends, e.g. the artificial horizon's ball) name the
                // texture "<file>:<n>"; drop that ":<n>" so the file name is matched, not just "<n>"
                char tmp[260];
                strncpy(tmp, name, sizeof tmp - 1); tmp[sizeof tmp - 1] = 0;
                char* colon = strrchr(tmp, ':');
                if (colon && colon > tmp)
                {
                    *colon = 0;
                    if (!strchr(tmp, '.')) *colon = ':';      // not "<file.ext>:<n>": leave it alone
                }
                BaseNameLower(tmp, base, sizeof base);
            }
            {
                bool mfdPic = strncmp(base, "mfd1.", 5) == 0 || strncmp(base, "c_ah_0", 6) == 0;
                if (mfdPic && !g_mfdWant && GaugeTarget(base))
                {   // HD MFD off: the game's own screen picture, so no gauges on it this mission
                    if (g_gaugeTex) { g_gaugeTex->Release(); g_gaugeTex = nullptr; }
                    g_gaugeBase.clear();
                }
                if (mfdPic ? !g_mfdWant : !g_hiResArt) base[0] = 0;   // switched off: the game's own picture
            }
            // v45: your own drawing for any picture the game loads by file (menus, FARP, ...), including
            // sprite tiles: the image sits at the top left of its (power-of-two) tile
            int iw = gimg ? g_lastImgW : w, ih = gimg ? g_lastImgH : h;
            bool oneTile = !gimg || (strcmp(name + strlen(name) - 2, ":0") == 0 && iw > 0 && ih > 0 && iw <= w && ih <= h);
            if (base[0] && oneTile)
            {
                std::vector<uint32_t> mine; int cw = 0, chh = 0;
                int nA = 0; const art::Asset* aa = art::Assets(nA);
                bool premul = false;
                for (int i = 0; i < nA; ++i) if (strcmp(base, aa[i].file) == 0) premul = aa[i].premul;
                if (LoadArtPng(base, iw, ih, mine, cw, chh, premul))
                {
                    if (strncmp(base, "newarow", 7) == 0) ShrinkArt(mine, cw, chh, iw * 4);
                    int k = cw / iw;
                    if ((long long)w * k <= 8192 && (long long)h * k <= 8192)
                    {
                        std::vector<uint32_t> tile;
                        const uint32_t* pxp = mine.data();
                        if (gimg && (iw != w || ih != h))
                        {
                            tile.assign((size_t)w * k * h * k, 0);
                            for (int y = 0; y < chh; ++y) memcpy(&tile[(size_t)y * w * k], &mine[(size_t)y * cw], (size_t)cw * 4);
                            pxp = tile.data();
                        }
                        if (g_artCount++ < 60) Log("[HiRes] %s: your drawing from the art folder (%dx%d)", base, cw, chh);
                        if (GaugeTarget(base) && !gimg)
                        {   // v59: live gauges are drawn on this one: catch its texture
                            GaugeBeforeUpload(pxp, w * k, h * k);
                            void* t = g_realTexCreate(name, pxp, w * k, h * k, z, flags);
                            GaugeAfterUpload();
                            return t;
                        }
                        return g_realTexCreate(name, pxp, w * k, h * k, z, flags);
                    }
                    Log("[HiRes] art\\%s.png: %dx too big for one texture - ignored", base, k);
                }
            }
            // v45: menu buttons/arrows/sliders and FARP pictures: faithful 4x enlargement by group
            {
                int grp = MiscArtGroup(base);
                bool tile0 = !gimg || (oneTile && g_oldImgW > 0 && g_oldImgH > 0 && g_oldImgW <= w && g_oldImgH <= h);   // as before v63n
                if (grp >= 0 && g_miscMode[grp] == 1 && tile0 && (long long)w * 4 <= 8192 && (long long)h * 4 <= 8192)
                {
                    std::vector<uint32_t> px = art::Upscale((const uint32_t*)data, w, h, 4);
                    if (g_artCount++ < 60) Log("[HiRes] %s upscaled 4x", base);
                    return g_realTexCreate(name, px.data(), w * 4, h * 4, z, flags);
                }
            }
            int n = 0; const art::Asset* a = art::Assets(n);
            for (int i = 0; i < n; ++i)
                if (a[i].w == w && a[i].h == h && strcmp(base, a[i].file) == 0)
                {
                    int grp = a[i].group < 0 || a[i].group > 5 ? 0 : a[i].group;
                    int mode = g_artMode[grp];
                    if (mode == 0) break;
                    if (mode == 1 || !a[i].draw)
                    {
                        bool cursor = grp == 4;                       // solid picture: crisp edge, 8x
                        int um = cursor ? 8 : 4;
                        std::vector<uint32_t> px = art::Upscale((const uint32_t*)data, w, h, um, cursor);
                        if (g_artCount++ < 40) Log("[HiRes] %s upscaled %dx", a[i].file, um);
                        return g_realTexCreate(name, px.data(), w * um, h * um, z, flags);
                    }
                    art::Canvas c(a[i].w, a[i].h, a[i].scale);
                    a[i].draw(c);
                    std::vector<uint32_t> px = c.Pixels(a[i].premul);
                    if (g_artCount++ < 40) Log("[HiRes] %s drawn at %dx (%dx%d)", a[i].file, a[i].scale, c.Width(), c.Height());
                    return g_realTexCreate(name, px.data(), c.Width(), c.Height(), z, flags);
                }
        }
    }
    return g_realTexCreate(name, data, w, h, z, flags);
}

static void InstallHiResArt()
{
    g_hiResArt  = IniInt(L"HUD", L"HiResArt", 1) != 0;
    g_hiResFont = IniInt(L"Display", L"HiResMenuFont", 1) != 0;   // v63: "HD main menu fonts"
    g_paperdoll = IniInt(L"HUD", L"Paperdoll", 1) == 2 ? 2 : 1;
    g_flirLod = IniInt(L"Main", L"FixTargetCameraModel", 1) != 0;
    static const wchar_t* const keys[4] = { L"MapSymbols", L"WeaponPictures", L"DamageHelicopter", L"Reticles" };
    static const wchar_t* const defs[4] = { L"Redraw", L"Upscale", L"Upscale", L"Upscale" };
    for (int i = 0; i < 4; ++i)
    {
        std::wstring v = IniStr(L"HUD", keys[i], defs[i]);
        wchar_t c0 = v.empty() ? L'U' : (wchar_t)towupper(v[0]);
        g_artMode[i] = c0 == L'R' ? 2 : c0 == L'O' ? 0 : 1;
    }
    g_artMode[4] = IniInt(L"HUD", L"SharpCursor", 1) ? 1 : 0;
    {
        std::wstring v = IniStr(L"Display", L"MenuPictures", L"Upscale");
        g_miscMode[0] = (!v.empty() && (v[0] == L'O' || v[0] == L'o')) ? 0 : 1;
        v = IniStr(L"HUD", L"FarpPictures", L"Original");
        g_miscMode[1] = (!v.empty() && (v[0] == L'U' || v[0] == L'u')) ? 1 : 0;
        v = IniStr(L"HUD", L"HorizonPictures", L"Redraw");
        wchar_t h0 = v.empty() ? L'R' : (wchar_t)towupper(v[0]);
        g_artMode[5] = h0 == L'U' ? 1 : h0 == L'O' ? 0 : 2;
    }
    // v61: the hooks are always in place; HD art / HD fonts switch what they do (from the next load)
    g_realTexCreate = (TexCreate_t)HookFunc("HiRes: textures", 0x0050E050, "64 A1 00 00 00 00 6A FF", (void*)&TexCreateHook);
    if (!g_realTexCreate) { Log("[HiRes] texture function not found - HUD art left alone"); return; }
    {
        g_realTgaRead = (TgaRead_t)HookFunc("HiRes: TGA names", 0x0041A260, "55 8B EC 83 EC 24 53 56", (void*)&TgaReadHook);
        g_realPcxRead = (TgaRead_t)HookFunc("HiRes: PCX names", 0x0041A6B0, "55 8B EC B8 60 1C 00 00", (void*)&PcxReadHook);
    }
    if (true)                                                     // v63: switchable (g_hiResFont)
    {
        bool a1 = RedirectCall(0x004E9B1E, 0x004E0A50, (void*)&MenuFontFileWrap);
        bool a2 = a1 && RedirectCall(0x004E9B38, 0x0050D2E0, (void*)&MenuFontBuildWrap);
        Log("[HiRes] menu fonts redrawn: %s", a1 && a2 ? "ok" : "calls not found - skipped");
    }
    g_realHudFontLoad = (HudFontLoad_t)HookFunc("HiRes: HUD fonts", 0x004A2160, "55 8B EC 83 EC 08 56 57", (void*)&HudFontLoadHook);
    int n = 0; art::Assets(n);
    static const char* const mn[3] = { "original", "upscaled", "redrawn" };
    Log("[HiRes] %d pictures: map symbols %s, weapon pictures %s, damage helicopter %s, reticles %s; HUD fonts %s", n,
        g_hiResArt ? mn[g_artMode[0]] : "original", g_hiResArt ? mn[g_artMode[1]] : "original",
        g_hiResArt ? mn[g_artMode[2]] : "original", g_hiResArt ? mn[g_artMode[3]] : "original",
        g_hiResArt && g_realHudFontLoad ? "redrawn" : "off");
}

// --- DirectInput: blank the keyboard for the game while the overlay is open ---
typedef HRESULT (WINAPI* DI8Create_t)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
typedef HRESULT (STDMETHODCALLTYPE* DICreateDevice_t)(void*, REFGUID, void**, void*);
typedef HRESULT (STDMETHODCALLTYPE* DIGetState_t)(void*, DWORD, void*);
typedef HRESULT (STDMETHODCALLTYPE* DIGetData_t)(void*, DWORD, void*, DWORD*, DWORD);
static DI8Create_t      g_realDI8Create = nullptr;
static DICreateDevice_t g_realDICreateDevice = nullptr;
static DIGetState_t     g_realGetState = nullptr;
static DIGetData_t      g_realGetData = nullptr;
static void* volatile   g_kbd = nullptr;
static const GUID kGuidSysKeyboard = { 0x6F1D2B61, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };

static void OvClosed(int vk)
{
    g_ovCloseVk = vk;
    g_ovCloseDik = MapVirtualKeyA((UINT)vk, 0);
    g_ovCloseTime = GetTickCount();
}

static bool CloseKeyActive()
{
    if (g_ovCloseDik && GetTickCount() - g_ovCloseTime > 1500) g_ovCloseDik = 0;   // failsafe
    return g_ovCloseDik != 0;
}

static HRESULT STDMETHODCALLTYPE HookedGetState(void* dev, DWORD cb, void* data)
{
    HRESULT hr = g_realGetState(dev, cb, data);
    if (dev == g_kbd && data && SUCCEEDED(hr))
    {
        uint8_t* k = (uint8_t*)data;
        if (g_ovOpen) memset(data, 0, cb);
        else if (cb == 256)
        {
            if (CloseKeyActive() && g_ovCloseDik < 256)
            {
                if (k[g_ovCloseDik] & 0x80) k[g_ovCloseDik] = 0;    // still held: hide it
                else g_ovCloseDik = 0;                             // released: done
            }
            UINT dik = MapVirtualKeyA((UINT)g_ovKey, 0);            // the panel key never reaches the game
            if (dik && dik < 256) k[dik] = 0;
        }
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE HookedGetData(void* dev, DWORD cbObj, void* rgdod, DWORD* inOut, DWORD flags)
{
    HRESULT hr = g_realGetData(dev, cbObj, rgdod, inOut, flags);
    if (dev == g_kbd && inOut && SUCCEEDED(hr) && rgdod && cbObj >= 8 && !(flags & 1 /* DIGDD_PEEK */))
    {
        UINT dik = MapVirtualKeyA((UINT)g_ovKey, 0);
        bool closing = CloseKeyActive();
        DWORD n = 0;
        for (DWORD i = 0; i < *inOut; ++i)
        {
            uint8_t* e = (uint8_t*)rgdod + (size_t)i * cbObj;
            DWORD ofs = *(DWORD*)e, val = *(DWORD*)(e + 4);
            bool press = (val & 0x80) != 0;
            bool drop = ofs == dik;                                // panel key: never
            if (g_ovOpen && press) drop = true;                    // open: drop presses, keep releases
            if (closing && ofs == g_ovCloseDik) { drop = true; if (!press) g_ovCloseDik = 0; }
            if (drop) continue;
            if (n != i) memmove((uint8_t*)rgdod + (size_t)n * cbObj, e, cbObj);
            ++n;
        }
        *inOut = n;
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE HookedDICreateDevice(void* di, REFGUID guid, void** out, void* outer)
{
    HRESULT hr = g_realDICreateDevice(di, guid, out, outer);
    if (SUCCEEDED(hr) && out && *out && IsEqualGUID(guid, kGuidSysKeyboard))
    {
        g_kbd = *out;
        PatchVtable(*out, 9, (void*)&HookedGetState, (void**)&g_realGetState);
        PatchVtable(*out, 10, (void*)&HookedGetData, (void**)&g_realGetData);
        Log("[Overlay] keyboard device hooked (blocked while the settings panel is open)");
    }
    return hr;
}

static HRESULT WINAPI HookedDI8Create(HINSTANCE inst, DWORD ver, REFIID iid, LPVOID* out, LPUNKNOWN outer)
{
    HRESULT hr = g_realDI8Create(inst, ver, iid, out, outer);
    if (SUCCEEDED(hr) && out && *out) PatchVtable(*out, 3, (void*)&HookedDICreateDevice, (void**)&g_realDICreateDevice);
    return hr;
}

static int VkFromName(const std::wstring& n)
{
    if ((n[0] == L'F' || n[0] == L'f') && n.size() >= 2) { int f = _wtoi(n.c_str() + 1); if (f >= 1 && f <= 12) return VK_F1 + f - 1; }
    if (_wcsicmp(n.c_str(), L"Insert") == 0) return VK_INSERT;
    if (_wcsicmp(n.c_str(), L"Home") == 0) return VK_HOME;
    if (_wcsicmp(n.c_str(), L"End") == 0) return VK_END;
    if (_wcsicmp(n.c_str(), L"PageUp") == 0) return VK_PRIOR;
    if (_wcsicmp(n.c_str(), L"PageDown") == 0) return VK_NEXT;
    if (_wcsicmp(n.c_str(), L"Pause") == 0) return VK_PAUSE;
    if (_wcsicmp(n.c_str(), L"ScrollLock") == 0) return VK_SCROLL;
    if (_wcsicmp(n.c_str(), L"None") == 0 || _wcsicmp(n.c_str(), L"Off") == 0) return 0;
    return VK_F10;
}

static void InstallOverlayInput()
{
    g_ovEnabled = IniInt(L"Overlay", L"Enabled", 1) != 0;
    g_ovKey = VkFromName(IniStr(L"Overlay", L"Key", L"F10"));
    g_ovKeyVk = g_ovKey;
    if (!g_ovEnabled) { Log("[Overlay] disabled in the ini"); return; }
    uintptr_t slot = VaToLive(0x00556000);
    HMODULE di = GetModuleHandleW(L"dinput8.dll");
    FARPROC real = di ? GetProcAddress(di, "DirectInput8Create") : nullptr;
    if (slot && real && *(uintptr_t*)slot == (uintptr_t)real)
    {
        g_realDI8Create = (DI8Create_t)(void*)real;
        uintptr_t hook = (uintptr_t)&HookedDI8Create;
        WriteMem(slot, &hook, 4);
        Log("[Overlay] DirectInput hooked; settings panel key: %s", Narrow(IniStr(L"Overlay", L"Key", L"F10")).c_str());
    }
    else Log("[Overlay] DirectInput import not found - the panel works but keys also reach the game");
}

// ---------------------------------------------------------------------------
// Sharper cockpit screens (v27). The MFDs are drawn into tiny render targets (0x004AAE60: two 128x128,
// one 64x64), with hard-coded 128/64 sizes throughout their drawing code and 2D content in pre-
// transformed (XYZRHW) pixels of that small space. We create them MfdResolution times bigger and, while
// the game renders into one of them:
//   - viewports given in the small space are scaled up (the 3D target camera then renders at full res)
//   - XYZRHW draws are re-read as XYZB1 (same 16-byte position) with an orthographic projection that
//     maps the small pixel space onto the big target, so 2D text, boxes and the map are drawn sharp
//     without touching the vertex data (vertex buffers included).
// The scale (3, 5 or 6) gives sizes no other render target uses (384/192 at 3), which is how they are
// recognised in SetRenderTarget.
// ---------------------------------------------------------------------------
static float g_rtOrig = 0;           // its original size
static D3DVIEWPORT8 g_vpGame;        // the game's viewport in the original small space
typedef HRESULT (STDMETHODCALLTYPE* SetRT_t)(IDirect3DDevice8*, IDirect3DSurface8*, IDirect3DSurface8*);
typedef HRESULT (STDMETHODCALLTYPE* SetVP_t)(IDirect3DDevice8*, CONST D3DVIEWPORT8*);
typedef HRESULT (STDMETHODCALLTYPE* GetVP_t)(IDirect3DDevice8*, D3DVIEWPORT8*);
typedef HRESULT (STDMETHODCALLTYPE* SetVS_t)(IDirect3DDevice8*, DWORD);
typedef HRESULT (STDMETHODCALLTYPE* Clear_t)(IDirect3DDevice8*, DWORD, CONST D3DRECT*, DWORD, D3DCOLOR, float, DWORD);
typedef HRESULT (STDMETHODCALLTYPE* DrawP_t)(IDirect3DDevice8*, D3DPRIMITIVETYPE, UINT, UINT);
typedef HRESULT (STDMETHODCALLTYPE* DrawIP_t)(IDirect3DDevice8*, D3DPRIMITIVETYPE, UINT, UINT, UINT, UINT);
typedef HRESULT (STDMETHODCALLTYPE* DrawPUP_t)(IDirect3DDevice8*, D3DPRIMITIVETYPE, UINT, CONST void*, UINT);
typedef HRESULT (STDMETHODCALLTYPE* DrawIPUP_t)(IDirect3DDevice8*, D3DPRIMITIVETYPE, UINT, UINT, UINT, CONST void*, D3DFORMAT, CONST void*, UINT);
static SetRT_t g_realSetRT; static SetVP_t g_realSetVP; static GetVP_t g_realGetVP; static SetVS_t g_realSetVS;
static Clear_t g_realClear; static DrawP_t g_realDrawP; static DrawIP_t g_realDrawIP; static DrawPUP_t g_realDrawPUP; static DrawIPUP_t g_realDrawIPUP;

// v63l: after changing to a lower resolution in a mission, a target made for the old one (Extra shadows,
// reflections) can be bigger than the screen's new depth buffer, which Direct3D refuses. It gets its own then.
static bool g_liveChanged = false;
static IDirect3DSurface8* g_bigZ = nullptr;
static IDirect3DSurface8* DepthFor(IDirect3DDevice8* dev, IDirect3DSurface8* rt, IDirect3DSurface8* z)
{
    D3DSURFACE_DESC a, b;
    if (!g_liveChanged || !rt || !z || FAILED(rt->GetDesc(&a)) || FAILED(z->GetDesc(&b)) || !(a.Usage & D3DUSAGE_RENDERTARGET) || (a.Width <= b.Width && a.Height <= b.Height)) return z;
    D3DSURFACE_DESC c;
    if (g_bigZ && (FAILED(g_bigZ->GetDesc(&c)) || c.Width < a.Width || c.Height < a.Height)) { g_bigZ->Release(); g_bigZ = nullptr; }
    if (!g_bigZ && FAILED(dev->CreateDepthStencilSurface(a.Width, a.Height, b.Format, D3DMULTISAMPLE_NONE, &g_bigZ))) g_bigZ = nullptr;
    return g_bigZ ? g_bigZ : z;
}
static HRESULT STDMETHODCALLTYPE HookedSetRT(IDirect3DDevice8* dev, IDirect3DSurface8* rt, IDirect3DSurface8* z)
{
    if (g_shadowAgain && InMission())
    {
        IDirect3DTexture8* t = *(IDirect3DTexture8**)(g_shadowObj + 8); IDirect3DSurface8* surf = nullptr;
        if (t)
        {
            g_shadowAgain = false;
            if (SUCCEEDED(t->GetSurfaceLevel(0, &surf)) && surf) { g_shadowTex = t; t->AddRef(); g_shadowSurf = surf; } else g_shadowScale = 1;
        }
    }
    HRESULT hr = g_realSetRT(dev, rt, DepthFor(dev, rt, z));
    if (SUCCEEDED(hr) && rt)
    {
        D3DSURFACE_DESC d;
        g_rtScale = 1;
        if (SUCCEEDED(rt->GetDesc(&d)) && (int)d.Height != g_bbH) { uint32_t here = 0; NotePicture("drawing into", d.Width, d.Height, &here); }
        {   // v63b: which kind of render target is set (for the map icons)
            D3DSURFACE_DESC q2;
            g_rtScreen = SUCCEEDED(rt->GetDesc(&q2)) && (q2.Usage & D3DUSAGE_RENDERTARGET) && q2.Width == q2.Height &&
                         q2.Width <= 1024u && (void*)rt != (void*)g_shadowSurf;
        }
        if (g_mfdMult > 1 && SUCCEEDED(rt->GetDesc(&d)) && (d.Usage & D3DUSAGE_RENDERTARGET) && d.Width == d.Height &&
            (d.Width == 128u * g_mfdMult || d.Width == 64u * g_mfdMult))
        {
            g_rtScale = g_mfdMult;
            g_rtOrig = (float)(d.Width / g_mfdMult);
            g_vpGame.X = 0; g_vpGame.Y = 0; g_vpGame.Width = d.Width / g_mfdMult; g_vpGame.Height = d.Height / g_mfdMult;
            g_vpGame.MinZ = 0; g_vpGame.MaxZ = 1;
        }
        else if (g_shadowSurf && (void*)rt == (void*)g_shadowSurf && g_shadowScale > 1)
        {   // v60: the bigger shadow picture: the game draws it in 256x256 space
            g_rtScale = g_shadowScale;
            g_rtOrig = 256.0f;
            g_vpGame.X = 0; g_vpGame.Y = 0; g_vpGame.Width = 256; g_vpGame.Height = 256;
            g_vpGame.MinZ = 0; g_vpGame.MaxZ = 1;
        }
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE HookedSetVP(IDirect3DDevice8* dev, CONST D3DVIEWPORT8* vp)
{
    if (g_reliefDraw) return D3D_OK;                 // v63k: our picture's own viewport stays
    if (g_rtScale > 1 && vp && vp->X + vp->Width <= (DWORD)g_rtOrig && vp->Y + vp->Height <= (DWORD)g_rtOrig)
    {
        g_vpGame = *vp;
        D3DVIEWPORT8 s = *vp;
        s.X *= g_rtScale; s.Y *= g_rtScale; s.Width *= g_rtScale; s.Height *= g_rtScale;
        return g_realSetVP(dev, &s);
    }
    if (g_rtScale > 1 && vp)     // already in big-target units
    {
        g_vpGame = *vp;
        g_vpGame.X /= g_rtScale; g_vpGame.Y /= g_rtScale; g_vpGame.Width /= g_rtScale; g_vpGame.Height /= g_rtScale;
    }
    return g_realSetVP(dev, vp);
}

static HRESULT STDMETHODCALLTYPE HookedGetVP(IDirect3DDevice8* dev, D3DVIEWPORT8* vp)
{
    HRESULT hr = g_realGetVP(dev, vp);
    if (SUCCEEDED(hr) && vp && g_rtScale > 1) *vp = g_vpGame;
    return hr;
}

static HRESULT STDMETHODCALLTYPE HookedSetVS(IDirect3DDevice8* dev, DWORD h)
{
    g_fvf = h;
    return g_realSetVS(dev, h);
}

static HRESULT STDMETHODCALLTYPE HookedClear(IDirect3DDevice8* dev, DWORD n, CONST D3DRECT* r, DWORD f, D3DCOLOR c, float z, DWORD s)
{
    if (g_rtScale > 1 && n && r && n <= 64)
    {
        D3DRECT big[64];
        for (DWORD i = 0; i < n; ++i)
        { big[i].x1 = r[i].x1 * g_rtScale; big[i].y1 = r[i].y1 * g_rtScale; big[i].x2 = r[i].x2 * g_rtScale; big[i].y2 = r[i].y2 * g_rtScale; }
        return g_realClear(dev, n, big, f, c, z, s);
    }
    return g_realClear(dev, n, r, f, c, z, s);
}

// Pre-transformed draw into a scaled target: draw it as XYZB1 through an orthographic projection.
struct RhwState { D3DMATRIX w, v, p; DWORD light, fog, blend, clip; bool on; };
static bool BeginRhw(IDirect3DDevice8* dev, RhwState& st)
{
    st.on = false;
    if (g_reliefDraw) ++g_reliefDraws;
    if (g_rtScale <= 1 || (g_fvf & 1) || (g_fvf & D3DFVF_POSITION_MASK) != D3DFVF_XYZRHW || !g_vpGame.Width || !g_vpGame.Height) return false;
    dev->GetTransform(D3DTS_WORLD, &st.w); dev->GetTransform(D3DTS_VIEW, &st.v); dev->GetTransform(D3DTS_PROJECTION, &st.p);
    dev->GetRenderState(D3DRS_LIGHTING, &st.light); dev->GetRenderState(D3DRS_FOGENABLE, &st.fog);
    dev->GetRenderState(D3DRS_VERTEXBLEND, &st.blend); dev->GetRenderState(D3DRS_CLIPPING, &st.clip);
    D3DMATRIX id = {}; id._11 = id._22 = id._33 = id._44 = 1.0f;
    float vw = (float)g_vpGame.Width, vh = (float)g_vpGame.Height, vx = (float)g_vpGame.X, vy = (float)g_vpGame.Y;
    D3DMATRIX o = {};
    o._11 = 2.0f / vw; o._22 = -2.0f / vh; o._33 = 1.0f; o._44 = 1.0f;
    // v59: an RHW edge at small x lands on big pixel x*S (so a fill from 0 covers big pixel 0 too); the
    // old +0.5 small-pixel offset shifted everything one big pixel right/down and left the target's first
    // column uncovered (the white line on the moving map's left edge)
    const float half = 0.5f / (float)g_rtScale;
    o._41 = -1.0f + (half - vx) * 2.0f / vw;
    o._42 =  1.0f - (half - vy) * 2.0f / vh;
    dev->SetTransform(D3DTS_WORLD, &id); dev->SetTransform(D3DTS_VIEW, &id); dev->SetTransform(D3DTS_PROJECTION, &o);
    dev->SetRenderState(D3DRS_LIGHTING, FALSE); dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_VERTEXBLEND, D3DVBF_DISABLE); dev->SetRenderState(D3DRS_CLIPPING, TRUE);
    g_realSetVS(dev, (g_fvf & ~D3DFVF_POSITION_MASK) | D3DFVF_XYZB1);
    st.on = true;
    return true;
}
static void EndRhw(IDirect3DDevice8* dev, RhwState& st)
{
    if (!st.on) return;
    g_realSetVS(dev, g_fvf);
    dev->SetTransform(D3DTS_WORLD, &st.w); dev->SetTransform(D3DTS_VIEW, &st.v); dev->SetTransform(D3DTS_PROJECTION, &st.p);
    dev->SetRenderState(D3DRS_LIGHTING, st.light); dev->SetRenderState(D3DRS_FOGENABLE, st.fog);
    dev->SetRenderState(D3DRS_VERTEXBLEND, st.blend); dev->SetRenderState(D3DRS_CLIPPING, st.clip);
}

// v72: HUD and reticle opacity. The HUD's lines, texts and pictures are drawn at once, with whatever states the game
// has set. While a part of it is drawn (FadeScope), the result of the texture stages goes through one more stage that
// multiplies its opacity; a draw that wasn't transparent is made so. Everything is put back after each draw.
struct FadeState { bool on = false, blendSet = false, testSet = false; DWORD n = 0, tf = 0, ab = 0, src = 0, dst = 0, ref = 0, a[5] = {}, next = 0; };
static bool BeginFade(IDirect3DDevice8* dev, FadeState& f)               // false: draw nothing
{
    if (g_fadeNow >= 255 || g_reliefDraw) return true;
    if (g_fadeNow <= 0) return false;
    DWORD op = 0; f.n = 0;
    while (f.n < 7 && SUCCEEDED(dev->GetTextureStageState(f.n, D3DTSS_COLOROP, &op)) && op > D3DTOP_DISABLE) ++f.n;
    if (f.n >= 7) return true;
    static const D3DTEXTURESTAGESTATETYPE k[5] = { D3DTSS_COLOROP, D3DTSS_COLORARG1, D3DTSS_COLORARG2, D3DTSS_ALPHAOP, D3DTSS_ALPHAARG1 };
    DWORD aarg2 = 0, test = 0;
    for (int i = 0; i < 5; ++i) dev->GetTextureStageState(f.n, k[i], &f.a[i]);
    dev->GetTextureStageState(f.n, D3DTSS_ALPHAARG2, &aarg2);
    dev->GetTextureStageState(f.n + 1, D3DTSS_COLOROP, &f.next);
    dev->GetRenderState(D3DRS_TEXTUREFACTOR, &f.tf); dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &f.ab);
    dev->GetRenderState(D3DRS_SRCBLEND, &f.src); dev->GetRenderState(D3DRS_DESTBLEND, &f.dst);
    dev->GetRenderState(D3DRS_ALPHATESTENABLE, &test); dev->GetRenderState(D3DRS_ALPHAREF, &f.ref);
    const DWORD v = (DWORD)g_fadeNow;
    const bool viaAlpha = !f.ab || f.src == D3DBLEND_SRCALPHA;           // otherwise the colours are added as they are
    dev->SetRenderState(D3DRS_TEXTUREFACTOR, v << 24 | v << 16 | v << 8 | v);
    dev->SetTextureStageState(f.n, D3DTSS_COLORARG1, D3DTA_CURRENT); dev->SetTextureStageState(f.n, D3DTSS_COLORARG2, D3DTA_TFACTOR);
    dev->SetTextureStageState(f.n, D3DTSS_COLOROP, viaAlpha ? D3DTOP_SELECTARG1 : D3DTOP_MODULATE);
    dev->SetTextureStageState(f.n, D3DTSS_ALPHAARG1, D3DTA_CURRENT); dev->SetTextureStageState(f.n, D3DTSS_ALPHAARG2, D3DTA_TFACTOR);
    dev->SetTextureStageState(f.n, D3DTSS_ALPHAOP, f.ab || test ? D3DTOP_MODULATE : D3DTOP_SELECTARG2);
    if (f.next != D3DTOP_DISABLE) dev->SetTextureStageState(f.n + 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    if (!f.ab)
    {
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA); dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA); f.blendSet = true;
    }
    if (test && f.ref) { dev->SetRenderState(D3DRS_ALPHAREF, f.ref * v / 255); f.testSet = true; }
    f.src |= aarg2 << 16; f.on = true;
    return true;
}
static void EndFade(IDirect3DDevice8* dev, FadeState& f)
{
    if (!f.on) return;
    static const D3DTEXTURESTAGESTATETYPE k[5] = { D3DTSS_COLOROP, D3DTSS_COLORARG1, D3DTSS_COLORARG2, D3DTSS_ALPHAOP, D3DTSS_ALPHAARG1 };
    for (int i = 0; i < 5; ++i) dev->SetTextureStageState(f.n, k[i], f.a[i]);
    dev->SetTextureStageState(f.n, D3DTSS_ALPHAARG2, f.src >> 16);
    if (f.next != D3DTOP_DISABLE) dev->SetTextureStageState(f.n + 1, D3DTSS_COLOROP, f.next);
    dev->SetRenderState(D3DRS_TEXTUREFACTOR, f.tf);
    if (f.blendSet) { dev->SetRenderState(D3DRS_ALPHABLENDENABLE, f.ab); dev->SetRenderState(D3DRS_SRCBLEND, f.src & 0xFFFF); dev->SetRenderState(D3DRS_DESTBLEND, f.dst); }
    if (f.testSet) dev->SetRenderState(D3DRS_ALPHAREF, f.ref);
}
static HRESULT STDMETHODCALLTYPE HookedDrawP(IDirect3DDevice8* dev, D3DPRIMITIVETYPE t, UINT a, UINT b)
{ FadeState fd; if (!BeginFade(dev, fd)) return D3D_OK; RhwState st; BeginRhw(dev, st); HRESULT hr = g_realDrawP(dev, t, a, b); EndRhw(dev, st); EndFade(dev, fd); return hr; }
static HRESULT STDMETHODCALLTYPE HookedDrawIP(IDirect3DDevice8* dev, D3DPRIMITIVETYPE t, UINT a, UINT b, UINT c, UINT d)
{ FadeState fd; if (!BeginFade(dev, fd)) return D3D_OK; RhwState st; BeginRhw(dev, st); HRESULT hr = g_realDrawIP(dev, t, a, b, c, d); EndRhw(dev, st); EndFade(dev, fd); return hr; }
static HRESULT STDMETHODCALLTYPE HookedDrawPUP(IDirect3DDevice8* dev, D3DPRIMITIVETYPE t, UINT n, CONST void* v, UINT s)
{ FadeState fd; if (!BeginFade(dev, fd)) return D3D_OK; RhwState st; BeginRhw(dev, st); HRESULT hr = g_realDrawPUP(dev, t, n, v, s); EndRhw(dev, st); EndFade(dev, fd); return hr; }
static HRESULT STDMETHODCALLTYPE HookedDrawIPUP(IDirect3DDevice8* dev, D3DPRIMITIVETYPE t, UINT a, UINT b, UINT c, CONST void* i, D3DFORMAT f, CONST void* v, UINT s)
{ FadeState fd; if (!BeginFade(dev, fd)) return D3D_OK; RhwState st; BeginRhw(dev, st); HRESULT hr = g_realDrawIPUP(dev, t, a, b, c, i, f, v, s); EndRhw(dev, st); EndFade(dev, fd); return hr; }

// ---------------------------------------------------------------------------
// v63k: height colours on the HUD map. The cockpit map's code first draws the ground (green below you, yellow
// about level, red above) and sets up the map's coordinates in one function; the HUD map's code calls a twin
// with the same arguments that only sets up the coordinates. Before that call we let the first function draw
// too, but into a square texture of ours: its pixel positions (the map's place on the screen) are mapped onto
// the texture with the machinery used for the cockpit screens. The texture is then drawn as a disc in the ring.
// ---------------------------------------------------------------------------
typedef void (__cdecl* MapGround_t)(const void* pos, const float* rect, float unitsPerPixel, uint32_t heading, int one);
static MapGround_t g_mapGround = nullptr, g_mapSetup = nullptr;
static IDirect3DTexture8* g_reliefTex = nullptr;
static bool g_reliefBad = false;
static const int kReliefSize = 512;
static uint32_t* g_mapClip = nullptr;            // the game's clip rectangle (4 floats) for map drawing
static uint32_t* FindMapClip(uintptr_t ground)   // the small function that stores a rectangle in four neighbouring variables
{
    for (const CallScan& c : ScanCalls(ground, 0x500))
    {
        const uint8_t* f = (const uint8_t*)VaToLive(c.target);
        uint32_t v[16]; int n = 0;
        for (int i = 0; f && i < 0x48 && n < 16 && f[i] != 0xC3; ++i)
        {
            uint32_t x; memcpy(&x, f + i, 4);
            if (x >= 0x00550000 && x < g_prefBase + g_imageSize && !(x & 3)) v[n++] = x;
        }
        for (int i = 0; i < n; ++i)
        {
            int got = 0;
            for (int k = 1; k < 4; ++k) for (int j = 0; j < n; ++j) if (v[j] == v[i] + 4u * k) { ++got; break; }
            if (got == 3) return (uint32_t*)VaToLive(v[i]);
        }
    }
    return nullptr;
}
static void ReliefRelease() { if (g_reliefTex) { g_reliefTex->Release(); g_reliefTex = nullptr; } }
static void DrawMapRelief(const void* pos, const float* rect, float upp, uint32_t heading, int one)
{
    IDirect3DDevice8* dev = g_dev;
    float w = rect[2] - rect[0], h = rect[3] - rect[1];
    if (!dev || !g_realSetRT || !g_realSetVP || !g_realGetVP || !g_realClear || !g_realDrawP || !g_realDrawIP || !g_realDrawIPUP || !g_realSetVS ||
        w < 16 || h < 16 || rect[0] < 0 || rect[1] < 0 || g_rtScale != 1) return;
    if (!g_reliefTex)
    {
        HRESULT hr = dev->CreateTexture(kReliefSize, kReliefSize, 1, D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, &g_reliefTex);
        if (FAILED(hr) || !g_reliefTex) { g_reliefTex = nullptr; g_reliefBad = true; Log("[Map] height colours: no texture (0x%08lX) - off", (unsigned long)hr); return; }
    }
    IDirect3DSurface8 *rt = nullptr, *z = nullptr, *mine = nullptr;
    D3DVIEWPORT8 vp;
    if (FAILED(dev->GetRenderTarget(&rt)) || !rt) return;
    dev->GetDepthStencilSurface(&z);
    if (FAILED(g_reliefTex->GetSurfaceLevel(0, &mine)) || !mine || FAILED(g_realGetVP(dev, &vp))) { rt->Release(); if (z) z->Release(); if (mine) mine->Release(); return; }
    DWORD aref = 0, afunc = D3DCMP_ALWAYS;                    // the ground code changes these two directly
    dev->GetRenderState(D3DRS_ALPHAREF, &aref); dev->GetRenderState(D3DRS_ALPHAFUNC, &afunc);
    if (SUCCEEDED(g_realSetRT(dev, mine, nullptr)))
    {
        D3DVIEWPORT8 full = { 0, 0, (DWORD)kReliefSize, (DWORD)kReliefSize, 0.0f, 1.0f }, vpGame = g_vpGame;
        float orig = g_rtOrig; int rs = g_rtScreen;
        g_realSetVP(dev, &full);
        g_realClear(dev, 0, nullptr, D3DCLEAR_TARGET, 0xFF000000, 1.0f, 0);
        g_vpGame.X = (DWORD)(rect[0] + 0.5f); g_vpGame.Y = (DWORD)(rect[1] + 0.5f);
        g_vpGame.Width = (DWORD)(w + 0.5f); g_vpGame.Height = (DWORD)(h + 0.5f); g_vpGame.MinZ = 0; g_vpGame.MaxZ = 1;
        g_rtScale = kReliefSize / (int)(w + 0.5f) > 1 ? kReliefSize / (int)(w + 0.5f) : 2;
        uint32_t clip[4]; if (g_mapClip) memcpy(clip, g_mapClip, 16);
        g_reliefDraw = true; g_reliefDraws = 0;
        g_mapGround(pos, rect, upp, heading, one);
        g_reliefDraw = false;
        if (g_mapClip) memcpy(g_mapClip, clip, 16);          // the icons drawn next are clipped to the whole map
        g_rtScale = 1; g_vpGame = vpGame; g_rtOrig = orig; g_rtScreen = rs;
    }
    g_realSetRT(dev, rt, z);
    g_realSetVP(dev, &vp);
    rt->Release(); if (z) z->Release(); mine->Release();
    static bool told = false;
    if (!told) { told = true; Log("[Map] height colours on the HUD map: %d draws into %dx%d for a %.0fx%.0f map", g_reliefDraws, kReliefSize, kReliefSize, w, h); }
    if (g_reliefDraws > 0)
    {
        DWORD savedFvf = g_fvf, sb = 0;
        dev->CreateStateBlock(D3DSBT_ALL, &sb);
        dev->SetPixelShader(0);
        dev->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
        dev->SetRenderState(D3DRS_ZENABLE, FALSE); dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA); dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE); dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        dev->SetRenderState(D3DRS_LIGHTING, FALSE); dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
        dev->SetRenderState(D3DRS_STENCILENABLE, FALSE); dev->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
        dev->SetRenderState(D3DRS_SHADEMODE, D3DSHADE_GOURAUD);
        dev->SetTexture(1, nullptr);
        dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE); dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
        dev->SetTexture(0, g_reliefTex);
        dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1); dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG2); dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
        dev->SetTextureStageState(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR); dev->SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
        dev->SetTextureStageState(0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
        dev->SetTextureStageState(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP); dev->SetTextureStageState(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
        dev->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0); dev->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
        struct V { float x, y, z, rhw; DWORD c; float u, v; };
        const int seg = 64; V v[seg + 2];
        DWORD c = ((DWORD)g_reliefAlpha << 24) | 0xFFFFFF;
        float cx = (rect[0] + rect[2]) * 0.5f, cy = (rect[1] + rect[3]) * 0.5f, rad = (w < h ? w : h) * 0.5f;
        v[0] = { cx - 0.5f, cy - 0.5f, 0, 1, c, 0.5f, 0.5f };
        for (int i = 0; i <= seg; ++i)
        {
            float a = 6.2831853f * i / seg, x = cosf(a) * rad, y = sinf(a) * rad;
            v[i + 1] = { cx + x - 0.5f, cy + y - 0.5f, 0, 1, c, 0.5f + x / w, 0.5f + y / h };
        }
        dev->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, seg, v, sizeof(V));
        dev->SetTexture(0, nullptr);
        if (sb) { dev->ApplyStateBlock(sb); dev->DeleteStateBlock(sb); }
        g_fvf = savedFvf;
    }
    dev->SetRenderState(D3DRS_ALPHAREF, aref); dev->SetRenderState(D3DRS_ALPHAFUNC, afunc);
}
static void __cdecl MapSetupWrap(const void* pos, const float* rect, float upp, uint32_t heading, int one)
{
    if (g_mapRelief && !g_reliefBad && !g_rtScreen && pos && rect) DrawMapRelief(pos, rect, upp, heading, one);
    g_mapSetup(pos, rect, upp, heading, one);
}
static void InstallMapRelief(uintptr_t mfd, uintptr_t mfdEnd, uintptr_t hud, uintptr_t hudEnd)
{
    // both map functions make exactly one call into the terrain code: the twins, which lie next to each other
    auto one = [](uintptr_t a, uintptr_t b) -> CallScan
    {
        CallScan hit = {}; int n = 0;
        for (const CallScan& c : ScanCalls(a, b - a)) if (c.target >= 0x004CE000 && c.target < 0x004D8000) { hit = c; n += c.n; }
        if (n != 1) hit.target = 0;
        return hit;
    };
    CallScan g = one(mfd, mfdEnd), s = one(hud, hudEnd);
    if (g.target && s.target && g.target > s.target && g.target - s.target < 0x400 && RedirectCall(s.site[0], s.target, (void*)&MapSetupWrap))
    { g_mapGround = (MapGround_t)VaToLive(g.target); g_mapSetup = (MapGround_t)VaToLive(s.target); g_mapClip = FindMapClip(g.target); }
    else { LogCode("cockpit map", mfd, 0x100); LogCode("hud map", hudEnd - 0x480, 0x180); }
    Log("[Map] height colours on the HUD map: %s (0x%08X, 0x%08X), %s", g_mapSetup ? g_mapClip ? "available" : "available, clip rectangle not found" : "map code not recognised", (unsigned)g.target, (unsigned)s.target, g_mapRelief ? "on" : "off");
}
static void HookMfdDevice(IDirect3DDevice8* dev)
{
    if (g_mfdCap <= 1 && !g_shadowHook && !g_mapSetup && !g_fadeOk) return;
    PatchVtable(dev, 31, (void*)&HookedSetRT,   (void**)&g_realSetRT);
    PatchVtable(dev, 36, (void*)&HookedClear,   (void**)&g_realClear);
    PatchVtable(dev, 40, (void*)&HookedSetVP,   (void**)&g_realSetVP);
    PatchVtable(dev, 41, (void*)&HookedGetVP,   (void**)&g_realGetVP);
    PatchVtable(dev, 70, (void*)&HookedDrawP,   (void**)&g_realDrawP);
    PatchVtable(dev, 71, (void*)&HookedDrawIP,  (void**)&g_realDrawIP);
    PatchVtable(dev, 72, (void*)&HookedDrawPUP, (void**)&g_realDrawPUP);
    PatchVtable(dev, 73, (void*)&HookedDrawIPUP,(void**)&g_realDrawIPUP);
    PatchVtable(dev, 76, (void*)&HookedSetVS,   (void**)&g_realSetVS);
}

// Game bug (also in the original): the target camera picks the targeted object's model with
//   and ecx, 8 / or cl, 2 / test cl, cl     (0x004B1207 and 0x004B16A0)
// The "or cl, 2" makes the test always true, so any object with a destroyed model is shown destroyed.
// The main renderer (0x004C5177) tests flag 8 alone; we remove the "or cl, 2".
// v63g: this is the Mod page's "FLIR LOD fix" switch; on/off at once ([Main] FixTargetCameraModel).
static int ApplyTargetCameraFix(bool on)
{
    int n = 0;
    static const uintptr_t sites[] = { 0x004B1207, 0x004B16A0 };
    static const uint8_t orig[3] = { 0x80, 0xC9, 0x02 }, nop[3] = { 0x90, 0x90, 0x90 };
    for (uintptr_t a : sites)
    {
        uintptr_t l = VaToLive(a);
        if (!l) continue;
        const uint8_t* p = (const uint8_t*)l;
        if (p[0] != 0x83 || p[1] != 0xE1 || p[2] != 0x08 || p[6] != 0x84 || p[7] != 0xC9) continue;   // and ecx,8 ... test cl,cl
        if (WriteMem(l + 3, on ? nop : orig, 3)) ++n;
    }
    return n;
}
static void FixTargetCameraModel()
{
    g_flirLod = IniInt(L"Main", L"FixTargetCameraModel", 1) != 0;
    int n = ApplyTargetCameraFix(g_flirLod);
    Log("[TargetCamera] %s (%d of 2 sites)", g_flirLod ? "intact models shown for intact targets (game bug fixed)" : "game's own: targets shown with their destroyed model", n);
}

static uint32_t g_mfdSmall = 64;          // v61: the small screen's size, read by the cave (switchable)
static void ApplyMfdRes(bool on)
{
    if (g_mfdCap <= 1) { g_mfdMult = 1; return; }
    uint32_t big = on ? 128u * g_mfdCap : 128u;
    g_mfdSmall = on ? 64u * g_mfdCap : 64u;
    WriteMem(VaToLive(0x004AAE63), &big, 4); WriteMem(VaToLive(0x004AAE68), &big, 4);
    WriteMem(VaToLive(0x004AAE74), &big, 4); WriteMem(VaToLive(0x004AAE79), &big, 4);
    g_mfdMult = on ? g_mfdCap : 1;
}
static void __cdecl MfdCreateWrap()
{
    ApplyMfdRes(g_mfdWant);                     // v63: decided exactly when the screens are made
    ((void (__cdecl*)())VaToLive(0x004AAE60))();
}
static void InstallMfdResolution()
{
    int m = IniInt(L"Graphics", L"MfdResolution", 3);
    if (m == 2 || m == 4) m = 3;                 // 256/512 are used by the terrain render targets
    if (m >= 8) m = 6;
    if (m <= 1) m = 3;                           // v61: the size comes from here, on/off from HiResMfd
    g_mfdWant = IniInt(L"Graphics", L"HiResMfd", 1) != 0;
    g_mfdMult = 1;
    bool ok = BytesEqual(VaToLive(0x004AAE60), ParseBytes(L"6A 00 68 80 00 00 00 68 80 00 00 00")) &&
              BytesEqual(VaToLive(0x004AAE71), ParseBytes(L"6A 01 68 80 00 00 00 68 80 00 00 00")) &&
              BytesEqual(VaToLive(0x004AAE87), ParseBytes(L"6A 00 6A 40 6A 40 A3 A0 E9 88 00"));
    if (!ok) { g_mfdMult = 1; Log("[MFD] texture setup code doesn't match - left alone"); return; }
    uint32_t sv = (uint32_t)(uintptr_t)&g_mfdSmall;
    std::vector<uint8_t> b = { 0xFF, 0x35 }; Emit32(b, sv); b.push_back(0xFF); b.push_back(0x35); Emit32(b, sv);   // push [g_mfdSmall] x2
    b.insert(b.end(), { 0xA3, 0, 0, 0, 0 }); uint32_t v = Live32(0x0088E9A0); memcpy(&b[b.size() - 4], &v, 4);  // mov [0x88E9A0], eax
    if (!InstallBodyCave("MFD: small screen", 0x004AAE89, "6A 40 6A 40 A3 A0 E9 88 00", b)) { Log("[MFD] small screen cave failed - left alone"); return; }
    g_mfdCap = m;
    ApplyMfdRes(g_mfdWant);
    if (!RedirectCall(0x0048A8C5, 0x004AAE60, (void*)&MfdCreateWrap)) Log("[MFD] mission setup call not found - switch applies at the next start");
    Log("[MFD] cockpit screens: %dx available (%ux%u and %ux%u), %s", m, 128u * m, 128u * m, 64u * m, 64u * m, g_mfdWant ? "on" : "off");
}

// ---------------------------------------------------------------------------
// v61: the switches of the MOD page (pause menu) and Options > Mod (main menu). Each takes effect where the
// game next builds the thing: pictures and fonts when they load, cockpit screens and reflections when a
// mission's render targets are made (so High-res MFDs is only changed outside a mission), 4:3 menus at
// the next start. g_modLoaded holds what the current mission was loaded with, for the "next mission" mark.
// ---------------------------------------------------------------------------
static int g_modLoaded[OV_COUNT];
static bool g_modLoadedSet = false;
static void ModSnapshot()      // every frame outside a mission: what the next mission will load with
{
    for (int i = 0; i < kModCount; ++i) g_modLoaded[kModOrder[i]] = ModGet(kModOrder[i]);
    g_modLoadedSet = true;
    // v62: the Video page's Terrain Detail / Shadows buttons list our extra levels too; whatever the game does
    // with a button's position, its own settings must stay within Low..High / Off..High
    if (int32_t* t = GV(0x00FE5074)) if (*t > 2) { if (g_realTerrainDetail) g_terrainExtra = *t >= 4 ? 2 : 1; *t = 2; }
    if (int32_t* h = GV(0x00FE5084)) if (*h > 2) { if (g_shadowHook) g_shadowExtra = true; *h = 2; }
}
// ---------------------------------------------------------------------------
// v63: grass distance, cockpit FOV and its keys, mouse sensitivity, map icon size
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// v64: AI Stinger tracking. ammo.def (in c4odata.pff) gives AI_STINGER turnrate_maxpit / turnrate_maxyaw 120
// degrees a second. The game keeps the ammunition as records of 0x8C bytes: +0x38 pitch and +0x3C yaw rate
// (degrees * 192426.84 = parts of a turn per 1/62 s), name at +0x74. The records come from a pointer in the
// game's data; it is recognised by the record's name and its two values, whatever its address, and looked at
// every frame because the table may be loaded again. The player's STINGER is a record of its own.
// ---------------------------------------------------------------------------
static const int kStingerDeg[4] = { 120, 60, 25, 10 };
static uint32_t StingerRate(int deg) { return (uint32_t)(deg * 192426.84375); }
static bool StingerKnown(uint32_t v) { for (int d : kStingerDeg) if (v + 2 >= StingerRate(d) && v <= StingerRate(d) + 2) return true; return false; }
static uint8_t* StingerRecord(uint8_t* table)
{
    for (int i = 0; i < 128; ++i)
    {
        uint8_t* r = table + i * 0x8C;
        if (!Readable(r, 0x8C)) return nullptr;
        const char* n = (const char*)r + 0x74;
        if (i == 0 && !isalnum((unsigned char)n[0])) return nullptr;
        if (_strnicmp(n, "AI_STINGER", 11) == 0) return StingerKnown(*(uint32_t*)(r + 0x38)) && StingerKnown(*(uint32_t*)(r + 0x3C)) ? r : nullptr;
    }
    return nullptr;
}
static void StingerTick()
{
    static uint8_t** slot = nullptr; static uint8_t* table = nullptr; static uint8_t* rec = nullptr; static DWORD next = 0; static bool toldMissing = false;
    if (slot && *slot != table) { table = *slot; rec = nullptr; next = 0; }        // loaded again or gone
    if (!rec || _strnicmp((const char*)rec + 0x74, "AI_STINGER", 11) != 0)
    {
        rec = nullptr;
        const DWORD now = GetTickCount();
        if ((int)(now - next) < 0) return;
        next = now + 1000;
        for (uintptr_t va = 0x0058E800; va < 0x00590400 && !rec; va += 4)
        {
            uint8_t** q = (uint8_t**)VaToLive(va);
            if (!q || (uintptr_t)*q < 0x10000 || ((uintptr_t)*q & 3)) continue;
            if (uint8_t* r = StingerRecord(*q)) { slot = q; table = *q; rec = r; toldMissing = false; Log("[Stinger] the AI's Stinger found (pointer at 0x%08X): %.0f degrees a second", (unsigned)va, *(uint32_t*)(r + 0x38) / 192426.84375); }
        }
        if (!rec) { if (InMission() && !toldMissing) { toldMissing = true; Log("[Stinger] the AI's Stinger wasn't found - left as it is"); } return; }
    }
    const uint32_t want = StingerRate(kStingerDeg[g_stingerIdx]);
    uint32_t& p = *(uint32_t*)(rec + 0x38); uint32_t& y = *(uint32_t*)(rec + 0x3C);
    if (p == want && y == want) return;
    if (!StingerKnown(p) || !StingerKnown(y)) { rec = nullptr; return; }
    const bool same = p + 2 >= want && p <= want + 2 && y + 2 >= want && y <= want + 2;
    p = y = want;
    if (!same) Log("[Stinger] the AI's Stinger now turns %d degrees a second", kStingerDeg[g_stingerIdx]);
}
static int ExtraGet(int item)
{
    switch (item)
    {
    case OV_GRASS: return g_grassIdx;
    case OV_FOV: return g_fovIdx;
    case OV_FOV3: return g_fov3Idx;
    case OV_CAMH: return g_camHeight - kCamHMin;
    case OV_RELIEF: return g_mapRelief ? 1 : 0;
    case OV_AIMLOW: return g_aimLow ? 1 : 0;
    case OV_CENTER: return g_hudCenter ? 1 : 0;
    case OV_STINGER: return g_stingerIdx;
    case OV_HUDOP: return g_hudOpacity;
    case OV_RETOP: return g_retOpacity;
    case OV_MOUSESENS: return g_sensIdx;
    case OV_MAPICON: return g_iconIdx;
    }
    return 0;
}
static void ExtraSet(int item, int idx)
{
    switch (item)
    {
    case OV_GRASS: g_grassIdx = idx < 0 ? 0 : idx > 3 ? 3 : idx; ApplyGrass(); IniWInt(L"Graphics", L"GrassDistance", g_grassIdx); break;
    case OV_FOV: g_fovIdx = idx < 0 ? 0 : idx >= kFovCount ? kFovCount - 1 : idx; g_cockpitFovMul = kFovVals[g_fovIdx]; ApplyAimLimit();
                 IniWInt(L"View", L"CockpitFov", g_fovIdx);
                 if (g_escPaused && g_livePreview) g_refreshFrames = 1; break;      // v63h: show it behind the pause menu
    case OV_FOV3: g_fov3Idx = idx < 0 ? 0 : idx >= kFovCount ? kFovCount - 1 : idx; g_thirdFovMul = kFovVals[g_fov3Idx];
                 IniWInt(L"View", L"ThirdPersonFov", g_fov3Idx);
                 if (g_escPaused && g_livePreview) g_refreshFrames = 1; break;
    case OV_CAMH: g_camHeight = (idx < 0 ? 0 : idx >= kCamHCount ? kCamHCount - 1 : idx) + kCamHMin;
                 { wchar_t t[16]; swprintf(t, 16, g_camHeight & 1 ? L"%.1f" : L"%.0f", g_camHeight * 0.5); IniW(L"View", L"ThirdPersonHeight", t); }
                 if (g_escPaused && g_livePreview) g_refreshFrames = 1; break;
    case OV_CENTER: g_hudCenter = idx != 0; IniWInt(L"HUD", L"CenterText", g_hudCenter ? 1 : 0);
                 if (g_escPaused && g_livePreview) g_refreshFrames = 1; break;
    case OV_STINGER: g_stingerIdx = idx < 0 ? 0 : idx > 3 ? 3 : idx; IniWInt(L"Game", L"AIStingerTracking", g_stingerIdx); StingerTick(); break;
    case OV_HUDOP: case OV_RETOP:
                 { int& o = item == OV_HUDOP ? g_hudOpacity : g_retOpacity; o = idx < 0 ? 0 : idx > 10 ? 10 : idx;
                   IniWInt(L"HUD", item == OV_HUDOP ? L"HudOpacity" : L"ReticleOpacity", o * 10); }
                 if (g_escPaused && g_livePreview) g_refreshFrames = 1; break;
    case OV_AIMLOW: g_aimLow = idx != 0; IniWInt(L"View", L"CockpitCursorLimit", g_aimLow ? 1 : 0); ApplyAimLimit(); break;
    case OV_RELIEF: g_mapRelief = idx != 0; IniWInt(L"HUD", L"MapHeightColours", g_mapRelief ? 1 : 0); break;
    case OV_MOUSESENS: g_sensIdx = idx < 0 ? 0 : idx >= kSensCount ? kSensCount - 1 : idx; g_mouseSens = kSensVals[g_sensIdx];
                 IniWInt(L"Input", L"MouseSensitivity", g_sensIdx); break;
    case OV_MAPICON: g_iconIdx = idx < 0 ? 0 : idx > 3 ? 3 : idx; g_mapIconHud = kIconVals[g_iconIdx];
                 IniWInt(L"HUD", L"MapIconSize", g_iconIdx); break;
    }
}
// Mouse flight: 0x004DFDF0 turns the cursor's offset from the centre into this frame's movement
// (0x00FEDB2C / 0x00FEDB30) and puts the cursor back. Scaled here, keeping the fractions.
static void __cdecl ModMouseScale(int dx, int dy)
{
    static float rx = 0, ry = 0;
    float fx = dx * g_mouseSens + rx, fy = dy * g_mouseSens + ry;
    int ix = (int)fx, iy = (int)fy;
    rx = fx - ix; ry = fy - iy;
    *(int32_t*)VaToLive(0x00FEDB2C) = ix; *(int32_t*)VaToLive(0x00FEDB30) = iy;
}
// Grass: the visible patches (0x007CB848, at most 128) go to 0x004CAEE0, which keeps the geometry of up to
// [0x0075F3A0+0x1C] patches in a cache (<= 128) and collects the patches not cached yet in a 67-entry array
// on its stack - more new patches in one frame than that and it overwrites its own return address (the 4x
// crash). We pass the nearest ones first (distances from the draw list 0x007CBA68, 0x1C each, same order),
// no more than the cache holds and no more than 48 new ones a frame; the rest load over the next frames.
static int __cdecl GrassUpload(int which, uint32_t* list, int count)
{
    typedef int (__cdecl* Up_t)(int, uint32_t*, int);
    Up_t real = (Up_t)VaToLive(0x004CAEE0);
    const uint8_t* cache = (const uint8_t*)VaToLive(0x0075F3A0);
    const uint8_t* det = (const uint8_t*)VaToLive(0x007CBA68);
    const int32_t* detN = (const int32_t*)VaToLive(0x007CCAA8);
    if (!list || count <= 0 || !cache || !det || !detN) return real(which, list, count);
    int slots = *(const int32_t*)(cache + 0x1C);
    if (slots <= 0 || slots > 128) return real(which, list, count);
    if (count > 128) count = 128;
    static uint32_t out[128];
    static std::pair<float, uint32_t> v[128];
    int nd = *detN;
    for (int i = 0; i < count; ++i)
    {
        float d = 1.0e9f;
        if (i < nd && *(const uint32_t*)(det + i * 0x1C) == list[i]) d = *(const float*)(det + i * 0x1C + 0x14);
        v[i] = { d, list[i] };
    }
    std::stable_sort(v, v + count, [](const std::pair<float, uint32_t>& a, const std::pair<float, uint32_t>& b) { return a.first < b.first; });
    int n = 0, fresh = 0;
    for (int i = 0; i < count && n < slots; ++i)
    {
        bool cached = false;
        for (int k = 0; k < slots && !cached; ++k) cached = *(const uint32_t*)(cache + 0x20 + k * 0x10C) == v[i].second;
        if (!cached) { if (fresh >= 48) continue; ++fresh; }
        out[n++] = v[i].second;
    }
    static int most = 0;
    if (count > most) { most = count; Log("[Grass] %d patches in view (the game's limit 128, cache %d)", count, slots); }
    return real(which, out, n);
}
// v63h: read the saved settings back. These reads went missing in v63d (together with the grass distance
// option), so the settings were saved but came back at their defaults at every start.
static void LoadExtras()
{
    auto idx = [](const wchar_t* sec, const wchar_t* key, int def, int count)
    { int v = IniInt(sec, key, def); return v < 0 || v >= count ? def : v; };
    g_fovIdx  = idx(L"View", L"CockpitFov", 3, kFovCount);         g_cockpitFovMul = kFovVals[g_fovIdx]; ApplyAimLimit();
    g_fov3Idx = idx(L"View", L"ThirdPersonFov", 3, kFovCount);     g_thirdFovMul = kFovVals[g_fov3Idx];
    g_hudCenter = IniInt(L"HUD", L"CenterText", 1) != 0;
    g_stingerIdx = idx(L"Game", L"AIStingerTracking", 0, 4);
    g_aimLow = IniInt(L"View", L"CockpitCursorLimit", 0) != 0;
    for (int k = 0; k < 2; ++k)
    { int v = IniInt(L"HUD", k ? L"ReticleOpacity" : L"HudOpacity", 100); (k ? g_retOpacity : g_hudOpacity) = v < 0 ? 0 : v > 100 ? 10 : (v + 5) / 10; }
    g_mapRelief = IniInt(L"HUD", L"MapHeightColours", 1) != 0;
    { int o = IniInt(L"HUD", L"MapHeightOpacity", 80); if (o < 10 || o > 100) o = 80; g_reliefAlpha = o * 255 / 100; }
    { double m = _wtof(IniStr(L"View", L"ThirdPersonHeight", L"0").c_str());
      g_camHeight = (int)floor(m * 2 + 0.5);
      if (g_camHeight < kCamHMin) g_camHeight = kCamHMin; if (g_camHeight >= kCamHMin + kCamHCount) g_camHeight = kCamHMin + kCamHCount - 1; }
    g_sensIdx = idx(L"Input", L"MouseSensitivity", 3, kSensCount); g_mouseSens = kSensVals[g_sensIdx];
    g_iconIdx = idx(L"HUD", L"MapIconSize", 2, 4);                 g_mapIconHud = kIconVals[g_iconIdx];
    g_mapIconUnify = IniInt(L"HUD", L"MapIconUnify", 1) != 0;
    g_modKey[0] = idx(L"Keys", L"FovWider", VK_ADD, 0xFF);         g_modKey[1] = idx(L"Keys", L"FovNarrower", VK_SUBTRACT, 0xFF);
    g_modBtn[0] = idx(L"Keys", L"FovWiderStick", 0, 0x85);         g_modBtn[1] = idx(L"Keys", L"FovNarrowerStick", 0, 0x85);
    g_modKey[2] = idx(L"Keys", L"PauseMenu", 0, 0xFF);             { int v = IniInt(L"Keys", L"PauseMenuStick", -1); g_modBtn[2] = v < 0 || v > 0x84 ? -1 : v; }
}
// v63j: Third person height. The game works out the outside camera from scratch every frame (0x00BC9620 = view:
// 1 = behind the helicopter; position 0x00BC9628..30, angles ..34..3C, target object 0x00BC9624) and then copies
// it into the view. The call before that copy goes through CameraWrap, which moves the camera up or down and
// leaves its direction alone, so the helicopter sits lower or higher on the screen. It never goes under the
// ground (the game's own ground height function, which the camera code calls twice) or the water (0x0083ECBC).
static void InstallMapRelief(uintptr_t mfd, uintptr_t mfdEnd, uintptr_t hud, uintptr_t hudEnd);
static void InstallLiveResolution();
static void InstallHudCenter();
// v63m: how far down the cursor (the aim) goes. The helicopter's update limits the aim to 35 degrees up and
// down, but with the cockpit shown to only 21 degrees down, which is above the bottom of the screen (25.5 at
// 100% FOV, 35.6 at 150%). The view is fixed to the nose there, so the bottom of the screen is half the
// vertical view angle. The limit is a number in the code, used twice (compare, then set).
static const uint32_t kAimGame = 0xF1111120, kAimOutside = 0xE71C71E0;       // -21 and -35 degrees, 2^32 = 360
static uint32_t* g_aimImm[2] = {};
static uint32_t AimLimitFor(float fovMul)
{
    const double rad = 3.14159265358979323846 / 180.0;
    double low = atan(tan(32.5 * rad) * 0.75 * fovMul) / rad;               // 65 degrees across at 4:3
    if (low < 21.0) low = 21.0;                                              // never less than the game's
    return (uint32_t)(int32_t)-(int64_t)(low / 360.0 * 4294967296.0);
}
static void ApplyAimLimit()
{
    if (!g_aimImm[0]) return;
    uint32_t v = g_aimLow ? AimLimitFor(g_cockpitFovMul) : kAimGame;
    for (uint32_t* p : g_aimImm) if (*p != v) WriteMem((uintptr_t)p, &v, 4);
}
// ---------------------------------------------------------------------------
// v63n: centred HUD text. The game pads its HUD numbers with blanks ("%5d") and sets them against the right
// edge of a box made for all the digits, or centres them blanks and all; letters are centred by their cells,
// not by what is visible of them. The HUD's code calls three text functions (left, right, centred), one that
// draws a box and one that draws a circle. Calls from the HUD go through here: a number or letter is drawn in
// the middle of the box or circle it belongs to, whichever of the two comes first.
// ---------------------------------------------------------------------------
typedef int (__cdecl* HudText_t)(float*, int, int, const char*, uint32_t, int);      // font slot: object, scale x, scale y
typedef int (__cdecl* HudBox_t)(void*, int, int, int, int, int, uint32_t);
typedef int (__cdecl* HudCircle_t)(void*, const int32_t*);                           // x, y, depth, radius, colours
static HudText_t   g_txtL = nullptr, g_txtR = nullptr, g_txtC = nullptr;
static HudBox_t    g_hudBox = nullptr;
static HudCircle_t g_hudCircle = nullptr;
static std::unordered_map<uintptr_t, bool> g_txtHold;                                // return addresses with a shape right after them
static struct { bool on; int kind; float* slot; int x, y; char s[40]; uint32_t col; int fl; } g_txtPend = {};
static struct { bool fresh, number; int x0, y0, x1, y1; } g_boxLast = {};
static std::string TrimText(const char* s)
{
    std::string t = s; size_t a = t.find_first_not_of(' '); if (a == std::string::npos) return "";
    return t.substr(a, t.find_last_not_of(' ') - a + 1);
}
static bool IsNumber(const std::string& t)
{
    size_t i = !t.empty() && t[0] == '-' ? 1 : 0;
    return i < t.size() && t.find_first_not_of("0123456789", i) == std::string::npos;
}
// the visible part of a text, from the point where it is drawn: steps like the game's text drawing
static bool TextInk(const float* slot, const std::string& t, bool digitsAlike, float& l, float& r, float& top, float& bot)
{
    const uint8_t* f = *(const uint8_t* const*)slot;
    auto q = f ? g_fontInk.find((uint32_t)(uintptr_t)f) : g_fontInk.end();
    if (q == g_fontInk.end()) return false;
    const FontGlyph* g = (const FontGlyph*)(f + 0x12C);
    float sx = slot[1] * *(const float*)(f + 0x12AC), sy = slot[2] * *(const float*)(f + 0x12AC), gap = (float)(*(const int32_t*)(f + 0x124) - 1);
    double pen = 0; bool any = false; l = r = 0;
    for (unsigned char c : t)
    {
        if (c < 0x20) return false;
        int i = c - 0x20;
        const GlyphInk& k = q->second[digitsAlike && c >= '0' && c <= '9' ? '0' - 0x20 : i];
        if (k.r > k.l) { if (!any) l = (float)pen + k.l * sx; r = (float)pen + k.r * sx; any = true; }
        pen = floor(pen + (g[i].u1 - g[i].u0) * 256.0 * sx + gap * sx + 0.5);
    }
    const GlyphInk& H = q->second['H' - 0x20];
    top = H.t * sy; bot = H.b * sy;
    return any && H.b > H.t && sx > 0 && sy > 0;
}
static bool DrawCentred(float* slot, float cx, float cy, bool useY, int y, const std::string& t, uint32_t col, int fl)
{
    float l, r, a, b;
    if (!TextInk(slot, t, IsNumber(t) && t.size() > 1, l, r, a, b)) return false;     // digits alike: a changing number doesn't jitter
    int px = (int)floorf(cx - (l + r) * 0.5f + 0.5f), py = useY ? (int)floorf(cy - (a + b) * 0.5f + 0.5f) : y;
    g_txtL(slot, px, py, t.c_str(), col, fl);
    return true;
}
static void FlushText()
{
    if (!g_txtPend.on) return;
    g_txtPend.on = false;
    (g_txtPend.kind == 1 ? g_txtR : g_txtC)(g_txtPend.slot, g_txtPend.x, g_txtPend.y, g_txtPend.s, g_txtPend.col, g_txtPend.fl);
}
// the cockpit's (and HUD's) ammunition list is placed for seven lines, the last only there when out of EFAMS
static int AmmoShift(const float* slot, int y)
{
    if ((uintptr_t)slot != VaToLive(0x0088EDA4)) return 0;
    const int32_t* ys = GV(0x0088EAD0);                                             // the six lines' y, 0xC apart
    bool one = false; for (int i = 0; i < 6; ++i) { one |= ys[i * 3] == y; if (i && ys[i * 3] <= ys[i * 3 - 3]) return 0; }
    if (!one) return 0;
    if (*(const uint8_t*)VaToLive(0x0088E884) & 4) { int n = 0; for (int i = 0; i < 8; ++i) n += GV(0x0088E918)[i]; if (!n) return 0; }
    float l, r, a, b;
    if (!TextInk(slot, "H", false, l, r, a, b)) return 0;
    int d = (int)floorf(64.0f - (ys[0] + a + ys[15] + b) * 0.5f + 0.5f);
    return d > 0 && d < 24 ? d : 0;
}
static int HudText(int kind, float* slot, int x, int y, const char* s, uint32_t col, int fl, uintptr_t ret)
{
    HudText_t real = kind == 0 ? g_txtL : kind == 1 ? g_txtR : g_txtC;
    if (!g_hudCenter || !slot || !s) { FlushText(); return real(slot, x, y, s, col, fl); }
    FlushText();
    bool fresh = g_boxLast.fresh; g_boxLast.fresh = false;
    if (int d = AmmoShift(slot, y)) return real(slot, x, y + d, s, col, fl);
    std::string t = TrimText(s);
    if (t.empty() || strchr(s, '\n') || strchr(s, '\t')) return real(slot, x, y, s, col, fl);
    float cx = (g_boxLast.x0 + g_boxLast.x1) * 0.5f, cy = (g_boxLast.y0 + g_boxLast.y1) * 0.5f;
    int bh = g_boxLast.y1 - g_boxLast.y0;
    if (kind == 1)
    {
        if (!IsNumber(t)) return real(slot, x, y, s, col, fl);
        if (fresh && x > g_boxLast.x0 && x <= g_boxLast.x1 + bh / 2 && y >= g_boxLast.y0 - bh / 3 && y < g_boxLast.y1 && DrawCentred(slot, cx, cy, true, y, t, col, fl))
        { g_boxLast.fresh = g_boxLast.number = true; return 0; }                       // box first, then its number
    }
    if (kind != 0 && strlen(s) < sizeof g_txtPend.s && g_txtHold.count(ret))
    {   // its box or circle comes next
        g_txtPend.on = true; g_txtPend.kind = kind; g_txtPend.slot = slot; g_txtPend.x = x; g_txtPend.y = y;
        strcpy(g_txtPend.s, s); g_txtPend.col = col; g_txtPend.fl = fl;
        return 0;
    }
    // a word right under a box: KTS, ASL, AGL, TRQ, Damage
    if (fresh && kind != 1 && !IsNumber(t) && (kind == 0 || t.size() > 3) && (kind == 2 || g_boxLast.number) &&
        y >= g_boxLast.y1 - bh / 4 && y <= g_boxLast.y1 + bh / 2 && x >= g_boxLast.x0 - bh / 2 && x <= g_boxLast.x1 && DrawCentred(slot, cx, 0, false, y, t, col, fl)) return 0;
    if (kind == 2 && DrawCentred(slot, (float)x, 0, false, y, t, col, fl)) return 0;
    return real(slot, x, y, s, col, fl);
}
static int __cdecl HudTextL(float* a, int x, int y, const char* s, uint32_t c, int f) { return HudText(0, a, x, y, s, c, f, (uintptr_t)__builtin_return_address(0)); }
static int __cdecl HudTextR(float* a, int x, int y, const char* s, uint32_t c, int f) { return HudText(1, a, x, y, s, c, f, (uintptr_t)__builtin_return_address(0)); }
static int __cdecl HudTextC(float* a, int x, int y, const char* s, uint32_t c, int f) { return HudText(2, a, x, y, s, c, f, (uintptr_t)__builtin_return_address(0)); }
static int __cdecl HudBoxWrap(void* ctx, int x0, int y0, int x1, int y1, int z, uint32_t col)
{
    int r = g_hudBox(ctx, x0, y0, x1, y1, z, col);
    if (!g_hudCenter) { FlushText(); return r; }
    if (x1 < x0) std::swap(x0, x1);
    if (y1 < y0) std::swap(y0, y1);
    int bh = y1 - y0; bool num = false;
    if (g_txtPend.on)
    {
        if (g_txtPend.x > x0 && g_txtPend.x <= x1 + bh / 2 && g_txtPend.y >= y0 - bh / 3 && g_txtPend.y < y1 &&
            DrawCentred(g_txtPend.slot, (x0 + x1) * 0.5f, (y0 + y1) * 0.5f, true, 0, TrimText(g_txtPend.s), g_txtPend.col, g_txtPend.fl)) { g_txtPend.on = false; num = true; }
        else FlushText();
    }
    g_boxLast.fresh = true; g_boxLast.number = num; g_boxLast.x0 = x0; g_boxLast.y0 = y0; g_boxLast.x1 = x1; g_boxLast.y1 = y1;
    return r;
}
static int __cdecl HudCircleWrap(void* ctx, const int32_t* c)
{
    int r = g_hudCircle(ctx, c);
    if (g_txtPend.on)
    {
        int rad = c[3];
        if (rad > 0 && abs(g_txtPend.x - c[0]) <= rad && g_txtPend.y >= c[1] - rad * 2 && g_txtPend.y <= c[1] + rad / 2 &&
            DrawCentred(g_txtPend.slot, (float)c[0], (float)c[1], true, 0, TrimText(g_txtPend.s), g_txtPend.col, g_txtPend.fl)) g_txtPend.on = false;
        else FlushText();
    }
    g_boxLast.fresh = false;
    return r;
}
static void InstallHudCenter()
{
    // the five functions are recognised by what they do, among everything the HUD's code calls
    const uintptr_t h0 = 0x004A9000, h1 = 0x004B5000;
    std::map<uintptr_t, std::vector<uintptr_t>> calls;
    const uint8_t* b = (const uint8_t*)VaToLive(h0);
    for (uintptr_t i = 0; b && i + 5 <= h1 - h0; ++i)
        if (b[i] == 0xE8) { uintptr_t t = h0 + i + 5 + *(const int32_t*)(b + i + 1); if (t >= 0x004A1000 && t < 0x004CC000) calls[t].push_back(h0 + i); }
    uintptr_t fn[5] = {}, draw[3] = {}; int n[5] = {};                                  // left, right, centred, box, circle
    for (auto& c : calls)
    {
        bool txt = c.first < 0x004A4000, shape = c.first >= 0x004C8000;
        if (!txt && !shape) continue;
        const uint8_t* f = (const uint8_t*)VaToLive(c.first);
        size_t len = 0;
        while (f && len < 0x260 && !(f[len] == 0xC3 && (f[len + 1] == 0x90 || f[len + 1] == 0xCC || ((c.first + len + 1) & 15) == 0))) ++len;
        if (!f || len >= 0x260) continue;
        std::map<uintptr_t, int> to; int total = 0;
        for (size_t i = 0; i + 5 <= len; ++i)
            if (f[i] == 0xE8) { uintptr_t t = c.first + i + 5 + *(const int32_t*)(f + i + 1); if (t >= 0x00401000 && t < 0x0052B060) { ++to[t]; ++total; } }
        auto push = [&](int v) { for (size_t i = 0; i + 1 < len; ++i) if (f[i] == 0x6A && f[i + 1] == v) return true; return false; };
        int k = -1;
        if (txt && total == 1)
        {   // push 0/1/2 (left, centred, right) or the same + 4 with an outline
            bool p4 = push(4), p5 = push(5), p6 = push(6);
            if (p4 + p5 + p6 == 1) k = p4 && push(0) ? 0 : p6 && push(2) ? 1 : p5 && push(1) ? 2 : -1;
            if (k >= 0) draw[k] = to.begin()->first;
        }
        else if (shape && total == 4 && to.size() == 1) k = 3;                           // four lines
        else if (shape && total == 4 && to.size() == 3 && len > 0x100) k = 4;            // two kinds of lines, a square root, sine and cosine
        if (k >= 0) { fn[k] = c.first; ++n[k]; }
    }
    bool ok = draw[0] && draw[0] == draw[1] && draw[0] == draw[2];
    for (int k = 0; k < 5; ++k) ok &= n[k] == 1;
    int sites = 0;
    if (ok)
    {
        g_txtL = (HudText_t)VaToLive(fn[0]); g_txtR = (HudText_t)VaToLive(fn[1]); g_txtC = (HudText_t)VaToLive(fn[2]);
        g_hudBox = (HudBox_t)VaToLive(fn[3]); g_hudCircle = (HudCircle_t)VaToLive(fn[4]);
        void* const mine[5] = { (void*)&HudTextL, (void*)&HudTextR, (void*)&HudTextC, (void*)&HudBoxWrap, (void*)&HudCircleWrap };
        std::map<uintptr_t, int> all;
        for (int k = 0; k < 5; ++k) for (uintptr_t a : calls[fn[k]]) all[a] = k;
        for (auto q = all.begin(); q != all.end(); ++q)
        {
            auto nx = std::next(q);
            if ((q->second == 1 || q->second == 2) && nx != all.end() && nx->second >= 3 && nx->first - q->first < 0xC0) g_txtHold[VaToLive(q->first + 5)] = true;
            if (RedirectCall(q->first, fn[q->second], mine[q->second])) ++sites;
        }
    }
    Log("[HUD] centred text: %s (%d calls, %d with a shape), %s", ok ? "ok" : "code not recognised", sites, (int)g_txtHold.size(), g_hudCenter ? "on" : "off");
    if (!ok) Log("[HUD] centred text: found %d %d %d %d %d, drawing 0x%08X 0x%08X 0x%08X", n[0], n[1], n[2], n[3], n[4], (unsigned)draw[0], (unsigned)draw[1], (unsigned)draw[2]);
}
// v72: which part of the HUD is being drawn. After the map (0x004AB4F1) the HUD's main function calls, in this order: the
// turning map, a message line, the elements (one function that calls one function per element), the mission's name, the
// chat lines. The function for the elements is the one that calls more than a dozen others of the HUD; the one for
// the reticle is the one among those that draws the most centred pictures (0x004AB570): lock marks, the weapon's
// reticle and, last, the fixed sight (comacent.tga), which belongs to the HUD.
typedef int (__cdecl* HudAny_t)(int, int, int, int, int, int, int, int, int, int, int, int);
static HudAny_t g_fadeFn[5] = {}, g_fadeRet = nullptr, g_fadeQuad = nullptr;
template <int N> static int __cdecl FadeHud(int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k, int l)
{ FadeScope fs(g_hudOpacity); int r = g_fadeFn[N](a, b, c, d, e, f, g, h, i, j, k, l); FlushText(); return r; }
static int __cdecl FadeReticle(int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k, int l)
{ FadeScope fs(g_retOpacity); return g_fadeRet(a, b, c, d, e, f, g, h, i, j, k, l); }
static int __cdecl FadeSight(int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k, int l)
{ FadeScope fs(g_hudOpacity); return g_fadeQuad(a, b, c, d, e, f, g, h, i, j, k, l); }
static size_t FnLen(uintptr_t va, size_t most)
{
    const uint8_t* f = (const uint8_t*)VaToLive(va);
    for (size_t i = 0; f && i < most; ++i) if (f[i] == 0xC3 && (f[i + 1] == 0x90 || f[i + 1] == 0xCC || ((va + i + 1) & 15) == 0)) return i + 1;
    return most;
}
struct HudParts { uintptr_t before[3] = {}, all = 0, allFn = 0, after = 0, ret = 0, retFn = 0, sight = 0; int nBefore = 0, quads = 0; };
static HudParts FindHudParts(uintptr_t from, uintptr_t to, uintptr_t quad, uintptr_t lo, uintptr_t hi)
{
    HudParts r; std::vector<std::pair<uintptr_t, uintptr_t>> c;             // call, function
    const uint8_t* b = (const uint8_t*)VaToLive(from);
    for (uintptr_t i = 0; b && from + i + 5 <= to; ++i)
    {
        if (b[i] != 0xE8) continue;
        const uintptr_t t = from + i + 5 + *(const int32_t*)(b + i + 1);
        if (t >= lo && t < hi && t != quad) c.push_back({ from + i, t });
    }
    size_t at = c.size();
    for (size_t i = 0; i < c.size() && at == c.size(); ++i)
    {
        int n = 0; for (const CallScan& q : ScanCalls(c[i].second, FnLen(c[i].second, 0x300))) if (q.target >= lo && q.target < hi) ++n;
        if (n >= 12) at = i;
    }
    if (at == c.size()) return r;
    r.all = c[at].first; r.allFn = c[at].second;
    for (size_t i = at > 3 ? at - 3 : 0; i < at; ++i) r.before[r.nBefore++] = c[i].first;
    if (at + 2 < c.size() || (at + 1 < c.size() && c[at + 1].first - r.all < 0x18)) r.after = c[at + 1].first;
    for (const CallScan& q : ScanCalls(r.allFn, FnLen(r.allFn, 0x300)))
    {
        if (q.target < lo || q.target >= hi) continue;
        for (const CallScan& k : ScanCalls(q.target, FnLen(q.target, 0x800)))
            if (k.target == quad && k.n > r.quads && k.n <= 4) { r.quads = k.n; r.ret = q.site[0]; r.retFn = q.target; r.sight = k.site[k.n - 1]; }
    }
    if (r.quads < 2) r.ret = r.retFn = r.sight = 0;
    return r;
}
static void InstallHudFade()
{
    const HudParts r = FindHudParts(0x004AB4F6, 0x004AB570, 0x004AB570, 0x004A9000, 0x004B6000);
    auto fnAt = [](uintptr_t site) { return site + 5 + *(const int32_t*)(VaToLive(site) + 1); };
    auto Wrap = [&](uintptr_t site, HudAny_t& real, HudAny_t mine) -> bool
    { if (!site) return false; const uintptr_t t = fnAt(site); real = (HudAny_t)VaToLive(t); return RedirectCall(site, t, (void*)mine); };
    int others = 0;
    const bool all = Wrap(r.all, g_fadeFn[0], &FadeHud<0>);
    if (all)
    {
        static const HudAny_t w[3] = { &FadeHud<1>, &FadeHud<2>, &FadeHud<3> };
        for (int i = 0; i < r.nBefore; ++i) others += Wrap(r.before[i], g_fadeFn[1 + i], w[i]);
        others += Wrap(r.after, g_fadeFn[4], &FadeHud<4>);
    }
    const bool ret = all && Wrap(r.ret, g_fadeRet, &FadeReticle), sight = ret && Wrap(r.sight, g_fadeQuad, &FadeSight);
    g_fadeOk = all && ret && sight;
    Log("[HUD] opacity: elements %s (0x%08X), %d more, reticle %s (0x%08X, %d pictures), fixed sight %s; HUD %d%%, reticle %d%%", all ? "ok" : "not recognised", (unsigned)r.allFn, others,
        ret ? "ok" : "not recognised", (unsigned)r.retFn, r.quads, sight ? "ok" : "not recognised", g_hudOpacity * 10, g_retOpacity * 10);
    if (!g_fadeOk) { Log("[HUD] opacity: left alone"); LogCode("hud main", 0x004AB4F0, 0x80); if (r.allFn) LogCode("hud elements", r.allFn, 0x140); }
}
static void InstallAimLimit()
{
    const uint8_t* b = (const uint8_t*)VaToLive(0x00401000);
    std::vector<uint32_t> at; bool near35 = false;
    const uint32_t len = 0x0052B060 - 0x00401000;
    for (uint32_t i = 0; b && i + 4 <= len; ++i) { uint32_t v; memcpy(&v, b + i, 4); if (v == kAimGame) at.push_back(i); }
    if (at.size() == 2 && at[1] - at[0] < 0x30)
        for (uint32_t i = at[0] - 0x40; i < at[1] + 0x40; ++i) { uint32_t v; memcpy(&v, b + i, 4); near35 |= v == kAimOutside; }
    if (near35) for (int i = 0; i < 2; ++i) g_aimImm[i] = (uint32_t*)(b + at[i]);
    ApplyAimLimit();
    Log("[View] cockpit cursor limit: %s (%d places), %s", near35 ? "ok" : "code not recognised", (int)at.size(), g_aimLow ? "bottom of the screen" : "the game's");
}
typedef void (__cdecl* CamFn_t)();
typedef int32_t (__cdecl* GroundZ_t)(int32_t, int32_t);
static CamFn_t   g_camFn = nullptr;
static GroundZ_t g_groundZ = nullptr;
static void __cdecl CameraWrap()
{
    g_camFn();
    if (!g_camHeight || *GV(0x00BC9620) != 1 || !InMission()) return;
    int32_t* z = GV(0x00BC9630);
    int32_t want = *z + g_camHeight * 0x8000;
    if (g_camHeight < 0)
    {
        int32_t low;
        const uint8_t* obj = *(uint8_t**)VaToLive(0x00BC9624);
        if (g_groundZ) low = g_groundZ(*GV(0x00BC9628), *GV(0x00BC962C)) + 0x10000;
        else low = obj ? *(const int32_t*)(obj + 0x34) + 0x8000 : *z;
        int32_t water = *GV(0x0083ECBC);
        if (water && low < water + 0x10000) low = water + 0x10000;
        if (want < low) want = low;
        if (want > *z) want = *z;
    }
    *z = want;
}
static void InstallCameraHeight()
{
    // the call followed within 0x60 bytes by reads of all six camera values
    const uint8_t* t = (const uint8_t*)VaToLive(0x00401000);
    uintptr_t site = 0, fn = 0; int hits = 0;
    const uint32_t base = Live32(0x00BC9628);
    for (size_t i = 0; t && i + 0x70 < 0x12A000; ++i)
    {
        if (t[i] != 0xE8) continue;
        uint32_t seen = 0;
        for (int k = 5; k < 0x60; ++k) { uint32_t v = *(const uint32_t*)(t + i + k) - base; if (v <= 20 && !(v & 3)) seen |= 1u << (v / 4); }
        if (seen != 0x3F) continue;
        uintptr_t to = 0x00401000 + i + 5 + *(const int32_t*)(t + i + 1);
        if (to < 0x00401000 || to >= 0x0052B060) continue;
        // the called function must work on the view mode, the target object and the chase distance (0x00BC9660)
        const uint8_t* f = (const uint8_t*)VaToLive(to); int m = 0;
        for (int k = 0; k < 0x600; ++k) { uint32_t v = *(const uint32_t*)(f + k); m |= v == Live32(0x00BC9620) ? 1 : v == Live32(0x00BC9624) ? 2 : v == Live32(0x00BC9660) ? 4 : 0; }
        if (m != 7) continue;
        site = 0x00401000 + i; fn = to; ++hits;
    }
    if (hits != 1 || !RedirectCall(site, fn, (void*)&CameraWrap)) { Log("[View] camera code not recognised (%d places) - Third person height does nothing", hits); return; }
    g_camFn = (CamFn_t)VaToLive(fn);
    int once = 0, twice = 0; uintptr_t g = 0;
    for (const CallScan& c : ScanCalls(fn, 0x5A0)) if (c.target >= 0x004CE000 && c.target < 0x004D8000) { if (c.n == 2) { g = c.target; ++twice; } else ++once; }
    if (twice == 1 && once == 1) g_groundZ = (GroundZ_t)VaToLive(g);
    Log("[View] third person height: camera call at 0x%08X -> 0x%08X, ground height %s", (unsigned)site, (unsigned)fn, g_groundZ ? "ok" : "not found (kept above the helicopter's own height)");
}
// v64: a crash leaves its place in the log. This sees every serious exception first, also those a program
// handles itself, so a line here is only a crash when the game stopped at that moment.
static void CrashPlace(uintptr_t a, char* out, size_t n)
{
    HMODULE m = nullptr; char f[MAX_PATH] = "";
    if (a >= g_base && a < g_base + g_imageSize) { snprintf(out, n, "c4.exe 0x%08X", (unsigned)(a - g_base + g_prefBase)); return; }
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)a, &m) && GetModuleFileNameA(m, f, sizeof f))
    { const char* b = strrchr(f, '\\'); snprintf(out, n, "%s+0x%X", b ? b + 1 : f, (unsigned)(a - (uintptr_t)m)); return; }
    snprintf(out, n, "0x%08X", (unsigned)a);
}
static bool GameReturn(uintptr_t v)                 // an address in c4.exe right after a call
{
    if (v <= g_base + 0x1000 || v >= g_base + g_imageSize) return false;
    const uint8_t* q = (const uint8_t*)v;
    return Readable(q - 7, 7) && (q[-5] == 0xE8 || (q[-2] == 0xFF && (q[-1] & 0x38) == 0x10) || (q[-3] == 0xFF && (q[-2] & 0x38) == 0x10) || (q[-6] == 0xFF && (q[-5] & 0x38) == 0x10));
}
static void CallersText(const uint32_t* sp, char* out, size_t n)
{
    out[0] = 0; size_t k = 0; int found = 0;
    for (int i = 0; i < 700 && found < 9 && k + 12 < n && Readable(sp + i, 4); ++i)
        if (GameReturn(sp[i])) { k += (size_t)snprintf(out + k, n - k, " 0x%08X", (unsigned)(sp[i] - g_base + g_prefBase)); ++found; }
}
static LONG CALLBACK CrashNote(EXCEPTION_POINTERS* x)
{
    static volatile LONG busy = 0; static uintptr_t seen[12]; static int count = 0;
    const DWORD code = x->ExceptionRecord->ExceptionCode;
    if (code != 0xC0000005 && code != 0xC0000374 && code != 0xC000001D && code != 0xC0000094 && code != 0xC0000096) return EXCEPTION_CONTINUE_SEARCH;
    if (InterlockedExchange(&busy, 1)) return EXCEPTION_CONTINUE_SEARCH;
    const uintptr_t at = (uintptr_t)x->ExceptionRecord->ExceptionAddress;
    bool skip = count >= 12; for (int i = 0; i < count; ++i) skip |= seen[i] == at;
    char w[320];
    CrashPlace(at, w, sizeof w);
    if (_strnicmp(w, "kernel", 6) == 0 && code == 0xC0000005) skip = true;      // IsBadReadPtr and the like
    if (!skip)
    {
        seen[count++] = at;
        const CONTEXT& c = *x->ContextRecord;
        Log("[Crash?] exception %08X at %s", (unsigned)code, w);
        if (code == 0xC0000005 && x->ExceptionRecord->NumberParameters >= 2)
            Log("[Crash?]   %s 0x%08X", x->ExceptionRecord->ExceptionInformation[0] == 0 ? "reading" : x->ExceptionRecord->ExceptionInformation[0] == 1 ? "writing" : "running", (unsigned)x->ExceptionRecord->ExceptionInformation[1]);
        Log("[Crash?]   eax %08lX ebx %08lX ecx %08lX edx %08lX esi %08lX edi %08lX ebp %08lX esp %08lX", c.Eax, c.Ebx, c.Ecx, c.Edx, c.Esi, c.Edi, c.Ebp, c.Esp);
        const uint32_t* sp = (const uint32_t*)c.Esp; int found = 0;
        for (int i = 0; i < 1024 && found < 14 && Readable(sp + i, 4); ++i)
        {
            uintptr_t v = sp[i];                                                // return addresses: right after a call
            HMODULE m = nullptr;
            const bool game = v > g_base + 0x1000 && v < g_base + g_imageSize;
            if (!game && !(GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)v, &m) && m == (HMODULE)g_self)) continue;
            const uint8_t* q = (const uint8_t*)v;
            if (!Readable(q - 7, 7) || !(q[-5] == 0xE8 || (q[-2] == 0xFF && (q[-1] & 0x38) == 0x10) || (q[-3] == 0xFF && (q[-2] & 0x38) == 0x10) || (q[-6] == 0xFF && (q[-5] & 0x38) == 0x10))) continue;
            CrashPlace(v, w, sizeof w); Log("[Crash?]   from %s", w); ++found;
        }
    }
    InterlockedExchange(&busy, 0);
    return EXCEPTION_CONTINUE_SEARCH;
}
static void InstallExtras()
{
    AddVectoredExceptionHandler(1, &CrashNote);
    InstallFades();
    LoadExtras();
    InstallCameraHeight();
    InstallLiveResolution();
    InstallAimLimit();
    InstallHudCenter();
    InstallHudFade();
    InstallMapRelief(0x004B1AA0, 0x004B1E0A, 0x004B2AD0, 0x004B3450);
    // v63d: grass distance removed (the game keeps at most 48 grass patches, so a longer distance added
    // next to nothing); the upload guard against the overflow crash stays
    int ok = 0;
    // ... and the upload of grass patches goes through GrassUpload (see there): the crash guard
    bool listOk = RedirectCall(0x004D0FF2, 0x004CAEE0, (void*)&GrassUpload);
    (void)ok;
    Log("[Grass] upload guard %s", listOk ? "on" : "NOT installed");

    // mouse sensitivity: mov [0xFEDB2C],edx / mov [0xFEDB30],eax at 0x004DFE9B (11 bytes)
    uint8_t* cave = (uint8_t*)VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (cave)
    {
        int i = 0;
        cave[i++] = 0x50; cave[i++] = 0x52;                                        // push eax (dy); push edx (dx)
        cave[i++] = 0xE8; int32_t rel = (int32_t)((uintptr_t)&ModMouseScale - (uintptr_t)(cave + i + 4)); memcpy(cave + i, &rel, 4); i += 4;
        cave[i++] = 0x83; cave[i++] = 0xC4; cave[i++] = 0x08;                      // add esp, 8
        cave[i++] = 0xE9; rel = (int32_t)(VaToLive(0x004DFEA6) - (uintptr_t)(cave + i + 4)); memcpy(cave + i, &rel, 4); i += 4;
        InstallJmp("Mouse", 0x004DFE9B, 11, { 0x89, 0x15, 0x2C, 0xDB, 0xFE, 0x00, 0xA3, 0x30, 0xDB, 0xFE, 0x00 }, cave);
    }
    // menu buttons: after a click the game ignores the menu for 16 updates (button +0x2C0 = 0x10 at
    // 0x004E90E2 and 0x004E9281); that is the delay you feel. [Display] MenuClickLock sets it (game: 16)
    {
        int lock = IniInt(L"Display", L"MenuClickLock", 2); if (lock < 0 || lock > 16) lock = 2;
        int n = 0; uint32_t v = (uint32_t)lock;
        for (uintptr_t va : { (uintptr_t)0x004E90E2, (uintptr_t)0x004E9281 })
        {
            const uint8_t* q = (const uint8_t*)VaToLive(va);
            if (q && q[0] == 0xC7 && q[1] == 0x86 && *(const uint32_t*)(q + 2) == 0x2C0 && *(const uint32_t*)(q + 6) == 0x10 && WriteMem(VaToLive(va + 6), &v, 4)) ++n;
        }
        Log("[Menus] button lock after a click: %d updates (game 16; %d of 2 places)", lock, n);
    }
    Log("[Extras] cockpit FOV %s, third person FOV %s, mouse %s, map icons %.2fx%s", FovLabels()[g_fovIdx], FovLabels()[g_fov3Idx], SensLabels()[g_sensIdx], g_mapIconHud,
        g_mapIconUnify ? " (same size on the HUD map as on the cockpit screen)" : "");
}
// FOV keys: polled every frame in a mission (the settings panel closed, the game in front)
static void ModHotkeys()
{
    static bool held[2] = {};
    bool live = InMission() && !g_ovOpen && OvForeground();
    for (int k = 0; k < 2; ++k)                      // (k = 2, the pause menu, is in OvInput)
    {
        bool d = false;
        if (live)
        {
            if (g_modKey[k] && (GetAsyncKeyState(g_modKey[k]) & 0x8000)) d = true;
            int b = g_modBtn[k];
            if (b >= 1 && b <= 128 && g_btnNow[b - 1]) d = true;
            if (b >= 0x81 && b <= 0x84 && LOWORD(g_povNow) != 0xFFFF)
            {
                DWORD a = g_povNow % 36000;
                int h = (a >= 31500 || a < 4500) ? 0x81 : a < 13500 ? 0x84 : a < 22500 ? 0x82 : 0x83;
                if (h == b) d = true;
            }
        }
        if (d && !held[k])
        {
            bool third = InThirdPersonView();              // v63h: the keys change the view you are in
            int i = (third ? g_fov3Idx : g_fovIdx) + (k == 0 ? 1 : -1);
            if (i >= 0 && i < kFovCount) { ExtraSet(third ? OV_FOV3 : OV_FOV, i); Log("[Extras] %s FOV %s (key)", third ? "third person" : "cockpit", FovLabels()[i]); }
        }
        held[k] = d;
    }
}
static int ModGet(int item)
{
    switch (item)
    {
    case OV_HDART:  return g_hiResArt ? 1 : 0;
    case OV_HDFONT: return g_hiResFont ? 1 : 0;
    case OV_MFDRES: return g_mfdWant ? 1 : 0;
    case OV_GAUGES: return g_gaugesUser ? 1 : 0;
    case OV_PAPERDOLL: return g_paperdoll == 2 ? 1 : 0;
    case OV_FLIRLOD: return g_flirLod ? 1 : 0;
    case OV_REFL:   return g_reflOn ? 1 : 0;
    case OV_MENU43: return g_menu43Want ? 1 : 0;
    }
    return 0;
}
static void ModSet(int item, int idx)
{
    bool on = idx != 0;
    switch (item)
    {
    case OV_HDART:  g_hiResArt = on;  IniW(L"HUD", L"HiResArt", on ? L"1" : L"0"); break;
    case OV_HDFONT: g_hiResFont = on; IniW(L"Display", L"HiResMenuFont", on ? L"1" : L"0"); break;
    case OV_PAPERDOLL: g_paperdoll = on ? 2 : 1; IniW(L"HUD", L"Paperdoll", on ? L"2" : L"1"); break;
    case OV_FLIRLOD: g_flirLod = on; IniW(L"Main", L"FixTargetCameraModel", on ? L"1" : L"0"); ApplyTargetCameraFix(on); break;
    case OV_MFDRES: g_mfdWant = on; IniW(L"Graphics", L"HiResMfd", on ? L"1" : L"0");
                    break;                                   // v63: applied when a mission makes its screens
    case OV_GAUGES: g_gaugesUser = on; IniW(L"MfdGauges", L"Enabled", on ? L"1" : L"0"); break;
    case OV_REFL:   g_reflOn = on; g_reflRes = on ? g_reflCap : 256; IniW(L"Graphics", L"SharpReflections", on ? L"1" : L"0"); break;
    case OV_MENU43: g_menu43Want = on; IniW(L"Display", L"Menus43", on ? L"1" : L"0"); break;
    }
    Log("[Mod] %s -> %s", kOvNames[item], on ? "on" : "off");
}
static const char* ModNote(int item)
{
    if (item == OV_MENU43) return g_menu43Want != g_menu43Start ? "restart" : nullptr;
    if (item == OV_HDFONT) return nullptr;
    if (item == OV_GAUGES) return nullptr;                                   // immediate
    if (!InMission() || !g_modLoadedSet) return nullptr;
    return ModGet(item) != g_modLoaded[item] ? "next mission" : nullptr;
}

// Master volume: the volume of the game's own audio session (what the Windows volume mixer shows for it),
// so it covers sound effects, speech, music and the menu sounds alike. Two ways, both logged:
//  1. Core Audio: ISimpleAudioVolume of the process's default session on every active output device
//  2. waveOutSetVolume, which since Vista also sets the calling program's session volume
static int g_masterApplied = -1;
static void ApplyMasterVolume()
{
    static const GUID kClsidEnum = { 0xBCDE0395, 0xE52F, 0x467C, { 0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E } };
    static const GUID kIidEnum   = { 0xA95664D2, 0x9614, 0x4F35, { 0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6 } };
    static const GUID kIidMgr    = { 0xBFA971F1, 0x4D5E, 0x40BB, { 0x93, 0x5E, 0x96, 0x70, 0x39, 0xBF, 0xBE, 0xE4 } };   // v63i: ended in E7: "no such interface"
    struct Unk { void** vt; };
    typedef ULONG   (STDMETHODCALLTYPE* Rel_t)(void*);
    typedef HRESULT (STDMETHODCALLTYPE* Enum_t)(void*, int, DWORD, void**);          // EnumAudioEndpoints (3)
    typedef HRESULT (STDMETHODCALLTYPE* Count_t)(void*, UINT*);                       // IMMDeviceCollection::GetCount (3)
    typedef HRESULT (STDMETHODCALLTYPE* Item_t)(void*, UINT, void**);                 // Item (4)
    typedef HRESULT (STDMETHODCALLTYPE* Act_t)(void*, REFIID, DWORD, void*, void**);  // IMMDevice::Activate (3)
    typedef HRESULT (STDMETHODCALLTYPE* GetVol_t)(void*, const GUID*, BOOL, void**);  // GetSimpleAudioVolume (4)
    typedef HRESULT (STDMETHODCALLTYPE* SetVol_t)(void*, float, const GUID*);         // SetMasterVolume (3)
    float v = g_masterVol / 10.0f;
    HRESULT ci = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Unk* en = nullptr; Unk* col = nullptr;
    int devices = 0, set = 0; HRESULT last = S_OK; const char* step = "";
    if (FAILED(last = CoCreateInstance(kClsidEnum, nullptr, CLSCTX_ALL, kIidEnum, (void**)&en)) || !en) step = "device list";
    else if (FAILED(last = ((Enum_t)en->vt[3])(en, 0 /* eRender */, 1 /* DEVICE_STATE_ACTIVE */, (void**)&col)) || !col) step = "outputs";
    else
    {
        UINT n = 0; ((Count_t)col->vt[3])(col, &n);
        for (UINT k = 0; k < n && k < 16; ++k)
        {
            Unk* dev = nullptr; Unk* mgr = nullptr; Unk* vol = nullptr;
            if (SUCCEEDED(((Item_t)col->vt[4])(col, k, (void**)&dev)) && dev)
            {
                ++devices;
                if (FAILED(last = ((Act_t)dev->vt[3])(dev, kIidMgr, CLSCTX_ALL, nullptr, (void**)&mgr)) || !mgr) step = "session manager";
                else if (FAILED(last = ((GetVol_t)mgr->vt[4])(mgr, nullptr, FALSE, (void**)&vol)) || !vol) step = "session volume";
                else if (FAILED(last = ((SetVol_t)vol->vt[3])(vol, v, nullptr))) step = "set volume";
                else ++set;
            }
            for (Unk* u : { vol, mgr, dev }) if (u) ((Rel_t)u->vt[2])(u);
        }
    }
    for (Unk* u : { col, en }) if (u) ((Rel_t)u->vt[2])(u);
    if (SUCCEEDED(ci)) CoUninitialize();
    // 2. waveOut
    typedef UINT (WINAPI* WOSV_t)(void*, DWORD);
    static WOSV_t wosv = nullptr;
    if (!wosv) { HMODULE mm = LoadLibraryA("winmm.dll"); wosv = mm ? (WOSV_t)(void*)GetProcAddress(mm, "waveOutSetVolume") : nullptr; }
    DWORD w = (DWORD)(v * 0xFFFF + 0.5f); w |= w << 16;
    UINT wr = set ? 0 : wosv ? wosv((void*)(uintptr_t)0, w) : 0xFFFF;      // v63i: only when 1. didn't work
    g_masterApplied = g_masterVol;
    static int logs = 0;
    if (logs++ < 20)
        Log("[Audio] master volume %d%%: session volume set on %d of %d output(s)%s%s (0x%08lX), waveOut %s", g_masterVol * 10, set, devices,
            set ? "" : ", failed at ", set ? "" : step, (unsigned long)last, set ? "not needed" : wr == 0 ? "ok" : "failed");
}

// Depth buffer: the far plane moves out with DrawDistance, so a 16-bit depth buffer would z-fight
// (flickering distant surfaces). D3DPRESENT_PARAMETERS (D3D8): +0x20 EnableAutoDepthStencil,
// +0x24 AutoDepthStencilFormat. D3DFMT_D16 = 80 -> D24X8 = 77 (falls back if the card refuses).
typedef HRESULT (WINAPI* Reset_t)(void*, void*);
static Reset_t g_realReset = nullptr;
static bool    g_depth24 = true;
static bool g_liveBusy = false, g_liveForce = false;
static int  g_liveW = 0, g_liveH = 0, g_liveSeenW = 0, g_liveSeenH = 0;
static HRESULT g_liveHr = 0;
static DWORD UpgradeDepth(void* pp)
{
    if (!g_depth24 || !pp) return 0;
    DWORD* p = (DWORD*)pp;
    if (p[0x20 / 4] && p[0x24 / 4] == 80) { p[0x24 / 4] = 77; return 80; }
    return 0;
}
static HRESULT WINAPI HookedReset(void* dev, void* pp)
{
    DWORD orig = UpgradeDepth(pp);
    ReliefRelease();
    if (g_bigZ) { g_bigZ->Release(); g_bigZ = nullptr; }
    DWORD* p = (DWORD*)pp;
    if (g_shadowTex && g_shadowSurf && g_shadowObj && InMission()) g_shadowAgain = true;     // looked up again after the reset
    // our references would make Reset fail
    if (g_shadowSurf) { g_shadowSurf->Release(); g_shadowSurf = nullptr; }
    if (g_shadowTex) { g_shadowTex->Release(); g_shadowTex = nullptr; }
    if (g_liveBusy && p)
    {
        g_liveSeenW = (int)p[0]; g_liveSeenH = (int)p[1];
        p[0] = (DWORD)g_liveW; p[1] = (DWORD)g_liveH;
    }
    HRESULT hr = g_realReset(dev, pp);
    if (hr < 0 && orig) { ((DWORD*)pp)[0x24 / 4] = orig; hr = g_realReset(dev, pp); }
    if (g_liveBusy) { g_liveHr = hr; if (hr >= 0) g_liveForce = false; }
    return hr;
}
// The game's own recovery from a lost device (Alt+Tab in fullscreen) starts when this call says "not reset".
typedef HRESULT (WINAPI* TestCoop_t)(void*);
static TestCoop_t g_realTestCoop = nullptr;
static HRESULT WINAPI HookedTestCoop(void* dev)
{
    if (g_liveForce) return D3DERR_DEVICENOTRESET;
    return g_realTestCoop(dev);
}
// ---------------------------------------------------------------------------
// v63l: change the resolution inside a mission. The game only does it from its menus: its mode function
// (0x0045E2C0) destroys the renderer with every texture in it, makes a new one and then sets everything that
// depends on the size. We run that same function, but its two calls into the renderer (function table
// 0x00A7B5C0: +0 create, +8 destroy) go to us: nothing is destroyed, and "create" becomes the renderer's own
// lost-device recovery (+0x28), which resets the device in place - textures stay, and the game makes its
// render targets and buffers again by itself. Only the size in its Reset call is ours.
// ---------------------------------------------------------------------------
static uintptr_t g_liveMode = 0x0045E2C0, g_liveModeEnd = 0x0045E49C, g_liveTable = 0x00A7B5C0;
static bool g_liveOk = false;
static int  g_livePend = 0, g_liveOldAspect = -1;
static DWORD g_livePendTick = 0;
static void __cdecl LiveDestroy() {}
static int __cdecl LiveCreate(void*, void* hwnd, int, int w, int h)
{
    typedef int (__cdecl* Check_t)();
    Check_t check = (Check_t)(uintptr_t)*(uint32_t*)VaToLive(g_liveTable + 0x28);
    g_liveBusy = true; g_liveForce = true; g_liveW = w; g_liveH = h; g_liveHr = E_FAIL;
    check();
    if (g_liveHr < 0)
    {   // couldn't: the size it had
        Log("[Resolutions] Direct3D refused %dx%d (0x%08lX)", w, h, (unsigned long)g_liveHr);
        HRESULT first = g_liveHr;
        if (g_liveSeenW > 0) { g_liveW = g_liveSeenW; g_liveH = g_liveSeenH; check(); }
        if (g_liveHr < 0) Log("[Resolutions] going back failed too (0x%08lX)", (unsigned long)g_liveHr);
        g_liveHr = first;
    }
    g_liveForce = false; g_liveBusy = false;
    if (g_liveHr < 0) return 1;
    g_liveChanged = true;
    HookedMoveWindow((HWND)hwnd, 0, 0, w, h, TRUE);
    return 0;
}
static void LiveResolution(int slot)
{
    if (!g_liveOk || !g_dev || !InMission() || slot < 1 || slot > g_modeCount) return;
    int ow = (int)g_bbW, oh = (int)g_bbH, w = g_modes[slot].w, h = g_modes[slot].h;
    int32_t* gameRes = (int32_t*)g_gameRes;
    if (w == ow && h == oh) { *gameRes = slot; return; }
    uint32_t* tab = (uint32_t*)VaToLive(g_liveTable);
    uint32_t create = tab[0], destroy = tab[2];
    typedef int (__cdecl* Mode_t)(int);
    Mode_t mode = (Mode_t)VaToLive(g_liveMode);
    LONGLONG t0 = Qpc();
    tab[0] = (uint32_t)(uintptr_t)&LiveCreate; tab[2] = (uint32_t)(uintptr_t)&LiveDestroy;
    int ok = mode(slot);
    if (ok) *gameRes = slot;
    else
    {   // everything that was set on the way goes back to the old size
        g_liveRevertW = ow; g_liveRevertH = oh; MyResolveMode(slot); g_liveRevertW = 0;
        if (g_liveOldAspect >= 0 && g_liveOldAspect != g_aspectSel)
        {
            static const wchar_t* const a[4] = { L"Auto", L"4:3", L"16:9", L"21:9" };
            g_aspectSel = g_liveOldAspect; IniW(L"Resolutions", L"Aspect", a[g_aspectSel]); BuildModeList();
        }
        for (int i = 1; i <= g_modeCount; ++i) if (g_modes[i].w == ow && g_modes[i].h == oh) *gameRes = i;
        MyRebuildSlots();
    }
    tab[0] = create; tab[2] = destroy;
    g_liveOldAspect = -1;
    ForceAnisoOnDevice(g_dev);
    if (g_hudCtx && *(const int32_t*)g_hudCtx > 0) ((LoadHudFonts_t)VaToLive(0x00488210))(HudFontWidth());
    LARGE_INTEGER f; QueryPerformanceFrequency(&f);
    Log("[Resolutions] changed in the mission: %dx%d -> %dx%d: %s (%.0f ms)", ow, oh, (int)g_bbW, (int)g_bbH, ok ? "ok" : "FAILED, old size kept", (Qpc() - t0) * 1000.0 / f.QuadPart);
    g_ovDirty = true;
    if (g_escPaused) g_refreshFrames = 2;            // the paused game draws the world again at the new size
}
static void LiveTick()       // a moment after the last click, so stepping through the list doesn't change it each time
{
    if (!g_livePend || GetTickCount() - g_livePendTick < 900) return;
    int slot = g_livePend; g_livePend = 0;
    HWND hw = g_gameWnd ? g_gameWnd : (HWND)(uintptr_t)*GV(0x00FEDB5C);
    if (hw) PostMessageA(hw, WM_C4WS_RES, (WPARAM)slot, 0);          // outside the frame being drawn
}
static bool LiveUsable() { return g_liveOk && g_listMode && g_gameRes && g_modeCount > 0 && InMission(); }
static void LiveLabels(int item, const char* const** labels, int* count)
{
    static const char* one[1]; static const char* res[16]; static char cur[32];
    static const char* const asp[4] = { "Auto", "4:3", "16:9", "21:9" };
    if (item == OV_ASPLIVE) { *labels = LiveUsable() ? asp : asp + g_aspectSel; *count = LiveUsable() ? 4 : 1; return; }
    if (!LiveUsable()) { snprintf(cur, sizeof cur, "%dx%d", (int)g_bbW, (int)g_bbH); one[0] = cur; *labels = one; *count = 1; return; }
    for (int i = 0; i < g_modeCount && i < 16; ++i) res[i] = g_modes[i + 1].label;
    *labels = res; *count = g_modeCount;
}
static int LiveIndex(int item)
{
    if (!LiveUsable()) return 0;
    if (item == OV_ASPLIVE) return g_aspectSel;
    int s = g_livePend ? g_livePend : *(int32_t*)g_gameRes;
    return s < 1 || s > g_modeCount ? 0 : s - 1;
}
static bool LiveSet(int item, int idx)
{
    if (!LiveUsable()) return false;
    if (item == OV_ASPLIVE)
    {
        static const wchar_t* const a[4] = { L"Auto", L"4:3", L"16:9", L"21:9" };
        if (idx == g_aspectSel) return false;
        if (g_liveOldAspect < 0) g_liveOldAspect = g_aspectSel;
        g_aspectSel = idx; IniW(L"Resolutions", L"Aspect", a[idx]); RebuildForAspect();
        g_livePend = *(int32_t*)g_gameRes;
    }
    else g_livePend = idx + 1;
    g_livePendTick = GetTickCount();
    return true;
}
static void InstallLiveResolution()
{
    // the mode function must use the two table entries we stand in for, and the table must hold code addresses
    const uint8_t* b = (const uint8_t*)VaToLive(g_liveMode);
    uint32_t c = (uint32_t)VaToLive(g_liveTable), d = (uint32_t)VaToLive(g_liveTable + 8);
    int nc = 0, nd = 0;
    for (uintptr_t i = 0; b && c && i + 6 <= g_liveModeEnd - g_liveMode; ++i)
        if (b[i] == 0xFF && b[i + 1] == 0x15) { uint32_t v; memcpy(&v, b + i + 2, 4); nc += v == c; nd += v == d; }
    g_liveOk = nc >= 1 && nd == 1;
    Log("[Resolutions] change inside a mission (pause menu): %s", g_liveOk ? "available" : "mode function not recognised");
    if (!g_liveOk && b) LogCode("mode function", g_liveMode, 0x1E0);
}

static HRESULT WINAPI HookedCreateDevice(void* d3d, UINT adapter, UINT type, HWND wnd, DWORD flags, void* pp, void** out)
{
    DWORD origFmt = UpgradeDepth(pp);
    DWORD seenEnable = pp ? ((DWORD*)pp)[0x20 / 4] : 0, seenFmt = pp ? ((DWORD*)pp)[0x24 / 4] : 0;
    HRESULT hr = g_realCreateDevice(d3d, adapter, type, wnd, flags, pp, out);
    if (hr < 0 && origFmt) { ((DWORD*)pp)[0x24 / 4] = origFmt; hr = g_realCreateDevice(d3d, adapter, type, wnd, flags, pp, out); origFmt = 0; }
    static int dlog = 0;
    if (dlog++ < 4) Log("[Depth] device created: depth buffer %s, format %lu%s", seenEnable ? "on" : "off",
                        (unsigned long)(pp ? ((DWORD*)pp)[0x24 / 4] : 0), origFmt ? " (upgraded from 16-bit)" : "");
    (void)seenFmt;
    if (hr >= 0 && out && *out && (g_depth24 || g_mapSetup || g_liveOk)) PatchVtable(*out, 14, (void*)&HookedReset, (void**)&g_realReset);
    if (hr >= 0 && out && *out && g_liveOk) PatchVtable(*out, 3, (void*)&HookedTestCoop, (void**)&g_realTestCoop);
    g_liveChanged = false; g_shadowAgain = false; if (g_bigZ) { g_bigZ->Release(); g_bigZ = nullptr; }
    if (hr >= 0 && out && *out)
    {
        g_dev = (IDirect3DDevice8*)*out;
        ReliefRelease(); g_reliefBad = false;                          // v63k: belonged to the old device
        if (g_ovTex) { g_ovTex->Release(); g_ovTex = nullptr; g_ovForH = 0; }
        MvFree();
        if (g_curTex) { g_curTex->Release(); g_curTex = nullptr; }   // v40: belonged to the old device
        if (g_ovEnabled || g_gaugesOn) PatchVtable(*out, 15, (void*)&HookedPresent, (void**)&g_realPresent);
        if (g_gaugesOn || g_shadowHook) PatchVtable(*out, 20, (void*)&HookedCreateTex, (void**)&g_realCreateTex);
        if (g_shadowSurf) { g_shadowSurf->Release(); g_shadowSurf = nullptr; g_shadowScale = 1; }
        if (g_shadowTex) { g_shadowTex->Release(); g_shadowTex = nullptr; }
        if (g_gaugeTex) { g_gaugeTex->Release(); g_gaugeTex = nullptr; }   // v59: belonged to the old device
        HookMfdDevice((IDirect3DDevice8*)*out);
        static bool logged = false;
        bool ok = PatchVtable(*out, 63, (void*)&HookedSetTSS, (void**)&g_realSetTSS);
        ForceAnisoOnDevice(*out);
        if (!logged) { Log("[Anisotropic] %dx anisotropic filtering on the game's textures: %s", g_aniso > 1 ? g_aniso : 0, ok ? "ok" : "FAILED"); logged = true; }
    }
    return hr;
}

static void HookD3D8Object(void* d3d)
{
    g_aniso = IniInt(L"Graphics", L"Anisotropic", 16);
    g_noLodBias = IniInt(L"Graphics", L"NoBlurLodBias", 1) != 0;
    g_trilinear = IniInt(L"Graphics", L"Trilinear", 1) != 0;
    std::wstring b = IniStr(L"Graphics", L"LodBias", L"");
    g_biasSet = !b.empty();
    if (g_biasSet)
    {
        g_lodBias = (float)wcstod(b.c_str(), nullptr);
        if (g_lodBias < -3.0f) g_lodBias = -3.0f;
        if (g_lodBias > 3.0f) g_lodBias = 3.0f;
    }
    Log("[Textures] trilinear %s, LOD bias %s", g_trilinear ? "on" : "off",
        g_biasSet ? Narrow(b).c_str() : "game's own");
    if (g_aniso > 16) g_aniso = 16;
    g_depth24 = IniInt(L"Graphics", L"Depth24", 1) != 0;
    if (g_aniso <= 1) Log("[Anisotropic] off");
    if (!d3d) return;
    PatchVtable(d3d, 15, (void*)&HookedCreateDevice, (void**)&g_realCreateDevice);
}

static void* WINAPI HookedDirect3DCreate8(UINT sdkVersion)
{
    ApplyEverything("game called Direct3DCreate8 - code is decrypted");
    void* d3d = g_realD3DCreate8 ? g_realD3DCreate8(sdkVersion) : nullptr;
    HookD3D8Object(d3d);
    return d3d;
}

static bool InstallTrigger()
{
    uintptr_t slotVa = IniAddr(L"Main", L"Direct3DCreate8Slot");
    uintptr_t slot = VaToLive(slotVa);
    if (!slot) { Log("No valid Direct3DCreate8Slot in the ini."); return false; }

    HMODULE d3d8 = GetModuleHandleW(L"d3d8.dll");
    FARPROC real = d3d8 ? GetProcAddress(d3d8, "Direct3DCreate8") : nullptr;
    uintptr_t current = *(uintptr_t*)slot;
    if (!real || current != (uintptr_t)real)
    {
        Log("Direct3DCreate8 slot 0x%08X holds 0x%08X, expected 0x%08X - not hooking.",
            (unsigned)slotVa, (unsigned)current, (unsigned)(uintptr_t)real);
        return false;
    }
    g_realD3DCreate8 = (Direct3DCreate8_t)(void*)real;
    uintptr_t hook = (uintptr_t)&HookedDirect3DCreate8;
    bool ok = WriteMem(slot, &hook, sizeof hook);
    Log("Hooked Direct3DCreate8 import at 0x%08X: %s", (unsigned)slotVa, ok ? "ok" : "FAILED");
    return ok;
}

// Is the game's code decrypted yet? Every patch site must show its original bytes (the DRM may
// decrypt in pieces, so checking only one site could be too early for the others).
static bool CodeReady()
{
    const wchar_t* sets[][3] = { { L"Resolutions", L"ModeSwitch",  L"ModeSwitchExpect" },
                                 { L"Resolutions", L"RebuildFunc", L"RebuildExpect" },
                                 { L"Resolutions", L"LabelFunc",   L"LabelExpect" },
                                 { L"HorPlus",     L"Site1",       L"Expect" },
                                 { L"HorPlus",     L"Site2",       L"Expect" },
                                 { L"HorPlus",     L"CullSite",    L"CullExpect" },
                                 { L"HorPlus",     L"CamFovSite1", L"CamFovExpect1" },
                                 { L"HorPlus",     L"CamFovSite2", L"CamFovExpect2" },
                                 { L"HorPlus",     L"FocalSite",   L"FocalExpect" } };
    for (auto& k : sets)
    {
        uintptr_t a = VaToLive(IniAddr(k[0], k[1]));
        std::vector<uint8_t> e = ParseBytes(IniStr(k[0], k[2], L""));
        if (a && !e.empty() && !BytesEqual(a, e)) return false;
    }
    return true;
}

// Backup trigger: wait for the code to decrypt by watching the first patch that has Expect bytes.
static DWORD WINAPI WaitThread(LPVOID)
{
    DWORD start = GetTickCount();
    while (!g_applied && !CodeReady() && GetTickCount() - start < 30000)
        Sleep(0);
    ApplyEverything("code decrypted");
    return 0;
}

// ---------------------------------------------------------------------------
// v70: the game's two films (C4INTRO.BIK, C4WIN.BIK). The game doesn't play them itself: it closes its sound and
// picture, looks for RAD's binkplay.exe with OpenFile and starts "binkplay.exe <film> /R /D8 /C". That program
// isn't part of the Steam version, so the films were silently skipped. When it isn't there, the mod says it is,
// and plays the film itself when the game wants to start it (then reports that starting failed, after which
// the game carries on exactly as it did without the player). A binkplay.exe that is there is used as before.
// ---------------------------------------------------------------------------
typedef HFILE (WINAPI* OpenFile_t)(LPCSTR, LPOFSTRUCT, UINT);
typedef BOOL (WINAPI* CreateProcA_t)(LPCSTR, LPSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID, LPCSTR, LPSTARTUPINFOA, LPPROCESS_INFORMATION);
static OpenFile_t g_realOpenFile = nullptr;
static CreateProcA_t g_realCreateProc = nullptr;
static bool g_filmOurs = false;
static LRESULT CALLBACK FilmProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_PAINT) { ValidateRect(h, nullptr); return 0; }
    if (m == WM_SETCURSOR) { SetCursor(nullptr); return TRUE; }
    return DefWindowProcA(h, m, w, l);
}
// Direct3D 9 for the picture (smooth scaling, no tearing), by vtable index: its headers don't go together with
// Direct3D 8's, and the game's own Direct3D 8 device isn't there at that moment. GDI if it doesn't work.
struct FilmScreen
{
    struct PP9 { UINT w, h; DWORD fmt; UINT count; DWORD ms, msq, swap; HWND wnd; BOOL windowed, ds; DWORD dsFmt, flags; UINT hz; DWORD interval; };
    void *d3d = nullptr, *dev = nullptr, *surf = nullptr; HWND wnd = nullptr; int W = 0, H = 0, fw = 0, fh = 0; RECT to = {};
    std::vector<uint32_t> px;
    template <typename... A> static HRESULT call(void* o, int i, A... a) { return ((HRESULT (__stdcall*)(void*, A...))(*(void***)o)[i])(o, a...); }
    static void drop(void*& o) { if (o) call(o, 2); o = nullptr; }
    void close() { drop(surf); drop(dev); drop(d3d); }
    bool start9()
    {
        HMODULE m = LoadLibraryA("d3d9.dll");
        typedef void* (__stdcall* C9_t)(UINT);
        C9_t c9 = m ? (C9_t)(void*)GetProcAddress(m, "Direct3DCreate9") : nullptr;
        if (!c9 || !(d3d = c9(32))) return false;
        PP9 pp = {}; pp.w = W; pp.h = H; pp.fmt = 22 /* X8R8G8B8 */; pp.count = 1; pp.swap = 3 /* COPY */; pp.wnd = wnd; pp.windowed = TRUE;
        if (call(d3d, 16, (UINT)0, (DWORD)1, wnd, (DWORD)0x22, &pp, &dev) < 0 || !dev) { dev = nullptr; close(); return false; }
        if (call(dev, 35 + 1, (UINT)fw, (UINT)fh, (DWORD)22, (DWORD)0, &surf, (void*)nullptr) < 0 || !surf) { surf = nullptr; close(); return false; }
        return true;
    }
    void open(HWND w, int cw, int ch, int vw, int vh)
    {
        wnd = w; W = cw; H = ch; fw = vw; fh = vh; px.assign((size_t)vw * vh, 0);
        double s = (double)W / vw; if (vh * s > H) s = (double)H / vh;
        const int tw = (int)(vw * s + 0.5), th = (int)(vh * s + 0.5);
        to.left = (W - tw) / 2; to.top = (H - th) / 2; to.right = to.left + tw; to.bottom = to.top + th;
        const bool ok = start9();
        Log("[Films] picture %dx%d at %dx%d, by %s", vw, vh, tw, th, ok ? "Direct3D 9" : "GDI");
    }
    void convert(const bink::Video& v)                          // BT.601, 16..235
    {
        for (int y = 0; y < fh; ++y)
        {
            const uint8_t *Y = v.plane(0) + y * v.stride[0], *U = v.plane(1) + (y >> 1) * v.stride[1], *V = v.plane(2) + (y >> 1) * v.stride[2];
            uint32_t* o = &px[(size_t)y * fw];
            for (int x = 0; x < fw; ++x)
            {
                const int c = 298 * (Y[x] - 16) + 128, d = U[x >> 1] - 128, e = V[x >> 1] - 128;
                int r = (c + 409 * e) >> 8, g = (c - 100 * d - 208 * e) >> 8, b = (c + 516 * d) >> 8;
                r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
                o[x] = (uint32_t)(r << 16 | g << 8 | b);
            }
        }
    }
    void show()
    {
        if (dev)
        {
            struct { INT pitch; void* bits; } lr = {};
            void* bb = nullptr;
            if (call(surf, 13, &lr, (const RECT*)nullptr, (DWORD)0) >= 0)
            {
                for (int y = 0; y < fh; ++y) memcpy((uint8_t*)lr.bits + y * lr.pitch, &px[(size_t)y * fw], fw * 4);
                call(surf, 14);
            }
            call(dev, 43, (DWORD)0, (const void*)nullptr, (DWORD)1, (DWORD)0xFF000000, 1.0f, (DWORD)0);
            if (call(dev, 18, (UINT)0, (UINT)0, (DWORD)0, &bb) >= 0 && bb) { call(dev, 34, surf, (const RECT*)nullptr, bb, (const RECT*)&to, (DWORD)2 /* LINEAR */); drop(bb); }
            const HRESULT hr = call(dev, 17, (const RECT*)nullptr, (const RECT*)nullptr, (HWND)nullptr, (const void*)nullptr);
            if (hr >= 0) return;
            Log("[Films] Direct3D 9 stopped (0x%08X) - GDI from here", (unsigned)hr);
            close();
        }
        HDC dc = GetDC(wnd);
        if (!dc) return;
        BITMAPINFO bi = {}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = fw; bi.bmiHeader.biHeight = -fh; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
        SetStretchBltMode(dc, COLORONCOLOR);
        StretchDIBits(dc, to.left, to.top, to.right - to.left, to.bottom - to.top, 0, 0, fw, fh, px.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
        PatBlt(dc, 0, 0, to.left, H, BLACKNESS); PatBlt(dc, to.right, 0, W - to.right, H, BLACKNESS);
        PatBlt(dc, 0, 0, W, to.top, BLACKNESS); PatBlt(dc, 0, to.bottom, W, H - to.bottom, BLACKNESS);
        ReleaseDC(wnd, dc);
    }
};
// the sound, and the clock the picture follows
struct FilmSound
{
    typedef UINT (WINAPI* Open_t)(HWAVEOUT*, UINT, const WAVEFORMATEX*, DWORD_PTR, DWORD_PTR, DWORD);
    typedef UINT (WINAPI* Hdr_t)(HWAVEOUT, WAVEHDR*, UINT);
    typedef UINT (WINAPI* Pos_t)(HWAVEOUT, MMTIME*, UINT);
    typedef UINT (WINAPI* One_t)(HWAVEOUT);
    HWAVEOUT h = nullptr; Hdr_t prep = nullptr, unprep = nullptr, write = nullptr; Pos_t pos = nullptr; One_t reset = nullptr, shut = nullptr;
    struct Buf { WAVEHDR hdr; std::vector<int16_t> d; };
    std::vector<Buf*> q; int64_t queued = 0; int rate = 0, ch = 0; LARGE_INTEGER f = {}, t0 = {}; double lastT = 0, base = 0; bool clockSound = false;
    LARGE_INTEGER moved = {};
    double qpc() { LARGE_INTEGER n; QueryPerformanceCounter(&n); return (double)(n.QuadPart - t0.QuadPart) / f.QuadPart; }
    void start(int r, int c)
    {
        QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0); moved = t0;
        rate = r; ch = c;
        HMODULE m = r ? LoadLibraryA("winmm.dll") : nullptr;
        if (!m) return;
        Open_t open = (Open_t)(void*)GetProcAddress(m, "waveOutOpen");
        prep = (Hdr_t)(void*)GetProcAddress(m, "waveOutPrepareHeader"); unprep = (Hdr_t)(void*)GetProcAddress(m, "waveOutUnprepareHeader"); write = (Hdr_t)(void*)GetProcAddress(m, "waveOutWrite");
        pos = (Pos_t)(void*)GetProcAddress(m, "waveOutGetPosition"); reset = (One_t)(void*)GetProcAddress(m, "waveOutReset"); shut = (One_t)(void*)GetProcAddress(m, "waveOutClose");
        WAVEFORMATEX wf = {}; wf.wFormatTag = WAVE_FORMAT_PCM; wf.nChannels = (WORD)c; wf.nSamplesPerSec = r; wf.wBitsPerSample = 16; wf.nBlockAlign = (WORD)(2 * c); wf.nAvgBytesPerSec = r * 2 * c;
        if (!open || !prep || !unprep || !write || !pos || !reset || !shut || open(&h, WAVE_MAPPER, &wf, 0, 0, 0) != 0) h = nullptr;
        clockSound = h != nullptr;
    }
    void add(std::vector<int16_t>& d)
    {
        queued += (int64_t)d.size() / (ch ? ch : 1);
        if (!h || d.empty()) return;
        Buf* b = new Buf; memset(&b->hdr, 0, sizeof b->hdr); b->d.swap(d); b->hdr.lpData = (LPSTR)b->d.data(); b->hdr.dwBufferLength = (DWORD)(b->d.size() * 2);
        if (prep(h, &b->hdr, sizeof b->hdr) != 0 || write(h, &b->hdr, sizeof b->hdr) != 0) { delete b; return; }
        q.push_back(b);
        while (!q.empty() && q.front()->hdr.dwFlags & WHDR_DONE) { unprep(h, &q.front()->hdr, sizeof(WAVEHDR)); delete q.front(); q.erase(q.begin()); }
    }
    double now()
    {
        if (!clockSound) return base + qpc();
        MMTIME mt = {}; mt.wType = TIME_SAMPLES;
        LARGE_INTEGER n; QueryPerformanceCounter(&n);
        double t = lastT;
        if (pos(h, &mt, sizeof mt) == 0) t = mt.wType == TIME_SAMPLES ? (double)mt.u.sample / rate : mt.wType == TIME_BYTES ? (double)mt.u.cb / (rate * 2 * ch) : lastT;
        if (t > lastT) { lastT = t; moved = n; }
        else if ((double)(n.QuadPart - moved.QuadPart) / f.QuadPart > 0.6) { clockSound = false; base = lastT - qpc(); }   // the sound is over or its device is gone
        return lastT;
    }
    void close() { if (h) { reset(h); for (Buf* b : q) { unprep(h, &b->hdr, sizeof(WAVEHDR)); delete b; } q.clear(); shut(h); h = nullptr; } }
};
static bool FilmPad(bool& down)                                 // A, B or Start on an Xbox pad
{
    XiLoad();
    bool d = false; XiState st;
    static int idx = 0; if (g_xiGet) { if (g_xiGet((DWORD)idx, &st) == 0) d = (st.buttons & (0x1000 | 0x2000 | 0x10)) != 0; else { static DWORD t = 0; if (GetTickCount() - t > 700) { t = GetTickCount(); idx = (idx + 1) & 3; } } }
    const bool hit = d && !down; down = d;
    return hit;
}
static bool PlayFilm(const char* file)
{
    HANDLE f = CreateFileA(file, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) { Log("[Films] %s isn't there", file); return false; }
    const DWORD size = GetFileSize(f, nullptr);
    HANDLE map = CreateFileMappingA(f, nullptr, PAGE_READONLY, 0, 0, nullptr);
    const uint8_t* d = map ? (const uint8_t*)MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0) : nullptr;
    bink::File bf; bool played = false; const char* why = "over";
    if (!d || !bf.open(d, size) || bf.alpha) Log("[Films] %s: not a film the mod can play", file);
    else
    {
        static bool cls = false;
        if (!cls) { WNDCLASSA wc = {}; wc.lpfnWndProc = FilmProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = "C4WSFilm"; wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH); cls = RegisterClassA(&wc) != 0; }
        RECT rc = {}; HWND own = g_gameWnd, w = nullptr;
        if (own && IsWindow(own) && IsWindowVisible(own) && !IsIconic(own) && GetClientRect(own, &rc) && rc.right >= 320 && rc.bottom >= 240)
            w = CreateWindowExA(0, "C4WSFilm", "", WS_CHILD | WS_VISIBLE, 0, 0, rc.right, rc.bottom, own, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!w)
        {
            rc.right = GetSystemMetrics(SM_CXSCREEN); rc.bottom = GetSystemMetrics(SM_CYSCREEN);
            w = CreateWindowExA(WS_EX_TOPMOST, "C4WSFilm", "Comanche 4", WS_POPUP | WS_VISIBLE, 0, 0, rc.right, rc.bottom, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            if (w) SetForegroundWindow(w);
        }
        Log("[Films] %s: %dx%d, %.2f fps, %d frames, sound %d Hz %d channels%s, window %s", file, bf.w, bf.h, bf.fps, bf.frames, bf.rate, bf.ch, bf.dct ? " (kind not supported: silent)" : "", !w ? "failed" : GetParent(w) ? "in the game's" : "of its own");
        if (w)
        {
            SetCursor(nullptr);
            FilmScreen scr; scr.open(w, rc.right, rc.bottom, bf.w, bf.h);
            bink::Video vid; vid.init(bf.w, bf.h, bf.ver, bf.alpha);
            bink::Audio aud; const bool sound = bf.tracks > 0 && bf.rate >= 8000 && !bf.dct;
            if (sound) aud.init(bf.rate, bf.ch, bf.ver);
            FilmSound snd; snd.start(sound ? bf.rate : 0, sound ? bf.ch : 0);
            int af = 0, vf = -1, drawn = 0, broken = 0; bool pad = true, stop = false; const DWORD t0 = GetTickCount();
            std::vector<int16_t> pcm;
            while (!stop)
            {
                double t = snd.now();
                // one second of sound ahead
                while (sound && af < bf.frames && (double)snd.queued / bf.rate < t + 1.0)
                {
                    const uint8_t *a, *v; size_t an, vn; pcm.clear();
                    if (bf.frame(af++, a, an, v, vn) && an && !aud.packet(a, an, pcm)) ++broken;
                    snd.add(pcm);
                }
                int want = (int)(t * bf.fps); 
                if (want >= bf.frames) break;
                if (want > vf)
                {
                    while (vf < want) { const uint8_t *a, *v; size_t an, vn; ++vf; if (!bf.frame(vf, a, an, v, vn) || !vid.frame(v, vn)) ++broken; }
                    scr.convert(vid); scr.show(); ++drawn;
                }
                MSG m;
                while (PeekMessageA(&m, nullptr, 0, 0, PM_REMOVE))
                {
                    if (m.message == WM_QUIT) { PostQuitMessage((int)m.wParam); stop = true; why = "the game is closing"; break; }
                    const bool early = GetTickCount() - t0 < 300;       // the click that started it
                    if (m.message == WM_KEYDOWN && !(m.lParam & 0x40000000) && (m.wParam == VK_ESCAPE || m.wParam == VK_RETURN || m.wParam == VK_SPACE) && !early) { stop = true; why = "skipped"; }
                    if (m.message == WM_LBUTTONDOWN && !early) { stop = true; why = "skipped"; }
                    if (m.message == WM_KEYDOWN || m.message == WM_KEYUP || m.message == WM_CHAR || (m.message >= WM_MOUSEFIRST && m.message <= WM_MOUSELAST)) continue;   // not for the game
                    if (m.message == WM_SYSKEYDOWN && m.wParam == VK_F4) { stop = true; why = "closed"; }
                    TranslateMessage(&m); DispatchMessageA(&m);
                }
                DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid);
                if (FilmPad(pad) && pid == GetCurrentProcessId() && GetTickCount() - t0 > 300) { stop = true; why = "skipped"; }
                Sleep(2);
            }
            snd.close(); scr.close();
            DestroyWindow(w);
            // the key or button that ended it isn't for the menus
            for (DWORD e = GetTickCount(); GetTickCount() - e < 1500; Sleep(5))
            {
                MSG m; while (PeekMessageA(&m, nullptr, WM_KEYFIRST, WM_KEYLAST, PM_REMOVE)) {}
                while (PeekMessageA(&m, nullptr, WM_MOUSEFIRST, WM_MOUSELAST, PM_REMOVE)) {}
                FilmPad(pad);
                if (!pad && !((GetAsyncKeyState(VK_ESCAPE) | GetAsyncKeyState(VK_RETURN) | GetAsyncKeyState(VK_SPACE) | GetAsyncKeyState(VK_LBUTTON)) & 0x8000)) break;
            }
            Log("[Films] %s: %s after %.1f s, %d of %d frames shown%s", file, why, (GetTickCount() - t0) / 1000.0, drawn, vf + 1, broken ? " (some were broken)" : "");
            played = true;
        }
    }
    if (d) UnmapViewOfFile(d);
    if (map) CloseHandle(map);
    CloseHandle(f);
    return played;
}
static const char* FileOf(const char* p) { const char* b = p; for (; *p; ++p) if (*p == '\\' || *p == '/') b = p + 1; return b; }
static HFILE WINAPI HookedOpenFile(LPCSTR name, LPOFSTRUCT of, UINT style)
{
    HFILE r = g_realOpenFile(name, of, style);
    if (name && (style & OF_EXIST) && _stricmp(FileOf(name), "binkplay.exe") == 0)
    {
        g_filmOurs = r == HFILE_ERROR;
        if (g_filmOurs) return 1;                               // anything but "not found"
    }
    return r;
}
static BOOL WINAPI HookedCreateProc(LPCSTR app, LPSTR cmd, LPSECURITY_ATTRIBUTES a, LPSECURITY_ATTRIBUTES b, BOOL inh, DWORD fl, LPVOID env, LPCSTR dir, LPSTARTUPINFOA si, LPPROCESS_INFORMATION pi)
{
    if (!app && cmd && g_filmOurs && _strnicmp(cmd, "binkplay.exe", 12) == 0)
    {
        g_filmOurs = false;
        std::string s(cmd + 12);
        const size_t e = s.find(" /"); if (e != std::string::npos) s.resize(e);
        while (!s.empty() && s[0] == ' ') s.erase(0, 1);
        while (!s.empty() && s.back() == ' ') s.pop_back();
        PlayFilm(s.c_str());
        SetLastError(ERROR_FILE_NOT_FOUND);
        return FALSE;
    }
    return g_realCreateProc(app, cmd, a, b, inh, fl, env, dir, si, pi);
}
static bool HookImportByScan(const char* dll, const char* func, void* hook, void** real)     // the import slot, wherever it is
{
    HMODULE m = GetModuleHandleA(dll);
    const uintptr_t target = m ? (uintptr_t)GetProcAddress(m, func) : 0;
    if (!target) return false;
    for (uintptr_t va = 0x00554000; va < 0x0055A000; va += 4)
    {
        const uintptr_t p = VaToLive(va);
        if (!p || !Readable((void*)p, 4) || *(uintptr_t*)p != target) continue;
        *real = (void*)target;
        const uintptr_t h = (uintptr_t)hook;
        return WriteMem(p, &h, sizeof h);
    }
    return false;
}
static void InstallFilms()
{
    if (!IniInt(L"Display", L"PlayFilms", 1)) { Log("[Films] off"); return; }
    const bool a = HookImportByScan("kernel32.dll", "CreateProcessA", (void*)&HookedCreateProc, (void**)&g_realCreateProc);
    const bool b = a && HookImportByScan("kernel32.dll", "OpenFile", (void*)&HookedOpenFile, (void**)&g_realOpenFile);
    Log("[Films] the intro and the victory film are played by the mod: %s", b ? "ok" : a ? "OpenFile not found - skipped" : "CreateProcessA not found - skipped");
}

// ---------------------------------------------------------------------------
// Startup
// ---------------------------------------------------------------------------
static void Setup()
{
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(g_self, path, MAX_PATH);
    std::wstring base = path;
    size_t dot = base.find_last_of(L'.');
    if (dot != std::wstring::npos) base = base.substr(0, dot);
    g_iniPath = base + L".ini";
    {
        std::wstring dir = path;
        size_t sl = dir.find_last_of(L"\\/");
        std::wstring modDir = sl == std::wstring::npos ? std::wstring() : dir.substr(0, sl + 1);
        g_artDir = modDir + L"art\\";
        g_fontsDir = modDir + L"fonts\\";
    }
    g_log = _wfopen((base + L".log").c_str(), L"w");

    g_base = (uintptr_t)GetModuleHandleW(nullptr);
    auto nt = (IMAGE_NT_HEADERS*)(g_base + ((IMAGE_DOS_HEADER*)g_base)->e_lfanew);
    g_prefBase  = nt->OptionalHeader.ImageBase;
    g_imageSize = nt->OptionalHeader.SizeOfImage;

    wchar_t exePath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    Log("C4Widescreen " C4WS_VERSION);
    Log("Game exe : %s", Narrow(exePath).c_str());
    Log("Exe build: TimeDateStamp=0x%08X  SizeOfImage=0x%08X", nt->FileHeader.TimeDateStamp, g_imageSize);

    // Report real pixels to the game (and get them from Windows) even with display scaling,
    // otherwise Windows 10/11 bitmap-stretches the window and it looks blurry.
    if (IniInt(L"Display", L"DPIAware", 1))
        Log("DPI aware: %s", SetProcessDPIAware() ? "yes" : "failed");

    g_resX = IniInt(L"Main", L"ResX", 0);
    g_resY = IniInt(L"Main", L"ResY", 0);
    if (g_resX <= 0 || g_resY <= 0)
    {
        DEVMODEW dm = {};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm))
        {
            g_resX = (int)dm.dmPelsWidth;
            g_resY = (int)dm.dmPelsHeight;
        }
        else { g_resX = 1920; g_resY = 1080; }
    }
    g_aspect = (double)g_resX / (double)g_resY;
    Log("Target   : %dx%d (aspect %.4f)", g_resX, g_resY, g_aspect);
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_self = module;
        DisableThreadLibraryCalls(module);
        InitializeCriticalSection(&g_lock);
        Setup();
        LoadPatches();
        InstallFilms();
        SetupBorderless();   // data flags + MoveWindow import: safe to do right away

        // Code already decrypted? (e.g. a DRM-free exe, or a loader that runs late)
        InstallTrigger();   // also needed for anisotropic filtering (Direct3D device hooks)
        if (CodeReady())
            ApplyEverything("code already readable at load");
        else
        {
            // Backup in case the hook is never called (e.g. the DRM re-resolves imports):
            // watch for the decrypted code. Whichever comes first applies the patches once.
            HANDLE t = CreateThread(nullptr, 0, WaitThread, nullptr, 0, nullptr);
            if (t) CloseHandle(t);
        }
    }
    return TRUE;
}
