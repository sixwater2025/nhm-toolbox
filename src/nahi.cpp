// nahi.cpp —— 真实数据层
// 读/写 C:\ProgramData\A-Volute\...\WhiteApps.dat（Latin1 + CRLF）
// 读/写 HKLM\SOFTWARE\Nahimic\... 游戏识别表条目
// 启停 NahimicService
// 从厂商归档 C:\ProgramData\A-Volute\Archives\A-Volute.Nahimic.zip 取正本 dat
#include <windows.h>
#include <winsvc.h>
#include <tlhelp32.h>
#include <oleauto.h>
#include <zlib.h>
#include <string>
#include <vector>
#include <set>
#include <algorithm>
#include "nahi.h"

#ifdef _MSC_VER
#pragma comment(lib, "zlib.lib")   // MSVC 才有用；gcc 靠命令行 -lz，这里会被忽略
#endif

static std::wstring DatPathOnce()
{
    static std::wstring cached;
    if (!cached.empty()) return cached;
    wchar_t buf[1024] = {};
    DWORD n = GetEnvironmentVariableW(L"NAHI_DAT", buf, 1024);
    cached = (n > 0 && n < 1024) ? std::wstring(buf) : std::wstring(L"C:\\ProgramData\\A-Volute\\A-Volute.Nahimic\\Modules\\Scheduled\\Configurator\\WhiteApps.dat");
    return cached;
}
#define DAT_PATH (DatPathOnce().c_str())
static const wchar_t* ZIP_PATH = L"C:\\ProgramData\\A-Volute\\Archives\\A-Volute.Nahimic.zip";
static const char*    ZIP_ENTRY = "Modules/Scheduled/Configurator/WhiteApps.dat";
// 表路径默认是 HKLM 上 Nahimic 的识别表；测试时可用 NAHI_TABLE 指到别处（带 HKCU\ 前缀即改根）
static const wchar_t* TABLE_DEFAULT =
    L"SOFTWARE\\Nahimic\\A-Volute.Nahimic\\{703F89B6-57E8-4B2D-A4C1-F56E236D64FA}"
    L"\\{3F2BF6E8-A7FC-11E5-8367-F07959607BB1}";
static std::wstring TablePathOnce()
{
    static std::wstring cached;
    if (!cached.empty()) return cached;
    wchar_t buf[1024] = {};
    DWORD n = GetEnvironmentVariableW(L"NAHI_TABLE", buf, 1024);
    cached = (n > 0 && n < 1024) ? std::wstring(buf) : std::wstring(TABLE_DEFAULT);
    return cached;
}
static HKEY TableRoot()
{
    std::wstring t = TablePathOnce();
    if (t.rfind(L"HKCU\\", 0) == 0) return HKEY_CURRENT_USER;
    return HKEY_LOCAL_MACHINE;
}
static std::wstring TableSub()
{
    std::wstring t = TablePathOnce();
    if (t.rfind(L"HKCU\\", 0) == 0) return t.substr(5);
    return t;
}
#define TABLE (TableSub().c_str())
static const wchar_t* SUBPREFIX = L"{5026F826-A7FC-11E5-8367-F07959607BB1}, ";
static const wchar_t* VNAME = L"{5B6749F1-B86D-11E5-A837-0800200C9A66}";
static const wchar_t* VFLAG = L"{5B6749F2-B86D-11E5-A837-0800200C9A66}";
static const wchar_t* VPATH = L"{5B677100-B86D-11E5-A837-0800200C9A66}";
static const wchar_t* SVC   = L"NahimicService";

NahiState gN;

// ---------------------------------------------------------------- 基础
static std::wstring ToW(const std::string& s, UINT cp)
{
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(cp, 0, s.data(), (int)s.size(), NULL, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(cp, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}
static std::string ToA(const std::wstring& w, UINT cp)
{
    if (w.empty()) return "";
    int n = WideCharToMultiByte(cp, 0, w.data(), (int)w.size(), NULL, 0, NULL, NULL);
    std::string s(n, 0);
    WideCharToMultiByte(cp, 0, w.data(), (int)w.size(), &s[0], n, NULL, NULL);
    return s;
}
// dat 是「一字节一字符」的 Latin-1 文本，但厂商个别条目的名字写的是 UTF-8 字节。
// 读：先按 Latin-1 解，有高位字节再试一次严格 UTF-8；写：含 Latin-1 以外的字才按 UTF-8 落字节。
// 这样对原厂行是字节级 round-trip（UTF-8 名字读成中文、写回还是原字节；解不出的原样保留）。
static std::wstring ToW1252(const std::string& s)
{
    std::wstring w = ToW(s, 28591);
    bool high = false;
    for (size_t i = 0; i < w.size(); i++) if ((unsigned)w[i] > 127) { high = true; break; }
    if (!high) return w;
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), NULL, 0);
    if (n <= 0) return w;
    std::wstring u(n, 0);
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), &u[0], n);
    return u;
}
static std::string  ToA1252(const std::wstring& s)
{
    for (size_t i = 0; i < s.size(); i++)
        if ((unsigned)s[i] > 255) return ToA(s, CP_UTF8);
    return ToA(s, 28591);
}

static bool ReadAll(const wchar_t* path, std::vector<BYTE>& out)
{
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    bool ok = GetFileSizeEx(h, &sz) != 0;
    if (ok && sz.QuadPart > 0 && sz.QuadPart < (64LL << 20)) {
        out.resize((size_t)sz.QuadPart);
        DWORD got = 0;
        ok = ReadFile(h, out.data(), (DWORD)out.size(), &got, NULL) && got == out.size();
    } else ok = false;
    CloseHandle(h);
    return ok;
}

static DWORD gWriteErr = 0;   // 上一次写册子失败的原因，用来给用户说人话
static bool WriteAll(const wchar_t* path, const std::vector<BYTE>& data)
{
    gWriteErr = 0;
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) { gWriteErr = GetLastError(); return false; }
    DWORD put = 0;
    bool ok = WriteFile(h, data.data(), (DWORD)data.size(), &put, NULL) && put == data.size();
    if (!ok) gWriteErr = GetLastError();
    CloseHandle(h);
    return ok;
}
// 写册子失败时说清是哪种失败：权限不够是最常见的一种，直接把动作告诉用户
static std::wstring WriteErrHint()
{
    if (gWriteErr == ERROR_ACCESS_DENIED || gWriteErr == ERROR_PRIVILEGE_NOT_HELD)
        return L"（没有管理员权限：关掉本程序，右键 exe →「以管理员身份运行」再来）";
    if (gWriteErr)
        return L"（系统错误 " + std::to_wstring((int)gWriteErr) + L"）";
    return L"";
}

static std::wstring Trim(const std::wstring& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) a++;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) b--;
    return s.substr(a, b - a);
}
static void SplitFields(const std::wstring& raw, std::wstring& a, std::wstring& b,
                        std::wstring& c, std::wstring& d)
{
    std::wstring parts[4];
    int pi = 0;
    for (wchar_t ch : raw) {
        if (ch == L'|' && pi < 3) { pi++; continue; }
        parts[pi] += ch;
    }
    a = Trim(parts[0]); b = Trim(parts[1]); c = Trim(parts[2]); d = Trim(parts[3]);
}

std::wstring NahiExeName(const std::wstring& path)
{
    size_t i = path.find_last_of(L"\\/");
    return i == std::wstring::npos ? path : path.substr(i + 1);
}

static bool LowerEq(const std::wstring& a, const std::wstring& b)
{
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++)
        if (towlower(a[i]) != towlower(b[i])) return false;
    return true;
}

// ---------------------------------------------------------------- ZIP（只取一个文件）
static bool InflateRaw(const BYTE* src, size_t srcLen, std::vector<BYTE>& out, size_t hint)
{
    z_stream s{};
    if (inflateInit2(&s, -MAX_WBITS) != Z_OK) return false;
    out.resize(hint ? hint + 64 : 65536);
    s.next_in = (Bytef*)src;
    s.avail_in = (uInt)srcLen;
    int rc = Z_OK;
    for (;;) {
        if (s.total_out >= out.size()) out.resize(out.size() * 2);
        s.next_out = out.data() + s.total_out;
        s.avail_out = (uInt)(out.size() - s.total_out);
        rc = inflate(&s, Z_NO_FLUSH);
        if (rc == Z_STREAM_END) break;
        if (rc != Z_OK) { inflateEnd(&s); return false; }
        if (s.avail_in == 0 && s.avail_out > 0) break;
    }
    out.resize(s.total_out);
    inflateEnd(&s);
    return rc == Z_STREAM_END;
}

struct ZipHit { bool found = false; UINT method = 0; UINT64 csize = 0, usize = 0, dataOff = 0; WORD date = 0; };

static ZipHit FindZipEntry(const std::vector<BYTE>& zip, const char* want)
{
    ZipHit r;
    if (zip.size() < 22) return r;
    // 找 EOCD
    size_t eocd = std::string::npos;
    size_t lo = zip.size() > 66000 ? zip.size() - 66000 : 0;
    for (size_t i = zip.size() - 22 + 1; i-- > lo;) {
        if (zip[i] == 0x50 && zip[i + 1] == 0x4b && zip[i + 2] == 0x05 && zip[i + 3] == 0x06) { eocd = i; break; }
    }
    if (eocd == std::string::npos) return r;
    auto u16 = [&](size_t o) { return (UINT)*(WORD*)&zip[o]; };
    auto u32 = [&](size_t o) { return *(DWORD*)&zip[o]; };
    size_t cdCount = u16(eocd + 10);
    size_t cdOff = u32(eocd + 16);
    if (cdOff >= zip.size()) return r;
    size_t p = cdOff;
    for (size_t i = 0; i < cdCount && p + 46 <= zip.size(); i++) {
        if (!(zip[p] == 0x50 && zip[p + 1] == 0x4b && zip[p + 2] == 0x01 && zip[p + 3] == 0x02)) break;
        UINT method = u16(p + 10);
        UINT64 csize = u32(p + 20), usize = u32(p + 24);
        size_t nlen = u16(p + 28), elen = u16(p + 30), clen = u16(p + 32);
        size_t lho = u32(p + 42);
        std::string nm((char*)&zip[p + 46], nlen);
        if (nm == want && lho + 30 <= zip.size()) {
            size_t lnlen = u16(lho + 26), lelen = u16(lho + 28);
            r.found = true; r.method = method; r.csize = csize; r.usize = usize;
            r.dataOff = lho + 30 + lnlen + lelen;
            r.date = u16(p + 14);
            return r;
        }
        p += 46 + nlen + elen + clen;
    }
    return r;
}

static bool ExtractFactoryDat(std::vector<BYTE>& out, std::wstring* zipTime)
{
    std::vector<BYTE> zip;
    if (!ReadAll(ZIP_PATH, zip)) return false;
    ZipHit h = FindZipEntry(zip, ZIP_ENTRY);
    if (!h.found || h.dataOff + h.csize > zip.size()) return false;
    if (h.method == 0) {
        out.assign(zip.begin() + h.dataOff, zip.begin() + h.dataOff + h.csize);
    } else {
        if (!InflateRaw(&zip[h.dataOff], (size_t)h.csize, out, (size_t)h.usize)) return false;
    }
    if (zipTime) {
        WORD d = h.date;
        wchar_t b[32];
        swprintf_s(b, 32, L"%04d-%02d-%02d", 1980 + (d >> 9), (d >> 5) & 0xF, d & 0x1F);
        *zipTime = b;
    }
    return true;
}

// ---------------------------------------------------------------- dat
static void SplitLines(const std::wstring& text, std::vector<std::wstring>& out)
{
    std::wstring cur;
    for (wchar_t ch : text) {
        if (ch == L'\n') {
            if (!cur.empty() && cur.back() == L'\r') cur.pop_back();
            out.push_back(cur);
            cur.clear();
        } else cur += ch;
    }
    if (!cur.empty()) out.push_back(cur);
}

static bool ReadDat(std::vector<std::wstring>& lines, std::wstring* timeText)
{
    std::vector<BYTE> raw;
    if (!ReadAll(DAT_PATH, raw)) return false;
    std::string s(raw.begin(), raw.end());
    std::wstring txt = ToW1252(s);
    SplitLines(txt, lines);
    // 文件以 CRLF 结尾时 SplitLines 会多出一个空串，逻辑上行数不该算它
    while (!lines.empty() && Trim(lines.back()).empty()) lines.pop_back();
    if (timeText) {
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(DAT_PATH, GetFileExInfoStandard, &fad)) {
            FILETIME lt{}; SYSTEMTIME st{};
            FileTimeToLocalFileTime(&fad.ftLastWriteTime, &lt);
            FileTimeToSystemTime(&lt, &st);
            wchar_t b[32];
            swprintf_s(b, 32, L"%02d-%02d %02d:%02d", st.wMonth, st.wDay, st.wHour, st.wMinute);
            *timeText = b;
        }
    }
    return true;
}

// 备份只留最近 5 份，别在厂商目录里堆一屋子 .bak
static void PruneDatBackups()
{
    std::wstring full = DatPathOnce();
    size_t k = full.find_last_of(L'\\');
    if (k == std::wstring::npos) return;
    std::wstring dir = full.substr(0, k + 1);
    std::wstring pat = full + L".bak-*";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(pat.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    std::vector<std::pair<std::wstring, FILETIME>> all;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        all.push_back(std::make_pair(dir + fd.cFileName, fd.ftLastWriteTime));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (all.size() <= 5) return;
    std::sort(all.begin(), all.end(), [](const std::pair<std::wstring, FILETIME>& a,
                                         const std::pair<std::wstring, FILETIME>& b) {
        return CompareFileTime(&a.second, &b.second) > 0;   // 新的在前
    });
    for (size_t i = 5; i < all.size(); i++) DeleteFileW(all[i].first.c_str());
}

static bool WriteDat(const std::vector<std::wstring>& lines)
{
    // 备份一份（时间戳），只留最近 5 份
    SYSTEMTIME st{}; GetLocalTime(&st);
    wchar_t bak[MAX_PATH];
    swprintf_s(bak, MAX_PATH, L"%s.bak-%04d%02d%02d-%02d%02d%02d", DAT_PATH,
               st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    CopyFileW(DAT_PATH, bak, FALSE);
    PruneDatBackups();

    std::wstring txt;
    for (const auto& l : lines) { txt += l; txt += L"\r\n"; }
    std::string s = ToA1252(txt);
    std::vector<BYTE> out(s.begin(), s.end());
    return WriteAll(DAT_PATH, out);
}

// ---------------------------------------------------------------- 注册表
static int TailIndex(const std::wstring& key)
{
    size_t i = key.find_last_of(L',');
    if (i == std::wstring::npos) return 0;
    return _wtoi(key.c_str() + i + 1);
}

static std::wstring RegStr(HKEY k, const wchar_t* name)
{
    wchar_t buf[1024];
    DWORD sz = sizeof(buf), type = 0;
    if (RegQueryValueExW(k, name, NULL, &type, (LPBYTE)buf, &sz) == ERROR_SUCCESS && type == REG_SZ) {
        buf[(sz / 2) < 1023 ? (sz / 2) : 1023] = 0;
        return buf;
    }
    return L"";
}
static int RegNum(HKEY k, const wchar_t* name, int def)
{
    DWORD v = 0, sz = sizeof(v), type = 0;
    if (RegQueryValueExW(k, name, NULL, &type, (LPBYTE)&v, &sz) == ERROR_SUCCESS && type == REG_DWORD)
        return (int)v;
    return def;
}

static bool ReadTable(std::vector<EntryRow>& out)
{
    HKEY root = NULL;
    if (RegOpenKeyExW(TableRoot(), TABLE, 0, KEY_READ | KEY_WOW64_64KEY, &root) != ERROR_SUCCESS)
        return false;
    DWORD i = 0;
    wchar_t nm[512];
    for (;;) {
        DWORD nlen = 512;
        if (RegEnumKeyExW(root, i++, nm, &nlen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
        HKEY sub = NULL;
        if (RegOpenKeyExW(root, nm, 0, KEY_READ, &sub) != ERROR_SUCCESS) continue;
        EntryRow e;
        e.key = nm;
        e.idx = TailIndex(nm);
        e.name = RegStr(sub, VNAME);
        e.path = RegStr(sub, VPATH);
        e.flag = RegNum(sub, VFLAG, 0);
        e.exe = NahiExeName(e.path);
        RegCloseKey(sub);
        out.push_back(e);
    }
    RegCloseKey(root);
    return true;
}

// 「外面有人动过吗」的廉价指纹：登记表全部内容 + dat 的时间/大小。
// 游戏自己触发登记、服务自己清条目、用户手改 dat，都会让这个指纹变，UI 靠它做静默刷新。
unsigned long long NahiTableSig()
{
    unsigned long long h = 1469598103934665603ULL;   // FNV-1a 64
    auto mixW = [&](const std::wstring& s) {
        for (size_t i = 0; i < s.size(); i++) { h ^= (unsigned long long)s[i]; h *= 1099511628211ULL; }
        h ^= 0xFFFFULL; h *= 1099511628211ULL;
    };
    auto mixN = [&](long long v) { h ^= (unsigned long long)v; h *= 1099511628211ULL; };
    std::vector<EntryRow> es;
    bool ok = ReadTable(es);
    mixN(ok ? 1 : 0);
    mixN((long long)es.size());
    for (size_t i = 0; i < es.size(); i++) {
        mixN(es[i].idx); mixN(es[i].flag);
        mixW(es[i].name); mixW(es[i].path);
    }
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (GetFileAttributesExW(DAT_PATH, GetFileExInfoStandard, &fa)) {
        mixN((long long)fa.ftLastWriteTime.dwLowDateTime);
        mixN((long long)fa.ftLastWriteTime.dwHighDateTime);
        mixN((long long)fa.nFileSizeLow);
    }
    return h;
}

// ---------------------------------------------------------------- 服务
static DWORD SvcQuery(DWORD* stateOut)
{
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    if (!scm) return ERROR_ACCESS_DENIED;
    SC_HANDLE s = OpenServiceW(scm, SVC, SERVICE_QUERY_STATUS);
    if (!s) { CloseServiceHandle(scm); return GetLastError(); }
    SERVICE_STATUS st{};
    BOOL ok = QueryServiceStatus(s, &st);
    CloseServiceHandle(s);
    CloseServiceHandle(scm);
    if (ok && stateOut) *stateOut = st.dwCurrentState;
    return ok ? ERROR_SUCCESS : GetLastError();
}

static long long SvcUptime()
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return -1;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    long long up = -1;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"NahimicService.exe") == 0) {
                HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
                if (p) {
                    FILETIME c{}, e{}, k{}, u{};
                    if (GetProcessTimes(p, &c, &e, &k, &u)) {
                        ULARGE_INTEGER a; a.LowPart = c.dwLowDateTime; a.HighPart = c.dwHighDateTime;
                        FILETIME now{}; GetSystemTimeAsFileTime(&now);
                        ULARGE_INTEGER b; b.LowPart = now.dwLowDateTime; b.HighPart = now.dwHighDateTime;
                        up = (long long)((b.QuadPart - a.QuadPart) / 10000000ULL);
                    }
                    CloseHandle(p);
                }
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return up;
}

std::wstring NahiSvcStateText()
{
    DWORD st = 0;
    if (SvcQuery(&st) != ERROR_SUCCESS) return L"读不到（无权限？）";
    switch (st) {
    case SERVICE_RUNNING: return L"运行中";
    case SERVICE_STOPPED: return L"已停止";
    case SERVICE_START_PENDING: return L"启动中";
    case SERVICE_STOP_PENDING: return L"停止中";
    case SERVICE_PAUSED: return L"已暂停";
    default: return L"其他";
    }
}

// ---------------------------------------------------------------- 汇总刷新
void NahiRefresh(bool withService)
{
    gN = NahiState();
    gN.datPath = DAT_PATH;
    gN.zipPath = ZIP_PATH;

    std::vector<std::wstring> rawLines;
    gN.datOk = ReadDat(rawLines, &gN.datTime);

    std::set<std::wstring> factorySet;
    std::vector<BYTE> facBytes;
    if (ExtractFactoryDat(facBytes, &gN.zipTime)) {
        gN.factoryOk = true;
        std::string fs(facBytes.begin(), facBytes.end());
        std::vector<std::wstring> fl;
        SplitLines(ToW1252(fs), fl);
        for (auto& l : fl) { std::wstring t = Trim(l); if (!t.empty()) factorySet.insert(t); }
        gN.factoryLines = (int)factorySet.size();
    }

    int no = 0;
    for (auto& l : rawLines) {
        std::wstring t = Trim(l);
        if (t.empty()) continue;
        DatLine d;
        d.raw = t;
        d.no = ++no;
        SplitFields(t, d.name, d.exe, d.appid, d.plat);
        d.custom = gN.factoryOk && factorySet.find(t) == factorySet.end();
        gN.lines.push_back(d);
    }

    gN.tableOk = ReadTable(gN.entries);

    if (gN.factoryOk && gN.datOk) {
        std::vector<BYTE> now;
        ReadAll(DAT_PATH, now);
        gN.datEqualsFactory = (now == facBytes);
    }

    if (withService) {
        DWORD st = 0;
        if (SvcQuery(&st) == ERROR_SUCCESS) {
            gN.svcRunning = (st == SERVICE_RUNNING);
            gN.svcState = NahiSvcStateText();
            gN.svcUptimeSec = gN.svcRunning ? SvcUptime() : -1;
        } else {
            gN.svcState = L"读不到（无权限？）";
        }
    }
}

bool NahiIsAdmin()
{
    BOOL admin = FALSE;
    PSID sid = NULL;
    SID_IDENTIFIER_AUTHORITY auth = SECURITY_NT_AUTHORITY;
    if (AllocateAndInitializeSid(&auth, 2, SECURITY_BUILTIN_DOMAIN_RID,
                                 DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &sid)) {
        CheckTokenMembership(NULL, sid, &admin);
        FreeSid(sid);
    }
    return admin != FALSE;
}

int NahiCustomLineCount()
{
    int n = 0;
    for (auto& l : gN.lines) if (l.custom) n++;
    return n;
}
int NahiFactoryCount() { return gN.factoryLines; }

// ---------------------------------------------------------------- 写操作
// 册子按 Latin1 存储：超出 0xFF 的字符（中文等）会被写成 '?'，所以显示名退成 exe 名
static std::wstring Latin1Safe(const std::wstring& s)
{
    for (wchar_t ch : s) if (ch > 0xFF) return L"";
    return s;
}

OpResult NahiAppendDat(const std::wstring& name, const std::wstring& exe)
{
    OpResult r;
    std::vector<std::wstring> lines;
    if (!ReadDat(lines, nullptr)) { r.msg = L"读不到册子（管理员权限？）"; return r; }
    for (auto& l : lines) {
        std::wstring a, b, c, d;
        SplitFields(Trim(l), a, b, c, d);
        // 册子只按 exe 名比对（大小写不敏感），同名不同路径算同一行
        if (LowerEq(b, exe)) {
            r.ok = true;
            r.msg = L"册子里已有同名行（" + b + L"），不再重复补";
            return r;
        }
    }
    std::wstring shown = Latin1Safe(name);
    bool fellBack = shown.empty();
    if (fellBack) {
        shown = exe;
        size_t dot = shown.find_last_of(L'.');
        if (dot != std::wstring::npos && dot > 0) shown = shown.substr(0, dot);
        if (Latin1Safe(shown).empty()) shown = L"Custom";
    }
    lines.push_back(shown + L"|" + exe + L"|0||");
    if (!WriteDat(lines)) { r.msg = L"写册子失败" + WriteErrHint(); return r; }
    r.ok = true;
    r.msg = L"已补一行：" + shown + L"|" + exe + L"|0||";
    if (fellBack) r.msg += L"（册子只存拉丁字母，显示名用了 exe 名）";
    return r;
}

OpResult NahiRemoveDatLine(int lineNo)
{
    OpResult r;
    std::vector<std::wstring> lines;
    if (!ReadDat(lines, nullptr)) { r.msg = L"读不到册子"; return r; }
    // 重新按"非空行"编号
    std::vector<size_t> idx;
    for (size_t i = 0; i < lines.size(); i++) if (!Trim(lines[i]).empty()) idx.push_back(i);
    if (lineNo < 1 || lineNo > (int)idx.size()) { r.msg = L"行号越界"; return r; }
    std::wstring gone = Trim(lines[idx[lineNo - 1]]);
    lines.erase(lines.begin() + idx[lineNo - 1]);
    if (!WriteDat(lines)) { r.msg = L"写册子失败" + WriteErrHint(); return r; }
    r.ok = true;
    r.msg = L"已删掉这一行：" + gone;
    return r;
}

OpResult NahiSetFlag(int idx, int value)
{
    OpResult r;
    HKEY root = NULL;
    if (RegOpenKeyExW(TableRoot(), TABLE, 0, KEY_SET_VALUE | KEY_ENUMERATE_SUB_KEYS | KEY_WOW64_64KEY, &root) != ERROR_SUCCESS) {
        r.msg = L"打不开识别表键（管理员权限？）";
        return r;
    }
    DWORD i = 0; wchar_t nm[512]; bool done = false;
    for (;;) {
        DWORD nlen = 512;
        if (RegEnumKeyExW(root, i++, nm, &nlen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
        if (TailIndex(nm) != idx) continue;
        HKEY sub = NULL;
        if (RegOpenKeyExW(root, nm, 0, KEY_SET_VALUE, &sub) == ERROR_SUCCESS) {
            DWORD v = (DWORD)value;
            done = RegSetValueExW(sub, VFLAG, 0, REG_DWORD, (const BYTE*)&v, sizeof(v)) == ERROR_SUCCESS;
            RegCloseKey(sub);
        }
        break;
    }
    RegCloseKey(root);
    if (!done) { r.msg = L"没找到条目 " + std::to_wstring(idx) + L"，或写不进去"; return r; }
    r.ok = true;
    r.msg = L"条目 " + std::to_wstring(idx) + L" 的 flag 已写成 " + std::to_wstring(value) + L"（服务没动）";
    return r;
}

OpResult NahiEnsureEntry(const std::wstring& name, const std::wstring& exe,
                         const std::wstring& fullPath, std::wstring* actionOut)
{
    OpResult r;
    std::vector<EntryRow> before;
    if (!ReadTable(before)) {
        // 表键还不存在（极少数干净安装）：先建出来，当作空表继续
        HKEY mk = NULL;
        if (RegCreateKeyExW(TableRoot(), TABLE, 0, NULL, 0, KEY_SET_VALUE | KEY_WOW64_64KEY,
                            NULL, &mk, NULL) == ERROR_SUCCESS) { RegCloseKey(mk); before.clear(); }
        else { r.msg = L"打不开识别表键（管理员权限？）"; return r; }
    }
    const EntryRow* byPath = nullptr; const EntryRow* byName = nullptr;
    const EntryRow* byNameOn = nullptr;   // 同名但已经放行的（挑它改，别动错的那条）
    for (auto& e : before) {
        if (LowerEq(e.path, fullPath)) byPath = &e;
        else if (LowerEq(e.exe, exe)) {
            if (!byName) byName = &e;
            if (e.flag == 1 && !byNameOn) byNameOn = &e;
        }
    }
    const EntryRow* t = byPath ? byPath : (byNameOn ? byNameOn : byName);
    HKEY root = NULL;
    if (RegOpenKeyExW(TableRoot(), TABLE, 0, KEY_SET_VALUE | KEY_CREATE_SUB_KEY | KEY_WOW64_64KEY, &root) != ERROR_SUCCESS) {
        r.msg = L"识别表键打不开（管理员权限？）";
        return r;
    }
    if (t) {
        HKEY sub = NULL;
        if (RegOpenKeyExW(root, t->key.c_str(), 0, KEY_SET_VALUE, &sub) == ERROR_SUCCESS) {
            RegSetValueExW(sub, VNAME, 0, REG_SZ, (const BYTE*)name.c_str(), (DWORD)((name.size() + 1) * sizeof(wchar_t)));
            DWORD one = 1;
            RegSetValueExW(sub, VFLAG, 0, REG_DWORD, (const BYTE*)&one, sizeof(one));
            RegSetValueExW(sub, VPATH, 0, REG_SZ, (const BYTE*)fullPath.c_str(), (DWORD)((fullPath.size() + 1) * sizeof(wchar_t)));
            RegCloseKey(sub);
            r.ok = true;
            if (actionOut) *actionOut = L"复用已有条目 " + std::to_wstring(t->idx) + L"，路径写回并置 flag=1";
        } else r.msg = L"已有条目打不开";
    } else {
        int maxIdx = 0;
        for (auto& e : before) if (e.idx > maxIdx) maxIdx = e.idx;
        std::wstring key = SUBPREFIX + std::to_wstring(maxIdx + 1);
        HKEY sub = NULL;
        if (RegCreateKeyExW(root, key.c_str(), 0, NULL, 0, KEY_SET_VALUE, NULL, &sub, NULL) == ERROR_SUCCESS) {
            RegSetValueExW(sub, VNAME, 0, REG_SZ, (const BYTE*)name.c_str(), (DWORD)((name.size() + 1) * sizeof(wchar_t)));
            DWORD one = 1;
            RegSetValueExW(sub, VFLAG, 0, REG_DWORD, (const BYTE*)&one, sizeof(one));
            RegSetValueExW(sub, VPATH, 0, REG_SZ, (const BYTE*)fullPath.c_str(), (DWORD)((fullPath.size() + 1) * sizeof(wchar_t)));
            RegCloseKey(sub);
            r.ok = true;
            if (actionOut) *actionOut = L"新建条目 " + std::to_wstring(maxIdx + 1) + L"，flag=1";
        } else r.msg = L"建条目失败";
    }
    RegCloseKey(root);
    return r;
}

OpResult NahiDeleteEntry(int idx)
{
    OpResult r;
    HKEY root = NULL;
    if (RegOpenKeyExW(TableRoot(), TABLE, 0, KEY_ENUMERATE_SUB_KEYS | KEY_WOW64_64KEY, &root) != ERROR_SUCCESS) {
        r.msg = L"打不开识别表键"; return r;
    }
    DWORD i = 0; wchar_t nm[512]; bool done = false;
    for (;;) {
        DWORD nlen = 512;
        if (RegEnumKeyExW(root, i++, nm, &nlen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
        if (TailIndex(nm) != idx) continue;
        HKEY sub = NULL;
        if (RegOpenKeyExW(root, nm, 0, KEY_READ | KEY_WRITE, &sub) == ERROR_SUCCESS) {
            RegCloseKey(sub);
            done = RegDeleteTreeW(root, nm) == ERROR_SUCCESS;
        }
        break;
    }
    RegCloseKey(root);
    r.ok = done;
    r.msg = done ? (L"已删条目 " + std::to_wstring(idx)) : (L"删条目 " + std::to_wstring(idx) + L" 失败");
    return r;
}

OpResult NahiStopService()
{
    OpResult r;
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    if (!scm) { r.msg = L"打不开服务管理器"; return r; }
    SC_HANDLE s = OpenServiceW(scm, SVC, SERVICE_STOP | SERVICE_QUERY_STATUS);
    if (!s) { CloseServiceHandle(scm); r.msg = L"打不开 " + std::wstring(SVC); return r; }
    SERVICE_STATUS st{};
    BOOL sent = ControlService(s, SERVICE_CONTROL_STOP, &st);
    DWORD err = sent ? 0 : GetLastError();
    bool stopped = false;
    for (int i = 0; i < 80; i++) {
        if (!QueryServiceStatus(s, &st)) break;
        if (st.dwCurrentState == SERVICE_STOPPED) { stopped = true; break; }
        Sleep(100);
    }
    CloseServiceHandle(s);
    CloseServiceHandle(scm);
    if (stopped || err == ERROR_SERVICE_NOT_ACTIVE) { r.ok = true; r.msg = L"服务已停"; }
    else r.msg = L"停服务失败（错误 " + std::to_wstring(err) + L"）";
    return r;
}

OpResult NahiStartService()
{
    OpResult r;
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    if (!scm) { r.msg = L"打不开服务管理器"; return r; }
    SC_HANDLE s = OpenServiceW(scm, SVC, SERVICE_START | SERVICE_QUERY_STATUS);
    if (!s) { CloseServiceHandle(scm); r.msg = L"打不开 " + std::wstring(SVC); return r; }
    BOOL sent = StartServiceW(s, 0, NULL);
    DWORD err = sent ? 0 : GetLastError();
    SERVICE_STATUS st{};
    bool running = false;
    for (int i = 0; i < 100; i++) {
        if (!QueryServiceStatus(s, &st)) break;
        if (st.dwCurrentState == SERVICE_RUNNING) { running = true; break; }
        Sleep(100);
    }
    CloseServiceHandle(s);
    CloseServiceHandle(scm);
    if (running) { r.ok = true; r.msg = L"服务已起"; }
    else r.msg = L"起服务失败（错误 " + std::to_wstring(err) + L"）";
    return r;
}

// 清掉服务留下的"孤儿"进程：停服务只会带走 NahimicService.exe 自己，
// NahimicSvc64 / NahimicSvc32 / NahimicAPO4Volume 是独立的子进程，不会跟着退出。
// 不清的话，起服务时新的守护进程抢不到已经存在的管道，老的那份继续装死 → 控制台判"设备不受支持"。
OpResult NahiKillStrayDaemons()
{
    OpResult r;
    int killed = 0, failed = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) { r.msg = L"列进程失败"; return r; }
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            // NahimicService.exe 是服务本体，交给 SCM 停；这里只清不在服务名册里的独立进程
            if (_wcsicmp(pe.szExeFile, L"NahimicSvc64.exe") != 0 &&
                _wcsicmp(pe.szExeFile, L"NahimicSvc32.exe") != 0 &&
                _wcsicmp(pe.szExeFile, L"NahimicAPO4Volume.exe") != 0) continue;
            HANDLE h = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);
            if (!h) { failed++; continue; }
            if (TerminateProcess(h, 0)) {
                WaitForSingleObject(h, 1500);
                killed++;
            } else {
                failed++;
            }
            CloseHandle(h);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    r.ok = (failed == 0);
    r.msg = L"清掉残留进程 " + std::to_wstring(killed) + L" 个" +
            (failed ? (L"，" + std::to_wstring(failed) + L" 个清不掉（权限？）") : L"");
    return r;
}

// 重启服务「带清残留」版：停服务 → 清掉上一代三个守护 → 起服务 → 补齐到 3 个在岗。
// 为什么必须清：NahiRestartService 只停 NahimicService.exe 自己，三个守护是独立子进程不会跟着退，
// 旧的占着管道、新服务拉起的守护抢不到 → 工具判「孤儿守护」，再掉成「缺守护 2/3」，
// 用户只能再点一次「一键修复」才回绿（每次重启服务都会稳定复现，属于该服务的既有行为）。
// 修复链本来就含「清残留」这一步，这里把它并进重启，登记 / 补许可证 / 注入拦截都改用它。
OpResult NahiRestartServiceClean(int waitMs, long long* elapsedMs)
{
    OpResult r;
    ULONGLONG t0 = GetTickCount64();
    if (waitMs <= 0) waitMs = 20000;

    OpResult a = NahiStopService();
    if (!a.ok) {
        r.msg = L"停服务没成功（" + a.msg + L"），什么都没动";
        if (elapsedMs) *elapsedMs = (long long)(GetTickCount64() - t0);
        return r;
    }

    OpResult b = NahiKillStrayDaemons();          // 清上一代守护（服务已停，杀它们不会伤到正在跑的音频链）
    OpResult c = NahiStartService();
    if (!c.ok) {
        r.msg = L"服务没起起来（" + c.msg + L"）；" + b.msg;
        if (elapsedMs) *elapsedMs = (long long)(GetTickCount64() - t0);
        return r;
    }

    // 等三个守护到岗（正常 1~3 秒；最多等 waitMs）
    int dc = NahiDaemonCount();
    for (int i = 0; i < waitMs / 100 && dc < 3; i++) { Sleep(100); dc = NahiDaemonCount(); }

    // 还没到 3 个：按 /start all /product 只补缺的那几个
    std::wstring spawnMsg;
    if (dc < 3) {
        OpResult d = NahiSpawnDaemons();
        spawnMsg = L"；守护不足，补拉：" + d.msg;
        for (int i = 0; i < 80 && dc < 3; i++) { Sleep(100); dc = NahiDaemonCount(); }
    }

    r.ok = (dc >= 3);
    r.msg = std::wstring(L"服务已重启，") + b.msg + L"，守护 " + std::to_wstring(dc) + L"/3 在岗" + spawnMsg;
    if (!r.ok) r.msg += L"（不足 3 个）";
    if (elapsedMs) *elapsedMs = (long long)(GetTickCount64() - t0);
    return r;
}

OpResult NahiRestoreDatFromFactory()
{
    OpResult r;
    std::vector<BYTE> fac;
    if (!ExtractFactoryDat(fac, nullptr)) { r.msg = L"读不到厂商正本（Archives zip 不在或损坏）"; return r; }
    SYSTEMTIME st{}; GetLocalTime(&st);
    wchar_t bak[MAX_PATH];
    swprintf_s(bak, MAX_PATH, L"%s.bak-%04d%02d%02d-%02d%02d%02d-pre-pure", DAT_PATH,
               st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    CopyFileW(DAT_PATH, bak, FALSE);
    PruneDatBackups();
    if (!WriteAll(DAT_PATH, fac)) { r.msg = L"盖回册子失败（权限？）"; return r; }
    r.ok = true;
    r.msg = L"册子已回到厂商正本（" + std::to_wstring(fac.size()) + L" 字节）";
    return r;
}

// ---------------------------------------------------------------- 三个守护 + 控制台跳页
// 三个守护（NahimicSvc64 / Svc32 / APO4Volume）是普通用户态进程：
// 服务本体要管理员才停得动，但它们是按 /start all /product 由服务拉起的，
// 缺了直接用同样的命令行补回来就行（普通权限即可，不需要 UAC）。
static const wchar_t* kDaemon[3] = { L"NahimicSvc64.exe", L"NahimicSvc32.exe", L"NahimicAPO4Volume.exe" };

static void DaemonSet(std::set<std::wstring>* out)
{
    out->clear();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            for (int k = 0; k < 3; k++)
                if (_wcsicmp(pe.szExeFile, kDaemon[k]) == 0) out->insert(kDaemon[k]);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
}

int NahiDaemonCount()
{
    std::set<std::wstring> s;
    DaemonSet(&s);
    return (int)s.size();
}

OpResult NahiSpawnDaemons()
{
    OpResult r;
    std::set<std::wstring> have;
    DaemonSet(&have);
    wchar_t sys32[MAX_PATH] = {};
    wchar_t wow64[MAX_PATH] = {};
    GetSystemDirectoryW(sys32, MAX_PATH);
    GetSystemWow64DirectoryW(wow64, MAX_PATH);

    struct Plan { const wchar_t* dir; const wchar_t* exe; const wchar_t* arg; };
    Plan plan[3] = {
        { sys32, L"NahimicSvc64.exe",      L" /start all /product A-Volute.Nahimic" },
        { wow64, L"NahimicSvc32.exe",      L" /start all /product A-Volute.Nahimic" },
        { sys32, L"NahimicAPO4Volume.exe", L"" },
    };
    int started = 0, failed = 0;
    for (int i = 0; i < 3; i++) {
        if (have.count(plan[i].exe)) continue;
        if (!plan[i].dir[0]) { failed++; continue; }
        std::wstring full = std::wstring(plan[i].dir) + L"\\" + plan[i].exe;
        if (GetFileAttributesW(full.c_str()) == INVALID_FILE_ATTRIBUTES) { failed++; continue; }
        std::wstring cmd = L"\"" + full + L"\"" + plan[i].arg;
        std::vector<wchar_t> buf(cmd.begin(), cmd.end());
        buf.push_back(0);
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(full.c_str(), buf.data(), NULL, NULL, FALSE, 0, NULL,
                           plan[i].dir, &si, &pi)) {
            started++;
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        } else {
            failed++;
        }
    }
    if (started) Sleep(1500);
    int now = NahiDaemonCount();
    r.ok = (now >= 3) && (failed == 0);
    r.msg = L"补起 " + std::to_wstring(started) + L" 个，现在 " + std::to_wstring(now) + L"/3 在岗";
    if (failed) r.msg += L"（" + std::to_wstring(failed) + L" 个没起来）";
    return r;
}

// ---- 打开控制台并落到「声音追踪器」页 ----
// 控制台是 WinUI(UWP)，MSAA/IAccessible 在它身上只吐一个空壳，导航项名字全空；
// 只有 UIA 能看见（AutomationId = SoundTrackerItem）。mingw 没有 uiautomation.h，
// 所以这里直接用 CLSID/IID + vtable 槽位调 UIA COM（槽位固定）。
static DWORD PidOfName(const wchar_t* exe)
{
    DWORD pid = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, exe) == 0) { pid = pe.th32ProcessID; break; }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return pid;
}

struct FindCw { DWORD pid; HWND hwnd; };

static BOOL CALLBACK FindCoreWindowCb(HWND h, LPARAM lp)
{
    FindCw* f = (FindCw*)lp;
    DWORD p = 0;
    GetWindowThreadProcessId(h, &p);
    if (f->pid && p != f->pid) return TRUE;
    wchar_t cls[128] = {};
    GetClassNameW(h, cls, 128);
    if (wcscmp(cls, L"Windows.UI.Core.CoreWindow") != 0) return TRUE;
    f->hwnd = h;
    return FALSE;
}

// 控制台的界面窗口：桌面上直接是 CoreWindow；被 ApplicationFrameHost 托管时在壳里面
static HWND ConsoleWindow()
{
    DWORD pid = PidOfName(L"Nahimic3.exe");
    FindCw f{ pid, NULL };
    EnumWindows(FindCoreWindowCb, (LPARAM)&f);
    if (f.hwnd) return f.hwnd;
    HWND frame = FindWindowW(L"ApplicationFrameWindow", L"Nahimic");
    if (frame) {
        f.hwnd = NULL;
        EnumChildWindows(frame, FindCoreWindowCb, (LPARAM)&f);
        return f.hwnd;
    }
    return NULL;
}

static const CLSID NAHI_CLSID_UIA =
    { 0xff48dba4, 0x60ef, 0x4201, { 0xaa, 0x87, 0x54, 0x10, 0x3e, 0xef, 0x59, 0x4e } };
static const IID NAHI_IID_UIA =
    { 0x30cbe57d, 0xd9d0, 0x452a, { 0xab, 0x13, 0x7a, 0xc5, 0xac, 0x48, 0x25, 0xee } };

typedef HRESULT (WINAPI *PFN_Rel)(void*);
typedef HRESULT (WINAPI *PFN_EFH)(void*, HWND, void**);
typedef HRESULT (WINAPI *PFN_TRUE)(void*, void**);
typedef HRESULT (WINAPI *PFN_FINDALL)(void*, int, void*, void**);
typedef HRESULT (WINAPI *PFN_PV)(void*, int, VARIANT*);
typedef HRESULT (WINAPI *PFN_ARRLEN)(void*, int*);
typedef HRESULT (WINAPI *PFN_ARRGET)(void*, int, void**);
typedef HRESULT (WINAPI *PFN_PAT)(void*, int, void**);
typedef HRESULT (WINAPI *PFN_NOARG)(void*);

static std::wstring UiaStr(void* e, int id)
{
    VARIANT v;
    VariantInit(&v);
    if (FAILED(((PFN_PV)(*(void***)e)[10])(e, id, &v))) return L"";
    std::wstring s = (v.vt == VT_BSTR && v.bstrVal) ? v.bstrVal : L"";
    VariantClear(&v);
    return s;
}

// 在窗口里找到导航项并点它：先试 Invoke（ListViewItem 支持），不行再 SelectionItem.Select
static bool ClickNavItem(HWND w, void* uia, const wchar_t* aid, const wchar_t* namePart)
{
    void* root = NULL;
    if (FAILED(((PFN_EFH)(*(void***)uia)[6])(uia, w, &root)) || !root) return false;
    void* condT = NULL;
    ((PFN_TRUE)(*(void***)uia)[21])(uia, &condT);
    void* arr = NULL;
    bool hit = false;
    if (SUCCEEDED(((PFN_FINDALL)(*(void***)root)[6])(root, 4, condT, &arr)) && arr) {
        int n = 0;
        ((PFN_ARRLEN)(*(void***)arr)[3])(arr, &n);
        for (int i = 0; i < n && !hit; i++) {
            void* e = NULL;
            if (FAILED(((PFN_ARRGET)(*(void***)arr)[4])(arr, i, &e)) || !e) continue;
            bool mine = (UiaStr(e, 30011) == aid) ||
                        (!UiaStr(e, 30005).empty() && UiaStr(e, 30005).find(namePart) != std::wstring::npos);
            if (mine) {
                void* pat = NULL;
                if (SUCCEEDED(((PFN_PAT)(*(void***)e)[16])(e, 10000, &pat)) && pat) {
                    hit = SUCCEEDED(((PFN_NOARG)(*(void***)pat)[3])(pat));
                    ((PFN_Rel)(*(void***)pat)[2])(pat);
                }
                if (!hit) {
                    pat = NULL;
                    if (SUCCEEDED(((PFN_PAT)(*(void***)e)[16])(e, 10010, &pat)) && pat) {
                        hit = SUCCEEDED(((PFN_NOARG)(*(void***)pat)[3])(pat));
                        ((PFN_Rel)(*(void***)pat)[2])(pat);
                    }
                }
            }
            ((PFN_Rel)(*(void***)e)[2])(e);
        }
        ((PFN_Rel)(*(void***)arr)[2])(arr);
    }
    ((PFN_Rel)(*(void***)root)[2])(root);
    return hit;
}

OpResult NahiOpenSoundTracker()
{
    OpResult r;
    HINSTANCE h = ShellExecuteW(NULL, L"open", L"explorer.exe",
                                L"shell:AppsFolder\\A-Volute.Nahimic_w2gh52qy24etm!App",
                                NULL, SW_SHOWNORMAL);
    if ((INT_PTR)h <= 32) { r.msg = L"拉不起控制台"; return r; }

    void* uia = NULL;
    bool comOk = SUCCEEDED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED));
    if (comOk) CoCreateInstance(NAHI_CLSID_UIA, NULL, CLSCTX_INPROC_SERVER, NAHI_IID_UIA, &uia);

    bool done = false;
    HWND w = NULL;
    for (int t = 0; t < 40 && !done; t++) {
        Sleep(300);
        if (!w) w = ConsoleWindow();
        if (!w) continue;
        if (!uia) continue;
        done = ClickNavItem(w, uia, L"SoundTrackerItem", L"声音追踪");
    }
    if (uia) ((PFN_Rel)(*(void***)uia)[2])(uia);
    if (comOk) CoUninitialize();

    if (done) { r.ok = true; r.msg = L"控制台已开到「声音追踪器」"; }
    else if (!uia) { r.msg = L"控制台开了，但 UIA 用不了，没跳到声音追踪器"; }
    else { r.msg = L"控制台开了，但没找到「声音追踪器」那一项"; }
    return r;
}

// ---------------------------------------------------------------- 体检：服务 / 三守护 是不是同一代、够不够新
// 控制台报「此设备可能不受支持」的直接原因是它连不上 64 位守护，而守护和三件事有关：
// ① 在不在（3/3）；② 是不是服务本体这一代（早于服务的就是孤儿）；③ 刚起来那几秒 APO 还没注册完。
// 所以这里把「进程创建时间」也读出来，交给界面显示「正常 / 就绪中 x 秒 / 孤儿守护」。
static unsigned long long ProcStartOf(DWORD pid)
{
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return 0;
    FILETIME c, e, k, u;
    unsigned long long t = 0;
    if (GetProcessTimes(h, &c, &e, &k, &u)) {
        ULARGE_INTEGER v;
        v.LowPart = c.dwLowDateTime;
        v.HighPart = c.dwHighDateTime;
        t = v.QuadPart;
    }
    CloseHandle(h);
    return t;
}

// 一次快照、一次遍历，同时统计 4 个关键进程（服务 + 三守护）：各自的数量与最早的创建时间。
// 以前是「按名字找进程」每叫一次就开一次快照，体检一轮要 7 次（全机 300 多个进程列 7 遍，
// 空载白吃 3~4% 单核）。这里合并成一次遍历，语义不变：数量、最早创建时间都照旧算出来。
struct NahiProcScan
{
    int svcCount = 0, d64 = 0, d32 = 0, apo = 0;
    unsigned long long svcStart = 0, s64 = 0, s32 = 0, apoStart = 0;
};

static void ProcScanNahimic(NahiProcScan& r)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            int kind = 0;
            if (_wcsicmp(pe.szExeFile, L"NahimicService.exe") == 0) kind = 1;
            else if (_wcsicmp(pe.szExeFile, L"NahimicSvc64.exe") == 0) kind = 2;
            else if (_wcsicmp(pe.szExeFile, L"NahimicSvc32.exe") == 0) kind = 3;
            else if (_wcsicmp(pe.szExeFile, L"NahimicAPO4Volume.exe") == 0) kind = 4;
            else continue;
            unsigned long long t = ProcStartOf(pe.th32ProcessID);
            switch (kind) {
            case 1: r.svcCount++; if (t && (!r.svcStart || t < r.svcStart)) r.svcStart = t; break;
            case 2: r.d64++;      if (t && (!r.s64      || t < r.s64))      r.s64 = t;      break;
            case 3: r.d32++;      if (t && (!r.s32      || t < r.s32))      r.s32 = t;      break;
            default: r.apo++;     if (t && (!r.apoStart || t < r.apoStart)) r.apoStart = t; break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
}

NahiHealth NahiCheckHealth()
{
    NahiHealth h;
    NahiProcScan sc;
    ProcScanNahimic(sc);

    h.svcAlive = sc.svcCount > 0;
    h.svcStart = sc.svcStart;
    h.daemonCount = sc.d64 + sc.d32 + sc.apo;
    // 最早的那个守护决定「这一代守护是什么时候起来的」，和最贴近控制台的 Svc64 一起看
    unsigned long long mn = 0;
    if (sc.s64) mn = sc.s64;
    if (sc.s32 && (!mn || sc.s32 < mn)) mn = sc.s32;
    if (sc.apoStart && (!mn || sc.apoStart < mn)) mn = sc.apoStart;
    h.daemonOldest = mn;

    if (mn) {
        FILETIME nowft;
        GetSystemTimeAsFileTime(&nowft);
        ULARGE_INTEGER nowv;
        nowv.LowPart = nowft.dwLowDateTime;
        nowv.HighPart = nowft.dwHighDateTime;
        if (nowv.QuadPart > mn) h.ageSec = (int)((nowv.QuadPart - mn) / 10000000ULL);
    }

    // 容差 2 秒：服务和守护常在同一秒里起来，创建时间有几百毫秒抖动
    h.sameGen = (h.svcStart == 0 || mn == 0) ? (mn != 0) : (mn + 20000000ULL >= h.svcStart);
    h.ready = h.svcAlive && h.daemonCount >= 3 && h.sameGen && h.ageSec >= 8;
    h.waitSec = (h.ageSec >= 0 && h.ageSec < 8) ? (8 - h.ageSec) : 0;
    return h;
}

// ================= 注入拦截 =================
// 改名 + 重启服务 → 之后新起的进程不再被注入；改回原名 + 重启 → 立刻恢复。
// 期间服务与三守护照常起，雷达 / 桥接 / 控制台 / 声道选项都不受影响。
static const wchar_t* HOOK_DIRS[2] = {
    L"C:\\ProgramData\\A-Volute\\A-Volute.Nahimic\\Modules\\Scheduled\\",
    L"C:\\ProgramData\\A-Volute\\A-Volute.Nahimic\\Modules\\Scheduled\\x64\\",
};
static const wchar_t* HOOK_DLL = L"SysAudioHook2DaemonModule.dll";
static const wchar_t* HOOK_OFF = L"SysAudioHook2DaemonModule.dll.blocked";

static std::wstring HookPath(int i, bool off)
{
    return std::wstring(HOOK_DIRS[i]) + (off ? HOOK_OFF : HOOK_DLL);
}

bool NahiInjectBlocked()
{
    int on = 0, off = 0;
    for (int i = 0; i < 2; i++) {
        if (GetFileAttributesW(HookPath(i, false).c_str()) != INVALID_FILE_ATTRIBUTES) on++;
        if (GetFileAttributesW(HookPath(i, true).c_str()) != INVALID_FILE_ATTRIBUTES) off++;
    }
    return off > 0 && on == 0;      // 两处都改名了才算"拦着"
}

OpResult NahiSetInjectBlocked(bool block)
{
    OpResult r;
    bool on = false, off = false;
    for (int i = 0; i < 2; i++) {
        if (GetFileAttributesW(HookPath(i, false).c_str()) != INVALID_FILE_ATTRIBUTES) on = true;
        if (GetFileAttributesW(HookPath(i, true).c_str()) != INVALID_FILE_ATTRIBUTES) off = true;
    }
    if (block && !on && off) { r.ok = true; r.msg = L"已经是拦截状态，没动"; return r; }
    if (!block && on && !off) { r.ok = true; r.msg = L"已经是原厂状态，没动"; return r; }

    // 拦截：把 .dll 改成 .blocked；恢复：把 .blocked 改回 .dll
    int moved = 0, fail = 0;
    for (int i = 0; i < 2; i++) {
        std::wstring src = HookPath(i, !block);
        std::wstring dst = HookPath(i, block);
        if (GetFileAttributesW(src.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        if (MoveFileExW(src.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING)) moved++;
        else fail++;
    }
    if (moved == 0 && fail == 0) {
        r.msg = L"两处钩子文件都没找到（这台机器的 Nahimic 版本可能不一样）";
        return r;
    }
    if (fail) {
        // 半拦半放最难受：已经改过去的先全部改回来，保持原样
        for (int i = 0; i < 2; i++) {
            std::wstring back = HookPath(i, block);
            std::wstring orig = HookPath(i, !block);
            if (GetFileAttributesW(back.c_str()) != INVALID_FILE_ATTRIBUTES &&
                GetFileAttributesW(orig.c_str()) == INVALID_FILE_ATTRIBUTES)
                MoveFileExW(back.c_str(), orig.c_str(), MOVEFILE_REPLACE_EXISTING);
        }
        r.msg = L"改文件名失败 " + std::to_wstring(fail) + L" 个（文件被占用，多半是游戏或控制台开着），已还原";
        return r;
    }

    // 改完必须重启服务：钩子是 NahimicSvc 加载的，不重启就还是旧的注入链
    OpResult s1 = NahiStopService();
    OpResult k  = NahiKillStrayDaemons();
    OpResult s2 = NahiStartService();
    // 这里只等「服务在跑 + 三守护齐」就返回，不等那 8 秒就绪 —— 那 8 秒是给"开控制台"用的，
    // 让用户点一下开关干等十秒毫无意义；界面上「控制台体检」会自己显示"就绪中 Ns"。
    bool ready = false;
    for (int i = 0; i < 24; i++) {
        Sleep(400);
        NahiHealth h = NahiCheckHealth();
        if (h.svcAlive && h.daemonCount >= 3) { ready = true; break; }
        if (i == 8 && h.daemonCount < 3) { NahiSpawnDaemons(); }
    }
    if (!s1.ok || !s2.ok) {
        r.msg = L"文件改好了 " + std::to_wstring(moved) + L" 个，但服务没能重启：" + s2.msg;
        return r;
    }
    r.ok = true;
    r.msg = (block ? L"注入已拦截" : L"注入已恢复") + std::wstring(L"（改了 ") + std::to_wstring(moved) +
            (ready ? L" 个文件，服务已重启并就绪）" : L" 个文件，服务已重启，守护还在补）");
    return r;
}
