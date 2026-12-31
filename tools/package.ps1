# Collects the built plugin. Does not build and does not touch any game folder.
#   tools\package.ps1            -> build\handoff\<commit>\          (DLL, ini, SoulCollector\) for testing
#   tools\package.ps1 -Release   -> build\release\SoulCollector-<version>.zip for a mod manager
param([switch]$Release)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$dll = Join-Path $root 'build\Release\SoulCollector.dll'
if (-not (Test-Path $dll)) { throw "Not built yet: $dll" }
if (git -C $root status --porcelain --untracked-files=no) { throw 'Commit first: the package is named after the commit.' }
# The DLL must be newer than every source it is made of.
$newest = Get-ChildItem "$root\src", "$root\include", "$root\extern" -Recurse -File |
    Sort-Object LastWriteTime | Select-Object -Last 1
if ($newest.LastWriteTime -gt (Get-Item $dll).LastWriteTime) { throw "Build first: $($newest.Name) is newer than the DLL" }
$commit = git -C $root rev-parse --short HEAD

function Copy-Plugin($target) {
    New-Item -ItemType Directory -Force $target | Out-Null
    Copy-Item $dll $target -Force
    Copy-Item "$root\config\SoulCollector.ini" $target -Force
    Copy-Item "$root\data\SoulCollector" $target -Recurse -Force
}

if ($Release) {
    $version = (Get-Item $dll).VersionInfo.ProductVersion -replace '\.0$', ''
    $stage = Join-Path $root "build\release\$version-$commit"
    if (Test-Path $stage) { throw "Already there, remove it yourself: $stage" }
    Copy-Plugin "$stage\SKSE\Plugins"
    $docs = "$stage\Docs\SoulCollector"
    New-Item -ItemType Directory -Force $docs | Out-Null
    Copy-Item "$root\README.md", "$root\LICENSE", "$root\docs\CHANGELOG.md" $docs
    Copy-Item "$root\licenses" $docs -Recurse
    $zip = Join-Path $root "build\release\SoulCollector-$version.zip"
    # Not Compress-Archive: in Windows PowerShell it writes "\" into the names, the ZIP standard wants "/".
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    if (Test-Path $zip) { Remove-Item $zip }
    $archive = [IO.Compression.ZipFile]::Open($zip, 'Create')
    try {
        foreach ($file in Get-ChildItem $stage -Recurse -File | Sort-Object FullName) {
            $name = $file.FullName.Substring($stage.Length + 1).Replace('\', '/')
            [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $file.FullName, $name, 'Optimal')
        }
    } finally {
        $archive.Dispose()
    }
    Get-FileHash $zip -Algorithm MD5 | Select-Object Hash, Path | Format-List
} else {
    $out = Join-Path $root "build\handoff\$commit"
    Copy-Plugin $out
    Get-ChildItem $out -Recurse -File | Get-FileHash -Algorithm MD5 | Select-Object Hash, Path | Format-Table -AutoSize -Wrap
}
