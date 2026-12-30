// 条目读写的安全试跑：把识别表指到 HKCU\Software\NahimicTest 下，不碰真表
#include <windows.h>
#include <string>
#include <vector>
#include "nahi.h"

static std::string gBuf;
static void out(const std::wstring& s)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0, NULL, NULL);
    std::string u(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), &u[0], n, NULL, NULL);
    gBuf += u; gBuf += "\r\n";
}
static void flush(const wchar_t* p)
{
    HANDLE h = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w = 0; WriteFile(h, gBuf.data(), (DWORD)gBuf.size(), &w, NULL); CloseHandle(h);
}

int main()
{
    SetEnvironmentVariableW(L"NAHI_TABLE",
        L"HKCU\\Software\\NahimicTest\\{703F89B6-57E8-4B2D-A4C1-F56E236D64FA}\\{3F2BF6E8-A7FC-11E5-8367-F07959607BB1}");
    // dat 指到临时副本，免得读到真册子影响判断
    wchar_t tmp[MAX_PATH]; GetTempPathW(MAX_PATH, tmp);
    std::wstring dat = std::wstring(tmp) + L"nahitest\\WhiteApps.dat";
    SetEnvironmentVariableW(L"NAHI_DAT", dat.c_str());

    // 清掉上一次的测试键
    std::wstring keyPath = L"Software\\NahimicTest";
    RegDeleteTreeW(HKEY_CURRENT_USER, keyPath.c_str());

    NahiRefresh(false);
    out(L"初始条目数 = " + std::to_wstring(gN.entries.size()));

    std::wstring act;
    OpResult r1 = NahiEnsureEntry(L"Test Game", L"testgame.exe", L"D:\\Games\\Test\\testgame.exe", &act);
    NahiRefresh(false);
    out(std::wstring(L"新建条目：") + (r1.ok ? L"OK " : L"失败 ") + act + L"，条目数 = " + std::to_wstring(gN.entries.size()));
    for (auto& e : gN.entries) out(L"  idx=" + std::to_wstring(e.idx) + L" name=" + e.name +
                                   L" flag=" + std::to_wstring(e.flag) + L" path=" + e.path);

    // 同一个 exe 换路径（模拟「先登记错启动器、再登记真游戏」）
    OpResult r2 = NahiEnsureEntry(L"Test Game", L"TESTGAME.EXE", L"E:\\Real\\testgame.exe", &act);
    NahiRefresh(false);
    out(std::wstring(L"同名改路径：") + (r2.ok ? L"OK " : L"失败 ") + act + L"，条目数 = " + std::to_wstring(gN.entries.size()));
    for (auto& e : gN.entries) out(L"  idx=" + std::to_wstring(e.idx) + L" flag=" + std::to_wstring(e.flag) + L" path=" + e.path);

    // 再登记第三条，确认序号 = 最大 +1
    OpResult r3 = NahiEnsureEntry(L"Other", L"other.exe", L"E:\\Other\\other.exe", &act);
    NahiRefresh(false);
    out(std::wstring(L"第三条：") + (r3.ok ? L"OK " : L"失败 ") + act + L"，条目数 = " + std::to_wstring(gN.entries.size()));

    // 改 flag
    int idxFirst = gN.entries.empty() ? 1 : gN.entries[0].idx;
    OpResult r4 = NahiSetFlag(idxFirst, 0);
    NahiRefresh(false);
    out(std::wstring(L"改 flag：") + (r4.ok ? L"OK " : L"失败 ") + r4.msg);

    // 删一条
    OpResult r5 = NahiDeleteEntry(idxFirst);
    NahiRefresh(false);
    out(std::wstring(L"删条目：") + (r5.ok ? L"OK " : L"失败 ") + r5.msg + L"，剩 " + std::to_wstring(gN.entries.size()));

    flush(L"reg_result.txt");
    return 0;
}
