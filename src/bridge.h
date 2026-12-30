#pragma once
// 8ch 回环桥接内核 · 对外接口
// 和 Bridge.cpp 一起编译（单 exe）

struct BridgeStatus {
    int running;
    int srcCh;
    int dstCh;
    int rate;
    long long inFrames;
    long long outFrames;
    long long dropped;
    long long starve;
    wchar_t srcName[160];
    wchar_t dstName[160];
    wchar_t msg[320];
    long long uptimeSec;   // 桥从启动到现在开了多久（墙钟，不含"有没有声音"）
    // ---- 延迟（实时，单位毫秒）----
    double latCapMs;       // 采集缓冲能攒多久的声音
    double latRingMs;      // 环形缓冲当前水位（我们自己的中转深度）
    double latRenMs;       // 播放缓冲能攒多久
    double latTotalMs;     // 采 + 缓 + 播（按缓冲参数推算的下限，不是实测）
    double latMeasMs;      // 实测：源端点出现的声音，到目标端点真的响出来，两路环录比包络
    int    measOk;         // 1 = 这个数是实测出来的；0 = 正在测/没声音
    unsigned long long lastAudioMs;   // 上一次把"有声"的帧交出去的时刻（GetTickCount64）
    unsigned long long onsetMs;       // 上一次"由静到有声"的那一刻（脚步声这类新声音的起点）
};

#ifdef __cplusplus
extern "C" {
#endif

// 返回 0 成功；负数见 Bridge.cpp 里的分支；1 = 已在跑
__declspec(dllexport) int  BridgeStart(const wchar_t* srcNeedle, const wchar_t* dstNeedle);
__declspec(dllexport) void BridgeStop();
__declspec(dllexport) int  BridgeIsRunning();
__declspec(dllexport) void BridgeGetStatus(BridgeStatus* out);

// 枚举播放端点：每行「名字 \t 声道数 \t 采样率 \t 状态码 \t 端点ID \t 最多声道数 \t 是否原生」；行间用 \n。
// 状态码：1=在用 2=已停用 4=不存在 8=未插入；最多声道数 0=探不出来（端点不在活动状态）
// 是否原生 1=机器自带物理喇叭
// 返回写入的条数（0 = 没枚举到）；outChars 是 out 的 wchar 容量。
__declspec(dllexport) int  BridgeListRender(wchar_t* out, int outChars);

// 探某端点最多支持几声道（2/4/6/8 里最高；0 = 探不出来）。不动任何设置。
__declspec(dllexport) int  BridgeMaxChannels(const wchar_t* devId);

// 启用 / 停用一个端点（等于右键"启用"）。0 成功
__declspec(dllexport) int  BridgeEnableEndpoint(const wchar_t* devId, int on);

// 读某端点现在的声道数（0 = 读不到）
__declspec(dllexport) int  BridgeDeviceChannels(const wchar_t* devId);

// 读系统当前默认播放端点的 ID（role：0 常规 / 1 多媒体 / 2 通话）；0=成功
__declspec(dllexport) int  BridgeGetDefaultEndpoint(int role, wchar_t* out, int outChars);

// 把某个角色的默认播放端点切到 devId。0=成功，1=系统拒绝，3=拿不到接口
__declspec(dllexport) int  BridgeSetDefaultOne(const wchar_t* devId, int role);

// 按应用定向（音量合成器里"给单个应用指定输出"）：按 exe 持久，设/清都要求该进程此刻有音频会话。
// BridgeAppRouteSet：0=成功，1=它现在没有音频会话，2=别的失败，3=拿不到接口
__declspec(dllexport) int  BridgeAppRouteSet(unsigned int pid, const wchar_t* devId);
// BridgeAppRouteClear：0=撤了，1=没在出声/本来没定向，2=别的失败，3=拿不到接口
__declspec(dllexport) int  BridgeAppRouteClear(unsigned int pid);
// BridgeAppRouteGet：0=读到（out 是端点 ID），1=没有定向，2=别的失败，3=拿不到接口
__declspec(dllexport) int  BridgeAppRouteGet(unsigned int pid, wchar_t* out, int outChars);

// 读某端点"系统里存着的声道数"：停用/没插上的端点驱动不应答，但系统仍保存着它上次的格式，
// 这个值不依赖本程序的缓存，停用状态下也能读到（0 = 连这个都没有）
__declspec(dllexport) int  BridgeEndpointSavedChannels(const wchar_t* devId);

// 读该端点的驱动"声明的"最多声道数（KS 过滤器的 KSPROPERTY_PIN_DATARANGES）：
// 不需要激活端点、不切格式、不出声，停用的虚拟卡（ROOT / SWD）也能读。
// 这只是上限、不是"真能切到几声道"，且可能虚高（声明 8、实测 2），界面必须标"未验证"。
// 读不到（物理 HDA 卡只暴露卸载型接口、没插上的蓝牙卡等）给 0。
__declspec(dllexport) int  BridgeDeclaredMaxChannels(const wchar_t* devId);

// 把某端点切到 wantCh 声道。0=成功（或本来就是）；1=驱动不认这个声道数；2=拿不到端点；3=其他失败
__declspec(dllexport) int  BridgeForceChannels(const wchar_t* devId, int wantCh);

#ifdef __cplusplus
}
#endif
