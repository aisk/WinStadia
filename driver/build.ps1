# Builds the UMDF driver packages into driver\out\pkg, one folder for each
# controller the driver can present: xbox and ds4. They are left unsigned;
# install.ps1 signs the one it installs on the machine it gets installed on.
# Uses the NuGet WDK unpacked in .wdk (no system-wide WDK install needed).
$ErrorActionPreference = 'Stop'

$root = Split-Path $PSScriptRoot -Parent
$wdk = Join-Path $root '.wdk\wdk\c'
$sdkVersion = '10.0.26100.0'
$umdfVersion = '2.31'

if (-not (Test-Path $wdk)) {
    $wdkPackage = 'microsoft.windows.wdk.x64'
    $wdkPackageVersion = '10.0.26100.6584'
    # The packageHash nuget.org publishes for this version, in hex.
    $wdkPackageSha512 = '8E175D6819E1303AADDC656BDF64554ED691D0A1E66438D8D09093327D74390A64E3E01285708AF50034F6F05ACE9F278B5323BBCE2A3394865DF21F9F2389FA'
    $archive = Join-Path $root '.wdk\wdk.zip'
    New-Item -ItemType Directory -Force (Split-Path $archive) | Out-Null
    $ProgressPreference = 'SilentlyContinue'
    Invoke-WebRequest "https://api.nuget.org/v3-flatcontainer/$wdkPackage/$wdkPackageVersion/$wdkPackage.$wdkPackageVersion.nupkg" -OutFile $archive
    if ((Get-FileHash $archive -Algorithm SHA512).Hash -ne $wdkPackageSha512) {
        Remove-Item $archive
        throw 'the downloaded WDK package does not match its known hash'
    }
    Expand-Archive $archive (Join-Path $root '.wdk\wdk')
    Remove-Item $archive
}

$out = Join-Path $PSScriptRoot 'out'
$obj = Join-Path $out 'obj'
$pkg = Join-Path $out 'pkg'
Remove-Item $out -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $obj | Out-Null

# Import the MSVC x64 environment.
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'MSVC build tools not found' }
cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul 2>&1 && set" | ForEach-Object {
    if ($_ -match '^([^=]+)=(.*)$') { Set-Item "env:$($Matches[1])" $Matches[2] }
}

# hidport.h lives among the kernel headers; stage it alone so that the rest of
# the km directory cannot shadow user-mode SDK headers.
Copy-Item "$wdk\Include\$sdkVersion\km\hidport.h" $obj

$minor = $umdfVersion.Split('.')[1]
$common = 'winstadia.c', 'stadia.c', 'usb.c', 'bluetooth.c' | ForEach-Object { "$PSScriptRoot\$_" }
& cl /nologo /W4 /O2 /MT /EHsc /std:c++17 /c /D UNICODE /D _UNICODE /D _WIN32_WINNT=0x0A00 /Fo"$obj\private-gatt.obj" "$PSScriptRoot\private-gatt.cpp"
if ($LASTEXITCODE) { throw 'compiling the private GATT client failed' }
& cl /nologo /W4 /O2 /MT /c /std:c17 `
    /D UMDF_VERSION_MAJOR=2 /D UMDF_VERSION_MINOR=$minor /D UMDF_USING_NTSTATUS `
    /D UNICODE /D _UNICODE /D _WIN32_WINNT=0x0A00 `
    /I "$wdk\Include\wdf\umdf\$umdfVersion" /I $obj `
    /Fo"$obj\\" $common "$PSScriptRoot\xbox.c" "$PSScriptRoot\ds4.c"
if ($LASTEXITCODE) { throw 'compiling failed' }
$shared = 'winstadia', 'stadia', 'usb', 'bluetooth', 'private-gatt' | ForEach-Object { "$obj\$_.obj" }

# The same driver around either pad, each in a package of its own.
foreach ($pad in 'xbox', 'ds4') {
    $dir = Join-Path $pkg $pad
    New-Item -ItemType Directory -Force $dir | Out-Null
    & link /nologo /DLL /NOIMPLIB /NOEXP /OUT:"$dir\winstadia.dll" $shared "$obj\$pad.obj" `
        "$wdk\Lib\wdf\umdf\x64\$umdfVersion\WdfDriverStubUm.lib" ntdll.lib runtimeobject.lib ole32.lib cfgmgr32.lib
    if ($LASTEXITCODE) { throw "linking the $pad driver failed" }
    $inf = "$dir\winstadia-$pad.inf"
    Copy-Item "$PSScriptRoot\winstadia-$pad.inf" $inf
    # Windows only replaces an installed package when DriverVer is newer, so
    # every build gets the current date and a time-based version.
    & "$wdk\bin\$sdkVersion\x64\stampinf.exe" -f $inf -d * -v * | Out-Null
    if ($LASTEXITCODE) { throw 'stampinf failed' }
}

Write-Host "Driver packages ready: $pkg"
