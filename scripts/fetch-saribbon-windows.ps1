#Requires -Version 5.1
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$QtDir,
    [ValidateSet("Debug", "Release")][string]$Mode = "Release",
    [switch]$Force
)

$ErrorActionPreference = "Stop"
$qt = (Resolve-Path -LiteralPath $QtDir).Path
if (-not (Test-Path -LiteralPath (Join-Path $qt "lib\cmake\Qt6\Qt6Config.cmake"))) {
    throw "Qt 6 SDK not found at $qt"
}

$version = "2.9.8"
$sha = "285a3727efbbbc829dd5632ab13dc4234b09725bf1cc82c93b969494b81b20fd"
$root = Split-Path -Parent $PSScriptRoot
$deps = Join-Path $root "build\deps\saribbon"
$triplet = "windows-x64-" + $Mode.ToLowerInvariant()
$install = Join-Path $deps "$triplet\install"
$stamp = Join-Path $install "pano-saribbon-install.txt"
$archive = Join-Path $deps "SARibbon-v$version.tar.gz"
$libName = if ($Mode -eq "Debug") { "SARibbonBard.lib" } else { "SARibbonBar.lib" }
$header = Join-Path $install "include\SARibbonBar\SARibbonMainWindow.h"
$libPath = Join-Path $install "lib\$libName"
$stampText = "$version`n$triplet`n$qt"
if (-not $Force -and (Test-Path -LiteralPath $header) -and
    (Test-Path -LiteralPath $libPath) -and (Test-Path -LiteralPath $stamp) -and
    ((Get-Content -LiteralPath $stamp) -join "`n") -eq $stampText) {
    Write-Host "SARibbon $version already installed at $install"
    exit 0
}

New-Item -ItemType Directory -Force $deps | Out-Null
if (-not (Test-Path -LiteralPath $archive)) {
    curl.exe -fL "https://codeload.github.com/czyt1988/SARibbon/tar.gz/refs/tags/v$version" -o "$archive.tmp"
    if ($LASTEXITCODE -ne 0) { throw "SARibbon download failed." }
    Move-Item -LiteralPath "$archive.tmp" -Destination $archive
}
if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $sha) {
    throw "SHA-256 mismatch. Remove or replace $archive before retrying."
}

$work = Join-Path $deps ("source-" + [Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory $work | Out-Null
try {
    # CMake's extractor handles the Unicode filenames in the upstream archive.
    Push-Location -LiteralPath $work
    try {
        cmake -E tar xzf $archive
        if ($LASTEXITCODE -ne 0) { throw "Unable to extract $archive" }
    } finally {
        Pop-Location
    }
    cmake -S "$work\SARibbon-$version" -B "$work\build" -A x64 `
        "-DCMAKE_PREFIX_PATH=$qt" "-DCMAKE_INSTALL_PREFIX=$install" -DCMAKE_INSTALL_LIBDIR=lib `
        '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded$<$<CONFIG:Debug>:Debug>DLL' `
        -DSARIBBON_BUILD_STATIC_LIBS=ON -DSARIBBON_BUILD_EXAMPLES=OFF `
        -DBUILD_TESTS=OFF -DSARIBBON_USE_FRAMELESS_LIB=OFF `
        -DSARIBBON_QWK_AUTO_INIT_SUBMODULE=OFF -DSARIBBON_INSTALL_IN_CURRENT_DIR=OFF
    if ($LASTEXITCODE -ne 0) { throw "SARibbon CMake configuration failed." }
    cmake --build "$work\build" --config $Mode --parallel 4
    if ($LASTEXITCODE -ne 0) { throw "SARibbon build failed." }
    cmake --install "$work\build" --config $Mode
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $header) -or
        -not (Test-Path -LiteralPath $libPath)) { throw "SARibbon install failed." }
    [IO.File]::WriteAllText($stamp, $stampText + "`n", [Text.UTF8Encoding]::new($false))
} finally {
    Remove-Item -LiteralPath $work -Recurse -Force
}
