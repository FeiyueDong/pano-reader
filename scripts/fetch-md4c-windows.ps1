#Requires -Version 5.1
<#
.SYNOPSIS
    用 MSVC 编译 MD4C 静态库，并安装到 build\deps\md4c\usr。

.DESCRIPTION
    正式笔记模块 src\note\MarkdownRenderer.cpp 直接包含 <md4c-html.h> 和 <md4c.h>。
    Linux 上由发行版包提供，Windows 上没有对应包，因此本脚本：

      1. 下载固定版本（默认 tag v0.6.0）的 MD4C 源码；
      2. 只用 cl.exe 编译 md4c 与 md4c-html 两个静态库；
      3. 安装头文件和 .lib 到 build\deps\md4c\usr。

    安装后的布局（被 src/buildcfg/note.lua 的 md4c_root 使用）：

        build\deps\md4c\usr\include\md4c.h
        build\deps\md4c\usr\include\md4c-html.h
        build\deps\md4c\usr\lib\md4c.lib
        build\deps\md4c\usr\lib\md4c-html.lib

    为什么直接调用 cl 而不用 MD4C 自带的 CMakeLists：后者在 MSVC 下把 Release
    配置的 CRT 强制改成 /MT（静态 CRT），而 xmake 的 MSVC 目标默认 /MD（动态
    CRT），静态库混链不同 CRT 会埋下堆不一致的隐患。这里显式用 /MD 编译三个 .c
    文件，产出的库与 xmake 目标使用同一套运行时。

    脚本可以重复执行：源码或安装结果已存在且版本一致时跳过，-Force 强制重来。

.PARAMETER Ref
    MD4C 的 git ref（tag / 分支 / commit），默认 v0.6.0（与 docs/THIRD_PARTY_NOTICES.md 一致）。

.PARAMETER Prefix
    安装前缀，默认 <仓库>\build\deps\md4c\usr。

.PARAMETER Force
    忽略已有源码与安装结果，重新下载并编译。

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts\fetch-md4c-windows.ps1

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts\fetch-md4c-windows.ps1 -Force
#>
[CmdletBinding()]
param(
    [string]$Ref = "v0.6.0",
    [string]$Prefix,
    [switch]$Force
)

$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"

function Write-Step {
    param([string]$Message)
    Write-Host ""
    Write-Host "==> $Message" -ForegroundColor Cyan
}

function Stop-Fail {
    param([string]$Message)
    Write-Host ""
    Write-Host "错误: $Message" -ForegroundColor Red
    exit 1
}

$repoRoot = Split-Path -Parent $PSScriptRoot
if (-not $repoRoot) { Stop-Fail "无法定位仓库根目录（脚本应位于 <仓库>\scripts 下）" }

$workDir  = Join-Path $repoRoot "build\deps\md4c"
$srcDir   = Join-Path $workDir "src"
$buildDir = Join-Path $workDir "build"
if (-not $Prefix) { $Prefix = Join-Path $workDir "usr" }

$expectedFiles = @(
    (Join-Path $Prefix "include\md4c.h"),
    (Join-Path $Prefix "include\md4c-html.h"),
    (Join-Path $Prefix "lib\md4c.lib"),
    (Join-Path $Prefix "lib\md4c-html.lib")
)

$missing = @($expectedFiles | Where-Object { -not (Test-Path -LiteralPath $_) })
if ($missing.Count -eq 0 -and -not $Force) {
    Write-Host ""
    Write-Host "MD4C 已安装: $Prefix" -ForegroundColor Green
    Write-Host "如需重建，加 -Force。"
    exit 0
}

if (-not (Test-Path -LiteralPath $workDir)) {
    New-Item -ItemType Directory -Path $workDir -Force | Out-Null
}

function Find-VcVars {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path -LiteralPath $vswhere) {
        $installPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null
        if ($installPath) {
            $candidate = Join-Path $installPath.Trim() "VC\Auxiliary\Build\vcvars64.bat"
            if (Test-Path -LiteralPath $candidate) { return $candidate }
        }
    }
    foreach ($root in @("${env:ProgramFiles}\Microsoft Visual Studio", "C:\Programing\Microsoft Visual Studio")) {
        if (-not (Test-Path -LiteralPath $root)) { continue }
        $hit = Get-ChildItem -LiteralPath $root -Recurse -Depth 6 -Filter "vcvars64.bat" -File -ErrorAction SilentlyContinue |
            Select-Object -First 1
        if ($hit) { return $hit.FullName }
    }
    return $null
}

function Import-MsvcEnvironment {
    param([string]$VcVars)

    $lines = & cmd.exe /c "`"$VcVars`" >NUL 2>&1 && set"
    if ($LASTEXITCODE -ne 0 -or -not $lines) { Stop-Fail "调用失败: $VcVars" }
    foreach ($line in $lines) {
        $idx = $line.IndexOf("=")
        if ($idx -gt 0) {
            Set-Item -Path ("env:" + $line.Substring(0, $idx)) -Value $line.Substring($idx + 1)
        }
    }
}

function Get-Md4cSource {
    $stamp = Join-Path $srcDir ".md4c-ref"
    if (-not $Force -and (Test-Path -LiteralPath $stamp)) {
        $current = (Get-Content -LiteralPath $stamp -TotalCount 1).Trim()
        if ($current -eq $Ref) {
            Write-Host "复用已下载源码: $srcDir ($Ref)"
            return
        }
    }

    $url = "https://codeload.github.com/mity/md4c/tar.gz/$Ref"
    $tarball = Join-Path $workDir "md4c.tar.gz"
    $staging = Join-Path $workDir "staging"

    Write-Step "下载 $url"
    try {
        Invoke-WebRequest -Uri $url -OutFile $tarball -UseBasicParsing
    }
    catch {
        Stop-Fail "下载失败: $($_.Exception.Message)`n可以手动下载 $url 后解压到 $srcDir，再重新运行本脚本。"
    }

    Write-Step "解压源码"
    Remove-Item -LiteralPath $staging -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Path $staging -Force | Out-Null
    & tar.exe -xzf $tarball -C $staging
    if ($LASTEXITCODE -ne 0) { Stop-Fail "解压失败（需要 Windows 10 自带的 tar.exe）: $tarball" }

    $inner = Get-ChildItem -LiteralPath $staging -Directory | Select-Object -First 1
    if (-not $inner) { Stop-Fail "压缩包结构异常: $tarball" }

    Remove-Item -LiteralPath $srcDir -Recurse -Force -ErrorAction SilentlyContinue
    Move-Item -LiteralPath $inner.FullName -Destination $srcDir
    Set-Content -LiteralPath (Join-Path $srcDir ".md4c-ref") -Value $Ref -Encoding ASCII
    Remove-Item -LiteralPath $staging -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $tarball -Force -ErrorAction SilentlyContinue
}

$vcvars = Find-VcVars
if (-not $vcvars) { Stop-Fail "找不到 MSVC 的 vcvars64.bat，请安装 Visual Studio 的 C++ 桌面开发工作负载。" }

Write-Step "载入 MSVC 环境"
Write-Host "vcvars64.bat: $vcvars"
Import-MsvcEnvironment -VcVars $vcvars

if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    Stop-Fail "MSVC 环境里找不到 cl.exe。"
}

Get-Md4cSource

if (-not (Test-Path -LiteralPath (Join-Path $srcDir "src\md4c.c"))) {
    Stop-Fail "源码目录缺少 src\md4c.c: $srcDir"
}

Write-Step "编译 MD4C 静态库 (/MD)"
Write-Host "源码: $srcDir"
Write-Host "构建: $buildDir"

Remove-Item -LiteralPath $buildDir -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Path $buildDir -Force | Out-Null

$defines = @("/DMD_VERSION_MAJOR=0", "/DMD_VERSION_MINOR=6", "/DMD_VERSION_RELEASE=0")
$sources = @(
    (Join-Path $srcDir "src\md4c.c"),
    (Join-Path $srcDir "src\md4c-html.c"),
    (Join-Path $srcDir "src\entity.c")
)

Push-Location $buildDir
try {
    & cl.exe /nologo /c /O2 /MD /D_CRT_SECURE_NO_WARNINGS @defines @sources
    if ($LASTEXITCODE -ne 0) { Stop-Fail "cl.exe 编译失败。" }

    & lib.exe /nologo /OUT:md4c.lib md4c.obj
    if ($LASTEXITCODE -ne 0) { Stop-Fail "生成 md4c.lib 失败。" }

    & lib.exe /nologo /OUT:md4c-html.lib md4c-html.obj entity.obj
    if ($LASTEXITCODE -ne 0) { Stop-Fail "生成 md4c-html.lib 失败。" }
}
finally {
    Pop-Location
}

Write-Step "安装到 $Prefix"
$incDir = Join-Path $Prefix "include"
$libDir = Join-Path $Prefix "lib"
New-Item -ItemType Directory -Path $incDir -Force | Out-Null
New-Item -ItemType Directory -Path $libDir -Force | Out-Null

Copy-Item -LiteralPath (Join-Path $srcDir "src\md4c.h")       -Destination (Join-Path $incDir "md4c.h") -Force
Copy-Item -LiteralPath (Join-Path $srcDir "src\md4c-html.h")  -Destination (Join-Path $incDir "md4c-html.h") -Force
Copy-Item -LiteralPath (Join-Path $buildDir "md4c.lib")       -Destination (Join-Path $libDir "md4c.lib") -Force
Copy-Item -LiteralPath (Join-Path $buildDir "md4c-html.lib")  -Destination (Join-Path $libDir "md4c-html.lib") -Force

Write-Step "校验安装结果"
$missing = @($expectedFiles | Where-Object { -not (Test-Path -LiteralPath $_) })
if ($missing.Count -gt 0) {
    Stop-Fail ("缺少预期文件:`n  " + ($missing -join "`n  "))
}

Write-Host ""
Write-Host "MD4C 安装完成:" -ForegroundColor Green
Write-Host "  $Prefix"
foreach ($file in $expectedFiles) { Write-Host "  $file" }
Write-Host ""
Write-Host "接下来构建 PANO（xmake 默认就在这个目录找 MD4C）:"
Write-Host "  xmake f -c -p windows -a x64 -m release --qt=`"<Qt 路径>`""
Write-Host "  xmake -j4"
Write-Host ""
Write-Host "如需装到别处，设置 MD4C_ROOT 指向包含 include\ 和 lib\ 的前缀目录。"
