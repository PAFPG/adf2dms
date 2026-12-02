[CmdletBinding()]
param(
  [ValidateSet('no', 'yes')]
  [string]$Upx = 'no',
  [string]$OutputPath = 'dist',
  [switch]$RunReleaseTests,
  [ValidateSet('none', 'smoke', 'full')]
  [string]$E2E = 'smoke'
)

$ErrorActionPreference = 'Stop'
$e2eRequested = $PSBoundParameters.ContainsKey('E2E')

$repoRoot = $PSScriptRoot
Set-Location $repoRoot

. (Join-Path $repoRoot 'scripts\version-common.ps1')
Invoke-VersionedAction -RepoRoot $repoRoot -GeneratedPaths 'src\adf2dms_build_info.h' -Action {
param($releaseMetadata)
$buildNumber = $releaseMetadata.BuildNumber

$resolvedDistDir = if ([System.IO.Path]::IsPathRooted($OutputPath)) {
  $OutputPath
}
else {
  Join-Path $repoRoot $OutputPath
}

if ($Upx -eq 'yes' -and -not (Test-Path -LiteralPath (Join-Path $repoRoot 'build\upx.exe') -PathType Leaf)) {
  throw 'UPX requested, but build\upx.exe is unavailable.'
}
New-Item -ItemType Directory -Path $resolvedDistDir -Force | Out-Null

$variants = @(
  @{ Compiler = 'clang'; Toolchain = 'mingw-ucrt'; Arch = 'win64'; Optimization = 'sse2'; Output = 'adf2dms.exe' },
  @{ Compiler = 'clang'; Toolchain = 'mingw-msvcrt'; Arch = 'win32'; Optimization = 'sse2'; Output = 'adf2dms-win32.exe' },
  @{ Compiler = 'clang'; Toolchain = 'mingw-ucrt'; Arch = 'win64'; Optimization = 'sse42'; Output = 'adf2dms-sse42.exe' },
  @{ Compiler = 'clang'; Toolchain = 'mingw-ucrt'; Arch = 'win64'; Optimization = 'avx2'; Output = 'adf2dms-avx2.exe' }
)

# Remove only obsolete generated bundle names, not arbitrary output contents.
foreach ($stem in @('adf2dms-tcc', 'adf2dms-msvc', 'adf2dms-msvc-dynamic', 'adf2dms-mingw-msvcrt')) {
  foreach ($suffix in @('.exe', '-upx.exe')) {
    Remove-Item -LiteralPath (Join-Path $resolvedDistDir "$stem$suffix") -Force -ErrorAction SilentlyContinue
  }
}
if ($Upx -eq 'no') {
  foreach ($variant in $variants) {
    Remove-Item -LiteralPath (Join-Path $resolvedDistDir ($variant.Output -replace '\.exe$', '-upx.exe')) -Force -ErrorAction SilentlyContinue
  }
}

function Write-ReleaseNotes {
  param(
    [Parameter(Mandatory = $true)][string]$DistDirectory,
    [Parameter(Mandatory = $true)][object[]]$Variants
  )

  $lines = [System.Collections.Generic.List[string]]::new()
  $lines.Add('# ADF2DMS Release Assets')
  $lines.Add('')
  $lines.Add('All assets are release builds. `adf2dms.exe` is the recommended general-purpose Win64 download (Clang/MinGW UCRT, SSE2 baseline; Windows 10 or later).')
  $lines.Add('')
  $lines.Add('| File | Build options | Packaging |')
  $lines.Add('| --- | --- | --- |')

  foreach ($variant in $Variants) {
    $buildOptions = "BuildType=release; Compiler=$($variant.Compiler); Toolchain=$($variant.Toolchain); Arch=$($variant.Arch); Optimization=$($variant.Optimization)"
    $lines.Add(('| `{0}` | `{1}` | Original |' -f $variant.Output, $buildOptions))

    $baseName = [System.IO.Path]::GetFileNameWithoutExtension($variant.Output)
    $extension = [System.IO.Path]::GetExtension($variant.Output)
    $upxOutput = "$baseName-upx$extension"
    if (Test-Path -LiteralPath (Join-Path $DistDirectory $upxOutput)) {
      $lines.Add(('| `{0}` | `{1}` | UPX-compressed |' -f $upxOutput, $buildOptions))
    }
  }

  $lines.Add('')
  $lines.Add('All four variants use Clang/MinGW with `-O3 -flto`: UCRT for Win64 and MSVCRT for Win32. Win64 profiles are x86-64 (SSE2), x86-64-v2 (SSE4.2), and x86-64-v3 (AVX2). The Win32 profile uses SSE2. UPX companions are included only when requested with `-Upx yes`.')

  $releaseNotesPath = Join-Path $DistDirectory 'releases.md'
  $content = ($lines -join [Environment]::NewLine) + [Environment]::NewLine
  [System.IO.File]::WriteAllText($releaseNotesPath, $content, [System.Text.UTF8Encoding]::new($false))
  return $releaseNotesPath
}

$buildPs1 = Join-Path $repoRoot 'build.ps1'
$e2eRoot = $repoRoot
$checkoutParent = Split-Path -Leaf (Split-Path -Parent $repoRoot)
$e2eSibling = if ($E2E -eq 'full' -and $checkoutParent -ne 'private') { 'private' }
elseif ($E2E -eq 'smoke' -and $checkoutParent -eq 'private') { 'github' }
if ($e2eRequested -and $e2eSibling) {
  $e2eRoot = [IO.Path]::GetFullPath((Join-Path $repoRoot "..\..\$e2eSibling\$(Split-Path -Leaf $repoRoot)"))
}
$e2eScript = Join-Path $e2eRoot 'e2e-test.cmd'
$runE2E = $E2E -ne 'none' -and (Test-Path -LiteralPath $e2eScript -PathType Leaf)
if ($e2eRequested -and $E2E -ne 'none' -and -not $runE2E) {
  throw "E2E tests ($E2E) requested, but $e2eScript was not found. Release aborted."
}

foreach ($variant in $variants) {
  $targetPath = Join-Path $resolvedDistDir $variant.Output
  $buildParams = @{
    BuildType    = 'release'
    Compiler     = $variant.Compiler
    Toolchain    = $variant.Toolchain
    Arch         = $variant.Arch
    Optimization = $variant.Optimization
    OutputPath   = $targetPath
    Upx          = $Upx
    VersionMetadata = $releaseMetadata
  }
  Write-Host ("[release] Building {0} {1} {2}/{3} -> {4}" -f $variant.Compiler, $variant.Toolchain, $variant.Arch, $variant.Optimization, $targetPath)
  & $buildPs1 @buildParams
  if ($LASTEXITCODE -ne 0) {
    throw "Release build failed for $($variant.Compiler) $($variant.Toolchain) $($variant.Arch)/$($variant.Optimization)."
  }

  Write-Host "[release] Smoke-testing $($variant.Output)"
  Assert-VersionIdentity -ExePath $targetPath -Metadata $releaseMetadata -Arguments @()
  if ($Upx -eq 'yes') {
    Assert-VersionIdentity -ExePath ($targetPath -replace '\.exe$', '-upx.exe') -Metadata $releaseMetadata -Arguments @()
  }
  $usageOutput = (& $targetPath 2>&1 | Out-String)
  if ($LASTEXITCODE -ne 0 -or $usageOutput -notmatch 'Usage:') {
    throw "Usage smoke test failed for $($variant.Output)."
  }

  if ($variant.Output -eq 'adf2dms.exe') {
    # Convert a blank 880 KB ADF, so the recommended asset is exercised without any fixture files.
    $smokeDir = Join-Path $repoRoot ('build\release-smoke-' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $smokeDir -Force | Out-Null
    try {
      $smokeAdf = Join-Path $smokeDir 'blank.adf'
      $smokeDms = Join-Path $smokeDir 'blank.dms'
      [System.IO.File]::WriteAllBytes($smokeAdf, [byte[]]::new(901120))
      & $targetPath $smokeAdf $smokeDms | Out-Null
      if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $smokeDms -PathType Leaf) -or (Get-Item -LiteralPath $smokeDms).Length -eq 0) {
        throw 'Conversion smoke test did not produce a non-empty DMS file.'
      }
    }
    finally {
      Remove-Item -LiteralPath $smokeDir -Recurse -Force -ErrorAction SilentlyContinue
    }
  }

}

if ($runE2E) {
  $testBinary = Join-Path $resolvedDistDir 'adf2dms.exe'
  $suiteLabel = if ($e2eRequested) { $E2E } else { 'local' }
  Write-Host "[release] Running E2E tests ($suiteLabel) from $e2eRoot against $testBinary"
  Push-Location -LiteralPath $e2eRoot
  try {
    & cmd.exe /d /c .\e2e-test.cmd --exe $testBinary
    $testExitCode = $LASTEXITCODE
  }
  finally {
    Pop-Location
  }
  if ($testExitCode -ne 0) {
    throw "E2E tests failed with exit code $testExitCode. Release aborted."
  }
}
elseif ($E2E -eq 'none') {
  Write-Host '[release] Skipping E2E tests (none selected)'
}
else {
  Write-Host '[release] e2e-test.cmd not found, skipping E2E tests'
}

$releaseNotesPath = Write-ReleaseNotes -DistDirectory $resolvedDistDir -Variants $variants
Write-Host "[release] Release notes -> $releaseNotesPath"

$bundleFiles = @($variants | ForEach-Object { Join-Path $resolvedDistDir $_.Output })
if ($Upx -eq 'yes') { $bundleFiles += @($bundleFiles | ForEach-Object { $_ -replace '\.exe$', '-upx.exe' }) }
$bundleFiles += $releaseNotesPath
$manifestPath = Join-Path $repoRoot 'release-packages.psd1'
$manifest = Import-PowerShellDataFile -LiteralPath $manifestPath
foreach ($pattern in ($manifest.Common | Where-Object { $_ -ne 'releases.md' })) {
  $files = @(Get-Item -Path (Join-Path $repoRoot $pattern) -Force | ForEach-Object {
    if ($_.PSIsContainer) { Get-ChildItem -LiteralPath $_.FullName -File -Recurse -Force }
    else { $_ }
  })
  if ($files.Count -eq 0) { throw "No release assets match: $pattern" }
  foreach ($file in $files) {
    $relativePath = $file.FullName.Substring($repoRoot.Length + 1)
    $outputFile = Join-Path $resolvedDistDir $relativePath
    New-Item -ItemType Directory -Path (Split-Path -Parent $outputFile) -Force | Out-Null
    if ($file.FullName -ne [IO.Path]::GetFullPath($outputFile)) {
      Copy-Item -LiteralPath $file.FullName -Destination $outputFile -Force
    }
    $bundleFiles += $outputFile
  }
}
$packages = @(& (Join-Path $repoRoot 'scripts\package-release.ps1') `
    -SourcePath $resolvedDistDir -ManifestPath $manifestPath -BuildNumber $buildNumber -IncludeUpx:($Upx -eq 'yes'))
if ($RunReleaseTests) {
  $baselineName = "adf2dms-$buildNumber.zip"
  $baselinePackage = @($packages | Where-Object { $_.Name -eq $baselineName })
  if ($baselinePackage.Count -ne 1) {
    throw "Expected exactly one newly packaged baseline ZIP: $baselineName"
  }
  Write-Host "[release] Running Windows Sandbox smoke test for $baselineName"
  & (Join-Path $repoRoot 'scripts\invoke-sandbox-smoke.ps1') `
    -PackagePath $baselinePackage[0].FullName `
    -TestScript (Join-Path $repoRoot 'scripts\test-sandbox-release.ps1')
}
$bundleFiles += @($packages | ForEach-Object { $_.FullName })
$checksumLines = $bundleFiles | ForEach-Object { Get-Item -LiteralPath $_ } |
Sort-Object Name |
ForEach-Object {
  $relativePath = $_.FullName.Substring([IO.Path]::GetFullPath($resolvedDistDir).TrimEnd('\').Length + 1).Replace('\', '/')
  '{0} *{1}' -f (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant(), $relativePath
}
$checksumPath = Join-Path $resolvedDistDir 'SHA256SUMS.txt'
[System.IO.File]::WriteAllText($checksumPath, (($checksumLines -join "`n") + "`n"), [System.Text.UTF8Encoding]::new($false))
Write-Host "[release] SHA-256 checksums -> $checksumPath"

Write-Host ""
Write-Host "[release] All variants built in: $resolvedDistDir"
Get-ChildItem -LiteralPath $resolvedDistDir -Filter '*.exe' |
Sort-Object Name |
Select-Object Name, @{ Name = 'KB'; Expression = { [math]::Round($_.Length / 1KB, 1) } } |
Format-Table -AutoSize |
Out-Host
}
