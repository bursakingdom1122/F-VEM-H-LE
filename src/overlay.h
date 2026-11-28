#pragma once
#include <windows.h>

#include <string>

class Overlay {
public:
    static constexpr COLORREF kKey = RGB(255, 0, 255);  // transparent; never draw with this color

    Overlay() = default;
    Overlay(const Overlay&) = delete;
    Overlay& operator=(const Overlay&) = delete;
    ~Overlay() { Destroy(); }

    bool Create(std::string& err) {
        HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof wc;
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = inst;
        wc.lpszClassName = L"FivemEspOverlay";
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            err = "RegisterClassEx failed"; return false;
        }
        hwnd_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                wc.lpszClassName, L"", WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, inst, nullptr);
        if (!hwnd_) { err = "CreateWindowEx failed"; return false; }
        SetLayeredWindowAttributes(hwnd_, kKey, 0, LWA_COLORKEY);
        keyBrush_ = CreateSolidBrush(kKey);
        font_ = CreateFontW(14, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                            CLIP_DEFAULT_PRECIS, NONANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Consolas");
        return true;
    }

    void Show(bool show) {
        if (!hwnd_ || show == visible_) return;
        ShowWindow(hwnd_, show ? SW_SHOWNOACTIVATE : SW_HIDE);
        visible_ = show;
    }

    // Screen-space client rect of the game window. Recreates the back buffer on size change.
    bool Place(const RECT& r) {
        const int w = r.right - r.left, h = r.bottom - r.top;
        if (w <= 0 || h <= 0) return false;
        if (r.left != x_ || r.top != y_ || w != w_ || h != h_) {
            SetWindowPos(hwnd_, HWND_TOPMOST, r.left, r.top, w, h, SWP_NOACTIVATE);
            x_ = r.left; y_ = r.top;
        }
        if (w != w_ || h != h_) { w_ = w; h_ = h; ReleaseBuffer(); }
        return EnsureBuffer();
    }

    int Width() const { return w_; }
    int Height() const { return h_; }

    bool Begin() {
        if (!EnsureBuffer()) return false;
        RECT all{0, 0, w_, h_};
        FillRect(mem_, &all, keyBrush_);
        SetBkMode(mem_, TRANSPARENT);
        SelectObject(mem_, font_);
        return true;
    }
    void End() {
        HDC wdc = GetDC(hwnd_);
        if (wdc) { BitBlt(wdc, 0, 0, w_, h_, mem_, 0, 0, SRCCOPY); ReleaseDC(hwnd_, wdc); }
    }

    void Rect(int x, int y, int w, int h, COLORREF c) {
        SelectObject(mem_, GetStockObject(DC_PEN));
        SelectObject(mem_, GetStockObject(NULL_BRUSH));
        SetDCPenColor(mem_, RGB(0, 0, 0));
        Rectangle(mem_, x - 1, y - 1, x + w + 2, y + h + 2);  // dark outline
        SetDCPenColor(mem_, c);
        Rectangle(mem_, x, y, x + w + 1, y + h + 1);
    }
    void Circle(int cx, int cy, int r, COLORREF c) {
        SelectObject(mem_, GetStockObject(DC_PEN));
        SelectObject(mem_, GetStockObject(NULL_BRUSH));
        SetDCPenColor(mem_, c);
        Ellipse(mem_, cx - r, cy - r, cx + r, cy + r);
    }
    void FillBox(int x, int y, int w, int h, COLORREF c) {
        HBRUSH b = CreateSolidBrush(c);
        RECT r{x, y, x + w, y + h};
        FillRect(mem_, &r, b);
        DeleteObject(b);
    }
    void Text(int x, int y, const std::string& s, COLORREF c, bool centered) {
        SetTextColor(mem_, RGB(0, 0, 0));
        SetTextAlign(mem_, centered ? TA_CENTER | TA_TOP : TA_LEFT | TA_TOP);
        TextOutA(mem_, x + 1, y + 1, s.c_str(), static_cast<int>(s.size()));
        SetTextColor(mem_, c);
        TextOutA(mem_, x, y, s.c_str(), static_cast<int>(s.size()));
    }

private:
    bool EnsureBuffer() {
        if (mem_) return true;
        if (w_ <= 0 || h_ <= 0) return false;
        HDC wdc = GetDC(hwnd_);
        if (!wdc) return false;
        mem_ = CreateCompatibleDC(wdc);
        bmp_ = CreateCompatibleBitmap(wdc, w_, h_);
        ReleaseDC(hwnd_, wdc);
        if (!mem_ || !bmp_) { ReleaseBuffer(); return false; }
        oldBmp_ = SelectObject(mem_, bmp_);
        return true;
    }
    void ReleaseBuffer() {
        if (mem_ && oldBmp_) SelectObject(mem_, oldBmp_);
        if (bmp_) DeleteObject(bmp_);
        if (mem_) DeleteDC(mem_);
        mem_ = nullptr; bmp_ = nullptr; oldBmp_ = nullptr;
    }
    void Destroy() {
        ReleaseBuffer();
        if (font_) DeleteObject(font_);
        if (keyBrush_) DeleteObject(keyBrush_);
        if (hwnd_) DestroyWindow(hwnd_);
        font_ = nullptr; keyBrush_ = nullptr; hwnd_ = nullptr;
    }

    HWND hwnd_ = nullptr;
    HDC mem_ = nullptr;
    HBITMAP bmp_ = nullptr;
    HGDIOBJ oldBmp_ = nullptr;
    HBRUSH keyBrush_ = nullptr;
    HFONT font_ = nullptr;
    int x_ = -32000, y_ = -32000, w_ = 0, h_ = 0;
    bool visible_ = false;
};
