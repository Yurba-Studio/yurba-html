# Shared by pack-deps.ps1 and fetch-deps.ps1: the manifest (deps.json) and the zip helpers.
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

$script:ManifestPath = Join-Path $PSScriptRoot 'deps.json'

function Read-DepsManifest {
    Get-Content -Raw -LiteralPath $script:ManifestPath | ConvertFrom-Json
}

# one package per line, the same layout as the file in git
function Write-DepsManifest($m) {
    function q([string]$s) { '"' + ($s -replace '\\', '\\' -replace '"', '\"') + '"' }
    $lines = foreach ($p in $m.packages) {
        $paths = ($p.paths | ForEach-Object { q $_ }) -join ', '
        '    { "name": ' + (q $p.name) + ', "version": ' + (q $p.version) + ', "paths": [' + $paths + '], "file": ' +
            (q $p.file) + ', "sha256": ' + (q $p.sha256) + ', "size": ' + [int64]$p.size + ' }'
    }
    $text = "{`n  `"tag`": " + (q $m.tag) + ",`n  `"packages`": [`n" + ($lines -join ",`n") + "`n  ]`n}`n"
    [IO.File]::WriteAllText($script:ManifestPath, $text, (New-Object Text.UTF8Encoding $false))
}

function Get-DepsWorkspace {
    [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..'))
}

# the package's files under $root: each path is a folder, a file or a wildcard, relative to $root
function Get-PackageFiles([string]$root, $package) {
    foreach ($rel in $package.paths) {
        $full = Join-Path $root $rel
        foreach ($item in @(Get-Item -Path $full -ErrorAction SilentlyContinue)) {
            if ($item.PSIsContainer) { Get-ChildItem -LiteralPath $item.FullName -Recurse -File }
            else { $item }
        }
    }
}

function Get-Sha256([string]$path) {
    (Get-FileHash -Algorithm SHA256 -LiteralPath $path).Hash.ToLowerInvariant()
}
