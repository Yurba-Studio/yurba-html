# Downloads the prebuilt libraries the projects need into deps next to them (V8, ANGLE, WebRTC, NASM), so nobody has
# to build V8 or ANGLE first. The packages, their versions and SHA-256 are in deps.json; a package already in deps
# with the same SHA-256 is skipped.
#   fetch-deps.ps1 -GitBase https://github.com/<owner>     what the x64-release preset needs
#   fetch-deps.ps1 -Preset x86-lite                          what another preset needs
#   fetch-deps.ps1 -All                                      every package (ICU test data too)
#   fetch-deps.ps1 -Only angle,webrtc-x64                    some packages
#   fetch-deps.ps1 -From D:\deps-release                     from a folder with the zips instead of the web
# The zips are downloaded from <GitBase>/yurba-html/releases/download/<tag>, or from -From (a URL or a folder);
# YURBA_GIT_BASE and YURBA_DEPS_URL in the environment work too.
param([string]$Preset = 'x64-release', [string[]]$Only = @(), [switch]$All, [string]$GitBase = '',
      [string]$From = '', [string]$Deps = '', [switch]$Force)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'deps-common.ps1')

$workspace = Get-DepsWorkspace
if (-not $Deps) { $Deps = Join-Path $workspace 'deps' }
$Only = @($Only | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$m = Read-DepsManifest

if (-not $From) { $From = $env:YURBA_DEPS_URL }
if (-not $GitBase) { $GitBase = $env:YURBA_GIT_BASE }
if (-not $From -and $GitBase) { $From = "$($GitBase.TrimEnd('/'))/yurba-html/releases/download/$($m.tag)" }
if (-not $From) {
    throw "Where from? Pass -GitBase https://github.com/<owner> (the release $($m.tag) of YurbaHTML), " +
        "-From <URL or folder with the zips>, or set YURBA_GIT_BASE."
}

# what a preset needs: the V8 variant it links, and for x64 the DLLs that sit next to the programs
function Get-PresetPackages([string]$preset) {
    $list = @('v8-headers', 'nasm')
    if ($preset -like 'x86*') { $list += 'v8-x86.lite' }
    elseif ($preset -like '*-lite') { $list += 'v8-x64.lite' }
    else { $list += 'v8-x64.release' }
    if ($preset -like 'x64*') { $list += 'angle', 'webrtc-x64' }
    $list
}
$wanted = if ($All) { @($m.packages | ForEach-Object { $_.name }) }
          elseif ($Only.Count) { $Only }
          else { Get-PresetPackages $Preset }
foreach ($n in $wanted) {
    if (-not ($m.packages | Where-Object { $_.name -eq $n })) { throw "no package '$n' in deps.json" }
}

$stamps = Join-Path $Deps '.packages'
$download = Join-Path $Deps '.download'
New-Item -ItemType Directory -Force -Path $stamps, $download | Out-Null
$isUrl = $From -match '^[a-z]+://'

foreach ($p in $m.packages) {
    if ($wanted -notcontains $p.name) { continue }
    if (-not $p.file -or -not $p.sha256) { throw "$($p.name): deps.json has no zip for it yet (pack-deps.ps1)" }
    $stamp = Join-Path $stamps "$($p.name).sha256"
    if (-not $Force -and (Test-Path $stamp) -and (Get-Content -Raw $stamp).Trim() -eq $p.sha256) {
        Write-Host "$($p.name) $($p.version): already there"
        continue
    }
    $zipPath = Join-Path $download $p.file
    if (-not ((Test-Path $zipPath) -and (Get-Sha256 $zipPath) -eq $p.sha256)) {
        if ($isUrl) {
            $url = "$($From.TrimEnd('/'))/$($p.file)"
            Write-Host ("{0} {1}: downloading {2:N0} MB from {3}" -f $p.name, $p.version, ($p.size / 1MB), $url)
            & curl.exe -L --fail --retry 3 -o $zipPath $url
            if ($LASTEXITCODE -ne 0) { throw "$($p.name): download failed ($LASTEXITCODE): $url" }
        } else {
            Copy-Item -LiteralPath (Join-Path $From $p.file) -Destination $zipPath -Force
        }
        $sha = Get-Sha256 $zipPath
        if ($sha -ne $p.sha256) {
            Remove-Item -LiteralPath $zipPath -Force
            throw "$($p.name): SHA-256 $sha, deps.json says $($p.sha256)"
        }
    }
    # the old files of the package go first, so nothing of another version stays behind
    foreach ($f in @(Get-PackageFiles $Deps $p)) { Remove-Item -LiteralPath $f.FullName -Force }
    $root = (Resolve-Path $Deps).Path.TrimEnd('\') + '\'
    $zip = [IO.Compression.ZipFile]::OpenRead($zipPath)
    try {
        foreach ($e in $zip.Entries) {
            if (-not $e.Name) { continue }
            $target = [IO.Path]::GetFullPath((Join-Path $root $e.FullName))
            if (-not $target.StartsWith($root, [StringComparison]::OrdinalIgnoreCase)) {
                throw "$($p.name): $($e.FullName) is outside deps"
            }
            New-Item -ItemType Directory -Force -Path (Split-Path $target) | Out-Null
            [IO.Compression.ZipFileExtensions]::ExtractToFile($e, $target, $true)
        }
    } finally {
        $zip.Dispose()
    }
    Set-Content -LiteralPath $stamp -Value $p.sha256 -Encoding ascii
    Remove-Item -LiteralPath $zipPath -Force
    Write-Host "$($p.name) $($p.version): in $Deps"
}
