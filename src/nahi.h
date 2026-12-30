#pragma once
// 真实数据层：WhiteApps.dat / 注册表条目 / NahimicService / 厂商正本 zip
// 全部是同步调用（最长约 2 秒），调用方在 UI 线程里直接用，执行完刷新界面。
#include <string>
#include <vector>

struct DatLine {
    std::wstring raw;    // 原始整行
    std::wstring name;   // 显示名（第 1 列）
    std::wstring exe;    // exe 名（第 2 列）
    std::wstring appid;  // 第 3 列（AppID / 0）
    std::wstring plat;   // 第 4 列（SA 123 / GUID / 空）
    int no = 0;          // 1 起的行号
    bool custom = false; // 不在厂商正本里的行 = 我们补的
};

struct EntryRow {
    std::wstring key;    // 子键名（含 ", N" 后缀）
    int idx = 0;         // 尾号 N
    std::wstring name;
    std::wstring path;
    std::wstring exe;    // 路径里的文件名
    int flag = 0;
};

struct NahiState {
    bool datOk = false;
    bool tableOk = false;
    std::wstring datPath, zipPath;
    std::vector<DatLine> lines;
    std::vector<EntryRow> entries;
    bool factoryOk = false;
    int factoryLines = 0;
    bool datEqualsFactory = false;
    std::wstring datTime;        // 册子最后修改 mm-dd hh:mm
    std::wstring zipTime;        // 正本包内时间
    bool svcRunning = false;
    long long svcUptimeSec = -1;
    std::wstring svcState;
    std::wstring lastErr;
};

extern NahiState gN;

struct OpResult { bool ok = false; std::wstring msg; };

void        NahiRefresh(bool withService);
bool        NahiIsAdmin();
int         NahiCustomLineCount();
int         NahiFactoryCount();
std::wstring NahiSvcStateText();

OpResult    NahiAppendDat(const std::wstring& name, const std::wstring& exe);
OpResult    NahiRemoveDatLine(int lineNo);
OpResult    NahiSetFlag(int idx, int value);
OpResult    NahiEnsureEntry(const std::wstring& name, const std::wstring& exe,
                            const std::wstring& fullPath, std::wstring* actionOut);
OpResult    NahiDeleteEntry(int idx);
// 带清残留的重启（停服务 → 清上一代守护 → 起服务 → 补齐 3/3）：
// 凡是要重启服务的地方都用这个，否则重启完必定出现「孤儿守护 / 缺守护 2/3」的红态
OpResult    NahiRestartServiceClean(int waitMs, long long* elapsedMs);
OpResult    NahiStopService();
OpResult    NahiStartService();
// 服务停了以后，老一代的 NahimicSvc64/Svc32/APO4Volume 还赖在内存里（SCM 停服务不会带走它们）。
// 残留的那一份会把管道/共享内存攥着，新的服务起不来干净的搭档 → 控制台就报「此设备可能不受支持」。
// 修复流程里必须补这一步：先停服务，再把这些残留清掉，最后才起服务。
OpResult    NahiKillStrayDaemons();

// 体检：控制台能不能正常打开，就看这三件事（见使用说明里「此设备可能不受支持」那一节）
//   ① 服务本体在跑；② 三个守护 3/3；③ 守护不比服务本体老（老的就是上一代孤儿）+ 已过 8 秒（APO 注册完）
struct NahiHealth {
    bool svcAlive = false;
    int  daemonCount = 0;
    int  ageSec = -1;        // 最早那个守护启动到现在几秒；-1 = 一个都没有
    bool sameGen = false;    // 守护都不早于服务本体（容差 2 秒）
    bool ready = false;      // 上面三条全过 + 已过 8 秒
    int  waitSec = 0;        // 还差几秒才就绪（0 = 不用等）
    unsigned long long svcStart = 0;
    unsigned long long daemonOldest = 0;
};
NahiHealth  NahiCheckHealth();
// 三个守护（NahimicSvc64 / Svc32 / APO4Volume）都是普通用户态进程：缺哪个就按
// `/start all /product A-Volute.Nahimic` 补哪个，不需要管理员、也不需要重启服务。
OpResult    NahiSpawnDaemons();      // 只补缺的，返回补了几个 + 现在几个在岗
int         NahiDaemonCount();       // 现在在岗几个（0~3）
// 打开控制台，并顺手点到左边「声音追踪器」那一项（MSAA）；点不到就只把控制台打开。
OpResult    NahiOpenSoundTracker();

// ---- 注入拦截（实验功能，默认关闭）
// 把 Nahimic 的两处钩子模块临时改名，使其对之后启动的进程不再生效；
// 关闭时改回原名并重启服务即可复原。拦截期间服务与三个守护照常起，
// 雷达 / 桥接 / 控制台 / 声道选项都不受影响。
// 正常状态一个字都不动：只有用户点了「拦截注入」才会改文件。
bool        NahiInjectBlocked();
OpResult    NahiSetInjectBlocked(bool block);
OpResult    NahiRestoreDatFromFactory();     // 从 zip 正本盖回 dat

std::wstring NahiExeName(const std::wstring& path);
unsigned long long NahiTableSig();   // 登记表 + dat 的廉价指纹，判断「外面有人动过」
