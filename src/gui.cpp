// Dopplers GPU Mon - GUI. Left: processes that used the GPU. Right: Task-Manager-like graphs + power.
// Options: --demo (synthetic data)  --record file.csv  --shot file.png [--after s] [--night] [--select name]
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <dxgi.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "common.h"

// ============================================================ constants / types
static const int NE = 5;   // displayed engine types
static const wchar_t* ENG_NAME[NE] = {L"3D", L"Compute", L"Copy", L"Video Encode", L"Video Decode"};
static int engType(const std::string& t) {   // -1 = other
    if (t == "3D" || t.rfind("Graphics", 0) == 0) return 0;
    if (t.rfind("Compute", 0) == 0 || t.rfind("Cuda", 0) == 0) return 1;
    if (t == "Copy") return 2;
    if (t == "VideoEncode") return 3;
    if (t == "VideoDecode") return 4;
    return -1;
}

struct Theme { COLORREF bg, left, text, sub, grid, border, accent, sel, hdr, total; };
static const Theme DAY   {RGB(255,255,255), RGB(255,255,255), RGB(0,0,0),       RGB(105,105,105), RGB(217,234,244), RGB(17,125,187), RGB(17,125,187),  RGB(204,232,255), RGB(240,240,240), RGB(150,150,150)};
static const Theme NIGHT {RGB(26,28,33),    RGB(32,34,40),    RGB(232,234,238), RGB(150,156,168), RGB(40,62,84),    RGB(58,140,205), RGB(70,170,235),  RGB(48,68,96),    RGB(40,43,50),    RGB(120,126,138)};

struct Settings {
    int intervalMs = 500, spanSec = 60, splitX = 340;
    bool night = false, subIdle = true;
    std::wstring gpu;
} cfg;

struct Gpu { std::wstring name; std::string luid; unsigned vendor; int nvmlIdx; };
static std::vector<Gpu> gpus; static int curGpu = 0;

// one sample, from either PDH or the demo generator
struct PidTick { float eng[NE] = {}; float other = 0, ded = 0, shr = 0; };
struct Tick {
    double power = -1, temp = -1, util = -1, ded = 0, shr = 0;
    double eng[NE] = {};
    std::map<DWORD, PidTick> pids;
};

struct Proc {
    DWORD pid; std::string name;
    bool hasColor = false; COLORREF col = 0; int order = 0;
    std::vector<float> pw, eng[NE], ov, ded, shr;
    float now = 0, maxLoad = 0, maxPw = 0, nowPw = 0; double pwSum = 0; long activeN = 0;
};
static std::vector<Proc> procs; static std::map<DWORD, int> procIdx;
static std::vector<float> gPw, gUtil, gTemp, gDed, gShr, gEng[NE];
static long long gBase = 0;           // absolute index of element 0 (grows when history is trimmed)
static double idleFloor = 1e9, maxPower = 0, maxUtil = 0, powerLimit = 0, dedTotalMB = 0, shrTotalMB = 0, lastPower = -1;
static const size_t CAP = 7200;

struct SavedColor { COLORREF col; int order; };
static std::map<std::string, SavedColor> savedColors; static int colorSeq = 0;

// ============================================================ app state
static HWND g_hwnd; static HMENU g_menu;
static const Theme* T = &DAY;
static int selIdx = -1;               // -1 = ALL
static int sortCol = 2; static bool sortAsc = false;   // 0 name, 1 now, 2 max
static std::vector<int> order;        // process row order
static int scrollY = 0; static double dpiS = 1.0;
static bool demo = false; static const wchar_t* shotPath = nullptr; static int shotAfter = 4;
static std::string selectName;
static HFONT fUI, fSm, fBig, fMed;
static std::wstring iniPath;
static int S(int v) { return (int)(v * dpiS + 0.5); }

static std::wstring wf(const wchar_t* f, ...) {
    wchar_t b[256]; va_list a; va_start(a, f); _vsnwprintf(b, 255, f, a); va_end(a); b[255] = 0; return b;
}

// ============================================================ PDH
static PDH_HQUERY q; static PDH_HCOUNTER cEng, cPM_D, cPM_S, cAM_D, cAM_S;
static Nvml nvml;

static bool readArr(PDH_HCOUNTER c, std::vector<std::pair<std::string, double>>& out) {
    out.clear(); DWORD size = 0, count = 0;
    if (PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE, &size, &count, nullptr) != (PDH_STATUS)PDH_MORE_DATA) return false;
    std::vector<char> buf(size);
    auto* arr = (PDH_FMT_COUNTERVALUE_ITEM_W*)buf.data();
    if (PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE, &size, &count, arr) != ERROR_SUCCESS) return false;
    for (DWORD i = 0; i < count; i++) {
        auto st = arr[i].FmtValue.CStatus;
        if (st != PDH_CSTATUS_VALID_DATA && st != PDH_CSTATUS_NEW_DATA) continue;
        out.push_back({utf8(arr[i].szName), arr[i].FmtValue.doubleValue});
    }
    return true;
}
struct Inst { DWORD pid = 0; bool hasPid = false; std::string luid; int eng = -1; std::string type; };
static Inst parseInst(const std::string& s) {
    Inst i;
    if (s.compare(0, 4, "pid_") == 0) { i.pid = strtoul(s.c_str() + 4, nullptr, 10); i.hasPid = true; }
    size_t l = s.find("luid_");
    if (l != std::string::npos) {
        size_t e = s.find("_phys", l);
        i.luid = s.substr(l + 5, e == std::string::npos ? std::string::npos : e - l - 5);
        for (auto& ch : i.luid) ch = (char)tolower((unsigned char)ch);
    }
    size_t g = s.find("_eng_"); if (g != std::string::npos) i.eng = atoi(s.c_str() + g + 5);
    size_t t = s.find("_engtype_"); if (t != std::string::npos) i.type = s.substr(t + 9);
    return i;
}

static bool initPdh() {
    if (PdhOpenQueryW(nullptr, 0, &q) != ERROR_SUCCESS) return false;
    bool ok = PdhAddEnglishCounterW(q, L"\\GPU Engine(*)\\Utilization Percentage", 0, &cEng) == ERROR_SUCCESS;
    PdhAddEnglishCounterW(q, L"\\GPU Process Memory(*)\\Dedicated Usage", 0, &cPM_D);
    PdhAddEnglishCounterW(q, L"\\GPU Process Memory(*)\\Shared Usage", 0, &cPM_S);
    PdhAddEnglishCounterW(q, L"\\GPU Adapter Memory(*)\\Dedicated Usage", 0, &cAM_D);
    PdhAddEnglishCounterW(q, L"\\GPU Adapter Memory(*)\\Shared Usage", 0, &cAM_S);
    PdhCollectQueryData(q);
    return ok;
}

static void enumGpus() {
    IDXGIFactory1* f = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&f))) {
        int nv = 0; IDXGIAdapter1* a = nullptr;
        for (UINT i = 0; f->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; i++) {
            DXGI_ADAPTER_DESC1 d; a->GetDesc1(&d); a->Release();
            if (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
            char l[40]; snprintf(l, sizeof l, "0x%08x_0x%08x", (unsigned)d.AdapterLuid.HighPart, (unsigned)d.AdapterLuid.LowPart);
            gpus.push_back({d.Description, l, d.VendorId, d.VendorId == 0x10DE ? nv++ : -1});
        }
        f->Release();
    }
    if (gpus.empty()) gpus.push_back({L"GPU", "", 0, -1});
}

static void selectGpu(int i) {
    curGpu = std::clamp(i, 0, (int)gpus.size() - 1);
    cfg.gpu = gpus[curGpu].name;
    if (!demo) {
        nvml.init(gpus[curGpu].nvmlIdx >= 0 ? gpus[curGpu].nvmlIdx : 0);
        if (gpus[curGpu].nvmlIdx < 0) nvml.ok = false;
        dedTotalMB = nvml.memTotalMB(); powerLimit = nvml.limitW();
    }
    MEMORYSTATUSEX ms{sizeof ms}; GlobalMemoryStatusEx(&ms); shrTotalMB = ms.ullTotalPhys / 1048576.0 / 2;
}

static void acquireReal(Tick& t) {
    PdhCollectQueryData(q);
    const std::string& want = gpus[curGpu].luid;
    std::vector<std::pair<std::string, double>> v;
    std::map<int, double> engSum; std::map<int, int> engT;
    if (readArr(cEng, v)) for (auto& [n, val] : v) {
        Inst i = parseInst(n);
        if (!i.hasPid || i.eng < 0 || (!want.empty() && i.luid != want) || val < 0.01) continue;
        int ty = engType(i.type);
        auto& p = t.pids[i.pid];
        if (ty >= 0) p.eng[ty] += (float)val; else p.other += (float)val;
        engSum[i.eng] += val; engT[i.eng] = ty;
    }
    for (auto& [e, s] : engSum) if (engT[e] >= 0) t.eng[engT[e]] = std::max(t.eng[engT[e]], std::min(100.0, s));
    if (readArr(cPM_D, v)) for (auto& [n, val] : v) { Inst i = parseInst(n); if (i.hasPid && (want.empty() || i.luid == want)) t.pids[i.pid].ded += (float)(val / 1048576.0); }
    if (readArr(cPM_S, v)) for (auto& [n, val] : v) { Inst i = parseInst(n); if (i.hasPid && (want.empty() || i.luid == want)) t.pids[i.pid].shr += (float)(val / 1048576.0); }
    if (readArr(cAM_D, v)) for (auto& [n, val] : v) { Inst i = parseInst(n); if (want.empty() || i.luid == want) t.ded += val / 1048576.0; }
    if (readArr(cAM_S, v)) for (auto& [n, val] : v) { Inst i = parseInst(n); if (want.empty() || i.luid == want) t.shr += val / 1048576.0; }
    t.power = nvml.watts(); t.util = nvml.util(); t.temp = nvml.temp();
}

// ------------------------------------------------------------ demo generator
static int demoT = 0;
static void acquireDemo(Tick& t) {
    int k = demoT++;
    auto burst = [&](int a, int b, int ramp) { if (k < a || k > b) return 0.0; double x = std::min({(double)(k - a) / ramp, (double)(b - k) / ramp, 1.0}); return x; };
    double blender = 70 * burst(120, 330, 6) * (0.9 + 0.1 * sin(k * 0.7));
    double chrome = 12 + 6 * sin(k * 0.13) + 25 * burst(200, 250, 3);
    double ffmpegE = 55 * burst(260, 420, 4), ffmpegC = 12 * burst(260, 420, 4);
    double dwm = 2 + 1.2 * sin(k * 0.9);
    PidTick& b = t.pids[9001]; b.eng[0] = (float)blender; b.ded = (float)(burst(120, 330, 6) * 5400); b.shr = 120;
    PidTick& c = t.pids[9002]; c.eng[0] = (float)chrome; c.eng[4] = (float)(8 * burst(200, 400, 4)); c.ded = 640; c.shr = 90;
    PidTick& f = t.pids[9003]; f.eng[3] = (float)ffmpegE; f.eng[2] = (float)ffmpegC; f.ded = (float)(burst(260, 420, 4) * 1900); f.shr = 40;
    PidTick& d = t.pids[9004]; d.eng[0] = (float)dwm; d.ded = 210; d.shr = 30;
    for (auto& [pid, p] : t.pids) for (int e = 0; e < NE; e++) t.eng[e] += p.eng[e];
    for (int e = 0; e < NE; e++) t.eng[e] = std::min(100.0, t.eng[e]);
    double u = std::min(100.0, t.eng[0] + 0.3 * t.eng[3] + t.eng[1]);
    t.util = u; t.power = 27 + 1.85 * u + 3 * sin(k * 1.7) + (k > 300 && k < 306 ? 40 : 0);
    t.temp = 36 + u * 0.3; t.ded = 1500 + b.ded + f.ded + 900; t.shr = 140;
}

// ============================================================ settings / colours
static void loadSettings() {
    wchar_t ap[MAX_PATH]; GetEnvironmentVariableW(L"APPDATA", ap, MAX_PATH);
    std::wstring dir = std::wstring(ap) + L"\\DopplersGpuMon"; CreateDirectoryW(dir.c_str(), nullptr);
    iniPath = dir + L"\\settings.ini";
    cfg.intervalMs = GetPrivateProfileIntW(L"ui", L"interval", cfg.intervalMs, iniPath.c_str());
    cfg.spanSec = GetPrivateProfileIntW(L"ui", L"span", cfg.spanSec, iniPath.c_str());
    cfg.splitX = GetPrivateProfileIntW(L"ui", L"split", cfg.splitX, iniPath.c_str());
    cfg.night = GetPrivateProfileIntW(L"ui", L"night", 0, iniPath.c_str()) != 0;
    cfg.subIdle = GetPrivateProfileIntW(L"ui", L"subIdle", 1, iniPath.c_str()) != 0;
    wchar_t g[256]; GetPrivateProfileStringW(L"ui", L"gpu", L"", g, 256, iniPath.c_str()); cfg.gpu = g;
    std::vector<wchar_t> sec(32768);
    GetPrivateProfileSectionW(L"colors", sec.data(), (DWORD)sec.size(), iniPath.c_str());
    for (wchar_t* p = sec.data(); *p; p += wcslen(p) + 1) {
        std::wstring e = p; size_t eq = e.rfind(L'=');
        if (eq == std::wstring::npos) continue;
        unsigned rgb = 0; int ord = 0;
        if (swscanf(e.c_str() + eq + 1, L"%x,%d", &rgb, &ord) < 1) continue;
        savedColors[utf8(e.substr(0, eq))] = {RGB(rgb >> 16, (rgb >> 8) & 255, rgb & 255), ord};
        colorSeq = std::max(colorSeq, ord);
    }
}
static void saveSetting(const wchar_t* k, int v) { if (!demo) WritePrivateProfileStringW(L"ui", k, std::to_wstring(v).c_str(), iniPath.c_str()); }
static void saveColors() {
    if (demo) return;
    WritePrivateProfileStringW(L"colors", nullptr, nullptr, iniPath.c_str());
    for (auto& [n, c] : savedColors)
        WritePrivateProfileStringW(L"colors", wide(n).c_str(), wf(L"%02X%02X%02X,%d", GetRValue(c.col), GetGValue(c.col), GetBValue(c.col), c.order).c_str(), iniPath.c_str());
}

// ============================================================ data pipeline
static void resort() {
    order.resize(procs.size()); for (size_t i = 0; i < procs.size(); i++) order[i] = (int)i;
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        const Proc &x = procs[a], &y = procs[b]; double u, v;
        if (sortCol == 0) { int c = _stricmp(x.name.c_str(), y.name.c_str()); return sortAsc ? c < 0 : c > 0; }
        if (sortCol == 1) { u = x.now; v = y.now; } else { u = x.maxLoad; v = y.maxLoad; }
        return sortAsc ? u < v : u > v;
    });
}
static void clearHistory() {
    procs.clear(); procIdx.clear(); order.clear(); selIdx = -1;
    gPw.clear(); gUtil.clear(); gTemp.clear(); gDed.clear(); gShr.clear(); for (auto& e : gEng) e.clear();
    gBase = 0; idleFloor = 1e9; maxPower = maxUtil = 0; scrollY = 0;
}
static void trimAll() {
    const size_t cut = 512;
    auto tr = [&](std::vector<float>& v) { v.erase(v.begin(), v.begin() + cut); };
    tr(gPw); tr(gUtil); tr(gTemp); tr(gDed); tr(gShr); for (auto& e : gEng) tr(e);
    for (auto& p : procs) { tr(p.pw); tr(p.ov); tr(p.ded); tr(p.shr); for (auto& e : p.eng) tr(e); }
    gBase += cut;
}

// ============================================================ CSV recording (File > Record log)
enum { ID_REC = 150 };
static FILE* recFile = nullptr; static std::wstring recPath;
static void updateTitle() {
    std::wstring t = L"Dopplers GPU Mon"; if (recFile) t += L"   \u25CF REC  " + recPath;
    SetWindowTextW(g_hwnd, t.c_str());
}
static void updateRecMenu() {
    ModifyMenuW(g_menu, ID_REC, MF_BYCOMMAND | MF_STRING, ID_REC, recFile ? L"Stop recording" : L"Record log...");
    DrawMenuBar(g_hwnd); updateTitle();
}
static void stopRecording() { if (recFile) { fclose(recFile); recFile = nullptr; } if (g_hwnd) updateRecMenu(); }
static void openRecording(const wchar_t* file) {
    FILE* f = _wfopen(file, L"wb");
    if (!f) { MessageBoxW(g_hwnd, L"Cannot create the log file.", L"Dopplers GPU Mon", MB_ICONERROR); return; }
    fputs("\xEF\xBB\xBF" "time,board_power_w,gpu_util_pct,temp_c,dedicated_mem_mb,shared_mem_mb,pid,process,load_pct,est_power_w,proc_dedicated_mb,proc_shared_mb\r\n", f);
    recFile = f; recPath = file; if (g_hwnd) updateRecMenu();
}
static void startRecording() {
    wchar_t file[MAX_PATH]; SYSTEMTIME st; GetLocalTime(&st);
    _snwprintf(file, MAX_PATH, L"gpumon_%04d%02d%02d_%02d%02d%02d.csv", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    OPENFILENAMEW o{sizeof o}; o.hwndOwner = g_hwnd; o.lpstrFile = file; o.nMaxFile = MAX_PATH;
    o.lpstrFilter = L"CSV (*.csv)\0*.csv\0"; o.lpstrDefExt = L"csv"; o.Flags = OFN_OVERWRITEPROMPT | OFN_EXPLORER | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&o)) return;
    openRecording(file);
}
// one row per busy process per poll (or a single row with empty process columns when nothing is busy)
static void recWrite(const Tick& t, const std::map<DWORD, float>& load, double D, double dyn, double util) {
    if (!recFile) return;
    SYSTEMTIME st; GetLocalTime(&st); char head[200];
    int n = snprintf(head, sizeof head, "%04d-%02d-%02d %02d:%02d:%02d.%03d,", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    if (t.power >= 0) n += snprintf(head + n, sizeof head - n, "%.1f,", t.power); else head[n++] = ',';
    n += snprintf(head + n, sizeof head - n, "%.0f,", util);
    if (t.temp >= 0) n += snprintf(head + n, sizeof head - n, "%.0f,", t.temp); else head[n++] = ',';
    snprintf(head + n, sizeof head - n, "%.0f,%.0f,", t.ded, t.shr);
    std::vector<std::pair<float, DWORD>> busy;
    for (auto& [pid, l] : load) if (pid != 0 && l >= 0.5f) busy.push_back({l, pid});
    std::sort(busy.rbegin(), busy.rend());
    if (busy.empty()) fprintf(recFile, "%s,,,,,\r\n", head);
    for (auto& [l, pid] : busy) {
        const PidTick& p = t.pids.at(pid);
        std::string nm = procName(pid); if (nm.find(',') != std::string::npos) nm = "\"" + nm + "\"";
        fprintf(recFile, "%s%lu,%s,%.1f,%.1f,%.0f,%.0f\r\n", head, (unsigned long)pid, nm.c_str(), l, D > 0 ? dyn * l / D : 0.0, p.ded, p.shr);
    }
    fflush(recFile);
}

static void applyTick(const Tick& t) {
    double power = t.power;
    if (power >= 0) { idleFloor = std::min(idleFloor, power); maxPower = std::max(maxPower, power); lastPower = power; }
    double sum = 0;
    std::map<DWORD, float> load;
    for (auto& [pid, p] : t.pids) { float l = p.other; for (int e = 0; e < NE; e++) l = std::max(l, p.eng[e]); load[pid] = std::min(100.f, l); sum += load[pid]; }
    double util = t.util >= 0 ? t.util : std::min(100.0, sum);
    double D = std::max(sum, util);
    double dyn = power < 0 ? 0 : (cfg.subIdle ? std::max(0.0, power - idleFloor) : power);
    maxUtil = std::max(maxUtil, util);
    recWrite(t, load, D, dyn, util);

    size_t n = gPw.size();
    for (auto& [pid, p] : t.pids) {   // new processes get tracked once they show real load
        if (pid == 0 || procIdx.count(pid) || load[pid] < 0.5f) continue;
        Proc pr; pr.pid = pid; pr.name = procName(pid);
        auto sc = savedColors.find(pr.name);
        if (sc != savedColors.end()) { pr.hasColor = true; pr.col = sc->second.col; pr.order = sc->second.order; }
        for (auto* v : {&pr.pw, &pr.ov, &pr.ded, &pr.shr}) v->assign(n, 0.f);
        for (auto& e : pr.eng) e.assign(n, 0.f);
        procIdx[pid] = (int)procs.size(); procs.push_back(std::move(pr));
    }
    gPw.push_back(power < 0 ? 0.f : (float)power); gUtil.push_back((float)util); gTemp.push_back((float)t.temp);
    gDed.push_back((float)t.ded); gShr.push_back((float)t.shr);
    for (int e = 0; e < NE; e++) gEng[e].push_back((float)t.eng[e]);
    for (auto& p : procs) {
        auto it = t.pids.find(p.pid);
        float l = 0, pw = 0, ded = 0, shr = 0; const PidTick* pt = nullptr;
        if (it != t.pids.end()) { pt = &it->second; l = load[p.pid]; ded = pt->ded; shr = pt->shr; pw = D > 0 ? (float)(dyn * l / D) : 0.f; }
        for (int e = 0; e < NE; e++) p.eng[e].push_back(pt ? std::min(100.f, pt->eng[e]) : 0.f);
        p.ov.push_back(l); p.pw.push_back(pw); p.ded.push_back(ded); p.shr.push_back(shr);
        p.now = l; p.nowPw = pw; p.maxLoad = std::max(p.maxLoad, l); p.maxPw = std::max(p.maxPw, pw);
        if (l >= 5) { p.pwSum += pw; p.activeN++; }
    }
    if (gPw.size() > CAP) trimAll();
    resort();
}
static void tick() {
    Tick t; if (demo) acquireDemo(t); else acquireReal(t);
    applyTick(t);
    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
}

// ============================================================ drawing helpers
static COLORREF lerp(COLORREF a, COLORREF b, double k) {
    return RGB(GetRValue(a) + (GetRValue(b) - GetRValue(a)) * k, GetGValue(a) + (GetGValue(b) - GetGValue(a)) * k, GetBValue(a) + (GetBValue(b) - GetBValue(a)) * k);
}
static void txt(HDC dc, const std::wstring& s, int x, int y, int w, int h, UINT fmt, COLORREF c, HFONT f) {
    RECT r{x, y, x + w, y + h}; SelectObject(dc, f); SetTextColor(dc, c); SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, s.c_str(), (int)s.size(), &r, fmt | DT_NOPREFIX | DT_SINGLELINE);
}
static void fillRect(HDC dc, RECT r, COLORREF c) { HBRUSH b = CreateSolidBrush(c); FillRect(dc, &r, b); DeleteObject(b); }

struct SD { std::vector<float> v; COLORREF col; bool fill; int w; };
struct GS { std::wstring title, right; double ymax = 100; std::vector<SD> s; };
static size_t winPts() { return (size_t)std::max(2, cfg.spanSec * 1000 / cfg.intervalMs + 1); }
static std::vector<float> tailOf(const std::vector<float>& v) { size_t m = std::min(v.size(), winPts()); return std::vector<float>(v.end() - m, v.end()); }

static void drawGraph(HDC dc, RECT blk, const GS& g) {
    int hh = S(18);
    txt(dc, g.title, blk.left, blk.top, (blk.right - blk.left) / 2, hh, DT_LEFT | DT_VCENTER, T->sub, fSm);
    txt(dc, g.right, blk.left + (blk.right - blk.left) / 2, blk.top, (blk.right - blk.left) / 2, hh, DT_RIGHT | DT_VCENTER, T->sub, fSm);
    RECT r{blk.left, blk.top + hh, blk.right, blk.bottom};
    if (r.bottom - r.top < S(20)) return;
    fillRect(dc, r, T->bg);
    int saved = SaveDC(dc); IntersectClipRect(dc, r.left, r.top, r.right, r.bottom);
    int w = r.right - r.left, h = r.bottom - r.top;
    double step = (double)(w - 1) / (double)(winPts() - 1);
    HPEN gp = CreatePen(PS_SOLID, 1, T->grid); SelectObject(dc, gp);
    for (int k = 1; k < 5; k++) { int y = r.top + h * k / 5; MoveToEx(dc, r.left, y, nullptr); LineTo(dc, r.right, y); }
    long long total = gBase + (long long)gPw.size(); long long every = std::max<long long>(1, ((long long)winPts() - 1) / 6);
    for (long long a = total - 1; ; a--) {
        double x = r.right - 1 - (double)(total - 1 - a) * step; if (x < r.left) break;
        if (a % every == 0) { MoveToEx(dc, (int)x, r.top, nullptr); LineTo(dc, (int)x, r.bottom); }
    }
    DeleteObject(gp);
    for (auto& s : g.s) {
        size_t m = s.v.size(); if (m == 0) continue;
        std::vector<POINT> pts(m);
        for (size_t i = 0; i < m; i++) {
            double x = r.right - 1 - (double)(m - 1 - i) * step;
            double f = std::clamp((double)s.v[i] / g.ymax, 0.0, 1.0);
            pts[i] = {(LONG)x, (LONG)(r.bottom - 1 - f * (h - 2))};
        }
        if (s.fill && m > 1) {
            std::vector<POINT> poly = pts; poly.push_back({pts.back().x, r.bottom}); poly.push_back({pts.front().x, r.bottom});
            HBRUSH b = CreateSolidBrush(lerp(T->bg, s.col, 0.22)); HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, GetStockObject(NULL_PEN));
            Polygon(dc, poly.data(), (int)poly.size()); SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(b);
        }
        HPEN p = CreatePen(PS_SOLID, s.w, s.col); HGDIOBJ op = SelectObject(dc, p);
        if (m > 1) Polyline(dc, pts.data(), (int)m); else SetPixel(dc, pts[0].x, pts[0].y, s.col);
        SelectObject(dc, op); DeleteObject(p);
    }
    RestoreDC(dc, saved);
    HPEN bp = CreatePen(PS_SOLID, 1, T->border); HGDIOBJ op = SelectObject(dc, bp), ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, r.left, r.top, r.right, r.bottom); SelectObject(dc, op); SelectObject(dc, ob); DeleteObject(bp);
}

// ============================================================ left pane
static int rowH() { return S(24); }
static int listTop() { return rowH(); }       // below the header
static void paintLeft(HDC dc, int W, int H) {
    int sw = cfg.splitX; int nowX = sw - S(118), maxX = sw - S(62);
    fillRect(dc, {0, 0, sw, H}, T->left);
    fillRect(dc, {0, 0, sw, rowH()}, T->hdr);
    const wchar_t* hn[3] = {L"Process", L"Now", L"Max"}; int hx[3] = {S(8), nowX, maxX};
    for (int i = 0; i < 3; i++) {
        std::wstring s = hn[i]; if (sortCol == i) s += sortAsc ? L" ▲" : L" ▼";
        txt(dc, s, hx[i], 0, i ? S(56) : nowX - S(8), rowH(), (i ? DT_RIGHT : DT_LEFT) | DT_VCENTER, T->sub, fSm);
    }
    auto row = [&](int y, bool sel, bool hasCol, COLORREF col, const std::wstring& name, double now, double mx) {
        if (y + rowH() < listTop() || y > H) return;
        if (sel) fillRect(dc, {0, y, sw, y + rowH()}, T->sel);
        RECT sq{S(8), y + (rowH() - S(12)) / 2, S(20), y + (rowH() - S(12)) / 2 + S(12)};
        if (hasCol) fillRect(dc, sq, col);
        else { HPEN p = CreatePen(PS_SOLID, 1, T->sub); HGDIOBJ op = SelectObject(dc, p), ob = SelectObject(dc, GetStockObject(NULL_BRUSH)); Rectangle(dc, sq.left, sq.top, sq.right, sq.bottom); SelectObject(dc, op); SelectObject(dc, ob); DeleteObject(p); }
        txt(dc, name, S(28), y, nowX - S(34), rowH(), DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS, T->text, fUI);
        auto pc = [](double v) { return v < 10 ? wf(L"%.1f%%", v) : wf(L"%.0f%%", v); };
        txt(dc, pc(now), nowX, y, S(56), rowH(), DT_RIGHT | DT_VCENTER, T->text, fUI);
        txt(dc, pc(mx), maxX, y, S(56), rowH(), DT_RIGHT | DT_VCENTER, T->text, fUI);
    };
    int y = listTop();
    row(y, selIdx < 0, false, 0, L"ALL  (whole GPU)", gUtil.empty() ? 0 : gUtil.back(), maxUtil);
    y += rowH();
    HPEN lp = CreatePen(PS_SOLID, 1, T->grid); SelectObject(dc, lp); MoveToEx(dc, 0, y, nullptr); LineTo(dc, sw, y); DeleteObject(lp);
    int saved = SaveDC(dc); IntersectClipRect(dc, 0, y + 1, sw, H);
    y += 1 - scrollY;
    for (int idx : order) {
        Proc& p = procs[idx];
        row(y, selIdx == idx, p.hasColor, p.col, wide(p.name) + L"  (" + std::to_wstring(p.pid) + L")", p.now, p.maxLoad);
        y += rowH();
    }
    RestoreDC(dc, saved);
    HPEN sp = CreatePen(PS_SOLID, 1, T->grid); SelectObject(dc, sp); MoveToEx(dc, sw, 0, nullptr); LineTo(dc, sw, H); DeleteObject(sp);
}
static int maxScroll(int H) { int content = (int)procs.size() * rowH(); int view = H - listTop() - rowH() - 1; return std::max(0, content - view); }
static int hitRow(int y) {   // -2 none/header, -1 ALL, >=0 index into procs
    if (y < listTop()) return -2;
    if (y < listTop() + rowH()) return -1;
    int r = (y - listTop() - rowH() - 1 + scrollY) / rowH();
    return (y - listTop() - rowH() - 1 + scrollY >= 0 && r < (int)order.size()) ? order[r] : -2;
}

// ============================================================ right pane
static void paintRight(HDC dc, int W, int H) {
    int x0 = cfg.splitX + S(16), x1 = W - S(16), y = S(8);
    if (x1 - x0 < S(200)) return;
    bool all = selIdx < 0; Proc* P = all ? nullptr : &procs[selIdx];
    COLORREF mainCol = (!all && P->hasColor) ? P->col : T->accent;
    // title
    std::wstring title = all ? L"GPU - all processes" : wide(P->name) + L"  (PID " + std::to_wstring(P->pid) + L")";
    txt(dc, title, x0, y, (x1 - x0) * 2 / 3, S(36), DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS, T->text, fBig);
    txt(dc, cfg.gpu, x0 + (x1 - x0) * 2 / 3, y, (x1 - x0) / 3, S(36), DT_RIGHT | DT_VCENTER | DT_END_ELLIPSIS, T->text, fMed);
    y += S(40);

    std::vector<int> colored;
    if (all) { for (size_t i = 0; i < procs.size(); i++) if (procs[i].hasColor) colored.push_back((int)i);
               std::sort(colored.begin(), colored.end(), [&](int a, int b) { return procs[a].order < procs[b].order; }); }

    // build a graph: glob = whole-GPU series; pget = per-process series (nullptr -> none)
    auto make = [&](const std::wstring& ttl, const std::vector<float>& glob, std::function<const std::vector<float>&(Proc&)> pget,
                    double ymax, std::function<std::wstring(double)> f) {
        GS g; g.title = ttl; g.ymax = ymax;
        std::vector<float> gt = tailOf(glob);
        if (all) {
            double now = gt.empty() ? 0 : gt.back(); g.right = f(now);
            g.s.push_back({gt, mainCol, true, S(2) > 2 ? 2 : 1});
            std::vector<float> acc(gt.size(), 0.f);
            for (int i : colored) { auto pt = tailOf(pget(procs[i])); for (size_t k = 0; k < acc.size() && k < pt.size(); k++) acc[k] += pt[k]; g.s.push_back({acc, procs[i].col, false, 2}); }
        } else {
            auto pt = tailOf(pget(*P)); double now = pt.empty() ? 0 : pt.back(); g.right = f(now);
            g.s.push_back({gt, T->total, false, 1});
            g.s.push_back({pt, mainCol, true, 2});
        }
        return g;
    };
    auto pctf = [](double v) { return wf(L"%.0f%%", v); };
    auto wf_ = [](double v) { return wf(L"%.1f W", v); };
    auto gbf = [](double v) { return wf(L"%.1f GB", v / 1024); };

    // layout
    int statH = S(92), memH = S(70), gap = S(8);
    int avail = H - y - statH - 2 * memH - 3 * gap - S(30);
    avail = std::max(avail, S(240));
    int powH = avail * 36 / 100, engH = (avail - powH) / 2;
    int cw = (x1 - x0 - 2 * gap) / 3;

    // power
    bool hasPw = lastPower >= 0 || demo;
    double pmax = 50; { for (float v : tailOf(gPw)) pmax = std::max(pmax, (double)v); pmax = ceil(pmax / 50.0) * 50.0; }
    GS gp = make(all ? L"GPU power (board)" : L"GPU power - estimated share" , gPw, [](Proc& p) -> const std::vector<float>& { return p.pw; }, pmax, wf_);
    gp.right = (hasPw ? gp.right : L"no power sensor") + wf(L"    scale %.0f W", pmax);
    drawGraph(dc, {x0, y, x1, y + powH}, gp);
    if (all && hasPw) {   // legend inside the graph: coloured processes with their current watts
        int ly = y + S(18) + S(4);
        for (int i : colored) {
            RECT sq{x0 + S(8), ly + S(3), x0 + S(18), ly + S(13)}; fillRect(dc, sq, procs[i].col);
            txt(dc, wide(procs[i].name) + wf(L"  %.1f W", procs[i].nowPw), x0 + S(24), ly, S(260), S(16), DT_LEFT | DT_VCENTER, T->text, fSm);
            ly += S(16);
        }
    }
    y += powH + gap;
    // engines 3x2
    for (int k = 0; k < 6; k++) {
        int cx = x0 + (k % 3) * (cw + gap), cy = y + (k / 3) * (engH + gap);
        GS g;
        if (k < NE) { int e = k; g = make(ENG_NAME[e], gEng[e], [e](Proc& p) -> const std::vector<float>& { return p.eng[e]; }, 100, pctf); }
        else g = make(all ? L"GPU utilization (driver)" : L"Overall (busiest engine)", gUtil, [](Proc& p) -> const std::vector<float>& { return p.ov; }, 100, pctf);
        drawGraph(dc, {cx, cy, cx + cw, cy + engH}, g);
    }
    y += 2 * engH + 2 * gap;
    // memory
    double dm = dedTotalMB > 0 ? dedTotalMB : 12288, sm = shrTotalMB > 0 ? shrTotalMB : 65536;
    drawGraph(dc, {x0, y, x1, y + memH}, make(L"Dedicated GPU memory", gDed, [](Proc& p) -> const std::vector<float>& { return p.ded; }, dm, gbf));
    y += memH + gap;
    drawGraph(dc, {x0, y, x1, y + memH}, make(L"Shared GPU memory", gShr, [](Proc& p) -> const std::vector<float>& { return p.shr; }, sm, gbf));
    y += memH + gap;

    // stats
    struct KV { std::wstring k, v; } kv[8];
    double powNow = gPw.empty() ? 0 : gPw.back(), tempNow = gTemp.empty() ? -1 : gTemp.back();
    if (all) {
        kv[0] = {L"Utilization", wf(L"%.0f%%", gUtil.empty() ? 0 : gUtil.back())};
        kv[1] = {L"Power", hasPw ? wf(L"%.1f W", powNow) : L"n/a"};
        kv[2] = {L"Peak power", hasPw ? wf(L"%.1f W", maxPower) : L"n/a"};
        kv[3] = {L"Idle floor", idleFloor < 1e8 ? wf(L"%.1f W", idleFloor) : L"-"};
        kv[4] = {L"Dedicated memory", wf(L"%.1f / %.1f GB", gDed.empty() ? 0 : gDed.back() / 1024, dm / 1024)};
        kv[5] = {L"Shared memory", wf(L"%.1f / %.1f GB", gShr.empty() ? 0 : gShr.back() / 1024, sm / 1024)};
        kv[6] = {L"Temperature", tempNow >= 0 ? wf(L"%.0f °C", tempNow) : L"n/a"};
        kv[7] = {L"Power limit", powerLimit > 0 ? wf(L"%.0f W", powerLimit) : L"n/a"};
    } else {
        kv[0] = {L"Load now", wf(L"%.0f%%", P->now)};
        kv[1] = {L"Est. power now", hasPw ? wf(L"%.1f W", P->nowPw) : L"n/a"};
        kv[2] = {L"Est. peak power", hasPw ? wf(L"%.1f W", P->maxPw) : L"n/a"};
        kv[3] = {L"Avg while active", P->activeN ? wf(L"%.1f W", P->pwSum / P->activeN) : L"-"};
        kv[4] = {L"Dedicated memory", wf(L"%.0f MB", P->ded.empty() ? 0 : P->ded.back())};
        kv[5] = {L"Shared memory", wf(L"%.0f MB", P->shr.empty() ? 0 : P->shr.back())};
        kv[6] = {L"Peak load", wf(L"%.0f%%", P->maxLoad)};
        kv[7] = {L"PID", std::to_wstring(P->pid)};
    }
    int colW = (x1 - x0) / 4;
    for (int i = 0; i < 8; i++) {
        int cx = x0 + (i % 4) * colW, cy = y + (i / 4) * S(44);
        txt(dc, kv[i].k, cx, cy, colW, S(16), DT_LEFT, T->sub, fSm);
        txt(dc, kv[i].v, cx, cy + S(16), colW, S(26), DT_LEFT, T->text, fMed);
    }
    txt(dc, all ? L"Right-click a process on the left to give it a colour; coloured processes are stacked as lines in every graph above." : L"Per-process watts are estimates: no driver reports them. Share = board power above the idle floor x this process's share of GPU load.", x0, H - S(24), x1 - x0, S(16), DT_LEFT, T->sub, fSm);
}

static void paintAll(HDC dc, int W, int H) {
    fillRect(dc, {0, 0, W, H}, T->bg);
    paintLeft(dc, W, H);
    paintRight(dc, W, H);
}

// ============================================================ PNG writer (stored deflate), for --shot
static uint32_t crcT[256];
static void be32(std::vector<uint8_t>& v, uint32_t x) { for (int i = 3; i >= 0; i--) v.push_back((x >> (8 * i)) & 255); }
static void pngChunk(FILE* f, const char* t, const std::vector<uint8_t>& d) {
    std::vector<uint8_t> b(t, t + 4); b.insert(b.end(), d.begin(), d.end());
    uint32_t c = 0xffffffff; for (uint8_t x : b) c = crcT[(c ^ x) & 255] ^ (c >> 8);
    std::vector<uint8_t> len, cc; be32(len, (uint32_t)d.size()); be32(cc, c ^ 0xffffffff);
    fwrite(len.data(), 1, 4, f); fwrite(b.data(), 1, b.size(), f); fwrite(cc.data(), 1, 4, f);
}
static void writePng(const wchar_t* path, int W, int H, const std::vector<uint8_t>& bgra) {
    for (uint32_t n = 0; n < 256; n++) { uint32_t c = n; for (int k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >> 1) : c >> 1; crcT[n] = c; }
    std::vector<uint8_t> raw; raw.reserve((size_t)H * (W * 3 + 1));
    for (int j = 0; j < H; j++) { raw.push_back(0); for (int i = 0; i < W; i++) { const uint8_t* p = &bgra[((size_t)j * W + i) * 4]; raw.push_back(p[2]); raw.push_back(p[1]); raw.push_back(p[0]); } }
    std::vector<uint8_t> z{0x78, 0x01}; size_t pos = 0; uint32_t a = 1, b = 0;
    for (uint8_t x : raw) { a = (a + x) % 65521; b = (b + a) % 65521; }
    while (pos < raw.size()) { size_t n = std::min<size_t>(65535, raw.size() - pos); z.push_back(pos + n == raw.size()); z.push_back(n & 255); z.push_back(n >> 8); z.push_back(~n & 255); z.push_back((~n >> 8) & 255); z.insert(z.end(), raw.begin() + pos, raw.begin() + pos + n); pos += n; }
    be32(z, (b << 16) | a);
    FILE* f = _wfopen(path, L"wb"); if (!f) return;
    const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10}; fwrite(sig, 1, 8, f);
    std::vector<uint8_t> h; be32(h, W); be32(h, H); h.push_back(8); h.push_back(2); h.push_back(0); h.push_back(0); h.push_back(0);
    pngChunk(f, "IHDR", h); pngChunk(f, "IDAT", z); pngChunk(f, "IEND", {}); fclose(f);
}
static void shot(HWND hwnd) {
    RECT rc; GetClientRect(hwnd, &rc); int W = rc.right, H = rc.bottom;
    HDC sdc = GetDC(hwnd); HDC dc = CreateCompatibleDC(sdc);
    BITMAPINFO bi{}; bi.bmiHeader = {sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB};
    void* bits; HBITMAP bm = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0); SelectObject(dc, bm);
    paintAll(dc, W, H);
    writePng(shotPath, W, H, std::vector<uint8_t>((uint8_t*)bits, (uint8_t*)bits + (size_t)W * H * 4));
    DeleteObject(bm); DeleteDC(dc); ReleaseDC(hwnd, sdc);
}

// ============================================================ window
enum { ID_CLEAR = 100, ID_EXIT, ID_INT0 = 110, ID_SPAN0 = 120, ID_DAY = 130, ID_NIGHT, ID_IDLE = 140, ID_GPU0 = 200, ID_SETCOL = 300, ID_CLRCOL };
static const int INTERVALS[] = {250, 500, 1000, 2000, 5000}; static const int SPANS[] = {60, 300, 1800, 3600};
static const wchar_t* INT_NAMES[] = {L"250 ms", L"500 ms", L"1 s", L"2 s", L"5 s"}; static const wchar_t* SPAN_NAMES[] = {L"1 minute", L"5 minutes", L"30 minutes", L"60 minutes"};

static void refreshMenu() {
    for (int i = 0; i < 5; i++) CheckMenuItem(g_menu, ID_INT0 + i, MF_BYCOMMAND | (INTERVALS[i] == cfg.intervalMs ? MF_CHECKED : MF_UNCHECKED));
    for (int i = 0; i < 4; i++) CheckMenuItem(g_menu, ID_SPAN0 + i, MF_BYCOMMAND | (SPANS[i] == cfg.spanSec ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(g_menu, ID_DAY, MF_BYCOMMAND | (!cfg.night ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(g_menu, ID_NIGHT, MF_BYCOMMAND | (cfg.night ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(g_menu, ID_IDLE, MF_BYCOMMAND | (cfg.subIdle ? MF_CHECKED : MF_UNCHECKED));
    for (size_t i = 0; i < gpus.size(); i++) CheckMenuItem(g_menu, ID_GPU0 + (UINT)i, MF_BYCOMMAND | ((int)i == curGpu ? MF_CHECKED : MF_UNCHECKED));
}
static void applyTheme() {
    T = cfg.night ? &NIGHT : &DAY;
    BOOL dark = cfg.night; DwmSetWindowAttribute(g_hwnd, 20, &dark, sizeof dark);
    refreshMenu(); InvalidateRect(g_hwnd, nullptr, TRUE);
}
static void restartTimer() { SetTimer(g_hwnd, 1, cfg.intervalMs, nullptr); }
static void buildMenu() {
    g_menu = CreateMenu();
    HMENU file = CreatePopupMenu(); AppendMenuW(file, MF_STRING, ID_REC, L"Record log..."); AppendMenuW(file, MF_STRING, ID_CLEAR, L"Clear history"); AppendMenuW(file, MF_SEPARATOR, 0, nullptr); AppendMenuW(file, MF_STRING, ID_EXIT, L"Exit");
    HMENU set = CreatePopupMenu();
    HMENU pi = CreatePopupMenu(); for (int i = 0; i < 5; i++) AppendMenuW(pi, MF_STRING, ID_INT0 + i, INT_NAMES[i]);
    HMENU ps = CreatePopupMenu(); for (int i = 0; i < 4; i++) AppendMenuW(ps, MF_STRING, ID_SPAN0 + i, SPAN_NAMES[i]);
    HMENU th = CreatePopupMenu(); AppendMenuW(th, MF_STRING, ID_DAY, L"Day"); AppendMenuW(th, MF_STRING, ID_NIGHT, L"Night");
    HMENU gm = CreatePopupMenu(); for (size_t i = 0; i < gpus.size(); i++) AppendMenuW(gm, MF_STRING, ID_GPU0 + (UINT)i, gpus[i].name.c_str());
    AppendMenuW(set, MF_POPUP, (UINT_PTR)pi, L"Polling interval"); AppendMenuW(set, MF_POPUP, (UINT_PTR)ps, L"Graph time span");
    AppendMenuW(set, MF_POPUP, (UINT_PTR)th, L"Window mode"); AppendMenuW(set, MF_POPUP, (UINT_PTR)gm, L"GPU");
    AppendMenuW(set, MF_SEPARATOR, 0, nullptr); AppendMenuW(set, MF_STRING, ID_IDLE, L"Subtract idle power in per-process estimates");
    AppendMenuW(g_menu, MF_POPUP, (UINT_PTR)file, L"File"); AppendMenuW(g_menu, MF_POPUP, (UINT_PTR)set, L"Settings");
}
static void makeFonts() {
    auto mk = [](int h, int w) { return CreateFontW(-S(h), 0, 0, 0, w, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI"); };
    fUI = mk(13, FW_NORMAL); fSm = mk(12, FW_NORMAL); fBig = mk(26, FW_NORMAL); fMed = mk(17, FW_NORMAL);
}
static int g_dragSplit = 0; static int g_ctxIdx = -1;

static LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CREATE: g_hwnd = h; return 0;
    case WM_TIMER:
        if (w == 1) tick();
        else if (w == 2) { KillTimer(h, 2); shot(h); PostQuitMessage(0); }
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT rc; GetClientRect(h, &rc);
        HDC mem = CreateCompatibleDC(dc); HBITMAP bm = CreateCompatibleBitmap(dc, rc.right, rc.bottom); HGDIOBJ ob = SelectObject(mem, bm);
        paintAll(mem, rc.right, rc.bottom);
        BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, ob); DeleteObject(bm); DeleteDC(mem); EndPaint(h, &ps); return 0; }
    case WM_SIZE: { RECT rc; GetClientRect(h, &rc); scrollY = std::min(scrollY, maxScroll(rc.bottom)); InvalidateRect(h, nullptr, FALSE); return 0; }
    case WM_SETCURSOR: {
        POINT p; GetCursorPos(&p); ScreenToClient(h, &p);
        if (abs(p.x - cfg.splitX) < S(4)) { SetCursor(LoadCursor(nullptr, IDC_SIZEWE)); return TRUE; }
        break; }
    case WM_LBUTTONDOWN: {
        int x = (short)LOWORD(l), y = (short)HIWORD(l);
        if (abs(x - cfg.splitX) < S(4)) { g_dragSplit = 1; SetCapture(h); return 0; }
        if (x < cfg.splitX) {
            int r = hitRow(y);
            if (y < listTop()) {   // header: sort
                int nowX = cfg.splitX - S(118), maxX = cfg.splitX - S(62); int c = x < nowX - S(4) ? 0 : (x < maxX - S(4) ? 1 : 2);
                if (sortCol == c) sortAsc = !sortAsc; else { sortCol = c; sortAsc = (c == 0); }
                resort();
            } else if (r != -2) selIdx = r;
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0; }
    case WM_MOUSEMOVE:
        if (g_dragSplit) { RECT rc; GetClientRect(h, &rc); cfg.splitX = std::clamp((int)(short)LOWORD(l), S(220), (int)rc.right - S(420)); InvalidateRect(h, nullptr, FALSE); }
        return 0;
    case WM_LBUTTONUP: if (g_dragSplit) { g_dragSplit = 0; ReleaseCapture(); saveSetting(L"split", cfg.splitX); } return 0;
    case WM_MOUSEWHEEL: {
        RECT rc; GetClientRect(h, &rc); scrollY = std::clamp(scrollY - (int)(short)HIWORD(w) / WHEEL_DELTA * rowH() * 3, 0, maxScroll(rc.bottom)); InvalidateRect(h, nullptr, FALSE); return 0; }
    case WM_RBUTTONUP: {
        int x = (short)LOWORD(l), y = (short)HIWORD(l);
        if (x >= cfg.splitX) return 0;
        int r = hitRow(y); if (r < 0) return 0;
        g_ctxIdx = r; selIdx = r; InvalidateRect(h, nullptr, FALSE);
        HMENU pm = CreatePopupMenu(); AppendMenuW(pm, MF_STRING, ID_SETCOL, L"Set colour...");
        AppendMenuW(pm, MF_STRING | (procs[r].hasColor ? 0 : MF_GRAYED), ID_CLRCOL, L"Clear colour");
        POINT p{x, y}; ClientToScreen(h, &p); TrackPopupMenu(pm, TPM_RIGHTBUTTON, p.x, p.y, 0, h, nullptr); DestroyMenu(pm); return 0; }
    case WM_COMMAND: {
        int id = LOWORD(w);
        if (id == ID_EXIT) DestroyWindow(h);
        else if (id == ID_REC) { if (recFile) stopRecording(); else startRecording(); }
        else if (id == ID_CLEAR) { clearHistory(); InvalidateRect(h, nullptr, FALSE); }
        else if (id >= ID_INT0 && id < ID_INT0 + 5) { cfg.intervalMs = INTERVALS[id - ID_INT0]; saveSetting(L"interval", cfg.intervalMs); restartTimer(); refreshMenu(); }
        else if (id >= ID_SPAN0 && id < ID_SPAN0 + 4) { cfg.spanSec = SPANS[id - ID_SPAN0]; saveSetting(L"span", cfg.spanSec); refreshMenu(); InvalidateRect(h, nullptr, FALSE); }
        else if (id == ID_DAY || id == ID_NIGHT) { cfg.night = id == ID_NIGHT; saveSetting(L"night", cfg.night); applyTheme(); }
        else if (id == ID_IDLE) { cfg.subIdle = !cfg.subIdle; saveSetting(L"subIdle", cfg.subIdle); refreshMenu(); }
        else if (id >= ID_GPU0 && id < ID_GPU0 + 32) {
            clearHistory(); selectGpu(id - ID_GPU0); if (!demo) WritePrivateProfileStringW(L"ui", L"gpu", cfg.gpu.c_str(), iniPath.c_str()); refreshMenu(); InvalidateRect(h, nullptr, FALSE); }
        else if (id == ID_SETCOL && g_ctxIdx >= 0 && g_ctxIdx < (int)procs.size()) {
            static COLORREF custom[16] = {RGB(230,60,60), RGB(240,160,30), RGB(240,220,40), RGB(60,200,90), RGB(40,190,200), RGB(60,120,240), RGB(160,90,230), RGB(240,90,180)};
            CHOOSECOLORW cc{sizeof cc}; cc.hwndOwner = h; cc.lpCustColors = custom; cc.Flags = CC_FULLOPEN | CC_RGBINIT; cc.rgbResult = procs[g_ctxIdx].hasColor ? procs[g_ctxIdx].col : RGB(230, 60, 60);
            if (ChooseColorW(&cc)) {
                std::string nm = procs[g_ctxIdx].name; int ord = procs[g_ctxIdx].hasColor ? procs[g_ctxIdx].order : ++colorSeq;
                savedColors[nm] = {cc.rgbResult, ord};
                for (auto& p : procs) if (p.name == nm) { p.hasColor = true; p.col = cc.rgbResult; p.order = ord; }
                saveColors(); InvalidateRect(h, nullptr, FALSE);
            } }
        else if (id == ID_CLRCOL && g_ctxIdx >= 0 && g_ctxIdx < (int)procs.size()) {
            std::string nm = procs[g_ctxIdx].name; savedColors.erase(nm);
            for (auto& p : procs) if (p.name == nm) p.hasColor = false;
            saveColors(); InvalidateRect(h, nullptr, FALSE); }
        return 0; }
    case WM_DESTROY: stopRecording(); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int) {
    SetProcessDPIAware();
    HDC sdc = GetDC(nullptr); dpiS = GetDeviceCaps(sdc, LOGPIXELSX) / 96.0; ReleaseDC(nullptr, sdc);
    int argc; wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool nightArg = false; const wchar_t* recArg = nullptr;
    for (int i = 1; i < argc; i++) {
        std::wstring a = argv[i];
        if (a == L"--demo") demo = true;
        else if (a == L"--shot" && i + 1 < argc) shotPath = argv[++i];
        else if (a == L"--after" && i + 1 < argc) shotAfter = _wtoi(argv[++i]);
        else if (a == L"--night") nightArg = true;
        else if (a == L"--record" && i + 1 < argc) recArg = argv[++i];
        else if (a == L"--select" && i + 1 < argc) selectName = utf8(argv[++i]);
    }
    loadSettings();
    if (nightArg) cfg.night = true;
    makeFonts(); enumGpus();
    int pick = 0; for (size_t i = 0; i < gpus.size(); i++) if (gpus[i].name == cfg.gpu) pick = (int)i;
    if (cfg.gpu.empty()) for (size_t i = 0; i < gpus.size(); i++) if (gpus[i].vendor == 0x10DE) { pick = (int)i; break; }
    if (demo) { gpus.clear(); gpus.push_back({L"NVIDIA GeForce RTX 3080 Ti (demo)", "", 0x10DE, -1}); pick = 0; dedTotalMB = 12288; powerLimit = 333; cfg.intervalMs = 500; cfg.spanSec = 300; }
    selectGpu(pick);
    if (!demo && !initPdh()) { MessageBoxW(nullptr, L"Cannot open the 'GPU Engine' performance counters (needs a WDDM 2.0+ driver).", L"Dopplers GPU Mon", MB_ICONERROR); return 1; }
    if (demo) {
        g_names[9001] = "blender.exe"; g_names[9002] = "chrome.exe"; g_names[9003] = "ffmpeg.exe"; g_names[9004] = "dwm.exe";
        savedColors["blender.exe"] = {RGB(235, 64, 52), 1}; savedColors["ffmpeg.exe"] = {RGB(46, 184, 92), 2}; savedColors["chrome.exe"] = {RGB(240, 170, 30), 3};
        for (int i = 0; i < 440; i++) { Tick t; acquireDemo(t); applyTick(t); }
        if (!selectName.empty()) for (size_t i = 0; i < procs.size(); i++) if (procs[i].name == selectName) selIdx = (int)i;
    }

    WNDCLASSEXW wc{sizeof wc}; wc.lpfnWndProc = wndProc; wc.hInstance = hi; wc.lpszClassName = L"DopplersGpuMon";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.hIcon = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON, 32, 32, 0);
    wc.hIconSm = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, 0);
    RegisterClassExW(&wc);
    buildMenu();
    HWND hw = CreateWindowExW(0, wc.lpszClassName, L"Dopplers GPU Mon", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, S(1280), S(900), nullptr, g_menu, hi, nullptr);
    applyTheme(); refreshMenu();
    if (recArg) openRecording(recArg);
    ShowWindow(hw, SW_SHOW);
    restartTimer();
    if (shotPath) SetTimer(hw, 2, shotAfter * 1000, nullptr);
    MSG msg; while (GetMessageW(&msg, nullptr, 0, 0)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    return 0;
}
