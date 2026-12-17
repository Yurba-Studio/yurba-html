# Packs the prebuilt libraries in deps (V8, ANGLE, WebRTC, NASM, ICU test data) into one zip per package for a
# GitHub release, and writes each zip's name, size and SHA-256 into deps.json. Upload the zips to the release named
# by "tag" in deps.json and commit deps.json; fetch-deps.ps1 then gets them on other machines.
#   pack-deps.ps1                       every package that is in deps
#   pack-deps.ps1 -Only v8-x64.lite     some packages
#   pack-deps.ps1 -Tag deps-2027.01.15  a new release: after rebuilding V8, ANGLE or WebRTC
param([string[]]$Only = @(), [string]$Tag = '', [string]$Deps = '', [string]$Out = '')

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'deps-common.ps1')

$workspace = Get-DepsWorkspace
if (-not $Deps) { $Deps = Join-Path $workspace 'deps' }
if (-not $Out) { $Out = Join-Path $Deps '.release' }
$Only = @($Only | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
New-Item -ItemType Directory -Force -Path $Out | Out-Null

$m = Read-DepsManifest
if ($Tag) { $m.tag = $Tag }
$root = (Resolve-Path $Deps).Path.TrimEnd('\') + '\'

foreach ($p in $m.packages) {
    if ($Only.Count -and $Only -notcontains $p.name) { continue }
    $files = @(Get-PackageFiles $Deps $p)
    if (-not $files.Count) { Write-Host "$($p.name): not in $Deps, skipped"; continue }
    $name = "$($p.name)-$($p.version).zip"
    $zipPath = Join-Path $Out $name
    if (Test-Path $zipPath) { Remove-Item -LiteralPath $zipPath -Force }
    $stream = [IO.File]::Open($zipPath, [IO.FileMode]::CreateNew)
    $zip = New-Object IO.Compression.ZipArchive($stream, [IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($f in $files) {
            # entries are relative to deps, with forward slashes
            $entry = $f.FullName.Substring($root.Length).Replace('\', '/')
            [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $f.FullName, $entry,
                [IO.Compression.CompressionLevel]::Optimal) | Out-Null
        }
    } finally {
        $zip.Dispose()
        $stream.Dispose()
    }
    $p.file = $name
    $p.size = (Get-Item -LiteralPath $zipPath).Length
    $p.sha256 = Get-Sha256 $zipPath
    $raw = ($files | Measure-Object -Sum Length).Sum
    Write-Host ([string]::Format([Globalization.CultureInfo]::InvariantCulture, "{0}: {1} files, {2:N0} MB -> {3:N0} MB", $p.name, $files.Count, ($raw / 1MB), ($p.size / 1MB)))
}

Write-DepsManifest $m
Write-Host "zips: $Out"
Write-Host "release: $($m.tag) (upload the zips there, then commit YurbaHTML/tools/deps/deps.json)"
