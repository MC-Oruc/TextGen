[CmdletBinding()]
param(
    [string]$Tag,
    [ValidateSet("CUDA13", "CUDA12", "Vulkan")]
    [string]$Backend = "CUDA13",
    [ValidateSet("Runtime", "CudaDependencies")]
    [string]$Component = "Runtime",
    [string]$InstallRoot = (Join-Path $PSScriptRoot "..\..\..\Saved\TextGen\Runtimes\Llamacpp\Win64")
)

$ErrorActionPreference = "Stop"
$repository = "ggml-org/llama.cpp"
$headers = @{ "Accept" = "application/vnd.github+json"; "X-GitHub-Api-Version" = "2022-11-28" }
$backendDirectory = switch ($Backend) {
    "CUDA13" { "cuda-13" }
    "CUDA12" { "cuda-12" }
    "Vulkan" { "vulkan" }
}
if ($Backend -eq "Vulkan" -and $Component -eq "CudaDependencies") {
    throw "Vulkan has no CUDA dependency component."
}

$releaseUri = if ([string]::IsNullOrWhiteSpace($Tag)) {
    "https://api.github.com/repos/$repository/releases/latest"
} else {
    "https://api.github.com/repos/$repository/releases/tags/$([uri]::EscapeDataString($Tag))"
}
$release = Invoke-RestMethod -Uri $releaseUri -Headers $headers
$resolvedTag = [string]$release.tag_name
$assetTag = $resolvedTag
if ($resolvedTag -match '^v\d+\.\d+\.\d+$') {
    $tagAsset = @($release.assets | Where-Object { $_.name -ceq "nightly-tag.txt" })
    if ($tagAsset.Count -ne 1) {
        throw "Stable release '$resolvedTag' does not contain exactly one nightly-tag.txt asset."
    }
    $tagFile = [System.IO.Path]::GetTempFileName()
    try {
        Invoke-WebRequest -Uri ([string]$tagAsset[0].browser_download_url) -OutFile $tagFile -Headers $headers
        $assetTag = (Get-Content -LiteralPath $tagFile -Raw).Trim()
    } finally {
        Remove-Item -LiteralPath $tagFile -Force -ErrorAction SilentlyContinue
    }
    if ($assetTag -notmatch '^b\d+$') {
        throw "Stable release '$resolvedTag' contains invalid binary tag '$assetTag'."
    }
    $release = Invoke-RestMethod -Uri "https://api.github.com/repos/$repository/releases/tags/$assetTag" -Headers $headers
    if ([string]$release.tag_name -cne $assetTag) {
        throw "Stable release '$resolvedTag' resolved to an inconsistent binary release."
    }
}
function Resolve-ReleaseAsset([string]$BackendName, [string]$AssetTag, [bool]$IsCudaDependency) {
    if (-not $IsCudaDependency -and $BackendName -eq "Vulkan") {
        $exactName = "llama-$AssetTag-bin-win-vulkan-x64.zip"
        $assetMatches = @($release.assets | Where-Object { $_.name -ceq $exactName })
        if ($assetMatches.Count -ne 1) {
            throw "Release '$resolvedTag' does not contain exactly one '$exactName' asset."
        }
        return [pscustomobject]@{
            Name = $exactName
            Url = [string]$assetMatches[0].browser_download_url
        }
    }
    $cudaMajor = if ($BackendName -eq "CUDA12") { "12" } else { "13" }
    $pattern = if ($IsCudaDependency) {
        "^cudart-llama-bin-win-cuda-$cudaMajor\.(\d+)-x64\.zip$"
    } else {
        "^llama-$([regex]::Escape($AssetTag))-bin-win-cuda-$cudaMajor\.(\d+)-x64\.zip$"
    }
    $best = $null
    $bestMinor = -1
    foreach ($asset in $release.assets) {
        if ($asset.name -cmatch $pattern) {
            $minor = [int]$Matches[1]
            if ($minor -gt $bestMinor) {
                $bestMinor = $minor
                $best = $asset
            }
        }
    }
    if ($null -eq $best) {
        throw "Release '$resolvedTag' does not contain a matching '$pattern' asset."
    }
    [pscustomobject]@{
        Name = [string]$best.name
        Url = [string]$best.browser_download_url
    }
}

function Download-Asset($Asset, [string]$Destination) {
    Invoke-WebRequest -Uri $Asset.Url -OutFile $Destination -Headers $headers
}

function Expand-SafeArchive([string]$Archive, [string]$Destination) {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip = [System.IO.Compression.ZipFile]::OpenRead($Archive)
    try {
        $prefix = [System.IO.Path]::GetFullPath($Destination + [System.IO.Path]::DirectorySeparatorChar)
        foreach ($entry in $zip.Entries) {
            $entryPath = [System.IO.Path]::GetFullPath((Join-Path $Destination $entry.FullName))
            if (-not $entryPath.StartsWith($prefix, [System.StringComparison]::OrdinalIgnoreCase)) {
                throw "Unsafe archive entry rejected: $($entry.FullName)"
            }
        }
    } finally {
        $zip.Dispose()
    }
    [System.IO.Compression.ZipFile]::ExtractToDirectory($Archive, $Destination)
}

$root = [System.IO.Path]::GetFullPath($InstallRoot)
$target = Join-Path (Join-Path $root $backendDirectory) $resolvedTag
$dependencyCache = Join-Path (Join-Path $root "_Dependencies") $backendDirectory
[System.IO.Directory]::CreateDirectory($root) | Out-Null
$runtimeAsset = if ($Component -eq "Runtime") { Resolve-ReleaseAsset $Backend $assetTag $false } else { $null }
if ($Component -eq "Runtime" -and (Test-Path -LiteralPath $target)) {
    Write-Host "llama.cpp $resolvedTag ($backendDirectory) is already installed at $target"
    exit 0
}
$staging = Join-Path $root (".staging-{0}-{1}-{2}" -f $backendDirectory, $resolvedTag, [guid]::NewGuid().ToString('N'))
[System.IO.Directory]::CreateDirectory($staging) | Out-Null

$dependencyAsset = if ($Backend -ne "Vulkan") { Resolve-ReleaseAsset $Backend $assetTag $true } else { $null }
if ($Component -eq "CudaDependencies") {
    $dependencyArchive = Join-Path $staging $dependencyAsset.Name
    $dependencyExtract = Join-Path $staging "dependency"
    [System.IO.Directory]::CreateDirectory($dependencyExtract) | Out-Null
    Download-Asset $dependencyAsset $dependencyArchive
    Expand-SafeArchive $dependencyArchive $dependencyExtract
    [System.IO.Directory]::CreateDirectory($dependencyCache) | Out-Null
    Get-ChildItem -LiteralPath $dependencyExtract -Recurse -File -Filter "*.dll" | ForEach-Object {
        $dependencyFile = $_
        Copy-Item -LiteralPath $dependencyFile.FullName -Destination (Join-Path $dependencyCache $dependencyFile.Name) -Force
        Get-ChildItem -LiteralPath (Join-Path $root $backendDirectory) -Directory -ErrorAction SilentlyContinue | ForEach-Object {
            $runtimeDirectory = $_
            Copy-Item -LiteralPath $dependencyFile.FullName -Destination (Join-Path $runtimeDirectory.FullName $dependencyFile.Name) -Force
        }
    }
    Remove-Item -LiteralPath $staging -Recurse -Force
    Write-Host "Updated llama.cpp $backendDirectory dependencies from $resolvedTag."
    exit 0
}

$runtimeArchive = Join-Path $staging $runtimeAsset.Name
$runtimeExtract = Join-Path $staging "runtime"
[System.IO.Directory]::CreateDirectory($runtimeExtract) | Out-Null
Download-Asset $runtimeAsset $runtimeArchive
Expand-SafeArchive $runtimeArchive $runtimeExtract
$server = @(Get-ChildItem -LiteralPath $runtimeExtract -Recurse -File -Filter "llama-server.exe")
if ($server.Count -ne 1) {
    throw "Package must contain exactly one llama-server.exe. Staging retained at $staging"
}
$packageRoot = $server[0].Directory.FullName
$publishRoot = Join-Path $staging "publish"
[System.IO.Directory]::CreateDirectory($publishRoot) | Out-Null
Copy-Item -LiteralPath $server[0].FullName -Destination $publishRoot
Get-ChildItem -LiteralPath $packageRoot -File -Filter "*.dll" | ForEach-Object {
    Copy-Item -LiteralPath $_.FullName -Destination $publishRoot
}

if ($dependencyAsset) {
    if (-not (Test-Path -LiteralPath $dependencyCache)) {
        $dependencyArchive = Join-Path $staging $dependencyAsset.Name
        $dependencyExtract = Join-Path $staging "dependency"
        [System.IO.Directory]::CreateDirectory($dependencyExtract) | Out-Null
        Download-Asset $dependencyAsset $dependencyArchive
        Expand-SafeArchive $dependencyArchive $dependencyExtract
        [System.IO.Directory]::CreateDirectory($dependencyCache) | Out-Null
        Get-ChildItem -LiteralPath $dependencyExtract -Recurse -File -Filter "*.dll" | ForEach-Object {
            Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $dependencyCache $_.Name)
        }
    }
    Get-ChildItem -LiteralPath $dependencyCache -File -Filter "*.dll" | ForEach-Object {
        Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $publishRoot $_.Name)
    }
}

$inventory = @(Get-ChildItem -LiteralPath $publishRoot -File | Sort-Object Name | ForEach-Object {
    [ordered]@{ name = $_.Name; size = $_.Length }
})
$manifest = [ordered]@{
    tag = $resolvedTag
    platform = "Win64"
    architecture = "x64"
    backend = $backendDirectory
    runtime_asset = $runtimeAsset.Name
    cuda_dependency_asset = if ($dependencyAsset) { $dependencyAsset.Name } else { $null }
    installed_utc = [DateTime]::UtcNow.ToString("o")
    files = $inventory
}
$manifest | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $publishRoot "runtime-manifest.json") -Encoding utf8NoBOM
[System.IO.Directory]::CreateDirectory((Split-Path -Parent $target)) | Out-Null
Move-Item -LiteralPath $publishRoot -Destination $target
Remove-Item -LiteralPath $staging -Recurse -Force
Write-Host "Installed llama.cpp $resolvedTag ($backendDirectory) to $target"
