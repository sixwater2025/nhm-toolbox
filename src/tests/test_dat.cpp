// 安全试写：只在 %TEMP%\nahitest 的 dat 副本上验证 补行 / 删行 / 从 zip 复原
// 用 NAHI_DAT 环境变量把数据层指到副本，绝不碰真实册子
#include <windows.h>
#include <cstdio>
#include <string>
#include <vector>
#include "nahi.h"

static std::wstring TempDir()
{
    wchar_t b[MAX_PATH]; GetTempPathW(MAX_PATH, b);
    std::wstring d = std::wstring(b) + L"nahitest";
    CreateDirectoryW(d.c_str(), NULL);
    return d;
}
static std::vector<BYTE> Bytes(const std::wstring& p)
{
    std::vector<BYTE> v; HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL,
                                               OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return v;
    DWORD sz = GetFileSize(h, NULL);
    v.resize(sz);
    DWORD got = 0;
    if (sz) ReadFile(h, &v[0], sz, &got, NULL);
    CloseHandle(h);
    v.resize(got);
    return v;
}
static int CountCRLF(const std::vector<BYTE>& b)
{
    int n = 0;
    for (size_t i = 0; i + 1 < b.size(); i++) if (b[i] == 13 && b[i + 1] == 10) n++;
    return n;
}
static std::string gBuf;
static void wOut(const std::wstring& s)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0, NULL, NULL);
    std::string u(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), &u[0], n, NULL, NULL);
    gBuf += u; gBuf += "\r\n";
}
static void Flush2File(const std::wstring& path)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w = 0; WriteFile(h, gBuf.data(), (DWORD)gBuf.size(), &w, NULL); CloseHandle(h);
}
static std::wstring S(const std::wstring& a, const std::wstring& b) { return a + b; }
static const std::wstring LSW(const wchar_t* s) { return std::wstring(s); }

int main()
{
    std::wstring dir = TempDir();
    std::wstring dat = dir + L"\\WhiteApps.dat";
    std::wstring src = L"C:\\ProgramData\\A-Volute\\A-Volute.Nahimic\\Modules\\Scheduled\\Configurator\\WhiteApps.dat";
    CopyFileW(src.c_str(), dat.c_str(), FALSE);
    SetEnvironmentVariableW(L"NAHI_DAT", dat.c_str());

    std::vector<BYTE> before = Bytes(dat);
    wOut(LSW(L"原始字节 = ") + std::to_wstring(before.size()) + L"，CRLF 行 = " + std::to_wstring(CountCRLF(before)));

    NahiRefresh(false);
    wOut(LSW(L"读册子 = ") + std::to_wstring(gN.lines.size()) + L" 行，手工 " +
         std::to_wstring(NahiCustomLineCount()) + L" 行，正本 " + std::to_wstring(NahiFactoryCount()) +
         L" 行，一致 = " + (gN.datEqualsFactory ? L"是" : L"否"));

    // 1) 补一行
    OpResult a = NahiAppendDat(L"测试游戏", L"testgame.exe");
    wOut(LSW(L"补行：") + (a.ok ? L"OK " : L"失败 ") + a.msg);
    std::vector<BYTE> after = Bytes(dat);
    wOut(LSW(L"补行后字节 = ") + std::to_wstring(after.size()) + L"，CRLF 行 = " + std::to_wstring(CountCRLF(after)));

    NahiRefresh(false);
    if (!gN.lines.empty()) wOut(LSW(L"末行内容 = ") + gN.lines.back().raw);
    wOut(LSW(L"补行后行数 = ") + std::to_wstring(gN.lines.size()) + L"，手工 " + std::to_wstring(NahiCustomLineCount()));

    // 2) 删掉这一行（应回到与原文件完全相同的字节）
    OpResult d = NahiRemoveDatLine((int)gN.lines.size());
    wOut(LSW(L"删行：") + (d.ok ? L"OK " : L"失败 ") + d.msg);
    std::vector<BYTE> back = Bytes(dat);
    wOut(LSW(L"删行后字节 = ") + std::to_wstring(back.size()) + L"，与原文件完全相同 = " +
         (back == before ? L"是" : L"否"));

    // 3) 从厂商 zip 复原到副本（真实复原走的就是这段）
    OpResult r = NahiRestoreDatFromFactory();
    wOut(LSW(L"从 zip 复原：") + (r.ok ? L"OK " : L"失败 ") + r.msg);
    std::vector<BYTE> fac = Bytes(dat);
    wOut(LSW(L"复原后字节 = ") + std::to_wstring(fac.size()) + L"，与原文件相同 = " +
         (fac == before ? L"是" : L"否"));

    // 4) 幂等：再补同一个 exe 不应写第二次
    OpResult a2 = NahiAppendDat(L"测试游戏", L"testgame.exe");
    NahiRefresh(false);
    OpResult a3 = NahiAppendDat(L"测试游戏", L"testgame.exe");
    wOut(LSW(L"重复补行：第一次 ") + (a2.ok ? L"OK" : L"失败") + L"，第二次 " +
         (a3.ok ? L"OK" : L"失败") + L"：" + a3.msg);
    wOut(LSW(L"重复后行数 = ") + std::to_wstring(gN.lines.size()));
    Flush2File(dir + L"\\result.txt");
    return 0;
}
