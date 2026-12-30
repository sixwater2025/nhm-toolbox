// 打印当前默认播放端点（判断 Nahimic 眼里的“当前设备”）
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <string>
#include <cstdio>

static std::string U8(const std::wstring& w)
{
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, NULL, NULL);
    return s;
}

static const wchar_t* RoleName(ERole r)
{
    switch (r) {
    case eConsole: return L"控制台";
    case eMultimedia: return L"多媒体";
    case eCommunications: return L"通信";
    }
    return L"?";
}

int wmain()
{
    FILE* fp = _wfopen(L"defaultdev.txt", L"wb");
    if (!fp) return 3;

    CoInitialize(NULL);
    IMMDeviceEnumerator* en = NULL;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL,
                                  __uuidof(IMMDeviceEnumerator), (void**)&en);
    if (FAILED(hr) || !en) { fprintf(fp, "枚举器创建失败 0x%08X\n", (unsigned)hr); fclose(fp); return 1; }

    for (int isRender = 1; isRender >= 0; isRender--) {
        fprintf(fp, "== %s ==\n", isRender ? U8(L"播放(Render)").c_str() : U8(L"录音(Capture)").c_str());
        EDataFlow flow = isRender ? eRender : eCapture;
        for (int r = 0; r < 3; r++) {
            IMMDevice* dev = NULL;
            if (SUCCEEDED(en->GetDefaultAudioEndpoint(flow, (ERole)r, &dev)) && dev) {
                LPWSTR id = NULL;
                dev->GetId(&id);
                std::wstring name = L"?";
                IPropertyStore* ps = NULL;
                if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &ps)) && ps) {
                    PROPVARIANT v;
                    PropVariantInit(&v);
                    if (SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR)
                        name = v.pwszVal;
                    PropVariantClear(&v);
                    ps->Release();
                }
                fprintf(fp, "  [%s] %s  (%s)\n", U8(RoleName((ERole)r)).c_str(), U8(name).c_str(),
                        id ? U8(id).c_str() : "");
                if (id) CoTaskMemFree(id);
                dev->Release();
            } else {
                fprintf(fp, "  [%s] 没有默认设备\n", U8(RoleName((ERole)r)).c_str());
            }
        }
    }
    en->Release();
    CoUninitialize();
    fclose(fp);
    return 0;
}
