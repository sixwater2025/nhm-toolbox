// 桥接内核冒烟测试：起桥 3 秒读状态，然后停桥，输出到 UTF-8 文件
#include <windows.h>
#include <string>
#include "bridge.h"

static std::string gBuf;
static void out(const std::wstring& s)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0, NULL, NULL);
    std::string u(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), &u[0], n, NULL, NULL);
    gBuf += u; gBuf += "\r\n";
}

int main()
{
    wchar_t list[4096] = {};
    int n = BridgeListRender(list, 4096);
    out(L"端点 " + std::to_wstring(n) + L" 个：\n" + list);

    int rc = BridgeStart(L"Steam Streaming Speakers", L"Nahimic");
    out(L"BridgeStart 返回 " + std::to_wstring(rc));
    Sleep(2000);
    BridgeStatus st{};
    BridgeGetStatus(&st);
    out(L"running=" + std::to_wstring(st.running) + L" srcCh=" + std::to_wstring(st.srcCh) +
        L" dstCh=" + std::to_wstring(st.dstCh) + L" rate=" + std::to_wstring(st.rate) +
        L" in=" + std::to_wstring(st.inFrames) + L" out=" + std::to_wstring(st.outFrames) +
        L" drop=" + std::to_wstring(st.dropped) + L" starve=" + std::to_wstring(st.starve));
    out(L"src=" + std::wstring(st.srcName) + L" dst=" + std::wstring(st.dstName));
    out(L"msg=" + std::wstring(st.msg));

    BridgeStop();
    Sleep(300);
    out(L"停桥后 running=" + std::to_wstring(BridgeIsRunning()));

    HANDLE h = CreateFileW(L"bridge_test.txt", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD w = 0; WriteFile(h, gBuf.data(), (DWORD)gBuf.size(), &w, NULL); CloseHandle(h);
    }
    return 0;
}
