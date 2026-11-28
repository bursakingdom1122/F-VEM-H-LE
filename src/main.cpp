#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "config.h"
#include "gamefeatures.h"
#include "menu.h"
#include "overlay.h"
#include "process.h"
#include "w2s.h"

namespace {

constexpr std::uint32_t kHardMaxEntities = 4096;

struct PedSnap {
    Vec3 pos;
    float health = 0.0f, maxHealth = 0.0f;
    bool hasMax = false;
};
struct Frame {
    float vm[16]{};
    std::vector<PedSnap> peds;
    std::optional<Vec3> local;
    std::uint64_t localPed = 0;
};
struct Addrs {
    std::uint64_t localPed = 0, pedIface = 0, listField = 0, vm = 0;
    std::uint32_t rawCount = 0;
};

bool SaneVec(const Vec3& v) {
    auto ok = [](float f) { return std::isfinite(f) && std::fabs(f) < 1.0e6f; };
    return ok(v.x) && ok(v.y) && ok(v.z) && !(v.x == 0.0f && v.y == 0.0f && v.z == 0.0f);
}

// The global at base+rva holds a pointer; returns that pointer.
bool ReadGlobalPtr(const Process& p, std::uint64_t rva, std::uint64_t& out) {
    if (rva >= p.Size()) return false;
    return ReadPtr(p, p.Base() + rva, out);
}

bool ResolveBase(const Process& p, const BuildOffsets& o, bool viewportDeref, Addrs& a, std::string& why) {
    a = Addrs{};
    std::uint64_t world = 0, ri = 0;
    if (!ReadGlobalPtr(p, o.world, world)) { why = "world pointer unreadable"; return false; }
    ReadPtr(p, world + o.localPed, a.localPed);  // may be null (not in a session yet); not fatal

    if (!ReadGlobalPtr(p, o.replayInterface, ri)) { why = "replay interface pointer unreadable"; return false; }
    if (!ReadPtr(p, ri + o.pedInterface, a.pedIface)) { why = "ped interface pointer unreadable"; return false; }
    if (!p.Read(a.pedIface + o.pedCount, a.rawCount)) { why = "ped count unreadable"; return false; }
    a.listField = a.pedIface + o.pedList;

    if (viewportDeref) {
        std::uint64_t vp = 0;
        if (!ReadGlobalPtr(p, o.viewport, vp)) { why = "viewport pointer unreadable"; return false; }
        a.vm = vp + o.viewMatrix;
    } else {
        if (o.viewport >= p.Size()) { why = "viewport rva outside module"; return false; }
        a.vm = p.Base() + o.viewport + o.viewMatrix;
    }
    return true;
}

bool ReadPed(const Process& p, const BuildOffsets& o, std::uint64_t ep, PedSnap& e) {
    if (!PlausiblePtr(ep)) return false;
    if (!p.Read(ep + o.visualPos, e.pos) || !SaneVec(e.pos)) return false;
    float hp = 0;
    if (!p.Read(ep + o.health, hp) || !std::isfinite(hp) || hp <= 0.0f || hp > 1.0e6f) return false;
    e.health = hp;
    float mh = 0;
    if (p.Read(ep + o.maxHealth, mh) && std::isfinite(mh) && mh > 0.0f && mh <= 1.0e6f) { e.maxHealth = mh; e.hasMax = true; }
    return true;
}

bool ReadFrame(const Process& p, const Config& c, const BuildOffsets& o, bool playersOnly, Frame& f, std::string& why) {
    f.peds.clear();
    f.local.reset();
    f.localPed = 0;

    Addrs a;
    if (!ResolveBase(p, o, c.viewportDeref, a, why)) return false;
    if (!p.Read(a.vm, f.vm, sizeof f.vm)) { why = "view matrix unreadable"; return false; }
    for (float v : f.vm) if (!std::isfinite(v)) { why = "view matrix contains non-finite values"; return false; }

    f.localPed = a.localPed;
    if (a.localPed) {
        Vec3 lp;
        if (p.Read(a.localPed + o.visualPos, lp) && SaneVec(lp)) f.local = lp;
    }

    if (a.rawCount > kHardMaxEntities) { why = "ped count implausible: " + std::to_string(a.rawCount); return false; }
    const std::uint32_t count = std::min(a.rawCount, c.maxEntities);
    if (count == 0) return true;

    std::uint64_t arr = a.listField;
    if (*c.pedListDeref && !ReadPtr(p, a.listField, arr)) { why = "ped list pointer unreadable"; return false; }

    const std::uint64_t stride = *c.pedListStride;
    std::vector<std::uint8_t> block(static_cast<std::size_t>(count) * stride);
    if (!p.Read(arr, block.data(), block.size())) { why = "ped list unreadable"; return false; }

    for (std::uint32_t i = 0; i < count; ++i) {
        std::uint64_t ep = 0;
        std::memcpy(&ep, block.data() + static_cast<std::size_t>(i) * stride, sizeof ep);
        if (!PlausiblePtr(ep) || ep == a.localPed) continue;
        PedSnap e;
        if (!ReadPed(p, o, ep, e)) continue;
        if (playersOnly) {
            std::uint64_t pi = 0;
            if (!p.Read(ep + o.playerInfo, pi) || !PlausiblePtr(pi)) continue;
        }
        f.peds.push_back(e);
    }
    return true;
}

// Diagnostic: tries the structure assumptions that the headers do not settle and prints what looks plausible.
void RunProbe(const Process& p, const Config& c, const BuildOffsets& o) {
    Addrs a;
    std::string why;
    if (!ResolveBase(p, o, c.viewportDeref, a, why)) { std::printf("[probe] %s\n", why.c_str()); return; }
    std::printf("[probe] raw ped count = %u, ped interface = 0x%llX\n", a.rawCount, static_cast<unsigned long long>(a.pedIface));

    Vec3 lp;
    if (a.localPed && p.Read(a.localPed + o.visualPos, lp))
        std::printf("[probe] local ped 0x%llX  pos = %.2f %.2f %.2f\n", static_cast<unsigned long long>(a.localPed), lp.x, lp.y, lp.z);
    else
        std::printf("[probe] local ped not readable (are you in a session?)\n");

    for (int deref = 1; deref >= 0; --deref) {
        std::uint64_t vm = 0;
        if (deref) {
            std::uint64_t vp = 0;
            if (!ReadGlobalPtr(p, o.viewport, vp)) { std::printf("[probe] viewport deref=true: pointer unreadable\n"); continue; }
            vm = vp + o.viewMatrix;
        } else {
            vm = p.Base() + o.viewport + o.viewMatrix;
        }
        float m[16];
        if (!p.Read(vm, m, sizeof m)) { std::printf("[probe] viewport deref=%s: matrix unreadable\n", deref ? "true" : "false"); continue; }
        std::printf("[probe] viewport_deref=%s matrix:\n", deref ? "true" : "false");
        for (int r = 0; r < 4; ++r) std::printf("          % 10.4f % 10.4f % 10.4f % 10.4f\n", m[r * 4], m[r * 4 + 1], m[r * 4 + 2], m[r * 4 + 3]);
    }

    const std::uint32_t n = (a.rawCount > 0 && a.rawCount <= kHardMaxEntities) ? std::min<std::uint32_t>(a.rawCount, 256) : 128;
    std::printf("[probe] ped list candidates (first %u entries; 'good' = readable pos + health > 0):\n", n);
    for (std::uint64_t stride : {8ull, 16ull, 24ull, 32ull}) {
        for (int deref = 0; deref <= 1; ++deref) {
            std::uint64_t arr = a.listField;
            if (deref && !ReadPtr(p, a.listField, arr)) { std::printf("  stride=%-2llu deref=true : list pointer unreadable\n", static_cast<unsigned long long>(stride)); continue; }
            std::vector<std::uint8_t> block(static_cast<std::size_t>(n) * stride);
            if (!p.Read(arr, block.data(), block.size())) { std::printf("  stride=%-2llu deref=%-5s: list unreadable\n", static_cast<unsigned long long>(stride), deref ? "true" : "false"); continue; }
            int ptrs = 0, good = 0;
            for (std::uint32_t i = 0; i < n; ++i) {
                std::uint64_t ep = 0;
                std::memcpy(&ep, block.data() + static_cast<std::size_t>(i) * stride, sizeof ep);
                if (!PlausiblePtr(ep)) continue;
                ++ptrs;
                PedSnap e;
                if (ReadPed(p, o, ep, e)) ++good;
            }
            std::printf("  stride=%-2llu deref=%-5s: %d plausible pointers, %d good peds\n", static_cast<unsigned long long>(stride), deref ? "true" : "false", ptrs, good);
        }
    }
    std::printf("[probe] Set ped_list_stride / ped_list_deref to the combination with the most good peds,\n"
                "        where good is close to the number of plausible pointers.\n");
}

struct FindCtx { DWORD pid; HWND best; long long area; };
BOOL CALLBACK EnumCb(HWND h, LPARAM lp) {
    auto* c = reinterpret_cast<FindCtx*>(lp);
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != c->pid || !IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
    RECT r;
    if (!GetClientRect(h, &r)) return TRUE;
    const long long a = static_cast<long long>(r.right) * r.bottom;
    if (a > c->area) { c->area = a; c->best = h; }
    return TRUE;
}
HWND FindGameWindow(DWORD pid) {
    FindCtx c{pid, nullptr, 0};
    EnumWindows(EnumCb, reinterpret_cast<LPARAM>(&c));
    return c.area >= 100 * 100 ? c.best : nullptr;
}

bool KeyEdge(int vk, bool& prev) {
    const bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    const bool edge = down && !prev;
    prev = down;
    return edge;
}

// Edge detection with key repeat (first repeat after 400 ms, then every 70 ms) for menu navigation.
struct RepeatKey {
    bool down = false;
    std::chrono::steady_clock::time_point next{};
};
bool KeyRepeat(int vk, RepeatKey& k) {
    const bool d = (GetAsyncKeyState(vk) & 0x8000) != 0;
    const auto now = std::chrono::steady_clock::now();
    bool fire = false;
    if (d && !k.down) { fire = true; k.next = now + std::chrono::milliseconds(400); }
    else if (d && now >= k.next) { fire = true; k.next = now + std::chrono::milliseconds(70); }
    k.down = d;
    return fire;
}

void DrawMenu(Overlay& ov, const Menu& m, int x, int y) {
    constexpr int kW = 330, kRow = 18, kPad = 8, kTop = 28, kFoot = 22;
    const auto& items = m.Items();
    const int h = kTop + static_cast<int>(items.size()) * kRow + kFoot;
    ov.FillBox(x, y, kW, h, RGB(24, 24, 28));
    ov.Rect(x, y, kW, h, RGB(90, 90, 120));
    ov.Text(x + kPad, y + 7, "FIVEM TOOL", RGB(255, 255, 255), false);
    int cy = y + kTop;
    for (int i = 0; i < static_cast<int>(items.size()); ++i, cy += kRow) {
        const MenuItem& it = items[static_cast<std::size_t>(i)];
        if (it.kind == MenuItem::Kind::Header) {
            ov.FillBox(x + 2, cy, kW - 4, kRow, RGB(44, 44, 74));
            ov.Text(x + kPad, cy + 2, it.label, RGB(150, 190, 255), false);
            continue;
        }
        if (i == m.Selected()) ov.FillBox(x + 2, cy, kW - 4, kRow, RGB(70, 70, 110));
        ov.Text(x + kPad + 6, cy + 2, it.label, RGB(235, 235, 235), false);
        const std::string v = Menu::ValueText(it);
        COLORREF vc = RGB(255, 220, 120);
        if (it.kind == MenuItem::Kind::Toggle) vc = (it.b && *it.b) ? RGB(90, 255, 120) : RGB(255, 100, 100);
        if (!v.empty()) ov.Text(x + kW - 90, cy + 2, v, vc, false);
    }
    ov.Text(x + kPad, cy + 4, "Up/Down  Left/Right  Enter  Insert=close", RGB(150, 150, 160), false);
}

bool AttachAndValidate(Process& proc, const Config& cfg) {
    std::string err;
    if (!proc.Attach(cfg.processName, cfg.moduleName, err)) {
        std::printf("[attach] %s\n", err.c_str());
        return false;
    }
    std::printf("[attach] pid=%lu module base=0x%llX size=0x%llX\n", proc.Pid(),
                static_cast<unsigned long long>(proc.Base()), static_cast<unsigned long long>(proc.Size()));
    if (cfg.expectedModuleSize && *cfg.expectedModuleSize != proc.Size()) {
        std::printf("[attach] module size mismatch (config 0x%llX, actual 0x%llX): wrong build, refusing.\n",
                    static_cast<unsigned long long>(*cfg.expectedModuleSize), static_cast<unsigned long long>(proc.Size()));
        proc.Close();
        return false;
    }
    if (!cfg.expectedModuleSize)
        std::printf("[attach] expected_module_size is unset: the build is NOT validated. Set it to 0x%llX once you know this is the right build.\n",
                    static_cast<unsigned long long>(proc.Size()));
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    std::string path = "offsets.ini";
    bool probe = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--probe") == 0) probe = true;
        else path = argv[i];
    }

    Config cfg;
    std::string err;
    if (!LoadConfig(path, cfg, err)) { std::printf("config error: %s\n", err.c_str()); return 1; }
    if (!cfg.buildNote.empty()) std::printf("[config] %s\n", cfg.buildNote.c_str());
    if (cfg.processName.empty()) { std::printf("[config] process_name is not set.\n"); return 2; }

    std::uint32_t build = cfg.build ? cfg.build : BuildFromProcessName(cfg.processName);
    if (!build) {
        std::printf("[config] cannot tell the GTA build: set 'build' in the config (the process name has no _b<NNNN>_ part).\n");
        return 2;
    }
    BuildOffsets off;
    if (!LoadBuildOffsets(cfg, build, off, err)) { std::printf("[config] %s\n", err.c_str()); return 2; }
    std::printf("[config] using [build_%u]\n", build);
    std::printf("[config] derived (not stated in the headers): globals are RVAs from the module base and hold pointers; "
                "viewport_deref=%s; health/max health are floats; position is 3 floats at VisualPos.\n",
                cfg.viewportDeref ? "true" : "false");

    Process proc;
    if (probe) {
        if (!AttachAndValidate(proc, cfg)) return 3;
        RunProbe(proc, cfg, off);
        return 0;
    }
    if (!cfg.pedListStride || !cfg.pedListDeref) {
        std::printf("[config] ESP is DISABLED: ped_list_stride and ped_list_deref are not set (they are not in the headers).\n"
                    "         Start the game, join a session, run  fivem_esp.exe --probe  and copy the plausible combination.\n");
        return 2;
    }
    if (!cfg.layoutSet) std::printf("[config] matrix_layout unset: using column_vector UNVERIFIED. Press F9 in game if boxes land wrong.\n");

    Overlay ov;
    if (!ov.Create(err)) { std::printf("overlay error: %s\n", err.c_str()); return 3; }

    std::printf("Insert menu | F8 ESP | F7 players only | F9 flip matrix layout | F1 god | F2 semi-god | F3 speed | F4 vehicle | F5 aimbot | END quit\n");
    bool espOn = true, playersOnly = cfg.playersOnly;
    bool rowLayout = cfg.layout == MatrixLayout::RowVector;
    MatrixLayout layout = cfg.layout;
    Features feat;
    bool quit = false, prevVehicle = false, pIns = false;
    RepeatKey kUp, kDown, kLeft, kRight, kEnter;
    Menu menu;
    menu.Header("VISUALS");
    menu.Toggle("ESP", &espOn);
    menu.Toggle("Players only", &playersOnly);
    menu.Toggle("Row-vector matrix layout", &rowLayout);
    menu.Slider("Box height (uncalibrated)", &cfg.boxHeight, 0.5f, 3.0f, 0.05f, 2);
    menu.Slider("Box width ratio (uncalibrated)", &cfg.boxWidthRatio, 0.2f, 1.0f, 0.05f, 2);
    menu.Header("AIMBOT (hold aim_key)");
    menu.Toggle("Aimbot", &feat.aim);
    menu.Slider("FOV radius (px)", &cfg.aimFovPx, 10.0f, 1000.0f, 10.0f, 0);
    menu.Slider("Smoothing", &cfg.aimSmooth, 1.0f, 50.0f, 0.5f, 1);
    menu.Slider("Max distance (m)", &cfg.aimMaxDist, 10.0f, 1000.0f, 10.0f, 0);
    menu.Slider("Aim height", &cfg.aimHeight, 0.0f, 1.2f, 0.05f, 2);
    menu.Header("PLAYER");
    menu.Toggle("God mode", &feat.god);
    menu.Toggle("Semi-god", &feat.semiGod);
    menu.Slider("Semi-god threshold", &cfg.semiGodThreshold, 0.1f, 0.9f, 0.05f, 2);
    menu.Toggle("Speed", &feat.speed);
    menu.Slider("Speed target (m/s, 0 = off)", &cfg.speedTarget, 0.0f, 50.0f, 0.5f, 1);
    menu.Header("VEHICLE");
    menu.Toggle("Handling modifiers", &feat.vehicle);
    menu.Slider("Acceleration x", &cfg.vehAccel, 0.0f, 10.0f, 0.1f, 1);
    menu.Slider("Brake force x", &cfg.vehBrake, 0.0f, 10.0f, 0.1f, 1);
    menu.Slider("Traction x", &cfg.vehTraction, 0.0f, 10.0f, 0.1f, 1);
    menu.Header("MISC");
    menu.Action("Disable all features", [&] { feat.god = feat.semiGod = feat.speed = feat.vehicle = feat.aim = false; });
    menu.Action("Quit tool", [&] { quit = true; });
    bool pF8 = false, pF7 = false, pF9 = false, pEnd = false, pF1 = false, pF2 = false, pF3 = false, pF4 = false, pF5 = false;
    auto flip = [](bool& b, const char* name) { b = !b; std::printf("[feature] %s %s\n", name, b ? "ON" : "OFF"); };
    std::string lastWhy;
    Frame frame;
    HWND gameWnd = nullptr;

    while (true) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        const bool insEdge = KeyEdge(VK_INSERT, pIns);
        if (quit || KeyEdge(VK_END, pEnd)) break;
        if (KeyEdge(VK_F8, pF8)) espOn = !espOn;
        if (KeyEdge(VK_F7, pF7)) playersOnly = !playersOnly;
        if (KeyEdge(VK_F1, pF1)) flip(feat.god, "god mode");
        if (KeyEdge(VK_F2, pF2)) flip(feat.semiGod, "semi-god");
        if (KeyEdge(VK_F3, pF3)) {
            flip(feat.speed, "speed");
            if (feat.speed && !(cfg.speedTarget > 0.0f)) std::printf("[feature] speed_target is not set in the config: speed does nothing.\n");
        }
        if (KeyEdge(VK_F4, pF4)) {
            flip(feat.vehicle, "vehicle handling");
        }
        if (KeyEdge(VK_F5, pF5)) flip(feat.aim, "aimbot");
        if (KeyEdge(VK_F9, pF9)) {
            rowLayout = !rowLayout;
            std::printf("[layout] %s\n", rowLayout ? "row_vector" : "column_vector");
        }
        layout = rowLayout ? MatrixLayout::RowVector : MatrixLayout::ColumnVector;
        if (prevVehicle && !feat.vehicle && proc.Alive()) feat.RestoreVehicle(proc, off);
        prevVehicle = feat.vehicle;

        if (!proc.Alive()) {
            ov.Show(false);
            gameWnd = nullptr;
            if (!AttachAndValidate(proc, cfg)) { std::this_thread::sleep_for(std::chrono::seconds(1)); continue; }
        }
        if (!gameWnd || !IsWindow(gameWnd)) gameWnd = FindGameWindow(proc.Pid());
        if (!gameWnd) { ov.Show(false); std::this_thread::sleep_for(std::chrono::milliseconds(250)); continue; }

        const bool gameActive = (GetForegroundWindow() == gameWnd) && !IsIconic(gameWnd);
        if (!gameActive) {
            ov.Show(false);
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }
        if (insEdge) menu.open = !menu.open;
        if (menu.open) {
            if (KeyRepeat(VK_UP, kUp)) menu.Handle(Nav::Up);
            if (KeyRepeat(VK_DOWN, kDown)) menu.Handle(Nav::Down);
            if (KeyRepeat(VK_LEFT, kLeft)) menu.Handle(Nav::Left);
            if (KeyRepeat(VK_RIGHT, kRight)) menu.Handle(Nav::Right);
            if (KeyRepeat(VK_RETURN, kEnter)) menu.Handle(Nav::Enter);
        }

        RECT cr{};
        POINT origin{0, 0};
        if (!GetClientRect(gameWnd, &cr) || !ClientToScreen(gameWnd, &origin)) { std::this_thread::sleep_for(std::chrono::milliseconds(50)); continue; }
        RECT sr{origin.x, origin.y, origin.x + cr.right, origin.y + cr.bottom};
        if (!ov.Place(sr)) { std::this_thread::sleep_for(std::chrono::milliseconds(50)); continue; }
        ov.Show(espOn || feat.aim || menu.open);

        std::string why;
        if (!ReadFrame(proc, cfg, off, playersOnly, frame, why)) {
            if (why != lastWhy) { std::printf("[frame] %s\n", why.c_str()); lastWhy = why; }
            if (ov.Begin()) {
                ov.Text(10, 10, "ESP: " + why, RGB(255, 80, 80), false);
                if (menu.open) DrawMenu(ov, menu, 20, 40);
                ov.End();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }
        lastWhy.clear();

        feat.Tick(proc, cfg, off, frame.localPed);
        if (!espOn && !feat.aim && !menu.open) { std::this_thread::sleep_for(std::chrono::milliseconds(5)); continue; }

        if (!ov.Begin()) continue;
        const float W = static_cast<float>(ov.Width()), H = static_cast<float>(ov.Height());
        int drawn = 0;
        std::vector<Vec2> aimPts;
        for (const PedSnap& e : frame.peds) {
            Vec2 foot, head;
            Vec3 headPos = e.pos;
            headPos.z += cfg.boxHeight;
            if (!WorldToScreen(frame.vm, layout, e.pos, W, H, foot)) continue;
            if (!WorldToScreen(frame.vm, layout, headPos, W, H, head)) continue;
            if (feat.aim && frame.local) {
                const float ddx = e.pos.x - frame.local->x, ddy = e.pos.y - frame.local->y, ddz = e.pos.z - frame.local->z;
                if (std::sqrt(ddx * ddx + ddy * ddy + ddz * ddz) <= cfg.aimMaxDist) {
                    Vec2 ap;
                    Vec3 aimPos = e.pos;
                    aimPos.z += cfg.boxHeight * cfg.aimHeight;
                    if (WorldToScreen(frame.vm, layout, aimPos, W, H, ap)) aimPts.push_back(ap);
                }
            }
            if (!espOn) continue;
            const float bh = foot.y - head.y;
            if (bh < 2.0f || bh > H * 4.0f) continue;
            const float bw = bh * cfg.boxWidthRatio;
            const int x = static_cast<int>(foot.x - bw * 0.5f), y = static_cast<int>(head.y);
            ov.Rect(x, y, static_cast<int>(bw), static_cast<int>(bh), RGB(0, 255, 0));

            if (e.hasMax) {
                const float frac = std::clamp(e.health / e.maxHealth, 0.0f, 1.0f);
                const int barH = static_cast<int>(bh * frac);
                ov.FillBox(x - 6, y, 3, static_cast<int>(bh), RGB(40, 40, 40));
                ov.FillBox(x - 6, y + static_cast<int>(bh) - barH, 3, barH,
                           RGB(static_cast<int>(255 * (1 - frac)), static_cast<int>(255 * frac), 0));
            }
            std::string label;
            char buf[32];
            std::snprintf(buf, sizeof buf, "HP %.0f", e.health);
            label += buf;
            if (frame.local) {
                const float dx = e.pos.x - frame.local->x, dy = e.pos.y - frame.local->y, dz = e.pos.z - frame.local->z;
                std::snprintf(buf, sizeof buf, "  %.0f m", std::sqrt(dx * dx + dy * dy + dz * dz));
                label += buf;
            }
            ov.Text(static_cast<int>(foot.x), static_cast<int>(foot.y) + 2, label, RGB(255, 255, 255), true);
            ++drawn;
        }
        char hud[96];
        std::snprintf(hud, sizeof hud, "ESP on | %d / %zu | %s | %s", drawn, frame.peds.size(),
                      playersOnly ? "players" : "all peds", layout == MatrixLayout::ColumnVector ? "col" : "row");
        if (espOn) ov.Text(10, 10, hud, RGB(0, 255, 0), false);
        const Vec2 centre{W * 0.5f, H * 0.5f};
        if (feat.aim) {
            ov.Circle(static_cast<int>(centre.x), static_cast<int>(centre.y), static_cast<int>(cfg.aimFovPx), RGB(255, 255, 0));
            if ((GetAsyncKeyState(static_cast<int>(cfg.aimKey)) & 0x8000) != 0) {
                const int t = PickAimTarget(aimPts, centre, cfg.aimFovPx);
                int mdx = 0, mdy = 0;
                if (t >= 0) AimStep(centre, aimPts[static_cast<std::size_t>(t)], cfg.aimSmooth, mdx, mdy);
                if (mdx != 0 || mdy != 0) {
                    INPUT in{};
                    in.type = INPUT_MOUSE;
                    in.mi.dx = mdx;
                    in.mi.dy = mdy;
                    in.mi.dwFlags = MOUSEEVENTF_MOVE;
                    SendInput(1, &in, sizeof in);
                }
            }
        }
        if (menu.open) DrawMenu(ov, menu, 20, 40);
        ov.End();

        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (proc.Alive()) feat.RestoreVehicle(proc, off);
    return 0;
}
