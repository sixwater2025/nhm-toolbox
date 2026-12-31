// Shell.cpp —— 雷达适配器 · 初版程序（Win32 + GDI+，单 exe，真功能）
//  两栏：左窄栏（桥接 + 登记新游戏大按钮） / 右宽栏（手工登记册 + 原厂名册）
//            中(选中目标 + LOG + 登记新游戏) + 右(桥接 + 服务状态)
// 真读写：WhiteApps.dat、游戏识别表条目、NahimicService、Archives 正本 zip、8ch 桥接
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <gdiplus.h>
#include <winsvc.h>
#include <tlhelp32.h>
#include <string>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <vector>
#include <cwctype>
#include <utility>
#include <set>
#include <map>
#include <algorithm>
#include "bridge.h"
#include "nahi.h"

using namespace Gdiplus;

// ---------------------------------------------------------------- 基础
static float S = 1.0f;
static const wchar_t* FONT = L"Microsoft YaHei UI";
static const wchar_t* MONO = L"Consolas";

static Bitmap* gCache = NULL;
static bool gDirty = true;
static int gCacheW = 0, gCacheH = 0;
static HWND gHwnd = NULL;

static Color C(int r, int g, int b) { return Color(255, (BYTE)r, (BYTE)g, (BYTE)b); }
static const Color KBG     = C(8, 14, 24);
static const Color KPANEL  = C(13, 21, 34);
static const Color KCARD   = C(18, 28, 44);
static const Color KCARD2  = C(23, 35, 58);
static const Color KLINE   = C(30, 46, 71);
static const Color KLINE2  = C(43, 64, 98);
static const Color KTX     = C(230, 237, 247);
static const Color KDIM    = C(132, 150, 176);
static const Color KDIM2   = C(90, 107, 133);
static const Color KCY     = C(43, 201, 240);
static const Color KWARN   = C(255, 184, 77);
static const Color KBAD    = C(255, 92, 114);
static const Color KOK     = C(43, 217, 166);
static const Color KSTBG   = C(15, 42, 52);
static const Color KBADBG  = C(58, 26, 34);
static const Color KWGBG   = C(42, 35, 19);
static const Color KSELBG  = C(26, 34, 48);
static const Color KBTNBG  = C(18, 60, 78);
static const Color KBTNBG2 = C(16, 40, 60);
static const Color KOV     = C(4, 9, 15);

static RectF R(float x, float y, float w, float h) { return RectF(x * S, y * S, w * S, h * S); }

// ===== 多语言查表（实验）=====
// 界面上所有文字最后都从 Text / TextW / MeasureText / Fmt 这几个出口画出去，
// 所以在出口把「中文原文」换成译文就够了，几千个调用点一个字都不用改。
// 语言包放在 exe 同目录的 lang\<代码>.ini，一行一条「原文=译文」，UTF-8，可手改、可自己加语言。
// 查不到条目就照原样显示中文，缺译不影响程序跑。
static std::map<std::wstring, std::wstring> gLang;
static std::wstring gLangCode = L"zh-CN";
static std::wstring Tr(const std::wstring& s)
{
    if (gLang.empty()) return s;
    std::map<std::wstring, std::wstring>::const_iterator it = gLang.find(s);
    return (it == gLang.end()) ? s : it->second;
}

// 日志行大多是「中文前缀：具体内容」拼出来的，整条查不到条目。
// 这里拆出第一个全角冒号前的部分单独查表，前缀翻了、后面原样带过去。
static std::wstring TrLog(const std::wstring& s)
{
    if (gLang.empty()) return s;
    size_t p = s.find(L'\uff1a');
    if (p == std::wstring::npos || p > 24) return Tr(s);
    std::map<std::wstring, std::wstring>::const_iterator it = gLang.find(s.substr(0, p + 1));
    if (it == gLang.end()) return Tr(s);
    return it->second + s.substr(p + 1);
}

static std::wstring Fmt(const wchar_t* fmt, ...)
{
    std::wstring f2 = Tr(fmt);      // 格式串本身也可以翻：%d 条 → %d items
    wchar_t b[2048];
    va_list ap; va_start(ap, fmt);
    _vsnwprintf_s(b, 2048, _TRUNCATE, f2.c_str(), ap);
    va_end(ap);
    return b;
}
static void DbgLog(const std::wstring& s)
{
    // 常开：exe 同目录写 NHMToolbox.log，方便把日志直接交给 AI 排查问题
    const bool kWriteLog = true;   // 用户要求：排查期间一直开着，等他说关再改回 false
    if (!kWriteLog) return;
    wchar_t dir[MAX_PATH] = L"";
    GetModuleFileNameW(NULL, dir, MAX_PATH);
    wchar_t* p = wcsrchr(dir, L'\\');
    if (p) *(p + 1) = 0;
    std::wstring f = std::wstring(dir) + L"NHMToolbox.log";
    HANDLE h = CreateFileW(f.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    SetFilePointer(h, 0, NULL, FILE_END);
    SYSTEMTIME st{}; GetLocalTime(&st);
    wchar_t tmp[2400];
    swprintf_s(tmp, 2400, L"[%02d:%02d:%02d] %s\r\n", st.wHour, st.wMinute, st.wSecond, s.c_str());
    int n = WideCharToMultiByte(CP_UTF8, 0, tmp, -1, NULL, 0, NULL, NULL);
    if (n > 1) {
        std::string u((size_t)n, 0);
        WideCharToMultiByte(CP_UTF8, 0, tmp, -1, &u[0], n, NULL, NULL);
        DWORD put = 0;
        WriteFile(h, u.c_str(), (DWORD)(u.size() - 1), &put, NULL);
    }
    CloseHandle(h);
}

static std::wstring NowHMS()
{
    SYSTEMTIME st{}; GetLocalTime(&st);
    return Fmt(L"%02d:%02d:%02d", st.wHour, st.wMinute, st.wSecond);
}

// ---------------------------------------------------------------- 界面状态
struct LogItem { std::wstring t; };
struct Target {
    std::wstring name, exe, path;
    int lineNo = 0;   // 许可证行号（0 = 许可证没这行）
    int idx = 0;      // 登记槽位号（注册表里那串「, N」的 N，可能真的是 0）
    bool reg = false; // 这条在注册表里到底有没有登记（不能拿 idx==0 当没有）
    int flag = 0;
    bool custom = false;
    bool newEnt = false;  // 许可证里是原厂行，但登记是我们之后建的（可删/可改回）
    int cat = 0;          // 0 原厂许可 / 1 手工许可（许可证行在，但靠的不是那个平台那份） / 2 我们自己的（许可证没这行）
};
struct DevItem {
    std::wstring name;
    std::wstring id;          // 端点 ID：切声道要用它
    int ch = 0, rate = 0;
    int maxCh = 0;            // 这张卡最多能到几声道（探出来的）
    int savCh = 0;            // 停用/拔掉的卡：系统里存着它上次的声道数（读注册表属性，不是我们的缓存）
    int declCh = 0;           // 驱动"声明的"上限（读 KS 过滤器；停用的虚拟卡也读得到，但不等于真能切）
    int state = 1;            // 1=在用 2=已停用 8=未插入
    int builtin = 0;          // 1=机器自己那块喇叭（硬件驱动 + 形态是扬声器），界面标「原生」
};

// 声道数叫法：跟 Windows「扬声器配置」那张表一致（立体声 / 四声道 / 5.1 / 7.1）
static std::wstring ChName(int ch)
{
    switch (ch) {
    case 2: return Tr(L"立体声");
    case 4: return Tr(L"四声道");
    case 6: return L"5.1";
    case 8: return L"7.1";
    }
    if (ch > 0) return Fmt(L"%d 声道", ch);
    return L"—";
}

// 运行中的程序（抓真实进程用）
struct RunApp {
    std::wstring exe, path;
    unsigned long long size = 0;
    bool inDat = false;
    bool win = false;     // 它现在有没有开着窗口（没有的属于托盘/后台）
};

enum Modal { M_NONE = 0, M_ADD, M_PURE, M_DEV, M_HELP, M_PROC, M_RES, M_ARPICK, M_REPAIRLOC, M_DISCLAIM, M_DOC, M_LANG };

struct Ui {
    int sel = -1;
    int handScroll = 0, facScroll = 0;
    bool facCollapsed = true;    // 许可证整块折叠（默认收起：刚打开只看到登记册）
    bool handCollapsed = false;  // 登记册折叠：收起时列表一格不画，这块高度让给下面
    bool brCollapsed = true;     // 桥接卡折叠（默认收起；桥接在跑时强制展开，别把「停止」藏起来）
    int facHover = -1;       // 鼠标悬停的许可证组头行
    int handHover = -1;      // 鼠标悬停的登记册行（同一套：命中现算、只刷那一行）
    int modal = M_NONE;
    int docKind = 1;             // 长文弹层看的是哪一份：0 = 手写版 / 1 = AI 版 / 2 = 免责声明全文
    float docScroll = 0;         // 长文弹层已经滚了多少（逻辑像素）
    int docBack = 0;             // 长文弹层从哪儿进来的：0 = ? 选择窗 / 1 = 启动免责弹层
    int langBack = 0;            // 语言选择窗从哪儿进来的：0 = ? 选择窗 / 1 = 启动免责弹层（关掉得退回去，不能算同意）
    std::vector<std::wstring> log;
    std::vector<DevItem> devs;
    int devSel = -1;
    int devTop = 0;                // 「选声卡」列表滚到第几个（滚轮翻页用）
    int procTop = 0;               // 「抓运行中的程序」列表滚到第几个
    int procFor = 0;               // 「抓运行中的程序」这次给谁用：0 = 登记新游戏 / 1 = 补登+准许
    // 补登+准许 现场（M_REPAIRLOC 弹窗挑选期间暂存，挑完接着跑）
    std::wstring repName, repExe;
    bool repNeedRestart = false;
    int arTop = 0;                 // 「让哪个程序走桥接」列表滚到第几个
    bool arRuns = false;           // 挑人框现在看的是"运行中的程序"（false = 登记册里的游戏）
    bool bridgeOn = false;
    bool latOsd = false;           // 屏幕上那个延迟浮窗开着没有
    bool dscNoMore = false;         // 免责声明里那颗「下次不再显示」勾没勾（默认不勾：得用户自己点，不能替他关）
    bool dscReadAll = false;        // 这次开程序里，免责全文有没有滚到过最底部（没读到底就不给点同意）
    BridgeStatus bs{};
    // 登记
    std::wstring addPath, addName;
    std::wstring addHint;           // 选完文件后那句说明（自证兜底 / 这目录以前跑过谁），空=用默认文案
    std::wstring addShow;          // 用户自己看到的那个名字（可在弹窗里改，落到 NHMToolbox.ini 的 [names]）
    std::wstring addOrig;          // 你原本选的那个（被自动换成别的时留底，可改回）
    bool addSwapped = false;
    int addStep = 0;
    bool addDone = false, addOk = false;
    std::wstring addMsg;
    // 恢复纯净
    bool pureDeep = false;
    int pureStep = 0;
    bool pureDone = false, pureOk = false;
    std::vector<std::wstring> pureRes;
    int pureDelCount = 0;
    // Nahimic 修复（控制台报「设备不受支持」时用）
    int fixState = 0;              // 0 没跑过 / 1 修好了 / 3 没修好
    bool fixBusy = false;
    bool injBlocked = false;       // Nahimic 注入现在被拦着没有（点「拦截注入」后为真）
    bool injBusy = false;          // 正在切换（改名 + 重启服务）
    std::wstring svcTxt = L"…";    // 控制台体检那一格的实时状态
    int svcLevel = 0;              // 0 正常 / 1 就绪中 / 2 会报不受支持 / 3 读不到
    // 提示条
    std::wstring toast;
    ULONGLONG toastUntil = 0;
    std::set<std::wstring> facOpen;   // 登记册里展开的重复 exe 组
    // 结果弹窗（成功/失败一句话，取代常驻 LOG）
    bool resOk = true;
    std::wstring resTitle, resBody;
} ui;

// ---- 延迟（实时数字 + 屏幕浮窗）----
#define WM_LATOSD_TICK (WM_APP + 102)
#define WM_INJDONE     (WM_APP + 103)   // 「注入拦截」后台线程干完了，回来让 UI 收尾
#define WM_FIXDONE     (WM_APP + 104)   // 「一键修复」后台线程干完了，回来让 UI 收尾
static HWND gOsdWnd = NULL;
static double gLatCapMs = 0, gLatRingMs = 0, gLatRenMs = 0, gLatTotalMs = 0;
static ULONGLONG gLastAudioTick = 0;
static int gOsdX = -99999, gOsdY = -99999;   // 浮窗自己的位置（拖着走时更新）
static float gOsdScale = 1.0f;               // 浮窗字号倍率（主界面滑条调，落在 NHMToolbox.ini 的 [osd]）
static RectF gRectOsdTrack(0, 0, 0, 0);      // 主界面里那条“浮窗大小”滑轨（物理像素）
static bool gSliderDrag = false;             // 正按着滑条拖
static float gSzRowX = 0, gSzRowW = 0, gSzRowY = 0;   // 滑条那一行的位置（只在拖动时局部重画用）
static const float OSD_SMIN = 0.30f, OSD_SMAX = 2.40f;   // 浮窗字号倍率范围
static int gOsdWpx = 0, gOsdHpx = 0;         // 浮窗实际像素尺寸（按文字量出来）

static std::vector<Target> gRows;

// 统一配置读写（实现在后面 WriteUtf8File 之后）：exe 同目录只有一个 NHMToolbox.ini
struct CfgSec;
static std::wstring CfgGet(const std::wstring& sec, const std::wstring& key, const std::wstring& def);
static void CfgSet(const std::wstring& sec, const std::wstring& key, const std::wstring& val);
static std::vector<std::pair<std::wstring, std::wstring>> CfgGetSection(const std::wstring& sec);
static void CfgSetSection(const std::wstring& sec, const std::vector<std::pair<std::wstring, std::wstring>>& kv);

// 两个列表的可滚范围与矩形（绘制时写入，滚轮用）
static int   gHandMaxScroll = 0, gHandRows = 0;
static int   gFacMaxScroll = 0, gFacRows = 0;
static RectF gRectHand{}, gRectFac{};

// 登记册也走像素缓动（跟许可证一致，别再整行跳）
static int   gHandScrollPx = 0;       // 当前像素偏移
static int   gHandTargetPx = 0;       // 缓动终点
static int   gHandMaxScrollPx = 0;    // 可滚上限
static bool  gHandAnim = false;       // 缓动定时器是否在跑

// 滚动做法：缓动目标 + 位图自搬 + 局部重绘
static int   gFacTarget = 0;          // 缓动终点（px）
static bool  gFacAnim = false;        // 缓动定时器是否在跑
static RECT  gFacInnerPx{};           // 名册可搬区域（px，缓存位图坐标）
static RECT  gHandListPx{};           // 手工登记册整块（px，局部重绘用）
static bool  gPerfLog = false;        // 设 RADAR_PERF=1 时打印每帧耗时
static int   gPerfFrames = 0;
static double gPerfMs = 0;
static double gPerfDraw = 0, gPerfBlit = 0;
static float gBandTop = -1, gBandBot = -1;  // 局部重绘的上下边界（逻辑单位，-1=不限）
static unsigned long long gExtSig = 0;      // 上次刷新时登记表+dat 的指纹（外面变了就静默重扫）
static int gExtTick = 0;                     // 每秒定时器里数到 3 就查一次指纹
static int gSvcTick = 0;                     // 数到 2 就瞄一眼服务状态
static int gDevTick = 0;                     // 选声卡弹窗开着时，数到 2 就重扫一遍声卡列表

struct Hit { std::wstring id; RectF r; };
static std::vector<Hit> gHitMain, gHitRight, gHitModal;

static bool gSuppressHits = false;    // 局部重绘时只画像素、不重建命中表
static void HitAdd(std::vector<Hit>& v, const std::wstring& id, RectF r) {
    if (gSuppressHits) return;
    Hit h; h.id = id; h.r = r; v.push_back(h);
}
static bool InRect(RectF r, float x, float y)
{
    return x >= r.X && x <= r.X + r.Width && y >= r.Y && y <= r.Y + r.Height;
}

static void Log(const std::wstring& s)
{
    ui.log.push_back(NowHMS() + L"  " + TrLog(s));
    if (ui.log.size() > 300) ui.log.erase(ui.log.begin());
}
static void Toast(const std::wstring& s)
{
    ui.toast = s;
    ui.toastUntil = GetTickCount64() + 2000;   // 两秒够读，别赖在屏幕上
    gDirty = true;                             // 提示条画在缓存里，得让缓存重画一次才看得见
    if (gHwnd) InvalidateRect(gHwnd, NULL, FALSE);
}

// ---------------------------------------------------------------- 绘制工具
static void RoundRect(Graphics& g, RectF rc, float radius, Color fill, bool stroke, Color sc, float sw)
{
    if (rc.Width <= 0 || rc.Height <= 0) return;
    float d = radius * 2;
    if (d > rc.Width) d = rc.Width;
    if (d > rc.Height) d = rc.Height;
    GraphicsPath p;
    p.AddArc(rc.X, rc.Y, d, d, 180, 90);
    p.AddArc(rc.X + rc.Width - d, rc.Y, d, d, 270, 90);
    p.AddArc(rc.X + rc.Width - d, rc.Y + rc.Height - d, d, d, 0, 90);
    p.AddArc(rc.X, rc.Y + rc.Height - d, d, d, 90, 90);
    p.CloseFigure();
    SolidBrush b(fill);
    g.FillPath(&b, &p);
    if (stroke) { Pen pen(sc, sw); g.DrawPath(&pen, &p); }
}
static void FillRect(Graphics& g, RectF rc, Color c)
{
    SolidBrush b(c);
    g.FillRectangle(&b, rc);
}
static void Dot(Graphics& g, float cx, float cy, float r, Color c)
{
    SolidBrush b(c);
    g.FillEllipse(&b, cx * S - r * S, cy * S - r * S, r * 2 * S, r * 2 * S);
}
// 译文放不下时按宽度等比缩字号（下限 78%），实在不行才走原来的省略号。
// 只在外语模式生效：中文模式下 gLang 是空的，直接返回原字号，零开销。
static float FitSize(Graphics& g, FontFamily& ff, const std::wstring& ts, float size, bool bold, float w)
{
    if (gLang.empty() || ts.empty() || w <= 0) return size;
    Font probe(&ff, size * S, bold ? FontStyleBold : FontStyleRegular, UnitPixel);
    StringFormat mf;
    mf.SetFormatFlags(StringFormatFlagsNoWrap);
    RectF need;
    g.MeasureString(ts.c_str(), (INT)ts.size(), &probe, RectF(0, 0, 100000 * S, 400 * S), &mf, &need);
    float avail = w * S;
    if (avail < 1.0f || need.Width < 1.0f) return size;
    float k = avail / need.Width;
    if (k >= 0.995f) return size;
    if (k < 0.78f) k = 0.78f;
    return size * k;
}
static void Text(Graphics& g, const std::wstring& s, float x, float y, float w, float h,
                 float size, Color c, bool bold = false, StringAlignment align = StringAlignmentNear,
                 const wchar_t* fam = NULL)
{
    FontFamily ff(fam ? fam : FONT);
    std::wstring ts = Tr(s);
    Font font(&ff, FitSize(g, ff, ts, size, bold, w) * S, bold ? FontStyleBold : FontStyleRegular, UnitPixel);
    SolidBrush br(c);
    StringFormat fmt;
    fmt.SetAlignment(align);
    fmt.SetLineAlignment(StringAlignmentNear);
    fmt.SetFormatFlags(StringFormatFlagsNoWrap);
    fmt.SetTrimming(StringTrimmingEllipsisCharacter);
    g.DrawString(ts.c_str(), (INT)ts.size(), &font, RectF(x * S, y * S, w * S, h * S), &fmt, &br);
}
static void TextW(Graphics& g, const std::wstring& s, float x, float y, float w, float h,
                  float size, Color c, bool bold = false, StringAlignment align = StringAlignmentNear)
{
    FontFamily ff(FONT);
    Font font(&ff, size * S, bold ? FontStyleBold : FontStyleRegular, UnitPixel);
    SolidBrush br(c);
    StringFormat fmt;
    fmt.SetFormatFlags(StringFormatFlagsLineLimit);
    fmt.SetTrimming(StringTrimmingEllipsisWord);
    fmt.SetLineAlignment(StringAlignmentNear);
    fmt.SetAlignment(align);
    std::wstring ts = Tr(s);
    g.DrawString(ts.c_str(), (INT)ts.size(), &font, RectF(x * S, y * S, w * S, h * S), &fmt, &br);
}
// 按给定宽度折行后的高度（免责那句提示要按译文长短调卡片高度，不能写死）
static float MeasureTextH(Graphics& g, const std::wstring& t, float size, float w, bool bold = false)
{
    FontFamily ff(FONT);
    Font font(&ff, size * S, bold ? FontStyleBold : FontStyleRegular, UnitPixel);
    StringFormat fmt;
    RectF out;
    std::wstring tt = Tr(t);
    g.MeasureString(tt.c_str(), (INT)tt.size(), &font, RectF(0, 0, w * S, 4000 * S), &fmt, &out);
    return out.Height / S;
}
static float MeasureText(Graphics& g, const std::wstring& t, float size, bool bold = false)
{
    FontFamily ff(FONT);
    Font font(&ff, size * S, bold ? FontStyleBold : FontStyleRegular, UnitPixel);
    StringFormat fmt;
    fmt.SetFormatFlags(StringFormatFlagsNoWrap);
    RectF out;
    std::wstring tt = Tr(t);
    g.MeasureString(tt.c_str(), (INT)tt.size(), &font, RectF(0, 0, 4000 * S, 60 * S), &fmt, &out);
    return out.Width / S;
}
// 名字太长时按可用宽度截断 + 省略号，别让文字被框硬切在半个字上
static std::wstring EllipText(Graphics& g, std::wstring t, float size, float maxW)
{
    t = Tr(t);                      // 先换译文，再按译文的实际宽度量
    if (maxW <= 8) return t;
    if (MeasureText(g, t, size) <= maxW - 4) return t;
    while (!t.empty()) {
        t.resize(t.size() - 1);
        if (MeasureText(g, t + L"\u2026", size) <= maxW - 4) return t + L"\u2026";
    }
    return L"\u2026";
}
// fixedW>0 时按给定宽度画（让「原生」「已停用」「没插上」三个标签一样宽高，不随字数变）
static void Badge(Graphics& g, float x, float y, const std::wstring& t, Color fg, Color bg,
                  float size = 9.f, float fixedW = 0.f, float maxW = 0.f)
{
    float w = (fixedW > 0.f) ? fixedW : (12 + MeasureText(g, t, size) + 6);
    // maxW>0：给固定落点的徽章封顶。译文一长（德语、俄语那种）整枚框会冲出栏宽压到别处，
    // 宁可截成省略号，也不让框越界。
    std::wstring txt = t;
    if (maxW > 0.f && w > maxW) { w = maxW; txt = EllipText(g, t, size, w - 12); }
    RoundRect(g, R(x, y, w, 17), 3, bg, true, fg, 1.0f);
    Text(g, txt, x + 5, y + 1, w - 7, 15, size, fg, false, StringAlignmentCenter);
}
static void Chip(Graphics& g, std::vector<Hit>& hits, float x, float y, const std::wstring& t,
                 Color fg, Color bg, Color bd, const std::wstring& id, float size = 10.5f)
{
    float w = 16 + MeasureText(g, t, size);
    RectF r = R(x, y, w, 20);
    RoundRect(g, r, 4, bg, true, bd, 1.0f);
    Text(g, t, x + 6, y + 2, w - 8, 16, size, fg, false, StringAlignmentCenter);
    if (!id.empty()) HitAdd(hits, id, r);
}
// 行尾标签框：可给宽度，高 25、字 12（跟平台框一个尺寸）
static void TagChip(Graphics& g, std::vector<Hit>& hits, float x, float y, float w,
                    const std::wstring& t, Color fg, Color bg, Color bd, const std::wstring& id)
{
    RectF r = R(x, y, w, 25);
    RoundRect(g, r, 3, bg, true, bd, 1.0f);
    Text(g, t, x, y + 3, w, 19, 12, fg, false, StringAlignmentCenter);
    if (!id.empty()) HitAdd(hits, id, r);
}
static const float HAND_ROW_H = 46;   // 登记册行高（名字一行 + 下面小字标「许可证第 N 行」）

// ---------------------------------------------------------------- 派生
static const EntryRow* FindEntryByExe(const std::wstring& exe)
{
    for (size_t i = 0; i < gN.entries.size(); i++)
        if (_wcsicmp(gN.entries[i].exe.c_str(), exe.c_str()) == 0) return &gN.entries[i];
    return NULL;
}
static const EntryRow* FindPassingEntry(const std::wstring& exe)
{
    for (size_t i = 0; i < gN.entries.size(); i++)
        if (_wcsicmp(gN.entries[i].exe.c_str(), exe.c_str()) == 0 && gN.entries[i].flag == 1)
            return &gN.entries[i];
    return NULL;
}
static bool DatHasExe(const std::wstring& exe, DatLine* outLine)
{
    for (size_t i = 0; i < gN.lines.size(); i++)
        if (_wcsicmp(gN.lines[i].exe.c_str(), exe.c_str()) == 0) {
            if (outLine) *outLine = gN.lines[i];
            return true;
        }
    return false;
}

// ---- 原厂名 → 中文对照（只有通行译名才写，没译名的留英文）
struct ZhPair { const wchar_t* en; const wchar_t* zh; };
static const ZhPair kZh[] = {
    { L"ARK: Survival Evolved", L"方舟：生存进化" },
    { L"Arma 3", L"武装突袭 3" },
    { L"Battlefield 4", L"战地 4" },
    { L"Borderlands 2", L"无主之地 2" },
    { L"Counter-Strike: Source", L"反恐精英：起源" },
    { L"Dark Souls 2", L"黑暗之魂 2" },
    { L"Dark Souls 3", L"黑暗之魂 3" },
    { L"DayZ", L"DayZ" },
    { L"Dying Light", L"消逝的光芒" },
    { L"Elite Dangerous", L"精英：危险" },
    { L"Fallout 4", L"辐射 4" },
    { L"Grand Theft Auto V", L"侠盗猎车手 V" },
    { L"Left 4 Dead 2", L"求生之路 2" },
    { L"Mass Effect 3 Legendary Edition", L"质量效应 3 传奇版" },
    { L"Monster Hunter World", L"怪物猎人：世界" },
    { L"Overwatch", L"守望先锋" },
    { L"Payday 2", L"收获日 2" },
    { L"Sea of Thieves", L"盗贼之海" },
    { L"Team Fortress 2", L"军团要塞 2" },
    { L"World of Tanks", L"坦克世界" },
    { L"Chivalry 2", L"骑士精神 2" },
    { L"Naraka Bladepoint", L"永劫无间" },
    { L"Nahimic 3", L"Nahimic 3（本家）" },
    { L"God of War", L"战神" },
    { L"Serious Sam: Siberian Mayhem", L"英雄萨姆：西伯利亚狂想曲" },
    { L"The Anacrusis", L"无形者" },
    { L"Call of Duty", L"使命召唤" },
    { L"Resident Evil 4", L"生化危机 4" },
    { L"Atomic Heart", L"原子之心" },
    { L"Returnal™", L"死亡回归" },
    { L"High On Life", L"High On Life" },
    { L"Back 4 Blood", L"喋血复仇" },
    { L"Cyberpunk 2077", L"赛博朋克 2077" },
    { L"Fortnite", L"堡垒之夜" },
    { L"Apex Legends", L"Apex 英雄" },
    { L"DOOM Eternal", L"毁灭战士：永恒" },
    { L"Sniper Elite 5", L"狙击精英 5" },
    { L"Amnesia: Rebirth", L"失忆症：重生" },
    { L"Dying Light 2", L"消逝的光芒 2" },
    { L"Metal: Hellsinger", L"金属：地狱歌者" },
    { L"Witchfire", L"女巫之火" },
    { L"PAYDAY3", L"收获日 3" },
    { L"Overwatch 2", L"守望先锋 2" },
    { L"Borderlands Game of the Year Enhanced", L"无主之地 年度增强版" },
    { L"Black Myth: Wukong", L"黑神话：悟空" },
    { L"Helldivers 2", L"绝地潜兵 2" },
    { L"PUBG: BATTLEGROUNDS", L"绝地求生" },
    { L"Rainbow Six Siege X", L"彩虹六号：围攻 X" },
    { L"Call of Duty®", L"使命召唤" },
    { L"Marvel Rivals", L"漫威争锋" },
    { L"Delta Force", L"三角洲行动" },
    { L"Dead by Daylight", L"黎明杀机" },
    { L"Battlefield™ 6", L"战地 6" },
    { L"ARC Raiders", L"ARC Raiders" },
    { L"Arena Breakout: Infinite", L"暗区突围：无限" },
    { L"Calabiyau", L"卡拉彼丘" },
    { L"CalabiYau", L"卡拉彼丘" },
    { L"Calabiyau-Win64-Shipping", L"卡拉彼丘" },
    { L"left4dead2", L"求生之路 2" },
    { L"b1", L"黑神话：悟空" },
    { L"DeltaForceClient", L"三角洲行动" },
    { L"TslGame", L"绝地求生" },
    { L"helldivers2", L"绝地潜兵 2" },
    { L"cod", L"使命召唤" },
    { L"bf6", L"战地 6" },
    { L"PioneerGame", L"ARC Raiders" },
    { L"UAGame", L"暗区突围：无限" },
    { L"Oregon-Win64-Shipping", L"High On Life" },
    { L"r5apex", L"Apex 英雄" },
    { L"Marvel-Win64-Shipping", L"漫威争锋" },
    { L"Anacrusis-Win64-Shipping", L"无形者" },
    { L"AtomicHeart-Win64-Shipping", L"原子之心" },
    { L"Metal.exe", L"金属：地狱歌者" },
    { L"Witchfire-Win64-Shipping", L"女巫之火" },
    { L"PAYDAY3Client-Win64-Shipping", L"收获日 3" },
    { L"DeadByDaylight-Win64-Shipping", L"黎明杀机" },
    { L"RainbowSix", L"彩虹六号：围攻 X" },
    { L"SamSM", L"英雄萨姆：西伯利亚狂想曲" },
    { L"GoW", L"战神" },
};

static std::wstring StripMarks(std::wstring s)
{
    std::wstring o;
    for (wchar_t c : s) if (c != 0x2122 && c != 0x00AE && c != 0x00A9) o += c;
    while (!o.empty() && (o.back() == L' ' || o.back() == L'\t')) o.pop_back();
    while (!o.empty() && (*o.begin() == L' ' || *o.begin() == L'\t')) o.erase(o.begin());
    return o;
}
static std::wstring ZhName(const std::wstring& en)
{
    std::wstring key = StripMarks(en);
    for (size_t i = 0; i < sizeof(kZh) / sizeof(kZh[0]); i++)
        if (_wcsicmp(StripMarks(kZh[i].en).c_str(), key.c_str()) == 0) return kZh[i].zh;
    return L"";
}

// ---- 第 4 列 → 平台名（"" = 不显示徽章）
static bool AllHex32(const std::wstring& s)
{
    if (s.size() != 32) return false;
    for (size_t i = 0; i < s.size(); i++) {
        wchar_t c = s[i];
        if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F'))) return false;
    }
    return true;
}

// 名字好看一点：去掉 .exe 和 UE 的 -Win64-Shipping 尾巴
static std::wstring NiceName(std::wstring n)
{
    if (n.size() > 4 && _wcsicmp(n.c_str() + n.size() - 4, L".exe") == 0) n = n.substr(0, n.size() - 4);
    static const wchar_t* sfx[] = { L"-Win64-Shipping", L"-Win64-Shipping-Win64" };
    for (int i = 0; i < 2; i++) {
        size_t L = wcslen(sfx[i]);
        if (n.size() > L && _wcsicmp(n.c_str() + n.size() - L, sfx[i]) == 0) { n = n.substr(0, n.size() - L); break; }
    }
    return n;
}
// ---- 自己起的显示名：NHMToolbox.ini 的 [names] 段，一行一条「exe=名字」（UTF-8，可手改）
//      只影响界面显示；dat 的 name 列和登记条目的 name 仍写英文安全名，厂商侧照旧能匹配
static std::map<std::wstring, std::wstring> gUserName;
static std::wstring NsLower(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }
static std::wstring ReadUtf8File(const std::wstring& path)
{
    std::string bytes;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD sz = GetFileSize(h, NULL), got = 0;
        if (sz != INVALID_FILE_SIZE && sz > 0 && sz < 262144) {
            bytes.resize(sz);
            if (!ReadFile(h, &bytes[0], sz, &got, NULL)) bytes.clear(); else bytes.resize(got);
        }
        CloseHandle(h);
    }
    if (bytes.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), NULL, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), &w[0], n);
    return w;
}
static void WriteUtf8File(const std::wstring& path, const std::wstring& text)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), NULL, 0, NULL, NULL);
    std::string bytes(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), &bytes[0], n, NULL, NULL);
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD wrote = 0;
    WriteFile(h, bytes.data(), (DWORD)bytes.size(), &wrote, NULL);
    CloseHandle(h);
}
// ---- 统一配置：exe 同目录下就一个 NHMToolbox.ini（UTF-8，可直接手改）
// 以前拆成 osd.ini / names.ini / entries-base.txt 三个（基线快照已废弃，不再写）；名字段带中文，绕开 Win32 ini API 的编码坑，
// 干脆自己读写一个文件，分 [osd] [names] 两段。
struct CfgSec { std::wstring name; std::vector<std::pair<std::wstring, std::wstring>> kv; };
static std::vector<CfgSec> gCfg;
static bool gCfgLoaded = false;
static std::wstring CfgPath()
{
    wchar_t dir[MAX_PATH] = L"";
    GetModuleFileNameW(NULL, dir, MAX_PATH);
    wchar_t* p = wcsrchr(dir, L'\\');
    if (p) *(p + 1) = 0;
    return std::wstring(dir) + L"NHMToolbox.ini";
}
static std::wstring CfgTrim(std::wstring s)
{
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\t')) s.pop_back();
    while (!s.empty() && (s.front() == L' ' || s.front() == L'\t')) s.erase(s.begin());
    return s;
}
static void CfgLoad()
{
    if (gCfgLoaded) return;
    gCfgLoaded = true;
    gCfg.clear();
    std::wstring t = ReadUtf8File(CfgPath());
    if (!t.empty() && t[0] == 0xFEFF) t.erase(0, 1);
    CfgSec* cur = NULL;
    size_t p = 0;
    while (p <= t.size()) {
        size_t e = t.find_first_of(L"\r\n", p);
        std::wstring line = t.substr(p, (e == std::wstring::npos ? t.size() : e) - p);
        p = (e == std::wstring::npos) ? t.size() + 1 : e + 1;
        std::wstring s = CfgTrim(line);
        if (s.empty() || s[0] == L';') continue;
        if (s[0] == L'[' && s.back() == L']') {
            CfgSec sec; sec.name = CfgTrim(s.substr(1, s.size() - 2));
            gCfg.push_back(sec);
            cur = &gCfg.back();
            continue;
        }
        // [lang:xx-XX] 里的译文必须原样存：行尾空格、前导空格都是译文的一部分（「Entry: 」那种）
        if (cur && cur->name.rfind(L"lang:", 0) == 0) {
            size_t eq2 = line.find(L'=');
            if (eq2 != std::wstring::npos) {
                std::wstring k2 = line.substr(0, eq2), v2 = line.substr(eq2 + 1);
                if (!k2.empty()) cur->kv.push_back(std::make_pair(k2, v2));
            }
            continue;
        }
        size_t eq = s.find(L'=');
        if (cur && eq != std::wstring::npos) {
            std::wstring k = CfgTrim(s.substr(0, eq)), v = CfgTrim(s.substr(eq + 1));
            if (!k.empty()) cur->kv.push_back(std::make_pair(k, v));
        }
    }
}
static void CfgFlush()
{
    static const wchar_t* order[] = { L"osd", L"names", L"devmax", L"devmono", L"route", L"approute", L"app", L"br" };
    std::wstring out;
    for (int oi = 0; oi < 8; oi++)
        for (size_t i = 0; i < gCfg.size(); i++)
            if (gCfg[i].name == order[oi]) {
                out += L"[" + gCfg[i].name + L"]\r\n";
                for (size_t j = 0; j < gCfg[i].kv.size(); j++)
                    out += gCfg[i].kv[j].first + L"=" + gCfg[i].kv[j].second + L"\r\n";
                out += L"\r\n";
            }
    // 收进配置的译文（[lang:xx-XX]）放在最后：这块可能有几万行，不跟常用配置抢前面
    for (size_t i = 0; i < gCfg.size(); i++)
        if (gCfg[i].name.rfind(L"lang:", 0) == 0) {
            out += L"[" + gCfg[i].name + L"]\r\n";
            for (size_t j = 0; j < gCfg[i].kv.size(); j++)
                out += gCfg[i].kv[j].first + L"=" + gCfg[i].kv[j].second + L"\r\n";
            out += L"\r\n";
        }
    WriteUtf8File(CfgPath(), out);
}
static CfgSec* CfgFind(const std::wstring& sec)
{
    CfgLoad();
    for (size_t i = 0; i < gCfg.size(); i++) if (gCfg[i].name == sec) return &gCfg[i];
    return NULL;
}
static std::wstring CfgGet(const std::wstring& sec, const std::wstring& key, const std::wstring& def)
{
    CfgSec* s = CfgFind(sec);
    if (!s) return def;
    for (size_t i = 0; i < s->kv.size(); i++) if (s->kv[i].first == key) return s->kv[i].second;
    return def;
}
static void CfgSet(const std::wstring& sec, const std::wstring& key, const std::wstring& val)
{
    CfgLoad();
    CfgSec* s = NULL;
    for (size_t i = 0; i < gCfg.size(); i++) if (gCfg[i].name == sec) { s = &gCfg[i]; break; }
    if (!s) { CfgSec ns; ns.name = sec; gCfg.push_back(ns); s = &gCfg.back(); }
    bool hit = false;
    for (size_t i = 0; i < s->kv.size(); i++)
        if (s->kv[i].first == key) { s->kv[i].second = val; hit = true; break; }
    if (!hit) s->kv.push_back(std::make_pair(key, val));
    CfgFlush();
}
static std::vector<std::pair<std::wstring, std::wstring>> CfgGetSection(const std::wstring& sec)
{
    CfgSec* s = CfgFind(sec);
    if (!s) return std::vector<std::pair<std::wstring, std::wstring>>();
    return s->kv;
}
static std::vector<std::wstring> CfgSectionNames()
{
    CfgLoad();
    std::vector<std::wstring> v;
    for (size_t i = 0; i < gCfg.size(); i++) v.push_back(gCfg[i].name);
    return v;
}
static void CfgSetSection(const std::wstring& sec, const std::vector<std::pair<std::wstring, std::wstring>>& kv)
{
    CfgLoad();
    CfgSec* s = NULL;
    for (size_t i = 0; i < gCfg.size(); i++) if (gCfg[i].name == sec) { s = &gCfg[i]; break; }
    if (!s) { CfgSec ns; ns.name = sec; gCfg.push_back(ns); s = &gCfg.back(); }
    s->kv = kv;
    CfgFlush();
}
static void NsTrim(std::wstring* s);   // 定义在后面

// ===== 语言包加载（实验）=====
// 上限放到 8 MB：真要把 800 多条文案全翻成几门语言，256 KB 不够用。
static std::wstring ReadUtf8FileBig(const std::wstring& path)
{
    std::string bytes;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        LARGE_INTEGER sz;
        sz.QuadPart = 0;
        if (GetFileSizeEx(h, &sz) && sz.QuadPart > 0 && sz.QuadPart < 8 * 1024 * 1024) {
            bytes.resize((size_t)sz.QuadPart);
            DWORD got = 0;
            if (!ReadFile(h, &bytes[0], (DWORD)bytes.size(), &got, NULL)) bytes.clear();
            else bytes.resize(got);
        }
        CloseHandle(h);
    }
    if (bytes.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), NULL, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), &w[0], n);
    return w;
}
static std::wstring ExeDirPath()
{
    wchar_t dir[MAX_PATH] = L"";
    GetModuleFileNameW(NULL, dir, MAX_PATH);
    wchar_t* p = wcsrchr(dir, L'\\');
    if (p) *(p + 1) = 0;
    return std::wstring(dir);
}
// 看 NHMToolbox.ini 的 [app] lang（默认 zh-CN）；语言包不在就整程序回落中文
// 语言包里用 \n \t \\ 表示真换行、真制表、反斜杠；其它反斜杠原样保留
static std::wstring Unesc(const std::wstring& s)
{
    std::wstring o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == L'\\' && i + 1 < s.size()) {
            wchar_t c = s[i + 1];
            if (c == L'n') { o += L'\n'; i++; continue; }
            if (c == L't') { o += L'\t'; i++; continue; }
            if (c == L's') { o += L' '; i++; continue; }
            if (c == L'\\') { o += L'\\'; i++; continue; }
        }
        o += s[i];
    }
    return o;
}
// 反过来：把真换行/制表/反斜杠写回 \n \t \\，这样译文能一行存进配置（配置是按行读的，
// 值里带真换行会被拆成好几行，读回来只剩第一段——文档类长译文必须走这条）
static std::wstring Esc(const std::wstring& s)
{
    std::wstring o;
    for (size_t i = 0; i < s.size(); i++) {
        wchar_t c = s[i];
        if (c == L'\\') { o += L"\\\\"; continue; }
        if (c == L'\n') { o += L"\\n"; continue; }
        if (c == L'\t') { o += L"\\t"; continue; }
        if (c == L'\r') continue;
        o += c;
    }
    return o;
}
static std::wstring LangPackPath(const std::wstring& code);   // 定义在下面的「语言选择」段里
static void LangLoad()
{
    gLang.clear();
    gLangCode = CfgGet(L"app", L"lang", L"zh-CN");
    if (gLangCode.empty()) gLangCode = L"zh-CN";
    if (gLangCode != L"zh-CN") {
        // 先看配置里收进来的那份（[lang:xx-XX]）：收进来以后语言包文件就可以删了
        std::vector<std::pair<std::wstring, std::wstring>> sec = CfgGetSection(L"lang:" + gLangCode);
        for (size_t i = 0; i < sec.size(); i++) {
            std::wstring k = Unesc(sec[i].first), v = Unesc(sec[i].second);   // 配置里存的是转义形式
            if (!k.empty()) gLang[k] = v;
        }
        if (!gLang.empty()) {
            DbgLog(Fmt(L"lang=%s entries=%d src=cfg", gLangCode.c_str(), (int)gLang.size()));
            return;
        }
        std::wstring p = LangPackPath(gLangCode);
        std::wstring t = p.empty() ? L"" : ReadUtf8FileBig(p);
        if (t.empty()) {
            gLangCode = L"zh-CN";
        } else {
            if (t[0] == 0xFEFF) t.erase(0, 1);
            size_t pos = 0;
            while (pos <= t.size()) {
                size_t e = t.find_first_of(L"\r\n", pos);
                std::wstring line = t.substr(pos, (e == std::wstring::npos ? t.size() : e) - pos);
                pos = (e == std::wstring::npos) ? t.size() + 1 : e + 1;
                std::wstring s = line;
                while (!s.empty() && (s.back() == L'\r' || s.back() == L'\n')) s.pop_back();
                // 行尾空格一律保留：日志前缀那种「Entry: 」后面的空格就是译文的一部分，
                // 裁掉会变成「Entry:xxx」。key 的前导空格同理，也不能动。
                if (!s.empty() && s[0] == 0xFEFF) s.erase(0, 1);
                if (s.empty() || s[0] == L';' || s[0] == L'#') continue;
                size_t eq = s.find(L'=');
                if (eq == std::wstring::npos) continue;
                // key 只去右边的空白：有些界面碎片本身带前导空格（如 "  ·  原生"），得原样对上
                std::wstring k = Unesc(s.substr(0, eq)), v = Unesc(s.substr(eq + 1));
                if (!k.empty()) gLang[k] = v;
            }
        }
    }
    DbgLog(Fmt(L"lang=%s entries=%d", gLangCode.c_str(), (int)gLang.size()));
}

// ---------------------------------------------------------------- 语言选择
// 列表＝内置的中文 + 已经收进配置的每一门（[lang:xx-XX]）+ exe 同目录 lang\*.ini 里的每一门。
// 点一门语言＝当场生效，同时把这份译文收进 NHMToolbox.ini；收进去以后 lang 目录下的文件就可以删了。
struct LangItem { std::wstring code, name; int src; };   // src: 0 = 内置中文 / 1 = 在配置里 / 2 = 来自语言包文件
static std::vector<LangItem> gLangs;
static std::wstring gTrayTipSrc;   // 托盘那行提示的原文：切语言要按原文重写，拿译文再翻一次会翻不回来
static void TrayAdd(const std::wstring& tip);
static void Redraw();

// 语言包放哪儿：优先 lang\code.nhmlang，兼容老的 lang\code.ini（两种都认，新包用 .nhmlang）
static std::wstring LangPackPath(const std::wstring& code)
{
    std::wstring base = ExeDirPath() + L"lang\\" + code;
    std::wstring p1 = base + L".nhmlang";
    if (GetFileAttributesW(p1.c_str()) != INVALID_FILE_ATTRIBUTES) return p1;
    std::wstring p2 = base + L".ini";
    if (GetFileAttributesW(p2.c_str()) != INVALID_FILE_ATTRIBUTES) return p2;
    return L"";
}
// 语言包里那套解析规则（跟 LangLoad 一模一样），这里收成 key/value 供「收进配置」用
static bool LangReadPackFile(const std::wstring& path, std::vector<std::pair<std::wstring, std::wstring>>* out)
{
    out->clear();
    std::wstring t = ReadUtf8FileBig(path);
    if (t.empty()) return false;
    if (t[0] == 0xFEFF) t.erase(0, 1);
    size_t pos = 0;
    while (pos <= t.size()) {
        size_t e = t.find_first_of(L"\r\n", pos);
        std::wstring line = t.substr(pos, (e == std::wstring::npos ? t.size() : e) - pos);
        pos = (e == std::wstring::npos) ? t.size() + 1 : e + 1;
        if (!line.empty() && line[0] == 0xFEFF) line.erase(0, 1);
        if (line.empty() || line[0] == L';' || line[0] == L'#') continue;
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::wstring k = Unesc(line.substr(0, eq)), v = Unesc(line.substr(eq + 1));
        if (!k.empty()) out->push_back(std::make_pair(k, v));
    }
    return !out->empty();
}
static bool LangInCfg(const std::wstring& code)
{
    return !CfgGetSection(L"lang:" + code).empty();
}
// 存进配置前把真换行等转成 \n（配置按行读，值里混真换行会被拆断）
static void LangEscKv(std::vector<std::pair<std::wstring, std::wstring> >* kv)
{
    for (size_t i = 0; i < kv->size(); i++)
        (*kv)[i].second = Esc((*kv)[i].second);
}
// 把语言包整份收进配置；收完之后 lang 目录下的那个文件删掉也不影响
static bool LangImport(const std::wstring& code)
{
    std::vector<std::pair<std::wstring, std::wstring>> kv;
    std::wstring path = LangPackPath(code);
    if (path.empty() || !LangReadPackFile(path, &kv)) {
        DbgLog(L"收进配置失败：没有这个语言包 " + code);
        return false;
    }
    LangEscKv(&kv);
    CfgSetSection(L"lang:" + code, kv);
    DbgLog(Fmt(L"语言包已收进配置：%s entries=%d（这个文件现在可以删了）", code.c_str(), (int)kv.size()));
    return true;
}
// 文件名就是语言代码：Tokyo-ja.nhmlang → Tokyo-ja；中文名文件名认不出来就退回 xx-XX
static std::wstring LangCodeFromPath(const std::wstring& path)
{
    size_t s = path.find_last_of(L"\\/");
    std::wstring fn = (s == std::wstring::npos) ? path : path.substr(s + 1);
    size_t dot = fn.find_last_of(L'.');
    if (dot != std::wstring::npos) fn = fn.substr(0, dot);
    std::wstring code;
    for (size_t i = 0; i < fn.size(); i++) {
        wchar_t c = fn[i];
        if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
            (c >= L'0' && c <= L'9') || c == L'-' || c == L'_') code += c;
    }
    if (code.empty()) code = L"xx-XX";
    if (code == L"zh-CN") code = L"zh-CN-2";   // 内置中文不许被覆盖
    return code;
}
// 从任意位置的文件导入一份语言包（「导入语言包…」按钮走的就是这儿）
static bool LangImportFile(const std::wstring& path, std::wstring* codeOut)
{
    std::vector<std::pair<std::wstring, std::wstring>> kv;
    if (!LangReadPackFile(path, &kv)) {
        DbgLog(L"导入失败：这个文件里没有一条能用的 key=value " + path);
        return false;
    }
    std::wstring code = LangCodeFromPath(path);
    LangEscKv(&kv);
    CfgSetSection(L"lang:" + code, kv);
    DbgLog(Fmt(L"导入语言包：%s → 配置 [lang:%s] entries=%d", path.c_str(), code.c_str(), (int)kv.size()));
    *codeOut = code;
    return true;
}
// 文件选择框：只认 .nhmlang（新格式），老 .ini 也留着，方便别人手里已有的包直接用
static std::wstring PickLangPack()
{
    static wchar_t file[MAX_PATH * 2];
    file[0] = 0;
    static std::wstring filter;
    if (filter.empty()) {
        std::wstring a = Tr(L"语言包"), b = Tr(L"所有文件 (*.*)");
        filter = a + std::wstring(1, L'\0') + L"*.nhmlang;*.ini" + std::wstring(1, L'\0')
                 + b + std::wstring(1, L'\0') + L"*.*" + std::wstring(2, L'\0');
    }
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = gHwnd;
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH * 2;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    std::wstring t = Tr(L"选一份语言包（.nhmlang）");
    ofn.lpstrTitle = t.c_str();
    if (!GetOpenFileNameW(&ofn)) return L"";
    return std::wstring(file);
}
// 语言包可自带名字：文件里写一行 @name=English。没有就查配置里那份、再查内置表，最后拿语言代码当名字
static std::wstring LangNameOf(const std::wstring& code)
{
    std::wstring p = LangPackPath(code);
    std::wstring t = p.empty() ? L"" : ReadUtf8FileBig(p);
    if (!t.empty()) {
        if (t[0] == 0xFEFF) t.erase(0, 1);
        size_t pos = 0;
        while (pos <= t.size()) {
            size_t e = t.find_first_of(L"\r\n", pos);
            std::wstring line = t.substr(pos, (e == std::wstring::npos ? t.size() : e) - pos);
            pos = (e == std::wstring::npos) ? t.size() + 1 : e + 1;
            if (line.rfind(L"@name=", 0) == 0) {
                std::wstring v = line.substr(6);
                while (!v.empty() && (v.back() == L'\r' || v.back() == L' ')) v.pop_back();
                if (!v.empty()) return v;
            }
        }
    }
    std::vector<std::pair<std::wstring, std::wstring>> sec = CfgGetSection(L"lang:" + code);
    for (size_t i = 0; i < sec.size(); i++)
        if (sec[i].first == L"@name" && !sec[i].second.empty()) return sec[i].second;
    if (code == L"en-US") return L"English";
    if (code == L"ja-JP") return L"日本語";
    if (code == L"ko-KR") return L"한국어";
    if (code == L"ru-RU") return L"Русский";
    if (code == L"de-DE") return L"Deutsch";
    return code;
}
static void LangScan()
{
    gLangs.clear();
    LangItem zh; zh.code = L"zh-CN"; zh.name = L"中文（简体）"; zh.src = 0;
    gLangs.push_back(zh);
    // ① 配置里已经收进来的（文件删了也在这儿）
    std::vector<std::wstring> secs = CfgSectionNames();
    for (size_t i = 0; i < secs.size(); i++) {
        if (secs[i].rfind(L"lang:", 0) != 0) continue;
        std::wstring code = secs[i].substr(5);
        if (code.empty() || code == L"zh-CN") continue;
        LangItem it; it.code = code; it.src = 1; it.name = LangNameOf(code);
        gLangs.push_back(it);
    }
    // ② 语言包文件里的（已经在配置里的跳过，不重复列）：.nhmlang 新格式 + 老 .ini 都认
    const wchar_t* pats[2] = { L"lang\\*.nhmlang", L"lang\\*.ini" };
    for (int pi = 0; pi < 2; pi++) {
        WIN32_FIND_DATAW fd;
        std::wstring pat = ExeDirPath() + pats[pi];
        HANDLE h = FindFirstFileW(pat.c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::wstring fn = fd.cFileName;
            size_t dot = fn.find_last_of(L'.');
            if (dot == std::wstring::npos || dot == 0) continue;
            std::wstring code = fn.substr(0, dot);
            if (code == L"zh-CN") continue;
            bool dup = false;
            for (size_t j = 0; j < gLangs.size(); j++) if (gLangs[j].code == code) { dup = true; break; }
            if (dup) continue;
            LangItem it; it.code = code; it.src = 2; it.name = LangNameOf(code);
            gLangs.push_back(it);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
}
// 当前这门在列表里的显示名（列表还没扫过就先扫一次）
static std::wstring LangCurName()
{
    if (gLangs.empty()) LangScan();
    for (size_t i = 0; i < gLangs.size(); i++)
        if (gLangs[i].code == gLangCode) return gLangs[i].name;
    return gLangCode;
}
// 换语言：先收进配置（点一次之后语言包文件就能删）→ 落配置 → 重读 → 托盘提示按原文重写 → 整窗重绘
static void LangApply(const std::wstring& rawCode)
{
    // 只认语言代码本身：后面粘了别的东西（命令行带参数、手改配置多打空格）先截掉
    std::wstring code = rawCode;
    size_t bad = code.find_first_of(L" \t\r\n\"");
    if (bad != std::wstring::npos) code = code.substr(0, bad);
    if (code.empty()) code = L"zh-CN";
    if (code != L"zh-CN") {
        bool inCfg = LangInCfg(code);
        if (!inCfg) {
            // 配置里还没有：先确认包在，再整份收进配置；收不进来就什么都不改
            std::wstring p = LangPackPath(code);
            if (p.empty()) {
                DbgLog(L"切换语言：没这门语言包，跳过 " + code);
                return;
            }
            if (!LangImport(code)) { DbgLog(L"切换语言：收进配置失败，跳过 " + code); return; }
        }
    }
    CfgSet(L"app", L"lang", code);
    LangLoad();                       // 包读不到会自己回落中文并改 gLangCode，这里按它实际生效的结果记
    DbgLog(L"切换语言 → " + gLangCode);
    if (!gTrayTipSrc.empty()) TrayAdd(gTrayTipSrc);
    Redraw();
}

// 老版本把配置拆在三个文件里：首次启动（还没有 NHMToolbox.ini）时读进来合并，然后删掉旧文件。
// 内容都是我们自己写的，合并完就没用了。
static void MigrateOldCfgFiles()
{
    wchar_t dir[MAX_PATH] = L"";
    GetModuleFileNameW(NULL, dir, MAX_PATH);
    wchar_t* p = wcsrchr(dir, L'\\');
    if (p) *(p + 1) = 0;
    std::wstring base = dir;
    if (GetFileAttributesW(CfgPath().c_str()) != INVALID_FILE_ATTRIBUTES) return;
    std::wstring fOsd = base + L"osd.ini", fNam = base + L"names.ini", fBas = base + L"entries-base.txt";
    bool any = false;
    // osd.ini：scale 一行
    {
        std::wstring t = ReadUtf8File(fOsd);
        if (!t.empty()) {
            std::vector<std::pair<std::wstring, std::wstring>> kv;
            size_t q = 0;
            while (q <= t.size()) {
                size_t e = t.find_first_of(L"\r\n", q);
                std::wstring line = t.substr(q, (e == std::wstring::npos ? t.size() : e) - q);
                q = (e == std::wstring::npos) ? t.size() + 1 : e + 1;
                size_t eq = line.find(L'=');
                if (eq == std::wstring::npos) continue;
                std::wstring k = CfgTrim(line.substr(0, eq)), v = CfgTrim(line.substr(eq + 1));
                if (!k.empty()) kv.push_back(std::make_pair(k, v));
            }
            if (!kv.empty()) { CfgSetSection(L"osd", kv); any = true; }
            DeleteFileW(fOsd.c_str());
        }
    }
    // names.ini：exe=名字
    {
        std::wstring t = ReadUtf8File(fNam);
        if (!t.empty()) {
            std::vector<std::pair<std::wstring, std::wstring>> kv;
            size_t q = 0;
            while (q <= t.size()) {
                size_t e = t.find_first_of(L"\r\n", q);
                std::wstring line = t.substr(q, (e == std::wstring::npos ? t.size() : e) - q);
                q = (e == std::wstring::npos) ? t.size() + 1 : e + 1;
                if (!line.empty() && line[0] == L';') continue;
                size_t eq = line.find(L'=');
                if (eq == std::wstring::npos) continue;
                std::wstring k = CfgTrim(line.substr(0, eq)), v = CfgTrim(line.substr(eq + 1));
                if (!k.empty() && !v.empty()) kv.push_back(std::make_pair(k, v));
            }
            if (!kv.empty()) { CfgSetSection(L"names", kv); any = true; }
            DeleteFileW(fNam.c_str());
        }
    }
    // entries-base.txt：早期版本的登记基线，现在这一步判断已经不用它了，留着也没意义，直接删
    DeleteFileW(fBas.c_str());
    if (any) CfgFlush();
}
static void NsTrim(std::wstring* s)
{
    while (!s->empty() && (s->back() == L' ' || s->back() == L'\t')) s->pop_back();
    while (!s->empty() && ((*s)[0] == L' ' || (*s)[0] == L'\t')) s->erase(0, 1);
}
static void LoadUserNames()
{
    gUserName.clear();
    std::vector<std::pair<std::wstring, std::wstring>> kv = CfgGetSection(L"names");
    for (size_t i = 0; i < kv.size(); i++) {
        std::wstring k = kv[i].first, v = kv[i].second;
        if (!k.empty() && !v.empty()) gUserName[NsLower(k)] = v;
    }
}
static std::wstring UserNameOf(const std::wstring& key)
{
    if (key.empty()) return L"";
    auto it = gUserName.find(NsLower(key));
    return (it == gUserName.end()) ? L"" : it->second;
}
static void SaveUserName(const std::wstring& exe, const std::wstring& shown)
{
    std::vector<std::pair<std::wstring, std::wstring>> kv = CfgGetSection(L"names");
    std::wstring key = NsLower(exe);
    bool hit = false;
    for (size_t i = 0; i < kv.size(); i++)
        if (NsLower(kv[i].first) == key) { kv[i] = std::make_pair(exe, shown); hit = true; break; }
    if (!hit) kv.push_back(std::make_pair(exe, shown));
    CfgSetSection(L"names", kv);
    LoadUserNames();
}

// 统一显示名：① 拿 exe 去许可证里“认人”（有这行就用厂商写的官方名）
//             → ④ 美化后查中文表 → 查不到就用官方英文名
// 许可证和登记册都调它，同一个游戏两边必然同一个名字，不会再一个中文一个英文。
static std::wstring DisplayNameOf(const std::wstring& exe, const std::wstring& stored)
{
    // 优先：用户自己起的名字
    if (!exe.empty())    { std::wstring u = UserNameOf(exe);    if (!u.empty()) return u; }
    if (!stored.empty()) { std::wstring u = UserNameOf(stored); if (!u.empty()) return u; }
    std::wstring base;
    DatLine dl;
    if (!exe.empty() && DatHasExe(exe, &dl) && !dl.name.empty()) base = dl.name;   // ①
    if (base.empty()) base = stored.empty() ? exe : stored;
    base = NiceName(base);
    // 中文模式才去查「原厂英文名 → 中文译名」那张表；外语模式直接用厂商自己写的英文名。
    // 那张表只是中文的译名，英文原名本来就在左边那一列，不存在"翻不出来"的问题。
    if (gLang.empty()) {
        std::wstring zh = ZhName(base);                                          // ④
        if (!zh.empty()) return zh;
    }
    return base.empty() ? exe : base;
}

static std::wstring PlatOf(const DatLine& l)
{
    std::wstring p = l.plat;
    if (p.empty() || p == L"0") return L"";
    if (p.size() > 2 && p[0] == L'S' && p[1] == L'A') return L"Steam";
    if (p[0] == L'{') return L"EA";
    if (_wcsicmp(p.c_str(), L"Overwatch") == 0) return L"战网";
    if (_wcsicmp(p.c_str(), L"Call of Duty") == 0) return L"战网";   // 和原型里一致：CoD 走暴雪战网
    if (p.rfind(L"Microsoft.", 0) == 0) return L"微软商店";
    if (p.rfind(L"WOT", 0) == 0) return L"坦克世界";
    if (p.rfind(L"A-Volute", 0) == 0) return L"自家";
    if (_wcsicmp(p.c_str(), L"Fortnite") == 0) return L"Epic";
    if (AllHex32(p)) return L"Epic";
    return L"";
}
static std::wstring Lwr(const std::wstring& s);   // 定义在后面，这里先声明

// 条目的路径是不是"这个 dat 平台自己那份"。只有 Steam 能离线判定；别的平台一律当作对得上，不误标。
static bool PathFitsDatPlat(const std::wstring& path, const DatLine& l)
{
    if (PlatOf(l) == L"Steam") {
        std::wstring low = Lwr(path);
        return low.find(L"\\steamapps\\common\\") != std::wstring::npos;
    }
    return true;
}
static bool FileAlive(const std::wstring& p)
{
    if (p.empty()) return false;
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
// 名册这一行：有条目，但条目指的不是该平台那份（WeGame / 绿色版 / 自选目录）→ 标「非原厂版」
static bool LineNonFactoryCopy(int line)
{
    if (line < 0 || line >= (int)gN.lines.size()) return false;
    const DatLine& l = gN.lines[line];
    const EntryRow* e = FindEntryByExe(l.exe);
    if (!e) return false;
    return !PathFitsDatPlat(e->path, l);
}
static void BuildRows()
{
    gRows.clear();
    // 登记册 = 注册表里扫到的每一条登记，一条不漏地摆出来（含音频服务自己的那条，不做任何筛选）
    for (size_t i = 0; i < gN.entries.size(); i++) {
        const EntryRow& e = gN.entries[i];
        if (e.exe.empty()) continue;
        DatLine dl;
        bool hasDat = DatHasExe(e.exe, &dl);
        bool fits = hasDat ? PathFitsDatPlat(e.path, dl) : false;
        Target t;
        t.name = NiceName(e.name.empty() ? e.exe : e.name);
        t.exe = e.exe;
        t.path = e.path;
        t.idx = e.idx;
        t.reg = true;
        t.flag = e.flag;
        t.lineNo = hasDat ? dl.no : 0;
        t.custom = hasDat && dl.custom;
        t.newEnt = hasDat && !dl.custom;
        t.cat = (!hasDat || dl.custom) ? 2 : (fits ? 0 : 1);   // 我们补的行一律算我们自己的许可
        gRows.push_back(t);
    }
    // 我们补进许可证、但还没登记的行，也得在册子上露一面（不然删不掉它）
    for (size_t i = 0; i < gN.lines.size(); i++) {
        const DatLine& l = gN.lines[i];
        if (!l.custom) continue;
        bool have = false;
        for (size_t k = 0; k < gRows.size(); k++)
            if (_wcsicmp(gRows[k].exe.c_str(), l.exe.c_str()) == 0) have = true;
        if (have) continue;
        Target t;
        t.name = NiceName(l.name.empty() ? l.exe : l.name);
        t.exe = l.exe;
        t.lineNo = l.no;
        t.custom = true;
        t.cat = 2;
        gRows.push_back(t);
    }
    // 排序：先按许可证行号（我们补的行自然落在原厂行后面），许可证里没有的排最后，同位置按尾号
    for (size_t i = 1; i < gRows.size(); i++) {
        Target key = gRows[i];
        int kk = key.lineNo ? key.lineNo : 1000000;
        size_t j = i;
        while (j > 0) {
            int kj = gRows[j - 1].lineNo ? gRows[j - 1].lineNo : 1000000;
            bool after = (kj > kk) || (kj == kk && gRows[j - 1].idx > key.idx);
            if (!after) break;
            gRows[j] = gRows[j - 1];
            --j;
        }
        gRows[j] = key;
    }
}
static std::wstring Verdict(const Target& t, Color* c)
{
    if (t.lineNo && t.reg && t.flag == 1) { *c = KCY;  return L"已放行"; }
    if (t.lineNo && t.reg && t.flag == 0) { *c = KWARN; return L"登记是关的"; }
    if (t.lineNo && !t.reg)               { *c = KWARN; return L"没有登记"; }
    if (!t.lineNo)                        { *c = KWARN; return L"许可证没这行"; }
    *c = KDIM;
    return L"—";
}
static std::wstring UptimeText(long long sec)
{
    if (sec < 0) return L"—";
    if (sec < 60) return Fmt(L"%lld 秒", sec);
    if (sec < 3600) return Fmt(L"%lld 分 %lld 秒", sec / 60, sec % 60);
    return Fmt(L"%lld 时 %lld 分", sec / 3600, (sec % 3600) / 60);
}
static void Redraw()
{
    gDirty = true;
    if (gHwnd) { InvalidateRect(gHwnd, NULL, FALSE); UpdateWindow(gHwnd); }
}

// ---------------------------------------------------------------- 顶栏
static void DrawHeader(Graphics& g, float W)
{
    LinearGradientBrush lg(PointF(0, 0), PointF(0, 56 * S), C(14, 23, 37), C(11, 19, 31));
    g.FillRectangle(&lg, RectF(0, 0, W, 56 * S));
    Pen line(KLINE, 1.0f);
    g.DrawLine(&line, (REAL)0, (REAL)(56 * S), (REAL)W, (REAL)(56 * S));

    FillRect(g, R(20, 24, 2.5f, 9), KCY);
    FillRect(g, R(24.5f, 16, 2.5f, 17), KCY);
    FillRect(g, R(29, 21, 2.5f, 12), KCY);
    Text(g, L"（OvO）NHM 工具箱", 45, 11, 220, 22, 14, KTX, true);
    Text(g, L"任意游戏 · 声音追踪适配", 45, 31, 240, 14, 9, KDIM2);
    Text(g, L"SOUND   TRACKER   ADAPTER", W / S / 2 - 110, 21, 220, 16, 11, KDIM2, false, StringAlignmentCenter);

    float x = W / S - 14 - 26;
    HitAdd(gHitMain, L"winClose", R(x, 15, 26, 26));
    RoundRect(g, R(x, 15, 26, 26), 13, C(15, 26, 42), true, KLINE, 1.0f);
    Text(g, L"\u00d7", x, 17, 26, 20, 13, KDIM, false, StringAlignmentCenter);
    x -= 31;
    HitAdd(gHitMain, L"winMin", R(x, 15, 26, 26));
    RoundRect(g, R(x, 15, 26, 26), 13, C(15, 26, 42), true, KLINE, 1.0f);
    Text(g, L"\u2014", x, 19, 26, 18, 12, KDIM, false, StringAlignmentCenter);
    x -= 31;
    // 全屏/还原：跟系统最大化一个意思，按当前状态切换
    // 图标不用字体符号（□/❐ 的字形基线不一样，❐ 会顶着上边框），改成几何绘制，保证上下居中
    bool zoomed = gHwnd && IsZoomed(gHwnd);
    HitAdd(gHitMain, L"winMax", R(x, 15, 26, 26));
    RoundRect(g, R(x, 15, 26, 26), 13, C(15, 26, 42), true, KLINE, 1.0f);
    {
        // 注意：这里 g 是物理像素坐标系（R()/Text() 内部才乘 S），几何要自己乘 S
        float ccx = (x + 13) * S, ccy = 28 * S, sq = 8.5f * S, pw = 1.3f * S;
        Pen ip(KDIM, pw);
        if (!zoomed) {
            g.DrawRectangle(&ip, RectF(ccx - sq / 2, ccy - sq / 2, sq, sq));
        } else {
            float o = 2.6f * S, s2 = 7.5f * S;
            // 两片叠起来的视觉重心要落在按钮中心：整体先往左下挪 o/2
            float bx = ccx - o / 2, by = ccy + o / 2;
            g.DrawRectangle(&ip, RectF(bx - s2 / 2 + o, by - s2 / 2 - o, s2, s2));   // 后面那一片
            SolidBrush cover(C(15, 26, 42));                                         // 挖掉重叠角
            g.FillRectangle(&cover, RectF(bx - s2 / 2 + 0.6f * S, by - s2 / 2 + 0.6f * S,
                                          s2 - 1.2f * S, s2 - 1.2f * S));
            g.DrawRectangle(&ip, RectF(bx - s2 / 2, by - s2 / 2, s2, s2));            // 前面那一片
        }
    }
    x -= 31;
    HitAdd(gHitMain, L"help", R(x, 15, 26, 26));
    // 「?」不放大不改形状，只换配色：底、描边、字都偏青，和旁边那几颗灰按钮一眼分开
    RoundRect(g, R(x, 15, 26, 26), 13, C(38, 44, 70), true, C(112, 98, 168), 1.2f);
    Text(g, L"?", x, 19, 26, 18, 11.5, C(202, 188, 252), true, StringAlignmentCenter);

    x -= 74;
    bool on = ui.bridgeOn && ui.bs.running;
    RoundRect(g, R(x, 16, 66, 24), 12, C(15, 26, 42), true, KLINE, 1.0f);
    Dot(g, x + 12, 28, 3, on ? KCY : KDIM2);
    Text(g, L"桥接", x + 20, 21, 44, 16, 11, on ? KTX : KDIM);
}

// ---------------------------------------------------------------- 两栏几何
// 主窗口布局：左窄栏（桥接 + 登记大按钮，定宽 NW），右宽栏（手工登记册 + 原厂名册，吃满剩余）
static float NW = 480;          // 左窄栏宽（逻辑单位）
static float LEFT_W = 700;      // 右宽栏宽（逻辑单位），每次绘制按窗口宽算

// 登记册分组：同一个 exe 在册子里可能有多行（坦克世界 5 个服、守望 2 代 …）
struct FacItem {
    int line = 0;       // gN.lines 下标
    int headLine = 0;   // >=0 = 组的第一行；-1 = 展开出来的子行 / 说明行
    int cnt = 0;        // 这一组共几行
    bool open = false;
    int kind = 0;       // 组：0=同款多 exe，1=同 exe 多条，2=同 exe 同名的多个区服/版本
    int seq = 0;        // 名册里的序号（1 基，只给组头，连续不跳号）
    std::vector<int> mems;   // 这一组包含哪几行（gN.lines 下标）：登记册要靠它把「同款」里的小号也算上
    int sub = 0;        // 1 = 展开块里的说明行，2 = 展开块里的子行
    float h = 30;       // 这一行占的高度（设计单位）
    std::wstring dsh;   // 说明行文字（「同款 2 个 exe」…）
    std::wstring dm;    // 子行左侧原始列（等宽）
    std::wstring tag;   // 子行右侧小标签
};
static std::vector<FacItem> gFacItems;
// 悬停命中改成「从布局现算」，不再靠画的时候顺手填一张矩形表：
// 那张表在局部重绘时只填被刷新的那几行、其余全清零，于是悬停高亮忽有忽无
static float gFacListBy = -1, gFacListBh = 0, gFacListPad = 6;
static float gHandListTop = -1, gHandListVis = 0;   // 登记册列表卡顶边 / 可见高（逻辑坐标，悬停命中用）
static std::vector<RectF> gNfRect;          // 组头里「删除登记」框的命中矩形（本栏逻辑坐标），下标同上
static std::vector<RectF> gNfRect2;         // 组头里「删除许可证」框的命中矩形
// 行位图缓存：名册每行渲染一次，滚动时只做贴图（ClearType 排版才是真开销）
static std::vector<Bitmap*> gRowBmp;
static std::vector<int>     gRowSig;

static std::wstring ItGroupKey(const std::wstring& name)
{
    std::wstring k = name;
    for (size_t i = 0; i < k.size(); i++) k[i] = (wchar_t)towlower(k[i]);
    return k;
}
// 按 exe 名给子行加右侧小标签（多人 / 战役 / 32 位 / 启动器 …）
static std::wstring RemarkOf(const DatLine& l)
{
    std::wstring ex;
    for (size_t i = 0; i < l.exe.size(); i++) ex += (wchar_t)towlower(l.exe[i]);
    if (ex == L"arma3.exe")       return L"32 位";
    if (ex == L"arma3_x64.exe")   return L"64 位";
    if (ex == L"cod22-cod.exe")   return L"多人";
    if (ex == L"sp22-cod.exe")    return L"战役";
    if (ex == L"r5apex.exe")      return L"默认";
    if (ex == L"r5apex_dx12.exe") return L"DX12";
    if (ex == L"sniper5_dx12.exe") return L"DX12";
    if (ex == L"sniper5_vulkan.exe") return L"Vulkan";
    if (ex == L"tslgame.exe")     return L"本体";
    if (ex == L"execpubg.exe")    return L"启动器";
    if (ex == L"hl2.exe")         return L"Steam";
    if (ex == L"overwatch.exe") {
        if (l.plat == L"Overwatch")
            return (l.name.find(L"2") != std::wstring::npos) ? L"战网 二代" : L"战网 初代";
        return L"Steam";
    }
    if (ex.find(L"vulkan") != std::wstring::npos) return L"Vulkan";
    if (ex.find(L"_dx12") != std::wstring::npos)  return L"DX12";
    if (ex.find(L"_x64") != std::wstring::npos)   return L"64 位";

    std::wstring p = l.plat;
    if (p.rfind(L"WOT.", 0) == 0) {
        std::wstring u = p.substr(4);
        if (u.rfind(L"EU.", 0) == 0)   return L"欧服";
        if (u.rfind(L"ASIA.", 0) == 0) return L"亚服";
        if (u.rfind(L"NA.", 0) == 0)   return L"美服";
        if (u.rfind(L"RU.", 0) == 0)   return L"俄服";
        if (u.rfind(L"360.", 0) == 0)  return L"国服";
    }
    return L"";
}
// 群集合：同名 或 同 exe 的行连成一组（同一个 exe 被多个名字引用时合成一行）
static int UfFind(std::vector<int>& p, int x)
{
    while (p[x] != x) { p[x] = p[p[x]]; x = p[x]; }
    return x;
}
static void UfUnion(std::vector<int>& p, int a, int b)
{
    int ra = UfFind(p, a), rb = UfFind(p, b);
    if (ra != rb) p[rb] = ra;
}
static void BuildFacItems()
{
    gFacItems.clear();
    int n = (int)gN.lines.size();
    if (n == 0) return;
    std::vector<int> par(n);
    for (int i = 0; i < n; i++) par[i] = i;
    std::set<std::wstring> seenName, seenExe;
    std::vector<int> firstByName(n, -1), firstByExe(n, -1);
    std::vector<std::wstring> nameKey(n), exeKey(n);
    for (int i = 0; i < n; i++) {
        nameKey[i] = ItGroupKey(gN.lines[i].name);
        exeKey[i]  = ItGroupKey(gN.lines[i].exe);
        for (int j = 0; j < i; j++) {
            if (nameKey[j] == nameKey[i] || exeKey[j] == exeKey[i]) UfUnion(par, j, i);
        }
    }
    std::set<int> emitted;
    int seqN = 0;
    for (int i = 0; i < n; i++) {
        int root = UfFind(par, i);
        if (emitted.count(root)) continue;
        emitted.insert(root);
        std::vector<int> members;
        for (int j = i; j < n; j++) if (UfFind(par, j) == root) members.push_back(j);
        FacItem it;
        it.line = i;
        it.seq = ++seqN;
        it.headLine = i;
        it.cnt = (int)members.size();
        it.mems = members;
        it.open = (ui.facOpen.count(nameKey[i]) > 0);
        it.h = 46;
        // 组类型：同名不同 exe / 同 exe 不同名 / 同 exe 同名（只差平台列）
        bool sameName = true, sameExe = true;
        for (size_t k = 1; k < members.size(); k++) {
            if (nameKey[members[k]] != nameKey[members[0]]) sameName = false;
            if (exeKey[members[k]]  != exeKey[members[0]])  sameExe  = false;
        }
        if (!sameName && sameExe)      it.kind = 1;   // 同 exe 多条
        else if (sameName && sameExe)  it.kind = 2;   // 同 exe 同名的多个平台/区服
        else                           it.kind = 0;   // 同款多个 exe
        gFacItems.push_back(it);
        if (it.cnt > 1 && it.open) {
            FacItem h; h.line = i; h.headLine = -1; h.sub = 1; h.h = 14 + 4;
            h.dsh = (it.kind == 1) ? Fmt(L"同 exe %d 条", it.cnt) : Fmt(L"同款 %d 个 exe", it.cnt);
            if (it.kind == 2) h.dsh = Fmt(L"同 exe %d 条", it.cnt);
            if (it.kind == 2 && exeKey[i] == L"worldoftanks.exe")
                h.dsh = Fmt(L"同 exe %d 条 = %d 个区服", it.cnt, it.cnt);
            gFacItems.push_back(h);
            for (size_t k = 0; k < members.size(); k++) {
                const DatLine& sl = gN.lines[members[k]];
                FacItem s;
                s.line = members[k]; s.headLine = -1; s.sub = 2; s.h = 28;
                if (it.kind == 0)      s.dm = sl.exe;
                else if (it.kind == 1) s.dm = StripMarks(sl.name);
                else {
                    s.dm = sl.plat;
                    if (s.dm.empty() || s.dm == L"0") s.dm = sl.appid;
                    if (s.dm.empty() || s.dm == L"0") s.dm = StripMarks(sl.name);
                }
                s.tag = RemarkOf(sl);
                gFacItems.push_back(s);
            }
            FacItem tail; tail.line = i; tail.headLine = -1; tail.sub = 3; tail.h = 10;
            gFacItems.push_back(tail);
        }
    }
}
// 平台徽章配色：每家一个色
static void PlatColors(const std::wstring& plat, Color* fg, Color* bg)
{
    if (plat == L"Steam")      { *fg = C(43, 201, 240);  *bg = C(21, 45, 64); }
    else if (plat == L"EA")     { *fg = C(255, 122, 69); *bg = C(42, 37, 47); }
    else if (plat == L"Epic")   { *fg = C(183, 166, 245); *bg = C(35, 42, 64); }
    else if (plat == L"战网")   { *fg = C(93, 124, 255); *bg = C(26, 38, 65); }
    else if (plat == L"动视")   { *fg = C(93, 124, 255); *bg = C(26, 38, 65); }
    else if (plat == L"微软商店") { *fg = C(143, 209, 79); *bg = C(31, 46, 48); }
    else if (plat == L"坦克世界") { *fg = C(215, 180, 90); *bg = C(38, 43, 49); }
    else if (plat == L"自家")   { *fg = C(138, 155, 176); *bg = C(30, 41, 57); }
    else                        { *fg = C(255, 184, 77);  *bg = C(42, 44, 47); }
}
// 组头右侧徽章区从哪开始（×N 和平台框的宽度先扣掉）
static float FacRightX(Graphics& g, int i)
{
    const FacItem& it = gFacItems[i];
    const DatLine& l = gN.lines[it.line];
    float rightX = LEFT_W - 20;
    if (it.cnt > 1) {
        std::wstring d = it.open ? Fmt(L"\u00d7%d \u25b4", it.cnt) : Fmt(L"\u00d7%d \u25be", it.cnt);
        rightX -= MeasureText(g, d, 10) + 8;
    }
    std::wstring plat = PlatOf(l);
    if (plat.empty()) plat = L"（—）";   // 许可证这行没有平台令牌（第 4 列空）
    rightX -= (12 + MeasureText(g, plat, 12) + 6) + 8;
    return rightX;
}
// 登记册左边那个号：要用「许可证列表里显示的序号」（seq，连续不跳号），不是 dat 行号
// 「同款 N 个 exe」折叠起来的那几行也要算：它们的号跟组头一样，否则登记册里会误报「许可证里没有这一行」
static int FacSeqOfLine(int lineNo)
{
    if (!lineNo) return 0;
    BuildFacItems();
    int li = lineNo - 1;
    for (size_t i = 0; i < gFacItems.size(); i++) {
        const FacItem& it = gFacItems[i];
        if (it.sub != 0) continue;
        for (size_t k = 0; k < it.mems.size(); k++)
            if (it.mems[k] == li) return it.seq;
        if (it.mems.empty() && it.line == li) return it.seq;
    }
    return 0;
}
// 这行的许可来源标签：我们补的行是我们自己的许可，别写成原厂
static std::wstring LicTagText(int line, Color* fg, Color* bg)
{
    const DatLine& l = gN.lines[line];
    if (l.custom) { *fg = C(183, 166, 245); *bg = C(35, 42, 64); return L"（OvO）许可"; }
    if (LineNonFactoryCopy(line)) { *fg = KWARN; *bg = C(43, 38, 26); return L"手工许可"; }
    *fg = KOK; *bg = C(26, 44, 38); return L"原厂许可";
}
// 名字后面的框：许可来源 +「删除登记」+「删除许可证」。
// 防呆：原厂对版的行只挂许可来源，不给任何删除按钮。
// 先按名字两行里更宽的那行算起点，再夹到徽章左边。画和点用同一套算法，两边不会错位。
static bool NfChips(Graphics& g, int i, float y, float rightX,
                    float* badgeX, float* badgeW, float* delX, float* del2X, float* cy)
{
    const FacItem& it = gFacItems[i];
    if (it.sub != 0 || it.line < 0 || it.line >= (int)gN.lines.size()) return false;
    const DatLine& l = gN.lines[it.line];
    bool nf = LineNonFactoryCopy(it.line);
    bool mine = l.custom;                    // 我们补的许可证行
    const EntryRow* e = FindEntryByExe(l.exe);
    bool hasEnt = (nf || mine) && (e != nullptr);   // 原厂对版的不给删登记；本机有登记（flag 0 也算）就给
    bool canDelLine = mine;                  // 许可证只有我们补的才能删
    if (!nf && !mine && !(e && e->flag == 1)) return false;
    Color fg, bg;
    std::wstring txt = LicTagText(it.line, &fg, &bg);
    float BW = 16 + MeasureText(g, txt, 12);
    if (BW < 66) BW = 66;
    std::wstring en = l.name.empty() ? l.exe : l.name;
    std::wstring dispName = DisplayNameOf(l.exe, en);
    float tw = MeasureText(g, dispName, 12);
    float sw = MeasureText(g, ZhName(en).empty() ? l.exe : StripMarks(en), 9);
    if (sw > tw) tw = sw;
    const float DW = 66, DW2 = 76, GP = 6;
    float total = BW;
    if (hasEnt) total += GP + DW;
    if (canDelLine) total += GP + DW2;
    float x0 = 46 + tw + 12;
    float maxX = rightX - total - 6;
    if (x0 > maxX) x0 = maxX;
    if (x0 < 46) x0 = 46;
    *badgeX = x0;
    *badgeW = BW;
    *delX = hasEnt ? (x0 + BW + GP) : -1;
    *del2X = canDelLine ? ((hasEnt ? (x0 + BW + GP + DW) : (x0 + BW)) + GP) : -1;
    *cy = y + 4;   // 和名字那一行齐平（不是行内居中），框跟着名字走
    return true;
}
// 画名册里的一行（绝对坐标：x 从 12 起，y 为这一行的顶）
static void DrawFacRow(Graphics& g, int i, float y)
{
    const FacItem& it = gFacItems[i];
    const DatLine& l = gN.lines[it.line];
    if (it.sub == 1) {
        // 展开块的说明行：左侧竖线从这一行一直连到块底
        FillRect(g, R(25, y - 3, 2, it.h + 3), C(29, 58, 82));
        Text(g, it.dsh, 34, y + 1, LEFT_W - 52, 13, 9, KDIM2);
    } else if (it.sub == 2) {
        // 子行：左侧原始列（等宽）+ 行尾小标签
        FillRect(g, R(25, y, 2, it.h), C(29, 58, 82));
        float tagW = 0;
        if (!it.tag.empty()) {
            tagW = 14 + MeasureText(g, it.tag, 10);
            RectF tr = R(LEFT_W - 16 - tagW, y + 3, tagW, 20);
            RoundRect(g, tr, 3, C(20, 34, 48), true, C(45, 77, 102), 1.0f);
            Text(g, it.tag, LEFT_W - 16 - tagW, y + 4, tagW, 18, 10,
                 C(143, 166, 187), false, StringAlignmentCenter);
        }
        Text(g, it.dm, 34, y + 4, LEFT_W - 56 - tagW, 18, 10.5f,
             C(159, 180, 206), false, StringAlignmentNear, MONO);
    } else if (it.sub == 3) {
        FillRect(g, R(25, y, 2, it.h), C(29, 58, 82));
    } else {
        // 组头：一行名字（中文大 / 英文小）+ 平台徽章 + 行尾 ×N
        RectF hr = R(12, y, LEFT_W - 24, it.h - 1);
        if (ui.facHover == i) FillRect(g, hr, C(24, 36, 60));
        std::wstring en = l.name.empty() ? l.exe : l.name;
        std::wstring dispName = DisplayNameOf(l.exe, en);
        std::wstring zh = (dispName.empty() || _wcsicmp(dispName.c_str(), NiceName(en).c_str()) == 0) ? L"" : dispName;
        std::wstring plat = PlatOf(l);
        if (plat.empty()) plat = L"（—）";   // dat 第 4 列没有平台令牌
        float rightX = LEFT_W - 20;   // 右边留呼吸位，不然徽章右边框会贴到面板线被吞掉
        std::wstring dupTxt;
        if (it.cnt > 1) {
            dupTxt = it.open ? Fmt(L"\u00d7%d \u25b4", it.cnt) : Fmt(L"\u00d7%d \u25be", it.cnt);
            float dw = MeasureText(g, dupTxt, 10);
            Text(g, dupTxt, rightX - dw, y + 14, dw + 2, 16, 10, it.open ? KCY : KDIM2);
            rightX -= dw + 8;
        }
        Color pfg = KWARN, pbg = C(42, 44, 47);
        float bwx = 0;
        if (!plat.empty()) {
            if (plat == L"（—）") { pfg = C(120, 140, 165); pbg = C(20, 34, 48); }
            else PlatColors(plat, &pfg, &pbg);
            bwx = 12 + MeasureText(g, plat, 12) + 6;
            float by2 = y + (it.h - 25) / 2;
            RectF br = R(rightX - bwx, by2, bwx, 25);
            RoundRect(g, br, 3, pbg, true, pfg, 1.0f);
            Text(g, plat, rightX - bwx, by2 + 3, bwx, 19, 12, pfg, false, StringAlignmentCenter);
            rightX -= bwx + 8;
        }
        // 序号：名册里的第几条（连续不跳号），扫表时用来报「第几条」
        Text(g, Fmt(L"%d", it.seq), 14, y + 15, 24, 16, 9.5f, C(108, 126, 150), false,
             StringAlignmentFar, MONO);
        float nameX = 46;
        // 「非原厂版」+「还原」放在名字后面：先算落点，名字按它截断，免得两行字压到框上
        float nfBadgeX = 0, nfBadgeW = 0, nfRestoreX = 0, nfDelLineX = 0, nfY = 0;
        bool hasNf = NfChips(g, i, y, rightX, &nfBadgeX, &nfBadgeW, &nfRestoreX, &nfDelLineX, &nfY);
        float nameW = hasNf ? (nfBadgeX - nameX - 10) : (rightX - nameX - 2);
        if (nameW < 60) nameW = 60;
        if (!zh.empty()) {
            Text(g, zh, nameX, y + 5, nameW, 18, 12, l.custom ? KTX : C(205, 215, 231), l.custom);
            Text(g, StripMarks(en), nameX, y + 24, nameW, 14, 9, KDIM2);
        } else {
            Text(g, en, nameX, y + 5, nameW, 18, 12, l.custom ? KTX : C(205, 215, 231), l.custom);
            Text(g, l.exe, nameX, y + 24, nameW, 14, 9, KDIM2);
        }
        if (hasNf) {
            Color bfg, bbg;
            std::wstring btxt = LicTagText(it.line, &bfg, &bbg);
            TagChip(g, gHitMain, nfBadgeX, nfY, nfBadgeW, btxt, bfg, bbg, bfg, L"");
            if (nfRestoreX >= 0)
                TagChip(g, gHitMain, nfRestoreX, nfY, 66, L"删除登记",
                        C(186, 200, 216), C(20, 34, 48), C(120, 140, 165),
                        L"restore:" + std::to_wstring(it.line));
            if (nfDelLineX >= 0)
                TagChip(g, gHitMain, nfDelLineX, nfY, 76, L"删除许可证",
                        KBAD, KBADBG, KBAD,
                        L"delline:" + std::to_wstring(it.line));
        }
        if (l.custom) FillRect(g, R(12, y + 6, 2, it.h - 12), KWARN);
        // 行分隔线
        Pen sep(C(26, 40, 58), 1.0f);
        g.DrawLine(&sep, (REAL)(12 * S), (REAL)((y + it.h - 1) * S),
                   (REAL)((LEFT_W - 12) * S), (REAL)((y + it.h - 1) * S));
    }
}

// 这一行内容变了没有（变了才重渲染位图）
static int FacItemSig(int i)
{
    const FacItem& it = gFacItems[i];
    const DatLine& l = gN.lines[it.line];
    unsigned h = 2166136261u;
    for (const wchar_t* p : { l.name.c_str(), l.exe.c_str(), it.dsh.c_str(), it.dm.c_str(), it.tag.c_str() })
        for (const wchar_t* q = p; *q; ++q) { h ^= (unsigned)*q; h *= 16777619u; }
    // it.h 是 float：直接塞进 int 会把 34.6 / 34.2 截成同一签，改存百分位整数
    int vs[9] = { (int)(it.h * 100.0f + 0.5f), it.sub, it.open ? 1 : 0, it.cnt, ui.facHover == i ? 1 : 0, it.line,
                  (it.sub == 0 && LineNonFactoryCopy(it.line)) ? 1 : 0,
                  (it.sub == 0 && it.line >= 0 && it.line < (int)gN.lines.size() &&
                   FindEntryByExe(gN.lines[it.line].exe) != NULL) ? 1 : 0,
                  (it.sub == 0 && it.line >= 0 && it.line < (int)gN.lines.size() &&
                   gN.lines[it.line].custom) ? 1 : 0 };
    for (int v : vs) { h ^= (unsigned)v; h *= 16777619u; }
    if (l.custom) { h ^= 0x9e3779b9u; h *= 16777619u; }
    return (int)(h & 0x7fffffff);
}

static Bitmap* EnsureRowBmp(int i, float y)
{
    const FacItem& it = gFacItems[i];
    int rw = (int)((LEFT_W - 24) * S + 0.999f);
    int rh = (int)(it.h * S + 0.999f);
    if (rw < 1) rw = 1;
    if (rh < 1) rh = 1;
    if (i >= (int)gRowBmp.size()) {
        gRowBmp.resize(i + 1, NULL);
        gRowSig.resize(i + 1, -1);
    }
    int sig = FacItemSig(i);
    Bitmap* b = gRowBmp[i];
    if (b && gRowSig[i] == sig && (int)b->GetWidth() == rw && (int)b->GetHeight() == rh) return b;
    if (!b || (int)b->GetWidth() != rw || (int)b->GetHeight() != rh) {
        delete b;
        b = new Bitmap(rw, rh, PixelFormat32bppRGB);
        gRowBmp[i] = b;
    }
    {
        Graphics gb(b);
        gb.SetSmoothingMode(SmoothingModeAntiAlias);
        gb.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        gb.Clear(KCARD);                                   // 行底就是卡片底色
        gb.TranslateTransform(-(REAL)(12 * S), -(REAL)(y * S));   // 行内仍按整窗绝对坐标画
        gSuppressHits = true;
        DrawFacRow(gb, i, y);
        gSuppressHits = false;
    }
    gRowSig[i] = sig;
    return b;
}

static void FreeRowBmps()
{
    for (size_t i = 0; i < gRowBmp.size(); i++) delete gRowBmp[i];
    gRowBmp.clear(); gRowSig.clear();
}

/* 行位图只给「看得见的行」留：一行是 912×92×32bit ≈ 335KB，65 行全缓存要多 22MB。
   翻到别的行时把离视野远的那些放掉（前后各留 8 行当缓冲），内存就不再跟着翻页长大。 */
static void TrimRowBmps(int firstVis, int lastVis)
{
    if (gRowBmp.empty()) return;
    const int keep = 4;
    for (int i = 0; i < (int)gRowBmp.size(); i++) {
        if (!gRowBmp[i]) continue;
        if (i >= firstVis - keep && i <= lastVis + keep) continue;
        delete gRowBmp[i];
        gRowBmp[i] = NULL;
        gRowSig[i] = -1;
    }
}

// 登记册一行的行尾按钮（画和点共用这一套，别各算一套）
struct RowBtn { std::wstring txt, id; float w; Color fg, bg, bd; bool live; };
static void RowBtns(const Target& t, int i, std::vector<RowBtn>* out)
{
    out->clear();
    std::wstring ix = std::to_wstring(i);
    // 「删除」一颗就够，删什么由许可来源决定（防呆：原厂许可一律不给删）
    //   手工许可 → 只删登记（许可证是原厂的，红线：不碰）
    //   （OvO）许可 → 删登记 + 删我们补的那行许可证，把干过的事收干净
    if (t.cat != 0 && (t.reg || (t.lineNo && t.custom)))
        out->push_back({ L"删除", L"del2:" + ix, 62, KBAD, KBADBG, KBAD, true });
    if (t.reg && t.flag == 0)
        out->push_back({ L"准许", L"pass:" + ix, 58, KCY, KSTBG, KCY, true });
    if (t.reg && t.flag == 1) out->push_back({ L"已放行", L"", 66, KOK, C(26, 44, 38), KOK, false });
    if (t.reg && t.flag == 1 && t.lineNo == 0)
        // 登记还在、许可证那行没了（被删掉了）：给一颗把行补回来的入口
        out->push_back({ L"补许可证", L"fixlic:" + ix, 86, KCY, KSTBG, KCY, true });
    if (!t.reg)
        // 只有许可证、还没登记的那种：点它就选 exe，补登记 + flag=1 一次做完
        out->push_back({ L"补登+准许", L"fix:" + ix, 96, KCY, KSTBG, KCY, true });
}

// 区块标题行（登记册 / 许可证共用）：收起 = 一条行卡，展开 = 同一张卡换箭头朝下。
// 两块都收起时，卡与卡之间只留 8px —— 原来「两条分隔线夹一条空白」的画法已废弃。
static void SecHead(Graphics& g, float x, float y, float w, const wchar_t* title,
                    const std::wstring& right, Color rightFg, bool expanded, const wchar_t* hitId)
{
    const float HD_H = 36;
    RoundRect(g, R(x, y, w, HD_H), 6, KCARD, true, KLINE, 1.0f);
    Text(g, EllipText(g, title, 13.5f, 220), x + 14, y + 9, 220, 20, 13.5f, KTX, true);
    if (!right.empty()) {
        // 右边那串（「4 条」之类）右对齐时宽度是死的，译文一长就整串反向往左顶，压在标题上。
        // 按标题实测宽度让位：给标题留出它的实际宽度 + 10，剩下的才归右串，不够就截省略号。
        float tw = MeasureText(g, title, 13.5f, true);
        if (tw > 220) tw = 220;
        float rx = x + 14 + tw + 10;
        float rw = (x + w - 38) - rx;
        if (rw < 24) rw = 24;
        Text(g, EllipText(g, right, 11.5f, rw - 2), rx, y + 11, rw, 18, 11.5f, rightFg, false, StringAlignmentFar);
    }
    // 折叠箭头（几何画）：收起朝右、展开朝下；箭头在行尾，整条行都是热区
    float cxp = (x + w - 14) * S, cyp = (y + HD_H / 2) * S;
    PointF tri[3];
    if (!expanded) {
        tri[0] = PointF(cxp - 4 * S, cyp - 6 * S); tri[1] = PointF(cxp + 4 * S, cyp); tri[2] = PointF(cxp - 4 * S, cyp + 6 * S);
    } else {
        tri[0] = PointF(cxp - 6 * S, cyp - 3 * S); tri[1] = PointF(cxp + 6 * S, cyp - 3 * S); tri[2] = PointF(cxp, cyp + 5 * S);
    }
    SolidBrush tb(KDIM);
    g.FillPolygon(&tb, tri, 3);
    if (hitId) HitAdd(gHitMain, hitId, R(x, y, w, HD_H));
}

static void DrawLeft(Graphics& g, float H)
{
    Pen pl(KLINE, 1.0f);

    const float HD_H = 36, HD_GAP = 8, HD_IN = 6;   // 行卡高 / 两块之间 / 标题卡与自己的列表卡之间
    float panelX = 11, panelW = LEFT_W - 22;

    float handTop = 60;
    SecHead(g, panelX, handTop, panelW, L"登记册", Fmt(L"%d 条", (int)gRows.size()),
            gRows.empty() ? KDIM2 : KDIM, !ui.handCollapsed, L"handCol");

    float rowH = HAND_ROW_H, gap = 0;
    float listTop = handTop + HD_H + HD_IN;
    // 许可证收起时，登记册吃满下面（只给许可证那张标题卡留 HD_H + HD_GAP）；展开时最多 5 行
    float availHand = (H / S) - 12 - HD_H - HD_GAP - listTop;
    int fitRows = (int)((availHand - 8) / (rowH + gap));
    if (fitRows < 1) fitRows = 1;
    int capRows = ui.handCollapsed ? 0 : (ui.facCollapsed ? fitRows : 5);
    int wantRows = (int)gRows.size(); if (wantRows > capRows) wantRows = capRows;
    if (wantRows < 0) wantRows = 0;
    if (wantRows < 1 && !ui.handCollapsed) wantRows = 1;   // 收起时就是要 0 行，别硬塞一行
    float visibleH = wantRows * (rowH + gap);
    if (visibleH <= 0) {
        // 收起：整块列表一格都不画，高度全让给下面；命中/滚动状态一并作废
        gRectHand = R(0, 0, 0, 0);
        gHandListPx = RECT{ 0, 0, 0, 0 };
        gHandListTop = -1;
        gHandRows = 0; gHandMaxScroll = 0; gHandMaxScrollPx = 0;
        gHandTargetPx = 0; gHandScrollPx = 0;
    } else {
    gRectHand = R(panelX, listTop, panelW, visibleH + 8);
    gHandListTop = listTop; gHandListVis = visibleH;   // 悬停命中跟绘制用同一组数（见 HandRowAt）
    gHandListPx.left   = (LONG)((panelX - 1) * S);
    gHandListPx.top    = (LONG)((listTop - 1) * S);
    gHandListPx.right  = (LONG)((LEFT_W - 2) * S);   // 得盖住右边的滚动条，不然滚的时候 thumb 一直不动
    gHandListPx.bottom = (LONG)((listTop + visibleH + 9) * S);
    RoundRect(g, R(panelX, listTop, panelW, visibleH + 8), 6, KCARD, true, KLINE, 1.0f);
    if (gRows.empty()) {
        gHandRows = 1; gHandMaxScroll = 0;
        TextW(g, L"还没扫到任何登记 —— 开一次游戏让 Nahimic 认一遍，或点下面「登记适配新游戏」。",
              panelX + 12, listTop + 12, panelW - 24, 22, 11.5f, KDIM2);
    } else {
        int visible = (int)(visibleH / (rowH + gap));
        gHandRows = visible;
        // 和许可证同一套：按像素滚、缓动跟过去。整行跳会显得一顿一顿的。
        float totalH = (float)gRows.size() * (rowH + gap);
        float maxPx = totalH - visibleH;
        if (maxPx < 0) maxPx = 0;
        gHandMaxScrollPx = (int)maxPx;
        if (gHandTargetPx > gHandMaxScrollPx) gHandTargetPx = gHandMaxScrollPx;
        if (!gHandAnim) gHandScrollPx = gHandTargetPx;
        if (gHandScrollPx > gHandMaxScrollPx) gHandScrollPx = gHandMaxScrollPx;
        if (gHandScrollPx < 0) gHandScrollPx = 0;
        gHandMaxScroll = gHandMaxScrollPx;
        GraphicsState hs = g.Save();
        g.SetClip(R(panelX + 1, listTop + 2, panelW - 2, visibleH + 4));
        float base = listTop + 4 - (float)gHandScrollPx;
        for (int i = 0; i < (int)gRows.size(); i++) {
            const Target& t = gRows[i];
            float y = base + i * (rowH + gap);
            if (y + rowH <= listTop + 1 || y >= listTop + visibleH) continue;   // 视图外的行连字都不排
            /* 悬停：整行垫一层淡蓝，和许可证同色（只垫在行内，不碰上面那条分隔线） */
            if (ui.handHover == i)
                RoundRect(g, R(panelX + 1, y + 1, panelW - 2, rowH - 4), 4, C(24, 36, 60), false, C(0, 0, 0), 0.0f);
            if (i > 0)
                g.DrawLine(&pl, (REAL)((panelX + 8) * S), (REAL)((y - 1) * S),
                           (REAL)((panelX + panelW - 8) * S), (REAL)((y - 1) * S));
            std::wstring disp = DisplayNameOf(t.exe, t.name);
            if (disp.empty()) disp = t.name;
            bool deadPath = (t.reg && !FileAlive(t.path));

            // 行尾按钮：一颗「删除」+ 放行/已放行/准许
            std::vector<RowBtn> btns;
            RowBtns(t, i, &btns);
            float chipsW = 0;
            for (size_t b = 0; b < btns.size(); b++) chipsW += btns[b].w + 8;
            float cy = y + (rowH - 25) / 2;
            float cx = panelX + panelW - 11;
            // 整行先登记命中，行尾按钮随后登记 —— 后登记的优先级更高，否则点按钮会被整行吃掉
            HitAdd(gHitMain, L"row:" + std::to_wstring(i), R(panelX + 1, y, panelW - 2, rowH - 2));
            for (size_t b = 0; b < btns.size(); b++) {
                TagChip(g, gHitMain, cx - btns[b].w, cy, btns[b].w, btns[b].txt,
                        btns[b].fg, btns[b].bg, btns[b].bd, btns[b].id);
                cx -= btns[b].w + 8;
            }

            // 序号不再占左边一列：名字下面用一行小字标「许可证第 N 行」（没有许可证行就说明一句）
            int rowSeq = FacSeqOfLine(t.lineNo);
            float nameX = panelX + 10;

            // 名字后面挂「许可来源」小标签（原厂许可 / 手工许可 / （OvO）许可）
            std::wstring tagTxt;
            Color tgFg = KWARN, tgBg = C(43, 38, 26);
            if (t.cat == 0)      { tagTxt = L"原厂许可"; tgFg = KOK;                tgBg = C(26, 44, 38); }
            else if (t.cat == 1) { tagTxt = L"手工许可"; tgFg = KWARN;              tgBg = C(43, 38, 26); }
            else                 { tagTxt = L"（OvO）许可"; tgFg = C(183, 166, 245);  tgBg = C(35, 42, 64); }
            // 许可证里根本没有这一行时，就没有「许可来源」可标——标签整颗不画
            if (t.lineNo == 0) tagTxt.clear();
            float tagW = tagTxt.empty() ? 0 : (14 + MeasureText(g, tagTxt, 12));

            float nameMax = panelX + panelW - 11 - chipsW - nameX - 8 - (tagW > 0 ? tagW + 8 : 0);
            if (nameMax < 70) nameMax = 70;
            Text(g, disp, nameX, y + 2, nameMax, 17, 12.5f, deadPath ? KBAD : KTX, true);
            // 名字下面两行细字（行高 46 不变，别动按钮和命中）：
            //   ① 这一行在许可证里的序号（同款折叠起来的那几行算组头的号，不能误报"没有这一行"）
            //   ② exe 全名 —— 同名不同 exe（本体/启动器、Steam/WeGame 版）靠这一行分辨
            std::wstring sub = rowSeq ? Fmt(L"许可证第 %d 行", rowSeq) : L"许可证里没有这一行";
            Text(g, sub, nameX, y + 20, nameMax, 12, 8.5f, KDIM2);
            std::wstring exeTxt = t.exe.empty() ? NahiExeName(t.path) : t.exe;
            Text(g, EllipText(g, exeTxt, 8.0f, nameMax), nameX, y + 31, nameMax, 13, 8.0f,
                 C(122, 142, 168), false, StringAlignmentNear, MONO);
            if (tagW > 0) {
                // 标签紧跟在名字后面：三行里谁最宽就按谁让开，别把任何一行压住
                float wName = MeasureText(g, disp, 12.5f, true);
                float wSub = MeasureText(g, sub, 8.5f);
                float wExe = MeasureText(g, exeTxt, 8.0f);
                float widest = wName;
                if (wSub > widest) widest = wSub;
                if (wExe > widest) widest = wExe;
                if (widest > nameMax) widest = nameMax;
                float tagX = nameX + widest + 10;
                // 标签只能长到「行尾按钮左边」为止：译文一长（德语那种「Werkslizenz …」）整枚框会
                // 顶着按钮甚至冲出栏宽，压在标题和窗口边上。到顶就截省略号，实在没地方就不画。
                float tagMaxW = panelX + panelW - 11 - chipsW - 8 - tagX;
                if (tagMaxW < 34) { tagMaxW = 0; }
                if (tagMaxW > 0 && tagW > tagMaxW) {
                    tagW = tagMaxW;
                    tagTxt = EllipText(g, tagTxt, 12, tagW - 14);
                }
                if (tagMaxW > 0)
                    TagChip(g, gHitMain, tagX, cy, tagW, tagTxt, tgFg, tgBg, tgFg, L"");
            }
        }
        g.Restore(hs);
        if (gHandMaxScrollPx > 0) {
            // 滚动条照下面许可证那套画：同位置、同宽、同配色
            float trackX = LEFT_W - 6, trackY = listTop + 6, trackH = visibleH - 6;
            FillRect(g, R(trackX, trackY, 3, trackH), C(23, 34, 51));
            float thumbH = trackH * visibleH / totalH;
            if (thumbH < 24) thumbH = 24;
            float thumbY = trackY + (trackH - thumbH) * gHandScrollPx / (float)gHandMaxScrollPx;
            FillRect(g, R(trackX, thumbY, 3, thumbH), C(70, 92, 120));
        }
    }
    }

    // 许可证（标题行整块可点：折叠 / 展开）
    float handBottom = (visibleH <= 0) ? (handTop + HD_H) : (listTop + visibleH + 8);
    float fy = handBottom + HD_GAP;
    SecHead(g, panelX, fy, panelW, L"许可证",
            Fmt(L"原厂 %d · 手工 %d", NahiFactoryCount(), NahiCustomLineCount()),
            KDIM2, !ui.facCollapsed, L"facCol");
    if (ui.facCollapsed) {
        // 收起：登记册已经把下面吃满，许可证列表一格都不画
        gRectFac = R(0, 0, 0, 0);
        gFacMaxScroll = 0;
        gFacInnerPx = RECT{ 0, 0, 0, 0 };
        gFacListBy = -1;                       // 收起时没有行可悬停
        if (!gRowBmp.empty()) FreeRowBmps();   // 收起时把行位图全放掉（下次展开按可视行现渲染）
        return;
    }

    float by = fy + HD_H + HD_IN;
    float bh = H / S - by - 12;
    if (bh < 80) bh = 80;
    RoundRect(g, R(11, by, LEFT_W - 22, bh), 6, KCARD, true, KLINE, 1.0f);
    gFacListBy = by; gFacListBh = bh;          // 悬停命中用（见 FacRowAt）

    BuildFacItems();
    int total = (int)gFacItems.size();
    float pad = 6; gFacListPad = pad;
    float totalH = 0;
    for (int i = 0; i < total; i++) totalH += gFacItems[i].h;
    float viewH = bh - pad * 2;
    if (viewH < 40) viewH = 40;
    float maxS = totalH - viewH;
    if (maxS < 0) maxS = 0;
    gFacMaxScroll = (int)maxS;
    gRectFac = R(12, by + 1, LEFT_W - 24, bh - 2);
    gFacInnerPx.left   = (LONG)(12 * S);
    gFacInnerPx.top    = (LONG)((by + 1) * S);
    gFacInnerPx.right  = (LONG)((LEFT_W - 12) * S);
    gFacInnerPx.bottom = (LONG)((by + bh - 1) * S);
    if (ui.facScroll > (int)maxS) ui.facScroll = (int)maxS;
    if (ui.facScroll < 0) ui.facScroll = 0;
    if (!gFacAnim) gFacTarget = ui.facScroll;   // 非动画状态下目标跟着实际走

    GraphicsState st = g.Save();
    g.SetClip(RectF(12 * S, by * S, (LEFT_W - 24) * S, bh * S));
    if ((int)gNfRect.size() != total) gNfRect.assign(total, RectF(0, 0, 0, 0));
    if ((int)gNfRect2.size() != total) gNfRect2.assign(total, RectF(0, 0, 0, 0));
    /* 局部重绘时只排这一条带里的行，行外的连文字都不排（MeasureText 才是真开销） */
    float cullTop = (gBandTop >= 0) ? (gBandTop > by ? gBandTop : by) : by;
    float cullBot = (gBandBot >= 0) ? (gBandBot < by + bh ? gBandBot : by + bh) : (by + bh);
    float y = by + pad - (float)ui.facScroll;
    int firstVis = -1, lastVis = -1;   // 真正落在可视区里的首尾行（用来裁行位图缓存，跟重绘带无关）
    for (int i = 0; i < total; i++) {
        const FacItem& it = gFacItems[i];
        if (y + it.h > by && y < by + bh) { if (firstVis < 0) firstVis = i; lastVis = i; }
        bool visible = (y + it.h > cullTop && y < cullBot);
        if (!visible) { y += it.h; continue; }
        if (it.sub == 0) {
            /* 命中与悬停矩形在正趟里登记；行本身来自行位图，滚动时只贴图不排版 */
            if (it.cnt > 1)
                HitAdd(gHitMain, L"facTog:" + ItGroupKey(gN.lines[it.line].name), R(12, y, LEFT_W - 24, it.h - 1));
            // 「删除登记」「删除许可证」两个框的位置得跟画的时候一模一样：同一套 NfChips 算
            gNfRect[i] = RectF(0, 0, 0, 0);
            gNfRect2[i] = RectF(0, 0, 0, 0);
            {
                float bx2 = 0, bw2 = 0, rx2 = -1, rx3 = -1, cy2 = 0;
                if (NfChips(g, i, y, FacRightX(g, i), &bx2, &bw2, &rx2, &rx3, &cy2)) {
                    if (rx2 >= 0) gNfRect[i] = RectF(rx2, cy2, 66, 25);
                    if (rx3 >= 0) gNfRect2[i] = RectF(rx3, cy2, 76, 25);
                }
            }
        }
        Bitmap* rb = EnsureRowBmp(i, y);
        if (rb) {
            int rw = (int)rb->GetWidth(), rh = (int)rb->GetHeight();
            g.DrawImage(rb, Rect((int)(12 * S), (int)(y * S), rw, rh), 0, 0, rw, rh, UnitPixel);
        }
        y += it.h;
    }
    if (total == 0)
        TextW(g, L"读不到许可证（管理员权限？）", 22, by + 12, LEFT_W - 44, 40, 10.5f, KBAD);
    if (firstVis >= 0) TrimRowBmps(firstVis, lastVis);
    g.Restore(st);

    // 滚动条（只在能滚时画）
    if (maxS > 0) {
        float trackX = LEFT_W - 6, trackY = by + pad, trackH = bh - pad * 2;
        FillRect(g, R(trackX, trackY, 3, trackH), C(23, 34, 51));
        float thumbH = trackH * viewH / totalH;
        if (thumbH < 24) thumbH = 24;
        float thumbY = trackY + (trackH - thumbH) * ui.facScroll / maxS;
        FillRect(g, R(trackX, thumbY, 3, thumbH), C(70, 92, 120));
    }
}

// 许可证第 i 行在窗口像素里的矩形：从布局现算（列表卡顶边 + 内边距 - 滚动量 + 前面各行的高度）。
// 子行不参与悬停，跟原来一样只给组头。
static bool FacRowRectAt(int i, RectF* out)
{
    if (i < 0 || i >= (int)gFacItems.size()) return false;
    if (gFacListBy < 0 || gFacListBh <= 0) return false;
    float y = gFacListBy + gFacListPad - (float)ui.facScroll;
    for (int k = 0; k < i; k++) y += gFacItems[k].h;
    float h = gFacItems[i].h;
    if (y + h <= gFacListBy + 1 || y >= gFacListBy + gFacListBh - 1) return false;   // 滚出视口
    out->X = (NW + 12) * S; out->Y = y * S;
    out->Width = (LEFT_W - 24) * S; out->Height = (h - 1) * S;
    return true;
}

static int FacRowAt(float mx, float my)
{
    if (gFacListBy < 0 || gFacListBh <= 0) return -1;
    if (mx < (NW + 11) * S || mx > (NW + LEFT_W - 2) * S) return -1;
    for (int i = 0; i < (int)gFacItems.size(); i++) {
        if (gFacItems[i].sub != 0) continue;
        RectF r;
        if (FacRowRectAt(i, &r) && my >= r.Y && my <= r.Y + r.Height) return i;
    }
    return -1;
}

/* 登记册第 i 行在窗口像素里的矩形：同样从布局现算
   （列表卡顶边 + 行内起点 4 - 像素滚动 + i×行高），和绘制循环的 base 是同一个式子 */
static bool HandRowRectAt(int i, RectF* out)
{
    if (i < 0 || i >= (int)gRows.size()) return false;
    if (gHandListTop < 0 || gHandListVis <= 0) return false;
    float y = gHandListTop + 4 - (float)gHandScrollPx + i * HAND_ROW_H;
    if (y + HAND_ROW_H <= gHandListTop + 1 || y >= gHandListTop + gHandListVis - 1) return false;   // 滚出视口
    out->X = (NW + 12) * S; out->Y = y * S;
    out->Width = (LEFT_W - 24) * S; out->Height = (HAND_ROW_H - 4) * S;
    return true;
}

static int HandRowAt(float mx, float my)
{
    if (gHandListTop < 0 || gHandListVis <= 0) return -1;
    if (mx < (NW + 11) * S || mx > (NW + LEFT_W - 2) * S) return -1;
    for (int i = 0; i < (int)gRows.size(); i++) {
        RectF r;
        if (HandRowRectAt(i, &r) && my >= r.Y && my <= r.Y + r.Height) return i;
    }
    return -1;
}

/* 最近一次鼠标位置（客户端像素）。滚动时鼠标不动、行在动，
   高亮得按新位置重算，不然会留在原来那一行上 */
static POINT gLastMouse{ -1, -1 };
static void FacHoverSync()
{
    int hv = (gLastMouse.x < 0) ? -1 : FacRowAt((float)gLastMouse.x, (float)gLastMouse.y);
    if (hv == ui.facHover) return;
    ui.facHover = hv;      // 滚动那一帧本来就要整块重绘，不用再单独请求
}
static void HandHoverSync()
{
    int hv = (gLastMouse.x < 0) ? -1 : HandRowAt((float)gLastMouse.x, (float)gLastMouse.y);
    if (hv == ui.handHover) return;
    ui.handHover = hv;
}

// 悬停只刷的那一条带：整栏宽，那一行上下各留 2px
static RECT FacBandOf(const RectF& r)
{
    RECT rc;
    rc.left = (LONG)((NW + 11) * S); rc.right = (LONG)((NW + LEFT_W - 2) * S);
    rc.top = (LONG)(r.Y - 2 * S);    rc.bottom = (LONG)(r.Y + r.Height + 2 * S);
    return rc;
}

// ---------------------------------------------------------------- 滚动做法：局部重绘 + 缓存自搬 + 缓动
static RECT ClipPx(RECT r)
{
    if (r.left < 0) r.left = 0;
    if (r.top < 0) r.top = 0;
    if (r.right > gCacheW) r.right = gCacheW;
    if (r.bottom > gCacheH) r.bottom = gCacheH;
    return r;
}

// 整窗缓存改成 DIB 段：GDI+ 直接写 DIB 内存，上屏用 GDI BitBlt（几毫秒 → 几十微秒）
// 24 位而不是 32 位：这张图只是「画好再贴到屏幕」，不需要 alpha 通道；全屏尺寸下
// 32 位比 24 位多占三分之一内存。两版成图逐像素比对无差异（AA/ClearType 都不受影响）。
static HBITMAP gCacheDib = NULL;
static HDC     gCacheDC = NULL;
static void*   gCacheBits = NULL;

static void FreeCache()
{
    delete gCache; gCache = NULL;
    if (gCacheDC) { DeleteDC(gCacheDC); gCacheDC = NULL; }
    if (gCacheDib) { DeleteObject(gCacheDib); gCacheDib = NULL; }
    gCacheBits = NULL;
    gCacheW = gCacheH = 0;
}

static bool EnsureCache(int w, int h)
{
    if (gCache && gCacheW == w && gCacheH == h) return true;
    FreeCache();
    if (w <= 0 || h <= 0) return false;
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;          // 自上而下，和 GDI+ 坐标一致
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 24;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = NULL;
    HDC hdc = CreateCompatibleDC(NULL);
    HBITMAP dib = CreateDIBSection(hdc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!dib || !bits) {
        if (dib) DeleteObject(dib);
        if (hdc) DeleteDC(hdc);
        return false;
    }
    SelectObject(hdc, dib);
    gCacheDC = hdc; gCacheDib = dib; gCacheBits = bits;
    gCache = new Bitmap(w, h, ((w * 3 + 3) / 4) * 4, PixelFormat24bppRGB, (BYTE*)bits);
    gCacheW = w; gCacheH = h;
    return true;
}

// --savepng=<path>：整窗画完一帧就把画布存成 PNG 并退出。
// 截图不必再抢前台（桌面上开着别的窗口时 SetForegroundWindow 常被系统顶掉），只在 lab 里用。
static std::wstring gSavePng;
static void SaveCachePng(const std::wstring& path)
{
    if (!gCache) return;
    CLSID png;
    png.Data1 = 0x557cf406; png.Data2 = 0x1a04; png.Data3 = 0x11d3;
    png.Data4[0] = 0x9a; png.Data4[1] = 0x73; png.Data4[2] = 0x00;
    png.Data4[3] = 0x00; png.Data4[4] = 0xf8; png.Data4[5] = 0x1e; png.Data4[6] = 0xf3; png.Data4[7] = 0x2e;
    gCache->Save(path.c_str(), &png, NULL);
}

// 名册栏的几何全局量一律是"本栏坐标"，画完后必须整体右移 NW*S 才对得上窗口坐标。
// 整窗重画和局部重画都要调用它，否则局部重画会把偏移量覆盖掉（点击就全落到假坐标上）。
static void OffsetLeftGeom(float offX)
{
    gRectHand.X += offX; gRectFac.X += offX;
    gHandListPx.left += (LONG)offX; gHandListPx.right += (LONG)offX;
    gFacInnerPx.left += (LONG)offX; gFacInnerPx.right += (LONG)offX;
}

// 只把左栏重画进 rc 这块（在缓存位图上），再只把 rc 刷到窗口
static void RepaintLeftRect(RECT rcIn)
{
    if (!gCache || !gHwnd) { Redraw(); return; }
    RECT rc = ClipPx(rcIn);
    if (rc.right <= rc.left || rc.bottom <= rc.top) return;
    ULONGLONG t0 = gPerfLog ? GetTickCount64() : 0;
    {
        Graphics g(gCache);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        g.SetClip(Rect(rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top));
        g.TranslateTransform(NW * S, 0);          // 名册栏在自己的坐标系里画
        gSuppressHits = true;
        gBandTop = rc.top / S; gBandBot = rc.bottom / S;   // 让 DrawLeft 只排这块里的行
        DrawLeft(g, (float)gCacheH);
        gBandTop = gBandBot = -1;
        gSuppressHits = false;
        OffsetLeftGeom(NW * S);
    }
    ULONGLONG t1 = gPerfLog ? GetTickCount64() : 0;
    InvalidateRect(gHwnd, &rc, FALSE);
    UpdateWindow(gHwnd);
    if (gPerfLog) {
        gPerfDraw += (double)(t1 - t0);
        gPerfBlit += (double)(GetTickCount64() - t1);
    }
}

// 把名册可见区的内容在缓存位图里整体搬 dy 像素
static void BlitFacCache(int dy)
{
    // 不再用 GDI BitBlt 搬 GDI+ 位图（alpha/临时 DIB 会把画面弄脏）；
    // 行位图缓存之后每帧直接重画整块名册就够了，这个函数留着备用。
    (void)dy;
}

// 名册滚动：目标值 + 起缓动定时器
static void FacScrollTo(int t)
{
    if (t < 0) t = 0;
    if (t > gFacMaxScroll) t = gFacMaxScroll;
    gFacTarget = t;
    if (ui.facScroll == t) return;
    if (!gFacAnim) { gFacAnim = true; SetTimer(gHwnd, 2, 15, NULL); }
}

// 缓动一帧：搬像素 → 只补新露出的那条 → 只刷那条
static void FacAnimTick()
{
    if (ui.modal != M_NONE) {           // 有弹层时别在遮罩上画
        ui.facScroll = gFacTarget;
        gFacAnim = false; if (!gHandAnim) KillTimer(gHwnd, 2);
        Redraw();
        return;
    }
    int diff = gFacTarget - ui.facScroll;
    if (diff == 0) { gFacAnim = false; if (!gHandAnim) KillTimer(gHwnd, 2); return; }

    int step = (int)(diff * 0.40f);
    if (step == 0) step = (diff > 0 ? 1 : -1);
    if ((diff > 0 && step > diff) || (diff < 0 && step < diff)) step = diff;

    ULONGLONG t0 = gPerfLog ? GetTickCount64() : 0;
    ui.facScroll += step;
    FacHoverSync();

    /* 行已经是位图，整块重画名册也就几次贴图；不做像素自搬 */
    RECT band;
    band.left   = gFacInnerPx.left - (LONG)(1 * S);
    band.right  = (LONG)(((NW + LEFT_W - 2)) * S);
    band.top    = gFacInnerPx.top - (LONG)(1 * S);
    band.bottom = gFacInnerPx.bottom + (LONG)(1 * S);
    RepaintLeftRect(band);

    if (gPerfLog) { gPerfFrames++; gPerfMs += (double)(GetTickCount64() - t0); }
    if (ui.facScroll == gFacTarget) {
        gFacAnim = false; if (!gHandAnim) KillTimer(gHwnd, 2);
        if (gPerfLog && gPerfFrames > 0)
            DbgLog(Fmt(L"perf: 滚动 %d 帧，平均 %.2f ms/帧（排字 %.2f / 上屏 %.2f）",
                       gPerfFrames, gPerfMs / gPerfFrames,
                       gPerfDraw / gPerfFrames, gPerfBlit / gPerfFrames));
        gPerfFrames = 0; gPerfMs = 0; gPerfDraw = 0; gPerfBlit = 0;
    }
}

// 登记册的缓动，和许可证同一套参数：一格滚 1.2 行左右，40% 逼近
static int  gHandFrames = 0;
static ULONGLONG gHandStart = 0;
static int  gHandFrom = 0;
static void HandScrollTo(int t)
{
    if (t < 0) t = 0;
    if (t > gHandMaxScrollPx) t = gHandMaxScrollPx;
    gHandTargetPx = t;
    if (gHandScrollPx == t) return;
    if (!gHandAnim) {
        gHandAnim = true; gHandFrames = 0; gHandFrom = gHandScrollPx;
        gHandStart = GetTickCount64();
        SetTimer(gHwnd, 2, 15, NULL);
    }
}

static void HandAnimTick()
{
    if (ui.modal != M_NONE) {
        gHandScrollPx = gHandTargetPx;
        gHandAnim = false;
        if (!gFacAnim) KillTimer(gHwnd, 2);
        Redraw();
        return;
    }
    int diff = gHandTargetPx - gHandScrollPx;
    if (diff == 0) { gHandAnim = false; if (!gFacAnim) KillTimer(gHwnd, 2); return; }
    int step = (int)(diff * 0.40f);
    if (step == 0) step = (diff > 0 ? 1 : -1);
    if ((diff > 0 && step > diff) || (diff < 0 && step < diff)) step = diff;
    gHandScrollPx += step;
    HandHoverSync();
    gHandFrames++;
    RepaintLeftRect(gHandListPx);
    if (gHandScrollPx == gHandTargetPx) {
        gHandAnim = false; if (!gFacAnim) KillTimer(gHwnd, 2);
        DbgLog(Fmt(L"hand anim %d -> %d 用了 %d 帧 / %d ms", gHandFrom, gHandTargetPx,
                   gHandFrames, (int)(GetTickCount64() - gHandStart)));
        gHandFrames = 0;
    }
}

static void DrawToast(Graphics& g, float Wl);   // 先声明：局部重画要补画提示条

// 浮窗大小那一行（标签 + 滑轨 + 百分比）。拖动时只重画这一行，所以单独抽出来
static void DrawOsdSizeRow(Graphics& g, float x, float w, float sy)
{
    gSzRowX = x; gSzRowW = w; gSzRowY = sy;
    Text(g, L"浮窗大小", x + 14, sy + 7, 56, 16, 10.5f, KDIM2);
    float tw = w - 74 - 60;
    RectF track = R(x + 70, sy + 11, tw, 4);
    RoundRect(g, track, 2.0f, KLINE2, true, KLINE2, 1.0f);
    float tt = (gOsdScale - OSD_SMIN) / (OSD_SMAX - OSD_SMIN);
    if (tt < 0) tt = 0;
    if (tt > 1) tt = 1;
    if (tw * tt > 2.0f) FillRect(g, R(x + 70, sy + 11, tw * tt, 4), C(52, 170, 190));
    Dot(g, x + 70 + tw * tt, sy + 13.0f, 6.5f, KCY);
    Text(g, Fmt(L"%.0f%%", gOsdScale * 100), x + w - 54, sy + 7, 40, 16, 10.5f,
         KTX, false, StringAlignmentFar);
    gRectOsdTrack = track;
    // 从 sy 起：再往上 2px 就压到上一行「屏幕显示」开关的命中区了
    HitAdd(gHitRight, L"osdsize", R(x + 14, sy, w - 28, 24));
}

// ---------------------------------------------------------------- 左窄栏：桥接 + 登记大按钮
// 声音去向的当前档（定义在后面，绘制要先用）
static std::wstring RouteMode();
static std::wstring AppTarget();
static std::wstring ExeNameOfPath(const std::wstring& p);
static int gAppRc = -1;     // 定向这一档的当前状态：0=已经设好，1=等它出声，2=没设成，-1=还没试过
static std::wstring gRouteSel;          // 声音去向里"选中的"那一档：先选好，点下面的按钮才真的动声音
static bool gPickThenStart = false;     // 选了「指定游戏」但还没挑程序：点开始桥接时先弹名单，挑完直接开
static std::wstring RouteSel() { return gRouteSel.empty() ? std::wstring(L"off") : gRouteSel; }

// 体检结果翻成一句人话：控制台现在能不能正常打开，就看这一句
static void HealthRefreshText()
{
    ui.injBlocked = NahiInjectBlocked();     // 顺手把「注入拦截」那个开关的真实状态读出来
    NahiHealth h = NahiCheckHealth();
    if (!h.svcAlive) { ui.svcTxt = L"服务没跑"; ui.svcLevel = 2; return; }
    if (h.daemonCount < 3) { ui.svcTxt = Fmt(L"缺守护 %d/3", h.daemonCount); ui.svcLevel = 2; return; }
    if (!h.sameGen) { ui.svcTxt = L"孤儿守护"; ui.svcLevel = 2; return; }
    if (h.ageSec >= 0 && h.ageSec < 8) { ui.svcTxt = Fmt(L"准备中 %ds", 8 - h.ageSec); ui.svcLevel = 1; return; }
    ui.svcTxt = L"正常"; ui.svcLevel = 0;
}

// 一排三张窄卡（等宽、同高 58）：左「Nahimic 修复」、中「控制台体检」、右「注入拦截」
// 前两张占 2/3，第三张占 1/3（用户指定的位置：修复和打开追踪器右边那一格）
// 窄卡标题 + 右上状态词：按标题实测宽度给状态词让位。
// 原来标题框写死 cw-72、状态词死钉在 cw-56 起，中文够用；译文一长（「Nahimic fix」写成
// 「Nahimic-Reparatur …」那种）两边就压在同一个像素上。现在先量标题，再拿剩下的宽度给状态词。
static void CardHead(Graphics& g, float x, float cw, float fy, const wchar_t* title,
                    const std::wstring& st, Color stc)
{
    // 先量状态词的真实宽度：它右对齐钉在卡右内边，左边到哪儿就是标题能用的尽头。
    // 原来两处宽度都是写死的（标题 cw-52、状态词 44 钉在 cw-56），中文刚好贴边不显眼；
    // 译文一长（「Nahimic-Reparatur」「未使用に近い」这类）两边就叠在同一行像素上。
    float ws = MeasureText(g, st, 9.5f) + 2;
    if (ws > cw * 0.52f) ws = cw * 0.52f;         // 状态词再长也只占一半卡，标题好歹留半张
    if (ws < 24) ws = 24;
    float sx = x + cw - 12 - ws;
    float tw = MeasureText(g, title, 11.8f, true);
    float availTitle = (sx - 6) - (x + 12);        // 留 6px 空隙，别贴着状态词
    if (tw > availTitle) tw = availTitle;
    if (tw < 18) tw = 18;
    Text(g, EllipText(g, title, 11.8f, tw + 8), x + 12, fy + 8, tw + 2, 18, 11.8f, KTX, true);
    Text(g, EllipText(g, st, 9.5f, ws + 2), sx, fy + 11, ws, 16, 9.5f, stc, false, StringAlignmentFar);
}
static void DrawFixCards(Graphics& g, float x, float w, float fy)
{
    float gap = 10, fh = 58;
    float cw = (w - gap * 2) / 3;

    // 左：修复
    {
        RoundRect(g, R(x, fy, cw, fh), 6, KCARD, true, KLINE, 1.0f);
        // 标题和状态词交给 CardHead，别互相压（见它的注释）
        Color stc = ui.fixState == 1 ? KCY : (ui.fixState == 3 ? KBAD : KDIM2);
        std::wstring stTxt = ui.fixBusy ? L"修复中"
            : (ui.fixState == 0 ? L"未用过" : (ui.fixState == 1 ? L"已修好" : L"没修好"));
        CardHead(g, x, cw, fy, L"Nahimic 修复", stTxt, stc);

        RectF fb = R(x + 12, fy + 30, cw - 24, 24);
        RoundRect(g, fb, 5, KBTNBG2, true, KLINE2, 1.0f);   // 与「控制台体检」那颗按钮同一套色
        Text(g, ui.fixBusy ? L"正在修…" : L"一键修复", x + 12, fy + 33, cw - 24, 20, 11.5f,
             ui.fixBusy ? KDIM : C(150, 232, 240), true, StringAlignmentCenter, NULL);
        if (!ui.fixBusy) HitAdd(gHitRight, L"nahifix", fb);
    }

    // 中：控制台体检（只看「控制台现在能不能正常打开」，按钮直接开声音追踪器那页）
    {
        float rx = x + cw + gap;
        RoundRect(g, R(rx, fy, cw, fh), 6, KCARD, true, KLINE, 1.0f);

        std::wstring sv = ui.svcTxt;
        Color sc = KCY;
        if (ui.svcLevel == 1) sc = KWARN;
        else if (ui.svcLevel == 2) sc = KBAD;
        else if (ui.svcLevel == 3) sc = KDIM2;
        CardHead(g, rx, cw, fy, L"控制台状态", sv, sc);

        RectF sb = R(rx + 12, fy + 30, cw - 24, 24);
        RoundRect(g, sb, 5, KBTNBG2, true, KLINE2, 1.0f);
        Text(g, L"打开追踪器", rx + 12, fy + 33, cw - 24, 20, 11.5f, C(150, 232, 240), true,
             StringAlignmentCenter, NULL);
        HitAdd(gHitRight, L"nahicon", sb);
    }

    // 右 1/3：注入拦截（正常状态放行；点了才拦，随时能恢复）
    // 拦截 = 把两处钩子模块改名 + 重启服务。
    {
        float tx = x + (cw + gap) * 2;
        RoundRect(g, R(tx, fy, cw, fh), 6, KCARD, true, KLINE, 1.0f);

        std::wstring st = ui.injBusy ? L"切换中" : (ui.injBlocked ? L"已拦截" : L"未启用");
        Color injSt = ui.injBusy ? KDIM : (ui.injBlocked ? KWARN : KDIM2);
        CardHead(g, tx, cw, fy, L"注入拦截", st, injSt);

        RectF ib = R(tx + 12, fy + 30, cw - 24, 24);
        Color ibg = (ui.injBlocked && !ui.injBusy) ? C(58, 44, 20) : KBTNBG2;
        Color iln = (ui.injBlocked && !ui.injBusy) ? C(140, 104, 40) : KLINE2;
        Color itx = ui.injBusy ? KDIM       : (ui.injBlocked ? C(246, 214, 150) : C(150, 232, 240));
        RoundRect(g, ib, 5, ibg, true, iln, 1.0f);
        Text(g, ui.injBusy ? L"正在切…" : (ui.injBlocked ? L"关闭拦截" : L"开启拦截"),
             tx + 12, fy + 33, cw - 24, 20, 11.5f, itx, true, StringAlignmentCenter, NULL);
        if (!ui.injBusy) HitAdd(gHitRight, L"nahiinj", ib);
    }
}

// 底部：登记大按钮 + 两行脚注（收紧到 52/36）
// 位置固定在左栏最下面，桥接展开/收起都不跟着动（用户要的"钉在这儿"）
static void DrawEntryBar(Graphics& g, float x, float w, float H)
{
    float btnH = 52, noteH = 36;
    float btnY = H / S - 12 - noteH - 6 - btnH;
    RectF br = R(x, btnY, w, btnH);
    LinearGradientBrush lg(PointF(br.X, br.Y), PointF(br.X, br.Y + br.Height),
                           C(64, 232, 214), C(30, 170, 200));
    g.FillRectangle(&lg, br);
    Pen pb(C(80, 244, 225), 1.0f);
    g.DrawRectangle(&pb, br);
    Text(g, L"+  登记适配新游戏", x, btnY + 13, w, 30, 15.5f, C(6, 24, 32), true, StringAlignmentCenter);
    HitAdd(gHitMain, L"add", br);

    Text(g, L"选一个正在跑的程序，补一行许可证、建一条登记，加完就出现在上面。",
         x, btnY + btnH + 7, w, 18, 11, KDIM2, false, StringAlignmentCenter);
    RectF rl = R(x, btnY + btnH + 24, w, 18);
    Text(g, L"许可证乱了？恢复纯净状态", x, btnY + btnH + 24, w, 18, 11, C(110, 190, 215),
         false, StringAlignmentCenter);
    HitAdd(gHitMain, L"pure", rl);
}

static void DrawBridgeCol(Graphics& g, float H)
{
    float Wl = NW;
    FillRect(g, R(0, 56, Wl, H / S - 56), KPANEL);
    Pen pd(KLINE, 1.0f);
    g.DrawLine(&pd, (REAL)(Wl * S), (REAL)(56 * S), (REAL)(Wl * S), (REAL)H);

    // 桥接卡（默认收起：刚打开只留一行标题，点标题才展开）
    std::wstring rmNow = RouteMode();              // 正在生效的那一档
    std::wstring rmSel = RouteSel();               // 现在选中的那一档（按下按钮才生效）
    float appDy = (rmSel == L"app") ? 42 : 0;      // 「指定游戏」多出一行挑游戏的
    float x = 11, w = Wl - 22, y = 67;
    bool on = ui.bridgeOn && ui.bs.running;
    bool col = ui.brCollapsed && !on;              // 桥接在跑就强制展开，别把「停止」藏起来
    float ch = col ? 44 : ((ui.latOsd ? 288 : 262) + appDy);
    RoundRect(g, R(x, y, w, ch), 6, KCARD, true, KLINE, 1.0f);
    Text(g, L"桥接", x + 14, y + (col ? 13 : 14), 180, 22, 13.5f, KTX, true);
    Text(g, on ? L"运行中" : L"未开", x + w - 92, y + (col ? 15 : 16), 54, 20, 12,
         on ? KCY : KDIM2, false, StringAlignmentFar);
    {
        // 折叠箭头（几何画）：收起朝右、展开朝下；整条标题都能点
        float cxp = (x + w - 20) * S, cyp = (y + (col ? 22 : 24)) * S;
        PointF tri[3];
        if (col) {
            tri[0] = PointF(cxp - 4 * S, cyp - 6 * S); tri[1] = PointF(cxp + 4 * S, cyp);
            tri[2] = PointF(cxp - 4 * S, cyp + 6 * S);
        } else {
            tri[0] = PointF(cxp - 6 * S, cyp - 5 * S); tri[1] = PointF(cxp + 6 * S, cyp - 5 * S);
            tri[2] = PointF(cxp, cyp + 3 * S);
        }
        // 运行中这颗箭头是禁用态：更暗一档（只换颜色，形状尺寸不动）
        SolidBrush tb(on ? KDIM2 : KDIM);
        g.FillPolygon(&tb, tri, 3);
        // 运行中不登记命中：点了什么都不发生、也不写配置。想收桥接卡得等停止之后
        if (!on) HitAdd(gHitRight, L"brCol", R(x, y, w, col ? ch : 40));
    }
    if (col) {
        // 收起：桥接内容一格都不画，下面两张小卡和底部按钮照旧
        DrawFixCards(g, x, w, y + ch + 10);
        DrawEntryBar(g, x, w, H);
        return;
    }
    TextW(g, L"选一张声卡当源，把它的 8 路原样搬到内置扬声器（不下混）。",
          x + 14, y + 44, w - 28, 40, 12, KDIM2);

    RectF dd = R(x + 14, y + 88, w - 28, 32);
    RoundRect(g, dd, 5, KBTNBG2, true, KLINE2, 1.0f);
    std::wstring dn = (ui.devSel >= 0 && ui.devSel < (int)ui.devs.size())
                      ? ui.devs[ui.devSel].name
                      : (ui.devs.empty() ? L"（没枚举到播放端点）" : L"（没有能用的声卡，点开挑一张）");
    if (ui.devSel >= 0 && ui.devSel < (int)ui.devs.size() && ui.devs[ui.devSel].ch > 0) {
        const DevItem& sd = ui.devs[ui.devSel];
        if (sd.builtin) dn += Tr(L"  ·  原生");
        if (sd.maxCh > sd.ch)
            dn += Fmt(L"  ·  现在 %s / 最高 %s", ChName(sd.ch).c_str(), ChName(sd.maxCh).c_str());
        else
            dn += Fmt(L"  ·  %s", ChName(sd.ch).c_str());
    }
    Text(g, EllipText(g, dn, 12.5f, w - 68), x + 22, y + 93, w - 68, 22, 12.5f, KTX);
    Text(g, L"\u25be", x + w - 36, y + 94, 18, 20, 12, KDIM, false, StringAlignmentCenter);
    HitAdd(gHitRight, L"devsel", dd);

    // 声音去向：手动 / 全部走桥接 / 指定游戏（三档单选）
    {
        float sy = y + 126, gap = 8, sw = (w - 28 - gap * 2) / 3;
        std::wstring rm = rmSel;
        struct { const wchar_t* id; const wchar_t* txt; bool act; } seg[3] = {
            { L"route:off", L"手动", rm == L"off" },
            { L"route:all", L"全部走桥接", rm == L"all" },
            { L"route:app", L"指定游戏", rm == L"app" },
        };
        for (int k = 0; k < 3; k++) {
            RectF sr = R(x + 14 + k * (sw + gap), sy, sw, 30);
            RoundRect(g, sr, 5, seg[k].act ? C(16, 50, 60) : KBTNBG2, true,
                      seg[k].act ? C(28, 100, 114) : KLINE2, 1.0f);
            Text(g, seg[k].txt, x + 14 + k * (sw + gap), sy + 6, sw, 20, 11.5f,
                 seg[k].act ? C(150, 232, 240) : KDIM, seg[k].act, StringAlignmentCenter);
            HitAdd(gHitRight, seg[k].id, sr);
        }
    }

    // 指定游戏：挑一个程序（它现在得在出声，设置才生效）
    if (rmSel == L"app") {
        RectF ga = R(x + 14, y + 162, w - 28, 30);
        RoundRect(g, ga, 5, KBTNBG2, true, KLINE2, 1.0f);
        std::wstring tgt = AppTarget();
        std::wstring show = tgt.empty() ? L"点这里挑一个游戏"
                                        : DisplayNameOf(ExeNameOfPath(tgt), L"");
        Text(g, EllipText(g, show, 11.5f, w - 68), x + 22, y + 168, w - 68, 20, 11.5f,
             tgt.empty() ? KDIM : KTX);
        Text(g, L"\u25be", x + w - 36, y + 168, 18, 20, 12, KDIM, false, StringAlignmentCenter);
        HitAdd(gHitRight, L"route:pick", ga);
    }

    // 一颗按钮管三件事：没开 → 按选中的走法开；开着且选中的就是当前的 → 停；
    // 开着但要换走法 → 换成新的那一档（桥不重开）
    std::wstring segName = Tr(rmSel == L"all" ? L"全部走桥接"
                          : (rmSel == L"app" ? L"指定游戏" : L"手动"));
    bool stopMode = on && (rmSel == rmNow);
    std::wstring btnTxt = !on ? std::wstring(L"开始桥接")
                        : (stopMode ? std::wstring(L"停止桥接")
                                    : Fmt(L"换成「%s」", segName.c_str()));
    RectF bb = R(x + 14, y + 162 + appDy, w - 28, 34);
    RoundRect(g, bb, 5, stopMode ? KBADBG : KBTNBG2, true, stopMode ? KBAD : KLINE2, 1.0f);
    Text(g, EllipText(g, btnTxt, 12.5f, w - 40), x + 14, y + 168 + appDy, w - 28, 24, 12.5f,
         stopMode ? KBAD : KCY, true, StringAlignmentCenter);
    HitAdd(gHitRight, L"bridge", bb);

    if (on && rmNow == L"app" && !AppTarget().empty()) {
        std::wstring nm = DisplayNameOf(ExeNameOfPath(AppTarget()), L"");
        std::wstring st = (gAppRc == 0) ? L"已走桥接" : L"等它出声就切过去";
        Text(g, EllipText(g, Fmt(L"%s：%s", nm.c_str(), Tr(st).c_str()), 10.5f, w - 28), x + 14, y + 198 + appDy,
             w - 28, 18, 10.5f, gAppRc == 0 ? KCY : KDIM2, false, StringAlignmentCenter);
    }
    else if (!on && rmSel == L"app" && !AppTarget().empty())
        Text(g, EllipText(g, DisplayNameOf(ExeNameOfPath(AppTarget()), L"") + Tr(L"：按下按钮才接过去"), 10.5f, w - 28),
             x + 14, y + 198 + appDy, w - 28, 18, 10.5f, KDIM2, false, StringAlignmentCenter);
    else if (on)
        Text(g, Fmt(L"%dch / %dHz · 已开 %s", ui.bs.srcCh, ui.bs.rate, UptimeText(ui.bs.uptimeSec).c_str()),
             x + 14, y + 198 + appDy, w - 28, 18, 11, KDIM2, false, StringAlignmentCenter);
    else if (ui.bs.msg[0])
        Text(g, ui.bs.msg, x + 14, y + 198 + appDy, w - 28, 18, 11, KDIM2);

    // 延迟：只报声音（桥接链路实测），跟“要不要上屏”挤在同一行
    float ly = y + 212 + appDy;
    {
        Pen pl(KLINE, 1.0f);
        g.DrawLine(&pl, (REAL)((x + 14) * S), (REAL)(ly * S), (REAL)((x + w - 14) * S), (REAL)(ly * S));
    }
    bool mok = on && ui.bs.measOk && ui.bs.latMeasMs > 0;
    Text(g, L"桥接延迟", x + 14, ly + 9, 56, 16, 10.5f, KDIM2);
    Text(g, mok ? Fmt(L"%.0f ms", ui.bs.latMeasMs) : (on ? L"测量中" : L"—"), x + 70, ly + 6, 92, 20, 13.5f,
         mok ? KCY : KDIM2, true);
    {
        RectF tg = R(x + w - 100, ly + 4, 86, 22);
        Text(g, L"屏幕显示", x + w - 100, ly + 9, 52, 16, 10.5f, ui.latOsd ? KTX : KDIM);
        float tx = x + w - 44, ty = ly + 7;
        RoundRect(g, R(tx, ty, 30, 16), 8, ui.latOsd ? C(16, 50, 60) : KBTNBG2, true,
                  ui.latOsd ? C(28, 100, 114) : KLINE2, 1.0f);
        Dot(g, ui.latOsd ? tx + 22 : tx + 8, ty + 8, 5, ui.latOsd ? C(76, 158, 170) : KDIM2);
        HitAdd(gHitRight, L"latosd", tg);
    }

    // 浮窗大小：只有上屏时才多出这一条滑条（能按住拖，也能滚轮微调）
    if (ui.latOsd) {
        DrawOsdSizeRow(g, x, w, ly + 26);
    } else {
        gRectOsdTrack = RectF(0, 0, 0, 0);
        gSzRowY = 0;
    }

    // 两张半宽小卡（修复 / Nahimic 服务监测）与底部按钮都抽成函数：收起桥接时也要画
    DrawFixCards(g, x, w, y + ch + 10);
    DrawEntryBar(g, x, w, H);
}

// 只重画左边那一条窄栏（整栏，兜底用）
static void RepaintCard()
{
    if (!gCache || !gHwnd) { Redraw(); return; }
    Graphics gc(gCache);
    gc.SetSmoothingMode(SmoothingModeAntiAlias);
    gc.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    gSuppressHits = true;
    DrawBridgeCol(gc, (float)gCacheH);
    gSuppressHits = false;
    DrawToast(gc, (float)gCacheW / S);
    RECT r{};
    r.left = 0; r.top = (LONG)(56 * S);
    r.right = (LONG)(NW * S); r.bottom = gCacheH;
    InvalidateRect(gHwnd, &r, FALSE);
}

// 拖滑条时只重画“浮窗大小”这一行：整栏重画太重，拖起来会一卡一卡的
static void RepaintSliderRow()
{
    if (!gCache || !gHwnd || gSzRowY <= 0) { RepaintCard(); return; }
    Graphics gc(gCache);
    gc.SetSmoothingMode(SmoothingModeAntiAlias);
    gc.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    FillRect(gc, R(gSzRowX + 2, gSzRowY - 2, gSzRowW - 4, 26), KCARD);   // 先把这一行擦回卡片底色（-2 起：再往上 1px 就是「屏幕显示」开关的下边框）
    gSuppressHits = true;
    DrawOsdSizeRow(gc, gSzRowX, gSzRowW, gSzRowY);
    gSuppressHits = false;
    DrawToast(gc, (float)gCacheW / S);
    RECT r{};
    r.left = (LONG)((gSzRowX) * S);
    r.top = (LONG)((gSzRowY - 3) * S);
    r.right = (LONG)((gSzRowX + gSzRowW + 1) * S);
    r.bottom = (LONG)((gSzRowY + 23) * S);
    InvalidateRect(gHwnd, &r, FALSE);
}


// ---------------------------------------------------------------- 弹层
static void ModalCard(Graphics& g, RectF rc, const std::wstring& title, const std::wstring& sub)
{
    FillRect(g, RectF(0, 0, gCacheW ? (float)gCacheW : 1, gCacheH ? (float)gCacheH : 1),
             Color(170, 4, 9, 15));   // 半透明压暗，别把底下的界面吞成全黑
    RoundRect(g, rc, 10, KCARD, true, KLINE2, 1.0f);
    Text(g, title, rc.X / S + 18, rc.Y / S + 16, rc.Width / S - 36, 24, 14, KTX, true);
    if (!sub.empty())
        Text(g, sub, rc.X / S + 18, rc.Y / S + 40, rc.Width / S - 36, 16, 10, KDIM2);
}
static void StepRow(Graphics& g, std::vector<Hit>& hits, float x, float y, float w,
                    const std::wstring& label, int state, const std::wstring& note)
{
    // state: 0 未做 1 完成 2 失败 3 跳过
    Color cc = KDIM2; std::wstring mark = L"\u25cb";
    if (state == 1) { cc = KCY; mark = L"\u2713"; }
    else if (state == 2) { cc = KBAD; mark = L"\u2717"; }
    else if (state == 3) { cc = KDIM2; mark = L"\u2014"; }
    Text(g, mark, x, y, 16, 16, 11, cc);
    Text(g, label, x + 20, y, 150, 16, 11, state == 0 ? KDIM : KTX);
    Text(g, note, x + 20 + 150, y, w - 20 - 150, 16, 10, cc);
    (void)hits;
}

// ---------------------------------------------------------------- 抓运行中的程序
static std::vector<RunApp> gRuns;

// 进程父子快照：「谁把谁拉起来的」。ScanRuns 顺手填，只读。
// 用途只有一个 —— 找本体时判断「所选启动器派生出来的那个 exe」，这是 OS 层面的因果证据。
struct PInfo { DWORD pid; DWORD ppid; std::wstring name; };
static std::vector<PInfo> gProcs;

// 「指定游戏」的候选：直接拿登记册里已经适配过的游戏，不再让人手动翻 exe
struct ArItem { std::wstring name, exe, path; };
static std::vector<ArItem> gArItems;
static unsigned FindPidByExe(const std::wstring& exe);   // 定义在后面（路线逻辑那块）

static std::wstring Low(std::wstring s)
{
    for (size_t i = 0; i < s.size(); i++) s[i] = (wchar_t)towlower(s[i]);
    return s;
}

static BOOL CALLBACK EnumWinCb(HWND h, LPARAM lp)
{
    if (!IsWindowVisible(h)) return TRUE;
    if (GetWindow(h, GW_OWNER) != NULL) return TRUE;
    // 窗口这一趟只负责回答“这个进程现在有没有一个像样的窗口”，
    // 可见性不放这里判 —— 挂到托盘的加速器窗口是隐藏的，但用户照样要能选到它。
    //   · 最小化的（有标题）：算
    //   · 有标题的普通窗口：算（只有极小的细条/托盘弹层才丢）
    //   · 没标题的（自绘标题栏的启动器/加速器）：够大才算
    RECT wrc;
    if (!GetWindowRect(h, &wrc)) return TRUE;
    int ww = wrc.right - wrc.left, hh = wrc.bottom - wrc.top;
    bool titled = GetWindowTextLengthW(h) > 0;
    if (IsIconic(h)) {
        if (!titled) return TRUE;
    } else if (titled) {
        if (ww < (int)(40 * S) || hh < (int)(20 * S)) return TRUE;
    } else {
        if (ww < (int)(240 * S) || hh < (int)(140 * S)) return TRUE;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (!pid) return TRUE;
    std::vector<DWORD>* v = (std::vector<DWORD>*)lp;
    if (std::find(v->begin(), v->end(), pid) == v->end()) v->push_back(pid);
    return TRUE;
}

static void ScanRuns()
{
    gRuns.clear();
    // ① 先把“现在有像样窗口”的进程挑出来
    std::vector<DWORD> wins;
    EnumWindows(EnumWinCb, (LPARAM)&wins);

    // ② 进程名兜底表：读不到路径（游戏有反作弊、权限比我们高）时至少还能显示名字
    //    顺手把父 pid 一起记下来，DetectBetter 的父子链判据要用
    gProcs.clear();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap, &pe)) {
            do {
                PInfo pi;
                pi.pid = (DWORD)pe.th32ProcessID;
                pi.ppid = (DWORD)pe.th32ParentProcessID;
                pi.name = pe.szExeFile;
                gProcs.push_back(pi);
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
    }

    // ③ 机器上跑着的每个进程都过一遍：有窗口的照单收；
    //    没窗口但装在系统盘以外的（加速器、启动器、覆盖层这类常驻托盘的）也收，
    //    只有 C:\Windows 里的系统进程才必须“有窗口”才列。
    DWORD me = GetCurrentProcessId();
    for (size_t i = 0; i < gProcs.size(); i++) {
        DWORD pid = gProcs[i].pid;
        if (pid == me || pid == 0 || pid == 4) continue;
        bool win = std::find(wins.begin(), wins.end(), pid) != wins.end();
        std::wstring path, exe;
        HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (hp) {
            wchar_t buf[MAX_PATH * 2];
            DWORD n = MAX_PATH * 2;
            if (QueryFullProcessImageNameW(hp, 0, buf, &n)) path = buf;
            CloseHandle(hp);
        }
        if (path.empty()) {
            if (!win) continue;            // 既没窗口、又摸不到路径：分不清是谁，跳过
            exe = gProcs[i].name;
        } else {
            std::wstring low = Low(path);
            // 系统目录里的进程：没有窗口就不列（svchost / RuntimeBroker 那一堆）
            if (low.rfind(L"c:\\windows\\", 0) == 0 && !win) continue;
            exe = NahiExeName(path);
        }
        if (_wcsicmp(exe.c_str(), L"explorer.exe") == 0) continue;
        if (_wcsicmp(exe.c_str(), L"NHMToolbox.exe") == 0) continue;
        bool dup = false;
        for (size_t k = 0; k < gRuns.size(); k++)
            if (_wcsicmp(gRuns[k].exe.c_str(), exe.c_str()) == 0) { dup = true; break; }
        if (dup) continue;
        RunApp a;
        a.exe = exe;
        a.path = path;
        a.win = win;
        if (!path.empty()) {
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad))
                a.size = ((unsigned long long)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
        }
        DatLine dl;
        a.inDat = DatHasExe(a.exe, &dl);
        gRuns.push_back(a);
    }
    // 开着窗口的排前面（大的靠前），托盘/后台的跟在后面（同样大的靠前）
    std::sort(gRuns.begin(), gRuns.end(), [](const RunApp& a, const RunApp& b) {
        if (a.win != b.win) return a.win;
        return a.size > b.size;
    });
    if (gRuns.size() > 60) gRuns.resize(60);
}

static unsigned long long FileSizeOf(const std::wstring& p)
{
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fa)) return 0;
    return ((unsigned long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
}

// 这目录「以前跑过什么 exe」——只从 Windows 自己的 MuiCache 里翻，只读，只用来在界面上提一句。
// 有些启动器不把本体放在自己目录，而是每次现场解到随机的 .tmpXXXX 子目录里、退出就顺手删掉
// （比如：<安装目录>\.tmpXXXXXX\<exe 名>），
// 所以那一刻静态扫盘永远扫不到本体 —— 唯一稳定的信息是它的文件名。
static std::wstring HistExeHint(const std::wstring& dir)
{
    if (dir.empty()) return std::wstring();
    std::wstring lowDir = Low(dir);
    if (!lowDir.empty() && lowDir[lowDir.size() - 1] != L'\\') lowDir += L'\\';
    HKEY k = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\Shell\\MuiCache",
                      0, KEY_READ, &k) != ERROR_SUCCESS) return std::wstring();
    std::wstring hit;
    const wchar_t* kSuf = L".FriendlyAppName";
    size_t sl = wcslen(kSuf);
    wchar_t nm[600], val[600];
    for (DWORD i = 0; i < 5000; i++) {
        DWORD nl = 600, vl = sizeof(val), ty = 0;
        LSTATUS st = RegEnumValueW(k, i, nm, &nl, NULL, &ty, (LPBYTE)val, &vl);
        if (st == ERROR_NO_MORE_ITEMS) break;
        if (st != ERROR_SUCCESS) continue;
        std::wstring s = nm;
        if (s.size() > sl && _wcsicmp(s.c_str() + s.size() - sl, kSuf) == 0) s.resize(s.size() - sl);
        if (s.size() < 5 || _wcsicmp(s.c_str() + s.size() - 4, L".exe") != 0) continue;
        std::wstring ls = Low(s);
        if (ls.rfind(lowDir, 0) != 0) continue;
        std::wstring rel = ls.substr(lowDir.size());
        if (rel.find(L".tmp") == std::wstring::npos && rel.find(L"temp") == std::wstring::npos) continue;
        hit = s.substr(s.find_last_of(L'\\') + 1);
        if (!hit.empty()) break;
    }
    RegCloseKey(k);
    return hit;
}

// ①' 父子链：所选启动器现在开着 → 顺着父 pid 把它的后代扒出来，最大的那个 exe 就是本体。
// 这是「谁 CreateProcess 的谁」这种 OS 级因果，比“同目录里有进程在跑”精确一个量级
// （同目录里跑着别的游戏、或几个游戏共用一个安装根，都不会串）。
static bool DetectByChild(const std::wstring& chosen, std::wstring* out, std::wstring* why)
{
    if (gProcs.empty()) return false;
    std::wstring base = chosen.substr(chosen.find_last_of(L'\\') + 1);

    // 所选 exe 在跑的几个实例
    std::vector<DWORD> down;
    for (size_t i = 0; i < gProcs.size(); i++)
        if (_wcsicmp(gProcs[i].name.c_str(), base.c_str()) == 0) down.push_back(gProcs[i].pid);
    if (down.empty()) return false;
    size_t rootN = down.size();

    // 往外扩三层就够（启动器 → 中间层 helper → 本体），扩不动就收
    for (int hop = 0; hop < 3; hop++) {
        size_t before = down.size();
        for (size_t i = 0; i < gProcs.size(); i++) {
            DWORD pp = gProcs[i].ppid;
            if (std::find(down.begin(), down.end(), gProcs[i].pid) != down.end()) continue;
            if (std::find(down.begin(), down.end(), pp) != down.end()) down.push_back(gProcs[i].pid);
        }
        if (down.size() == before) break;
    }
    if (down.size() <= rootN) return false;   // 没有后代：游戏没开着

    // 后代里挑体积最大的那个当本体；系统目录里的进程（cmd / conhost 之类）不算
    std::wstring best;
    unsigned long long bestSz = 0;
    for (size_t i = rootN; i < down.size(); i++) {
        HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, down[i]);
        if (!hp) continue;
        wchar_t buf[MAX_PATH * 2];
        DWORD n = MAX_PATH * 2;
        std::wstring p;
        if (QueryFullProcessImageNameW(hp, 0, buf, &n)) p = buf;
        CloseHandle(hp);
        if (p.empty() || _wcsicmp(p.c_str(), chosen.c_str()) == 0) continue;
        std::wstring low = Low(p);
        if (low.rfind(L"c:\\windows\\", 0) == 0) continue;
        unsigned long long sz = FileSizeOf(p);
        if (sz > bestSz) { bestSz = sz; best = p; }
    }
    if (!best.empty()) { *out = best; if (why) *why = L"它是你选的这个启动器拉起来的"; return true; }
    return false;
}

// ASCII 不区分大小写比较（PE 导入表里的 dll 名是 char）
static bool EqNoCaseA(const char* a, const char* b)
{
    for (; *a && *b; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y) return false;
    }
    return *a == 0 && *b == 0;
}

// ③④' 性质判据：读 exe 的导入表，看它有没有「只有游戏才带」的运行库。
// 为什么不看 d3d11/dxgi：Chromium 系的启动器（Qt WebEngine）自己也引这两样，会误判。
// 这里挑的是手柄 / Steam / 引擎运行库 / 音频中间件 —— 启动器一概没有。
// 只读文件头两页，不打开进程；读不到、结构不认识、加壳把导入表抹了 —— 一律当“不知道”，
// 返回 false，绝不推翻别的判据。
static bool ExeLooksLikeGame(const std::wstring& path)
{
    static const char* kSig[] = {
        "xinput1_3.dll", "xinput1_4.dll", "xinput9_1_0.dll",      // 手柄：游戏才有
        "steam_api64.dll", "steam_api.dll",                        // Steam 版
        "unityplayer.dll",                                         // Unity 本体
        "d3d12.dll",                                               // 原生 D3D12
        "physx3_x64.dll", "physxcooking64.dll",                    // PhysX
        "fmod64.dll", "fmod.dll", "fmodstudio64.dll",              // FMOD
        "aksoundengine64.dll"                                      // Wwise
    };
    // exe 自己的名字（去扩展名），用来判「导入的 dll 和它同名前缀」这种薄壳结构
    std::wstring base = path.substr(path.find_last_of(L'\\') + 1);
    size_t dotp = base.find_last_of(L'.');
    if (dotp != std::wstring::npos) base = base.substr(0, dotp);
    char stemA[5] = {0};
    bool stemOk = base.size() >= 5;
    for (size_t i = 0; stemOk && i < 5; i++) {
        char c = (char)base[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c < 32 || c > 126) { stemOk = false; break; }
        stemA[i] = c;
    }
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;

    static BYTE hdr[8192];
    static BYTE imp[4096];
    DWORD got = 0;
    bool hit = false;
    if (ReadFile(h, hdr, sizeof(hdr), &got, NULL) && got > 0x40 && hdr[0] == 'M' && hdr[1] == 'Z') {
        DWORD ntOff = *(DWORD*)(hdr + 0x3C);
        if (ntOff + 24 <= got && *(DWORD*)(hdr + ntOff) == 0x00004550) {
            WORD nSec = *(WORD*)(hdr + ntOff + 6);
            WORD optSz = *(WORD*)(hdr + ntOff + 20);
            size_t optEnd = (size_t)ntOff + 24 + optSz;
            BYTE* opt = hdr + ntOff + 24;
            if (optEnd + (size_t)nSec * 40 <= got && optSz >= 2) {
                WORD magic = *(WORD*)opt;
                size_t dirOff = (magic == 0x20B) ? 112 : (magic == 0x10B) ? 96 : 0;
                if (dirOff && optSz >= dirOff + 16) {
                    DWORD impRva = *(DWORD*)(opt + dirOff + 8);
                    BYTE* sec = hdr + optEnd;
                    DWORDLONG src = 0;
                    if (impRva) {
                        for (WORD s = 0; s < nSec && !src; s++) {
                            BYTE* sh = sec + (size_t)s * 40;
                            DWORD va = *(DWORD*)(sh + 12), vsz = *(DWORD*)(sh + 8);
                            DWORD cap = vsz ? vsz : *(DWORD*)(sh + 16);
                            if (impRva >= va && impRva < va + cap)
                                src = (DWORDLONG)(*(DWORD*)(sh + 20)) + (impRva - va);
                        }
                    }
                    if (src) {
                        LARGE_INTEGER li;
                        li.QuadPart = (LONGLONG)src;
                        DWORD g2 = 0;
                        if (SetFilePointerEx(h, li, NULL, FILE_BEGIN) &&
                            ReadFile(h, imp, sizeof(imp), &g2, NULL) && g2 >= 20) {
                            for (DWORD k = 0; k + 20 <= g2 && k < 20 * 120 && !hit; k += 20) {
                                if (*(DWORD*)(imp + k) == 0) break;          // 全零项＝结尾
                                DWORD nameRva = *(DWORD*)(imp + k + 12);
                                if (!nameRva) continue;
                                char nm[64] = {0};
                                bool have = false;
                                for (WORD s = 0; s < nSec && !have; s++) {
                                    BYTE* sh = sec + (size_t)s * 40;
                                    DWORD va = *(DWORD*)(sh + 12), vsz = *(DWORD*)(sh + 8);
                                    DWORD cap = vsz ? vsz : *(DWORD*)(sh + 16);
                                    if (nameRva < va || nameRva >= va + cap) continue;
                                    DWORDLONG fo = (DWORDLONG)(*(DWORD*)(sh + 20)) + (nameRva - va);
                                    if (fo >= src && fo + 32 <= src + g2) {
                                        const char* p = (const char*)imp + (DWORD)(fo - src);
                                        for (int c = 0; c < 63 && p[c]; c++) nm[c] = p[c];
                                        have = true;
                                    }
                                }
                                if (have) {
                                    for (size_t j = 0; j < sizeof(kSig) / sizeof(kSig[0]); j++)
                                        if (EqNoCaseA(nm, kSig[j])) { hit = true; break; }
                                    // UE 打包的玩法 dll 一律叫「<exe 名>Base.dll」。启动器不会带这种名字。
                                    // UE 本体的导入表往往只有这一个自家 dll，
                                    // 什么 d3d11/steam_api 都在 Base.dll 里，光看系统库根本认不出来。
                                    if (!hit) {
                                        size_t L = 0;
                                        while (nm[L]) L++;
                                        if (L > 8 && EqNoCaseA(nm + L - 8, "base.dll")) hit = true;
                                    }
                                    // 再兜一层「薄壳 + 逻辑 dll」：导入的 dll 与 exe 同名前 5 字符且不更短
                                    if (!hit && stemOk) {
                                        size_t L = 0;
                                        while (nm[L]) L++;
                                        if (L >= 5) {
                                            bool same = true;
                                            for (size_t c = 0; c < 5; c++) {
                                                char x = nm[c];
                                                if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
                                                if (x != stemA[c]) { same = false; break; }
                                            }
                                            if (same) hit = true;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    CloseHandle(h);
    return hit;
}

// 在你选的目录里找“真正在跑 / 真正的本体”
// 判据从硬到软（证据强度排序，不是代价排序）：
//   ①' 是所选启动器拉起来的那个进程（OS 级因果，最硬）
//   ①  同目录树里有进程正在跑
//   ②  同名前缀 + *-Win64-Shipping.exe（UE 的常规命名）
//   ③' 同级有「<名字>_Data」目录或 UnityPlayer.dll（Unity 本体，启动器绝不带）
//   ③  …\Binaries\Win64 下最大的 exe
//   ④  导入表里有手柄/Steam/引擎运行库（只有前几条全空时才探，见 ExeLooksLikeGame）
//   ⑤  全树最大的 exe（要长得像游戏根 + 过体积门槛的兜底）
// ③⑤ 的体积门槛 = max(所选 ×2, 30MB)：启动器从 0.5MB 到几十 MB 都有，倍数大了反而把本体挡掉。
// 只扫一遍目录树；条目/目录/深度/耗时任意一项到线就整体停。
static bool DetectBetter(const std::wstring& chosen, std::wstring* out, std::wstring* why)
{
    ScanRuns();
    std::wstring dir = chosen.substr(0, chosen.find_last_of(L'\\'));
    std::wstring lowDir = Low(dir) + L"\\";

    // ①' 最硬：谁拉的谁。启动器点“开始游戏”后，本体就是它的子进程
    if (DetectByChild(chosen, out, why)) return true;

    // ① 这个目录（含子目录）里现在就有一个进程在跑 —— 最硬的证据
    const RunApp* best = NULL;
    for (size_t i = 0; i < gRuns.size(); i++) {
        std::wstring p = Low(gRuns[i].path);
        if (p.rfind(lowDir, 0) != 0) continue;
        if (_wcsicmp(gRuns[i].path.c_str(), chosen.c_str()) == 0) continue;
        if (!best || gRuns[i].size > best->size) best = &gRuns[i];
    }
    if (best) { *out = best->path; if (why) *why = L"它现在正跑着"; return true; }

    std::wstring stem = chosen.substr(chosen.find_last_of(L'\\') + 1);
    size_t dot = stem.find_last_of(L'.');
    if (dot != std::wstring::npos) stem = stem.substr(0, dot);
    std::wstring stemLow = Low(stem);
    unsigned long long chosenSz = FileSizeOf(chosen);

    // ②③③'⑤ 一遍扫完，几个候选各自只留最大的那个
    // 门槛取 ×2：启动器通常比本体小一个量级，倍数放到 ×10 反而会把本体挡掉；
    // 防误判不靠倍数，靠「Binaries\Win64」和「长得像游戏根」这两个结构判据。
    unsigned long long need = chosenSz * 2;
    if (need < (30ull << 20)) need = 30ull << 20;
    std::vector<std::pair<std::wstring, int> > dirs;
    dirs.push_back(std::make_pair(dir, 0));
    std::wstring byStem, byEngine, byWin64, byAny;
    unsigned long long byStemSz = 0, byEngineSz = 0, byWin64Sz = 0, byAnySz = 0;
    // ④ 导入表判据的备料：体积最大的 5 个 exe。不对全树每个 exe 读盘，只在需要时探这几个
    std::vector<std::pair<unsigned long long, std::wstring> > big;
    int scanned = 0;
    bool stop = false, looksGame = false;   // 见到 Binaries / Engine 才算「像游戏安装根」，否则不许用 ⑤ 兜底
    ULONGLONG t0 = GetTickCount64(), hitMs = 0;   // hitMs：③ 第一次命中的时刻（命中就快收，别把 0.4 秒配额耗光）
    for (size_t i = 0; i < dirs.size() && i < 600 && !stop; i++) {
        std::wstring cur = dirs[i].first;
        int depth = dirs[i].second;
        std::wstring curLow = Low(cur);
        bool inWin64 = curLow.size() > 15 && curLow.rfind(L"\\binaries\\win64") == curLow.size() - 15;
        WIN32_FIND_DATAW fd{};
        HANDLE hf = FindFirstFileW((cur + L"\\*").c_str(), &fd);
        if (hf == INVALID_HANDLE_VALUE) continue;
        do {
            if (++scanned > 20000) { stop = true; break; }
            if ((scanned & 0x3F) == 0) {
                ULONGLONG el = GetTickCount64() - t0;
                if (el > 400) { stop = true; break; }                        // 硬上限：点一次最多卡 0.4 秒
                if (hitMs && el - hitMs > 100) { stop = true; break; }        // 已有合格答案，再给 100ms 找更优的
            }
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
                {
                    std::wstring dnl = Low(fd.cFileName);
                    if (dnl == L"binaries" || dnl == L"engine") looksGame = true;
                }
                if (depth < 7) dirs.push_back(std::make_pair(cur + L"\\" + fd.cFileName, depth + 1));
                continue;
            }
            std::wstring nm = fd.cFileName;
            if (nm.size() < 4 || _wcsicmp(nm.c_str() + nm.size() - 4, L".exe") != 0) continue;
            std::wstring nml = Low(nm);
            bool shipping = nml.size() > 19 && nml.rfind(L"-win64-shipping.exe") == nml.size() - 19;
            bool sameStem = nml.rfind(stemLow, 0) == 0;
            unsigned long long sz = ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            if (shipping && sameStem && sz > byStemSz) {
                byStemSz = sz; byStem = cur + L"\\" + nm;
                stop = true; break;                                          // 最硬的判据已命中，不用再扫
            }
            if (inWin64 && sz >= need && sz > byWin64Sz) {
                byWin64Sz = sz; byWin64 = cur + L"\\" + nm;
                if (!hitMs) hitMs = GetTickCount64() - t0;
            }
            if (sz > byAnySz) { byAnySz = sz; byAny = cur + L"\\" + nm; }
            // ③' 引擎特征（三种，任中一条即为本体；启动器一种都不带）：
            //     Unity  → 同级有「<exe 名>_Data」目录或 UnityPlayer.dll
            //     UE 打包 → 同级有「<exe 名>Base.dll」（体积远大于 exe，exe 只是个薄壳）
            //     只在 2MB 以上的 exe 上查，省掉一堆小工具的无谓 stat
            if (sz > (2ull << 20) && sz > byEngineSz) {
                std::wstring base = nm.substr(0, nm.size() - 4);
                std::wstring d1 = cur + L"\\" + base + L"_Data";
                std::wstring d2 = cur + L"\\UnityPlayer.dll";
                std::wstring d3 = cur + L"\\" + base + L"Base.dll";
                if (GetFileAttributesW(d1.c_str()) != INVALID_FILE_ATTRIBUTES ||
                    GetFileAttributesW(d2.c_str()) != INVALID_FILE_ATTRIBUTES ||
                    GetFileAttributesW(d3.c_str()) != INVALID_FILE_ATTRIBUTES) {
                    byEngineSz = sz; byEngine = cur + L"\\" + nm;
                }
            }
            // ④ 的备料：体积前 5（插入排序，最多 5 个元素，热循环里也就几十次）
            {
                size_t at = 0;
                while (at < big.size() && big[at].first >= sz) at++;
                if (at < 5) {
                    big.insert(big.begin() + at, std::make_pair(sz, cur + L"\\" + nm));
                    if (big.size() > 5) big.pop_back();
                }
            }
        } while (FindNextFileW(hf, &fd));
        FindClose(hf);
    }
    if (!byStem.empty()) { *out = byStem; if (why) *why = L"它是同名的 UE 本体"; return true; }
    if (!byEngine.empty()) { *out = byEngine; if (why) *why = L"它旁边带着引擎的数据/逻辑文件"; return true; }
    if (!byWin64.empty()) { *out = byWin64; if (why) *why = L"它是 Binaries\\Win64 里最大的那个"; return true; }
    // ④ 性质判据：只有前几条全空时才走。只探体积前 5 的 exe，整段给 400ms。
    //    单个大 exe 首次打开会被系统或杀软扫一遍（数百 MB 的 exe 可达上百毫秒），预算不能再抠小
    {
        ULONGLONG tc = GetTickCount64();
        for (size_t i = 0; i < big.size(); i++) {
            if (big[i].first < (8ull << 20)) break;                  // 8MB 以下不值得读盘
            if (GetTickCount64() - tc > 400) break;
            if (ExeLooksLikeGame(big[i].second)) {
                *out = big[i].second;
                if (why) *why = L"它带着游戏运行库（手柄/Steam/引擎）";
                return true;
            }
        }
    }
    if (looksGame && !byAny.empty() && byAnySz >= need) { *out = byAny; if (why) *why = L"它是这个目录里最大的那个 exe"; return true; }
    // 自证：上面六条全不适用时，如果「所选本身」已经是这棵树里最大的 exe，就没有更好的可换。
    // 单 exe 打包的老式自研引擎游戏（一个几百 MB 的 exe + 数据包，没有引擎子目录、不是 Unity/UE）
    // 就是这种：六条一条都不沾，原来会误报“没自动找到本体”。宁可不动，也不能把人选对的东西换掉。
    if (byAnySz && chosenSz * 10 >= byAnySz * 8 && chosenSz >= (30ull << 20)) {
        *out = chosen;
        if (why) *why = L"它就是这棵树里最大的那个";
        return true;
    }
    return false;
}

static void UsePath(const std::wstring& path)
{
    ui.addPath = path;
    std::wstring f = NahiExeName(path);
    // 名字别再拿 exe 全名顶上去：许可证里已有这行就用厂商写的官方名，否则用美化名
    DatLine dl;
    if (DatHasExe(f, &dl) && !dl.name.empty()) {
        ui.addName = dl.name;
    } else {
        size_t dot = f.find_last_of(L'.');
        ui.addName = NiceName((dot == std::wstring::npos) ? f : f.substr(0, dot));
    }
    ui.addStep = 0;
    ui.addDone = false;
    ui.addOk = false;
    ui.addMsg.clear();
    // 换了目标就把用户手写的名字清掉，先回到自动推断名
    ui.addShow.clear();
}


// ---- 登记弹窗里的「显示名」：另开一张小卡收名字
//      主窗口是自绘缓存 BitBlt 上屏的，塞进去的原生子输入框会被每一帧刷掉，
//      所以改成弹一个独立小窗，里面放系统原生 EDIT —— 中文输入法在原生 EDIT 里才正常
static HWND gNameDlg = NULL, gNameEd = NULL;
static std::wstring* gNameOut = NULL;
static bool gNameOk = false;
static WNDPROC gNameEdOld = NULL;

static HFONT NameDlgFont()
{
    static HFONT f = NULL;
    if (!f)
        f = CreateFontW(-(int)(13 * S), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                        DEFAULT_PITCH, L"Microsoft YaHei UI");
    return f;
}
static void NameDlgBtns(HWND h, RECT* ok, RECT* cancel)
{
    RECT rc; GetClientRect(h, &rc);
    int bw = (int)(86 * S), bh = (int)(30 * S), gap = (int)(10 * S);
    ok->right = rc.right - (int)(16 * S);
    ok->left = ok->right - bw;
    ok->top = rc.bottom - (int)(14 * S) - bh;
    ok->bottom = ok->top + bh;
    cancel->right = ok->left - gap;
    cancel->left = cancel->right - bw;
    cancel->top = ok->top;
    cancel->bottom = ok->bottom;
}
static void NameDlgDone(bool ok)
{
    if (gNameEd) {
        int n = GetWindowTextLengthW(gNameEd);
        std::wstring v((size_t)n + 1, L'\0');
        GetWindowTextW(gNameEd, &v[0], n + 1);
        v.resize((size_t)n);
        NsTrim(&v);
        if (ok && !v.empty() && gNameOut) *gNameOut = v;
        gNameOk = ok && !v.empty();
    } else {
        gNameOk = false;
    }
    if (gNameDlg) DestroyWindow(gNameDlg);
}
static LRESULT CALLBACK NameEdProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_KEYDOWN) {
        if (wp == VK_RETURN) { NameDlgDone(true); return 0; }
        if (wp == VK_ESCAPE) { NameDlgDone(false); return 0; }
    }
    if (m == WM_CHAR && (wp == VK_RETURN || wp == VK_ESCAPE)) return 0;
    return CallWindowProcW(gNameEdOld, h, m, wp, lp);
}
static LRESULT CALLBACK NameDlgProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)wp;
        SetTextColor(dc, RGB(226, 236, 246));
        SetBkColor(dc, RGB(14, 24, 38));
        static HBRUSH nb = CreateSolidBrush(RGB(14, 24, 38));
        return (LRESULT)nb;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc; GetClientRect(h, &rc);
        HBRUSH bg = CreateSolidBrush(RGB(16, 26, 42));
        FillRect(dc, &rc, bg);
        DeleteObject(bg);
        HPEN pn = CreatePen(PS_SOLID, 1, RGB(44, 66, 92));
        HGDIOBJ oldP = SelectObject(dc, pn);
        HGDIOBJ oldB = SelectObject(dc, GetStockObject(NULL_BRUSH));
        Rectangle(dc, 0, 0, rc.right, rc.bottom);
        SelectObject(dc, oldP);
        SelectObject(dc, oldB);
        DeleteObject(pn);

        SetBkMode(dc, TRANSPARENT);
        HFONT f = NameDlgFont();
        HGDIOBJ oldF = SelectObject(dc, f);
        SetTextColor(dc, RGB(226, 236, 246));
        RECT tr = { (int)(18 * S), (int)(14 * S), rc.right, (int)(40 * S) };
        std::wstring tName = Tr(L"给这个游戏起个名字");
        DrawTextW(dc, tName.c_str(), -1, &tr, DT_LEFT | DT_SINGLELINE);
        SetTextColor(dc, RGB(132, 154, 178));
        RECT hr = { (int)(18 * S), (int)(40 * S), rc.right - (int)(18 * S), (int)(60 * S) };
        std::wstring tHint = Tr(L"只影响这里显示的名字；许可证和登记照旧写英文名。留空＝用自动名。");
        DrawTextW(dc, tHint.c_str(), -1, &hr, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);

        RECT ok, cc;
        NameDlgBtns(h, &ok, &cc);
        HBRUSH bok = CreateSolidBrush(RGB(64, 232, 214));
        FillRect(dc, &ok, bok);
        DeleteObject(bok);
        HBRUSH bcc = CreateSolidBrush(RGB(24, 38, 56));
        FillRect(dc, &cc, bcc);
        DeleteObject(bcc);
        SetTextColor(dc, RGB(6, 24, 32));
        std::wstring tOk = Tr(L"确定");
        DrawTextW(dc, tOk.c_str(), -1, &ok, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SetTextColor(dc, RGB(210, 226, 246));
        std::wstring tCc = Tr(L"取消");
        DrawTextW(dc, tCc.c_str(), -1, &cc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, oldF);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONUP: {
        RECT ok, cc;
        NameDlgBtns(h, &ok, &cc);
        POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
        if (PtInRect(&ok, pt)) { NameDlgDone(true); return 0; }
        if (PtInRect(&cc, pt)) { NameDlgDone(false); return 0; }
        return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == 1) { NameDlgDone(true); return 0; }
        if (id == 2) { NameDlgDone(false); return 0; }
        return 0;
    }
    case WM_CLOSE:
        NameDlgDone(false);
        return 0;
    case WM_DESTROY:
        EnableWindow(GetWindow(h, GW_OWNER), TRUE);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
// 小窗关掉之后把主窗抢回前台。
// 不改这个的话：背后开着全屏游戏时，小窗一关，焦点被游戏抢走、游戏重新进独占全屏，
// Windows 会把我们这些窗口按最小化处理 —— 用户看到的就是「点了确定/取消，软件缩下去了」。
static void BringMainBack()
{
    if (!gHwnd) return;
    if (IsIconic(gHwnd)) ShowWindow(gHwnd, SW_RESTORE);
    SetWindowPos(gHwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetWindowPos(gHwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    HWND fg = GetForegroundWindow();
    DWORD fgT = fg ? GetWindowThreadProcessId(fg, NULL) : 0;
    DWORD myT = GetCurrentThreadId();
    bool att = false;
    if (fgT && fgT != myT) att = AttachThreadInput(fgT, myT, TRUE) != 0;
    SetForegroundWindow(gHwnd);
    SetActiveWindow(gHwnd);
    if (att) AttachThreadInput(fgT, myT, FALSE);
}

// ---------------------------------------------------------------- 托盘图标
// 桥接在跑的时候，窗口不能真关（一关就把桥接也停了），所以「×」＝收进托盘继续跑。
// 托盘图标：左键点回来，右键出菜单（打开 / 退出）。
#define WM_TRAYICON (WM_APP + 101)
static NOTIFYICONDATAW gNid{};
static bool gTrayOn = false;
static HICON gTrayIcon = NULL;

static HICON TrayIconGet()
{
    if (gTrayIcon) return gTrayIcon;
    gTrayIcon = (HICON)LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(1), IMAGE_ICON,
                                  0, 0, LR_DEFAULTSIZE | LR_SHARED);
    if (!gTrayIcon) gTrayIcon = LoadIconW(NULL, IDI_APPLICATION);
    return gTrayIcon;
}
static void TrayAdd(const std::wstring& tip)
{
    gTrayTipSrc = tip;            // 记原文：切语言时按它重写，不用把译文再翻一遍
    memset(&gNid, 0, sizeof(gNid));
    gNid.cbSize = sizeof(gNid);
    gNid.hWnd = gHwnd;
    gNid.uID = 1;
    gNid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    gNid.uCallbackMessage = WM_TRAYICON;
    gNid.hIcon = TrayIconGet();
    // 提示文字也要走查表：这里直画 GDI，不经过 Text/TextW 那两个出口
    std::wstring tip2 = Tr(tip);
    wcsncpy_s(gNid.szTip, tip2.c_str(), _TRUNCATE);
    DbgLog(L"tray tip=" + tip2);   // 把最终写进去的那串记下来，方便核对译文
    // 不弹气泡/系统通知：收进托盘是静默动作，只在悬停提示里说明状态就够了
    if (gTrayOn) Shell_NotifyIconW(NIM_MODIFY, &gNid);
    else {
        BOOL ok = Shell_NotifyIconW(NIM_ADD, &gNid);
        gTrayOn = (ok != FALSE);
        DbgLog(Fmt(L"tray add=%d", (int)ok));
    }
}
static void TrayRemove()
{
    if (!gTrayOn) return;
    Shell_NotifyIconW(NIM_DELETE, &gNid);
    gTrayOn = false;
}
static void HideToTray()
{
    if (!gHwnd) return;
    TrayAdd(L"（OvO）NHM 工具箱 · 桥接还在跑，点这里回来");
    ShowWindow(gHwnd, SW_HIDE);
    // 收进托盘＝彻底看不见了，别把整窗离屏缓存（整窗像素数 × 3 字节）和行位图挂在那儿。
    // 最小化之所以只要 3~4MB 就是因为 WM_SIZE 里 FreeCache()；SW_HIDE 不改窗口尺寸，不会走那条，
    // 所以这里得自己放。回来时 ShowFromTray()→Redraw() 会按需重建。
    FreeCache();
    FreeRowBmps();
}
static void ShowFromTray()
{
    if (!gHwnd) return;
    ShowWindow(gHwnd, SW_SHOW);
    if (IsIconic(gHwnd)) ShowWindow(gHwnd, SW_RESTORE);
    BringMainBack();
    Redraw();
}

// ---------------------------------------------------------------- 延迟：数字 + 屏幕浮窗
// 只报桥接链路自己量得到的那一个数：采集缓冲 + 中转水位 + 播放缓冲（WASAPI 帧数换算成毫秒，实时读）。
// 曾经还量过一个「雷达延迟」（有声帧交出去 → Nahimic 的浮层出现），它和桥接延迟基本同时发生、
// 中转这边几乎没有额外延迟，界面上从来没显示过这个数，后来整条删掉。
static bool gOsdDragging = false;   // 用户正拖着浮窗：这期间别去挪它、也别重画

static void LatOsdPaint()
{
    if (!gOsdWnd) return;
    if (gOsdDragging) return;       // 正在拖：让它安静跟着鼠标走，别抢位置
    bool on = ui.bs.running != 0;
    bool mok = on && ui.bs.measOk && ui.bs.latMeasMs > 0;

    // 一行字，背景全透明。宽度按“最宽的数字”定死，数字变化时不抖
    float fs = 13.5f * gOsdScale;
    FontFamily ff(FONT);
    Font font(&ff, fs * S, FontStyleBold, UnitPixel);
    StringFormat sf((INT)StringFormatFlagsNoWrap);
    float wL = 0, wV = 0, lh = 0;
    std::wstring lbl = Tr(L"桥接延迟");   // 浮窗是另一条绘制路径（直画 DrawString），得自己查一次表
    {
        Bitmap probe(8, 8, PixelFormat32bppPARGB);
        Graphics gp(&probe);
        gp.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        lh = font.GetHeight(&gp);
        wL = MeasureText(gp, lbl, fs, true) * S;
        wV = MeasureText(gp, L"0000 ms", fs, true) * S;
    }
    const float padX = 8 * S, padY = 3 * S, gap = 12 * S;
    int pw = (int)(padX * 2 + wL + gap + wV + 2);
    int ph = (int)(lh + padY * 2);
    if (pw <= 0 || ph <= 0) return;

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = pw;
    bi.bmiHeader.biHeight = -ph;
    bi.bmiHeader.biPlanes = 1;
    // 必须 32 位：下面那张 Bitmap 是 32bppPARGB、每像素 4 字节，位图本身也得按 4 字节/像素开内存。
    // 这里曾经写成 24，缓冲只有 3 字节/像素，GDI+ 一 Clear 就整片写穿 → 点「屏幕显示」直接闪退（msvcrt 崩）
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC hdc = GetDC(NULL);
    HBITMAP hbm = CreateDIBSection(hdc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!hbm) { ReleaseDC(NULL, hdc); return; }
    HDC mdc = CreateCompatibleDC(hdc);
    HGDIOBJ old = SelectObject(mdc, hbm);
    {
        Bitmap bmp(pw, ph, pw * 4, PixelFormat32bppPARGB, (BYTE*)bits);
        Graphics g(&bmp);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        g.Clear(Color(0, 0, 0, 0));                    // 背景一个像素都不画

        // 文字带一点深色描影，压在任何画面上都看得清
        auto put = [&](const std::wstring& s, float x, Color c) {
            SolidBrush sh(Color(210, 0, 0, 0));
            SolidBrush br(c);
            RectF r1(x + 1.2f * S, padY + 1.2f * S, wL + wV + 40 * S, lh);
            RectF r2(x, padY, wL + wV + 40 * S, lh);
            g.DrawString(s.c_str(), -1, &font, r1, &sf, &sh);
            g.DrawString(s.c_str(), -1, &font, r2, &sf, &br);
        };
        float x = padX;
        put(lbl, x, Color(240, 244, 250)); x += wL + gap;
        put(mok ? Fmt(L"%4.0f ms", ui.bs.latMeasMs) : L"—", x,
            mok ? Color(120, 232, 246) : Color(160, 168, 178));
    }
    POINT src{ 0, 0 };
    SIZE sz{ pw, ph };
    BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    // dst 传 NULL：位置交给 SetWindowPos，别让每次刷新把用户拖到的位置拽回去
    UpdateLayeredWindow(gOsdWnd, hdc, NULL, &sz, mdc, &src, 0, &bf, ULW_ALPHA);
    SelectObject(mdc, old);
    DeleteObject(hbm);
    DeleteDC(mdc);
    ReleaseDC(NULL, hdc);

    bool sizeCh = (pw != gOsdWpx || ph != gOsdHpx);
    gOsdWpx = pw; gOsdHpx = ph;
    if (!sizeCh) return;            // 尺寸没变就别再 SetWindowPos：否则一边拖一边被拽回去，会闪
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    if (gOsdX != -99999) {
        int ox = gOsdX, oy = gOsdY;              // 放大后别让字跑出屏幕外
        if (ox + pw > sw) ox = sw - pw;
        if (ox < 0) ox = 0;
        if (oy + ph > sh) oy = sh - ph;
        if (oy < 0) oy = 0;
        gOsdX = ox; gOsdY = oy;
        SetWindowPos(gOsdWnd, HWND_TOPMOST, ox, oy, pw, ph, SWP_NOACTIVATE);
    } else {                                    // 没拖过：贴着屏幕右上角、右边缘不动
        int oy = (gOsdY == -99999 ? (int)(18 * S) : gOsdY);
        if (oy + ph > sh) oy = sh - ph;
        gOsdY = oy;
        SetWindowPos(gOsdWnd, HWND_TOPMOST, sw - pw - (int)(18 * S), oy, pw, ph, SWP_NOACTIVATE);
    }
}

// 浮窗字号与位置都记在同一个 NHMToolbox.ini 的 [osd] 段（scale / x / y）
static void OsdScaleLoad()
{
    std::wstring b = CfgGet(L"osd", L"scale", L"1.00");
    float v = (float)_wtof(b.c_str());
    if (v < OSD_SMIN || v > OSD_SMAX) v = 1.0f;
    gOsdScale = v;
}
static void OsdScaleSave()
{
    CfgSet(L"osd", L"scale", Fmt(L"%.2f", gOsdScale));
}
static void OsdPosSave()
{
    if (gOsdX == -99999) return;
    CfgSet(L"osd", L"x", Fmt(L"%d", gOsdX));
    CfgSet(L"osd", L"y", Fmt(L"%d", gOsdY));
}
// 上次拖到哪儿就放回哪儿；读不到（或落在屏幕外）才用右上角默认位
static void OsdPosLoad()
{
    std::wstring sx = CfgGet(L"osd", L"x", L""), sy = CfgGet(L"osd", L"y", L"");
    if (sx.empty() || sy.empty()) return;
    int x = _wtoi(sx.c_str()), y = _wtoi(sy.c_str());
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    if (x < 0 || y < 0 || x >= sw - 40 || y >= sh - 20) return;   // 换分辨率/拔显示器后别丢到屏幕外
    gOsdX = x;
    gOsdY = y;
}
// 按鼠标横坐标把滑条摆到对应大小（物理像素）。拖动中浮窗刷新限到 ~22Hz，手才不觉得卡
static ULONGLONG gLastOsdPaint = 0;
static void OsdScaleAt(float pxX, bool force = false)
{
    if (gRectOsdTrack.Width <= 0) return;
    float t = (pxX - gRectOsdTrack.X) / gRectOsdTrack.Width;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    float ns = OSD_SMIN + t * (OSD_SMAX - OSD_SMIN);
    float d = ns - gOsdScale;
    if (d < 0) d = -d;
    if (d < 0.002f) return;
    gOsdScale = ns;
    ULONGLONG now = GetTickCount64();
    if (ui.latOsd && (force || now - gLastOsdPaint >= 45)) {
        gLastOsdPaint = now;
        LatOsdPaint();
    }
    RepaintSliderRow();
}

static LRESULT CALLBACK LatOsdProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_LBUTTONDOWN:
        gOsdDragging = true;
        ReleaseCapture();
        SendMessageW(h, WM_NCLBUTTONDOWN, HTCAPTION, 0);   // 拖着挪位置
        return 0;
    case WM_EXITSIZEMOVE: {                  // 拖完了：记住新位置
        gOsdDragging = false;
        RECT rc{};
        GetWindowRect(h, &rc);
        gOsdX = rc.left;
        gOsdY = rc.top;
        OsdPosSave();
        return 0;
    }
    case WM_LBUTTONUP:
    case WM_CAPTURECHANGED:                  // 万一没走到 EXITSIZEMOVE，也别让“拖动中”卡住
        gOsdDragging = false;
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static void LatOsdShow(bool on)
{
    if (on) {
        if (!gOsdWnd) {
            static bool reg = false;
            if (!reg) {
                WNDCLASSEXW wc;
                memset(&wc, 0, sizeof(wc));
                wc.cbSize = sizeof(wc);
                wc.lpfnWndProc = LatOsdProc;
                wc.hInstance = GetModuleHandleW(NULL);
                wc.lpszClassName = L"KokonaLatOsd";
                reg = RegisterClassExW(&wc) != 0;
            }
            if (!reg) return;
            gOsdWnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                      L"KokonaLatOsd", L"", WS_POPUP,
                                      (int)(70 * S), (int)(110 * S),
                                      (int)(260 * S), (int)(24 * S),
                                      NULL, NULL, GetModuleHandleW(NULL), NULL);
        }
        if (gOsdWnd) {
            LatOsdPaint();                               // 先量字，拿到真实宽高
            if (gOsdX == -99999) OsdPosLoad();           // 上次拖到哪儿就摆回哪儿
            if (gOsdX == -99999) {                       // 头一次：贴屏幕右上角，别挡准星
                gOsdX = GetSystemMetrics(SM_CXSCREEN) - gOsdWpx - (int)(18 * S);
                gOsdY = (int)(18 * S);
            }
            if (gOsdX + gOsdWpx > GetSystemMetrics(SM_CXSCREEN))
                gOsdX = GetSystemMetrics(SM_CXSCREEN) - gOsdWpx;
            if (gOsdY + gOsdHpx > GetSystemMetrics(SM_CYSCREEN))
                gOsdY = GetSystemMetrics(SM_CYSCREEN) - gOsdHpx;
            ShowWindow(gOsdWnd, SW_SHOWNOACTIVATE);
            SetWindowPos(gOsdWnd, HWND_TOPMOST, gOsdX, gOsdY,
                         gOsdWpx, gOsdHpx, SWP_NOACTIVATE);
        }
    } else if (gOsdWnd) {
        ShowWindow(gOsdWnd, SW_HIDE);
    }
}
// 返回 true 表示用户真的改了名（值已写回 val）；取消/留空返回 false
static bool AskDisplayName(std::wstring& val)
{
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = NameDlgProc;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
        wc.lpszClassName = L"NahiNameDlg";
        reg = RegisterClassExW(&wc) != 0;
    }
    if (!reg || !gHwnd) return false;
    int w = (int)(470 * S), hgt = (int)(176 * S);
    RECT orc; GetWindowRect(gHwnd, &orc);
    int x = orc.left + ((orc.right - orc.left) - w) / 2;
    int y = orc.top + ((orc.bottom - orc.top) - hgt) / 2;
    gNameOut = &val;
    gNameOk = false;
    std::wstring nameTtl = Tr(L"起个名字");
    gNameDlg = CreateWindowExW(WS_EX_TOOLWINDOW, L"NahiNameDlg", nameTtl.c_str(),
                               WS_POPUP | WS_CLIPCHILDREN, x, y, w, hgt, gHwnd, NULL, GetModuleHandleW(NULL), NULL);
    if (!gNameDlg) { gNameOut = NULL; return false; }
    RECT rc; GetClientRect(gNameDlg, &rc);
    gNameEd = CreateWindowExW(0, L"EDIT", val.c_str(),
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                              (int)(18 * S), (int)(64 * S), rc.right - (int)(36 * S), (int)(28 * S),
                              gNameDlg, (HMENU)101, GetModuleHandleW(NULL), NULL);
    if (gNameEd) {
        SendMessageW(gNameEd, WM_SETFONT, (WPARAM)NameDlgFont(), TRUE);
        SendMessageW(gNameEd, EM_SETLIMITTEXT, 60, 0);
        gNameEdOld = (WNDPROC)SetWindowLongPtrW(gNameEd, GWLP_WNDPROC, (LONG_PTR)NameEdProc);
        SendMessageW(gNameEd, EM_SETSEL, 0, -1);
    }
    EnableWindow(gHwnd, FALSE);
    ShowWindow(gNameDlg, SW_SHOW);
    SetForegroundWindow(gNameDlg);
    if (gNameEd) SetFocus(gNameEd);
    MSG msg;
    while (IsWindow(gNameDlg) && GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    gNameEd = NULL;
    gNameDlg = NULL;
    gNameOut = NULL;
    BringMainBack();
    return gNameOk;
}

// ---------------------------------------------------------------- 长文阅读器（? → 手写版 / AI 版 / 免责声明全文）
// 三份文档全部内建在 exe 里，发布仍然只有一个文件。
// 渲染用「平移 + 裁剪」：折行交给 GDI+ 自己做，滚动只改偏移量，正文再长也没有预切行的开销。
static const wchar_t* kDocHand =
L"\n"
L"\n"
L"【作者的话】\n"
L"\n"
L"（Ovo）作者在发现这个 Nahimic 的声音追踪技术之后，就去搜了一下，发现大部分人的游戏笔记本基本都带有这个软件和这个功能。同时又了解到，类似的工具在网上要来回折腾、下各种东西，比如虚拟声卡，甚至可能是收费的。于是作者就做了这个软件。\n"
L"\n"
L"其中虚拟声卡那部分可以不用下载。一般来说游戏笔记本都会装 Steam，只要装了 Steam 就会注册两张声卡，用那两张就可以。也就是说，这个工具基本上随下随用。\n"
L"\n"
L"作者也尽力优化了体积和占用：软件体积不大，内存占用不高，CPU 占用也不高。开启桥接模式后，后台内存基本不超过 10 MB，大致在 4～10 MB 之间波动。\n"
L"\n"
L"作者希望这个软件能帮到那些有听力障碍的人：让他们玩某些游戏时，不会卡在需要听声辨位的地方，不用去开修改器、跳关，可以正常地沉浸着玩。虽然这种情况到底有没有，作者也不知道。\n"
L"\n"
L"【前提条件】\n"
L"\n"
L"先去 Windows 设置里找到「声音」，点进去，点默认扬声器，看看这两项：\n"
L"\n"
L"· 音频增强是不是「设备默认效果」\n"
L"· 空间音效是不是「关闭」\n"
L"\n"
L"不是这两项，就改成这两项。\n"
L"\n"
L"然后是游戏设置：在游戏里把多声道打开，选 7.1、5.1 或者 4 声道，让游戏本身能输出多声道数据，也就是 8ch 流。\n"
L"\n"
L"【基础用法（给 Nahimic 声音追踪器做适配）】\n"
L"\n"
L"· 先开着游戏。\n"
L"· 点左下角「登记适配新游戏」。\n"
L"· 点「抓运行中的…」，在里面找到正在运行的游戏本体。\n"
L"· 点「开始登记」，弹出「登记完成」，到这儿就结束了。\n"
L"· 之后可以关掉软件。\n"
L"\n"
L"【高级用法 · 桥接（游戏出了圆盘，但不追踪声音）】\n"
L"\n"
L"对物理双声道声卡来说，很多游戏支持 8ch 流但不给输出，这时候才需要开桥接。桥接需要一张虚拟声卡，或者一张支持 7.1 的物理声卡。\n"
L"\n"
L"· 点那颗声卡，它会自动扫一遍电脑上有的声卡。禁用状态的，右键可以启用；启用过的，右键可以配置它的声道。\n"
L"· 左键点最高支持 7.1 的那张卡，工具会自动选它，并把它切成 7.1。\n"
L"· 然后选声音去向：手动 = 自己去音量合成器，把游戏的输出设成桥接选的那张声卡；全部走桥接 = 直接把系统的声音输出设备改成虚拟声卡；指定游戏 = 只把指定那个游戏的声音输出设到虚拟声卡（推荐这个）。\n"
L"· 点「开始桥接」。软件会把游戏真正输出的 8ch 原样搬到物理声卡上，Nahimic 就收到了，雷达这时才会正常转。\n"
L"\n"
L"【注：桥接退出以后的声音】\n"
L"\n"
L"正常退出软件、或者关掉软件，「全部走桥接」和「指定游戏」会自动把声音输出切回去。\n"
L"\n"
L"但如果是在任务管理器里直接结束进程，就不会切回。Windows 上那个声音输出的显示也可能不及时更新，重启之后会正常。要是声音乱了，就自己手动来回切一下输出，声音就回来了。\n"
L"\n"
L"【屏幕显示】\n"
L"\n"
L"点「屏幕显示」会出来一个悬浮窗，实时显示当前桥接的延迟。\n"
L"\n"
L"（作者优化了很多轮，但仍然不太确信这个数字到底算得准不准，看个浮动就行。）\n"
L"\n"
L"桥接会产生延迟，因为不是物理声卡直出，搬运过程要花时间，这个时间就是显示出来的那个数。延迟的表现是声画不同步，不过很小，基本看不出来（反正作者只感觉有一点点，作者对声画同步没那么敏锐）。想再降一点，可以自己换一张更低延迟的虚拟声卡，能微微改善一点（作者觉得 Steam 那两张就够用了）。\n"
L"\n"
L"【Nahimic 修复（按钮：一键修复）】\n"
L"\n"
L"字面意思。Nahimic 经常会出现「此设备可能不受支持」的问题，点它就能修。\n"
L"\n"
L"【控制台状态（按钮：打开追踪器）】\n"
L"\n"
L"这格写「正常」，就说明能打开 Nahimic 控制台，而不是弹「此设备可能不受支持」。点「打开追踪器」会直接打开 Nahimic 控制台里声音追踪那一页，省得你自己翻。\n"
L"\n"
L"【注入拦截（按钮：开启拦截 / 关闭拦截）】\n"
L"\n"
L"默认关着。Nahimic 会给几乎所有程序注入它的模块，谁也不知道那个模块到底干什么用（好像是官网说的，用来让游戏强制送 8ch 流）。反正拦截掉也不影响正常运行。\n"
L"\n"
L"不拦截的话，可能跟游戏的反作弊撞上，提示你改了游戏。\n"
L"\n"
L"【登记册】\n"
L"\n"
L"适配过的游戏都会写到这里。想删掉就点「删除」。\n"
L"\n"
L"这里有时候会冒出一些你根本没适配过的东西，那是 Nahimic 有个我们还不知道的自动登记机制。那种条目上会有蓝色的「准许」按钮，不用管，点红色的「删除」删掉就行。\n"
L"\n"
L"（为了环境安全和防误操作，原厂已经适配成功的条目不给删，只有自己加的适配才能手动删。）\n"
L"\n"
L"【许可证】\n"
L"\n"
L"不用管，所有操作都在登记册里做就行。想弄明白可以去看 GitHub 上的文档，不用单独去理解这一块。\n"
L"\n"
L"【许可证乱了？恢复纯净状态】\n"
L"\n"
L"恢复到用这个软件之前的状态。";

static const wchar_t* kDocAi =
L"\n"
L"\n"
L"【这是什么】\n"
L"\n"
L"（OvO）NHM 工具箱，让 Nahimic 的声音追踪（就是那个雷达 / 轮盘）认你正在玩的游戏。\n"
L"\n"
L"它干两件互相独立的事，你可以只用第一件：\n"
L"\n"
L"· 只登记：让雷达认到这个游戏。声音一点不动。\n"
L"· 登记 + 桥接：还要方位感（声音从哪个方向来），就把 8 个声道原样搬到你的耳机里。\n"
L"\n"
L"免安装，一个 exe，不联网，改动都只在你这一台电脑上。\n"
L"\n"
L"【用之前，先把这几件弄好】\n"
L"\n"
L"这几件是必须的，缺一条后面就容易卡：\n"
L"\n"
L"· Windows 10 或 11，64 位。更老的版本（Windows 7、8）没测过，不确定能不能用。\n"
L"· 双击时会弹管理员权限，点是。工具动的东西都在系统层，没这个权限做不成。\n"
L"· Nahimic 已经装好，现在能正常出声、控制台能打开。控制台打不开，先点左边那张卡上的「一键修复」。\n"
L"· 你装的这个 Nahimic 版本里带「声音追踪」。不是每个版本都有；没有这个功能，登记得再对也出不来雷达。\n"
L"· 找到 Nahimic 处理的那张物理声卡——就是你插耳机或音箱、Nahimic 控制台里认的那一张——打开它的属性，里面两个开关这么摆：\n"
L"  - 空间音效：关。开着的话 Nahimic 会把自己判成「此设备可能不受支持」，还会把 8 个方向压回 2 个，雷达基本就废了。\n"
L"  - 音频增强（有的系统里叫「增强」或 Enhancements）：选「设备默认效果」。这一项千万别选「关」，关掉是把整条增强链一起停用，Nahimic 的处理也在里面，雷达和音效会一起没。\n"
L"\n"
L"游戏那边只有一件事要你动手（游戏里的输出设备不用你选，工具会自己把它切到虚拟卡上）：\n"
L"\n"
L"· 把游戏音频设置里的「HRTF / 空间音频」和「声道」两项，设成「默认（系统默认）」或者「多声道 / 7.1」。别手动选「双声道」——一选就把游戏钉死在两个声道上，桥接搬得再准也只有左右两个方向。\n"
L"\n"
L"那什么时候才需要开桥接？先别开，正常玩着看：\n"
L"\n"
L"· 游戏里雷达 / 轮盘出来了，也跟着声音转、方位也对 → 不用开桥接，少一份延迟。\n"
L"· 雷达出来了，却不跟着声音转，或者扇形永远钉在正上方抖 → 说明游戏交给 Nahimic 的只有两个声道。这时候才把桥接打开，让 8 个声道原样送到耳机，雷达才追得动。\n"
L"· 还有一种是盘压根不出现：先把游戏的显示模式改成「无边框全屏」，别用「全屏独占」。独占全屏会把雷达那个浮窗一起压掉，声音是对的、盘就是不露面。\n"
L"\n"
L"真要开桥接，还得有这几样：\n"
L"\n"
L"· 一张能开到 7.1 的虚拟声卡，和一张你正在听声音的物理声卡。只有立体声的虚拟卡做不了。\n"
L"· 两张卡采样率尽量一致，一般 48000 就对上了。\n"
L"· 那张虚拟卡别被别的播放器（音乐软件、直播软件）独占着，被占着桥接起不来。\n"
L"\n"
L"测的时候注意：别在靶场、大厅、主界面、出生点这些地方试。那些地方堆着一堆没有方向的背景音（系统音乐、环境声、NPC 循环语音），能量全挤在正中间，扇形会钉在正上方来回抖，看着像工具没用。进实战或者新手教程那种干净场景再测，才是真实表现。\n"
L"\n"
L"【界面上都有什么】\n"
L"\n"
L"左边从上到下：\n"
L"\n"
L"· 桥接卡：选声卡、选声音去哪、开关桥接、看延迟。\n"
L"· 三张小卡：Nahimic 修复、控制台状态、注入拦截。\n"
L"· 最下面：一颗大按钮「+ 登记适配新游戏」，底下那行蓝字是「许可证乱了？恢复纯净状态」。\n"
L"\n"
L"右边从上到下：\n"
L"\n"
L"· 登记册：已经加过哪些游戏。\n"
L"· 许可证：Nahimic 原本认识哪些程序。\n"
L"\n"
L"另外两处：桌面右上角是延迟浮窗（游戏里也看得见），屏幕右下角托盘里有它。\n"
L"\n"
L"【想查文档，点右上角那个 ?】\n"
L"\n"
L"界面右上角有个小小的「?」。点开是三样东西让你选：\n"
L"\n"
L"· 手写版：作者自己写的那份。\n"
L"· AI 版：就是你现在看的这份。\n"
L"· 免责声明 · 全文：长长的那一份。\n"
L"\n"
L"三样都编在程序里，不联网也能看。看完点「关闭」，或者按 ESC 退出来。第一次那份免责声明里出现的「查看全文」，点进去也是这第三样。\n"
L"\n"
L"【只让雷达认到游戏（最常用，声音一点不动）】\n"
L"\n"
L"1. 看一眼「控制台状态」这张卡，写着「正常」就说明 Nahimic 现在能开。\n"
L"2. 把游戏先开起来，进到有声音的界面（主菜单就行，但得真的在出声）。\n"
L"3. 点左下那颗「+ 登记适配新游戏」，弹层里点「抓运行中的…」，列表里挑那个游戏。这时候列表里都是真正在跑、真的在出声的程序，一眼认得出。游戏没开的时候才用「选文件…」，那条路容易挑到启动器或者外壳。\n"
L"4. 显示名不用管，工具会自动起一个；想改成中文名就点进去自己输。\n"
L"5. 点「开始登记」。它会走五步：读许可证 → 补上许可那一行 → 建登记 → 重启一次服务（这里会停几秒，界面不会卡死）→ 复核。哪一步变红，就是那一步出的问题，后面的不会再往下走，也不会改一半留一半。\n"
L"6. 看到「登记完成」，进游戏，雷达就该认到它了。\n"
L"\n"
L"要是你挑到的是启动器，工具可能自动换成真正在跑的本体，旁边给一个「改回原选」的按钮，不满意就点回去。那句灰字只是提醒，不拦你。\n"
L"\n"
L"【想要方位感，就用桥接】\n"
L"\n"
L"桥接做的事：把虚拟声卡里的声音原样搬到你的耳机，8 个声道一个不丢。少一个声道，方位就糊了。\n"
L"\n"
L"· 桥接卡标题那一整条能点，是收起和展开。桥接正跑着的时候收不起来，免得把「停止桥接」藏没了。\n"
L"· 声卡那一行：显示你现在选的是哪张卡，后面跟着它的能力。写「7.1 环绕」就是已经开到 8 声道了；写「现在立体声 / 最高 7.1 环绕」说明它做得到但还没开，点一下就会切过去。虚拟卡开到 7.1 不用你去系统设置里翻，点一下它就帮你设好，设过会记住。\n"
L"· 右键点某张卡，能启用、停用、选声道（单声道 / 立体声 / 四声道 / 5.1 环绕 / 7.1 环绕）。电脑自带那块喇叭不给停，停了整台机器都没声。\n"
L"· 声音去向三选一：\n"
L"  - 手动：工具不管谁往虚拟卡送声音，只负责搬过去。\n"
L"  - 全部走桥接：电脑上所有声音都走桥接。\n"
L"  - 指定游戏：只让挑中的那个游戏走，别的照旧。选这档会多出一行「点这里挑一个游戏」，挑的那个游戏要正在出声，设置才真的生效。\n"
L"· 三档都是先选好，再点下面那颗大按钮。只选不点，声音不会变。\n"
L"· 下面那颗大按钮一句话管三件事：写「开始桥接」= 还没开，按你选的档位开起来；写「停止桥接」= 已经开着，点了就停；写「换成「全部走桥接」」这种 = 正在跑但你想换档，点了直接换，中间不中断。\n"
L"· 按钮下面那行小字：写「8ch / 48000Hz · 已开 00:12:34」就是正在跑，告诉你格式和跑了多久；写「某游戏：已走桥接」是指定游戏那档已经接过去了；写「某游戏：等它出声就切过去」是设好了在等；也可能是一行失败原因，照着看就行。\n"
L"· 桥接延迟三种样子：一个「—」是桥接没开；「测量中」是开着但还没测到（刚开，或者安静超过 4 秒）；「166 ms」这种是实测值。\n"
L"· 这个数字什么意思：从虚拟声卡把声音送出去，到你耳朵里真听见，中间隔了多久。典型 150 到 170 毫秒，上下飘几毫秒正常，不是毛病。想再小，只能换一张更灵敏的虚拟声卡，软件这边压不下去。\n"
L"· 屏幕显示：打开后桌面右上角出现延迟浮窗，游戏里也看得见。浮窗按住就能拖，松手记住位置；大小在桥接卡里的「浮窗大小」调，30% 到 240%。\n"
L"\n"
L"【左边那三张小卡】\n"
L"\n"
L"Nahimic 修复（按钮：一键修复）：点它先看一眼 Nahimic 健不健康——服务在不在跑、后台那几个进程齐不齐、是不是同一次启动的。健康就什么都不改，告诉你不需要修；不健康只做三件事：停服务、许可证读不到才用厂商原版补回来、起服务。它不会顺手改你的游戏名单。控制台打不开、或者提示「此设备可能不受支持」，就点它。状态写着「已修好」就说明上次修通了。\n"
L"\n"
L"控制台状态（按钮：打开追踪器）：这格写「正常」就是能开；写「准备中 5s」是 Nahimic 刚起来还在热身，等一会；写「孤儿守护」是上次的服务没退干净、留了残骸，点一次「一键修复」就清掉了。点「打开追踪器」会先快速查一遍，然后直接打开 Nahimic 控制台里声音追踪那一页，省得你自己翻。\n"
L"\n"
L"注入拦截（按钮：开启拦截 / 关闭拦截）：默认关着，你不点它，它什么都不做。开启的意思是把 Nahimic 那两个负责往别的程序里塞模块的文件临时改名，让它没法再塞，然后重启一次服务；关闭就是改回原名、再重启一次，完全恢复原样。这是实验功能，不确定就别开。\n"
L"\n"
L"【登记册和许可证】\n"
L"\n"
L"登记册标题右边是总数，标题整条能点，可以收起展开。每条是「名字 + 许可来源 + 按钮」，第二行小字告诉你它对应名单第几行、程序文件叫什么。\n"
L"\n"
L"· 名字白色 = 已登记；名字红色 = 这个程序现在没在跑。\n"
L"· 来源标签「原厂许可」（绿）= 本来就在 Nahimic 自带名单里；「（OvO）许可」（紫）= 是我们补进去的；没有标签 = 有登记，但名单里没这一行。\n"
L"· 行尾按钮：\n"
L"  - 准许：有登记但没打开，点了只把这一条打开，不重启服务，也不动名单。\n"
L"  - 已放行：已经打开的，点不动。\n"
L"  - 补许可证：登记在、名单那一行丢了，把行补回来。\n"
L"  - 补登+准许：名单有行、但还没登记，一次补登记并打开。\n"
L"  - 删除：删什么看来源——原厂许可只删登记（名单那行是厂商原文，不碰）；我们自己补的，登记和那行一起清掉；只有原厂许可、没有你登记的，不给删。\n"
L"\n"
L"这个工具绝对不会干的一件事：把名单里所有关着的项目一次性全打开。那些关着的很多是厂商故意关的，硬打开反而是搞坏。\n"
L"\n"
L"许可证那一块的标题右边写「原厂 65 · 手工 1」：左边是 Nahimic 原厂自带多少行，右边是你补了几行。这个 65 不是写死的，是每次读厂商原版数出来的，厂商换版本数字会跟着变，也不一直跳。里面能滚，一屏放不下是正常的。\n"
L"\n"
L"【恢复纯净状态】\n"
L"\n"
L"点左下那行蓝字。它先给你看现状：名单现在多少行、登记多少条、厂商原版能不能读到、现在干不干净。然后四步：停服务、名单还原成厂商原版（原版读不到就整件事停下，什么都不做）、删掉你加过的登记、把服务起回来。\n"
L"\n"
L"还有个可勾的「连服务自己写的登记也清掉」，更彻底，下次开游戏重新认一遍。Nahimic 的音效和调音设置一个字都不动，只清「认哪些游戏」这一层。\n"
L"\n"
L"点之前想清楚：你自己加的游戏会全部被清掉，得重新一个个加回来。\n"
L"\n"
L"【托盘和浮窗】\n"
L"\n"
L"托盘右键两项：打开主界面、退出（退出会把桥接停掉）。点右上角关闭、或者最小化，都只是收进托盘，程序还在跑，桥接也不停。\n"
L"\n"
L"延迟浮窗安静 4 秒后自动变回「测量中」，不会卡着一个旧数字；把「屏幕显示」关掉它就消失。\n"
L"\n"
L"【四种常见用法】\n"
L"\n"
L"只想让雷达认到游戏：管理员打开 → 读完免责点同意 → 看控制台状态是「正常」→ 游戏开着点「登记适配新游戏」抓运行中的 → 开始登记 → 进游戏。桥接卡不用碰。\n"
L"\n"
L"想要方位感：先照上面登记好 → 展开桥接卡挑一张 7.1 虚拟卡 → 声音去向按需要选「全部走桥接」或「指定游戏」→ 点「开始桥接」→ 开「屏幕显示」看数字出不出来 → 进游戏去干净场景试。\n"
L"\n"
L"只让某一个游戏走桥接：登记好 → 挑好虚拟卡 → 声音去向选「指定游戏」并挑中它 → 点「开始桥接」→ 让那个游戏出声，小字会变成「已走桥接」。\n"
L"\n"
L"出问题了想退回去：停止桥接 → 关闭拦截 → 一键修复 → 恢复纯净状态。最彻底是卸载 Nahimic 重装，再重新登记一遍。\n"
L"\n"
L"【改名单之前它自己留了备份】\n"
L"\n"
L"· 每次要动 Nahimic 那份「认哪些程序」的名单（登记、删行、修复、恢复纯净），它先把当前那份原样复制一份，放在名单所在的那个文件夹里 —— 是 Nahimic 自己的目录，不是本程序的目录，文件名形如 WhiteApps.dat.bak-20261230-155819。\n"
L"· 这种备份只留最近 5 份，多了自动删最旧的；点「恢复纯净状态」之前留的那一份，名字末尾会多一个 -pre-pure，一眼能认出来。\n"
L"· 想自己退回去：把某个 .bak-… 复制出来、改回名字 WhiteApps.dat（后缀去掉）盖回去，再重启一次 Nahimic 服务。\n"
L"· 它在自己旁边只写两个文件：配置文件 NHMToolbox.ini、日志 NHMToolbox.log。\n"
L"\n"
L"【这些情况都不是毛病】\n"
L"\n"
L"· 有些游戏每次启动会把文件解包到不同的临时目录，关掉游戏后登记册那条会变红。重启一下服务它就自己消失了，不用管，也不用重启电脑。\n"
L"· 你没登记却多出一条，那是厂商运行时自己加的。工具不会替你藏起来，看着不顺眼就删。\n"
L"· 名单里有很多关着的项目，那是厂商的原始状态，别去动。\n"
L"· 延迟数字会小幅跳（163、166、170 来回），它是实时测的，拖进度条、切歌那一下会跳一下再回来，正常。\n"
L"· 延迟超过 200ms，多半是那张虚拟卡本身慢，或者电脑正在跑重活。\n"
L"· 桥接开不起来，看提示，多数是虚拟卡被别的程序独占，或者 Nahimic 服务没在跑。\n"
L"· 有盘、亮着、扇形却钉在一个方向上抖：先换干净场景再测；还抖，才去查游戏是不是只交了 2 声道、有没有手动点了「双声道」。\n"
L"\n"
L"【出问题怎么查】\n"
L"\n"
L"· 控制台打不开 / 提示设备不受支持 → 点「一键修复」。\n"
L"· 有声音但雷达不认游戏 → 看登记册那条是不是红的、名字是不是白的；点「准许」再试；还是不行就重新登记一次。\n"
L"· 桥接开着但没声音 → 确认选的是你正在听的那张卡，停掉重开一次。\n"
L"· 延迟一直「测量中」 → 得有声音真的在走桥接，安静时这样是正常的。\n"
L"· 浮窗不见了 → 看「屏幕显示」是不是被关了。\n"
L"· 某条登记变红 → 那个程序现在没在跑，或者它的文件夹挪走了。\n"
L"· 登记卡在第 4 步（重启服务）→ 多半是服务被占着，把 Nahimic 控制台关掉再试一次。\n"
L"· 想知道刚才到底做了什么 → 程序旁边有个日志文件 NHMToolbox.log，双击就能看。它每次启动都会先把当前配置写一遍，看不明白就直接把这个文件发给懂的人。";

static const wchar_t* kDocDisc =
L"\n"
L"\n"
L"【免责声明】\n"
L"\n"
L"本工具指「（OvO）NHM 工具箱」。请在使用前完整读一遍。\n"
L"\n"
L"用法：点「我已阅读并同意」才能继续；点「不同意，退出」程序直接关掉，什么都不改。这份声明按 ESC 关不掉。\n"
L"\n"
L"一、这是个什么工具\n"
L"\n"
L"本工具是个人自制的工具，专门给 Nahimic 的声音追踪做适配，跟 A-Volute、Nahimic（以及它的母公司 SteelSeries）没有任何隶属关系，没有得到它们的授权、认可或背书，只是在本机上借用它已有的功能。Nahimic、声音追踪这些名字和商标都归各自的主人。本工具里不含、也不分发厂商的任何程序文件。\n"
L"\n"
L"做它带着公益的心思：网上靠听声辨位的辅助工具大多要收费、配置也麻烦，听障朋友玩需要听声辨位的游戏最吃亏，而 Nahimic 这个功能在本机试过确实能适配，作者就想让他们也能用上，省去折腾的麻烦，算是力所能及的小事。\n"
L"\n"
L"如果 Nahimic 的厂商不希望有这种第三方适配，请到项目的 GitHub 页面（github.com/sixwater2025/nhm-toolbox）提一个 issue 告诉作者，作者会立刻停止分发并下架。\n"
L"\n"
L"二、它只在你自己这台电脑上动手\n"
L"\n"
L"本工具不联网、不上传任何数据、不偷偷统计、不会自己更新。它可能做的事就这些：\n"
L"\n"
L"1. 读写 Nahimic 那份「认哪些程序」的名单，往里面加行、删掉自己加的行、或者按厂商原版还原\n"
L"2. 读写 Nahimic 记录「哪个程序要开雷达」的那份记录，包括里面那个开关\n"
L"3. 启动、停止、重启 Nahimic 的后台服务\n"
L"4. 把声音从一张声卡搬到另一张声卡（桥接）：算是通用适配方案，给默认声道提供 8ch 流\n"
L"5. 在你主动点的时候，改一下某张声卡的声道设置（比如从立体声切到 7.1）\n"
L"6. 可选地挡住 Nahimic 往进程里塞它自己的模块（实验功能，默认关着，随时能还原）\n"
L"7. 在自己旁边写两个文件：一个是你的配置（NHMToolbox.ini），一个是运行日志（NHMToolbox.log）\n"
L"8. 每次要动那份名单之前，先在名单自己的文件夹里留一份同样内容的备份，文件名形如 WhiteApps.dat.bak-20261230-155819，只留最近 5 份（点「恢复纯净状态」前会另留一份带 -pre-pure 的）。这些备份放在 Nahimic 的目录里，不在本程序的文件夹里\n"
L"\n"
L"除此之外什么都不改：不碰游戏的文件和进程、不碰显卡、不碰网络、不碰防火墙、不碰电源计划、不装驱动、不会自己开机启动。\n"
L"\n"
L"三、改这些东西是有风险的\n"
L"\n"
L"可能出现的坏情况：\n"
L"\n"
L"· Nahimic 控制台打不开，或者提示「此设备可能不受支持」\n"
L"· 声音出问题：没声、杂音、爆音、左右声道错位、默认播放设备被改掉\n"
L"· 游戏里的声音或雷达跟以前不一样\n"
L"· 游戏崩溃、卡顿\n"
L"· 需要自己跑去系统声音设置里改回来\n"
L"\n"
L"工具里备了「一键修复」和「恢复纯净状态」，也留了原版备份，但不保证一定能把你的电脑恢复成你想要的样子。\n"
L"\n"
L"「一键修复」专治控制台弹「此设备可能不受支持」这一类毛病。这些毛病不使用本工具也会出现，原因是控制台不会自己刷新，还连着旧的底层服务，所以就算不是你用本工具造成的，也可以先拿它试一下。\n"
L"\n"
L"请先确认你能接受上面这些后果，并且自己先备份：最省事的做法是把 Nahimic 那份名单文件复制一份放到别处。\n"
L"\n"
L"四、关于注入拦截（实验功能）\n"
L"\n"
L"Nahimic 会尝试往任何进程里塞它自己的模块。这跟游戏的反作弊会冲突，导致电脑或者 Nahimic 出问题，游戏也进不去。这是 Nahimic 本身的特性，跟本工具无关。\n"
L"\n"
L"「注入拦截」就是把这层注入挡住，让它没机会塞进去：把两个负责注入的文件临时改名，再重启一次 Nahimic 服务；关掉时改回来、再重启一次，跟原来一模一样。Nahimic 用来校验设备信息的那份文件本工具不碰，所以控制台不会因此弹「此设备可能不受支持」。\n"
L"\n"
L"这个思路的来源：GitHub 上 samgeorg777 的 nahimic-game-crash-fix 项目（MIT 开源）指出了 Nahimic 真正的注入模块，也指出哪份文件不能动。本工具读了它对问题的描述之后，在本地自己研究、实现成现在这样。\n"
L"\n"
L"· 默认关着，你不点，它什么都不干\n"
L"· 点了开，也能随时用同一颗按钮关回去\n"
L"· 但它是实验性的：可能让某个游戏的音效、环绕效果跟以前不同\n"
L"不确定它有什么用，就别开。开了以后游戏打不开、闪退，或者电脑明显发卡，先点「关闭拦截」，再看别的地方。\n"
L"\n"
L"五、玩游戏要守规矩\n"
L"\n"
L"本工具只是给 Nahimic 的名单加条目、登记要给谁开雷达、重启它的服务，不动游戏本身，也不往游戏里塞任何东西，游戏封号与本工具无关。不开启拦截时，Nahimic 会自己往游戏里注入它的 DLL，这就可能碰到反作弊，是它自己的机制（详见第四节）。开了拦截、注入被挡住之后，Nahimic 才算是纯系统层面的音频辅助；这类辅助算不算违规，要看每个游戏自己的服务条款和反作弊规则。\n"
L"\n"
L"禁止拿它去绕反作弊、破解、开挂、改别人的数据，或者干任何违法、违反平台规则的事。本工具只做本机的音频和名单，本来也没这些能力。\n"
L"\n"
L"六、你的数据\n"
L"\n"
L"· 不收集、不保存、不发送任何个人信息\n"
L"· 那个运行日志（NHMToolbox.log）就放在本程序旁边、同一个文件夹里，只记本机发生过什么：启动时的配置快照（当前选的声卡、去向档位、浮窗位置、拦截状态、登记条数、服务状态）、文件路径、点了哪里、结果如何 —— 全在你本机，不联网\n"
L"· 配置文件（NHMToolbox.ini）也在同一个文件夹，只记你的界面和路由选择，同样只在本机\n"
L"· 如果要把日志发给 AI 或者别人帮忙看，先自己翻一遍：里面有你电脑上的游戏安装路径\n"
L"\n"
L"七、不想用了怎么退干净\n"
L"\n"
L"它没安装过程，所以也不用卸载。按这个顺序退：\n"
L"\n"
L"1. 桥接卡 → 停止桥接\n"
L"2. 注入拦截如果开着 → 点关闭拦截（这步必做，不然那两处钩子文件会一直停在改名状态）\n"
L"3. 想清干净就点恢复纯净状态\n"
L"4. 托盘图标右键 → 退出\n"
L"5. 把 exe、配置文件、日志文件删掉\n"
L"\n"
L"做完 1 到 3 步，电脑就回到用这工具之前的样子了。\n"
L"\n"
L"八、按「现状」提供\n"
L"\n"
L"本程序是按现状提供的，不带任何明示或暗示的保证。作者不承担因为使用或没法使用本工具而产生的任何直接、间接损失，包括数据丢失、设备损坏、账号损失、时间浪费。\n"
L"\n"
L"不保证它在所有游戏、所有系统、所有 Nahimic 版本上都好用，也不保证会一直更新。作者可以随时改或停，不用提前通知。\n"
L"\n"
L"九、别拿改过的版本乱传\n"
L"\n"
L"这是个人维护的免费版本，只在这个项目的 GitHub 页面（github.com/sixwater2025/nhm-toolbox）上发布，没有上架任何应用商店。如果你是别处拿到的，请自己判断安不安全 —— 被别人改过的版本可能干任何事，跟作者无关。也请不要拿去卖、二次打包，或者用作者名义发修改版。\n"
L"\n"
L"完整说明、已知问题和更新记录都放在本文件所在的 GitHub 仓库（github.com/sixwater2025/nhm-toolbox）里。\n"
L"\n"
L"十、点「同意」意味着什么\n"
L"\n"
L"点「我已阅读并同意」就表示：你已经完整读完、看懂了上面这些；你自己判断得出风险，也愿意承担后果；你明确同意本工具在你电脑上做第二节列的那些操作；你知道这些操作会动 Nahimic 的名单、它的登记记录和服务状态。\n"
L"\n"
L"不同意就点「不同意，退出」。\n"
L"\n"
L"此免责声明由 AI 生成，作者在其基础上进行了修改。措辞若有不对或者哪里有问题，请到项目的 GitHub 页面（github.com/sixwater2025/nhm-toolbox）提一个 issue，作者会更正，谢谢！";

static const wchar_t* DocPtrOf(int kind)
{
    if (kind == 0) return kDocHand;
    if (kind == 2) return kDocDisc;
    return kDocAi;
}
static const wchar_t* DocTitleOf(int kind)
{
    if (kind == 0) return L"使用说明 · 手写版";
    if (kind == 2) return L"免责声明 · 全文";
    return L"使用说明 · AI 版";
}
static const wchar_t* DocSubOf(int kind)
{
    if (kind == 0) return L"作者本人写的版本";
    if (kind == 2) return L"（OvO）NHM 工具箱 · 使用本工具前，请先读完";
    return L"按界面上每一块排的版本 · 滚轮往下翻";
}

static float gDocTotalH = 0;   // 正文总高（逻辑像素），画一次记一次，滚轮靠它夹上限
static float gDocViewH = 0;    // 正文可视区高（逻辑像素）

// 免责声明正文最上面那段「语言范围」提示：中文原文编进 exe，但这一段允许语言包覆盖
// （语言包里的键是 @notice.docdisc），这样外语用户至少能读懂这句，后面的长文仍是中文。
static const wchar_t* kDocNotice =
L"本声明与使用说明以中文版为唯一依据；如果你不太懂中文，建议自己再翻一遍，任何译文都仅供参考。英文语言包由作者随工具提供（AI 生成），其他语言的包来自社区。\n"
L"\n"
L"这是个人做的小工具，不靠它赚钱。手写版说明我给了译文，但免责全文这类长文不打算逐门语言各存一份：每多一门语言，配置里就多压一大段正文，内存和每次重画的开销跟着涨，以后改一句还得挨个语言同步，很容易漏。所以长文一律以中文版为准，界面文案的多语言交给使用者自己准备的语言包。\n"
L"\n";
static std::wstring DocNoticeText()
{
    std::map<std::wstring, std::wstring>::const_iterator it = gLang.find(L"@notice.docdisc");
    if (it != gLang.end() && !it->second.empty()) return it->second;
    return kDocNotice;
}
// 手写版使用说明：外语模式下允许整篇被语言包覆盖（键 @doc.hand，译文是整篇长文）。
// AI 版没有这条通道——外语模式干脆不给入口。
static std::wstring DocHandText()
{
    std::map<std::wstring, std::wstring>::const_iterator it = gLang.find(L"@doc.hand");
    if (it != gLang.end() && !it->second.empty()) return it->second;
    return kDocHand;
}

// 画正文；顺手把 scroll 夹进合法范围，返回总高
static float DrawDocBody(Graphics& g, RectF area, int kind, float& scroll)
{
    FontFamily ff(FONT);
    Font font(&ff, 12.0f * S, FontStyleRegular, UnitPixel);
    SolidBrush br(C(208, 220, 229));
    StringFormat fmt;
    fmt.SetTrimming(StringTrimmingNone);
    fmt.SetLineAlignment(StringAlignmentNear);
    fmt.SetAlignment(StringAlignmentNear);
    // 免责全文前面先接一段语言范围提示（可被语言包翻译），正文本身照旧是中文原文
    std::wstring text;
    if (kind == 2) { text = DocNoticeText(); text += DocPtrOf(kind); }
    else if (kind == 0) text = DocHandText();
    else text = DocPtrOf(kind);
    const wchar_t* t = text.c_str();
    int n = (int)text.size();
    RectF layout(area.X, area.Y, area.Width, 24000.0f * S);
    RectF need(0, 0, 0, 0);
    g.MeasureString(t, n, &font, layout, &fmt, &need);
    float totalH = need.Height / S;
    float viewH = area.Height / S;
    gDocTotalH = totalH;
    gDocViewH = viewH;
    float maxS = totalH - viewH;
    if (maxS < 0) maxS = 0;
    if (scroll > maxS) scroll = maxS;
    if (scroll < 0) scroll = 0;

    GraphicsState st = g.Save();
    g.SetClip(area);
    g.TranslateTransform(0, -scroll * S);
    g.DrawString(t, n, &font, layout, &fmt, &br);
    g.Restore(st);
    return totalH;
}

static void DrawModal(Graphics& g)
{
    gHitModal.clear();
    if (ui.modal == M_NONE) return;
    // 弹层居中按当前窗口算，窗口拉伸后也跟着居中
    float Wl = (gCacheW > 0 ? gCacheW : (int)(1180 * S)) / S;
    float Hl = (gCacheH > 0 ? gCacheH : (int)(720 * S)) / S;

    if (ui.modal == M_DISCLAIM) {
        // 启动时的免责声明：读完要么同意（可勾「下次不再显示」），要么退出
        // 外语模式：这一屏只留那句「以中文版为准、请自行翻译」，七条摘要不摆（摆出来也读不懂），卡片也收矮
        bool dscForeign = !gLang.empty();
        float W = 660;
        // 外语模式这张卡只摆那句提示，高度按译文的实际折行高度算（各语言长短差得远，写死就压行）
        float noticeH = dscForeign ? MeasureTextH(g, DocNoticeText(), 12.5, W - 40) : 0;
        float Hh = dscForeign ? (74 + noticeH + 12 + 124) : 552;
        if (Hh > Hl - 20) Hh = Hl - 20;
        float cx = (Wl - W) / 2, cy = (Hl - Hh) / 2;
        if (cy < 10) cy = 10;
        RectF rc = R(cx, cy, W, Hh);
        ModalCard(g, rc, L"免责声明", L"（OvO）NHM 工具箱 · 使用本工具前，请先读完");
        float x = cx + 20, y = cy + 64;
        if (dscForeign) {
            TextW(g, DocNoticeText(), x, y + 10, W - 40, Hh - 210, 12.5, KTX);
        } else
        TextW(g, L"① 这是个人做的工具，专门给 Nahimic 的声音追踪做适配，跟 Nahimic 的厂商没有任何隶属关系，也没有得到授权或认可，只是在本机上借用它已有的功能。做它带着公益的心思：网上靠听声辨位的辅助工具大多要收费、配置也麻烦，听障朋友玩需要听声辨位的游戏最吃亏，而这个功能在本机试过确实能适配，作者就想让他们也能用上，算是力所能及的小事。如果 Nahimic 的厂商不希望有这种第三方适配，请到项目的 GitHub 页面提一个 issue 告诉作者，作者会立刻停止分发并下架。\n"
              L"② 它只在你本机动手：往 Nahimic 认程序的名单里加行、给它记「要给谁开雷达」、重启它的服务、把声音从一张声卡搬到另一张。不联网，不上传任何东西。\n"
              L"③ 改这些有风险：控制台可能打不开、声音可能出毛病、游戏里的表现可能变样，严重的会让游戏或者 Nahimic 崩。工具里备了两个补救：一是「一键修复」，专治控制台弹「此设备可能不受支持」——这些毛病不使用本工具也会出现，原因是控制台不会自己刷新，还连着旧的底层服务；二是「恢复纯净状态」。两个都不保证一定能还原成你想要的样子。\n"
              L"④「注入拦截」是实验功能，默认关着，你不点它什么都不干。Nahimic 会尝试往任何进程里塞它自己的模块，这跟某些游戏的反作弊会冲突，可能导致游戏进不去、Nahimic 出问题，甚至电脑没法用——这是 Nahimic 本身的特性，跟本工具无关；把这一层注入挡住，一般就能避开。这功能是作者读了 GitHub 上 nahimic-game-crash-fix 这个项目（github.com/samgeorg777/nahimic-game-crash-fix）对这个问题的描述后，在本地自己研究、尝试拦截得到的方案；作者自己还没碰上过冲突，所以标实验。实测挡住 Nahimic 的注入基本不影响别的软件和功能，但可能改变游戏的音频特性。不确定就别开，开了出问题先关回来。\n"
              L"⑤ 本工具只是给 Nahimic 的名单加条目、登记要给谁开雷达、重启它的服务，不动游戏本身，也不往游戏里塞任何东西，游戏封号与本工具无关。不开启拦截时，Nahimic 会自己往游戏里注入它的 DLL，这就可能碰到反作弊，是它自己的机制（详见第四条）。开了拦截、注入被挡住之后，Nahimic 才算是纯系统层面的音频辅助；这类辅助算不算违规，要看每个游戏自己的服务条款和反作弊规则。\n"
              L"⑥ 本程序按「现状」提供，不带任何保证，作者不对任何直接或间接损失负责。\n"
              L"⑦ 完整说明、已知问题都在项目的 GitHub 页面，请一起看。点「我已阅读并同意」，就表示你读完了、看懂了、也愿意承担后果；不同意就点「不同意，退出」。",
              x, y, W - 40, Hh - 168, 10.5, KDIM);
        // 正文收尾指一下进程序后上哪儿看说明（强调色，别让人弹层一关就不知道说明书在哪）
        TextW(g, L"进程序以后，先点右上角那个「?」，使用说明都在里面。",
              x, cy + Hh - 124, W - 40, 22, 11, KCY, true);
        // 项目主页：这行字可以点，点开就是浏览器里的仓库页（issue 也从那儿提）
        {
            RectF ghR = R(cx + 20, cy + Hh - 72, W - 40, 20);
            Text(g, L"项目主页：github.com/sixwater2025/nhm-toolbox（点这里打开）",
                 ghR.X / S, ghR.Y / S, ghR.Width / S, 18, 9.5, KCY, false, StringAlignmentNear);
            HitAdd(gHitModal, L"ghLink", ghR);
        }
        // 全文：进长文阅读器（跟 ? 里那份是同一份）
        RectF fub = R(cx + 20, cy + Hh - 46, 118, 32);
        RoundRect(g, fub, 6, KBTNBG2, true, KLINE2, 1.0f);
        Text(g, L"查看全文", fub.X / S, fub.Y / S + 7, fub.Width / S, 20, 11, KCY, false, StringAlignmentCenter);
        HitAdd(gHitModal, L"docFull", fub);
        // 语言：第一次打开就卡在这儿，看不懂正文的人第一步就得能换成自己的语言
        {
            RectF lgb = R(cx + 150, cy + Hh - 46, 148, 32);
            RoundRect(g, lgb, 6, KBTNBG2, true, KLINE2, 1.0f);
            Text(g, Fmt(L"语言：%s", LangCurName().c_str()), lgb.X / S + 4, lgb.Y / S + 7,
                 lgb.Width / S - 8, 20, 11, KTX, false, StringAlignmentCenter);
            HitAdd(gHitModal, L"langPick", lgb);
        }
        // 「下次不再显示」勾选项（状态落在 NHMToolbox.ini 的 [app] disclaimer）
        RectF box = R(x, cy + Hh - 92, 15, 15);
        RoundRect(g, box, 3, ui.dscNoMore ? C(16, 50, 60) : KBTNBG2, true,
                  ui.dscNoMore ? C(28, 100, 114) : KLINE2, 1.0f);
        if (ui.dscNoMore) {
            Pen pk(C(120, 232, 246), 2.0f);
            g.DrawLine(&pk, (REAL)(box.X + 3 * S), (REAL)(box.Y + 8 * S), (REAL)(box.X + 6.5f * S), (REAL)(box.Y + 11.5f * S));
            g.DrawLine(&pk, (REAL)(box.X + 6.5f * S), (REAL)(box.Y + 11.5f * S), (REAL)(box.X + 12 * S), (REAL)(box.Y + 4 * S));
        }
        Text(g, L"下次不再显示", x + 22, cy + Hh - 92, 110, 16, 10.5, ui.dscNoMore ? KTX : KDIM);
        HitAdd(gHitModal, L"dscNoMore", R(x - 2, cy + Hh - 96, 140, 24));
        RectF okb = R(cx + W - 20 - 176, cy + Hh - 46, 176, 32);
        bool canOk = ui.dscReadAll;
        RoundRect(g, okb, 6, canOk ? KBTNBG : KBTNBG2, true, canOk ? KCY : KLINE2, 1.0f);
        Text(g, L"我已阅读并同意", okb.X / S, okb.Y / S + 7, okb.Width / S, 20, 11.5,
             canOk ? KCY : KDIM2, canOk, StringAlignmentCenter);
        HitAdd(gHitModal, L"dscOk", okb);
        if (!canOk)
            Text(g, L"先点左下「查看全文」，滚到最底部", cx + 150, cy + Hh - 90, 186, 16, 9.5, KWARN);
        RectF qtb = R(cx + W - 20 - 176 - 10 - 118, cy + Hh - 46, 118, 32);
        RoundRect(g, qtb, 6, KBTNBG2, true, KLINE2, 1.0f);
        Text(g, L"不同意，退出", qtb.X / S, qtb.Y / S + 7, qtb.Width / S, 20, 11, KDIM, false, StringAlignmentCenter);
        HitAdd(gHitModal, L"dscQuit", qtb);
        return;
    }

    if (ui.modal == M_RES) {
        // 一句话的结果：标题居中放大，按钮紧跟其下，中间不再留一大片空白
        bool hasBody = !ui.resBody.empty();
        float W = hasBody ? 446 : 356, Hh = hasBody ? 158 : 112;
        float cx = (Wl - W) / 2, cy = (Hl - Hh) / 2;
        RectF rc = R(cx, cy, W, Hh);
        ModalCard(g, rc, L"", L"");
        Color tc = ui.resOk ? C(122, 226, 194) : C(255, 150, 140);
        Text(g, ui.resTitle, cx + 16, hasBody ? cy + 24 : cy + 32, W - 32, 30, 18, tc, true,
             StringAlignmentCenter);
        if (hasBody)
            TextW(g, ui.resBody, cx + 20, cy + 60, W - 40, 48, 11.5,
                  ui.resOk ? KDIM : C(255, 168, 158), false, StringAlignmentCenter);
        RectF bb = R(cx + (W - 116) / 2, cy + Hh - 40, 116, 28);
        RoundRect(g, bb, 6, KBTNBG2, true, KLINE2, 1.0f);
        Text(g, L"知道了", bb.X / S, bb.Y / S + 5, bb.Width / S, 20, 11.5, KTX, false, StringAlignmentCenter);
        HitAdd(gHitModal, L"mClose", bb);
        return;
    }


    if (ui.modal == M_HELP) {
        // 外语模式少一项（没有 AI 版），卡片跟着收矮一点，别留一大片空
        bool helpForeign = !gLang.empty();
        float W = 560, Hh = helpForeign ? 316 : 366;
        float cx = (Wl - W) / 2, cy = (Hl - Hh) / 2;
        RectF rc = R(cx, cy, W, Hh);
        // 外语模式不给 AI 版（那篇只有中文，给了也读不懂），只留手写版 / 免责全文 / 项目主页
        ModalCard(g, rc, L"使用说明",
                  helpForeign ? L"手写版有译文；免责全文只有中文，以中文版为准"
                              : L"两个版本文案不同，内容一样准；拿不准就看 AI 版");
        const wchar_t* ids[4] = { L"doc:0", L"doc:1", L"doc:2", L"ghOpen" };
        const wchar_t* t1[4] = { L"手写版", L"AI 版", L"免责声明 · 全文", L"项目主页" };
        const wchar_t* t2[4] = { L"作者本人写的，语气随意一点", L"按界面上每一块排的，哪块不会就翻到哪块", L"跟第一次打开时弹的是同一份，想重读就看这里", L"github.com/sixwater2025/nhm-toolbox · 提 issue、看更新都在这儿" };
        int pick[4] = { 0, 1, 2, 3 };
        int cnt = 4;
        if (helpForeign) { pick[0] = 0; pick[1] = 2; pick[2] = 3; cnt = 3; }
        float bx = cx + 18, by = cy + 64, bw = W - 36, bh = 50;
        for (int k = 0; k < cnt; k++) {
            int m = pick[k];
            float yy = by + k * (bh + 10);
            RectF b = R(bx, yy, bw, bh);
            RoundRect(g, b, 6, KBTNBG2, true, KLINE2, 1.0f);
            Text(g, t1[m], bx + 16, yy + 7, bw - 32, 20, 12.5f, (m == 2 ? KTX : KCY), true);
            Text(g, t2[m], bx + 16, yy + 27, bw - 32, 18, 10.5f, KDIM2);
            HitAdd(gHitModal, ids[m], b);
        }
        RectF cb = R(cx + W - 110, cy + Hh - 50, 92, 30);
        RoundRect(g, cb, 6, KBTNBG2, true, KLINE2, 1.0f);
        Text(g, L"关闭", cb.X / S, cb.Y / S + 6, cb.Width / S, 20, 11, KDIM, false, StringAlignmentCenter);
        HitAdd(gHitModal, L"mClose", cb);
        // 语言：常驻在这儿，随时能换（免责弹层过了「下次不再显示」也不至于找不着）
        {
            RectF lgb = R(cx + 18, cy + Hh - 50, 196, 30);
            RoundRect(g, lgb, 6, KBTNBG2, true, KLINE2, 1.0f);
            Text(g, Fmt(L"语言：%s", LangCurName().c_str()), lgb.X / S + 6, lgb.Y / S + 6,
                 lgb.Width / S - 12, 20, 10.5, KTX, false, StringAlignmentCenter);
            HitAdd(gHitModal, L"langPick", lgb);
        }
        return;
    }

    if (ui.modal == M_LANG) {
        // 语言列表：中文内置，其余每一门都是 lang\ 里的一个 ini
        if (gLangs.empty()) LangScan();
        int n = (int)gLangs.size();
        float W = 448, rowH = 46, gap = 8;
        float Hh = 58 + n * (rowH + gap) + 52;   // 副标题去掉后上半部分收矮一点
        float cx = (Wl - W) / 2, cy = (Hl - Hh) / 2;
        if (cy < 10) cy = 10;
        RectF rc = R(cx, cy, W, Hh);
        ModalCard(g, rc, L"界面语言", L"");     // 副标题那一句没实际用处，去掉
        float y = cy + 52;
        for (int i = 0; i < n; i++) {
            bool cur = (gLangs[i].code == gLangCode);
            RectF b = R(cx + 18, y, W - 36, rowH);
            RoundRect(g, b, 6, cur ? KCARD2 : KBTNBG2, true, cur ? KCY : KLINE2, 1.0f);
            Text(g, gLangs[i].name, cx + 32, y + 5, W - 190, 22, 13, cur ? KCY : KTX, true);
            Text(g, gLangs[i].code, cx + 32, y + 26, W - 190, 16, 9.5, KDIM2);
            // 这份译文现在存在哪儿：配置里（语言包可以删）还是还在语言包文件里
            if (gLangs[i].src != 0) {
                Text(g, gLangs[i].src == 1 ? L"已在配置" : L"语言包",
                     cx + W - 18 - 96, y + 29, 96, 16, 9, gLangs[i].src == 1 ? KDIM : KCY,
                     false, StringAlignmentNear);
            }
            if (cur) {
                // 勾是符号不用翻，只有「当前」两个字要跟语言走
                std::wstring curLbl = L"\u2713 " + Tr(L"当前");
                Text(g, curLbl, cx + W - 18 - 96, y + 9, 96, 20, 11, KCY, true, StringAlignmentCenter);
            }
            HitAdd(gHitModal, L"lang:" + gLangs[i].code, b);
            y += rowH + gap;
        }
        RectF cb = R(cx + W - 18 - 92, cy + Hh - 42, 92, 30);
        RoundRect(g, cb, 6, KBTNBG2, true, KLINE2, 1.0f);
        Text(g, L"关闭", cb.X / S, cb.Y / S + 6, cb.Width / S, 20, 11, KDIM, false, StringAlignmentCenter);
        HitAdd(gHitModal, L"mClose", cb);
        // 导入入口：不用非得把文件塞进 lang 目录，随便放哪儿选一下就行
        RectF ib = R(cx + W - 18 - 92 - 10 - 132, cy + Hh - 42, 132, 30);
        RoundRect(g, ib, 6, KBTNBG2, true, KLINE2, 1.0f);
        Text(g, L"导入语言包…", ib.X / S, ib.Y / S + 6, ib.Width / S, 20, 11, KCY, true, StringAlignmentCenter);
        HitAdd(gHitModal, L"langImp", ib);
        return;
    }

    if (ui.modal == M_DOC) {
        float W = 760, Hh = 600;
        if (Hh > Hl - 36) Hh = Hl - 36;
        float cx = (Wl - W) / 2, cy = (Hl - Hh) / 2;
        RectF rc = R(cx, cy, W, Hh);
        ModalCard(g, rc, DocTitleOf(ui.docKind), DocSubOf(ui.docKind));
        float px = cx + 22, py = cy + 64;
        float pw = W - 44 - 14;          // 右侧留 14 给滚动条
        float ph = Hh - 64 - 56;
        RectF area = R(px, py, pw, ph);
        float total = DrawDocBody(g, area, ui.docKind, ui.docScroll);
        float maxS = total - ph;
        if (maxS < 0) maxS = 0;
        // 滚动条：只在真的放不下时出现
        if (maxS > 0.5f) {
            float tx = px + pw + 6, tw = 6;
            RoundRect(g, R(tx, py, tw, ph), 3, KLINE2, true, KLINE2, 1.0f);
            float sh = ph * (ph / total);
            if (sh < 26) sh = 26;
            float sy = py + (ph - sh) * (ui.docScroll / maxS);
            RoundRect(g, R(tx, sy, tw, sh), 3, C(96, 158, 176), true, C(96, 158, 176), 1.0f);
        }
        // 上下还有内容时，用卡片底色渐隐出一道边（不是硬黑条，跟卡片融在一起）
        if (ui.docScroll > 0.5f) {
            LinearGradientBrush gb(PointF(area.X, area.Y), PointF(area.X, area.Y + 22 * S),
                                   KCARD, Color(0, 18, 28, 44));
            g.FillRectangle(&gb, RectF(area.X, area.Y, area.Width, 22 * S));
        }
        if (ui.docScroll < maxS - 0.5f) {
            float fy = area.Y + area.Height - 22 * S;
            LinearGradientBrush gb(PointF(area.X, fy), PointF(area.X, fy + 22 * S),
                                   Color(0, 18, 28, 44), KCARD);
            g.FillRectangle(&gb, RectF(area.X, fy, area.Width, 22 * S));
        }
        float by = cy + Hh - 42;
        const wchar_t* bid[3] = { L"docTop", L"docUp", L"docDown" };
        const wchar_t* bt[3] = { L"回到顶部", L"上翻", L"下翻" };
        float bwid[3] = { 96, 76, 76 };
        float bxx = cx + 22;
        for (int k = 0; k < 3; k++) {
            RectF b = R(bxx, by, bwid[k], 30);
            RoundRect(g, b, 6, KBTNBG2, true, KLINE2, 1.0f);
            Text(g, bt[k], b.X / S, b.Y / S + 6, b.Width / S, 20, 11, KDIM, false, StringAlignmentCenter);
            HitAdd(gHitModal, bid[k], b);
            bxx += bwid[k] + 8;
        }
        Text(g, L"滚轮也能翻", cx + 290, by + 8, 160, 18, 10, KDIM2);
        // 从启动免责弹层点进来读全文：滚到最底，这颗才从「关闭」变成「我已读完」
        bool readGate = (ui.docKind == 2 && ui.docBack == 1);
        bool atBottom = (maxS <= 0.5f) || (ui.docScroll >= maxS - 0.5f);
        bool lit = readGate && atBottom;
        RectF cb = R(cx + W - 22 - 92, by, 92, 30);
        RoundRect(g, cb, 6, lit ? KBTNBG : KBTNBG2, true, lit ? KCY : KLINE2, 1.0f);
        Text(g, lit ? L"我已读完" : L"关闭", cb.X / S, cb.Y / S + 6, cb.Width / S, 20, 11,
             lit ? KCY : KDIM, lit, StringAlignmentCenter);
        HitAdd(gHitModal, L"mClose", cb);
        if (readGate && !atBottom)
            Text(g, L"往下滚到最底部，才能确认已读", cx + 460, by + 8, 200, 18, 9.5, KDIM2);
        return;
    }

    if (ui.modal == M_DEV) {
        int n = (int)ui.devs.size();
        const int showMax = 10;
        int show = n > showMax ? showMax : n;
        if (ui.devTop > n - show) ui.devTop = n - show;
        if (ui.devTop < 0) ui.devTop = 0;
        int first = ui.devTop;
        float rowsH = show * 34;
        float W = 570, Hh = 108 + rowsH + 26;
        RectF rc = R((Wl - W) / 2, 140, W, Hh);
        ModalCard(g, rc, L"选要桥接的声卡", L"全机扫描。右边是它最多能做到几声道；点一下切到 7.1 就用它。停用的卡先右键启用，真切过的会记住");
        float x = (Wl - W) / 2 + 16, y = 140 + 68;
        if (n == 0) {
            TextW(g, L"一个播放端点都没枚举到。检查声卡是否被禁用、Nahimic 服务是否在跑。", x, y, W - 32, 40, 11, KWARN);
        }
        for (int i = first; i < n && i < first + show; i++) {
            const DevItem& d = ui.devs[i];
            bool usable = (d.state == 1);
            RectF rr = R(x, y, W - 32, 30);
            bool selRow = (i == ui.devSel);
            RoundRect(g, rr, 6, selRow ? KCARD2 : KBTNBG2, true, selRow ? KCY : KLINE2, 1.0f);
            float rowW = W - 32;
            float rtW = 236;
            const float TAGW = 60;                 // 三个标签统一宽度，别按字数变
            float tagW = (usable ? 0 : TAGW) + (d.builtin ? TAGW : 0);
            float namW = rowW - 12 - 8 - rtW - 10 - tagW;
            Text(g, EllipText(g, d.name, 10.5f, namW), x + 10, y + 7, namW, 17, 10.5f,
                 selRow ? KTX : (usable ? C(200, 212, 228) : KDIM2));
            float bx = x + 10 + namW + 6;
            if (d.builtin) {
                Badge(g, bx, y + 7, L"原生", KCY, KBTNBG2, 9.f, TAGW);
                bx += TAGW;
            }
            if (!usable) {
                Badge(g, bx, y + 7, d.state == 2 ? L"已停用" : L"没插上", KDIM, KBTNBG2, 9.f, TAGW);
            }
            // 右边这串：说清楚"现在几声道 / 最多几声道"，用户一眼能看出它够不够桥接用
            std::wstring tail;
            Gdiplus::Color tailC = KDIM2;
            if (!usable) {
                // 停用的卡也把它"最高能到几声道"写出来（靠之前量到的值），不然没法判断要不要启用
                if (d.state == 2) {
                    if (d.maxCh > 0) {
                        // 停着的时候量不到，这数是它上次在用时量到的，说清楚免得被当成实时值
                        tail = Fmt(L"上次测到 %s · 右键启用", ChName(d.maxCh).c_str());
                        tailC = (d.maxCh >= 8) ? KWARN : KDIM;
                    } else if (d.declCh > 0) {
                        // 没量过：问驱动它"声明"到几声道。声明只是上限、还可能虚高，必须标"未验证"
                        tail = Fmt(L"最多 %s（未验证）· 右键启用", ChName(d.declCh).c_str());
                        tailC = (d.declCh >= 8) ? KWARN : KDIM;
                    } else if (d.savCh > 0) {
                        // 我们没量过它，但系统里存着它上次的声道格式 —— 也照实说，别留空
                        tail = Fmt(L"系统里存的 %s · 右键启用", ChName(d.savCh).c_str());
                        tailC = (d.savCh >= 8) ? KWARN : KDIM;
                    } else {
                        tail = L"上限未知 · 右键启用";
                    }
                } else {
                    tail = L"—";
                }
            } else if (d.ch >= 8) {
                tail = L"7.1 ✓"; tailC = KCY;
            } else if (d.maxCh > d.ch) {
                tail = Fmt(L"现在 %s · 最高 %s", ChName(d.ch).c_str(), ChName(d.maxCh).c_str());
                tailC = (d.maxCh >= 8) ? KWARN : KDIM;
            } else {
                tail = Fmt(L"现在 %s", ChName(d.ch).c_str());
            }
            Text(g, tail, x + rowW - 12 - rtW, y + 7, rtW, 17, 9.5f, tailC, false, StringAlignmentFar);
            HitAdd(gHitModal, L"dev:" + std::to_wstring(i), rr);
            y += 34;
        }
        // 还有更多就画两行小字提示（滚轮翻）
        if (n > show) {
            Text(g, Fmt(L"共 %d 张，滚一格翻一张（第 %d–%d）", n, first + 1, first + show),
                 x, y + 2, W - 32, 16, 9.f, KDIM2, false, StringAlignmentNear);
        } else {
            Text(g, L"点一下＝就用它并切到 7.1（只对正在用的卡）；右键点一行＝启用 / 选声道 / 停用", x, y + 2, W - 32, 16,
                 9.f, KDIM2, false, StringAlignmentNear);
        }
        float cy = 140 + Hh - 46;
        RectF cb = R((Wl - W) / 2 + W - 110, cy, 92, 30);
        RoundRect(g, cb, 6, KBTNBG2, true, KLINE2, 1.0f);
        Text(g, L"关闭", cb.X / S, cb.Y / S + 6, cb.Width / S, 20, 11, KCY, false, StringAlignmentCenter);
        HitAdd(gHitModal, L"mClose", cb);
        return;
    }

    if (ui.modal == M_PROC) {
        int n = (int)gRuns.size();
        float rowH = 42;
        int show = n > 9 ? 9 : n;
        if (ui.procTop > n - show) ui.procTop = n - show;
        if (ui.procTop < 0) ui.procTop = 0;
        int first = ui.procTop;
        float rowsH = show * rowH;
        float W = 660, Hh = 92 + rowsH + 30;
        RectF rc = R((Wl - W) / 2, 130, W, Hh);
        ModalCard(g, rc, ui.procFor ? L"补登：挑它现在跑到哪儿了" : L"抓运行中的程序",
                  ui.procFor ? Fmt(L"挑那条许可证对应的程序（要 %s）。挑完直接补登记 + 准许 + 重启一次服务", ui.repExe.c_str())
                             : L"这台机器上现在跑着的程序都在这里：开着窗口的排前面，挂在托盘的、后台的跟在后面");
        float x = (Wl - W) / 2 + 16, y = 130 + 70;
        if (n == 0) {
            TextW(g, L"一个能列的程序都没有。游戏没开？先把游戏进到画面再来。",
                  x, y + 6, W - 32, 44, 11, KWARN);
        }
        for (int i = first; i < n && i < first + show; i++) {
            const RunApp& a = gRuns[i];
            RectF rr = R(x, y, W - 32, rowH - 6);
            RoundRect(g, rr, 6, KBTNBG2, true, KLINE2, 1.0f);
            Text(g, a.exe, x + 10, y + 4, W - 250, 17, 11, KTX, true);
            std::wstring tail = a.size ? Fmt(L"%.1f MB", (double)a.size / 1048576.0) : L"";
            if (tail.empty()) tail = L"—";
            Text(g, tail, x + W - 176, y + 4, 74, 17, 10, KDIM, false, StringAlignmentFar);
            if (a.inDat) Badge(g, x + W - 96, y + 4, L"许可证里有", KCY, KSTBG, 9.f, 0, 88);
            else if (!a.win) Badge(g, x + W - 96, y + 4, L"托盘/后台", KDIM, KBTNBG2, 9.f, 0, 88);
            Text(g, a.path.empty() ? L"读不到完整路径 —— 换成管理员权限的 NHMToolbox.exe 再抓" : a.path,
                 x + 10, y + 22, W - 44, 14, 8.5f, a.path.empty() ? KWARN : KDIM2, false,
                 StringAlignmentNear, MONO);
            if (!a.path.empty()) HitAdd(gHitModal, L"run:" + std::to_wstring(i), rr);
            y += rowH;
        }
        float by = 130 + Hh - 44;
        if (n > show)
            Text(g, Fmt(L"共 %d 个 · 滚轮翻（现在看第 %d–%d 个）", n, first + 1, first + show),
                 x, by + 8, W - 210, 16, 9.5f, KDIM2);
        RectF c1 = R((Wl - W) / 2 + W - 96, by, 80, 30);
        RoundRect(g, c1, 6, KBTNBG2, true, KLINE2, 1.0f);
        Text(g, L"关闭", c1.X / S, c1.Y / S + 6, c1.Width / S, 20, 11, KDIM, false, StringAlignmentCenter);
        HitAdd(gHitModal, L"mClose", c1);
        RectF c2 = R((Wl - W) / 2 + W - 96 - 92, by, 84, 30);
        RoundRect(g, c2, 6, KBTNBG2, true, KLINE2, 1.0f);
        Text(g, L"刷新", c2.X / S, c2.Y / S + 6, c2.Width / S, 20, 11, KDIM, false, StringAlignmentCenter);
        HitAdd(gHitModal, L"procRefresh", c2);
        return;
    }

    if (ui.modal == M_ARPICK) {
        int n = ui.arRuns ? (int)gRuns.size() : (int)gArItems.size();
        float rowH = 44;
        int show = n > 8 ? 8 : n;
        if (ui.arTop > n - show) ui.arTop = n - show;
        if (ui.arTop < 0) ui.arTop = 0;
        int first = ui.arTop;
        float rowsH = show * rowH;
        if (show == 0) rowsH = 46;
        float W = 660, Hh = 96 + rowsH + 30;
        RectF rc = R((Wl - W) / 2, 130, W, Hh);
        ModalCard(g, rc, ui.arRuns ? L"从运行中的程序里挑" : L"让哪个游戏走桥接",
                  ui.arRuns ? L"列的是现在开着的程序（含托盘的）。挑完只给它单独指定，别的照旧"
                            : L"只给它单独指定。名单就是登记册里的游戏；它现在得出声，设置才生效");
        float x = (Wl - W) / 2 + 16, y = 130 + 72;
        std::wstring tgt = AppTarget();
        std::wstring tgtExe = Low(ExeNameOfPath(tgt));
        if (n == 0) {
            TextW(g, ui.arRuns ? L"现在没抓到开着的程序。先把游戏进到画面，再点「刷新」。"
                               : L"登记册里还没有游戏。先在右边登记一个，或者点下面切换成运行中的程序。",
                  x, y + 4, W - 32, 44, 11, KWARN);
        }
        for (int i = first; i < n && i < first + show; i++) {
            RectF rr = R(x, y, W - 32, rowH - 6);
            RoundRect(g, rr, 6, KBTNBG2, true, KLINE2, 1.0f);
            if (ui.arRuns) {
                const RunApp& a = gRuns[i];
                Text(g, EllipText(g, ExeNameOfPath(a.path), 11.5f, W - 250), x + 10, y + 4, W - 250, 18,
                     11.5f, KTX, true);
                if (!a.win) Badge(g, x + W - 96, y + 4, L"托盘/后台", KDIM, KBTNBG2, 9.f, 0, 88);
                if (!a.path.empty() && _wcsicmp(a.path.c_str(), tgt.c_str()) == 0)
                    Badge(g, x + W - 162, y + 4, L"已选", KCY, KSTBG, 9.f, 0, 56);
                Text(g, a.path.empty() ? L"读不到完整路径 —— 换成管理员权限的程序再抓" : a.path,
                     x + 10, y + 22, W - 44, 14, 8.5f, a.path.empty() ? KWARN : KDIM2, false,
                     StringAlignmentNear, MONO);
                if (!a.path.empty()) HitAdd(gHitModal, L"arrun:" + std::to_wstring(i), rr);
            }
            else {
                const ArItem& a = gArItems[i];
                bool run = FindPidByExe(a.exe) != 0;
                Text(g, EllipText(g, a.name, 11.5f, W - 250), x + 10, y + 4, W - 250, 18, 11.5f, KTX, true);
                Badge(g, x + W - 96, y + 4, run ? L"就在跑" : L"没在跑",
                      run ? KCY : KDIM, run ? KSTBG : KBTNBG2, 9.f);
                if (!tgtExe.empty() && Low(a.exe) == tgtExe)
                    Badge(g, x + W - 162, y + 4, L"已选", KCY, KSTBG, 9.f, 0, 56);
                DatLine dl;
                std::wstring plat = DatHasExe(a.exe, &dl) ? PlatOf(dl) : std::wstring();
                std::wstring line2 = a.exe;
                if (!plat.empty()) line2 += L"　·　" + plat;
                Text(g, line2, x + 10, y + 22, W - 44, 14, 8.5f, KDIM2, false,
                     StringAlignmentNear, MONO);
                HitAdd(gHitModal, L"arreg:" + std::to_wstring(i), rr);
            }
            y += rowH;
        }
        float by = 130 + Hh - 44;
        if (n > show)
            Text(g, Fmt(L"共 %d 个 · 滚轮翻（现在看第 %d–%d 个）", n, first + 1, first + show),
                 x, by + 8, W - 330, 16, 9.5f, KDIM2);
        RectF c1 = R((Wl - W) / 2 + W - 96, by, 80, 30);
        RoundRect(g, c1, 6, KBTNBG2, true, KLINE2, 1.0f);
        Text(g, L"关闭", c1.X / S, c1.Y / S + 6, c1.Width / S, 20, 11, KDIM, false, StringAlignmentCenter);
        HitAdd(gHitModal, L"mClose", c1);
        RectF c2 = R((Wl - W) / 2 + W - 96 - 92, by, 84, 30);
        RoundRect(g, c2, 6, KBTNBG2, true, KLINE2, 1.0f);
        Text(g, L"刷新", c2.X / S, c2.Y / S + 6, c2.Width / S, 20, 11, KDIM, false, StringAlignmentCenter);
        HitAdd(gHitModal, L"arRefresh", c2);
        RectF c3 = R((Wl - W) / 2 + W - 96 - 92 - 158, by, 150, 30);
        RoundRect(g, c3, 6, KBTNBG2, true, KLINE2, 1.0f);
        Text(g, ui.arRuns ? L"回到游戏名单" : L"从运行中的程序挑", c3.X / S, c3.Y / S + 6,
             c3.Width / S, 20, 11, KDIM, false, StringAlignmentCenter);
        HitAdd(gHitModal, L"arRuns", c3);
        return;
    }

    if (ui.modal == M_REPAIRLOC) {
        float W = 560, Hh = 240;
        RectF rc = R((Wl - W) / 2, 168, W, Hh);
        ModalCard(g, rc, L"没自动找到本体",
                  Fmt(L"许可证这行要的是 %s —— 它现在没在跑，登记册里也没有能用的路径", ui.repExe.c_str()));
        float x = (Wl - W) / 2 + 18, y = 168 + 76;
        TextW(g, L"挑一条路：游戏开着就点「抓运行中的」，一眼能认出谁是谁；没开着就选文件，我再从那个目录里找本体。",
              x, y, W - 36, 48, 10.5f, KDIM);
        float by = 168 + Hh - 46;
        RectF b1 = R((Wl - W) / 2 + 18, by, 132, 30);
        RoundRect(g, b1, 6, KBTNBG2, true, KLINE2, 1.0f);
        Text(g, L"抓运行中的\u2026", b1.X / S, b1.Y / S + 6, b1.Width / S, 20, 11, KCY, false, StringAlignmentCenter);
        HitAdd(gHitModal, L"rlocProc", b1);
        RectF b2 = R((Wl - W) / 2 + 18 + 142, by, 100, 30);
        RoundRect(g, b2, 6, KBTNBG2, true, KLINE2, 1.0f);
        Text(g, L"选文件\u2026", b2.X / S, b2.Y / S + 6, b2.Width / S, 20, 11, KCY, false, StringAlignmentCenter);
        HitAdd(gHitModal, L"rlocFile", b2);
        RectF c1 = R((Wl - W) / 2 + W - 110, by, 92, 30);
        RoundRect(g, c1, 6, KBTNBG2, true, KLINE2, 1.0f);
        Text(g, L"关闭", c1.X / S, c1.Y / S + 6, c1.Width / S, 20, 11, KDIM, false, StringAlignmentCenter);
        HitAdd(gHitModal, L"mClose", c1);
        return;
    }

    if (ui.modal == M_ADD) {
        float W = 580, Hh = 392;
        RectF rc = R((Wl - W) / 2, 150, W, Hh);
        ModalCard(g, rc, L"登记适配新游戏", L"只动这一条：补许可证行 + 建登记 + 重启一次服务");
        float x = (Wl - W) / 2 + 18, y = 150 + 70;

        Text(g, L"目标 exe", x, y, 90, 16, 10, KDIM2);
        RectF p2 = R(x + 90, y - 6, 128, 28);          // 抓运行中放左：游戏开着时这条最准，先看到它
        RoundRect(g, p2, 6, KBTNBG2, true, KLINE2, 1.0f);
        Text(g, L"抓运行中的\u2026", p2.X / S, p2.Y / S + 4, p2.Width / S, 20, 10.5f, KCY, false, StringAlignmentCenter);
        HitAdd(gHitModal, L"mProc", p2);
        RectF pick = R(x + 226, y - 6, 96, 28);
        RoundRect(g, pick, 6, KBTNBG2, true, KLINE2, 1.0f);
        Text(g, L"选文件\u2026", pick.X / S, pick.Y / S + 4, pick.Width / S, 20, 10.5f, KCY, false, StringAlignmentCenter);
        HitAdd(gHitModal, L"mPick", pick);
        Text(g, ui.addPath.empty() ? L"还没选（游戏开着时点左边那个最稳）" : ui.addPath, x, y + 28, W - 36, 18, 10.5f,
             ui.addPath.empty() ? KDIM2 : KTX, false, StringAlignmentNear, MONO);
        Text(g, L"显示名", x, y + 54, 90, 16, 10, KDIM2);
        {
            std::wstring autoN = ui.addPath.empty() ? L"" : DisplayNameOf(NahiExeName(ui.addPath), ui.addName);
            bool custom = !ui.addShow.empty() && ui.addShow != autoN;
            std::wstring shown = custom ? ui.addShow : (ui.addPath.empty() ? L"选完 exe 自动取名" : autoN);
            RectF nf = R(x + 90, y + 50, 260, 24);
            RoundRect(g, nf, 5, KBTNBG2, true, custom ? KCY : KLINE2, 1.0f);
            Text(g, shown, nf.X / S + 10, nf.Y / S + 5, nf.Width / S - 20, 18, 10.5f,
                 custom ? KTX : KDIM2);
            Text(g, L"留空＝自动命名", x + 364, y + 56, 170, 16, 10, KDIM2);
            HitAdd(gHitModal, L"nameEdit", nf);
        }

        if (ui.addSwapped) {
            Text(g, L"你选的是壳/启动器，已换成真正在跑的那个；要改回去点右边", x, y + 78, W - 170, 16, 10, KWARN);
            RectF bk = R(x + W - 150, y + 75, 104, 22);
            RoundRect(g, bk, 5, KBTNBG2, true, KLINE2, 1.0f);
            Text(g, L"改回原选", bk.X / S, bk.Y / S + 4, bk.Width / S, 16, 9.5f, KDIM, false, StringAlignmentCenter);
            HitAdd(gHitModal, L"mAltBack", bk);
        } else if (!ui.addDone) {
            std::wstring hint = ui.addHint.empty()
                ? L"选文件容易点到壳或启动器；游戏开着时用「抓运行中的\u2026」最准" : ui.addHint;
            Text(g, hint, x, y + 78, W - 36, 16, 10, ui.addHint.empty() ? KDIM2 : KTX);
        }

        float sy = y + 106;
        StepRow(g, gHitModal, x, sy + 0,  W - 36, L"① 读许可证", ui.addStep >= 1 ? (ui.addStep > 1 ? 1 : 1) : 0, ui.addStep >= 1 ? L"已读" : L"");
        StepRow(g, gHitModal, x, sy + 24, W - 36, L"② 补许可行", ui.addStep >= 2 ? (ui.addOk || ui.addStep > 2 ? 1 : 2) : 0,
                ui.addStep >= 2 ? (ui.addStep > 2 ? L"已补" : ui.addMsg) : L"");
        StepRow(g, gHitModal, x, sy + 48, W - 36, L"③ 建登记", ui.addStep >= 3 ? (ui.addOk || ui.addStep > 3 ? 1 : 2) : 0, ui.addStep >= 3 ? L"已打开" : L"");
        StepRow(g, gHitModal, x, sy + 72, W - 36, L"④ 重启服务", ui.addStep >= 4 ? (ui.addStep > 4 ? 1 : 2) : 0, ui.addStep >= 4 ? L"" : L"");
        StepRow(g, gHitModal, x, sy + 96, W - 36, L"⑤ 复核", ui.addStep >= 5 ? (ui.addOk ? 1 : 2) : 0,
                ui.addDone ? (ui.addOk ? L"许可证和登记都对上了" : ui.addMsg) : L"");

        if (ui.addDone) {
            TextW(g, ui.addOk ? L"登记完成。开游戏，Nahimic 就能认到它。" : L"没成功 —— 上面标红的那一步是原因，什么都没继续往下做。",
                  x, sy + 126, W - 36, 34, 10.5f, ui.addOk ? KCY : KBAD);
        }

        float by = 150 + Hh - 46;
        RectF c1 = R((Wl - W) / 2 + W - 110, by, 92, 30);
        RoundRect(g, c1, 6, KBTNBG2, true, KLINE2, 1.0f);
        Text(g, L"关闭", c1.X / S, c1.Y / S + 6, c1.Width / S, 20, 11, KDIM, false, StringAlignmentCenter);
        HitAdd(gHitModal, L"mClose", c1);
        RectF c2 = R((Wl - W) / 2 + W - 110 - 108, by, 100, 30);
        RoundRect(g, c2, 6, ui.addPath.empty() || ui.addDone ? KBTNBG2 : KBTNBG,
                  true, ui.addPath.empty() || ui.addDone ? KLINE2 : KCY, 1.0f);
        Text(g, ui.addDone ? L"已完成" : L"开始登记", c2.X / S, c2.Y / S + 6, c2.Width / S, 20, 11,
             ui.addPath.empty() || ui.addDone ? KDIM2 : KCY, true, StringAlignmentCenter);
        if (!ui.addPath.empty() && !ui.addDone) HitAdd(gHitModal, L"mAddGo", c2);
        return;
    }

    if (ui.modal == M_PURE) {
        float W = 600, Hh = 486;
        RectF rc = R((Wl - W) / 2, 118, W, Hh);
        ModalCard(g, rc, L"恢复纯净状态", L"把 Nahimic 的登记层退回到厂商出厂那副样子");
        float x = (Wl - W) / 2 + 18, y = 118 + 62;

        TextW(g, Fmt(L"许可证回到厂商正本（%d 行），清掉我们补的 %d 行；Nahimic 的调音与音效设置一律不动。",
                     NahiFactoryCount(), NahiCustomLineCount()),
              x, y, W - 36, 34, 11, KDIM);

        float ry = y + 40;
        struct Row { std::wstring k, v; Color c; };
        std::vector<Row> rows;
        rows.push_back({ L"许可证现在", Fmt(L"%d 行（正本 %d + 我们补 %d）", (int)gN.lines.size(), NahiFactoryCount(), NahiCustomLineCount()), KTX });
        rows.push_back({ L"登记", Fmt(L"%d 条", (int)gN.entries.size()), KWARN });
        rows.push_back({ L"厂商正本", gN.factoryOk ? L"Archives / A-Volute.Nahimic.zip" + (gN.zipTime.empty() ? L"" : L" · " + gN.zipTime) : L"读不到", gN.factoryOk ? KCY : KBAD });
        rows.push_back({ L"当前是否干净", gN.datEqualsFactory && NahiCustomLineCount() == 0 ? L"已经是纯净状态" : L"不干净", gN.datEqualsFactory && NahiCustomLineCount() == 0 ? KCY : KWARN });
        for (size_t i = 0; i < rows.size(); i++) {
            Text(g, rows[i].k, x, ry, 110, 16, 10.5f, KDIM2);
            Text(g, rows[i].v, x + 112, ry, W - 150, 16, 10.5f, rows[i].c);
            ry += 22;
        }

        RectF ck = R(x, ry + 6, 20, 20);
        RoundRect(g, ck, 4, ui.pureDeep ? KSTBG : C(15, 26, 42), true, ui.pureDeep ? KCY : KLINE2, 1.0f);
        if (ui.pureDeep) Text(g, L"\u2713", ck.X / S + 3, ck.Y / S + 1, 16, 16, 11, KCY);
        Text(g, L"连服务自己写的登记也清掉（更彻底，下次开游戏会重新认一遍）",
             x + 28, ry + 10, W - 66, 16, 10.5f, ui.pureDeep ? KTX : KDIM);
        HitAdd(gHitModal, L"mDeep", R(x, ry + 4, W - 36, 26));

        float sy = ry + 40;
        int st1 = ui.pureStep >= 1 ? (ui.pureOk || ui.pureStep > 1 ? 1 : 2) : 0;
        int st2 = ui.pureStep >= 2 ? (ui.pureOk || ui.pureStep > 2 ? 1 : 2) : (ui.pureDone && !ui.pureOk ? 3 : 0);
        int st3 = ui.pureStep >= 3 ? (ui.pureOk || ui.pureStep > 3 ? 1 : 2) : (ui.pureDone && !ui.pureOk ? 3 : 0);
        int st4 = ui.pureStep >= 4 ? (ui.pureOk ? 1 : 2) : 0;
        StepRow(g, gHitModal, x, sy, W - 36, L"① 停 Nahimic 服务", st1, L"");
        StepRow(g, gHitModal, x, sy + 24, W - 36, L"② 许可证盖回厂商正本", st2, st2 == 2 ? L"正本读不到，整件事停下" : L"");
        StepRow(g, gHitModal, x, sy + 48, W - 36, L"③ 删掉我们补的登记", st3, ui.pureDone ? Fmt(L"删了 %d 条", ui.pureDelCount) : L"");
        StepRow(g, gHitModal, x, sy + 72, W - 36, L"④ 把服务起回来", st4, L"");

        float resY = sy + 102;
        Pen dashline(KLINE, 1.0f);
        g.DrawLine(&dashline, (REAL)(x * S), (REAL)(resY * S), (REAL)((x + W - 36) * S), (REAL)(resY * S));
        if (ui.pureRes.empty()) {
            Text(g, L"恢复结果", x, resY + 8, 120, 16, 10, KDIM2);
        } else {
            float yy = resY + 8;
            for (size_t i = 0; i < ui.pureRes.size() && yy < 118 + Hh - 60; i++) {
                Text(g, ui.pureRes[i], x, yy, W - 36, 16, 10.5f, i == 0 ? (ui.pureOk ? KCY : KBAD) : KDIM);
                yy += 19;
            }
        }

        float by = 118 + Hh - 46;
        RectF c1 = R((Wl - W) / 2 + W - 110, by, 92, 30);
        RoundRect(g, c1, 6, KBTNBG2, true, KLINE2, 1.0f);
        Text(g, L"关闭", c1.X / S, c1.Y / S + 6, c1.Width / S, 20, 11, KDIM, false, StringAlignmentCenter);
        HitAdd(gHitModal, L"mClose", c1);
        RectF c2 = R((Wl - W) / 2 + W - 110 - 120, by, 112, 30);
        RoundRect(g, c2, 6, ui.pureDone ? KBTNBG2 : KBTNBG, true, ui.pureDone ? KLINE2 : KCY, 1.0f);
        Text(g, ui.pureDone ? L"已恢复" : L"开始恢复", c2.X / S, c2.Y / S + 6, c2.Width / S, 20, 11,
             ui.pureDone ? KDIM2 : KCY, true, StringAlignmentCenter);
        if (!ui.pureDone) HitAdd(gHitModal, L"mPureGo", c2);
    }
}

// ---------------------------------------------------------------- 动作
static std::wstring Lwr(const std::wstring& s)
{
    std::wstring r = s;
    for (size_t i = 0; i < r.size(); i++) r[i] = (wchar_t)towlower(r[i]);
    return r;
}

// 列表排序档位：能直接当桥接源的排最前，越不能用的越靠后
// 0 = 已经在 7.1  1 = 在用、能到 7.1  2 = 在用但声道不够  3 = 已停用  4 = 没插上
static int DevRank(const DevItem& d)
{
    if (d.state == 1) {
        if (d.ch >= 8) return 0;
        if (d.maxCh >= 8) return 1;
        return 2;
    }
    if (d.state == 2) return 3;
    return 4;
}

// 每张卡"最高能到几声道"另记在同一个 ini 的 [devmax] 段（键就是端点 ID）：
// 停用的端点驱动不响应、探不出来，只能靠它还在用时量到的那个值，
// 否则界面上就是一片"—"，用户没法判断值不值得启用。
static int DevMaxCached(const std::wstring& id)
{
    if (id.empty()) return 0;
    std::wstring v = CfgGet(L"devmax", id, L"");
    return v.empty() ? 0 : _wtoi(v.c_str());
}
static void DevMaxCacheSave(const std::wstring& id, int mx)
{
    if (id.empty() || mx <= 0) return;
    static std::map<std::wstring, int> known;
    std::map<std::wstring, int>::iterator it = known.find(id);
    if (it != known.end() && it->second == mx) return;
    known[id] = mx;
    CfgSet(L"devmax", id, Fmt(L"%d", mx));
}

static void RefreshDevices()
{    static wchar_t buf[32768];
    buf[0] = 0;
    BridgeListRender(buf, 32768);
    std::wstring keepId;
    if (ui.devSel >= 0 && ui.devSel < (int)ui.devs.size()) keepId = ui.devs[ui.devSel].id;
    ui.devs.clear();
    std::wstring all = buf;
    size_t p = 0;
    std::vector<DevItem> act, other;   // 在用的排前面，停用/未插入的往后靠
    while (p <= all.size()) {
        size_t q = all.find(L'\n', p);
        if (q == std::wstring::npos) q = all.size();
        std::wstring line = all.substr(p, q - p);
        if (q >= all.size()) p = all.size() + 1; else p = q + 1;
        if (line.empty()) continue;
        DevItem d;
        // 名字 \t 声道 \t 采样率 \t 状态 \t ID
        std::vector<std::wstring> f;
        size_t s = 0;
        while (true) {
            size_t t = line.find(L'\t', s);
            if (t == std::wstring::npos) { f.push_back(line.substr(s)); break; }
            f.push_back(line.substr(s, t - s));
            s = t + 1;
        }
        d.name = f[0];
        if (f.size() >= 2) d.ch = _wtoi(f[1].c_str());
        if (f.size() >= 3) d.rate = _wtoi(f[2].c_str());
        if (f.size() >= 4) d.state = _wtoi(f[3].c_str());
        if (f.size() >= 5) d.id = f[4];
        if (f.size() >= 6) d.maxCh = _wtoi(f[5].c_str());
        if (f.size() >= 7) d.builtin = _wtoi(f[6].c_str());
        // 停用的卡探不出来上限（驱动不响应），就用之前它在用时记下的值 —— 不然用户看不到
        // 这张卡"最高能到几声道"，也没法决定要不要把它启用
        if (d.maxCh > 0) DevMaxCacheSave(d.id, d.maxCh);
        else if (!d.id.empty()) { int c = DevMaxCached(d.id); if (c > 0) d.maxCh = c; }
        // 停用/拔掉的卡问不到上限，但系统里存着它上次的声道格式，这个值不靠我们缓存
        if (d.state != 1 && !d.id.empty()) d.savCh = BridgeEndpointSavedChannels(d.id.c_str());
        // 连缓存都没有的停用卡：问驱动它"声明"到几声道（KS 过滤器，不激活端点）。
        // 这只是上限、可能虚高，界面必须写"未验证"；等它被启用、真切过一次，就改用缓存里的真值
        if (d.state != 1 && d.maxCh <= 0 && !d.id.empty())
            d.declCh = BridgeDeclaredMaxChannels(d.id.c_str());
        ui.devs.push_back(d);
    }
    std::stable_sort(ui.devs.begin(), ui.devs.end(),
                     [](const DevItem& a, const DevItem& b) { return DevRank(a) < DevRank(b); });
    // 选中的卡先按 ID 找回（列表会重排），找不回来才重新挑
    int keep = -1;
    if (!keepId.empty()) {
        for (size_t i = 0; i < ui.devs.size(); i++)
            if (ui.devs[i].id == keepId) { keep = (int)i; break; }
    }
    if (keep >= 0 && ui.devs[keep].state != 1) keep = -1;   // 选中的那张被停了/拔了，就别亮着它
    ui.devSel = keep;
    if (ui.devSel < 0) {
        int best = -1;
        for (size_t i = 0; i < ui.devs.size(); i++)
            if (ui.devs[i].state == 1 && ui.devs[i].ch >= 8) { best = (int)i; break; }
        if (best < 0)
            for (size_t i = 0; i < ui.devs.size(); i++)
                if (ui.devs[i].state == 1 && ui.devs[i].maxCh >= 8) { best = (int)i; break; }
        if (best < 0)
            for (size_t i = 0; i < ui.devs.size(); i++)
                if (ui.devs[i].state == 1) { best = (int)i; break; }
        ui.devSel = best;   // 一张能用的都没有就留 -1，界面上不会有一行亮着像"已选中"
    }
}

// 声卡列表的指纹：外部（系统声音设置里）启停一张卡，指纹就会变
static unsigned long long DevSigAll()
{
    unsigned long long h = 1469598103934665603ULL;
    for (size_t i = 0; i < ui.devs.size(); i++) {
        const DevItem& d = ui.devs[i];
        for (size_t k = 0; k < d.id.size(); k++) h = (h ^ (unsigned long long)d.id[k]) * 1099511628211ULL;
        h = (h ^ (unsigned long long)(d.ch * 131 + d.maxCh * 17 + d.state * 7 + d.builtin * 3)) *
            1099511628211ULL;
    }
    return h;
}

// 只把某一张卡现在的状态/声道数重新读一遍（切完声道后刷新那一行，不打乱列表顺序）
static void RefreshOneDevice(int i)
{
    if (i < 0 || i >= (int)ui.devs.size()) return;
    int ch = BridgeDeviceChannels(ui.devs[i].id.c_str());
    if (ch > 0) ui.devs[i].ch = ch;
    int mx = BridgeMaxChannels(ui.devs[i].id.c_str());
    if (mx > 0) ui.devs[i].maxCh = mx;
}

// 声道档位在菜单里的叫法（跟系统「扬声器配置」那张表一致）
static std::wstring DevChLabel(int ch)
{
    return Tr(ch == 1 ? L"单声道" : ch == 2 ? L"立体声" : ch == 4 ? L"四声道"
              : ch == 6 ? L"5.1 环绕" : L"7.1 环绕");   // 菜单是系统弹的，不经过绘制出口，得自己查
}

// 这张卡到底能不能切单声道：问系统问不出来 —— 物理卡 IsFormatSupported 说"可以"，
// 真去设格式却回 ERROR_NOT_SUPPORTED。唯一的真答案是真切一次看落不落得下。
// 所以每张卡第一次打开菜单时试切一次（立刻切回原声道）并记住结果，
// 之后一律读缓存，不再动它的格式；桥接正在跑的时候一概不试，免得把正在播的声音打断。
static int DevMonoVerdict(const DevItem& d)
{
    if (d.id.empty()) return -1;
    std::wstring v = CfgGet(L"devmono", d.id, L"");
    if (v == L"1") return 1;
    if (v == L"0") return -1;
    if (d.state != 1 || BridgeIsRunning()) return -1;
    if (d.ch == 1) return 1;
    int old = d.ch > 0 ? d.ch : 2;
    int rc = BridgeForceChannels(d.id.c_str(), 1);
    bool ok = (rc == 0) && BridgeDeviceChannels(d.id.c_str()) == 1;
    BridgeForceChannels(d.id.c_str(), old);           // 试完立刻切回去
    CfgSet(L"devmono", d.id, ok ? L"1" : L"0");
    return ok ? 1 : -1;
}

// 这张卡在菜单里该出现哪几档声道：只给它真能做到的，做不到的干脆不列。
// 上面几档按实际能到的"最高能到几声道"取梯子；单声道这一档单独判定（见上）。
static int DevChOptions(const DevItem& d, int out[5])
{
    static const int ladder[5] = { 1, 2, 4, 6, 8 };
    int top = d.maxCh > 0 ? d.maxCh : (d.ch > 0 ? d.ch : 2);
    int n = 0;
    if (DevMonoVerdict(d) == 1) out[n++] = 1;
    for (int k = 0; k < 5; k++) {
        int ch = ladder[k];
        if (ch == 1) continue;
        if (ch <= top) out[n++] = ch;
    }
    if (n == 0) out[n++] = (d.ch > 0 ? d.ch : 2);
    return n;
}

// 右键某张卡：弹系统菜单，选声道配置或停用/启用（跟「扬声器安装程序」那张表一个叫法）
static void DevContextMenu(int i)
{
    if (i < 0 || i >= (int)ui.devs.size()) return;
    DevItem d = ui.devs[i];
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING | MF_GRAYED, 0, d.name.c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    if (d.state == 1) {
        // 只列这张卡真有把握做到的档，不做"灰着但能点"的样子货
        int opts[5] = { 0 };
        int n = DevChOptions(d, opts);
        for (int k = 0; k < n; k++) {
            UINT f = MF_STRING;
            if (d.ch == opts[k]) f |= MF_CHECKED;
            AppendMenuW(m, f, (UINT_PTR)(10 + opts[k]), DevChLabel(opts[k]).c_str());
        }
        // 机器自己那块喇叭不给停用：停掉整机就没声了，也没法再从这个菜单里救回来
        if (!d.builtin) {
            AppendMenuW(m, MF_SEPARATOR, 0, NULL);
            AppendMenuW(m, MF_STRING, 100, Tr(L"停用这张卡").c_str());
        }
    } else if (d.state == 2) {
        AppendMenuW(m, MF_STRING, 200, Tr(L"启用这张卡").c_str());
    } else {
        AppendMenuW(m, MF_STRING | MF_GRAYED, 0, Tr(L"这张现在没插上").c_str());
    }
    POINT pt{};
    GetCursorPos(&pt);
    int cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, gHwnd, NULL);
    DestroyMenu(m);
    if (cmd == 0) return;

    if (cmd == 200) {                        // 启用
        if (BridgeEnableEndpoint(d.id.c_str(), 1) != 0) {
            Toast(L"启用没成功（可能需要管理员权限）");
            Redraw();
            return;
        }
        std::wstring id = d.id;
        for (int t = 0; t < 12; t++) {
            Sleep(250);
            RefreshDevices();
            int k = -1;
            for (size_t q = 0; q < ui.devs.size(); q++)
                if (ui.devs[q].id == id) { k = (int)q; break; }
            if (k >= 0 && ui.devs[k].state == 1) {
                Toast(Fmt(L"「%s」已启用", d.name.c_str()));
                Redraw();
                return;
            }
        }
        Toast(Fmt(L"「%s」已经开启，但系统还没把它放出来，过一会儿再看", d.name.c_str()));
        Redraw();
        return;
    }
    if (cmd == 100) {                        // 停用
        if (d.builtin) {                     // 兜底：菜单里已经不给了，万一走到这儿也不许停
            Toast(L"机器自带的扬声器不能停用");
            Redraw();
            return;
        }
        if (ui.bridgeOn && ui.devSel >= 0 && ui.devSel < (int)ui.devs.size() &&
            ui.devs[ui.devSel].id == d.id) {
            Toast(L"桥接正用着这张卡，先停止桥接再停用它");
            Redraw();
            return;
        }
        if (BridgeEnableEndpoint(d.id.c_str(), 0) != 0) {
            Toast(L"停用没成功（可能需要管理员权限）");
            Redraw();
            return;
        }
        Toast(Fmt(L"已停用「%s」（在这个菜单里能再启用）", d.name.c_str()));
        RefreshDevices();
        Redraw();
        return;
    }
    if (cmd >= 11) {                         // 11/12/14/16/18 = 1/2/4/6/8 声道
        int want = cmd - 10;
        if (ui.bridgeOn && ui.devSel >= 0 && ui.devSel < (int)ui.devs.size() &&
            ui.devs[ui.devSel].id == d.id) {
            Toast(L"桥接正用着这张卡，先停止桥接再改声道");
            Redraw();
            return;
        }
        int rc = BridgeForceChannels(d.id.c_str(), want);
        int now = BridgeDeviceChannels(d.id.c_str());
        if (now == want) {
            RefreshDevices();
            Toast(Fmt(L"「%s」已切成 %s", d.name.c_str(), ChName(want).c_str()));
        } else if (rc == 1) {
            int mx = d.maxCh > 0 ? d.maxCh : (now > 0 ? now : d.ch);
            Toast(Fmt(L"「%s」驱动只到 %s，切不了 %s", d.name.c_str(), ChName(mx).c_str(),
                      ChName(want).c_str()));
        } else {
            Toast(Fmt(L"「%s」这次没切成 %s，驱动没接受", d.name.c_str(), ChName(want).c_str()));
        }
        RefreshDevices();
        Redraw();
        return;
    }
}

// 选一张声卡：能用就直接选；不是 8 声道就先让 Windows 切一次，切得动才选。
// 停用的卡点一下就自动启用（不用点第二下），启用成功后接着试着切 7.1。
// 返回 true = 这张卡可以用（已选中）。
static void RouteRepoint();

static bool PickDevice(int i)
{
    if (i < 0 || i >= (int)ui.devs.size()) return false;
    std::wstring id = ui.devs[i].id;
    std::wstring nm = ui.devs[i].name;
    int st = ui.devs[i].state;

    if (st == 8 || st == 4) {
        Toast(Fmt(L"「%s」现在没插上，插好了再来选", nm.c_str()));
        Redraw();
        return false;
    }
    if (st == 2) {
        // 停用的卡不直接抢：先让用户右键把它启用（启用后系统还要等一会儿才放出来）
        Toast(Fmt(L"「%s」现在是停用的，右键点它、先启用，再挑声道", nm.c_str()));
        Redraw();
        return false;
    }

    DevItem& d = ui.devs[i];
    if (d.ch >= 8) {
        ui.devSel = i;
        Toast(Fmt(L"就用「%s」——它已经是 7.1", d.name.c_str()));
        RouteRepoint();
        return true;
    }
    int rc = BridgeForceChannels(d.id.c_str(), 8);
    int nowCh = BridgeDeviceChannels(d.id.c_str());
    if (rc == 0 && nowCh >= 8) {
        ui.devSel = i;
        RefreshOneDevice(i);
        Toast(Fmt(L"「%s」已切到 7.1，就用它", d.name.c_str()));
        RouteRepoint();
        return true;
    }
    if (rc == 1) {
        int mx = d.maxCh > 0 ? d.maxCh : (nowCh ? nowCh : d.ch);
        Toast(Fmt(L"「%s」最高只到 %s，切不了 7.1，桥接用不了它", d.name.c_str(), ChName(mx).c_str()));
    } else {
        Toast(L"切 7.1 没成功，这张卡这次用不了");
    }
    Redraw();
    return false;
}

static void RefreshAll(bool withService)
{
    NahiRefresh(withService);
    BuildRows();
    if (ui.sel >= (int)gRows.size()) ui.sel = (int)gRows.size() - 1;
    if (ui.sel < 0 && !gRows.empty()) ui.sel = 0;
    BridgeGetStatus(&ui.bs);
    ui.bridgeOn = ui.bs.running != 0;
    gExtSig = NahiTableSig();   // 记下"我们知道的样子"，外面再变才刷新
    FreeCache();   // 登记变了，名册那几行的缓存（含许可标签/删除登记）也要重排
    Redraw();
}

// 普通话完就弹一句：成功/失败，代替常驻 LOG
static void ResultPopup(bool ok, const std::wstring& title, const std::wstring& body)
{
    ui.resOk = ok;
    ui.resTitle = title;
    ui.resBody = body;
    ui.modal = M_RES;
    Redraw();
}

// 准许时如果不知道这份 exe 的真实位置：让用户指一份。
// 文件对话框的过滤器是 \0 分隔的一串，没法整串查表，只能逐段翻再拼起来
static const wchar_t* PickFilter()
{
    static std::wstring s;
    if (s.empty()) {
        std::wstring a = Tr(L"可执行程序 (*.exe)"), b = Tr(L"所有文件 (*.*)");
        s = a + std::wstring(1, L'\0') + L"*.exe" + std::wstring(1, L'\0')
              + b + std::wstring(1, L'\0') + L"*.*" + std::wstring(2, L'\0');
    }
    return s.c_str();
}

// 别拿空路径建登记 —— 服务重启时定位不到会把那条登记删掉，看着就像"点了没反应"。
static std::wstring PickRealPath(const wchar_t* title)
{
    static wchar_t file[MAX_PATH * 2];
    file[0] = 0;
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = gHwnd;
    ofn.lpstrFilter = PickFilter();
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH * 2;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    std::wstring t = Tr(title);
    ofn.lpstrTitle = t.c_str();
    if (!GetOpenFileNameW(&ofn)) return L"";
    std::wstring picked = file;
    std::wstring better, why;
    if (DetectBetter(picked, &better, &why)) picked = better;
    return picked;
}

static std::wstring PickRealPath() { return PickRealPath(L"这份游戏的 exe 在哪？（不是启动器）"); }

// 在一个目录树里按文件名精确找 exe（depth 有上限、条目数有上限，够用又不卡）
static std::wstring SearchExeInTree(const std::wstring& root, const std::wstring& target, int maxDepth)
{
    std::vector<std::pair<std::wstring, int> > dirs;
    dirs.push_back(std::make_pair(root, 0));
    int scanned = 0;
    for (size_t i = 0; i < dirs.size() && i < 3000; i++) {
        std::wstring cur = dirs[i].first;
        int depth = dirs[i].second;
        WIN32_FIND_DATAW fd{};
        HANDLE hf = FindFirstFileW((cur + L"\\*").c_str(), &fd);
        if (hf == INVALID_HANDLE_VALUE) continue;
        do {
            if (++scanned > 20000) { FindClose(hf); return L""; }
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
                if (depth < maxDepth) dirs.push_back(std::make_pair(cur + L"\\" + fd.cFileName, depth + 1));
                continue;
            }
            if (_wcsicmp(fd.cFileName, target.c_str()) == 0) {
                std::wstring hit = cur + L"\\" + fd.cFileName;
                FindClose(hf);
                return hit;
            }
        } while (FindNextFileW(hf, &fd));
        FindClose(hf);
    }
    return L"";
}

// 补登+准许的定位顺序：先看是不是正在跑（最硬），再在用户指的目录里找同名 exe。
// 一律以「许可证里那个 exe 名」为准 —— 这样登记出来必然挂回这条许可证，不会串成另一行。
static std::wstring LocateByLicenseExe(const std::wstring& exe)
{
    ScanRuns();
    for (size_t i = 0; i < gRuns.size(); i++)
        if (_wcsicmp(gRuns[i].exe.c_str(), exe.c_str()) == 0) return gRuns[i].path;
    return L"";
}

// 补登+准许 的后半段：有了本体路径 → 建登记 →（需要时）重启一次服务 → 报结果
static void RepairFinishWithPath(const std::wstring& path)
{
    ui.modal = M_NONE;
    ui.procFor = 0;
    gHitModal.clear();
    std::wstring act;
    std::wstring exe = NahiExeName(path);
    OpResult r = NahiEnsureEntry(ui.repName, exe.empty() ? ui.repExe : exe, path, &act);
    Log(L"登记：" + (r.ok ? act : r.msg));
    if (!r.ok) { ResultPopup(false, L"没补上", r.msg); return; }
    if (ui.repNeedRestart) {
        RefreshAll(true);
        long long ms = 0;
        OpResult r2 = NahiRestartServiceClean(20000, &ms);
        Log(Fmt(L"%s（%lld ms）", r2.msg.c_str(), ms));
        if (!r2.ok) Toast(r2.msg);
    }
    RefreshAll(true);
    ResultPopup(true, ui.repNeedRestart ? L"补登+准许 做完了（服务已重启）" : L"已准许（服务没动）",
                Fmt(L"%s · %s", ui.repName.c_str(), ui.repExe.c_str()));
}

// 补登里「选文件」那条路：让用户选游戏目录里的任意一个文件，再在目录树里找本体
static void RepairLocateByFile()
{
    std::wstring picked = PickRealPath(L"没自动找到 — 选这个游戏目录里的任意一个文件（启动器也行），我来找它的本体");
    if (picked.empty()) { Toast(L"没选文件，这次就停在这儿"); return; }
    Log(L"选到：" + picked);
    std::wstring dir = picked.substr(0, picked.find_last_of(L'\\'));
    std::wstring hit = SearchExeInTree(dir, ui.repExe, 6);
    std::wstring path;
    if (!hit.empty()) { Log(L"在同目录树里找到本体：" + hit); path = hit; }
    else if (_wcsicmp(NahiExeName(picked).c_str(), ui.repExe.c_str()) == 0) path = picked;
    else {
        ui.modal = M_NONE; gHitModal.clear(); Redraw();
        ResultPopup(false, L"跟许可证对不上",
                    Fmt(L"这条许可证写的是 %s，那个目录里没找到它（你选的是 %s）。\n"
                        L"把游戏启动一次再点，或用「抓运行中的\u2026」直接挑。",
                        ui.repExe.c_str(), NahiExeName(picked).c_str()));
        return;
    }
    Toast(Fmt(L"已定位到本体：%s", NahiExeName(path).c_str()));
    RepairFinishWithPath(path);
}

static void DoRepair(int i)
{    if (i < 0 || i >= (int)gRows.size()) return;
    Target t = gRows[i];
    Log(Fmt(L"修复此目标：%s（%s）", t.name.c_str(), t.exe.c_str()));
    bool needRestart = false;
    ui.repName = t.name;
    ui.repExe = t.exe;
    ui.repNeedRestart = false;
    if (t.lineNo == 0) {
        OpResult r = NahiAppendDat(t.name, t.exe);
        Log(L"许可证：" + r.msg);
        if (!r.ok) { ResultPopup(false, L"没修成", r.msg); return; }
        needRestart = true;
    }
    if (!t.reg) {
        // 没有真实路径就先自己找：以「许可证里那个 exe 名」为准，别让用户随手选到启动器
        std::wstring path = t.path;
        if (!FileAlive(path)) {
            path = LocateByLicenseExe(t.exe);
            if (!path.empty()) Log(L"本体正在跑：" + path);
        }
        if (path.empty()) {
            // 没自动找到：给两条路（抓运行中的 / 选文件），不再直接把文件对话框怼给用户
            ui.repNeedRestart = true;
            ui.modal = M_REPAIRLOC;
            Redraw();
            return;
        }
        Toast(Fmt(L"已定位到本体：%s", NahiExeName(path).c_str()));
        ui.repNeedRestart = true;
        RepairFinishWithPath(path);
        return;
    } else if (t.flag == 0) {
        OpResult r = NahiSetFlag(t.idx, 1);
        Log(L"登记：" + r.msg);
        if (!r.ok) { ResultPopup(false, L"没准许成", r.msg); return; }
    }
    RefreshAll(true);
    if (needRestart) {
        long long ms = 0;
        OpResult r = NahiRestartServiceClean(20000, &ms);
        Log(Fmt(L"%s（%lld ms）", r.msg.c_str(), ms));
        if (!r.ok) Toast(r.msg);
        RefreshAll(true);
    }
    ResultPopup(true, needRestart ? L"补登+准许 做完了（服务已重启）" : L"已准许（服务没动）", Fmt(L"%s · %s", t.name.c_str(), t.exe.c_str()));
    return;
}

// 「准许」：只把登记 flag 改 1，不碰许可证、不重启服务。
// 条目 path 指向的文件还在的话，服务重启会原样保留这条，不会刷回 0。
static void DoPass(int i)
{
    if (i < 0 || i >= (int)gRows.size()) return;
    Target t = gRows[i];
    if (!t.reg) return;
    OpResult r = NahiSetFlag(t.idx, 1);
    Log(L"准许：" + r.msg);
    if (r.ok)
        ResultPopup(true, L"已准许",
                    Fmt(L"%s\n登记已经打开了，服务没动。", t.name.c_str()));
    else
        ResultPopup(false, L"没准许成", r.msg);
    RefreshAll(true);
}

static void DoDelLine(int i)
{
    if (i < 0 || i >= (int)gRows.size()) return;
    Target t = gRows[i];
    if (!t.lineNo) return;
    OpResult r = NahiRemoveDatLine(t.lineNo);
    Log(L"删行：" + r.msg);
    if (r.ok) ResultPopup(true, L"许可证这一行删了", L"登记留着没动（红线：删许可证不碰登记）。");
    else ResultPopup(false, L"没删成", r.msg);
    RefreshAll(true);
    return;
}

// 名册行尾的「删除许可证」：只删 dat 那行（我们补的才行），登记不动
// 注意：行里带的是 0 基下标（it.line = gN.lines 的下标），NahiRemoveDatLine 要的是 1 基行号，
//       这里必须 +1 —— 少这一步就会删到上面那一行。
static void DoDelLineByLine(int lineIdx)
{
    if (lineIdx < 0) return;
    OpResult r = NahiRemoveDatLine(lineIdx + 1);
    Log(L"删行：" + r.msg);
    if (r.ok) ResultPopup(true, L"许可证这一行删了", r.msg);
    else ResultPopup(false, L"没删成", r.msg);
    RefreshAll(true);
}

// 登记册里的「补许可证」：登记还在、但许可证那行被删了 —— 把行补回去，再重启一次服务
// （dat 只在服务启动时读，不重启等于没补）
static void DoAddLicense(int i)
{
    if (i < 0 || i >= (int)gRows.size()) return;
    Target t = gRows[i];
    std::wstring exe = t.exe.empty() ? NahiExeName(t.path) : t.exe;
    // dat 的 name 列写英文游戏名；名字里有中文就退回 exe 主干，别往册子里塞中文
    std::wstring nm = NiceName(t.name);
    bool ascii = !nm.empty();
    for (size_t k = 0; k < nm.size(); k++) if (nm[k] > 0x7F) { ascii = false; break; }
    if (!ascii) nm = NiceName(exe);
    OpResult r = NahiAppendDat(nm, exe);
    Log(L"补许可证：" + r.msg);
    if (!r.ok) { ResultPopup(false, L"没补上", r.msg); return; }
    long long ms = 0;
    OpResult r2 = NahiRestartServiceClean(20000, &ms);
    Log(r2.msg);
    if (!r2.ok) Toast(r2.msg);
    RefreshAll(true);
    ResultPopup(true, L"许可证补上了", exe);
}

// 登记册那颗「删除」：删什么由许可来源决定
//   手工许可 → 只删登记（许可证是原厂的，红线：不碰）
//   （OvO）许可 → 删我们补的许可证行 + 删登记，把干过的事收干净
//   原厂许可 → 按钮根本不给（防呆），走到这儿也只是兜底拒绝
static void DoDelBoth(int i)
{
    if (i < 0 || i >= (int)gRows.size()) return;
    Target t = gRows[i];
    if (t.cat == 0) {
        ResultPopup(false, L"原厂许可不给删", L"这行是厂商自带的，删了下次扫库还会回来。");
        return;
    }
    bool okAll = true;
    std::wstring what;
    if (t.reg) {
        OpResult r = NahiDeleteEntry(t.idx);
        Log(L"删登记：" + r.msg);
        if (!r.ok) okAll = false;
        what += r.ok ? L"登记删了" : Fmt(L"登记没删成：%s", r.msg.c_str());
    }
    if (t.lineNo && t.custom) {
        OpResult r2 = NahiRemoveDatLine(t.lineNo);
        Log(L"删行：" + r2.msg);
        if (!r2.ok) okAll = false;
        if (!what.empty()) what += L"\n";
        what += r2.ok ? L"许可证删了" : Fmt(L"许可证没删成：%s", r2.msg.c_str());
    }
    if (what.empty()) what = L"这条本来就没东西可删。";
    ResultPopup(okAll, okAll ? L"删除成功" : L"没删干净", okAll ? L"" : what);
    RefreshAll(true);
}

static void DoDelEntry(int i)
{
    if (i < 0 || i >= (int)gRows.size()) return;
    Target t = gRows[i];
    if (!t.reg) return;
    OpResult r = NahiDeleteEntry(t.idx);
    Log(L"删登记：" + r.msg);
    if (r.ok) ResultPopup(true, L"登记删了", t.exe);
    else ResultPopup(false, L"没删成", r.msg);
    RefreshAll(true);
    return;
}

// 名册行内「还原」：只收回我们给这行建的那条条目，不动 dat、不重启
static void DoRestore(int line)
{
    if (line < 0 || line >= (int)gN.lines.size()) return;
    const DatLine& l = gN.lines[line];
    const EntryRow* e = FindEntryByExe(l.exe);
    if (!e) { Toast(L"这行本来就没有登记"); Redraw(); return; }
    int idx = e->idx;
    OpResult r = NahiDeleteEntry(idx);
    Log(L"还原：" + r.msg);
    if (r.ok) ResultPopup(true, L"登记删了", l.exe);
    else ResultPopup(false, L"没删掉", r.msg);
    RefreshAll(true);
    return;
}

// ---------------------------------------------------------------- 声音去向：全部走桥接
// ini [route]：mode=off|all；p0/p1/p2 = 进档前三个角色各自的默认端点 ID
static std::wstring RouteMode()
{
    std::wstring m = CfgGet(L"route", L"mode", L"off");
    return m.empty() ? std::wstring(L"off") : m;
}

static std::wstring RouteSourceId()
{
    if (ui.devSel < 0 || ui.devSel >= (int)ui.devs.size()) return L"";
    return ui.devs[ui.devSel].id;
}

// ---------------------------------------------------------------- 声音去向：只让选中的程序走
// ini [approute]：target=exe 完整路径；armed=1 表示"可能给它设过定向，还没撤干净"
static std::wstring AppTarget()
{
    return CfgGet(L"approute", L"target", L"");
}

static std::wstring ExeNameOfPath(const std::wstring& p)
{
    size_t b = p.find_last_of(L"\\/");
    return b == std::wstring::npos ? p : p.substr(b + 1);
}

static bool AppArmed()
{
    return CfgGet(L"approute", L"armed", L"0") == L"1";
}

static void AppSetArmed(bool on)
{
    CfgSet(L"approute", L"armed", on ? L"1" : L"0");
}

// 按 exe 名找现在跑着的进程（同一个 exe 只取第一个）
static unsigned FindPidByExe(const std::wstring& exe)
{
    if (exe.empty()) return 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    unsigned found = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, exe.c_str()) == 0) { found = pe.th32ProcessID; break; }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

// 给它设定向：0=设好，1=它没在出声，-4=它没在跑，-2=还没选源卡，2=系统拒绝
static int AppApplyOne()
{
    std::wstring tgt = AppTarget();
    if (tgt.empty()) return -3;
    std::wstring src = RouteSourceId();
    if (src.empty()) return -2;
    unsigned pid = FindPidByExe(ExeNameOfPath(tgt));
    if (!pid) return -4;
    int rc = BridgeAppRouteSet(pid, src.c_str());
    AppSetArmed(true);                     // 设没设上都记着，等它出声再补
    gAppRc = (rc == 0) ? 0 : (rc == 1 ? 1 : 2);
    return rc;
}

// 撤定向：true = 撤干净了（或本来就没有）
static bool AppClearOne()
{
    if (!AppArmed()) return true;
    unsigned pid = FindPidByExe(ExeNameOfPath(AppTarget()));
    if (!pid) return false;                // 没在跑，撤不了，留到它下次出声
    int rc = BridgeAppRouteClear(pid);
    if (rc == 0 || rc == 1) { AppSetArmed(false); gAppRc = -1; return true; }
    return false;
}

// 挑人名单：登记册里已经适配过的游戏（同 exe 只留一个），在跑的排前面
static void BuildArList()
{
    gArItems.clear();
    std::set<std::wstring> seen;
    for (size_t i = 0; i < gRows.size(); i++) {
        const Target& t = gRows[i];
        std::wstring exe = t.exe.empty() ? NahiExeName(t.path) : t.exe;
        if (exe.empty()) continue;
        if (Low(exe).rfind(L"nahimic", 0) == 0) continue;    // 音频服务自己的那条不算游戏
        if (!(t.reg && t.flag == 1)) continue;               // 只列"登记册里有、而且已经放行"的
        if (!seen.insert(Low(exe)).second) continue;
        ArItem it;
        it.exe = exe;
        it.path = t.path;
        it.name = DisplayNameOf(exe, t.name);
        gArItems.push_back(it);
    }
    std::stable_sort(gArItems.begin(), gArItems.end(), [](const ArItem& a, const ArItem& b) {
        bool ra = FindPidByExe(a.exe) != 0, rb = FindPidByExe(b.exe) != 0;
        if (ra != rb) return ra;
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });
}

// 「全部走桥接」进档时顺手办的：谁之前被单独指定过输出，把那条定向收回来，
// 否则它永远不跟着默认走（就是"切了全局它却没声"的原因）
static int SweepForeignPins(const std::wstring& src, bool quiet)
{
    if (src.empty()) return 0;
    std::vector<std::wstring> cand;
    std::set<std::wstring> seen;
    for (size_t i = 0; i < gRows.size(); i++) {
        const Target& t = gRows[i];
        std::wstring exe = t.exe.empty() ? NahiExeName(t.path) : t.exe;
        if (exe.empty()) continue;
        if (seen.insert(Low(exe)).second) cand.push_back(exe);
    }
    for (size_t i = 0; i < gRuns.size(); i++)
        if (seen.insert(Low(gRuns[i].exe)).second) cand.push_back(gRuns[i].exe);
    int n = 0;
    std::wstring names;
    for (size_t i = 0; i < cand.size(); i++) {
        unsigned pid = FindPidByExe(cand[i]);
        if (!pid) continue;
        wchar_t b[512] = L"";
        if (BridgeAppRouteGet(pid, b, 512) != 0) continue;     // 本来就没被单独指定过
        if (src == b) continue;                                // 已经在这张卡上
        if (BridgeAppRouteClear(pid) != 0) continue;
        n++;
        if (names.size() < 80) names += (names.empty() ? L"" : L"、") + cand[i];
    }
    if (n) {
        Log(Fmt(L"把 %d 个程序单独指定的输出收回了（%s）", n, names.c_str()));
        if (!quiet) Toast(Fmt(L"已收回 %d 个程序单独指定的输出", n));
    }
    return n;
}

// 进档前把三个角色的默认端点存下来；只在没存过时存，否则会把桥接卡记成"原来"
static void RouteSavePrev()
{
    if (!CfgGet(L"route", L"p0", L"").empty()) return;
    for (int r = 0; r < 3; r++) {
        wchar_t id[512] = L"";
        std::wstring v;
        if (BridgeGetDefaultEndpoint(r, id, 512) == 0 && id[0]) v = id;
        CfgSet(L"route", Fmt(L"p%d", r), v);
    }
}

// 还原：成功一个清一个；全成功才允许把 mode 复写成 off（没还干净的留给下次启动再试）
static bool RouteRestorePrev()
{
    bool ok = true;
    for (int r = 0; r < 3; r++) {
        std::wstring id = CfgGet(L"route", Fmt(L"p%d", r), L"");
        if (id.empty()) continue;                      // 进档时就没读到，不乱动
        wchar_t now[512] = L"";
        if (BridgeSetDefaultOne(id.c_str(), r) == 0 &&
            BridgeGetDefaultEndpoint(r, now, 512) == 0 && id == now)
            CfgSet(L"route", Fmt(L"p%d", r), L"");
        else ok = false;
    }
    return ok;
}

// 三个角色是不是都已经指到这张卡（系统有时候收下请求又自己退回去，必须回读确认）
static bool RouteIsOn(const std::wstring& devId)
{
    if (devId.empty()) return false;
    for (int r = 0; r < 3; r++) {
        wchar_t now[512] = L"";
        if (BridgeGetDefaultEndpoint(r, now, 512) != 0 || devId != now) return false;
    }
    return true;
}

static bool RouteApplyAll(std::wstring* err)
{
    std::wstring src = RouteSourceId();
    if (src.empty()) { if (err) *err = L"还没选源卡：先在下面挑一张。"; return false; }
    RouteSavePrev();
    for (int r = 0; r < 3; r++) {
        if (BridgeSetDefaultOne(src.c_str(), r) != 0) {
            for (int k = 0; k < r; k++) {              // 半路失败：把已经改掉的角色退回去
                std::wstring p = CfgGet(L"route", Fmt(L"p%d", k), L"");
                if (!p.empty()) BridgeSetDefaultOne(p.c_str(), k);
            }
            if (err) *err = L"系统没接受这个默认输出。多半是这张卡刚被停用/拔掉了，换一张源卡再试。";
            return false;
        }
    }
    if (!RouteIsOn(src)) {                             // 收下了又退回去（比如挑了张只能录不能放的卡）
        RouteRestorePrev();
        if (err) *err = L"切过去又被系统退回来了。这张卡多半只能录音、不能放音，换一张源卡。";
        return false;
    }
    CfgSet(L"route", L"mode", L"all");
    return true;
}

// 换了源卡：已经切过去的默认输出要重新指到新卡；定向这一档得重新钉到新卡
static void RouteRepoint()
{
    std::wstring m = RouteMode();
    if (m == L"app") {
        gAppRc = -1;
        int rc = AppApplyOne();
        if (rc != 0 && rc != 1 && rc != -4)
            Toast(L"换了源卡，但没给它重新接上，等它出声再试");
        return;
    }
    if (m != L"all") return;
    std::wstring src = RouteSourceId();
    if (src.empty()) return;
    int bad = 0;
    for (int r = 0; r < 3; r++) if (BridgeSetDefaultOne(src.c_str(), r) != 0) bad++;
    if (bad || !RouteIsOn(src)) Toast(L"换了源卡，但系统没接受新的默认输出，去声音设置里看一眼");
}

static void RouteTurnOff(bool quiet)
{
    std::wstring m = RouteMode();
    if (m == L"off") return;
    if (m == L"app") {
        bool ok = AppClearOne();
        CfgSet(L"route", L"mode", L"off");
        if (!quiet) {
            if (ok) Toast(L"已经让它回到默认声音");
            else Toast(L"它现在没在跑，等它下次出声再把定向撤掉");
        }
        return;
    }
    bool ok = RouteRestorePrev();
    if (ok) CfgSet(L"route", L"mode", L"off");
    if (!quiet) {
        if (ok) Toast(L"声音已切回原来那张卡");
        else Toast(L"有个输出没切回去，下次启动会再试一次");
    }
}

// 启动自检：桥接每次启动都是从零开始，所以 ini 里还写着 all ＝ 上次没正常退出
static void RouteStartupCheck()
{
    std::wstring m = RouteMode();
    if (m == L"off") return;
    if (m == L"app") {                       // 定向还挂在系统里，先撤掉
        bool ok = AppClearOne();
        CfgSet(L"route", L"mode", L"off");
        Log(ok ? L"上次没正常退出：定向已撤" : L"上次没正常退出：定向没撤干净，等它下次出声再撤");
        Toast(ok ? L"上次没正常退出，定向已撤掉" : L"上次没正常退出，等它出声再撤定向");
        return;
    }
    bool ok = RouteRestorePrev();
    if (ok) CfgSet(L"route", L"mode", L"off");
    Log(ok ? L"上次没正常退出：系统默认输出已还原" : L"上次没正常退出：默认输出没还原干净，下次启动再试");
    Toast(ok ? L"上次没正常退出，声音已还原" : L"上次没正常退出，有个输出没还回去");
}

static bool gPoll40 = false;        // 40ms 定时器（id=4）现在是不是"勤快档"
static void SyncPollTimer()
{
    // 40ms 这一拍只在桥接跑着时才有意义（量延迟、看雷达浮层、画浮窗）。
    // 桥接没开时它每拍只查一下提示条到期，降到 500ms 一拍足够：空载唤醒 25 次/秒 → 2 次/秒。
    if (!gHwnd) return;
    bool need = BridgeIsRunning() != 0;
    if (need == gPoll40) return;
    gPoll40 = need;
    SetTimer(gHwnd, 4, need ? 40 : 500, NULL);
}

static bool BridgeStartNow()
{
    if (ui.bridgeOn) return true;
    if (ui.devSel < 0 || ui.devSel >= (int)ui.devs.size()) { Toast(L"先选一张声卡"); Redraw(); return false; }
    std::wstring src = ui.devs[ui.devSel].name;
    Log(Fmt(L"起桥接：源「%s」→ 目标「内置扬声器（Nahimic）」", src.c_str()));
    int rc = BridgeStart(src.c_str(), L"Nahimic");
    Sleep(250);
    BridgeGetStatus(&ui.bs);
    ui.bridgeOn = ui.bs.running != 0;
    if (rc == 0 && ui.bridgeOn) {
        ui.brCollapsed = false;            // 桥一开就把卡片展开：停止按钮不能藏起来
        SyncPollTimer();                   // 40ms 那一拍立刻切到勤快档，第一帧延迟量得准
        Log(L"桥接：" + std::wstring(ui.bs.msg));
        return true;
    }
    Log(Fmt(L"桥接没起来（%d）：%s", rc, ui.bs.msg));
    ResultPopup(false, L"桥接没起来", ui.bs.msg);
    return false;
}

static void BridgeStopNow()
{
    if (!ui.bridgeOn) return;
    BridgeStop();
    Sleep(80);
    BridgeGetStatus(&ui.bs);
    ui.bridgeOn = false;
    if (ui.latOsd) LatOsdPaint();
    SyncPollTimer();                       // 桥停了就回省电档，不用再 40ms 一拍
    Log(L"桥接已停");
}

static void RouteTurnAll()
{
    if (RouteMode() == L"all") { Toast(L"已经在走桥接了"); Redraw(); return; }
    RouteTurnOff(true);                       // 先撤掉别的档，再上这一档
    if (!ui.bridgeOn && !BridgeStartNow()) { Redraw(); return; }
    std::wstring err;
    if (!RouteApplyAll(&err)) { ResultPopup(false, L"默认输出没切过去", err); Redraw(); return; }
    ScanRuns();
    int swept = SweepForeignPins(RouteSourceId(), true);
    if (swept) Toast(Fmt(L"全部走桥接 · 顺手收回 %d 个单独指定", swept));
    else Toast(L"全部声音都走桥接了");
    Redraw();
}

// 进「指定游戏」这一档。还没挑程序就先弹挑人框
static void AppSetTarget(const std::wstring& p)
{
    if (AppArmed() && _wcsicmp(p.c_str(), AppTarget().c_str()) != 0) AppClearOne();  // 换人就先把旧的撤掉
    CfgSet(L"approute", L"target", p);
    gAppRc = -1;
}

static void RouteTurnApp()
{
    if (AppTarget().empty()) {
        BuildArList();
        ui.arTop = 0;
        ui.arRuns = false;
        ui.modal = M_ARPICK;
        Redraw();
        return;
    }
    if (RouteMode() == L"app") { RouteRepoint(); Redraw(); return; }
    RouteTurnOff(true);                       // 全局那一档先撤，别两档叠着
    if (!ui.bridgeOn && !BridgeStartNow()) { Redraw(); return; }
    int rc = AppApplyOne();
    CfgSet(L"route", L"mode", L"app");
    if (rc == 0) Toast(L"只让它走桥接了");
    else if (rc == 1 || rc == -4) Toast(L"它现在没在出声，等它出声就切过去");
    else if (rc == -2) Toast(L"先在上面挑一张源卡");
    else Toast(L"系统没接，等它再出声试一次");
    Redraw();
}

// 每秒补一次：该设的等它出声就设，该撤的等它再出声就撤
static void AppRoutePump()
{
    static int tick = 0;
    tick++;
    std::wstring m = RouteMode();
    if (m == L"app") {
        if (gAppRc == 0) return;
        if (gAppRc == 2 && (tick % 5) != 0) return;    // 没设成别每秒去怼系统
    } else if (!AppArmed()) {
        return;
    }
    unsigned pid = FindPidByExe(ExeNameOfPath(AppTarget()));
    if (!pid) return;
    if (m == L"app") {
        std::wstring src = RouteSourceId();
        if (src.empty()) return;
        int rc = BridgeAppRouteSet(pid, src.c_str());
        AppSetArmed(true);                 // 记着"可能已经设过"，退出时才敢去撤
        if (rc == 0) {
            gAppRc = 0;
            Toast(L"它出声了，已经把它接到桥接上");
            Redraw();
        } else if (rc != 1) {
            gAppRc = 2;
        }
    } else {
        int rc = BridgeAppRouteClear(pid);
        if (rc == 0 || rc == 1) {
            AppSetArmed(false);
            gAppRc = -1;
            Log(L"顺手撤掉一个没撤干净的定向");
        }
    }
}

// 底下那颗按钮：没开 → 按选中的那一档开；开着且选中的就是当前档 → 停；否则换走法（桥不重开）
static void BridgeButton()
{
    std::wstring sel = RouteSel();
    if (ui.bridgeOn) {
        if (sel == RouteMode()) { RouteTurnOff(true); BridgeStopNow(); Toast(L"桥接已停"); Redraw(); return; }
        if (sel == L"all") { RouteTurnAll(); return; }
        if (sel == L"app") {
            if (AppTarget().empty()) gPickThenStart = true;
            RouteTurnApp();
            return;
        }
        RouteTurnOff(false);                 // 换成「手动」：把默认还回去，桥接着跑
        Toast(L"声音回到默认，请手动设置，桥还在跑");
        Redraw();
        return;
    }
    if (sel == L"all") { RouteTurnAll(); return; }
    if (sel == L"app") {
        if (AppTarget().empty()) gPickThenStart = true;
        RouteTurnApp();
        return;
    }
    if (BridgeStartNow()) Toast(L"桥接已开（没动声音去向）");
    Redraw();
}

// 名单/进程里挑完一个：只有这次是从「开始桥接」进来的才立刻接上，否则只记下选择
static void AppPicked()
{
    ui.modal = M_NONE;
    if (gPickThenStart) { gPickThenStart = false; RouteTurnApp(); return; }
    if (ui.bridgeOn && RouteMode() == L"app") { RouteRepoint(); Redraw(); return; }
    gRouteSel = L"app";
    Redraw();
}

static void PickExe()
{
    static wchar_t file[MAX_PATH * 2];
    file[0] = 0;
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = gHwnd;
    ofn.lpstrFilter = PickFilter();
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH * 2;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    std::wstring ttl = Tr(L"选游戏本体的 exe（不是启动器）");
    ofn.lpstrTitle = ttl.c_str();
    if (GetOpenFileNameW(&ofn)) {
        std::wstring picked = file;
        ui.addOrig.clear();
        ui.addSwapped = false;
        ui.addHint.clear();
        std::wstring better, why;
        bool found = DetectBetter(picked, &better, &why);
        if (found && _wcsicmp(better.c_str(), picked.c_str()) != 0) {
            ui.addOrig = picked;
            ui.addSwapped = true;
            UsePath(better);
            Log(L"选中：" + picked);
            Log(Fmt(L"自动换成%s：%s", Tr(why).c_str(), better.c_str()));
        } else {
            UsePath(picked);
            Log(L"选中：" + picked);
            // 不换成别的也得说一句，别让界面看起来像“什么都没发生”。
            // 先看这目录以前跑过谁（启动器现场解到临时目录的那种），没有就说明“就它了”。
            std::wstring dir = picked.substr(0, picked.find_last_of(L'\\'));
            std::wstring hist = HistExeHint(dir);
            if (!hist.empty()) {
                ui.addHint = Fmt(L"此程序可能并非游戏本体：%s 才是运行时真正出声的那个；请用「抓运行中的…」抓它", hist.c_str());
                Log(L"历史提示：" + ui.addHint);
            } else if (found) {
                ui.addHint = L"这棵树里它是最大的 exe，就它了（启动器＝本体的游戏常见）";
                Log(L"自证：" + ui.addHint);
            }
            long long sz = 0;
            HANDLE hf = CreateFileW(picked.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    NULL, OPEN_EXISTING, 0, NULL);
            if (hf != INVALID_HANDLE_VALUE) {
                LARGE_INTEGER li{};
                if (GetFileSizeEx(hf, &li)) sz = li.QuadPart;
                CloseHandle(hf);
            }
            if (sz > 0 && sz < 5 * 1024 * 1024 && !ui.addDone) {
                if (ui.addHint.empty()) ui.addHint = L"此程序可能并非游戏本体（体积很小，像壳）；请在游戏运行时用「抓运行中的…」";
                Log(Fmt(L"提醒：这个 exe 只有 %.1f MB，多半是壳或启动器；游戏开着时用「抓运行中的」", (double)sz / 1048576.0));
            }
        }
        FreeCache();      // 对话框关掉后整窗重排一遍，别留半张旧缓存
        Redraw();
    }
}

static void DoAddRun()
{
    if (ui.addPath.empty() || ui.addDone) return;
    ui.addStep = 0; ui.addDone = false; ui.addOk = false; ui.addMsg.clear();
    std::wstring exe = NahiExeName(ui.addPath);
    // 用户可能在「显示名」里改过名：存进配置，只影响显示；dat 和条目照旧写英文安全名
    {
        std::wstring autoN = DisplayNameOf(exe, ui.addName);
        NsTrim(&ui.addShow);
        if (!ui.addShow.empty() && ui.addShow != autoN) {
            SaveUserName(exe, ui.addShow);
            Log(L"显示名：" + exe + L" → " + ui.addShow);
        } else {
            ui.addShow = autoN;
        }
    }
    Log(L"登记开始：" + ui.addPath);

    // ① 读册子
    NahiRefresh(false);
    ui.addStep = 1;
    Redraw();
    if (!gN.datOk) {
        ui.addOk = false; ui.addMsg = L"读不到许可证（管理员权限？）"; ui.addStep = 5; ui.addDone = true;
        Log(L"登记失败：" + ui.addMsg); Redraw(); return;
    }
    Log(Fmt(L"读许可证：%d 行", (int)gN.lines.size()));

    // ② 补许可行
    OpResult r1 = NahiAppendDat(ui.addName, exe);
    ui.addStep = 2;
    Log(L"许可证：" + r1.msg);
    Redraw();
    if (!r1.ok) { ui.addOk = false; ui.addMsg = r1.msg; ui.addStep = 5; ui.addDone = true; Redraw(); return; }

    // ③ 建条目
    std::wstring act;
    OpResult r2 = NahiEnsureEntry(ui.addName, exe, ui.addPath, &act);
    ui.addStep = 3;
    Log(L"登记：" + (r2.ok ? act : r2.msg));
    Redraw();
    if (!r2.ok) { ui.addOk = false; ui.addMsg = r2.msg; ui.addStep = 5; ui.addDone = true; Redraw(); return; }

    // ④ 重启服务（停服务 + 清上一代守护 + 起服务，收尾保证 3/3，别把红态甩给用户）
    long long ms = 0;
    OpResult r3 = NahiRestartServiceClean(20000, &ms);
    ui.addStep = 4;
    Log(Fmt(L"%s（%lld ms）", r3.msg.c_str(), ms));
    Redraw();
    if (!r3.ok) { ui.addOk = false; ui.addMsg = r3.msg; ui.addStep = 5; ui.addDone = true; Redraw(); return; }

    // ⑤ 复核
    NahiRefresh(true);
    BuildRows();
    DatLine dl; bool hasLine = DatHasExe(exe, &dl);
    const EntryRow* e = FindPassingEntry(exe);
    bool ok = hasLine && e;
    ui.addStep = 5;
    ui.addOk = ok;
    ui.addDone = true;
    ui.addMsg = ok ? L"许可证有行、这条登记已经打开"
                   : (hasLine ? L"许可证有行，但没有一条该 exe 的登记是开着的" : L"许可证没写进去");
    Log(L"复核：" + ui.addMsg);
    RefreshAll(true);
    if (ok)
        ResultPopup(true, L"登记完成", exe);
    else
        ResultPopup(false, L"没登记上", ui.addMsg);
    return;
}

// 拉起 Nahimic 控制台（UWP 应用，走 AppsFolder 的 AUMID），并顺手落到「声音追踪器」那页
static DWORD WINAPI OpenConsoleThread(LPVOID)
{
    OpResult r = NahiOpenSoundTracker();
    Log(L"打开控制台：" + r.msg);
    return 0;
}
static void DoOpenConsole()
{
    // 开之前先体检：控制台连不上守护时打开必定显示「此设备可能不受支持」，
    // 与其让用户看那张报错页，不如在这里拦住并告诉他等几秒 / 点修复。
    NahiHealth h = NahiCheckHealth();
    Log(Fmt(L"打开追踪器：体检 服务%s 守护%d/3 同代%d 守护已活%ds",
            h.svcAlive ? L"在" : L"没在", h.daemonCount, h.sameGen ? 1 : 0, h.ageSec));
    if (!h.svcAlive) { Toast(L"Nahimic 服务没在跑，先点「一键修复」把它拉起来"); return; }
    if (h.daemonCount < 3) {
        Toast(Fmt(L"守护进程缺 %d 个（%d/3），先点「一键修复」补齐再开", 3 - h.daemonCount, h.daemonCount));
        return;
    }
    if (!h.sameGen) { Toast(L"现在挂着的是上一代留下的守护，先点「一键修复」重排一遍"); return; }
    if (h.ageSec >= 0 && h.ageSec < 8) {
        Toast(Fmt(L"服务刚起来 %d 秒，再等 %d 秒它才认控制台", h.ageSec, 8 - h.ageSec));
        return;
    }
    Log(L"打开 Nahimic 控制台（目标页：声音追踪器）");
    Toast(L"正在打开控制台，会直接落到「声音追踪器」那页");
    CreateThread(NULL, 0, OpenConsoleThread, NULL, 0, NULL);
}

// ---- Nahimic 修复：控制台报「设备不受支持」时的急救
// 只做三件事：停服务 → 许可证读不到才用厂商正本补回来 → 起服务。
// 绝不碰放行名单（不刷 flag、不删条目），也不会替用户改系统设置。
// 修复的结果由后台线程填，UI 线程只读（读之前看 gFixDone）
static volatile LONG gFixDone = 0;
static bool gFixKillFail = false;
static bool gFixReady    = false;
static int  gFixDc       = 0;
static bool gFixRestored = false;
static bool gFixDatOk    = true;
static std::wstring gFixKillMsg;

// 停服务（最多等 8 秒）+ 清残留 + 起服务（最多等 10 秒）+ 等就绪（最多 20 秒）全在这一条线程里。
// 这些 Sleep 如果跑在 UI 线程上，点一次修复窗口会白屏 20~28 秒，系统会判定进程无响应，
// 所以整条链放到后台线程里跑。
static DWORD WINAPI FixThread(LPVOID)
{
    OpResult r1 = NahiStopService();
    Log(L"修复①停服务：" + r1.msg);

    OpResult r1b = NahiKillStrayDaemons();
    Log(L"修复①b清残留：" + r1b.msg);
    if (!r1b.ok) {
        gFixKillFail = true;
        gFixKillMsg = r1b.msg;
        gFixDone = 1;
        PostMessageW(gHwnd, WM_FIXDONE, 0, 0);
        return 0;
    }

    bool restored = false;
    if (!gFixDatOk) {
        OpResult r2 = NahiRestoreDatFromFactory();
        restored = r2.ok;
        Log(L"修复②补许可证：" + r2.msg);
    }

    OpResult r3 = NahiStartService();
    Log(L"修复③起服务：" + r3.msg);

    // ④ 最多等 20 秒，直到「服务在跑 + 3/3 守护 + 同代 + 过 8 秒」；中途缺守护才兜底补一次
    bool ready = false;
    int dc = 0;
    for (int i = 0; i < 40; i++) {
        Sleep(500);
        NahiHealth h2 = NahiCheckHealth();
        dc = h2.daemonCount;
        if (h2.ready) { ready = true; break; }
        if (i == 12 && dc < 3) {
            OpResult rs = NahiSpawnDaemons();
            Log(L"修复④兜底补守护：" + rs.msg);
        }
    }
    Log(Fmt(L"修复④等待结果：ready=%d 守护%d/3", ready ? 1 : 0, dc));

    gFixReady = ready;
    gFixDc = dc;
    gFixRestored = restored;
    gFixDone = 1;
    PostMessageW(gHwnd, WM_FIXDONE, 0, 0);
    return 0;
}

static void DoNahiFix()
{
    if (ui.fixBusy) return;
    ui.fixBusy = true;
    RepaintCard();

    // 先体检。正常状态下点修复 = 什么都不做（这条是硬规矩：
    // 没体检就"先停服务再起"，会把好好的控制台干成「此设备可能不受支持」）
    NahiHealth h = NahiCheckHealth();
    Log(Fmt(L"Nahimic 修复：体检 服务%s 守护%d/3 同代%d 守护已活%ds",
            h.svcAlive ? L"在" : L"没在", h.daemonCount, h.sameGen ? 1 : 0, h.ageSec));

    if (h.ready) {
        ui.fixBusy = false;
        ui.fixState = 1;
        HealthRefreshText();
        FreeCache(); Redraw();
        Toast(L"控制台现在是好的，一个字都没动");
        Log(L"修复：体检通过，未做任何改动");
        return;
    }
    if (h.svcAlive && h.daemonCount >= 3 && h.sameGen && h.ageSec >= 0 && h.ageSec < 8) {
        // 刚起来还没到 8 秒：这时候开控制台才容易报不支持，别乱动，等它
        ui.fixBusy = false;
        HealthRefreshText();
        FreeCache(); Redraw();
        Toast(Fmt(L"后台刚起来，再等 %d 秒就绪（这会儿别开控制台）", 8 - (h.ageSec < 0 ? 0 : h.ageSec)));
        Log(L"修复：守护刚起未满 8 秒，只等待不动手");
        return;
    }

    Toast(L"修复中，后台正在补齐（最多 20 秒，界面不卡）");
    Log(L"Nahimic 修复：开始（体检没通过才动手）");
    NahiRefresh(true);
    gFixDatOk = gN.datOk;
    Log(Fmt(L"修复前：许可证%s 正本%s 服务%s", gFixDatOk ? L"能读" : L"读不到",
            gN.factoryOk ? L"在" : L"读不到", NahiSvcStateText().c_str()));

    gFixDone = 0;
    gFixKillFail = false;
    gFixReady = false;
    gFixDc = 0;
    gFixRestored = false;
    gFixKillMsg.clear();
    CreateThread(NULL, 0, FixThread, NULL, 0, NULL);
}

// ---- 注入拦截：正常状态一个字都不动，只有用户点了才拦
// 改名 + 重启服务 = 停止注入；改回原名 + 重启 = 恢复。
// 关掉注入后：雷达、桥接、控制台、声道选项全部照常。
// 切换要停服务/起服务（几秒），所以放后台线程跑，主界面不许卡住。
static volatile LONG gInjTarget = 0;      // 1 = 这次要开拦截，0 = 这次要关拦截
static bool gInjOk = false;
static std::wstring gInjMsg;

static DWORD WINAPI InjToggleThread(LPVOID)
{
    bool block = (gInjTarget != 0);
    OpResult r = NahiSetInjectBlocked(block);
    gInjOk = r.ok;
    gInjMsg = r.msg;
    Log(L"注入拦截结果：" + r.msg);
    DbgLog(L"注入拦截结果：" + r.msg);
    PostMessageW(gHwnd, WM_INJDONE, 0, 0);
    return 0;
}

static void DoNahiInjectToggle()
{
    if (ui.injBusy) return;
    bool block = !ui.injBlocked;
    ui.injBusy = true;
    gInjTarget = block ? 1 : 0;
    gInjOk = false;
    gInjMsg.clear();
    RepaintCard();
    Log(block ? L"注入拦截：开始（开启拦截）" : L"注入拦截：开始（关闭拦截，恢复原厂）");
    DbgLog(block ? L"注入拦截：开始（开启拦截）" : L"注入拦截：开始（关闭拦截，恢复原厂）");
    Toast(block ? L"正在开启拦截：改名两处钩子文件并重启服务，约 10 秒…"
                : L"正在关闭拦截：把钩子文件改回原名并重启服务，约 10 秒…");
    CreateThread(NULL, 0, InjToggleThread, NULL, 0, NULL);
}

static void DoPureRun()
{
    ui.pureStep = 0; ui.pureDone = false; ui.pureOk = false;
    ui.pureRes.clear(); ui.pureDelCount = 0;
    Log(L"恢复纯净状态：开始");

    NahiRefresh(false);
    BuildRows();

    std::set<std::wstring> factoryExe, customExe;
    for (size_t i = 0; i < gN.lines.size(); i++) {
        std::wstring k = Lwr(gN.lines[i].exe);
        if (gN.lines[i].custom) customExe.insert(k); else factoryExe.insert(k);
    }
    std::vector<EntryRow> delList;
    for (size_t i = 0; i < gN.entries.size(); i++) {
        const EntryRow& e = gN.entries[i];
        std::wstring k = Lwr(e.exe);
        if (k.empty()) continue;
        if (k == L"nahimic.exe" || k == L"nahimicservice.exe") continue;   // 厂商自己的不动
        bool inFactory = factoryExe.count(k) > 0;
        if (!inFactory) delList.push_back(e);
        else if (ui.pureDeep) delList.push_back(e);
    }

    // ① 停服务
    OpResult r1 = NahiStopService();
    ui.pureStep = 1;
    ui.pureOk = r1.ok;
    Log(L"停服务：" + r1.msg);
    Redraw();
    if (!r1.ok) {
        ui.pureDone = true;
        ui.pureRes.push_back(Fmt(L"什么都没动 —— %s", r1.msg.c_str()));
        ui.pureRes.push_back(L"许可证和登记都是原样，服务状态也没变。");
        Redraw();
        return;
    }

    // ② 盖正本
    OpResult r2 = NahiRestoreDatFromFactory();
    ui.pureStep = 2;
    Log(L"盖正本：" + r2.msg);
    Redraw();
    if (!r2.ok) {
        // 第 3 步整步跳过，第 4 步照样把服务起回来
        ui.pureStep = 4;
        OpResult r4 = NahiStartService();
        Log(L"起服务（补救）：" + r4.msg);
        ui.pureOk = false;
        ui.pureDone = true;
        ui.pureRes.push_back(L"这次什么都没动 —— 正本读不到（Archives zip 不在或被改）");
        ui.pureRes.push_back(Fmt(L"许可证和登记都是原样；服务已经照原样起回来了。%s", r4.msg.c_str()));
        RefreshAll(true);
        Redraw();
        return;
    }

    // ③ 删条目
    int deleted = 0, failed = 0;
    for (size_t i = 0; i < delList.size(); i++) {
        OpResult r = NahiDeleteEntry(delList[i].idx);
        if (r.ok) deleted++; else failed++;
        Log(Fmt(L"删登记 %d：%s", delList[i].idx, r.msg.c_str()));
    }
    ui.pureDelCount = deleted;
    ui.pureStep = 3;
    Redraw();

    // ④ 清残留守护 → 起服务（停服务不会带走三个守护，不清它们会占着管道，起来就判孤儿/缺守护）
    OpResult rk = NahiKillStrayDaemons();
    Log(L"清残留守护：" + rk.msg);

    OpResult r4 = NahiStartService();
    ui.pureStep = 4;
    Log(L"起服务：" + r4.msg);
    RefreshAll(true);
    BuildRows();
    ui.pureOk = r4.ok;
    ui.pureDone = true;

    if (ui.pureOk) {
        ui.pureRes.push_back(Fmt(L"许可证回到厂商正本（%d 行），我们补的行清掉了", NahiFactoryCount()));
        ui.pureRes.push_back(Fmt(L"删掉 %d 条登记%s", deleted, failed ? Fmt(L"，%d 条没删掉", failed).c_str() : L""));
        ui.pureRes.push_back(L"服务已经起回来了；下次开游戏，服务会照许可证重新认一遍。");
        Toast(L"已是纯净状态");
    } else {
        ui.pureRes.push_back(Fmt(L"许可证和登记都改了，但服务没起来：%s", r4.msg.c_str()));
        ui.pureRes.push_back(L"把 Nahimic 服务手动启动一下。");
    }
    Redraw();
}

// ---------------------------------------------------------------- 绘制整窗
// 提示条单独抽出来：局部重画（拖滑条、列表悬停）之后要把它补画回去，否则会被擦掉一块
static void DrawToast(Graphics& g, float Wl)
{
    if (ui.toast.empty() || GetTickCount64() >= ui.toastUntil) return;
    // 宽度跟着窗口走：窗口窄了就折行，绝不把字切掉
    float need = MeasureText(g, ui.toast, 11);
    float maxw = Wl - 26;
    float tw = need + 36, th = 34;
    bool wrap = false;
    if (tw > maxw && maxw > 120) {
        tw = maxw;
        wrap = true;
        int lines = (int)(need / (maxw - 36)) + 1;
        if (lines < 2) lines = 2;
        th = 12 + lines * 18;
    }
    RectF tr = R((Wl - tw) / 2, 64, tw, th);       // 贴在上方，抬眼就看见
    RoundRect(g, tr, 8, C(14, 26, 42), true, KLINE2, 1.0f);
    if (wrap)
        TextW(g, ui.toast, tr.X / S + 18, tr.Y / S + 7, tw / S - 36, th - 10, 11, KTX);
    else
        Text(g, ui.toast, tr.X / S, tr.Y / S + 8, tr.Width / S, 20, 11, KTX, false, StringAlignmentCenter);
}

static void PaintAll(Graphics& g, int w, int h)
{
    gHitMain.clear();
    gHitRight.clear();
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    FillRect(g, RectF(0, 0, (float)w, (float)h), KBG);
    float Wl = (float)w / S;
    NW = 480;
    if (Wl < 900) NW = Wl * 0.42f;          // 窄窗时别让左栏把名册挤没
    if (NW < 300) NW = 300;
    LEFT_W = Wl - NW;
    float offX = NW * S;

    DrawHeader(g, (float)w);
    DrawBridgeCol(g, (float)h);

    // 名册栏按本栏坐标画，再整体右移到 NW 处；命中矩形同步偏移
    GraphicsState st = g.Save();
    g.TranslateTransform(offX, 0);
    int mark = (int)gHitMain.size();
    DrawLeft(g, (float)h);
    g.Restore(st);
    for (size_t i = mark; i < gHitMain.size(); i++) {
        gHitMain[i].r.X += offX;
    }
    OffsetLeftGeom(offX);

    if (ui.modal != M_NONE) DrawModal(g);

    DrawToast(g, Wl);
}

// ---------------------------------------------------------------- 命中与点击
static const Hit* FindHit(const std::vector<Hit>& v, float x, float y)
{
    // 后加的先吃到（画在上面的按钮优先于它底下的行）
    for (size_t i = v.size(); i > 0; i--)
        if (InRect(v[i - 1].r, x, y)) return &v[i - 1];
    return NULL;
}
static void CloseModal()
{
    ui.modal = M_NONE;
    ui.procFor = 0;              // 「抓运行中的」别把补登模式带出去
    gHitModal.clear();
    gPickThenStart = false;      // 中途关掉名单，就别记着"挑完要直接开"
    Redraw();
}

/* 命中表只在整窗重画时重建；滚动/悬停走局部重绘，表里的矩形还停在旧位置。
   所以列表区里一律按「当前滚动量 + 行高」几何算命中，别用旧表。 */
static std::wstring FacIdAt(float lx, float ly)
{
    if (gRectFac.Width <= 0 || gFacItems.empty()) return L"";
    if (!InRect(gRectFac, lx, ly)) return L"";
    float lyL = ly / S, lxL = lx / S;
    float y = gRectFac.Y / S + 6 - (float)ui.facScroll;
    for (int i = 0; i < (int)gFacItems.size(); i++) {
        const FacItem& it = gFacItems[i];
        if (lyL >= y && lyL < y + it.h) {
            if (it.sub != 0 || it.line < 0 || it.line >= (int)gN.lines.size()) return L"";
            const DatLine& l = gN.lines[it.line];
            // 「删除登记」框：用绘制时存下的那个矩形（两边同一套算法，不会错位）
            if (i < (int)gNfRect.size()) {
                const RectF& nr = gNfRect[i];
                float lxRel = lxL - NW;
                if (nr.Width > 0 && lxRel >= nr.X && lxRel <= nr.X + nr.Width &&
                    lyL >= nr.Y && lyL <= nr.Y + nr.Height)
                    return L"restore:" + std::to_wstring(it.line);
            }
            if (i < (int)gNfRect2.size()) {
                const RectF& nr2 = gNfRect2[i];
                float lxRel = lxL - NW;
                if (nr2.Width > 0 && lxRel >= nr2.X && lxRel <= nr2.X + nr2.Width &&
                    lyL >= nr2.Y && lyL <= nr2.Y + nr2.Height)
                    return L"delline:" + std::to_wstring(it.line);
            }
            if (it.cnt > 1) return L"facTog:" + ItGroupKey(l.name);
            return L"row:" + std::to_wstring(it.line);
        }
        y += it.h;
    }
    return L"";
}

static std::wstring HandIdAt(float lx, float ly)
{
    if (gRectHand.Width <= 0 || gRows.empty()) return L"";
    if (!InRect(gRectHand, lx, ly)) return L"";
    float lyL = ly / S, lxL = lx / S;
    float listTop = gRectHand.Y / S + 4;
    float step = HAND_ROW_H;
    // 像素滚动后，行号得按「当前偏移」算，别用槽位
    int i = (int)floorf((lyL - listTop + (float)gHandScrollPx) / step);
    if (i < 0 || i >= (int)gRows.size()) return L"";
    float rowY = listTop + i * step - (float)gHandScrollPx;
    if (lyL < rowY || lyL > rowY + step) return L"";
    const Target& t = gRows[i];
    float right = gRectHand.X / S + gRectHand.Width / S - 11;
    bool inChipY = (lyL >= rowY + (step - 25) / 2 && lyL <= rowY + (step - 25) / 2 + 25);

    float cxx = right;
    if (inChipY) {
        std::vector<RowBtn> btns;
        RowBtns(t, i, &btns);
        for (size_t b = 0; b < btns.size(); b++) {
            float x0 = cxx - btns[b].w;
            if (btns[b].live && !btns[b].id.empty() && lxL >= x0 && lxL <= cxx) return btns[b].id;
            cxx -= btns[b].w + 8;
        }
    }
    return L"row:" + std::to_wstring(i);
}

static void OnClick(int px, int py)
{
    float x = (float)px, y = (float)py;
    {
        const Hit* hh = FindHit(gHitMain, x, y);
        std::wstring ext;
        for (size_t i = 0; i < gHitMain.size(); i++) {
            const RectF& r = gHitMain[i].r;
            ext += Fmt(L" [%d]%s(%d,%d,%d,%d)", (int)i, gHitMain[i].id.c_str(),
                       (int)r.X, (int)r.Y, (int)r.Width, (int)r.Height);
        }
        DbgLog(Fmt(L"click %d,%d S=%.2f hits=%d -> %s%s", px, py, S, (int)gHitMain.size(),
                   hh ? hh->id.c_str() : L"(miss)", ext.c_str()));
        std::wstring ext2;
        for (size_t i = 0; i < gHitRight.size(); i++) {
            const RectF& r = gHitRight[i].r;
            ext2 += Fmt(L" [%d]%s(%d,%d,%d,%d)", (int)i, gHitRight[i].id.c_str(),
                        (int)r.X, (int)r.Y, (int)r.Width, (int)r.Height);
        }
        DbgLog(Fmt(L"  right hits=%d suppress=%d modal=%d lain=%d injBusy=%d%s",
                   (int)gHitRight.size(), (int)gSuppressHits, (int)ui.modal,
                   (int)ui.latOsd, (int)ui.injBusy, ext2.c_str()));

    }

    if (ui.modal != M_NONE) {
        const Hit* h = FindHit(gHitModal, x, y);
        if (!h) return;
        std::wstring id = h->id;
        if (id == L"mClose") {
            // 免责全文：滚到最底部再关，才算「读完了」，同意按钮才会亮
            if (ui.modal == M_DOC && ui.docKind == 2) {
                float mS = gDocTotalH - gDocViewH;
                if ((mS <= 0.5f || ui.docScroll >= mS - 0.5f) && !ui.dscReadAll) {
                    ui.dscReadAll = true;
                    Log(L"免责声明：全文已滚到最底部，同意按钮放开");
                }
            }
            // 从启动免责弹层点进来的全文，关掉要退回免责弹层，不能直接放行
            if (ui.modal == M_DOC && ui.docBack == 1) {
                ui.modal = M_DISCLAIM; ui.docScroll = 0; ui.docBack = 0; Redraw(); return;
            }
            // 从免责弹层点进来挑语言：关掉也退回免责弹层，就当没同意过
            if (ui.modal == M_LANG && ui.langBack == 1) {
                ui.modal = M_DISCLAIM; ui.langBack = 0; Redraw(); return;
            }
            CloseModal(); return;
        }
        if (id.rfind(L"doc:", 0) == 0) {
            ui.docKind = _wtoi(id.c_str() + 4);
            ui.docScroll = 0;
            ui.docBack = 0;
            ui.modal = M_DOC;
            Redraw();
            return;
        }
        if (id == L"docFull") {
            ui.docKind = 2;
            ui.docScroll = 0;
            ui.docBack = 1;
            ui.modal = M_DOC;
            Redraw();
            return;
        }
        if (id == L"docTop") { ui.docScroll = 0; Redraw(); return; }
        if (id == L"docUp") {
            ui.docScroll -= (gDocViewH > 0 ? gDocViewH * 0.9f : 380.0f);
            if (ui.docScroll < 0) ui.docScroll = 0;
            Redraw();
            return;
        }
        if (id == L"docDown") {
            float maxS = gDocTotalH - gDocViewH;
            if (maxS < 0) maxS = 0;
            ui.docScroll += (gDocViewH > 0 ? gDocViewH * 0.9f : 380.0f);
            if (ui.docScroll > maxS) ui.docScroll = maxS;
            Redraw();
            return;
        }
        if (id == L"dscNoMore") { ui.dscNoMore = !ui.dscNoMore; Redraw(); return; }
        if (id == L"dscOk") {
            if (!ui.dscReadAll) { Log(L"免责声明：还没滚到全文最底部，拦下同意"); Redraw(); return; }
            CfgSet(L"app", L"disclaimer", ui.dscNoMore ? L"1" : L"0");
            Log(ui.dscNoMore ? L"免责声明：已同意，下次不再显示" : L"免责声明：已同意（下次还会显示）");
            ui.modal = M_NONE;
            gHitModal.clear();
            Redraw();
            return;
        }
        if (id == L"dscQuit") { Log(L"免责声明：不同意，退出"); DestroyWindow(gHwnd); return; }
        if (id == L"langPick") {
            ui.langBack = (ui.modal == M_DISCLAIM) ? 1 : 0;
            LangScan(); ui.modal = M_LANG; Redraw(); return;
        }
        if (id == L"langImp") {
            // 导入：选一份 .nhmlang（老的 .ini 也认）→ 整份收进配置 → 当场切过去
            std::wstring path = PickLangPack();
            if (path.empty()) { Redraw(); return; }
            std::wstring code;
            if (LangImportFile(path, &code)) {
                LangApply(code);
                LangScan();          // 新收进来的这门要立刻出现在列表里
            }
            Redraw();
            return;
        }
        if (id.rfind(L"lang:", 0) == 0) {
            LangApply(id.substr(5));
            Redraw();
            return;
        }
        if (id == L"ghLink") {
            // 打开项目主页（issue 也从那儿提）。失败只是弹一次系统提示，不影响任何功能
            HINSTANCE r = ShellExecuteW(NULL, L"open", L"https://github.com/sixwater2025/nhm-toolbox", NULL, NULL, SW_SHOWNORMAL);
            if ((INT_PTR)r <= 32) Log(L"项目主页：ShellExecuteW 失败，可能没装默认浏览器");
            else Log(L"项目主页：已交给浏览器打开");
            Redraw();
            return;
        }
        if (id == L"ghOpen") {
            HINSTANCE r2 = ShellExecuteW(NULL, L"open", L"https://github.com/sixwater2025/nhm-toolbox", NULL, NULL, SW_SHOWNORMAL);
            if ((INT_PTR)r2 <= 32) Log(L"项目主页：ShellExecuteW 失败，可能没装默认浏览器");
            else Log(L"项目主页：已交给浏览器打开");
            return;
        }
        if (id.rfind(L"dev:", 0) == 0) {
            int i = _wtoi(id.c_str() + 4);
            std::wstring keepId = (i >= 0 && i < (int)ui.devs.size()) ? ui.devs[i].id : L"";
            if (PickDevice(i)) {
                CloseModal();
                RefreshDevices();
                for (size_t k = 0; k < ui.devs.size(); k++)
                    if (!keepId.empty() && ui.devs[k].id == keepId) { ui.devSel = (int)k; break; }
                Redraw();
            }
            return;
        }
        if (id == L"mDeep") { ui.pureDeep = !ui.pureDeep; Redraw(); return; }
        if (id == L"mPick") { PickExe(); return; }
        if (id == L"nameEdit") {
            if (ui.addPath.empty()) { ui.toast = L"先选一个 exe，再改名"; ui.toastUntil = GetTickCount64() + 2200; Redraw(); return; }
            std::wstring cur = ui.addShow;
            if (cur.empty()) cur = DisplayNameOf(NahiExeName(ui.addPath), ui.addName);
            if (AskDisplayName(cur)) { ui.addShow = cur; Redraw(); }
            return;
        }
        if (id == L"mProc") { ui.procFor = 0; ScanRuns(); ui.procTop = 0; ui.modal = M_PROC; Redraw(); return; }
        if (id == L"rlocProc") { ui.procFor = 1; ScanRuns(); ui.procTop = 0; ui.modal = M_PROC; Redraw(); return; }
        if (id == L"rlocFile") { RepairLocateByFile(); return; }
        if (id == L"procRefresh") {
            ScanRuns();
            ui.procTop = 0;
            Log(Fmt(L"抓到 %d 个有窗口的程序", (int)gRuns.size()));
            Redraw();
            return;
        }
        if (id == L"arRefresh") {
            if (ui.arRuns) ScanRuns(); else BuildArList();
            ui.arTop = 0;
            Redraw();
            return;
        }
        if (id == L"arRuns") {                      // 名单/运行中的程序 两个来源来回切
            ui.arRuns = !ui.arRuns;
            if (ui.arRuns) ScanRuns(); else BuildArList();
            ui.arTop = 0;
            Redraw();
            return;
        }
        if (id.rfind(L"arrun:", 0) == 0) {
            int i = _wtoi(id.c_str() + 6);
            if (i >= 0 && i < (int)gRuns.size() && !gRuns[i].path.empty()) {
                AppSetTarget(gRuns[i].path);
                Log(L"指定程序：" + gRuns[i].path);
                AppPicked();
            }
            return;
        }
        if (id.rfind(L"arreg:", 0) == 0) {
            int i = _wtoi(id.c_str() + 6);
            if (i >= 0 && i < (int)gArItems.size()) {
                const ArItem& a = gArItems[i];
                AppSetTarget(a.path.empty() ? a.exe : a.path);
                Log(L"指定游戏：" + a.name + L"（" + a.exe + L"）");
                AppPicked();
            }
            return;
        }
        if (id.rfind(L"run:", 0) == 0) {
            int i = _wtoi(id.c_str() + 4);
            if (ui.procFor) {                     // 这次是给「补登+准许」挑本体
                if (i < 0 || i >= (int)gRuns.size()) return;
                const RunApp& a = gRuns[i];
                if (a.path.empty()) {
                    Toast(L"这条读不到完整路径 —— 用管理员权限的程序（NHMToolbox.exe）再抓");
                    Redraw();
                    return;
                }
                if (_wcsicmp(a.exe.c_str(), ui.repExe.c_str()) != 0) {
                    Toast(Fmt(L"这条许可证要的是 %s，你挑的是 %s —— 换一个", ui.repExe.c_str(), a.exe.c_str()));
                    Redraw();
                    return;
                }
                Log(Fmt(L"补登：从运行中的程序挑到 %s", a.path.c_str()));
                RepairFinishWithPath(a.path);
                return;
            }
            if (i >= 0 && i < (int)gRuns.size()) {
                if (gRuns[i].path.empty()) {
                    Toast(L"这条读不到完整路径 —— 用管理员权限的程序（NHMToolbox.exe）再抓");
                    Redraw();
                    return;
                }
                ui.addOrig.clear();
                ui.addSwapped = false;
                ui.addHint.clear();
                UsePath(gRuns[i].path);
                ui.modal = M_ADD;
                Log(L"从运行中的程序抓取：" + gRuns[i].path);
                Redraw();
            }
            return;
        }
        if (id == L"mAltBack" && !ui.addOrig.empty()) {
            std::wstring o = ui.addOrig;
            ui.addOrig.clear();
            ui.addSwapped = false;
            ui.addHint.clear();
            UsePath(o);
            Log(L"改回你原来选的：" + o);
            Redraw();
            return;
        }
        if (id == L"mAddGo") { DoAddRun(); return; }
        if (id == L"mPureGo") { DoPureRun(); return; }
        return;
    }

    const Hit* hr = FindHit(gHitRight, x, y);
    if (hr) {
        if (hr->id == L"nahifix") { DoNahiFix(); return; }
        if (hr->id == L"nahicon") { DoOpenConsole(); return; }
        if (hr->id == L"nahiinj") { DoNahiInjectToggle(); return; }
        if (hr->id == L"brCol") {
            if (ui.bridgeOn && ui.bs.running) return;   // 运行中不可折叠：连状态和配置都不动
            ui.brCollapsed = !ui.brCollapsed;
            // 三块里只记这一块的展开状态：下回启动照上回（第一次启动没有这个键，默认收起）
            CfgSet(L"br", L"open", ui.brCollapsed ? L"0" : L"1");
            FreeCache(); Redraw(); return;
        }
        if (hr->id == L"bridge") { BridgeButton(); return; }
        if (hr->id == L"route:off") { gRouteSel = L"off"; Redraw(); return; }
        if (hr->id == L"route:all") { gRouteSel = L"all"; Redraw(); return; }
        if (hr->id == L"route:app") { gRouteSel = L"app"; Redraw(); return; }
        if (hr->id == L"route:pick") {
            BuildArList();
            ui.arTop = 0;
            ui.arRuns = false;
            ui.modal = M_ARPICK;
            Redraw();
            return;
        }
        if (hr->id == L"latosd") {
            ui.latOsd = !ui.latOsd;
            LatOsdShow(ui.latOsd);
            if (ui.latOsd) {
                DbgLog(L"延迟浮窗：开");
                Toast(L"浮窗已开：拖它挪位置，下面的滑条调大小");
            } else {
                DbgLog(L"延迟浮窗：关");
            }
            Redraw();
            return;
        }
        if (hr->id == L"osdsize" && gRectOsdTrack.Width > 0) {
            gSliderDrag = true;
            SetCapture(gHwnd);
            OsdScaleAt(x);
            return;
        }
        if (hr->id == L"devsel") {
            RefreshDevices();
            ui.devTop = 0;
            if (ui.devSel >= 10) ui.devTop = ui.devSel - 9;   // 别让当前这张卡掉出可视区
            ui.modal = M_DEV;
            Redraw();
            return;
        }
    }

    const Hit* hm = FindHit(gHitMain, x, y);
    std::wstring dynId;
    if (InRect(gRectFac, x, y)) dynId = FacIdAt(x, y);
    else if (InRect(gRectHand, x, y)) dynId = HandIdAt(x, y);
    else if (hm) dynId = hm->id;
    if (!dynId.empty()) {
        const std::wstring& id = dynId;
        if (id == L"winClose") {
            // 桥接在跑：×＝收进托盘继续跑；桥接没开：×＝正常退出
            if (ui.bridgeOn) HideToTray();
            else DestroyWindow(gHwnd);
            return;
        }
        if (id == L"winMin") { ShowWindow(gHwnd, SW_MINIMIZE); return; }
        if (id == L"winMax") {
            ShowWindow(gHwnd, IsZoomed(gHwnd) ? SW_RESTORE : SW_MAXIMIZE);
            FreeCache();
            Redraw();
            return;
        }
        if (id == L"pure") { ui.pureStep = 0; ui.pureDone = false; ui.pureOk = false; ui.pureRes.clear(); ui.modal = M_PURE; Redraw(); return; }
        if (id == L"help") { ui.modal = M_HELP; Redraw(); return; }
        if (id == L"add") {
            ui.addPath.clear(); ui.addName.clear(); ui.addStep = 0; ui.addDone = false; ui.addOk = false;
            ui.addOrig.clear(); ui.addSwapped = false;
            ui.addHint.clear();
            ui.addMsg.clear();
            ui.addShow.clear();
            ScanRuns();
            ui.modal = M_ADD; Redraw();
            return;
        }
        if (id == L"logClear") { ui.log.clear(); Log(L"LOG 已清空"); Redraw(); return; }
        if (id.rfind(L"facTog:", 0) == 0) {
            std::wstring k = id.substr(7);
            if (ui.facOpen.count(k)) ui.facOpen.erase(k);
            else ui.facOpen.insert(k);
            Redraw(); return;
        }
        if (id.rfind(L"fixlic:", 0) == 0) { DoAddLicense(_wtoi(id.c_str() + 7)); return; }
        if (id.rfind(L"fix:", 0) == 0) { DoRepair(_wtoi(id.c_str() + 4)); return; }
        if (id.rfind(L"pass:", 0) == 0) { DoPass(_wtoi(id.c_str() + 5)); return; }
        if (id.rfind(L"del2:", 0) == 0) { DoDelBoth(_wtoi(id.c_str() + 5)); return; }
        if (id.rfind(L"delline:", 0) == 0) { DoDelLineByLine(_wtoi(id.c_str() + 8)); return; }
        if (id == L"facCol") { ui.facCollapsed = !ui.facCollapsed; ui.facScroll = 0; gFacTarget = 0; ui.facHover = -1; FreeCache(); Redraw(); return; }
        if (id == L"handCol") { ui.handCollapsed = !ui.handCollapsed; gHandTargetPx = 0; gHandScrollPx = 0; ui.handHover = -1; FreeCache(); Redraw(); return; }
        if (id.rfind(L"restore:", 0) == 0) { DoRestore(_wtoi(id.c_str() + 8)); return; }
        if (id.rfind(L"delent:", 0) == 0) { DoDelEntry(_wtoi(id.c_str() + 7)); return; }
        if (id.rfind(L"del:", 0) == 0) { DoDelLine(_wtoi(id.c_str() + 4)); return; }
        if (id.rfind(L"row:", 0) == 0) { ui.sel = _wtoi(id.c_str() + 4); Redraw(); return; }
        return;
    }

    // 顶栏空白处：拖窗
    if (y < 56 * S) {
        ReleaseCapture();
        SendMessageW(gHwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
        return;
    }
    // 点空白取消选中卡？保持不动，避免误操作
}

// ---------------------------------------------------------------- 窗口过程
static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE:
        // 托盘图标从程序一启动就挂上（主界面开着的时候也在），
        // 这样「有窗口」和「收进托盘」是同一个入口，不会出现两套状态。
        gHwnd = hwnd;
        OsdScaleLoad();
        TrayAdd(L"（OvO）NHM 工具箱（右键可退出）");
        return 0;
    case WM_INJDONE: {
        // 后台线程把钩子文件改好、服务重启完了：这里只负责收尾
        ui.injBusy = false;
        bool ok = gInjOk;
        std::wstring msg = gInjMsg;
        if (!ok) {
            HealthRefreshText();
            FreeCache(); Redraw();
            ResultPopup(false, L"没切换成功",
                        msg + L"\n\n多半是钩子文件被正在跑的游戏或控制台占着：把它们全关掉，再点一次。");
            return 0;
        }
        ui.injBlocked = NahiInjectBlocked();
        NahiRefresh(true);
        HealthRefreshText();
        FreeCache(); Redraw();
        Toast(ui.injBlocked ? L"注入已拦：之后新起的程序不会再被塞 AudioDevProps2"
                            : L"注入已放出：新起的程序会照常被注入");
        return 0;
    }
    case WM_FIXDONE: {
        // 后台线程把服务停/清残留/起/等就绪干完了：回主线程收尾，别在别的线程里碰界面
        ui.fixBusy = false;
        if (gFixKillFail) {
            ui.fixState = 3;
            HealthRefreshText();
            FreeCache(); Redraw();
            ResultPopup(false, L"没修好",
                        gFixKillMsg + L"\n\n旧的 Nahimic 后台进程清不掉，重启服务只会再多一层冲突。重启一次电脑，再点这里。");
            return 0;
        }
        NahiRefresh(true);
        RefreshAll(true);
        BuildRows();
        HealthRefreshText();
        if (gN.datOk && gFixReady) {
            ui.fixState = 1;
            FreeCache(); Redraw();
            Toast(gFixRestored ? L"修好了，许可证已从随包归档补回" : L"修好了，控制台可以正常开了");
        } else if (!gN.datOk) {
            ui.fixState = 3;
            FreeCache(); Redraw();
            ResultPopup(false, L"没修好",
                        L"许可证文件读不到，随包归档也补不上；这台机器的 Nahimic 组件缺件了，得重装一次 Nahimic 再点这里。");
        } else {
            ui.fixState = 3;
            FreeCache(); Redraw();
            ResultPopup(false, L"没修好",
                        Fmt(L"服务起来了，但后台守护只回来 %d/3，控制台这会儿还会报「此设备可能不受支持」。\n"
                             L"先别开控制台，等一两分钟再试；还是不行就重启一次电脑。", gFixDc));
        }
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_CTLCOLOREDIT: {
        // 那个原生输入框跟着深色走，不然会是白底黑字特别扎眼
        HDC dc = (HDC)wp;
        SetTextColor(dc, RGB(226, 236, 246));
        SetBkColor(dc, RGB(18, 28, 42));
        static HBRUSH nb = CreateSolidBrush(RGB(18, 28, 42));
        return (LRESULT)nb;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        // 最小化 / 收进托盘时别建那张整窗画布（整窗像素数 × 3 字节）：
        // 这时候没人看得见，建了只会在任务管理器里挂成 13MB 抹不掉。恢复时 !gCache 会自己重建。
        if (IsIconic(hwnd) || !IsWindowVisible(hwnd)) { EndPaint(hwnd, &ps); return 0; }
        RECT rc; GetClientRect(hwnd, &rc);
        int w = rc.right, h = rc.bottom;
        if (gDirty || !gCache || gCacheW != w || gCacheH != h) {
            if (EnsureCache(w, h)) {
                Graphics gc(gCache);
                PaintAll(gc, w, h);
                gDirty = false;
                if (!gSavePng.empty()) { SaveCachePng(gSavePng); ExitProcess(0); }
            }
        }
        RECT inv = ps.rcPaint;
        int iw = inv.right - inv.left, ih = inv.bottom - inv.top;
        if (iw > 0 && ih > 0 && gCacheDC)
            BitBlt(hdc, inv.left, inv.top, iw, ih, gCacheDC, inv.left, inv.top, SRCCOPY);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SIZE:
        FreeCache();
        // 最小化：放掉整窗画布和行位图后就别再 Redraw 了 ——
        // Redraw() 里那句 UpdateWindow 会立刻把 10MB 画布重建回来，等于上面这行白放（最小化后内存仍会回升）
        if (IsIconic(hwnd)) { FreeRowBmps(); return 0; }
        Redraw();
        return 0;
    case WM_NCACTIVATE:
        return TRUE;            // 激活/失焦时别让系统重画边框（否则会闪一层白边）
    case WM_DPICHANGED: {
        RECT* pr = (RECT*)lp;
        S = (float)HIWORD(wp) / 96.0f;
        SetWindowPos(hwnd, NULL, pr->left, pr->top, pr->right - pr->left, pr->bottom - pr->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        FreeCache();
        Redraw();
        return 0;
    }
    case WM_NCCALCSIZE:
        // 客户区直接铺满整个窗口：系统不再画那圈边框（会露出一条怪色的细边）
        if (wp) return 0;
        break;
    case WM_GETMINMAXINFO: {
        MINMAXINFO* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = (LONG)(980 * S);
        mm->ptMinTrackSize.y = (LONG)(640 * S);
        RECT wa{};
        if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0)) {   // 最大化别盖住任务栏
            mm->ptMaxPosition.x = wa.left;
            mm->ptMaxPosition.y = wa.top;
            mm->ptMaxSize.x = wa.right - wa.left;
            mm->ptMaxSize.y = wa.bottom - wa.top;
        }
        return 0;
    }
    case WM_NCHITTEST: {
        // 无边框窗口自己判命中：四条边 + 四个角能拖着改大小
        POINT pt{ (short)LOWORD(lp), (short)HIWORD(lp) };
        ScreenToClient(hwnd, &pt);
        RECT rc; GetClientRect(hwnd, &rc);
        LONG g = (LONG)(6 * S);
        bool bL = pt.x < g, bR = pt.x >= rc.right - g, bT = pt.y < g, bB = pt.y >= rc.bottom - g;
        if (bT && bL) return HTTOPLEFT;
        if (bT && bR) return HTTOPRIGHT;
        if (bB && bL) return HTBOTTOMLEFT;
        if (bB && bR) return HTBOTTOMRIGHT;
        if (bL) return HTLEFT;
        if (bR) return HTRIGHT;
        if (bT) return HTTOP;
        if (bB) return HTBOTTOM;
        // 顶栏那一条（窗口拖动条）：只要没压在四颗窗口按钮上，就交回系统当标题栏拖。
        // 这样弹层（使用说明/选声卡/登记…）开着的时候，整个窗口照样能拖，不会被弹层挡住。
        if (pt.y >= g && pt.y < (LONG)(56 * S)) {
            const Hit* hb = FindHit(gHitMain, (float)pt.x, (float)pt.y);
            if (!hb) return HTCAPTION;
        }
        return HTCLIENT;
    }
    case WM_NCLBUTTONDBLCLK:
        // 我们在顶栏返回 HTCAPTION 是为了能拖窗，但别顺带触发"双击最大化"
        return 0;
    case WM_TIMER:
        // 「注入拦截」在后台改名 + 重启服务的那几秒：只让界面重画，别再去摸设备/服务，
        // 不然停服务那一瞬间的音频端点重注册会把 UI 线程拖住，用户看到的就是"未响应"。
        if (ui.injBusy && (wp == 1 || wp == 4)) return 0;
        if (wp == 4) {                      // 40ms：量延迟、看雷达浮层冒没冒
            if (BridgeIsRunning()) {
                BridgeStatus st{};
                BridgeGetStatus(&st);
                gLatCapMs = st.latCapMs;
                gLatRingMs = st.latRingMs;
                gLatRenMs = st.latRenMs;
                gLatTotalMs = st.latTotalMs;
                gLastAudioTick = st.lastAudioMs;
                if (ui.latOsd) LatOsdPaint();
            }
            // 提示条到点就撤：跟 40ms 这一拍走，不用等整秒那个计时器
            if (!ui.toast.empty() && GetTickCount64() >= ui.toastUntil) {
                ui.toast.clear();
                gDirty = true;                 // 提示条在缓存里，必须整张重画才真消失
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }
        if (wp == 2) { HandAnimTick(); FacAnimTick(); return 0; }
        if (wp == 1) {
            SyncPollTimer();                // 桥接被外面停掉/自己挂了，也把 40ms 那一拍收回来
            BridgeStatus st{};
            BridgeGetStatus(&st);
            bool changed = (st.running != ui.bs.running) ||
                           wcscmp(st.msg, ui.bs.msg) != 0 ||
                           (st.running && st.uptimeSec != ui.bs.uptimeSec) ||
                           (st.running && (int)st.latTotalMs != (int)ui.bs.latTotalMs) ||
                           (st.running && ((int)st.latMeasMs != (int)ui.bs.latMeasMs || st.measOk != ui.bs.measOk));
            ui.bs = st;
            gLatCapMs = st.latCapMs;
            gLatRingMs = st.latRingMs;
            gLatRenMs = st.latRenMs;
            gLatTotalMs = st.latTotalMs;
            gLastAudioTick = st.lastAudioMs;
            ui.bridgeOn = st.running != 0;
            AppRoutePump();                    // 该设的等它出声就设，该撤的等它出声就撤
            if (RouteMode() == L"all") {       // 全局这一档：偶尔扫一遍，谁被单独指定过就收回默认
                static int sweepTick = 0;
                if (++sweepTick >= 10) {
                    sweepTick = 0;
                    ScanRuns();
                    if (SweepForeignPins(RouteSourceId(), true)) Redraw();
                }
            }
            bool toastEnd = (!ui.toast.empty() && GetTickCount64() >= ui.toastUntil);
            if (changed || toastEnd) {
                if (changed) {
                    if (ui.modal == M_NONE && gCache) {
                        Graphics gc(gCache);
                        gc.SetSmoothingMode(SmoothingModeAntiAlias);
                        gc.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
                        DrawHeader(gc, (float)gCacheW);   // 桥接灯
                        gSuppressHits = true;
                        DrawBridgeCol(gc, (float)gCacheH);
                        gSuppressHits = false;
                        DrawToast(gc, (float)gCacheW / S);   // 桥接栏一重画会把提示条盖掉，补回来
                        RECT r;
                        r.left = 0; r.top = (LONG)(56 * S);
                        r.right = (LONG)(NW * S); r.bottom = (LONG)(gCacheH);
                        InvalidateRect(hwnd, &r, FALSE);
                        RECT rh;
                        rh.left = (LONG)((944) * S); rh.top = 0;
                        rh.right = (LONG)((1100) * S); rh.bottom = (LONG)(56 * S);
                        InvalidateRect(hwnd, &rh, FALSE);
                    } else {
                        InvalidateRect(hwnd, NULL, FALSE);
                    }
                }
                if (toastEnd) { ui.toast.clear(); gDirty = true; InvalidateRect(hwnd, NULL, FALSE); }
            }
            // 控制台状态：过渡态（准备中/缺守护/孤儿/没跑）每秒看一次，稳态「正常」3 秒一次。
            // 一键修复、打开追踪器自己都会重新体检，所以放慢不影响这两个按钮的判断。
            if (++gSvcTick >= (ui.svcLevel == 0 ? 3 : 1)) {
                gSvcTick = 0;
                std::wstring before = ui.svcTxt;
                int beforeLv = ui.svcLevel;
                HealthRefreshText();
                if (ui.svcTxt != before || ui.svcLevel != beforeLv) {
                    if (ui.modal == M_NONE && gCache) {
                        Graphics gc(gCache);
                        gc.SetSmoothingMode(SmoothingModeAntiAlias);
                        gc.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
                        gSuppressHits = true;
                        DrawBridgeCol(gc, (float)gCacheH);
                        gSuppressHits = false;
                        DrawToast(gc, (float)gCacheW / S);   // 同上：别让提示条被这次局部重画吃掉
                        RECT r;
                        r.left = 0; r.top = (LONG)(56 * S);
                        r.right = (LONG)(NW * S); r.bottom = (LONG)(gCacheH);
                        InvalidateRect(hwnd, &r, FALSE);
                    } else {
                        InvalidateRect(hwnd, NULL, FALSE);
                    }
                }
            }
            // 选声卡弹窗开着：每 2 秒重扫一遍，用户在系统声音设置里启停一张卡，这里当场跟着变
            if (ui.modal == M_DEV) {
                if (++gDevTick >= 2) {
                    gDevTick = 0;
                    unsigned long long before = DevSigAll();
                    std::wstring keep;
                    if (ui.devSel >= 0 && ui.devSel < (int)ui.devs.size()) keep = ui.devs[ui.devSel].id;
                    RefreshDevices();
                    if (DevSigAll() != before) {
                        if (!keep.empty()) {
                            for (size_t k = 0; k < ui.devs.size(); k++)
                                if (ui.devs[k].id == keep) { ui.devSel = (int)k; break; }
                        }
                        Redraw();
                    }
                }
            } else gDevTick = 0;
            // 每 3 秒瞄一眼"外面有人动过吗"：游戏自己触发登记、服务清条目、手改 dat，都当场反映出来
            if (++gExtTick >= 3) {
                gExtTick = 0;
                if (ui.modal == M_NONE) {
                    unsigned long long sg = NahiTableSig();
                    if (gExtSig && sg != gExtSig) {
                        gExtSig = sg;
                        DbgLog(L"外部变更：登记表/dat 指纹变了，静默重扫");
                        RefreshAll(false);
                    }
                }
            }
            return 0;
        }
        return 0;
    case WM_MOUSEMOVE: {
        if (gSliderDrag) {                       // 按着滑条拖：跟着鼠标连续变，不受窗口其他逻辑打扰
            OsdScaleAt((float)(short)LOWORD(lp));
            return 0;
        }
        if (ui.modal != M_NONE) return 0;
        float mx = (float)(short)LOWORD(lp), my = (float)(short)HIWORD(lp);
        gLastMouse.x = (LONG)mx; gLastMouse.y = (LONG)my;
        int facHv = FacRowAt(mx, my);
        int handHv = HandRowAt(mx, my);
        bool moved = false;
        /* 登记册：先算旧行、新行各自矩形，只刷这两条带 */
        if (handHv != ui.handHover) {
            int oldHand = ui.handHover;
            RectF ro{}, rn{};
            bool hasOld = HandRowRectAt(oldHand, &ro);
            bool hasNew = HandRowRectAt(handHv, &rn);
            ui.handHover = handHv;
            if (gCache && (hasOld || hasNew)) {
                if (hasOld) RepaintLeftRect(FacBandOf(ro));     // 两条列表同一栏宽，带子共用
                if (hasNew) RepaintLeftRect(FacBandOf(rn));
            } else {
                Redraw();
            }
            moved = true;
        }
        /* 许可证：同一套（见 FacRowAt 上的注释，别再退回「画的时候填表」） */
        if (facHv != ui.facHover) {
            int old = ui.facHover;
            RectF ro{}, rn{};
            bool hasOld = FacRowRectAt(old, &ro);
            bool hasNew = FacRowRectAt(facHv, &rn);
            ui.facHover = facHv;
            if (gCache && (hasOld || hasNew)) {
                if (hasOld) RepaintLeftRect(FacBandOf(ro));
                if (hasNew) RepaintLeftRect(FacBandOf(rn));
            } else {
                Redraw();
            }
            moved = true;
        }
        if (moved && (facHv >= 0 || handHv >= 0)) {
            TRACKMOUSEEVENT tme{ sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
        }
        return 0;
    }
    case WM_MOUSELEAVE: {
        if (ui.facHover >= 0) {
            int old = ui.facHover;
            RectF ro{};
            bool hasOld = FacRowRectAt(old, &ro);
            ui.facHover = -1;
            if (gCache && hasOld) RepaintLeftRect(FacBandOf(ro)); else Redraw();
        }
        if (ui.handHover >= 0) {
            int old = ui.handHover;
            RectF ro{};
            bool hasOld = HandRowRectAt(old, &ro);
            ui.handHover = -1;
            if (gCache && hasOld) RepaintLeftRect(FacBandOf(ro)); else Redraw();
        }
        return 0;
    }
    case WM_LBUTTONDOWN:
        OnClick((int)(short)LOWORD(lp), (int)(short)HIWORD(lp));
        return 0;
    case WM_RBUTTONUP: {
        // 只在「选声卡」弹窗里管：右键点一行＝弹菜单，选声道配置或停用这张卡
        if (ui.modal != M_DEV) return 0;
        float rx = (float)(short)LOWORD(lp), ry = (float)(short)HIWORD(lp);
        const Hit* h = FindHit(gHitModal, rx, ry);
        if (!h) return 0;
        std::wstring id = h->id;
        if (id.rfind(L"dev:", 0) != 0) return 0;
        DevContextMenu(_wtoi(id.c_str() + 4));
        return 0;
    }
    case WM_LBUTTONUP:
        if (gSliderDrag) {                       // 松手：存一次就行，别每动一下都写盘
            gSliderDrag = false;
            ReleaseCapture();
            OsdScaleSave();
            if (ui.latOsd) LatOsdPaint();        // 补最后一帧，保证手松开的大小生效
        }
        return 0;
    case WM_MOUSEWHEEL: {
        POINT pt{ (short)LOWORD(lp), (short)HIWORD(lp) };
        ScreenToClient(hwnd, &pt);
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        float fx = (float)pt.x, fy = (float)pt.y;
        bool inHand = InRect(gRectHand, fx, fy);
        bool inFac = InRect(gRectFac, fx, fy);
        DbgLog(Fmt(L"wheel at %d,%d delta=%d hand=%d fac=%d maxHand=%d maxFac=%d hpx=%d htgt=%d rect=(%.0f,%.0f,%.0f,%.0f)",
                   (int)fx, (int)fy, delta, (int)inHand, (int)inFac, gHandMaxScroll, gFacMaxScroll,
                   gHandScrollPx, gHandTargetPx, gRectHand.X, gRectHand.Y, gRectHand.Width, gRectHand.Height));
        if (!inHand && !inFac) inHand = (fx > NW * S);
        // 鼠标停在那条“浮窗大小”滑条上：滚轮微调字号，别去滚列表
        if (ui.latOsd && ui.modal == M_NONE && gRectOsdTrack.Width > 0 &&
            fx >= gRectOsdTrack.X - 14 * S && fx <= gRectOsdTrack.X + gRectOsdTrack.Width + 14 * S &&
            fy >= gRectOsdTrack.Y - 16 * S && fy <= gRectOsdTrack.Y + 16 * S) {
            float ns = gOsdScale + (delta > 0 ? 0.05f : -0.05f);
            if (ns < OSD_SMIN) ns = OSD_SMIN;
            if (ns > OSD_SMAX) ns = OSD_SMAX;
            gOsdScale = ns;
            OsdScaleSave();
            LatOsdPaint();
            RepaintSliderRow();
            return 0;
        }
        if (ui.modal == M_DOC) {           // 长文：滚轮按像素滚（弹层几乎占满窗口，不再判区）
            float maxS = gDocTotalH - gDocViewH;
            if (maxS < 0) maxS = 0;
            ui.docScroll += (abs(delta) >= 240 ? 3 : 1) * (delta > 0 ? -110.0f : 110.0f);
            if (ui.docScroll > maxS) ui.docScroll = maxS;
            if (ui.docScroll < 0) ui.docScroll = 0;
            Redraw();
            return 0;
        }
        if (ui.modal == M_PROC) {          // 抓程序那个列表：滚轮翻页
            ui.procTop += (delta > 0 ? -1 : 1) * (abs(delta) >= 240 ? 3 : 1);
            Redraw();
            return 0;
        }
        if (ui.modal == M_ARPICK) {        // 指定游戏那个列表：滚轮翻页
            ui.arTop += (delta > 0 ? -1 : 1) * (abs(delta) >= 240 ? 3 : 1);
            Redraw();
            return 0;
        }
        if (ui.modal == M_DEV) {           // 选声卡那个列表：滚轮翻一张
            ui.devTop += (delta > 0 ? -1 : 1) * (abs(delta) >= 240 ? 3 : 1);
            Redraw();
            return 0;
        }
        if (ui.modal != M_NONE) return 0;
        if (inHand) {
            if (gHandMaxScrollPx > 0) {
                /* 一格 ≈ 一行半，缓动跟过去（和许可证同一套观感） */
                int stepPx = (abs(delta) >= 240 ? 3 : 1) * 60;
                HandScrollTo(gHandTargetPx + (delta > 0 ? -stepPx : stepPx));
            }
        } else if (inFac || fx > NW * S) {
            if (gFacMaxScroll > 0) {
                /* 一格 ≈ 3 行的观感，滚到目标值再用缓动跟过去 */
                int stepPx = (abs(delta) >= 240 ? 3 : 1) * 66;
                FacScrollTo(gFacTarget + (delta > 0 ? -stepPx : stepPx));
            }
        }
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE && ui.modal != M_NONE && ui.modal != M_DISCLAIM) {
            // 免责声明必须点按钮才走；从免责点进来的全文，ESC 只退回免责
            if (ui.modal == M_DOC && ui.docBack == 1) {
                ui.modal = M_DISCLAIM; ui.docScroll = 0; ui.docBack = 0; Redraw();
                return 0;
            }
            if (ui.modal == M_LANG && ui.langBack == 1) {
                ui.modal = M_DISCLAIM; ui.langBack = 0; Redraw();
                return 0;
            }
            CloseModal();
        }
        return 0;
    case WM_SHOWWINDOW:
        return 0;
    case WM_TRAYICON: {
        UINT ev = (UINT)LOWORD(lp);
        if (ev == WM_LBUTTONUP || ev == WM_LBUTTONDBLCLK) { ShowFromTray(); return 0; }
        if (ev == WM_RBUTTONUP) {
            HMENU m = CreatePopupMenu();
            std::wstring tShow = Tr(L"打开主界面"), tExit = Tr(L"退出（会停掉桥接）");
            AppendMenuW(m, MF_STRING, 1, tShow.c_str());
            AppendMenuW(m, MF_SEPARATOR, 0, NULL);
            AppendMenuW(m, MF_STRING, 2, tExit.c_str());
            POINT pt;
            GetCursorPos(&pt);
            SetForegroundWindow(hwnd);
            int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, NULL);
            PostMessageW(hwnd, WM_NULL, 0, 0);
            DestroyMenu(m);
            if (cmd == 1) ShowFromTray();
            else if (cmd == 2) { TrayRemove(); DestroyWindow(hwnd); }
            return 0;
        }
        return 0;
    }
    case WM_CLOSE:
        // Alt+F4 / 任务栏右键关闭 也走「桥接还在就跑后台」
        if (ui.bridgeOn) { HideToTray(); return 0; }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, 1);
        KillTimer(hwnd, 2);
        KillTimer(hwnd, 4);
        if (gOsdWnd) { DestroyWindow(gOsdWnd); gOsdWnd = NULL; }
        TrayRemove();
        FreeRowBmps();
        FreeCache();
        if (RouteMode() != L"off") RouteTurnOff(true);   // 退出一定要把声音还回去，不然下次用就没声
        BridgeStop();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------- 入口
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int)
{
    HANDLE mtx = CreateMutexW(NULL, TRUE, L"Global\\NHMToolbox.Single");
    if (mtx && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND old = FindWindowW(L"RadarAdapterV1", NULL);
        if (old) { ShowWindow(old, SW_RESTORE); SetForegroundWindow(old); }
        return 0;
    }

    SetProcessDPIAware();
    gPerfLog = (GetEnvironmentVariableW(L"RADAR_PERF", NULL, 0) > 0);
    DbgLog(L"=== start ===");
    MigrateOldCfgFiles();       // 老版本三个配置文件 → 合并进 NHMToolbox.ini（只做一次）
    LoadUserNames();
    LangLoad();                // 语言包（实验）：[app] lang 指定的那门语言，读不到就还是中文
    GdiplusStartupInput gsi;
    ULONG_PTR token = 0;
    GdiplusStartup(&token, &gsi, NULL);

    HDC screen = GetDC(NULL);
    S = (float)GetDeviceCaps(screen, LOGPIXELSX) / 96.0f;
    ReleaseDC(NULL, screen);

    int w = (int)(1180 * S), h = (int)(720 * S);
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    if (w > sw - 30) { S = (sw - 30) / 1180.0f; w = (int)(1180 * S); h = (int)(720 * S); }
    if (h > sh - 60) { S = (sh - 60) / 720.0f; w = (int)(1180 * S); h = (int)(720 * S); }
    int x = (sw - w) / 2, y = (sh - h) / 2;
    DbgLog(Fmt(L"S=%.2f  screen=%dx%d  win=%dx%d  dpi=%d", S, sw, sh, w, h,
               GetDeviceCaps(GetDC(NULL), LOGPIXELSX)));

    WNDCLASSW wc = {};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = L"RadarAdapterV1";
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    RegisterClassW(&wc);

    std::wstring wtitle = Tr(L"（OvO）NHM 工具箱");
    gHwnd = CreateWindowExW(0, wc.lpszClassName, wtitle.c_str(),
                            WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_CLIPCHILDREN,
                            x, y, w, h, NULL, NULL, hInst, NULL);
    if (!gHwnd) return 0;
    ShowWindow(gHwnd, SW_SHOW);
    UpdateWindow(gHwnd);

    // 干掉 Win11 那圈 1px 系统描边：开过文件对话框后它会显成一圈白边
    HMODULE dwm = (GetEnvironmentVariableW(L"RADAR_NO_DWM", NULL, 0) == 0) ? LoadLibraryW(L"dwmapi.dll") : NULL;
    if (dwm) {
        typedef HRESULT(WINAPI * PFN_DwmSet)(HWND, DWORD, LPCVOID, DWORD);
        PFN_DwmSet fn = reinterpret_cast<PFN_DwmSet>(GetProcAddress(dwm, "DwmSetWindowAttribute"));
        if (fn) {
            UINT none = 0xFFFFFFFEu;      // DWMWA_COLOR_NONE
            fn(gHwnd, 34, &none, sizeof(none));     // DWMWA_BORDER_COLOR
            UINT corner = 2;              // DWMWCP_ROUND
            fn(gHwnd, 33, &corner, sizeof(corner)); // DWMWA_WINDOW_CORNER_PREFERENCE
        }
    }

    // 真实数据
    RefreshDevices();
    RefreshAll(true);
    RouteStartupCheck();      // 上次没正常退出的话，先把系统默认输出还回去
    gRouteSel = RouteMode();  // 一开始选中的就是当前在走的那档（正常就是「不改」）

    Log(L"启动：（OvO）NHM 工具箱（单 exe，原生）");
    Log(Fmt(L"管理员权限：%s", NahiIsAdmin() ? L"有" : L"没有 —— 写许可证/改登记/重启服务都会失败"));
    Log(Fmt(L"读许可证：%s，%d 行（我们补 %d 行）%s", gN.datOk ? L"OK" : L"失败",
            (int)gN.lines.size(), NahiCustomLineCount(),
            gN.factoryOk ? (gN.datEqualsFactory ? L"，与厂商正本一致" : L"，与厂商正本不同") : L"，正本读不到"));
    Log(Fmt(L"读登记：%d 条", (int)gN.entries.size()));
    DbgLog(Fmt(L"datOk=%d lines=%d factoryOk=%d factoryLines=%d entries=%d svc=%s devs=%d zip=%s",
               (int)gN.datOk, (int)gN.lines.size(), (int)gN.factoryOk, NahiFactoryCount(),
               (int)gN.entries.size(), gN.svcState.c_str(), (int)ui.devs.size(), gN.zipPath.c_str()));
    Log(Fmt(L"NahimicService：%s", gN.svcState.c_str()));
    Log(Fmt(L"枚举播放端点：%d 个", (int)ui.devs.size()));
    if (ui.devSel >= 0) Log(L"默认桥接源：" + ui.devs[ui.devSel].name);

    HealthRefreshText();
    // 桥接卡的展开/收起：三块里只有这一块记住上回的选择；没有这个键（第一次启动）就默认收起
    if (CfgGet(L"br", L"open", L"0") == L"1") ui.brCollapsed = false;
    // 免责声明：没同意过、或上次没勾「下次不再显示」，就每次启动都弹
    if (CfgGet(L"app", L"disclaimer", L"0") != L"1") {
        ui.dscNoMore = false;      // 默认不勾：勾不勾由用户自己决定
        ui.modal = M_DISCLAIM;
    }
    // 调试用：命令行带 --help 就直接把「使用说明」那层打开，方便截图和核对文案
    if (wcsstr(GetCommandLineW(), L"--help")) { ui.modal = M_HELP; }
    if (wcsstr(GetCommandLineW(), L"--doc"))  { ui.modal = M_DOC;   ui.docKind = 1; ui.docScroll = 0; ui.docBack = 0; }
    // 同上：直接翻到手写版使用说明（kind=0），核对外语模式下的整篇译文
    if (wcsstr(GetCommandLineW(), L"--dochand")) { ui.modal = M_DOC; ui.docKind = 0; ui.docScroll = 0; ui.docBack = 0; }
    // 同上：画完这一帧把整窗存成 PNG 就退出，截图不依赖窗口是否在前台
    {
        const wchar_t* sp = wcsstr(GetCommandLineW(), L"--savepng=");
        if (sp) {
            std::wstring pth = sp + 10;
            size_t q = pth.find_first_of(L"\" ");
            if (q != std::wstring::npos) pth = pth.substr(0, q);
            gSavePng = pth;
        }
    }
    // 同上：直接翻到免责声明全文（kind=2），核对那行「以中文版为唯一依据」
    if (wcsstr(GetCommandLineW(), L"--docdisc")) { ui.modal = M_DOC; ui.docKind = 2; ui.docScroll = 0; ui.docBack = 0; }
    if (wcsstr(GetCommandLineW(), L"--dev"))  { ui.modal = M_DEV; }   // 同上：直接打开选声卡那层
    if (wcsstr(GetCommandLineW(), L"--add"))  { ui.modal = M_ADD; }   // 同上：直接打开登记适配那层
    if (wcsstr(GetCommandLineW(), L"--lic"))  { ui.facCollapsed = false; }   // 同上：启动就把许可证那整块展开
    // 同上：启动就把「屏幕显示」那个延迟浮窗打开（浮窗走另一条绘制路径，得单独核对翻译）
    if (wcsstr(GetCommandLineW(), L"--osd"))  { ui.latOsd = true; LatOsdShow(true); }
    if (wcsstr(GetCommandLineW(), L"--tray")) { HideToTray(); }   // 同上：直接收进托盘，核对托盘提示
    // 同上：直接把「起个名字」那个 GDI 小窗弹出来（它不经过绘制出口，得单独核对）
    if (wcsstr(GetCommandLineW(), L"--name")) { std::wstring v = L"Test name"; AskDisplayName(v); }
    // 同上：直接把语言选择那层打开（列表要现场扫 lang\，得单独核对）
    if (wcsstr(GetCommandLineW(), L"--picker")) { LangScan(); ui.modal = M_LANG; }
    // 同上：跳过文件对话框，直接从某个路径导入语言包（核对「导入」按钮背后的那条路）
    if (wcsstr(GetCommandLineW(), L"--import=")) {
        std::wstring p = std::wstring(wcsstr(GetCommandLineW(), L"--import=") + 9);
        size_t sp = p.find(L' ');
        if (sp != std::wstring::npos) p = p.substr(0, sp);
        std::wstring code;
        if (LangImportFile(p, &code)) { LangApply(code); LangScan(); ui.modal = M_LANG; }
    }
    // 同上：按指定语言直接启动，核对「换了语言整窗是不是当场就变」
    if (wcsstr(GetCommandLineW(), L"--lang=")) { LangApply(std::wstring(wcsstr(GetCommandLineW(), L"--lang=") + 7)); }
    // 同上：强制弹出启动免责弹层（配置里已经同意过也弹），核对那颗语言按钮
    if (wcsstr(GetCommandLineW(), L"--dsc")) { ui.modal = M_DISCLAIM; ui.dscNoMore = false; }
    Redraw();
    SetTimer(gHwnd, 1, 1000, NULL);
    SetTimer(gHwnd, 4, 500, NULL);   // 延迟/雷达用；桥接跑起来时 SyncPollTimer() 会切到 40ms
    gPoll40 = false;
    SyncPollTimer();                 // 万一是桥接已经在跑（异常退出后的残留），一启动就切勤快档

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    GdiplusShutdown(token);
    if (mtx) CloseHandle(mtx);
    return 0;
}














