#pragma once
#include <windows.h>
#include <tlhelp32.h>

#include <cstdint>
#include <string>

inline bool PlausiblePtr(std::uint64_t p) { return p >= 0x10000ull && p <= 0x00007FFFFFFFFFFFull; }

class Process {
public:
    Process() = default;
    Process(const Process&) = delete;
    Process& operator=(const Process&) = delete;
    ~Process() { Close(); }

    void Close() {
        if (h_) { CloseHandle(h_); h_ = nullptr; }
        pid_ = 0; base_ = size_ = 0;
    }
    bool Alive() const {
        DWORD code = 0;
        return h_ && GetExitCodeProcess(h_, &code) && code == STILL_ACTIVE;
    }
    DWORD Pid() const { return pid_; }
    std::uint64_t Base() const { return base_; }
    std::uint64_t Size() const { return size_; }

    bool Attach(const std::string& exe, const std::string& module, std::string& err) {
        Close();
        const std::wstring wexe = Widen(exe), wmod = Widen(module);  // ASCII names only

        DWORD pid = 0;
        {
            Snap s(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
            if (!s.ok()) { err = "process snapshot failed"; return false; }
            PROCESSENTRY32W pe{}; pe.dwSize = sizeof pe;
            for (BOOL ok = Process32FirstW(s.h, &pe); ok; ok = Process32NextW(s.h, &pe))
                if (_wcsicmp(pe.szExeFile, wexe.c_str()) == 0) { pid = pe.th32ProcessID; break; }
        }
        if (!pid) { err = "process not found: " + exe; return false; }

        HANDLE h = OpenProcess(PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!h) { err = "OpenProcess failed, GetLastError=" + std::to_string(GetLastError()); return false; }

        std::uint64_t base = 0, size = 0;
        {
            Snap s(CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid));
            if (!s.ok()) { CloseHandle(h); err = "module snapshot failed, GetLastError=" + std::to_string(GetLastError()); return false; }
            MODULEENTRY32W me{}; me.dwSize = sizeof me;
            bool first = true;
            for (BOOL ok = Module32FirstW(s.h, &me); ok; ok = Module32NextW(s.h, &me), first = false) {
                if ((module.empty() && first) || (!module.empty() && _wcsicmp(me.szModule, wmod.c_str()) == 0)) {
                    base = reinterpret_cast<std::uint64_t>(me.modBaseAddr);
                    size = me.modBaseSize;
                    break;
                }
            }
        }
        if (!base || !size) { CloseHandle(h); err = "module not found in process"; return false; }
        h_ = h; pid_ = pid; base_ = base; size_ = size;
        return true;
    }

    bool Read(std::uint64_t addr, void* out, std::size_t n) const {
        if (!h_ || n == 0 || !PlausiblePtr(addr) || addr > 0x00007FFFFFFFFFFFull - n) return false;
        SIZE_T got = 0;
        return ReadProcessMemory(h_, reinterpret_cast<LPCVOID>(addr), out, n, &got) && got == n;
    }
    template <class T>
    bool Read(std::uint64_t addr, T& v) const { return Read(addr, &v, sizeof(T)); }

    bool Write(std::uint64_t addr, const void* in, std::size_t n) const {
        if (!h_ || n == 0 || !PlausiblePtr(addr) || addr > 0x00007FFFFFFFFFFFull - n) return false;
        SIZE_T put = 0;
        return WriteProcessMemory(h_, reinterpret_cast<LPVOID>(addr), in, n, &put) && put == n;
    }
    template <class T>
    bool Write(std::uint64_t addr, const T& v) const { return Write(addr, &v, sizeof(T)); }

private:
    struct Snap {
        HANDLE h;
        explicit Snap(HANDLE x) : h(x) {}
        ~Snap() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
        bool ok() const { return h != INVALID_HANDLE_VALUE; }
    };
    static std::wstring Widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }
    HANDLE h_ = nullptr;
    DWORD pid_ = 0;
    std::uint64_t base_ = 0, size_ = 0;
};

inline bool ReadPtr(const Process& p, std::uint64_t addr, std::uint64_t& out) {
    std::uint64_t v = 0;
    if (!p.Read(addr, v) || !PlausiblePtr(v)) return false;
    out = v;
    return true;
}
