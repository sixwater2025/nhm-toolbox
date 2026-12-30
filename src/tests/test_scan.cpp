// 验证 DetectBetter 里的“目录树找 UE 本体”逻辑
#include <windows.h>
#include <string>
#include <vector>
#include <cwctype>
#include <cstdio>
#include <utility>

static std::wstring Low(std::wstring s)
{
    for (size_t i = 0; i < s.size(); i++) s[i] = (wchar_t)towlower(s[i]);
    return s;
}

static bool FindShipping(const std::wstring& chosen, std::wstring* out)
{
    std::wstring dir = chosen.substr(0, chosen.find_last_of(L'\\'));
    std::wstring stem = chosen.substr(chosen.find_last_of(L'\\') + 1);
    size_t dot = stem.find_last_of(L'.');
    if (dot != std::wstring::npos) stem = stem.substr(0, dot);
    std::wstring stemLow = Low(stem);

    std::vector<std::pair<std::wstring, int> > dirs;
    dirs.push_back(std::make_pair(dir, 0));
    std::wstring found;
    unsigned long long foundSize = 0;
    int scanned = 0;
    for (size_t i = 0; i < dirs.size() && i < 400; i++) {
        std::wstring cur = dirs[i].first;
        int depth = dirs[i].second;
        WIN32_FIND_DATAW fd{};
        HANDLE hf = FindFirstFileW((cur + L"\\*").c_str(), &fd);
        if (hf == INVALID_HANDLE_VALUE) continue;
        do {
            if (++scanned > 4000) break;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
                if (depth < 5) dirs.push_back(std::make_pair(cur + L"\\" + fd.cFileName, depth + 1));
                continue;
            }
            std::wstring nm = fd.cFileName;
            if (nm.size() < 4 || _wcsicmp(nm.c_str() + nm.size() - 4, L".exe") != 0) continue;
            std::wstring nml = Low(nm);
            bool shipping = nml.size() > 19 && nml.rfind(L"-win64-shipping.exe") == nml.size() - 19;
            bool sameStem = nml.rfind(stemLow, 0) == 0;
            if (!(shipping && sameStem)) continue;
            unsigned long long sz = ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            if (sz <= foundSize) continue;
            foundSize = sz;
            found = cur + L"\\" + nm;
        } while (FindNextFileW(hf, &fd));
        FindClose(hf);
    }
    if (!found.empty()) { *out = found; return true; }
    return false;
}

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) return 2;
    std::wstring out;
    if (FindShipping(argv[1], &out)) {
        wprintf(L"FOUND: %ls\n", out.c_str());
        return 0;
    }
    wprintf(L"NONE\n");
    return 1;
}
