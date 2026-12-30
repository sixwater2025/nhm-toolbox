// 把默认播放设备设回指定的端点（Nahimic 只认带自己 APO 的声卡）
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <cstdio>
#include <string>

// 未公开的 IPolicyConfig（Win7+），用来设置默认端点
static const GUID CLSID_CPolicyConfigClient =
{ 0x870af99c, 0x171d, 0x4f9e, { 0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9 } };
static const GUID IID_IPolicyConfig =
{ 0xf8679f50, 0x850a, 0x41cf, { 0x9c, 0x72, 0x43, 0x0f, 0x29, 0x02, 0x90, 0xc8 } };

struct IPolicyConfig : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, int, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, void*, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, int, long long*, long long*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, long long*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const void*, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const void*, const void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR, ERole) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, int) = 0;
};

static std::string U8(const std::wstring& w)
{
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, NULL, NULL);
    return s;
}

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) { wprintf(L"用法: setdefault.exe <端点ID>\n"); return 2; }
    FILE* fp = _wfopen(L"setdefault.txt", L"wb");
    if (!fp) return 3;

    CoInitialize(NULL);
    IPolicyConfig* pc = NULL;
    HRESULT hr = CoCreateInstance(CLSID_CPolicyConfigClient, NULL, CLSCTX_ALL, IID_IPolicyConfig, (void**)&pc);
    if (FAILED(hr) || !pc) { fprintf(fp, "创建 IPolicyConfig 失败 0x%08X\n", (unsigned)hr); fclose(fp); return 1; }

    for (int r = 0; r < 3; r++) {
        HRESULT h = pc->SetDefaultEndpoint(argv[1], (ERole)r);
        fprintf(fp, "设置角色 %d: 0x%08X %s\n", r, (unsigned)h, SUCCEEDED(h) ? "OK" : "失败");
    }
    pc->Release();
    CoUninitialize();

    // 复核
    IMMDeviceEnumerator* en = NULL;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL,
                                   __uuidof(IMMDeviceEnumerator), (void**)&en)) && en) {
        IMMDevice* dev = NULL;
        if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) && dev) {
            std::wstring name = L"?";
            IPropertyStore* ps = NULL;
            if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &ps)) && ps) {
                PROPVARIANT v; PropVariantInit(&v);
                if (SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR) name = v.pwszVal;
                PropVariantClear(&v); ps->Release();
            }
            fprintf(fp, "复核：现在默认播放 = %s\n", U8(name).c_str());
            dev->Release();
        }
        en->Release();
    }
    fclose(fp);
    return 0;
}
