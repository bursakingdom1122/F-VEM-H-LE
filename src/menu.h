#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

// Pure menu model: no Windows, no game access. Items bind to variables owned by the caller,
// so every change takes effect on the next frame.
enum class Nav { Up, Down, Left, Right, Enter };

struct MenuItem {
    enum class Kind { Header, Toggle, Slider, Action } kind = Kind::Header;
    std::string label;
    bool* b = nullptr;
    float* f = nullptr;
    float lo = 0, hi = 0, step = 0;
    int decimals = 1;
    std::function<void()> action;
};

class Menu {
public:
    bool open = false;

    void Header(std::string label) { Push({MenuItem::Kind::Header, std::move(label)}); }
    void Toggle(std::string label, bool* b) {
        MenuItem m{MenuItem::Kind::Toggle, std::move(label)};
        m.b = b;
        Push(std::move(m));
    }
    void Slider(std::string label, float* f, float lo, float hi, float step, int decimals = 1) {
        MenuItem m{MenuItem::Kind::Slider, std::move(label)};
        m.f = f; m.lo = lo; m.hi = hi; m.step = step; m.decimals = decimals;
        Push(std::move(m));
    }
    void Action(std::string label, std::function<void()> fn) {
        MenuItem m{MenuItem::Kind::Action, std::move(label)};
        m.action = std::move(fn);
        Push(std::move(m));
    }

    const std::vector<MenuItem>& Items() const { return items_; }
    int Selected() const { return sel_; }

    void Handle(Nav n) {
        if (items_.empty()) return;
        if (n == Nav::Up || n == Nav::Down) { Move(n == Nav::Down ? 1 : -1); return; }
        MenuItem& it = items_[static_cast<std::size_t>(sel_)];
        switch (it.kind) {
            case MenuItem::Kind::Toggle:
                if (it.b) *it.b = !*it.b;
                break;
            case MenuItem::Kind::Slider:
                if (it.f && n != Nav::Enter) {
                    const float scale = std::pow(10.0f, static_cast<float>(it.decimals));
                    float v = *it.f + (n == Nav::Right ? it.step : -it.step);
                    v = std::round(v * scale) / scale;
                    *it.f = std::clamp(v, it.lo, it.hi);
                }
                break;
            case MenuItem::Kind::Action:
                if (n == Nav::Enter && it.action) it.action();
                break;
            case MenuItem::Kind::Header:
                break;
        }
    }

    static std::string ValueText(const MenuItem& it) {
        char buf[32];
        switch (it.kind) {
            case MenuItem::Kind::Toggle: return (it.b && *it.b) ? "ON" : "OFF";
            case MenuItem::Kind::Slider:
                std::snprintf(buf, sizeof buf, "%.*f", it.decimals, it.f ? static_cast<double>(*it.f) : 0.0);
                return buf;
            default: return "";
        }
    }

private:
    void Push(MenuItem m) {
        items_.push_back(std::move(m));
        if (sel_ < 0 && items_.back().kind != MenuItem::Kind::Header) sel_ = static_cast<int>(items_.size()) - 1;
    }
    void Move(int dir) {
        const int n = static_cast<int>(items_.size());
        for (int i = 0, s = sel_; i < n; ++i) {
            s = (s + dir + n) % n;
            if (items_[static_cast<std::size_t>(s)].kind != MenuItem::Kind::Header) { sel_ = s; return; }
        }
    }
    std::vector<MenuItem> items_;
    int sel_ = -1;
};
