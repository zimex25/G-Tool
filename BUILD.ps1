# =====================================================================
#  G Tool 1.1.3 - automatic Windows build
#
#  You do NOT need Visual Studio, CMake or anything else installed.
#  If no compiler is found this downloads w64devkit (a portable MinGW
#  that needs no installation) into this folder and builds with it.
#
#  Run it by double-clicking BUILD.bat
# =====================================================================

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $root

function Say($msg, $color = "White") { Write-Host $msg -ForegroundColor $color }

# ------------------------------------------------- stop Windows freezing us
# Clicking inside a console window puts it into selection mode, and in that
# mode Windows SUSPENDS whatever is running the moment it writes anything.
# The build then sits there looking hung until you press Esc. Turning
# QuickEdit off for this one window makes that impossible. It changes nothing
# outside this window and nothing permanently.
try {
    if (-not ("GT.Con" -as [type])) {
        Add-Type -Namespace GT -Name Con -MemberDefinition @"
[DllImport("kernel32.dll", SetLastError=true)]
public static extern IntPtr GetStdHandle(int n);
[DllImport("kernel32.dll", SetLastError=true)]
public static extern bool GetConsoleMode(IntPtr h, out uint m);
[DllImport("kernel32.dll", SetLastError=true)]
public static extern bool SetConsoleMode(IntPtr h, uint m);
"@
    }
    $hIn = [GT.Con]::GetStdHandle(-10)      # STD_INPUT_HANDLE
    $mode = 0
    if ([GT.Con]::GetConsoleMode($hIn, [ref]$mode)) {
        # clear ENABLE_QUICK_EDIT_MODE (0x40), set ENABLE_EXTENDED_FLAGS (0x80)
        [void][GT.Con]::SetConsoleMode($hIn, ($mode -band (-bnot 0x40)) -bor 0x80)
    }
} catch {}

Say ""
Say "  G Tool 1.1.3 - build" "Cyan"
Say "  ====================" "Cyan"
Say ""

# TLS 1.2 for older PowerShell versions
try { [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12 } catch {}


# ---------------------------------------------------------------- compiler
$gpp = $null

$onPath = Get-Command g++ -ErrorAction SilentlyContinue
if ($onPath) {
    $gpp = $onPath.Source
    Say "Found a compiler already on PATH:" "Green"
    Say "  $gpp"
}

if (-not $gpp) {
    $local = Join-Path $root "w64devkit\bin\g++.exe"
    if (Test-Path $local) {
        $gpp = $local
        Say "Using the portable compiler from a previous run." "Green"
    }
}

if (-not $gpp) {
    Say "No C++ compiler found - downloading a portable one (about 75 MB)." "Yellow"
    Say "This happens only once; it is unpacked into this folder and nothing"
    Say "is installed on your system."
    Say ""

    $url = "https://github.com/skeeto/w64devkit/releases/download/v1.23.0/w64devkit-1.23.0.zip"
    $zip = Join-Path $root "w64devkit.zip"

    try {
        Say "Downloading..." "Yellow"
        $wc = New-Object System.Net.WebClient
        $wc.DownloadFile($url, $zip)
    } catch {
        Say ""
        Say "The download failed: $($_.Exception.Message)" "Red"
        Say ""
        Say "Download it manually instead:" "Yellow"
        Say "  $url"
        Say "and unzip it here so that this path exists:" "Yellow"
        Say "  $root\w64devkit\bin\g++.exe"
        Say "then run this script again."
        Say ""
        Read-Host "Press Enter to close"
        exit 1
    }

    Say "Unpacking..." "Yellow"
    try {
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        [System.IO.Compression.ZipFile]::ExtractToDirectory($zip, $root)
    } catch {
        Expand-Archive -Path $zip -DestinationPath $root -Force
    }
    Remove-Item $zip -ErrorAction SilentlyContinue

    $gpp = Join-Path $root "w64devkit\bin\g++.exe"
    if (-not (Test-Path $gpp)) {
        Say "Unpacked, but g++.exe is not where expected." "Red"
        Read-Host "Press Enter to close"
        exit 1
    }
    Say "Compiler ready." "Green"
}

$binDir  = Split-Path -Parent $gpp
$windres = Join-Path $binDir "windres.exe"
# gcc runs its assembler and linker (as.exe, ld.exe) from PATH
$env:PATH = "$binDir;$env:PATH"

# ---------------------------------------------------------------- sources
New-Item -ItemType Directory -Force -Path (Join-Path $root "dist") | Out-Null
$core = @(Get-ChildItem -Path (Join-Path $root "src") -Filter "gt_*.cpp" | ForEach-Object { "src\" + $_.Name })

# icon + version info + visual styles manifest
$resObj = ""
if (Test-Path $windres) {
    Say ""
    Say "Compiling resources (icon, game art)..." "Yellow"
    $resObj = "dist\gtool_res.o"
    & $windres -I src -i src\gtool.rc -o $resObj
    if ($LASTEXITCODE -ne 0) {
        Say "Resource compile failed - continuing without the icon." "Yellow"
        $resObj = ""
    }
}

Say ""
# zstd's v0.6 decoder (Asphalt Xtreme's textures), C
Say "Building zstd ..." "Yellow"
$gcc = Join-Path $binDir "gcc.exe"
$zstdObjs = @()
foreach ($z in @("zstd_v06", "zstd_err")) {
    & $gcc -O2 -Isrc\third_party\zstd\legacy -Isrc\third_party\zstd\common -Isrc\third_party\zstd -c "src\third_party\zstd\legacy\$z.c" -o "dist\$z.o"
    if ($LASTEXITCODE -ne 0) { Say "zstd did not compile - the messages above say why." "Red"; Read-Host "Press Enter to close"; exit 1 }
    $zstdObjs += "dist\$z.o"
}


$guiArgs = @("-std=c++17", "-O2", "-Isrc", "-Isrc\third_party\zstd\legacy", "-municode", "-mwindows", "-DUNICODE", "-D_UNICODE") +
           $core + @("src\main_win32.cpp") + $zstdObjs
if ($resObj) { $guiArgs += $resObj }
$guiArgs += @("-o", "dist\GTool.exe",
              "-lcomctl32", "-lcomdlg32", "-lshell32", "-lole32", "-luxtheme", "-lopengl32", "-lgdi32",
              "-static", "-static-libgcc", "-static-libstdc++")
& $gpp $guiArgs
if ($LASTEXITCODE -ne 0) {
    Say ""
    Say "The GUI build failed - the messages above say why." "Red"
    Read-Host "Press Enter to close"
    exit 1
}

Say "Building gtool_cli.exe ..." "Yellow"
$cliArgs = @("-std=c++17", "-O2", "-Isrc", "-Isrc\third_party\zstd\legacy") + $core + @("src\main_cli.cpp") + $zstdObjs + @(
            "-o", "dist\gtool_cli.exe", "-lole32", "-lshell32",
            "-static", "-static-libgcc", "-static-libstdc++")
& $gpp $cliArgs
if ($LASTEXITCODE -ne 0) { Say "CLI build failed (the GUI still built)." "Yellow" }

# the exe falls back to this file if the icon resource could not be compiled
Copy-Item (Join-Path $root "src\gtool.ico") (Join-Path $root "dist\gtool.ico") -Force -ErrorAction SilentlyContinue
Remove-Item (Join-Path $root "dist\*.o") -Force -ErrorAction SilentlyContinue

# ---------------------------------------------------------------- done
Say ""
Say "  ===========================================================" "Green"
Say "   G Tool is built and ready to use." "Green"
Say "  ===========================================================" "Green"
Say ""
Say "   dist\GTool.exe          <- double-click this"
Say "   dist\gtool_cli.exe      command line version"
Say ""
Say "   No DLLs are needed: everything is compiled in."
Say ""

$open = Read-Host "Open the dist folder now? (y/n)"
if ($open -eq "y") { Start-Process explorer.exe (Join-Path $root "dist") }
