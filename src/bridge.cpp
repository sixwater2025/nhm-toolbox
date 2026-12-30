// Bridge.cpp —— 8ch 回环桥接内核（原生 C++ / WASAPI）
// 作用：把「虚拟卡端点」上的 8ch 音频原样搬到「内置声卡端点」，以 8ch/32f 提交，
//       让 Nahimic 的 SFX 在下混成 2ch 之前拿到完整 7.1，雷达才有方位。
// 特点：不动系统默认设备、不做下混、不做重采样（源 8ch 且采样率一致时按帧直搬）。
//
// 对外接口：
//   int  BridgeStart(const wchar_t* srcNeedle, const wchar_t* dstNeedle);
//   void BridgeStop();
//   int  BridgeIsRunning();
//   void BridgeGetStatus(BridgeStatus* out);
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <initguid.h>
#include <setupapi.h>
#include <devguid.h>
#include <ks.h>
#include <ksmedia.h>
#include <string>
#include <vector>
#include <cstdio>
#include <cmath>
#include "bridge.h"

// 自己定义，免得依赖 ksuser 里的符号
static const GUID SUB_FLOAT = { 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
// PCM 子类型：探"最多几声道"时必须用它（float32 会被多数端点直接否掉）
static const GUID SUB_PCM = { 0x00000001, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };

#define EXTERN extern "C" __declspec(dllexport)

// PKEY_Device_FriendlyName = {a45c254e-df1c-4efd-8020-67d146a850e0}, 14
static const PROPERTYKEY PKEY_FriendlyName = {
    { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 14
};
// 装置描述：这台机器上两个端点显示名都叫「扬声器」，只能靠描述区分
static const PROPERTYKEY PKEY_DeviceDesc = {
    { 0xb3f8fa53, 0x0004, 0x438e, { 0x90, 0x03, 0x51, 0xa4, 0x6e, 0x13, 0x9b, 0xfc } }, 6
};
// 端点上挂的 APO 名：内置声卡这里是 A-Volute.Nahimic，正好用来认目标
static const PROPERTYKEY PKEY_Apo = {
    { 0xf363df17, 0xa750, 0x4ac3, { 0xb7, 0xb5, 0x2b, 0xbe, 0xff, 0xa9, 0x08, 0x5f } }, 11
};
// 设备由谁枚举（HDAUDIO = 板载/独立声卡的硬件驱动；ROOT/SWD = 软件虚拟设备）
static const PROPERTYKEY PKEY_EnumName = {
    { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 24
};
// 端点形态：1 = 扬声器（0 网络设备 1 扬声器 2 线路 3 耳机 4 麦克 … 9 HDMI 显示器）
static const PROPERTYKEY PKEY_FormFactor = {
    { 0x1da5d803, 0xd492, 0x4edd, { 0x8c, 0x23, 0xe0, 0xc0, 0xff, 0xee, 0x7f, 0x0e } }, 0
};

static CRITICAL_SECTION gLock;
static bool gLockReady = false;

static IMMDeviceEnumerator* gEnum = nullptr;
static IMMDevice* gSrcDev = nullptr;
static IMMDevice* gDstDev = nullptr;
static IAudioClient* gCap = nullptr;
static IAudioClient* gRen = nullptr;
static IAudioCaptureClient* gCC = nullptr;
static IAudioRenderClient* gRC = nullptr;
static WAVEFORMATEX* gCapFmt = nullptr;
static WAVEFORMATEX* gDstFmt = nullptr;
static HANDLE gCapEvt = nullptr;
static HANDLE gRenEvt = nullptr;
static HANDLE gCapThread = nullptr;
static HANDLE gRenThread = nullptr;

static float* gRing = nullptr;
static int gRingCap = 0;     // 帧数
static int gWr = 0, gRd = 0, gCnt = 0, gTrim = 0;
static int gCh = 8, gRate = 48000;
static UINT gRenBuf = 0;
static UINT gCapBuf = 0;

// ---- 真实延迟：源、目标各录一路，比 5ms 包络的相关性，量出"声音真的晚到多少" ----
#define ENVB 12000                    // 12 秒 × 1ms
static short gEnvS[ENVB] = { 0 }, gEnvD[ENVB] = { 0 };
struct EnvTap { short* arr; long long bin; long accN; double acc; };
static EnvTap gTapS = { gEnvS, 0, 0, 0.0 }, gTapD = { gEnvD, 0, 0, 0.0 };
static double gMeasMs = -1;
static ULONGLONG gMeasTick = 0;      // 上一次量成功的时刻（静下来时让数多留一会儿）
static volatile LONG gMeasOk = 0;
static IAudioClient* gTap = nullptr;            // 目标端点的第二路环回
static IAudioCaptureClient* gTapCC = nullptr;
static HANDLE gTapEvt = nullptr, gTapThread = nullptr;
static UINT gTapBuf = 0;   // 探针端点自己的缓冲帧数（诊断用：它会被算进"实测延迟"里）
static WAVEFORMATEX* gTapFmt = nullptr;
static float gTapPk = 0;
static int gTapSig = 0, gTapNpk = 0;
static volatile ULONGLONG gLastAudio = 0;   // 上一次交出"有声"帧的时刻
static volatile ULONGLONG gOnset = 0;       // 上一次"静→有声"的起点
static volatile LONG gWasSilent = 1;
static volatile LONG gStopFlag = 0;
static volatile LONG gRunning = 0;
static ULONGLONG gStartTick = 0;   // 桥真正跑起来的时刻（墙钟）

static unsigned long long gIn = 0, gOut = 0, gDrop = 0, gStarve = 0;
static wchar_t gSrcName[160] = L"";
static wchar_t gDstName[160] = L"";
static wchar_t gMsg[320] = L"";

static void SetMsg(const wchar_t* s)
{
    EnterCriticalSection(&gLock);
    wcsncpy_s(gMsg, 320, s, _TRUNCATE);
    LeaveCriticalSection(&gLock);
}

static void SetMsgf(const wchar_t* fmt, ...)
{
    wchar_t buf[320];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(buf, 320, _TRUNCATE, fmt, ap);
    va_end(ap);
    SetMsg(buf);
}

static bool ContainsNoCase(const wchar_t* hay, const wchar_t* needle)
{
    if (!needle || !*needle) return false;
    std::wstring h(hay), n(needle);
    for (auto& c : h) c = (wchar_t)towlower(c);
    for (auto& c : n) c = (wchar_t)towlower(c);
    return h.find(n) != std::wstring::npos;
}

static std::wstring GetStr(IMMDevice* dev, const PROPERTYKEY& key)
{
    std::wstring r;
    IPropertyStore* ps = nullptr;
    if (FAILED(dev->OpenPropertyStore(STGM_READ, &ps)) || !ps) return r;
    PROPVARIANT v;
    PropVariantInit(&v);
    if (SUCCEEDED(ps->GetValue(key, &v)) && v.vt == VT_LPWSTR && v.pwszVal) r = v.pwszVal;
    PropVariantClear(&v);
    ps->Release();
    return r;
}

// 这张端点是不是"机器自己的扬声器"：硬件驱动(HDAUDIO) + 形态是扬声器。
// 软件虚拟卡(ROOT/SWD)和 HDMI 输出(形态=显示器)都不算，界面上标成「原生」。
static int IsBuiltinEndpoint(IMMDevice* dev)
{
    IPropertyStore* ps = nullptr;
    if (FAILED(dev->OpenPropertyStore(STGM_READ, &ps)) || !ps) return 0;
    int r = 0;
    PROPVARIANT v;
    PropVariantInit(&v);
    std::wstring enu;
    if (SUCCEEDED(ps->GetValue(PKEY_EnumName, &v)) && v.vt == VT_LPWSTR && v.pwszVal) enu = v.pwszVal;
    PropVariantClear(&v);
    PropVariantInit(&v);
    unsigned int ff = 0;
    if (SUCCEEDED(ps->GetValue(PKEY_FormFactor, &v))) {
        if (v.vt == VT_UI4) ff = v.ulVal;
        else if (v.vt == VT_UINT) ff = v.uintVal;
        else if (v.vt == VT_I4) ff = (unsigned int)v.lVal;
    }
    PropVariantClear(&v);
    ps->Release();
    if (enu == L"HDAUDIO" && ff == 1) r = 1;
    return r;
}

static std::wstring DeviceName(IMMDevice* dev)
{
    std::wstring r;
    IPropertyStore* ps = nullptr;
    if (FAILED(dev->OpenPropertyStore(STGM_READ, &ps)) || !ps) return r;
    PROPVARIANT v;
    PropVariantInit(&v);
    if (SUCCEEDED(ps->GetValue(PKEY_FriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal)
        r = v.pwszVal;
    PropVariantClear(&v);
    ps->Release();
    std::wstring desc = GetStr(dev, PKEY_DeviceDesc);
    if (!desc.empty() && ContainsNoCase(r.c_str(), desc.c_str()) == false)
        r += L" (" + desc + L")";
    return r;
}

// 匹配用文本：显示名 + 装置描述 + 挂着的 APO 名
static std::wstring DeviceText(IMMDevice* dev)
{
    return DeviceName(dev) + L" |" + GetStr(dev, PKEY_DeviceDesc) + L" |" + GetStr(dev, PKEY_Apo);
}

// 在 eRender 里找名字含 needle 的端点；skipId 用来跳过源端点本身
// （两块端点都挂着同一个 Nahimic APO，光看 APO 名会把源当成目标）
static IMMDevice* FindRender(const wchar_t* needle, bool fallbackDefault,
                             const wchar_t* skipId, std::wstring* outName)
{
    IMMDeviceCollection* col = nullptr;
    IMMDevice* found = nullptr;
    if (SUCCEEDED(gEnum->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col)) && col) {
        UINT n = 0;
        col->GetCount(&n);
        for (UINT i = 0; i < n && !found; i++) {
            IMMDevice* d = nullptr;
            if (FAILED(col->Item(i, &d)) || !d) continue;
            std::wstring nm = DeviceText(d);
            if (!ContainsNoCase(nm.c_str(), needle)) { d->Release(); continue; }
            if (skipId) {
                LPWSTR id = nullptr;
                d->GetId(&id);
                bool skip = id && wcscmp(id, skipId) == 0;
                if (id) CoTaskMemFree(id);
                if (skip) { d->Release(); continue; }
            }
            found = d;
            if (outName) *outName = DeviceName(d);
        }
        col->Release();
    }
    if (!found && fallbackDefault) {
        gEnum->GetDefaultAudioEndpoint(eRender, eConsole, &found);
        if (found && outName) *outName = DeviceName(found);
    }
    return found;
}

static int BuildFmt8(WAVEFORMATEX** out, int ch, int rate, DWORD mask)
{
    WAVEFORMATEXTENSIBLE* w = (WAVEFORMATEXTENSIBLE*)CoTaskMemAlloc(sizeof(WAVEFORMATEXTENSIBLE));
    if (!w) return -1;
    ZeroMemory(w, sizeof(*w));
    w->Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    w->Format.nChannels = (WORD)ch;
    w->Format.nSamplesPerSec = (DWORD)rate;
    w->Format.wBitsPerSample = 32;
    w->Format.nBlockAlign = (WORD)(ch * 4);
    w->Format.nAvgBytesPerSec = (DWORD)(rate * ch * 4);
    w->Format.cbSize = 22;
    w->Samples.wValidBitsPerSample = 32;
    w->dwChannelMask = mask;
    w->SubFormat = SUB_FLOAT;
    *out = (WAVEFORMATEX*)w;
    return 0;
}

static bool IsFloat32(const WAVEFORMATEX* f)
{
    if (f->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;
    if (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
        const WAVEFORMATEXTENSIBLE* e = (const WAVEFORMATEXTENSIBLE*)f;
        return IsEqualGUID(e->SubFormat, SUB_FLOAT) != 0;
    }
    return false;
}

// 1ms 一格的响度包络：只留形状，够做对时就行；格子按"墙钟毫秒"编号，两路才对齐得上
static LARGE_INTEGER gQFreq{}, gQStart{};
static void QpcInit()
{
    QueryPerformanceFrequency(&gQFreq);
    QueryPerformanceCounter(&gQStart);
}
static long long NowMsQpc()
{
    if (gQFreq.QuadPart == 0) return 0;
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (c.QuadPart - gQStart.QuadPart) * 1000LL / gQFreq.QuadPart;
}

// 正式版：不落盘（诊断时才临时改成写 %TEMP%\radar_lat.log）
static void LogTap(const char* fmt, ...) { (void)fmt; }

static void EnvFeed(EnvTap& t, const float* p, int frames, int ch, int rate)
{
    int hop = rate / 1000;
    if (hop < 4) hop = 4;
    long long now = NowMsQpc();
    if (t.bin == 0 || now - t.bin > 40 || t.bin - now > 40) t.bin = now;   // 跟墙钟对一下表
    int i = 0;
    while (i < frames) {
        int n = hop - (int)t.accN;
        if (n > frames - i) n = frames - i;
        for (int k = 0; k < n; k++) {
            const float* fr = p + (size_t)(i + k) * ch;
            for (int c = 0; c < ch; c++) {
                float v = fr[c];
                if (v < 0) v = -v;
                t.acc += v;
            }
        }
        t.accN += n;
        i += n;
        if (t.accN >= hop) {
            double e = t.acc / ((double)hop * ch) * 4000.0;
            int ei = (int)e;
            if (ei > 32000) ei = 32000;
            t.arr[t.bin % ENVB] = (short)ei;
            t.bin++;
            t.acc = 0;
            t.accN = 0;
        }
    }
}

// 每 2 秒量一次：把最近 1.2 秒的目标端包络，和 0～400ms 之前各时刻的源端包络对齐，取相关最高的那个滞后
static void MeasureNow()
{
    // 搜索窗 0~600ms（放宽：虚拟声卡自身缓冲可能有上百毫秒，收窄会把读数顶格截断）
    const int WIN = 1200, MAXL = 600;
    long long end = NowMsQpc();
    if (end < (long long)(WIN + MAXL + 10)) { LogTap("early bins S=%lld D=%lld", gTapS.bin, gTapD.bin); return; }

    double sD[1200];
    double meanD = 0;
    for (int k = 0; k < WIN; k++) {
        sD[k] = gEnvD[(end - WIN + k) % ENVB];
        meanD += sD[k];
    }
    meanD /= WIN;
    double eD = 0;
    int peakD = 0;
    for (int k = 0; k < WIN; k++) {
        double d = sD[k] - meanD;
        eD += d * d;
        if ((int)sD[k] > peakD) peakD = (int)sD[k];
    }
    // 零碎的声音（脚步、枪声）本来就是稀疏的，别按"整体响度"卡，卡峰值
    if (peakD < 60) { gMeasOk = 0; LogTap("weak D peak=%d mean=%.1f cap=%ufr ren=%ufr tap=%ufr ring=%d",
               peakD, meanD, gCapBuf, gRenBuf, gTapBuf, gCnt); return; }

    double srcMean = 0;
    int sn = WIN + MAXL;
    for (int k = 0; k < sn; k++) srcMean += gEnvS[(end - WIN - MAXL + k) % ENVB];
    srcMean /= sn;

    double bestV = -2;
    int bestL = -1;
    for (int L = 0; L <= MAXL; L++) {
        double s = 0, es = 0;
        for (int k = 0; k < WIN; k++) {
            double sv = gEnvS[(end - WIN - L + k) % ENVB] - srcMean;
            double dv = sD[k] - meanD;
            s += sv * dv;
            es += sv * sv;
        }
        if (es <= 0) continue;
        double v = s / sqrt(es * eD);
        if (v > bestV) { bestV = v; bestL = L; }
    }
    if (bestL < 0 || bestV < 0.55) { gMeasOk = 0; LogTap("lowcorr bins=%lld bestL=%d bestV=%.2f eD=%.0f cap=%ufr ren=%ufr tap=%ufr ring=%d",
               gTapD.bin, bestL, bestV, eD, gCapBuf, gRenBuf, gTapBuf, gCnt); return; }

    double ms = (double)bestL;
    {
        double mpf = gRate > 0 ? 1000.0 / (double)gRate : 0.0;
        // 探针与源端各是一个 loopback 客户端，读到的数据都比"真正播出"晚约一个 buffer：
        // 两边之差是测量上的系统误差，扣掉才是"源卡播出 → 物理卡播出"的真实链路延迟
        ms += (double)((int)gCapBuf - (int)gTapBuf) * mpf;
        if (ms < 0) ms = 0;
        LogTap("meas L=%d v=%.3f real=%.1f | cap=%ufr(%.1fms) ren=%ufr(%.1fms) tap=%ufr(%.1fms) ring=%d(%.1fms) rate=%d",
               bestL, bestV, ms,
               gCapBuf, gCapBuf * mpf, gRenBuf, gRenBuf * mpf, gTapBuf, gTapBuf * mpf,
               gCnt, gCnt * mpf, gRate);
    }
    gMeasMs = (gMeasMs < 0) ? ms : (gMeasMs * 0.65 + ms * 0.35);
    gMeasTick = GetTickCount64();
    gMeasOk = 1;
}

static DWORD WINAPI TapProc(LPVOID)
{
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    std::vector<float> tmp;
    ULONGLONG last = GetTickCount64();
    while (!gStopFlag) {
        WaitForSingleObject(gTapEvt, 10);
        for (;;) {
            UINT32 pkt = 0;
            if (FAILED(gTapCC->GetNextPacketSize(&pkt)) || pkt == 0) break;
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            if (FAILED(gTapCC->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
            if (frames) {
                int ch = gTapFmt ? (int)gTapFmt->nChannels : 2;
                int rate = gTapFmt ? (int)gTapFmt->nSamplesPerSec : 48000;
                size_t need = (size_t)frames * ch;
                if (tmp.size() < need) tmp.resize(need);
                if (flags & AUDCLNT_BUFFERFLAGS_SILENT) memset(tmp.data(), 0, need * sizeof(float));
                else memcpy(tmp.data(), data, need * sizeof(float));
                {
                    if (flags & AUDCLNT_BUFFERFLAGS_SILENT) gTapSig++;
                    float pk = 0;
                    for (size_t k = 0; k < need; k++) { float v = tmp[k]; if (v < 0) v = -v; if (v > pk) pk = v; }
                    if (pk > gTapPk) gTapPk = pk;
                    gTapNpk++;
                }
                EnvFeed(gTapD, tmp.data(), (int)frames, ch, rate);
            }
            gTapCC->ReleaseBuffer(frames);
        }
        ULONGLONG now = GetTickCount64();
        if (now - last > 1200) {
            last = now;
            LogTap("tap stat ch=%d rate=%d bin=%lld pk=%.4f sil=%d npk=%d",
                   gTapFmt ? (int)gTapFmt->nChannels : -1,
                   gTapFmt ? (int)gTapFmt->nSamplesPerSec : -1,
                   gTapD.bin, gTapPk, gTapSig, gTapNpk);
            gTapPk = 0; gTapSig = 0; gTapNpk = 0;
            MeasureNow();
        }
    }
    CoUninitialize();
    return 0;
}

static DWORD WINAPI CapProc(LPVOID)
{
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    std::vector<float> tmp;
    while (!gStopFlag) {
        WaitForSingleObject(gCapEvt, 5);
        for (;;) {
            UINT32 pkt = 0;
            if (FAILED(gCC->GetNextPacketSize(&pkt)) || pkt == 0) break;
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            if (FAILED(gCC->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
            if (frames) {
                size_t need = (size_t)frames * gCh;
                if (tmp.size() < need) tmp.resize(need);
                if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                    memset(tmp.data(), 0, need * sizeof(float));
                } else {
                    memcpy(tmp.data(), data, need * sizeof(float));
                }
                EnvFeed(gTapS, tmp.data(), (int)frames, gCh, gRate);
                EnterCriticalSection(&gLock);
                size_t s = 0;
                UINT32 remain = frames;
                while (remain) {
                    int space = gRingCap - gCnt;
                    if (space <= 0) {
                        int drop = gCnt < 4800 ? gCnt : 4800;
                        gRd = (gRd + drop) % gRingCap;
                        gCnt -= drop;
                        gDrop += drop;
                        continue;
                    }
                    int n = (int)(remain < (UINT32)space ? remain : (UINT32)space);
                    for (int i = 0; i < n; i++) {
                        memcpy(gRing + ((size_t)((gWr + i) % gRingCap)) * gCh,
                               tmp.data() + (s + i) * gCh, sizeof(float) * gCh);
                    }
                    gWr = (gWr + n) % gRingCap;
                    gCnt += n;
                    s += n;
                    remain -= n;
                }
                if (gCnt > gTrim) {
                    int drop = gCnt - gTrim;
                    gRd = (gRd + drop) % gRingCap;
                    gCnt -= drop;
                    gDrop += drop;
                }
                gIn += frames;
                LeaveCriticalSection(&gLock);
            }
            gCC->ReleaseBuffer(frames);
        }
    }
    CoUninitialize();
    return 0;
}

static DWORD WINAPI RenProc(LPVOID)
{
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    std::vector<float> tmp;
    while (!gStopFlag) {
        UINT32 pad = 0;
        if (SUCCEEDED(gRen->GetCurrentPadding(&pad))) {
            UINT32 space = gRenBuf > pad ? gRenBuf - pad : 0;
            if (space > 0) {
                int have = 0;
                size_t need = (size_t)space * gCh;
                if (tmp.size() < need) tmp.resize(need);
                EnterCriticalSection(&gLock);
                have = gCnt < (int)space ? gCnt : (int)space;
                for (int i = 0; i < have; i++) {
                    memcpy(tmp.data() + (size_t)i * gCh,
                           gRing + ((size_t)((gRd + i) % gRingCap)) * gCh, sizeof(float) * gCh);
                }
                gRd = (gRd + have) % gRingCap;
                gCnt -= have;
                LeaveCriticalSection(&gLock);

                BYTE* dst = nullptr;
                if (have > 0) {
                    if (SUCCEEDED(gRC->GetBuffer((UINT32)have, &dst)) && dst) {
                        memcpy(dst, tmp.data(), (size_t)have * gCh * sizeof(float));
                        gRC->ReleaseBuffer((UINT32)have, 0);
                        gOut += have;
                        // 记一下"刚交出去的是有声还是静音"：雷达延迟要拿新声音的起点当起算点
                        {
                            int step = gCh > 1 ? gCh : 1;
                            bool sound = false;
                            for (int k = 0; k < have * gCh; k += step) {
                                float v = tmp[k];
                                if (v > 1e-5f || v < -1e-5f) { sound = true; break; }
                            }
                            ULONGLONG now = GetTickCount64();
                            if (sound) {
                                if (gWasSilent && (gLastAudio == 0 || now - gLastAudio > 80)) gOnset = now;
                                gWasSilent = 0;
                                gLastAudio = now;
                            } else if (gLastAudio && now - gLastAudio > 80) {
                                gWasSilent = 1;
                            }
                        }
                    }
                } else {
                    // 没数据就交静音，保证流不断、时钟不漂
                    if (SUCCEEDED(gRC->GetBuffer(space, &dst)) && dst) {
                        memset(dst, 0, (size_t)space * gCh * sizeof(float));
                        gRC->ReleaseBuffer(space, 0);
                        gStarve++;
                    }
                }
            }
        }
        WaitForSingleObject(gRenEvt, 10);
    }
    CoUninitialize();
    return 0;
}

static void Cleanup()
{
    if (gTapThread) { WaitForSingleObject(gTapThread, 2000); CloseHandle(gTapThread); gTapThread = nullptr; }
    if (gTap) { gTap->Stop(); }
    if (gTap) { gTap->Release(); gTap = nullptr; }
    if (gTapCC) { gTapCC->Release(); gTapCC = nullptr; }
    if (gTapEvt) { CloseHandle(gTapEvt); gTapEvt = nullptr; }
    if (gTapFmt) { CoTaskMemFree(gTapFmt); gTapFmt = nullptr; }
    gTapS.bin = gTapD.bin = 0;
    gTapS.acc = gTapD.acc = 0.0;
    gTapS.accN = gTapD.accN = 0;
    gMeasMs = -1;
    gMeasOk = 0;
    if (gCapThread) { WaitForSingleObject(gCapThread, 2000); CloseHandle(gCapThread); gCapThread = nullptr; }
    if (gRenThread) { WaitForSingleObject(gRenThread, 2000); CloseHandle(gRenThread); gRenThread = nullptr; }
    if (gCap) { gCap->Stop(); }
    if (gRen) { gRen->Stop(); }
    if (gCapEvt) { CloseHandle(gCapEvt); gCapEvt = nullptr; }
    if (gRenEvt) { CloseHandle(gRenEvt); gRenEvt = nullptr; }
    if (gRC) { gRC->Release(); gRC = nullptr; }
    if (gCC) { gCC->Release(); gCC = nullptr; }
    if (gRen) { gRen->Release(); gRen = nullptr; }
    if (gCap) { gCap->Release(); gCap = nullptr; }
    if (gSrcDev) { gSrcDev->Release(); gSrcDev = nullptr; }
    if (gDstDev) { gDstDev->Release(); gDstDev = nullptr; }
    if (gEnum) { gEnum->Release(); gEnum = nullptr; }
    if (gCapFmt) { CoTaskMemFree(gCapFmt); gCapFmt = nullptr; }
    if (gDstFmt) { CoTaskMemFree(gDstFmt); gDstFmt = nullptr; }
    if (gRing) { free(gRing); gRing = nullptr; }
    gCapBuf = 0;
    gLastAudio = 0;
    gOnset = 0;
    gWasSilent = 1;
}

EXTERN void BridgeStop()
{
    if (!gLockReady) return;
    InterlockedExchange(&gStopFlag, 1);
    if (gRenEvt) SetEvent(gRenEvt);
    if (gCapEvt) SetEvent(gCapEvt);
    Cleanup();
    InterlockedExchange(&gRunning, 0);
    SetMsg(L"已停止");
}

EXTERN int BridgeStart(const wchar_t* srcNeedle, const wchar_t* dstNeedle)
{
    if (!gLockReady) {
        InitializeCriticalSection(&gLock);
        gLockReady = true;
    }
    if (InterlockedCompareExchange(&gRunning, 1, 0) == 1) return 1; // 已在跑

    InterlockedExchange(&gStopFlag, 0);
    gIn = gOut = gDrop = gStarve = 0;
    QpcInit();

    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) {
        SetMsg(L"COM 初始化失败");
        InterlockedExchange(&gRunning, 0);
        return -1;
    }

    hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL,
                          __uuidof(IMMDeviceEnumerator), (void**)&gEnum);
    if (FAILED(hr) || !gEnum) { SetMsg(L"拿不到音频设备枚举器"); BridgeStop(); return -2; }

    std::wstring srcName, dstName;
    gSrcDev = FindRender(srcNeedle, false, nullptr, &srcName);
    if (!gSrcDev) { SetMsgf(L"找不到虚拟卡端点（名字含「%s」）", srcNeedle); BridgeStop(); return -3; }
    LPWSTR srcId = nullptr;
    gSrcDev->GetId(&srcId);
    EnterCriticalSection(&gLock);
    wcsncpy_s(gSrcName, 160, srcName.c_str(), _TRUNCATE);
    LeaveCriticalSection(&gLock);

    gDstDev = FindRender(dstNeedle, true, srcId, &dstName);
    if (srcId) CoTaskMemFree(srcId);
    if (!gDstDev) { SetMsg(L"找不到内置声卡端点"); BridgeStop(); return -4; }
    EnterCriticalSection(&gLock);
    wcsncpy_s(gDstName, 160, dstName.c_str(), _TRUNCATE);
    LeaveCriticalSection(&gLock);

    // 源：环回采集
    hr = gSrcDev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, NULL, (void**)&gCap);
    if (FAILED(hr) || !gCap) { SetMsg(L"源端点激活失败"); BridgeStop(); return -5; }
    hr = gCap->GetMixFormat(&gCapFmt);
    if (FAILED(hr)) { SetMsg(L"源 GetMixFormat 失败"); BridgeStop(); return -6; }
    if (!IsFloat32(gCapFmt)) { SetMsg(L"源端点不是 32f 浮点格式，本测试版只搬浮点"); BridgeStop(); return -7; }

    gCh = gCapFmt->nChannels;
    gRate = (int)gCapFmt->nSamplesPerSec;
    DWORD mask = 0x63F;
    if (gCapFmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE)
        mask = ((WAVEFORMATEXTENSIBLE*)gCapFmt)->dwChannelMask;

    gCapEvt = CreateEvent(NULL, FALSE, FALSE, NULL);
    hr = gCap->Initialize(AUDCLNT_SHAREMODE_SHARED,
                          AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                          400000, 0, gCapFmt, NULL);
    if (FAILED(hr)) { SetMsgf(L"源 Initialize 失败 0x%08X", hr); BridgeStop(); return -8; }
    gCap->SetEventHandle(gCapEvt);
    gCap->GetBufferSize(&gCapBuf);   // 采集缓冲能攒多久，直接影响延迟
    hr = gCap->GetService(__uuidof(IAudioCaptureClient), (void**)&gCC);
    if (FAILED(hr) || !gCC) { SetMsg(L"源 GetService 失败"); BridgeStop(); return -9; }

    // 目标：按源声道数提交（8ch 时 Nahimic 才拿得到完整方位）
    if (BuildFmt8(&gDstFmt, gCh, gRate, mask) != 0) { SetMsg(L"构造目标格式失败"); BridgeStop(); return -10; }
    hr = gDstDev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, NULL, (void**)&gRen);
    if (FAILED(hr) || !gRen) { SetMsg(L"目标端点激活失败"); BridgeStop(); return -11; }

    hr = gRen->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                          200000, 0, gDstFmt, NULL);
    if (FAILED(hr)) {
        hr = gRen->Initialize(AUDCLNT_SHAREMODE_SHARED,
                              AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
                              | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                              200000, 0, gDstFmt, NULL);
        if (FAILED(hr)) { SetMsgf(L"目标 Initialize 失败 0x%08X", hr); BridgeStop(); return -12; }
    }
    gRenEvt = CreateEvent(NULL, FALSE, FALSE, NULL);
    gRen->SetEventHandle(gRenEvt);
    hr = gRen->GetBufferSize(&gRenBuf);
    if (FAILED(hr)) { SetMsg(L"目标 GetBufferSize 失败"); BridgeStop(); return -13; }
    hr = gRen->GetService(__uuidof(IAudioRenderClient), (void**)&gRC);
    if (FAILED(hr) || !gRC) { SetMsg(L"目标 GetService 失败"); BridgeStop(); return -14; }

    gRingCap = gRate / 2;
    gRing = (float*)malloc(sizeof(float) * (size_t)gRingCap * gCh);
    if (!gRing) { SetMsg(L"环形缓冲分配失败"); BridgeStop(); return -15; }
    gWr = gRd = gCnt = 0;
    gTrim = gRate * 40 / 1000;

    if (FAILED(gCap->Start()) || FAILED(gRen->Start())) { SetMsg(L"Start 失败"); BridgeStop(); return -16; }

    gCapThread = CreateThread(NULL, 0, CapProc, NULL, 0, NULL);
    gRenThread = CreateThread(NULL, 0, RenProc, NULL, 0, NULL);

    // 目标端点再开一路环回：拿它和源端的声音形状对齐，量真实延迟（开不起来就算了，不影响桥接）
    gTapS.bin = gTapD.bin = 0;
    gTapS.acc = gTapD.acc = 0.0;
    gTapS.accN = gTapD.accN = 0;
    memset(gEnvS, 0, sizeof(gEnvS));
    memset(gEnvD, 0, sizeof(gEnvD));
    gMeasMs = -1;
    gMeasOk = 0;
    if (SUCCEEDED(gDstDev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, NULL, (void**)&gTap)) && gTap) {
        if (SUCCEEDED(gTap->GetMixFormat(&gTapFmt)) && gTapFmt && IsFloat32(gTapFmt)) {
            gTapEvt = CreateEvent(NULL, FALSE, FALSE, NULL);
            if (gTapEvt && SUCCEEDED(gTap->Initialize(AUDCLNT_SHAREMODE_SHARED,
                    AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                    20000, 0, gTapFmt, NULL))) {
                gTap->SetEventHandle(gTapEvt);
                gTap->GetBufferSize(&gTapBuf);
                if (FAILED(gTap->GetService(__uuidof(IAudioCaptureClient), (void**)&gTapCC))) gTapCC = nullptr;
                if (gTapCC && FAILED(gTap->Start())) { gTapCC->Release(); gTapCC = nullptr; }
            }
        }
    }
    if (gTapCC) gTapThread = CreateThread(NULL, 0, TapProc, NULL, 0, NULL);
    LogTap("tap start: client=%p cc=%p thread=%p", (void*)gTap, (void*)gTapCC, (void*)gTapThread);

    gStartTick = GetTickCount64();
    SetMsgf(L"桥接中：%dch / %dHz，源「%s」→ 目标「%s」", gCh, gRate, gSrcName, gDstName);
    return 0;
}

EXTERN int BridgeIsRunning() { return (int)gRunning; }

// ================= 端点声道：读 / 切 =================
// 系统没公开"这张卡最多几声道"的查询接口，只能：拿驱动自己的端点格式当底子，
// 把声道数改掉再让 Windows 用一次 —— 驱动不认就返回错误，端点保持原样。
// 注意：部分内置声卡切 8ch 会返回 0x80070032（不支持），仍是 2ch。构造出来的 32f 格式会被一律拒
// （0x88890008），必须克隆驱动给的格式（16bit PCM + 原采样率 + 只改声道和掩码）。
static const CLSID CLSID_PolicyConfigClient2 =
{ 0x870af99c, 0x171d, 0x4f9e, { 0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9 } };
static const IID IID_IPolicyConfig2 =
{ 0xf8679f50, 0x850a, 0x41cf, { 0x9c, 0x72, 0x43, 0x0f, 0x29, 0x02, 0x90, 0xc8 } };

struct DeviceShareMode2 { int mode; };
struct IPolicyConfig2 : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, WAVEFORMATEX*, WAVEFORMATEX*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, DeviceShareMode2*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, DeviceShareMode2*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR, ERole) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
};

static int ChannelsFromFmt(const WAVEFORMATEX* f) { return f ? (int)f->nChannels : 0; }

// 探某端点最多支持几声道（2/4/6/8 里最高的那个；0 = 探不出来）
// 关键：必须用"独占模式"问。共享模式下音频引擎会替你下混，2 声道的物理卡也会
// 对 8ch 回"可以"；独占模式才是把格式交给驱动/内核引脚去校验（实际测下来内置卡
// 只认 2ch，Steam 端点认 2/4/8ch）。
EXTERN int BridgeMaxChannels(const wchar_t* devId)
{
    if (!devId || !*devId) return 0;
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool needUninit = SUCCEEDED(hr) && hr != S_FALSE;
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return 0;

    int best = 0;
    IMMDeviceEnumerator* en = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL,
                                   __uuidof(IMMDeviceEnumerator), (void**)&en)) && en) {
        IMMDevice* d = nullptr;
        if (SUCCEEDED(en->GetDevice(devId, &d)) && d) {
            IAudioClient* ac = nullptr;
            if (SUCCEEDED(d->Activate(__uuidof(IAudioClient), CLSCTX_ALL, NULL, (void**)&ac)) && ac) {
                int rate = 48000;
                WAVEFORMATEX* f = nullptr;
                if (SUCCEEDED(ac->GetMixFormat(&f)) && f) { rate = (int)f->nSamplesPerSec; CoTaskMemFree(f); }
                const int order[4] = { 8, 6, 4, 2 };
                for (int k = 0; k < 4 && !best; k++) {
                    for (int bits : { 16, 32 }) {
                        WAVEFORMATEXTENSIBLE w;
                        ZeroMemory(&w, sizeof(w));
                        int ch = order[k];
                        w.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
                        w.Format.nChannels = (WORD)ch;
                        w.Format.nSamplesPerSec = (DWORD)rate;
                        w.Format.wBitsPerSample = (WORD)bits;
                        w.Format.nBlockAlign = (WORD)(ch * bits / 8);
                        w.Format.nAvgBytesPerSec = (DWORD)(rate * w.Format.nBlockAlign);
                        w.Format.cbSize = 22;
                        w.Samples.wValidBitsPerSample = (WORD)bits;
                        w.dwChannelMask = (ch == 2) ? 0x3 : (ch == 4) ? 0x33 : (ch == 6) ? 0x3F : 0x63F;
                        w.SubFormat = SUB_PCM;
                        WAVEFORMATEX* closest = nullptr;
                        HRESULT sr = ac->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE,
                                                           (WAVEFORMATEX*)&w, &closest);
                        if (closest) CoTaskMemFree(closest);
                        if (sr == S_OK) { best = ch; break; }
                    }
                }
                ac->Release();
            }
            d->Release();
        }
        en->Release();
    }
    if (needUninit) CoUninitialize();
    return best;
}

// 启用 / 停用一个端点（等于系统声音设置里右键"启用"）。0 成功，其余失败
EXTERN int BridgeEnableEndpoint(const wchar_t* devId, int on)
{
    if (!devId || !*devId) return 3;
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool needUninit = SUCCEEDED(hr) && hr != S_FALSE;
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return 3;
    int rc = 3;
    IPolicyConfig2* pc = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_PolicyConfigClient2, NULL, CLSCTX_ALL,
                                   IID_IPolicyConfig2, (void**)&pc)) && pc) {
        rc = SUCCEEDED(pc->SetEndpointVisibility(devId, on ? 1 : 0)) ? 0 : 1;
        pc->Release();
    }
    if (needUninit) CoUninitialize();
    return rc;
}

// ---- 系统默认播放端点（"全部声音走桥接"要用）----
// role：0 常规 / 1 多媒体 / 2 通话。0=成功
EXTERN int BridgeGetDefaultEndpoint(int role, wchar_t* out, int outChars)
{
    if (!out || outChars <= 1) return 3;
    out[0] = 0;
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool needUninit = SUCCEEDED(hr) && hr != S_FALSE;
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return 3;
    int rc = 3;
    IMMDeviceEnumerator* en = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL,
                                   __uuidof(IMMDeviceEnumerator), (void**)&en)) && en) {
        IMMDevice* d = nullptr;
        if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, (ERole)role, &d)) && d) {
            LPWSTR id = nullptr;
            if (SUCCEEDED(d->GetId(&id)) && id) {
                wcsncpy_s(out, (size_t)outChars, id, _TRUNCATE);
                CoTaskMemFree(id);
                rc = 0;
            }
            d->Release();
        }
        en->Release();
    }
    if (needUninit) CoUninitialize();
    return rc;
}

// 把某个角色的默认播放端点切到 devId。0=成功，1=系统拒绝（端点不在/被停用），3=拿不到接口
EXTERN int BridgeSetDefaultOne(const wchar_t* devId, int role)
{
    if (!devId || !*devId) return 3;
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool needUninit = SUCCEEDED(hr) && hr != S_FALSE;
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return 3;
    int rc = 3;
    IPolicyConfig2* pc = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_PolicyConfigClient2, NULL, CLSCTX_ALL,
                                   IID_IPolicyConfig2, (void**)&pc)) && pc) {
        rc = SUCCEEDED(pc->SetDefaultEndpoint(devId, (ERole)role)) ? 0 : 1;
        pc->Release();
    }
    if (needUninit) CoUninitialize();
    return rc;
}

// ---- 按应用定向（音量合成器里"给单个应用指定输出"那套内部接口）----
// 行为：按 exe 持久（同一 exe 换 PID 重开还是同一张卡）；
// 设 / 清都要求该进程此刻有音频会话，否则 E_INVALIDARG；已开的声音流不会自动迁移。
static const GUID IID_AppPolicyW11 =
{ 0xab3d4648, 0xe242, 0x459f, { 0xb0, 0x2f, 0x54, 0x1c, 0x70, 0x30, 0x63, 0x24 } };
static const GUID IID_AppPolicyW10 =
{ 0x2a59116d, 0x6c4f, 0x45e0, { 0xa7, 0x4f, 0x70, 0x7e, 0x3f, 0xef, 0x92, 0x58 } };

typedef HRESULT(__stdcall* PFN_ROF)(void*, const GUID&, void**);
typedef HRESULT(__stdcall* PFN_CRS)(const wchar_t*, UINT32, void**);
typedef HRESULT(__stdcall* PFN_DELSTR)(void*);
typedef const wchar_t* (__stdcall* PFN_RAWSTR)(void*, UINT32*);
typedef HRESULT(__stdcall* PFN_APPSET)(void*, UINT32, int, int, void*);
typedef HRESULT(__stdcall* PFN_APPGET)(void*, UINT32, int, int, void**);

struct AppRoute {
    void* fac = nullptr;
    PFN_APPSET set = nullptr;
    PFN_APPGET get = nullptr;
    PFN_DELSTR delstr = nullptr;
    PFN_RAWSTR rawstr = nullptr;
    PFN_CRS crs = nullptr;
};

static bool AppRouteOpen(AppRoute* a)
{
    HMODULE cb = GetModuleHandleW(L"combase.dll");
    if (!cb) cb = LoadLibraryW(L"combase.dll");
    if (!cb) return false;
    a->crs = reinterpret_cast<PFN_CRS>(GetProcAddress(cb, "WindowsCreateString"));
    a->delstr = reinterpret_cast<PFN_DELSTR>(GetProcAddress(cb, "WindowsDeleteString"));
    a->rawstr = reinterpret_cast<PFN_RAWSTR>(GetProcAddress(cb, "WindowsGetStringRawBuffer"));
    PFN_ROF rof = reinterpret_cast<PFN_ROF>(GetProcAddress(cb, "RoGetActivationFactory"));
    if (!a->crs || !a->delstr || !a->rawstr || !rof) return false;
    void* cls = nullptr;
    if (FAILED(a->crs(L"Windows.Media.Internal.AudioPolicyConfig", 40, &cls)) || !cls) return false;
    HRESULT hr = rof(cls, IID_AppPolicyW11, &a->fac);
    if (FAILED(hr)) hr = rof(cls, IID_AppPolicyW10, &a->fac);
    a->delstr(cls);
    if (FAILED(hr) || !a->fac) return false;
    void** vt = *(void***)a->fac;
    a->set = (PFN_APPSET)vt[25];
    a->get = (PFN_APPGET)vt[26];
    return a->set && a->get;
}

static std::wstring AppPackDev(const std::wstring& devId)
{
    return L"\\\\?\\SWD#MMDEVAPI#" + devId + L"#{e6327cad-dcec-4949-ae8a-991e976a79d2}";
}
static std::wstring AppUnpackDev(const std::wstring& p)
{
    std::wstring pre = L"\\\\?\\SWD#MMDEVAPI#";
    if (p.compare(0, pre.size(), pre) != 0) return p;
    std::wstring s = p.substr(pre.size());
    size_t h = s.find(L"#{");
    if (h != std::wstring::npos) s = s.substr(0, h);
    return s;
}

// 把 pid 这个进程（同一 exe 都算）的声音钉到 devId。0=成功；1=它现在没有音频会话；2=别的失败；3=拿不到接口
EXTERN int BridgeAppRouteSet(unsigned int pid, const wchar_t* devId)
{
    if (!pid || !devId || !*devId) return 3;
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool needUninit = SUCCEEDED(hr) && hr != S_FALSE;
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return 3;
    int rc = 3;
    AppRoute a;
    if (AppRouteOpen(&a)) {
        std::wstring packed = AppPackDev(devId);
        void* hs = nullptr;
        if (SUCCEEDED(a.crs(packed.c_str(), (UINT32)packed.size(), &hs)) && hs) {
            HRESULT r = a.set(a.fac, pid, 0, 0, hs);
            a.delstr(hs);
            rc = SUCCEEDED(r) ? 0 : (r == (HRESULT)0x80070057L ? 1 : 2);
        } else rc = 2;
        ((IUnknown*)a.fac)->Release();
    }
    if (needUninit) CoUninitialize();
    return rc;
}

// 撤掉 pid 这个进程的定向。0=撤了；1=它没在出声/本来就没定向；2=别的失败；3=拿不到接口
EXTERN int BridgeAppRouteClear(unsigned int pid)
{
    if (!pid) return 3;
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool needUninit = SUCCEEDED(hr) && hr != S_FALSE;
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return 3;
    int rc = 3;
    AppRoute a;
    if (AppRouteOpen(&a)) {
        HRESULT r = a.set(a.fac, pid, 0, 0, nullptr);
        rc = SUCCEEDED(r) ? 0 : (r == (HRESULT)0x80070057L ? 1 : 2);
        ((IUnknown*)a.fac)->Release();
    }
    if (needUninit) CoUninitialize();
    return rc;
}

// 读 pid 这个进程现在被钉在哪张卡。0=读到（out 里是端点 ID）；1=没有定向/没在出声；2=别的失败；3=拿不到接口
EXTERN int BridgeAppRouteGet(unsigned int pid, wchar_t* out, int outChars)
{
    if (!out || outChars <= 1 || !pid) return 3;
    out[0] = 0;
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool needUninit = SUCCEEDED(hr) && hr != S_FALSE;
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return 3;
    int rc = 3;
    AppRoute a;
    if (AppRouteOpen(&a)) {
        void* hs = nullptr;
        HRESULT r = a.get(a.fac, pid, 0, 0, &hs);
        if (SUCCEEDED(r) && hs) {
            UINT32 len = 0;
            const wchar_t* raw = a.rawstr(hs, &len);
            if (raw) {
                wcsncpy_s(out, (size_t)outChars, AppUnpackDev(raw).c_str(), _TRUNCATE);
                rc = 0;
            } else rc = 2;
            a.delstr(hs);
        } else rc = (SUCCEEDED(r) || r == (HRESULT)0x80070057L) ? 1 : 2;   // S_OK 但没给串＝本来就没定向
        ((IUnknown*)a.fac)->Release();
    }
    if (needUninit) CoUninitialize();
    return rc;
}

// 读某端点现在的声道数；读不到给 0
EXTERN int BridgeDeviceChannels(const wchar_t* devId)
{
    if (!devId || !*devId) return 0;
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool needUninit = SUCCEEDED(hr) && hr != S_FALSE;
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return 0;
    int ch = 0;
    IMMDeviceEnumerator* en = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL,
                                   __uuidof(IMMDeviceEnumerator), (void**)&en)) && en) {
        IMMDevice* d = nullptr;
        if (SUCCEEDED(en->GetDevice(devId, &d)) && d) {
            IAudioClient* ac = nullptr;
            if (SUCCEEDED(d->Activate(__uuidof(IAudioClient), CLSCTX_ALL, NULL, (void**)&ac)) && ac) {
                WAVEFORMATEX* f = nullptr;
                if (SUCCEEDED(ac->GetMixFormat(&f)) && f) { ch = ChannelsFromFmt(f); CoTaskMemFree(f); }
                ac->Release();
            }
            d->Release();
        }
        en->Release();
    }
    if (needUninit) CoUninitialize();
    return ch;
}

// 端点被停用后驱动不再应答，问不到"最多几声道"；但系统在注册表里存着它上次的格式。
// 这个属性（PKEY_AudioEngine_DeviceFormat）就是那坨 WAVEFORMATEX，停用/拔掉都读得到。
static const PROPERTYKEY PKEY_DevFormat = {
    { 0xf19f064d, 0x082c, 0x4e27, { 0xbc, 0x73, 0x68, 0x82, 0xa1, 0xbb, 0x8e, 0x4c } }, 0
};

// 读端点"系统里存着的声道数"（停用的卡也能读）。读不到给 0
EXTERN int BridgeEndpointSavedChannels(const wchar_t* devId)
{
    if (!devId || !*devId) return 0;
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool needUninit = SUCCEEDED(hr) && hr != S_FALSE;
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return 0;
    int ch = 0;
    IMMDeviceEnumerator* en = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL,
                                   __uuidof(IMMDeviceEnumerator), (void**)&en)) && en) {
        IMMDevice* d = nullptr;
        if (SUCCEEDED(en->GetDevice(devId, &d)) && d) {
            IPropertyStore* ps = nullptr;
            if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps)) && ps) {
                PROPVARIANT pv;
                PropVariantInit(&pv);
                if (SUCCEEDED(ps->GetValue(PKEY_DevFormat, &pv)) && pv.vt == VT_BLOB &&
                    pv.blob.cbSize >= sizeof(WAVEFORMATEX))
                    ch = ChannelsFromFmt((WAVEFORMATEX*)pv.blob.pBlobData);
                PropVariantClear(&pv);
                ps->Release();
            }
            d->Release();
        }
        en->Release();
    }
    if (needUninit) CoUninitialize();
    return ch;
}

// ---- 驱动"声明"的声道范围（KS 过滤器）----
// 端点停用后驱动不应答，但它的 KS 过滤器接口还在（ROOT / SWD 虚拟卡都如此）。
// 直接问过滤器每个播放 pin 的 KSPROPERTY_PIN_DATARANGES，不激活端点、不切格式、不出声。
// 注意：读到的是"声明上限"（一条 range 的 MaximumChannels，含义是 1..N 都收），
// 不等于"真能切到 N"，而且会虚高（Nahimic 的虚拟卡声明 8、实际只有 2）。界面必须标"未验证"。
// 自己定义，免得依赖 initguid / ksguid 里的符号（mingw 下那几个 extern 常量链不过）
static const GUID G_KSCATEGORY_RENDER =
    { 0x65E8773E, 0x8F56, 0x11D0, { 0xA3, 0xB9, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96 } };
static const GUID G_KSPROPSETID_Pin =
    { 0x8C134960, 0x51AD, 0x11CF, { 0x87, 0x8A, 0x94, 0xF8, 0x01, 0xC1, 0x00, 0x00 } };
static const GUID G_KSDATAFORMAT_TYPE_AUDIO =
    { 0x73647561, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 } };

// ROOT / SWD 这类虚拟过滤器在设备管理器里没有"友好名"，但设备接口路径里带着实例名
// （root#steamstreamingspeakers#0000、swd#...#nahimic_mirroring&6&...#）。
// 所以匹配前先把两边都压成"只剩字母数字"，去掉空格/括号/连字符再比。
static std::wstring SquashForMatch(const std::wstring& s)
{
    std::wstring r;
    r.reserve(s.size());
    for (size_t i = 0; i < s.size(); i++) {
        wchar_t c = (wchar_t)towlower(s[i]);
        if (iswalnum(c)) r += c;
    }
    return r;
}

static bool WeakWord(const std::wstring& w)
{
    static const wchar_t* weak[] = { L"audio", L"device", L"sound", L"speaker", L"speakers",
                                     L"headphone", L"headphones", L"headset", L"output", L"digital" };
    for (int i = 0; i < 10; i++) if (w == weak[i]) return true;
    return false;
}

// 名字对齐：把一边拆成词（≥5 个字符、且不是 audio/device 这种谁都有的词），
// 看另一边压成字母数字后有没有这个词。ROOT / SWD 过滤器没有友好名，
// 但接口路径里有实例名（root#steamstreamingspeakers#0000 / #nahimic_mirroring&6&...），照样能认上。
static bool NameMatch(const std::wstring& a, const std::wstring& b)
{
    std::wstring hay = SquashForMatch(b);
    if (hay.size() < 5) return false;
    std::wstring cur;
    for (size_t i = 0; i <= a.size(); i++) {
        wchar_t c = (i < a.size()) ? (wchar_t)towlower(a[i]) : L' ';
        if (iswalnum(c)) { cur += c; continue; }
        if (cur.size() >= 5 && !WeakWord(cur) && hay.find(cur) != std::wstring::npos) return true;
        cur.clear();
    }
    return false;
}

static int PinDeclaredChannels(HANDLE h, ULONG pin)
{
    KSP_PIN p{};
    p.Property.Set = G_KSPROPSETID_Pin;
    p.Property.Id = KSPROPERTY_PIN_DATARANGES;
    p.Property.Flags = KSPROPERTY_TYPE_GET;
    p.PinId = pin;
    DWORD ret = 0;
    BYTE buf[8192];
    if (!DeviceIoControl(h, IOCTL_KS_PROPERTY, &p, sizeof(p), buf, sizeof(buf), &ret, NULL)) return 0;
    if (ret < sizeof(KSMULTIPLE_ITEM)) return 0;
    int maxCh = 0;
    DWORD off = sizeof(KSMULTIPLE_ITEM);
    int cnt = (int)((KSMULTIPLE_ITEM*)buf)->Count;
    for (int k = 0; k < cnt && off + sizeof(KSDATARANGE) <= ret; k++) {
        KSDATARANGE* dr = (KSDATARANGE*)(buf + off);
        if (dr->FormatSize < sizeof(KSDATARANGE) || off + dr->FormatSize > ret) break;
        if (IsEqualGUID(dr->MajorFormat, G_KSDATAFORMAT_TYPE_AUDIO) &&
            dr->FormatSize >= sizeof(KSDATARANGE_AUDIO)) {
            int ch = (int)((KSDATARANGE_AUDIO*)dr)->MaximumChannels;
            if (ch > maxCh) maxCh = ch;
        }
        off += dr->FormatSize;
    }
    return maxCh > 8 ? 8 : maxCh;      // 界面最多到 7.1
}

static int FilterDeclaredChannels(HANDLE h)
{
    KSP_PIN p{};
    p.Property.Set = G_KSPROPSETID_Pin;
    p.Property.Id = KSPROPERTY_PIN_CINSTANCES;
    p.Property.Flags = KSPROPERTY_TYPE_GET;
    KSPIN_CINSTANCES ci{};
    DWORD ret = 0;
    if (!DeviceIoControl(h, IOCTL_KS_PROPERTY, &p, sizeof(p), &ci, sizeof(ci), &ret, NULL)) return 0;
    int n = (int)ci.PossibleCount;
    int best = 0;
    for (int i = 0; i < n && i < 32; i++) {
        KSP_PIN f{};
        f.Property.Set = G_KSPROPSETID_Pin;
        f.Property.Id = KSPROPERTY_PIN_DATAFLOW;
        f.Property.Flags = KSPROPERTY_TYPE_GET;
        f.PinId = (ULONG)i;
        ULONG flow = 0;
        DWORD r2 = 0;
        if (!DeviceIoControl(h, IOCTL_KS_PROPERTY, &f, sizeof(f), &flow, sizeof(flow), &r2, NULL)) continue;
        if (flow != KSPIN_DATAFLOW_OUT) continue;          // 只看播放 pin
        int ch = PinDeclaredChannels(h, (ULONG)i);
        if (ch > best) best = ch;
    }
    return best;
}

EXTERN int BridgeDeclaredMaxChannels(const wchar_t* devId)
{
    if (!devId || !*devId) return 0;
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool needUninit = SUCCEEDED(hr) && hr != S_FALSE;
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return 0;

    // 1) 端点名字：显示名（"扬声器 (Steam Streaming Speakers)"）+ 驱动描述（"Steam Streaming Speakers"）
    std::wstring epName, epDesc;
    IMMDeviceEnumerator* en = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL,
                                   __uuidof(IMMDeviceEnumerator), (void**)&en)) && en) {
        IMMDevice* d = nullptr;
        if (SUCCEEDED(en->GetDevice(devId, &d)) && d) {
            IPropertyStore* ps = nullptr;
            if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps)) && ps) {
                PROPVARIANT pv;
                PropVariantInit(&pv);
                if (SUCCEEDED(ps->GetValue(PKEY_FriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal)
                    epName = pv.pwszVal;
                PropVariantClear(&pv);
                PropVariantInit(&pv);
                if (SUCCEEDED(ps->GetValue(PKEY_DeviceDesc, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal)
                    epDesc = pv.pwszVal;
                PropVariantClear(&pv);
                ps->Release();
            }
            d->Release();
        }
        en->Release();
    }
    if (epName.empty() && epDesc.empty()) { if (needUninit) CoUninitialize(); return 0; }

    // 2) 枚举渲染类 KS 过滤器，按名字认人，问它播放 pin 的声明
    int best = 0;
    HDEVINFO hi = SetupDiGetClassDevsW(&G_KSCATEGORY_RENDER, NULL, NULL,
                                       DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (hi != INVALID_HANDLE_VALUE) {
        for (DWORD i = 0;; i++) {
            SP_DEVICE_INTERFACE_DATA did{};
            did.cbSize = sizeof(did);
            if (!SetupDiEnumDeviceInterfaces(hi, NULL, &G_KSCATEGORY_RENDER, i, &did)) break;
            DWORD need = 0;
            SetupDiGetDeviceInterfaceDetailW(hi, &did, NULL, 0, &need, NULL);
            if (!need) continue;
            std::vector<BYTE> b(need);
            SP_DEVICE_INTERFACE_DETAIL_DATA_W* det = (SP_DEVICE_INTERFACE_DETAIL_DATA_W*)b.data();
            det->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
            SP_DEVINFO_DATA dev{};
            dev.cbSize = sizeof(dev);
            if (!SetupDiGetDeviceInterfaceDetailW(hi, &did, det, need, NULL, &dev)) continue;

            wchar_t fn[512] = L"";
            DWORD rt = 0;
            SetupDiGetDeviceRegistryPropertyW(hi, &dev, SPDRP_FRIENDLYNAME, NULL,
                                              (PBYTE)fn, sizeof(fn) - 2, &rt);
            std::wstring friendly = fn;
            std::wstring path = det->DevicePath;
            bool hit = NameMatch(friendly, epName) || NameMatch(friendly, epDesc) ||
                       NameMatch(path, epDesc) || NameMatch(epDesc, path) ||
                       NameMatch(epDesc, friendly) || NameMatch(epName, path);
            if (!hit) continue;

            HANDLE h = CreateFileW(det->DevicePath, GENERIC_READ | GENERIC_WRITE,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
            if (h == INVALID_HANDLE_VALUE)
                h = CreateFileW(det->DevicePath, GENERIC_READ,
                                FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
            if (h == INVALID_HANDLE_VALUE) continue;
            int ch = FilterDeclaredChannels(h);
            CloseHandle(h);
            if (ch > best) best = ch;
        }
        SetupDiDestroyDeviceInfoList(hi);
    }
    if (needUninit) CoUninitialize();
    return best;
}

// 把某端点切到 wantCh 声道。返回：0 成功（或本来就是）；1 驱动不认这个声道数；2 拿不到端点；3 其他失败
EXTERN int BridgeForceChannels(const wchar_t* devId, int wantCh)
{
    if (!devId || !*devId || wantCh < 1) return 3;
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool needUninit = SUCCEEDED(hr) && hr != S_FALSE;
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return 3;

    int rc = 3;
    IMMDeviceEnumerator* en = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL,
                                   __uuidof(IMMDeviceEnumerator), (void**)&en)) && en) {
        IMMDevice* d = nullptr;
        if (SUCCEEDED(en->GetDevice(devId, &d)) && d) {
            int curCh = 0;
            IAudioClient* ac = nullptr;
            if (SUCCEEDED(d->Activate(__uuidof(IAudioClient), CLSCTX_ALL, NULL, (void**)&ac)) && ac) {
                WAVEFORMATEX* f = nullptr;
                if (SUCCEEDED(ac->GetMixFormat(&f)) && f) { curCh = ChannelsFromFmt(f); CoTaskMemFree(f); }
                ac->Release();
            }
            if (curCh == wantCh) rc = 0;
            else {
                IPolicyConfig2* pc = nullptr;
                if (SUCCEEDED(CoCreateInstance(CLSID_PolicyConfigClient2, NULL, CLSCTX_ALL,
                                               IID_IPolicyConfig2, (void**)&pc)) && pc) {
                    WAVEFORMATEX* base = nullptr;
                    if (SUCCEEDED(pc->GetDeviceFormat(devId, 0, &base)) && base) {
                        WAVEFORMATEXTENSIBLE w2;
                        ZeroMemory(&w2, sizeof(w2));
                        DWORD copyBytes = sizeof(WAVEFORMATEX) + ((base->cbSize > 22) ? 22 : base->cbSize);
                        if (copyBytes > sizeof(w2)) copyBytes = sizeof(w2);
                        memcpy(&w2, base, copyBytes);
                        w2.Format.nChannels = (WORD)wantCh;
                        int bytesPerSample = (w2.Format.wBitsPerSample ? w2.Format.wBitsPerSample / 8 : 2);
                        w2.Format.nBlockAlign = (WORD)(wantCh * bytesPerSample);
                        w2.Format.nAvgBytesPerSec = w2.Format.nSamplesPerSec * w2.Format.nBlockAlign;
                        if (w2.Format.cbSize >= 22) {
                            w2.dwChannelMask = (wantCh == 1) ? 0x4 :
                                               (wantCh == 2) ? 0x3 :
                                               (wantCh == 4) ? 0x33 :
                                               (wantCh == 6) ? 0x3F : 0x63F;
                            w2.Samples.wValidBitsPerSample = w2.Format.wBitsPerSample;
                        }
                        HRESULT sr = pc->SetDeviceFormat(devId, (WAVEFORMATEX*)&w2, (WAVEFORMATEX*)&w2);
                        if (SUCCEEDED(sr)) rc = 0;
                        else if (sr == (HRESULT)0x80070032L) rc = 1;   // ERROR_NOT_SUPPORTED：驱动只到这么几声
                        else rc = (sr == (HRESULT)0x88890008L) ? 1 : 3;
                        CoTaskMemFree(base);
                    }
                    pc->Release();
                }
            }
            d->Release();
        } else rc = 2;
        en->Release();
    }
    if (needUninit) CoUninitialize();
    return rc;
}

// 枚举播放端点：每行「名字 \t 声道 \t 采样率 \t 状态码 \t 端点ID」
// 状态码：1=在用 2=已停用 4=不存在 8=未插入
EXTERN int BridgeListRender(wchar_t* out, int outChars)
{
    if (!out || outChars <= 0) return 0;
    out[0] = 0;
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool needUninit = SUCCEEDED(hr) && hr != S_FALSE;
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return 0;

    IMMDeviceEnumerator* en = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL,
                                __uuidof(IMMDeviceEnumerator), (void**)&en)) || !en) {
        if (needUninit) CoUninitialize();
        return 0;
    }
    int cnt = 0;
    std::wstring acc;
    IMMDeviceCollection* col = nullptr;
    if (SUCCEEDED(en->EnumAudioEndpoints(eRender,
            DEVICE_STATE_ACTIVE | DEVICE_STATE_DISABLED | DEVICE_STATE_UNPLUGGED, &col)) && col) {
        UINT n = 0;
        col->GetCount(&n);
        for (UINT i = 0; i < n; i++) {
            IMMDevice* d = nullptr;
            if (FAILED(col->Item(i, &d)) || !d) continue;
            std::wstring nm = DeviceName(d);
            int ch = 0, rate = 0;
            DWORD st = 0;
            d->GetState(&st);
            LPWSTR id = nullptr;
            d->GetId(&id);
            IAudioClient* ac = nullptr;
            if (SUCCEEDED(d->Activate(__uuidof(IAudioClient), CLSCTX_ALL, NULL, (void**)&ac)) && ac) {
                WAVEFORMATEX* f = nullptr;
                if (SUCCEEDED(ac->GetMixFormat(&f)) && f) {
                    ch = f->nChannels;
                    rate = f->nSamplesPerSec;
                    CoTaskMemFree(f);
                }
                ac->Release();
            }
            int builtin = IsBuiltinEndpoint(d);
            d->Release();
            wchar_t line[600];
            int maxCh = 0;
            if (st == DEVICE_STATE_ACTIVE) maxCh = BridgeMaxChannels(id ? id : L"");
            swprintf_s(line, 600, L"%s\t%d\t%d\t%lu\t%s\t%d\t%d", nm.c_str(), ch, rate,
                       (unsigned long)st, id ? id : L"", maxCh, builtin);
            if (id) CoTaskMemFree(id);
            if (!acc.empty()) acc += L"\n";
            acc += line;
            cnt++;
        }
        col->Release();
    }
    en->Release();
    if (needUninit) CoUninitialize();
    wcsncpy_s(out, outChars, acc.c_str(), _TRUNCATE);
    return cnt;
}

EXTERN void BridgeGetStatus(BridgeStatus* out)
{
    if (!out) return;
    if (!gLockReady) { ZeroMemory(out, sizeof(*out)); return; }
    EnterCriticalSection(&gLock);
    out->running = (int)gRunning;
    out->srcCh = gCh;
    out->dstCh = gCh;
    out->rate = gRate;
    out->inFrames = (long long)gIn;
    out->outFrames = (long long)gOut;
    out->dropped = (long long)gDrop;
    out->starve = (long long)gStarve;
    wcsncpy_s(out->srcName, 160, gSrcName, _TRUNCATE);
    wcsncpy_s(out->dstName, 160, gDstName, _TRUNCATE);
    wcsncpy_s(out->msg, 320, gMsg, _TRUNCATE);
    out->uptimeSec = gStartTick ? (long long)((GetTickCount64() - gStartTick) / 1000) : 0;
    double msPerFrame = gRate > 0 ? 1000.0 / (double)gRate : 0.0;
    out->latCapMs = (double)gCapBuf * msPerFrame;
    out->latRenMs = (double)gRenBuf * msPerFrame;
    out->latRingMs = (double)(gCnt > 0 ? gCnt : 0) * msPerFrame;
    out->latTotalMs = out->latCapMs + out->latRenMs + out->latRingMs;
    out->latMeasMs = gMeasMs;
    // 量到过就留 4 秒（安静下来时数别立刻消失），超过这个时长才当"没数"
    out->measOk = (int)(gMeasMs > 0 && gMeasTick && (GetTickCount64() - gMeasTick) < 4000);
    out->lastAudioMs = (unsigned long long)gLastAudio;
    out->onsetMs = (unsigned long long)gOnset;
    LeaveCriticalSection(&gLock);
}
