[CmdletBinding()]
param(
  [ValidateSet('dev', 'release', 'memwatch', 'unit', 'asan')]
  [string]$BuildType = 'dev',

  [ValidateSet('TCC', 'clang')]
  [string]$Compiler = 'TCC',

  [ValidateSet('win32', 'win64')]
  [string]$Arch = 'win64',

  [ValidateSet('native', 'sse2', 'sse42', 'avx2')]
  [string]$Optimization = 'native',

  [ValidateSet('msvc', 'mingw-ucrt', 'mingw-msvcrt')]
  [string]$Toolchain = 'mingw-ucrt',

  [ValidateSet('static', 'dynamic')]
  [string]$MsvcRuntime = 'static',

  [ValidateSet('no', 'yes')]
  [string]$Upx = 'no',

  [string]$OutputPath,
  [hashtable]$VersionMetadata
)

$ErrorActionPreference = 'Stop'

$repoRoot = $PSScriptRoot
Set-Location $repoRoot

$buildDir = Join-Path $repoRoot 'build'
$upxExe = Join-Path $buildDir 'upx.exe'
$exeName = 'adf2dms.exe'
$buildInfoHeader = Join-Path $repoRoot 'src\adf2dms_build_info.h'

$sourceFiles = @(
  'src\main.c',
  'src\cli.c',
  'src\adf_bitmap.c',
  'src\buffer.c',
  'src\bit_writer.c',
  'src\checksum.c',
  'src\heavy.c',
  'src\lz_search.c',
  'src\rle.c',
  'src\deep.c',
  'src\lz_position.c',
  'src\medium.c',
  'src\quick.c',
  'src\file_io.c',
  'src\encoder.c'
)

function Invoke-ExternalCommand {
  param(
    [Parameter(Mandatory = $true)][string]$FilePath,
    [string[]]$Arguments = @(),
    [Parameter(Mandatory = $true)][string]$FailureMessage
  )

  & $FilePath @Arguments
  if ($LASTEXITCODE -ne 0) {
    throw $FailureMessage
  }
}

function Get-ConfiguredEnvironmentVariable {
  param([Parameter(Mandatory = $true)][string]$Name)

  $configured = [Environment]::GetEnvironmentVariable($Name, [EnvironmentVariableTarget]::Process)
  if (-not $configured) {
    $configured = [Environment]::GetEnvironmentVariable($Name, [EnvironmentVariableTarget]::User)
  }
  return $configured
}

function Resolve-ConfiguredCommand {
  param(
    [Parameter(Mandatory = $true)][string]$EnvironmentVariable,
    [Parameter(Mandatory = $true)][string]$CommandName,
    [Parameter(Mandatory = $true)][string]$FailureMessage
  )

  $configured = Get-ConfiguredEnvironmentVariable -Name $EnvironmentVariable
  if ($configured) {
    if (Test-Path -LiteralPath $configured -PathType Leaf) {
      return (Resolve-Path -LiteralPath $configured).Path
    }

    $configuredCommand = Get-Command $configured -ErrorAction SilentlyContinue
    if ($configuredCommand) {
      return $configuredCommand.Source
    }

    throw "$EnvironmentVariable is set to '$configured', but that command could not be resolved. Set it to a valid executable or clear it to use PATH."
  }

  $command = Get-Command $CommandName -ErrorAction SilentlyContinue
  if ($command) {
    return $command.Source
  }

  throw $FailureMessage
}

function Resolve-Tcc {
  $environmentVariable = if ($Arch -eq 'win32') { 'TCC_x86' } else { 'TCC_x64' }
  if (-not (Get-ConfiguredEnvironmentVariable -Name $environmentVariable)) {
    throw "$environmentVariable must point to the matching TCC executable."
  }

  return Resolve-ConfiguredCommand -EnvironmentVariable $environmentVariable -CommandName 'tcc.exe' -FailureMessage "$environmentVariable must point to the matching TCC executable."
}

function Resolve-Clang {
  $environmentVariable = switch ($Toolchain) {
    'mingw-ucrt' { 'CLANG_MINGW_UCRT' }
    'mingw-msvcrt' { 'CLANG_MINGW_MSVCRT' }
    default { 'CLANG_MSVC' }
  }

  if ($Toolchain -ne 'msvc' -and -not (Get-ConfiguredEnvironmentVariable -Name $environmentVariable)) {
    throw "$environmentVariable must point to the matching llvm-mingw bin\clang.exe."
  }
  $path = Resolve-ConfiguredCommand -EnvironmentVariable $environmentVariable -CommandName 'clang.exe' -FailureMessage "Clang not found. Configure $environmentVariable."
  $triple = (& $path -print-target-triple | Out-String).Trim()
  $expected = if ($Toolchain -eq 'msvc') { 'windows-msvc' } else { 'windows-gnu' }
  if ($LASTEXITCODE -ne 0 -or $triple -notmatch "$expected$") {
    throw "Target mismatch: $environmentVariable must select a $expected compiler; got '$triple'."
  }
  if ($BuildType -eq 'asan') {
    $cpu = if ($Arch -eq 'win32') { 'i386' } else { 'x86_64' }
    $prefix = if ($Toolchain -eq 'msvc') { '' } else { 'lib' }
    $dllName = "${prefix}clang_rt.asan_dynamic-$cpu.dll"
    $runtimeDir = (& $path '-print-runtime-dir' | Out-String).Trim()
    $bin = Split-Path -Parent $path
    $candidates = @(
      (Join-Path $runtimeDir $dllName),
      (Join-Path $bin $dllName),
      (Join-Path $bin "..\i686-w64-mingw32\bin\$dllName")
    )
    $script:asanRuntime = $candidates | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
    if (-not $script:asanRuntime) { throw "ASan runtime $dllName is unavailable for $Toolchain/$Arch." }
  }
  return $path
}

function Resolve-OutputPath {
  if ($OutputPath) {
    if ([System.IO.Path]::IsPathRooted($OutputPath)) {
      return $OutputPath
    }
    return Join-Path $repoRoot $OutputPath
  }

  $mingwSuffix = if ($Compiler -ne 'clang') {
    ''
  }
  else {
    switch ($Toolchain) {
      'mingw-ucrt' { '-mingw-ucrt' }
      'mingw-msvcrt' { '-mingw-msvcrt' }
      default { '' }
    }
  }
  $tccSuffix = if ($Compiler -eq 'TCC' -and $Arch -eq 'win32') { '-tcc-x86' } else { '' }

  switch ($BuildType) {
    'dev' {
      return Join-Path $buildDir "adf2dms$mingwSuffix$tccSuffix.exe"
    }
    'release' {
      $compilerName = $Compiler.ToLowerInvariant()
      return Join-Path $buildDir ("adf2dms-release-{0}{1}-{2}-{3}.exe" -f $compilerName, $mingwSuffix, $Arch, $Optimization)
    }
    'memwatch' {
      if ($mingwSuffix -or $tccSuffix) {
        return Join-Path $buildDir "adf2dms$mingwSuffix$tccSuffix-memwatch.exe"
      }
      return Join-Path $buildDir $exeName
    }
    'asan' {
      return Join-Path $buildDir 'adf2dms-asan.exe'
    }
  }
}

function New-OutputDirectory {
  param([Parameter(Mandatory = $true)][string]$Path)

  $parent = Split-Path -Parent $Path
  if ($parent -and -not (Test-Path -LiteralPath $parent)) {
    New-Item -ItemType Directory -Path $parent -Force | Out-Null
  }
}

function Get-ClangArchFlags {
  [string[]]$targetFlags = if ($Arch -eq 'win32') {
    if ($Toolchain -ne 'msvc') { @('--target=i686-w64-windows-gnu') } else { @('--target=i686-pc-windows-msvc') }
  }
  else {
    if ($Toolchain -ne 'msvc') { @('--target=x86_64-w64-windows-gnu') } else { @('--target=x86_64-pc-windows-msvc') }
  }

  switch ($Arch) {
    'win64' {
      switch ($Optimization) {
        'native' { return $targetFlags + @('-march=native') }
        'sse2' { return $targetFlags + @('-march=x86-64', '-mtune=generic') }
        'sse42' { return $targetFlags + @('-march=x86-64-v2', '-mtune=generic') }
        'avx2' { return $targetFlags + @('-march=x86-64-v3', '-mtune=generic') }
      }
    }
    'win32' {
      switch ($Optimization) {
        'native' { return $targetFlags + @('-march=native') }
        'sse2' { return $targetFlags + @('-msse2', '-mfpmath=sse') }
        'sse42' { return $targetFlags + @('-mssse3', '-msse4.2', '-mpopcnt') }
        'avx2' { return $targetFlags + @('-mavx2', '-mfma', '-mbmi', '-mbmi2') }
      }
    }
  }

  throw "Unsupported architecture/optimization: Arch=$Arch Optimization=$Optimization"
}

function Get-OptimizationDefine {
  if ($BuildType -eq 'dev') {
    if ($Compiler -eq 'TCC') {
      return '-DADF2DMS_BUILD_OPT_O2'
    }
    return '-DADF2DMS_BUILD_OPT_O1'
  }

  if ($BuildType -eq 'memwatch') {
    return '-DADF2DMS_BUILD_OPT_O0'
  }

  if ($Compiler -eq 'TCC') {
    return '-DADF2DMS_BUILD_OPT_O2'
  }

  switch ($Optimization) {
    'native' { return '-DADF2DMS_BUILD_OPT_NATIVE' }
    'sse2' { return '-DADF2DMS_BUILD_OPT_SSE2' }
    'sse42' { return '-DADF2DMS_BUILD_OPT_SSE42' }
    'avx2' { return '-DADF2DMS_BUILD_OPT_AVX2' }
  }
}

function Get-BuildMetadataDefines {
  if ($Compiler -eq 'TCC') {
    return @('-DADF2DMS_BUILD_ABI_TCC', '-DADF2DMS_BUILD_CRT_TCC')
  }

  switch ($Toolchain) {
    'msvc' {
      $crtDefine = if ($MsvcRuntime -eq 'dynamic') {
        '-DADF2DMS_BUILD_CRT_DYNAMIC'
      }
      else {
        '-DADF2DMS_BUILD_CRT_STATIC'
      }
      return @('-DADF2DMS_BUILD_ABI_MSVC', $crtDefine)
    }
    'mingw-ucrt' {
      return @('-DADF2DMS_BUILD_ABI_MINGW', '-DADF2DMS_BUILD_CRT_UCRT')
    }
    'mingw-msvcrt' {
      return @('-DADF2DMS_BUILD_ABI_MINGW', '-DADF2DMS_BUILD_CRT_MSVCRT')
    }
  }

  throw "Unsupported build ABI: Compiler=$Compiler Toolchain=$Toolchain"
}

function Get-ClangFlags {
  $flags = @('-std=c99', '-D_CRT_SECURE_NO_WARNINGS', '-fuse-ld=lld')
  $flags += (Get-BuildMetadataDefines)
  if ($Toolchain -eq 'msvc') {
    $runtime = if ($MsvcRuntime -eq 'dynamic') { 'dll' } else { 'static' }
    $flags += "-fms-runtime-lib=$runtime"
  }

  switch ($BuildType) {
    'dev' {
      $flags += @('-O1', '-g', '-DADF2DMS_BUILD_DEBUG', (Get-OptimizationDefine))
    }
    'release' {
      $flags += @('-O3', '-flto', '-fuse-ld=lld', '-ffunction-sections', '-fdata-sections', (Get-OptimizationDefine))
      if ($Toolchain -ne 'msvc') {
        $flags += @('-Wl,--gc-sections', '-s')
      }
      else {
        $flags += @('-Wl,/OPT:REF', '-Wl,/OPT:ICF')
      }
    }
    'memwatch' {
      $flags += @('-O0', '-g', '-DADF2DMS_BUILD_DEBUG', '-DMEMWATCH', '-DMEMWATCH_STDIO', (Get-OptimizationDefine))
    }
    'asan' {
      $flags += @('-O1', '-g', '-fsanitize=address', '-fno-omit-frame-pointer', '-DADF2DMS_BUILD_DEBUG', '-DADF2DMS_BUILD_OPT_O1')
    }
  }

  return $flags + (Get-ClangArchFlags)
}

function Get-TccFlags {
  $architectureFlag = if ($Arch -eq 'win32') { '-m32' } else { '-m64' }
  $flags = @('-std=c99', $architectureFlag, '-D_CRT_SECURE_NO_WARNINGS') + (Get-BuildMetadataDefines)

  switch ($BuildType) {
    'dev' {
      return $flags + @('-O2', '-DADF2DMS_BUILD_DEBUG', (Get-OptimizationDefine))
    }
    'release' {
      return $flags + @('-O2', (Get-OptimizationDefine))
    }
    'memwatch' {
      return $flags + @('-O0', '-g', '-DADF2DMS_BUILD_DEBUG', '-DMEMWATCH', '-DMEMWATCH_STDIO', (Get-OptimizationDefine))
    }
  }
}

function Compress-WithUpx {
  param([Parameter(Mandatory = $true)][string]$Source)

  if ($Upx -ne 'yes') {
    return
  }

  if (-not (Test-Path -LiteralPath $upxExe)) {
    throw "UPX requested, but upx.exe was not found at $upxExe."
  }

  $nameNoExt = [System.IO.Path]::GetFileNameWithoutExtension($Source)
  $extension = [System.IO.Path]::GetExtension($Source)
  $upxOutput = Join-Path (Split-Path -Parent $Source) "$nameNoExt-upx$extension"
  Remove-Item -LiteralPath $upxOutput -Force -ErrorAction SilentlyContinue

  & $upxExe --brute -qq "-o$upxOutput" $Source
  if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $upxOutput)) {
    throw "UPX compression failed for $Source."
  }
}

function Assert-Configuration {
  if ($BuildType -eq 'unit') {
    throw 'Unit builds are unsupported: this project has no unit suite. Use e2e-test.cmd for E2E tests.'
  }
  if ($BuildType -eq 'asan' -and $Compiler -ne 'clang') {
    throw 'ASan builds require -Compiler clang.'
  }
  if ($Compiler -eq 'TCC' -and $Optimization -ne 'native') {
    throw 'TCC supports only -Optimization native (its normal baseline, not host-specific SIMD).'
  }
  if ($BuildType -eq 'asan' -and $Upx -eq 'yes') {
    throw 'ASan builds cannot be compressed with UPX.'
  }
  if ($Upx -eq 'yes' -and -not (Test-Path -LiteralPath $upxExe -PathType Leaf)) {
    throw "UPX requested, but upx.exe was not found at $upxExe."
  }
  if ($MsvcRuntime -eq 'dynamic' -and ($Compiler -ne 'clang' -or $Toolchain -ne 'msvc')) {
    throw '-MsvcRuntime applies only to clang builds using -Toolchain msvc.'
  }
}

Assert-Configuration
. (Join-Path $repoRoot 'scripts\version-common.ps1')
Invoke-VersionedAction -RepoRoot $repoRoot -GeneratedPaths 'src\adf2dms_build_info.h' -Metadata $VersionMetadata -Action {
  param($metadata)
  Write-VersionHeader -Path $buildInfoHeader -Metadata $metadata -Prefix 'ADF2DMS'
$resolvedOutputPath = Resolve-OutputPath
New-OutputDirectory -Path $resolvedOutputPath
Remove-Item -LiteralPath $resolvedOutputPath -Force -ErrorAction SilentlyContinue

try {
  if ($Compiler -eq 'TCC') {
    $compilerPath = Resolve-Tcc
    $compileFlags = Get-TccFlags
    $sources = $sourceFiles
  }
  else {
    $compilerPath = Resolve-Clang
    $compileFlags = Get-ClangFlags
    $sources = $sourceFiles
  }

  Write-Host "[build] Building $BuildType $Compiler $Arch/$Optimization -> $resolvedOutputPath"
  Write-Host "[build] Compiler: $compilerPath"
  if ($BuildType -eq 'memwatch') {
    $memwatchObject = Join-Path $buildDir ("memwatch-{0}-{1}-{2}.obj" -f $Compiler.ToLowerInvariant(), $Toolchain, $Arch)
    Remove-Item -LiteralPath $memwatchObject -Force -ErrorAction SilentlyContinue
    Invoke-ExternalCommand -FilePath $compilerPath -Arguments ($compileFlags + @('-c', 'src\memwatch.c', '-o', $memwatchObject)) -FailureMessage "$Compiler memwatch runtime build failed."
    $arguments = $compileFlags + @('-include', 'src\memwatch_include.h') + $sources + @($memwatchObject, '-o', $resolvedOutputPath)
  }
  else {
    $arguments = $compileFlags + $sources + @('-o', $resolvedOutputPath)
  }
  Invoke-ExternalCommand -FilePath $compilerPath -Arguments $arguments -FailureMessage "$Compiler $BuildType build failed."

  if (-not (Test-Path -LiteralPath $resolvedOutputPath)) {
    throw "Compiler completed without producing $resolvedOutputPath."
  }
  if ($BuildType -eq 'asan') {
    $runtimeOutput = Join-Path (Split-Path -Parent $resolvedOutputPath) (Split-Path -Leaf $asanRuntime)
    if ([IO.Path]::GetFullPath($asanRuntime) -ne [IO.Path]::GetFullPath($runtimeOutput)) {
      Copy-Item -LiteralPath $asanRuntime -Destination $runtimeOutput -Force
    }
    if ($Toolchain -ne 'msvc') {
      foreach ($name in @('libc++.dll', 'libunwind.dll')) {
        $dependency = Join-Path (Split-Path -Parent $asanRuntime) $name
        if (Test-Path -LiteralPath $dependency -PathType Leaf) {
          $destination = Join-Path (Split-Path -Parent $resolvedOutputPath) $name
          if ([IO.Path]::GetFullPath($dependency) -ne [IO.Path]::GetFullPath($destination)) {
            Copy-Item -LiteralPath $dependency -Destination $destination -Force
          }
        }
      }
    }
  }

  if ($BuildType -eq 'release') {
    Set-VersionResource -RepoRoot $repoRoot -ExePath $resolvedOutputPath -Metadata $metadata
  }
  Compress-WithUpx -Source $resolvedOutputPath
  Write-Host "[build] OK: $resolvedOutputPath"
  $outputSizeBytes = (Get-Item -LiteralPath $resolvedOutputPath).Length
  Write-Host ("[build] Size: {0:N1} KiB ({1:N0} bytes)" -f ($outputSizeBytes / 1KB), $outputSizeBytes)

  if ($Upx -eq 'yes') {
    $outputName = [System.IO.Path]::GetFileNameWithoutExtension($resolvedOutputPath)
    $outputExtension = [System.IO.Path]::GetExtension($resolvedOutputPath)
    $upxOutputPath = Join-Path (Split-Path -Parent $resolvedOutputPath) "$outputName-upx$outputExtension"
    if (Test-Path -LiteralPath $upxOutputPath) {
      $upxSizeBytes = (Get-Item -LiteralPath $upxOutputPath).Length
      Write-Host ("[build] UPX size: {0:N1} KiB ({1:N0} bytes)" -f ($upxSizeBytes / 1KB), $upxSizeBytes)
    }
  }
}
catch {
  throw
}
}
