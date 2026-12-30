# 编译「（OvO）NHM 工具箱」-> src\NHMToolbox.exe
#
# 需要 MSYS2 的 mingw64 工具链：
#   https://www.msys2.org/
#   pacman -S mingw-w64-x86_64-gcc
#
# 用法（在仓库根目录）：
#   powershell -ExecutionPolicy Bypass -File build.ps1

$ErrorActionPreference = 'Stop'

$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$src  = Join-Path $here 'src'
Set-Location $src

# 找 mingw64 的 bin
$candidates = @(
    'C:\msys64\mingw64\bin',
    'C:\msys32\mingw64\bin',
    "$env:ProgramFiles\msys64\mingw64\bin",
    'D:\msys64\mingw64\bin',
    'E:\msys64\mingw64\bin'
)
$bin = $candidates | Where-Object { Test-Path -LiteralPath (Join-Path $_ 'g++.exe') } | Select-Object -First 1
if (-not $bin) {
    throw '没找到 mingw64 的 g++.exe。请先装 MSYS2，然后 pacman -S mingw-w64-x86_64-gcc'
}

# g++ / windres 依赖同目录的 DLL（libintl 等），必须在 PATH 上
$env:PATH = $bin + ';' + $env:PATH
$gpp     = Join-Path $bin 'g++.exe'
$windres = Join-Path $bin 'windres.exe'

Write-Host "[1/2] windres app.rc -> app-res.o"
& $windres -i app.rc -o app-res.o
if ($LASTEXITCODE -ne 0) { throw 'windres 失败' }

Write-Host "[2/2] g++ 编译 + 静态链接"
& $gpp Shell.cpp bridge.cpp nahi.cpp app-res.o -o NHMToolbox.exe `
    -mwindows -municode -lgdiplus -lole32 -loleaut32 -luuid -lz `
    -lcomdlg32 -lshell32 -lsetupapi -static -s -O2
if ($LASTEXITCODE -ne 0) { throw 'g++ 失败' }

$f = Get-Item -LiteralPath 'NHMToolbox.exe'
Write-Host ('完成：{0}  {1:N0} B' -f $f.Name, $f.Length) -ForegroundColor Green
