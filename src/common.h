// Shared helpers: NVML (dynamic), UTF-8 conversion, process-name lookup.
#pragma once
#include <windows.h>
#include <tlhelp32.h>
#include <map>
#include <string>

struct NvmlUtil { unsigned gpu, memory; };
struct NvmlMem { unsigned long long total, free, used; };

struct Nvml {
    HMODULE dll = nullptr;
    void* dev = nullptr;
    bool ok = false;
    int (*getPower)(void*, unsigned*) = nullptr;
    int (*getUtil)(void*, NvmlUtil*) = nullptr;
    int (*getTemp)(void*, int, unsigned*) = nullptr;
    int (*getMem)(void*, NvmlMem*) = nullptr;
    int (*getLimit)(void*, unsigned*) = nullptr;

    bool init(unsigned index = 0) {
        ok = false; dev = nullptr;
        if (!dll) {
            const char* paths[] = {"nvml.dll", "C:\\Program Files\\NVIDIA Corporation\\NVSMI\\nvml.dll"};
            for (auto p : paths) { dll = LoadLibraryA(p); if (dll) break; }
            if (!dll) return false;
        }
        auto initFn = (int (*)())GetProcAddress(dll, "nvmlInit_v2");
        auto byIdx = (int (*)(unsigned, void**))GetProcAddress(dll, "nvmlDeviceGetHandleByIndex_v2");
        getPower = (int (*)(void*, unsigned*))GetProcAddress(dll, "nvmlDeviceGetPowerUsage");
        getUtil = (int (*)(void*, NvmlUtil*))GetProcAddress(dll, "nvmlDeviceGetUtilizationRates");
        getTemp = (int (*)(void*, int, unsigned*))GetProcAddress(dll, "nvmlDeviceGetTemperature");
        getMem = (int (*)(void*, NvmlMem*))GetProcAddress(dll, "nvmlDeviceGetMemoryInfo");
        getLimit = (int (*)(void*, unsigned*))GetProcAddress(dll, "nvmlDeviceGetEnforcedPowerLimit");
        if (!initFn || !byIdx || !getPower || !getUtil) return false;
        if (initFn() != 0 || byIdx(index, &dev) != 0) return false;
        return ok = true;
    }
    double watts() { unsigned mw = 0; return (ok && getPower(dev, &mw) == 0) ? mw / 1000.0 : -1; }
    int util() { NvmlUtil u{}; return (ok && getUtil(dev, &u) == 0) ? (int)u.gpu : -1; }
    int temp() { unsigned t = 0; return (ok && getTemp && getTemp(dev, 0, &t) == 0) ? (int)t : -1; }
    double memTotalMB() { NvmlMem m{}; return (ok && getMem && getMem(dev, &m) == 0) ? m.total / 1048576.0 : -1; }
    double limitW() { unsigned mw = 0; return (ok && getLimit && getLimit(dev, &mw) == 0) ? mw / 1000.0 : -1; }
};

inline std::string utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
inline std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

inline std::map<DWORD, std::string> g_names;
inline std::string procName(DWORD pid) {
    auto it = g_names.find(pid);
    if (it != g_names.end()) return it->second;
    std::string name;
    if (pid == 0) name = "Idle";
    else if (pid == 4) name = "System";
    else {
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (h) {
            wchar_t buf[MAX_PATH]; DWORD n = MAX_PATH;
            if (QueryFullProcessImageNameW(h, 0, buf, &n)) {
                std::wstring p(buf, n);
                size_t s = p.find_last_of(L"\\/");
                name = utf8(s == std::wstring::npos ? p : p.substr(s + 1));
            }
            CloseHandle(h);
        }
        if (name.empty()) {   // protected processes: fall back to a snapshot
            HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
            if (snap != INVALID_HANDLE_VALUE) {
                PROCESSENTRY32W pe{}; pe.dwSize = sizeof pe;
                for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
                    if (pe.th32ProcessID == pid) { name = utf8(pe.szExeFile); break; }
                CloseHandle(snap);
            }
        }
        if (name.empty()) name = "(exited)";
    }
    if (name != "(exited)") g_names[pid] = name;   // a late lookup of an exited process may still succeed
    return name;
}
