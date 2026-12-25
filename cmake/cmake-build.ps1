#   cmake-build.ps1 -Preset x64-release,x86-lite [-Project <dir>] [-Target yurba_libs,...] [-Jobs 6] [-Fresh] [-Define NAME=value]
# more than 6 jobs ran cl out of heap
param([Parameter(Mandatory)][string[]]$Preset, [string]$Project = (Get-Location).Path, [string[]]$Target = @(),
      [int]$Jobs = 6, [switch]$Fresh, [string[]]$Define = @())

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path $Project).Path
if (-not (Test-Path (Join-Path $root 'CMakePresets.json'))) { throw "no CMakePresets.json in $root" }
# powershell -File passes "a,b" as one string
$presets = @($Preset | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$defines = @($Define | ForEach-Object { $_ -split ',' } | Where-Object { $_ } | ForEach-Object { "-D$_" })
$targets = @($Target | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
# for the nested builds of the projects used
$env:CMAKE_BUILD_PARALLEL_LEVEL = $Jobs

# -clean_env first undoes a developer environment set up before
function Enter-VsEnvironment([string]$arch) {
    if ($env:VSCMD_ARG_TGT_ARCH -eq $arch) { return }
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vs = & $vswhere -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath |
        Select-Object -First 1
    if (-not $vs) { throw 'Visual Studio with the C++ tools is not installed' }
    $devcmd = Join-Path $vs 'Common7\Tools\VsDevCmd.bat'
    $clean = if ($env:VSCMD_ARG_TGT_ARCH) { "`"$devcmd`" -clean_env -no_logo >nul 2>nul && " } else { '' }
    $vars = cmd /c "$clean`"$devcmd`" -arch=$arch -host_arch=x64 -no_logo >nul 2>nul && set"
    if ($LASTEXITCODE -ne 0) { throw "VsDevCmd.bat -arch=$arch failed" }
    $next = @{}
    foreach ($line in $vars) {
        if ($line -match '^([^=]+)=(.*)$') { $next[$Matches[1]] = $Matches[2] }
    }
    foreach ($name in @(Get-ChildItem env: | ForEach-Object Name)) {
        if (-not $next.ContainsKey($name)) { Remove-Item "env:$name" }
    }
    foreach ($name in $next.Keys) { [Environment]::SetEnvironmentVariable($name, $next[$name], 'Process') }
}

Push-Location $root
try {
    foreach ($p in $presets) {
        $arch = if ($p -like 'x86*') { 'x86' } else { 'x64' }
        Enter-VsEnvironment $arch
        $build = Join-Path $root "build\$p"
        if ($Fresh -or $defines -or -not (Test-Path (Join-Path $build 'build.ninja'))) {
            $configure = @('--preset', $p) + $defines
            if ($Fresh) { $configure += '--fresh' }
            & cmake @configure
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        }
        $buildArgs = @('--build', $build, '-j', $Jobs)
        if ($targets) { $buildArgs += '--target'; $buildArgs += $targets }
        & cmake @buildArgs
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    }
} finally { Pop-Location }
exit 0
