#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "config.h"
#include "process.h"
#include "w2s.h"

// ---- pure helpers (no game access) ----------------------------------------

// Index of the point closest to `center` within `fovPx`, or -1.
inline int PickAimTarget(const std::vector<Vec2>& pts, Vec2 center, float fovPx) {
    int best = -1;
    float bestD = fovPx;
    for (std::size_t i = 0; i < pts.size(); ++i) {
        const float d = std::hypot(pts[i].x - center.x, pts[i].y - center.y);
        if (d <= bestD) { bestD = d; best = static_cast<int>(i); }
    }
    return best;
}

// Mouse delta in pixels for one step toward the target. smooth >= 1 (1 = snap).
// Always moves at least 1 px on an axis that is still off by 1 px or more, so it cannot stall.
inline void AimStep(Vec2 center, Vec2 target, float smooth, int& dx, int& dy) {
    auto step = [&](float d) {
        const float s = d / std::max(1.0f, smooth);
        if (std::fabs(d) < 1.0f) return 0;
        if (std::fabs(s) < 1.0f) return d > 0 ? 1 : -1;
        return static_cast<int>(std::lround(s));
    };
    dx = step(target.x - center.x);
    dy = step(target.y - center.y);
}

// ---- memory features ----------------------------------------------------------

class Features {
public:
    bool god = false, semiGod = false, speed = false, vehicle = false, aim = false;

    // Call once per frame while the game window is active. All writes are best-effort.
    void Tick(const Process& p, const Config& c, const BuildOffsets& o, std::uint64_t localPed) {
        if (localPed) {
            HealthTick(p, c, o, localPed);
            SpeedTick(p, c, o, localPed);
        }
        VehicleTick(p, c, o, localPed);
    }

    // Puts original handling values back (if the process is still readable) and forgets them.
    void RestoreVehicle(const Process& p, const BuildOffsets& o) {
        if (savedHandling_ && PlausiblePtr(savedHandling_)) {
            p.Write(savedHandling_ + o.acceleration, orig_[0]);
            p.Write(savedHandling_ + o.brakeForce, orig_[1]);
            p.Write(savedHandling_ + o.tractionCurveMax, orig_[2]);
        }
        savedHandling_ = 0;
    }

private:
    static bool Good(float f) { return std::isfinite(f) && f > 0.0f && f < 1.0e6f; }

    void HealthTick(const Process& p, const Config& c, const BuildOffsets& o, std::uint64_t ped) {
        if (!god && !semiGod) return;
        float hp = 0, mx = 0;
        if (!p.Read(ped + o.health, hp) || !p.Read(ped + o.maxHealth, mx) || !Good(mx) || !std::isfinite(hp)) return;
        if (hp <= 0.0f) return;  // do not touch dead peds
        const bool refill = god ? hp < mx : hp < mx * c.semiGodThreshold;
        if (refill) p.Write(ped + o.health, mx);
    }

    // Holds a fixed horizontal speed while the ped is already moving. Absolute target, so it cannot compound.
    void SpeedTick(const Process& p, const Config& c, const BuildOffsets& o, std::uint64_t ped) {
        if (!speed || !(c.speedTarget > 0.0f)) return;
        float v[3];
        if (!p.Read(ped + o.velocity, v, sizeof v)) return;
        for (float f : v) if (!std::isfinite(f) || std::fabs(f) > 1.0e4f) return;
        const float s = std::hypot(v[0], v[1]);
        if (s < 0.5f) return;
        const float k = c.speedTarget / s;
        const float nv[2] = {v[0] * k, v[1] * k};
        p.Write(ped + o.velocity, nv, sizeof nv);  // writes x and y only, z untouched
    }

    void VehicleTick(const Process& p, const Config& c, const BuildOffsets& o, std::uint64_t ped) {
        if (!vehicle || !ped) { if (savedHandling_) RestoreVehicle(p, o); return; }
        std::uint64_t veh = 0, hd = 0;
        if (!ReadPtr(p, ped + o.currentVehicle, veh) || !ReadPtr(p, veh + o.handlingData, hd)) {
            if (savedHandling_) RestoreVehicle(p, o);
            return;
        }
        if (hd != savedHandling_) {
            if (savedHandling_) RestoreVehicle(p, o);
            float orig[3];
            if (!p.Read(hd + o.acceleration, orig[0]) || !p.Read(hd + o.brakeForce, orig[1]) ||
                !p.Read(hd + o.tractionCurveMax, orig[2]))
                return;
            for (float f : orig) if (!std::isfinite(f) || std::fabs(f) > 1.0e6f) return;
            std::copy(orig, orig + 3, orig_);
            savedHandling_ = hd;
        }
        p.Write(hd + o.acceleration, orig_[0] * c.vehAccel);
        p.Write(hd + o.brakeForce, orig_[1] * c.vehBrake);
        p.Write(hd + o.tractionCurveMax, orig_[2] * c.vehTraction);
    }

    std::uint64_t savedHandling_ = 0;
    float orig_[3]{};
};
