#pragma once
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "w2s.h"

// One [build_NNNN] section. Global values (world, replay_interface, viewport) are RVAs
// from the module base; everything else is a byte offset. All values come from the
// user-supplied headers; nothing here has a default.
struct BuildOffsets {
    std::uint64_t world = 0, replayInterface = 0, viewport = 0;
    std::uint64_t localPed = 0, visualPos = 0, health = 0, maxHealth = 0, playerInfo = 0;
    std::uint64_t pedInterface = 0, pedList = 0, pedCount = 0, viewMatrix = 0;
    std::uint64_t velocity = 0, currentVehicle = 0, handlingData = 0, acceleration = 0, brakeForce = 0, tractionCurveMax = 0;
};

struct Config {
    std::string buildNote, processName, moduleName;
    std::optional<std::uint64_t> expectedModuleSize;
    std::uint32_t build = 0;  // 0 = not set in config
    MatrixLayout layout = MatrixLayout::ColumnVector;
    bool layoutSet = false;
    bool viewportDeref = true;
    bool playersOnly = false;
    std::optional<std::uint64_t> pedListStride;
    std::optional<bool> pedListDeref;
    std::uint32_t maxEntities = 256;
    float boxHeight = 1.8f, boxWidthRatio = 0.45f;

    // Feature tuning. All UNCALIBRATED; 0 or 1.0 means "off" where noted.
    float semiGodThreshold = 0.5f;  // fraction of max health below which semi-god refills
    float speedTarget = 0.0f;       // horizontal on-foot speed to hold while moving; 0 = unset
    float vehAccel = 1.0f, vehBrake = 1.0f, vehTraction = 1.0f;  // handling multipliers, 1.0 = unchanged
    float aimFovPx = 150.0f, aimSmooth = 5.0f, aimMaxDist = 200.0f, aimHeight = 0.9f;
    std::uint32_t aimKey = 0x02;    // virtual-key code, 0x02 = right mouse button

    // raw per-build sections: "build_3889" -> key -> value
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> sections;
};

namespace cfg_detail {
inline std::string Trim(std::string s) {
    auto sp = [](unsigned char c) { return std::isspace(c) != 0; };
    while (!s.empty() && sp(static_cast<unsigned char>(s.back()))) s.pop_back();
    std::size_t i = 0;
    while (i < s.size() && sp(static_cast<unsigned char>(s[i]))) ++i;
    return s.substr(i);
}
inline std::string Lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}
inline bool ParseU64(const std::string& t, std::uint64_t& out) {
    if (t.empty() || t[0] == '-') return false;
    char* end = nullptr;
    errno = 0;
    const unsigned long long v = std::strtoull(t.c_str(), &end, 0);
    if (errno != 0 || end == t.c_str() || *end != '\0') return false;
    out = v;
    return true;
}
inline bool ParseFloat(const std::string& t, float& out) {
    if (t.empty()) return false;
    char* end = nullptr;
    errno = 0;
    const float v = std::strtof(t.c_str(), &end);
    if (errno != 0 || end == t.c_str() || *end != '\0' || !std::isfinite(v)) return false;
    out = v;
    return true;
}
inline bool ParseBool(const std::string& t, bool& out) {
    const std::string l = Lower(t);
    if (l == "true" || l == "1") { out = true; return true; }
    if (l == "false" || l == "0") { out = false; return true; }
    return false;
}
}  // namespace cfg_detail

// Pure: parses the whole file. Does not touch the process.
inline bool LoadConfig(const std::string& path, Config& cfg, std::string& err) {
    using namespace cfg_detail;
    std::ifstream f(path);
    if (!f) { err = "cannot open " + path; return false; }

    std::string section = "global", line;
    int ln = 0;
    while (std::getline(f, line)) {
        ++ln;
        const auto c = line.find_first_of(";#");
        if (c != std::string::npos) line.erase(c);
        line = Trim(line);
        if (line.empty()) continue;
        if (line.front() == '[') {
            if (line.back() != ']') { err = "line " + std::to_string(ln) + ": bad section header"; return false; }
            section = Lower(Trim(line.substr(1, line.size() - 2)));
            continue;
        }
        const auto eq = line.find('=');
        if (eq == std::string::npos) { err = "line " + std::to_string(ln) + ": expected key = value"; return false; }
        cfg.sections[section][Lower(Trim(line.substr(0, eq)))] = Trim(line.substr(eq + 1));
    }

    auto& g = cfg.sections["global"];
    auto get = [&](const char* k) -> std::string {
        auto it = g.find(k);
        return it == g.end() ? std::string() : it->second;
    };
    cfg.buildNote = get("build_note");
    cfg.processName = get("process_name");
    cfg.moduleName = get("module_name");

    auto u64 = [&](const char* k, std::optional<std::uint64_t>& dst) {
        const std::string s = get(k);
        if (s.empty()) return true;
        std::uint64_t v;
        if (!ParseU64(s, v)) { err = std::string("bad number for ") + k + ": " + s; return false; }
        dst = v;
        return true;
    };
    std::optional<std::uint64_t> build, maxEnt;
    if (!u64("expected_module_size", cfg.expectedModuleSize) || !u64("build", build) ||
        !u64("ped_list_stride", cfg.pedListStride) || !u64("max_entities", maxEnt))
        return false;
    if (build) {
        if (*build == 0 || *build > 99999) { err = "build out of range"; return false; }
        cfg.build = static_cast<std::uint32_t>(*build);
    }
    if (cfg.pedListStride && (*cfg.pedListStride < 8 || *cfg.pedListStride > 256)) { err = "ped_list_stride must be 8..256"; return false; }
    if (maxEnt) {
        if (*maxEnt == 0 || *maxEnt > 4096) { err = "max_entities must be 1..4096"; return false; }
        cfg.maxEntities = static_cast<std::uint32_t>(*maxEnt);
    }

    const std::string lay = get("matrix_layout");
    if (lay == "column_vector") { cfg.layout = MatrixLayout::ColumnVector; cfg.layoutSet = true; }
    else if (lay == "row_vector") { cfg.layout = MatrixLayout::RowVector; cfg.layoutSet = true; }
    else if (!lay.empty()) { err = "matrix_layout must be column_vector or row_vector"; return false; }

    auto boolKey = [&](const char* k, bool& dst) {
        const std::string s = get(k);
        if (s.empty()) return true;
        if (!ParseBool(s, dst)) { err = std::string(k) + " must be true or false"; return false; }
        return true;
    };
    if (!boolKey("viewport_deref", cfg.viewportDeref) || !boolKey("players_only", cfg.playersOnly)) return false;
    {
        const std::string s = get("ped_list_deref");
        if (!s.empty()) {
            bool b;
            if (!ParseBool(s, b)) { err = "ped_list_deref must be true or false"; return false; }
            cfg.pedListDeref = b;
        }
    }
    auto flt = [&](const char* k, float& dst, float lo, float hi) {
        const std::string s = get(k);
        if (s.empty()) return true;
        float v;
        if (!ParseFloat(s, v) || v < lo || v > hi) { err = std::string("bad value for ") + k; return false; }
        dst = v;
        return true;
    };
    if (!flt("semi_god_threshold", cfg.semiGodThreshold, 0.01f, 0.99f) || !flt("speed_target", cfg.speedTarget, 0.0f, 200.0f) ||
        !flt("vehicle_accel_mult", cfg.vehAccel, 0.0f, 100.0f) || !flt("vehicle_brake_mult", cfg.vehBrake, 0.0f, 100.0f) ||
        !flt("vehicle_traction_mult", cfg.vehTraction, 0.0f, 100.0f) || !flt("aim_fov_px", cfg.aimFovPx, 1.0f, 4000.0f) ||
        !flt("aim_smooth", cfg.aimSmooth, 1.0f, 100.0f) || !flt("aim_max_dist", cfg.aimMaxDist, 1.0f, 10000.0f) ||
        !flt("aim_height", cfg.aimHeight, 0.0f, 1.5f))
        return false;
    {
        std::optional<std::uint64_t> k;
        if (!u64("aim_key", k)) return false;
        if (k) { if (*k == 0 || *k > 0xFE) { err = "aim_key must be a virtual-key code 1..0xFE"; return false; } cfg.aimKey = static_cast<std::uint32_t>(*k); }
    }
    const std::string bh = get("box_height"), bw = get("box_width_ratio");
    if (!bh.empty() && (!ParseFloat(bh, cfg.boxHeight) || cfg.boxHeight <= 0)) { err = "bad box_height"; return false; }
    if (!bw.empty() && (!ParseFloat(bw, cfg.boxWidthRatio) || cfg.boxWidthRatio <= 0)) { err = "bad box_width_ratio"; return false; }
    return true;
}

// Pure: "FiveM_b3258_GTAProcess.exe" -> 3258. Returns 0 when the name has no _b<digits>_ part.
inline std::uint32_t BuildFromProcessName(const std::string& name) {
    for (std::size_t i = 0; i + 2 < name.size(); ++i) {
        if (name[i] != '_' || (name[i + 1] != 'b' && name[i + 1] != 'B')) continue;
        std::size_t j = i + 2;
        std::uint32_t v = 0;
        int digits = 0;
        while (j < name.size() && std::isdigit(static_cast<unsigned char>(name[j])) && digits < 6) {
            v = v * 10 + static_cast<std::uint32_t>(name[j] - '0');
            ++j; ++digits;
        }
        if (digits >= 3 && j < name.size() && name[j] == '_') return v;
    }
    return 0;
}

// Pure: fills `out` from [build_NNNN]. Every key is required.
inline bool LoadBuildOffsets(const Config& cfg, std::uint32_t build, BuildOffsets& out, std::string& err) {
    using namespace cfg_detail;
    const auto sec = cfg.sections.find("build_" + std::to_string(build));
    if (sec == cfg.sections.end()) {
        err = "no [build_" + std::to_string(build) + "] section in the config (the supplied headers cover 1604..3889)";
        return false;
    }
    auto need = [&](const char* k, std::uint64_t& dst) {
        auto it = sec->second.find(k);
        if (it == sec->second.end() || it->second.empty()) { err = "[build_" + std::to_string(build) + "] is missing " + k; return false; }
        if (!ParseU64(it->second, dst)) { err = std::string("bad number for ") + k + ": " + it->second; return false; }
        return true;
    };
    return need("world", out.world) && need("replay_interface", out.replayInterface) && need("viewport", out.viewport) &&
           need("local_ped", out.localPed) && need("visual_pos", out.visualPos) && need("health", out.health) &&
           need("max_health", out.maxHealth) && need("player_info", out.playerInfo) &&
           need("ped_interface", out.pedInterface) && need("ped_list", out.pedList) &&
           need("ped_count", out.pedCount) && need("view_matrix", out.viewMatrix) &&
           need("velocity", out.velocity) && need("current_vehicle", out.currentVehicle) &&
           need("handling_data", out.handlingData) && need("acceleration", out.acceleration) &&
           need("brake_force", out.brakeForce) && need("traction_curve_max", out.tractionCurveMax);
}
