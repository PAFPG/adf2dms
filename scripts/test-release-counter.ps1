$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$workspaceRoot = Join-Path ([IO.Path]::GetTempPath()) ('adf2dms counter ' + [guid]::NewGuid().ToString('N'))
$testRoot = Join-Path $workspaceRoot 'github\adf2dms'
$privateRoot = Join-Path $workspaceRoot 'private\adf2dms'
$buildDir = Join-Path $testRoot 'build'
$counterPath = Join-Path $testRoot 'version.psd1'
$outputPath = Join-Path $testRoot 'dist'
$originalLocation = Get-Location
New-Item -ItemType Directory -Path $buildDir -Force | Out-Null

try {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot '..\release.ps1') -Destination $testRoot
    $scriptsDir = Join-Path $testRoot 'scripts'
    New-Item -ItemType Directory -Path $scriptsDir | Out-Null
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'version-common.ps1') -Destination $scriptsDir
    [IO.File]::WriteAllText((Join-Path $testRoot 'build.ps1'), "throw 'Simulated build failure'")
    $invalid = "@{ Version = '1.0'; BuildNumber = 'invalid' }"
    [IO.File]::WriteAllText($counterPath, $invalid)
    $failed = $false
    try { & (Join-Path $testRoot 'release.ps1') -OutputPath $outputPath }
    catch {
        if ($_.Exception.Message -notmatch 'Invalid BuildNumber') { throw }
        $failed = $true
    }
    if (-not $failed -or (Test-Path -LiteralPath $outputPath)) {
        throw 'An invalid counter must abort before preparing the output directory.'
    }
    if ([IO.File]::ReadAllText($counterPath) -cne $invalid) {
        throw 'An invalid counter must not be rewritten.'
    }

    $original = "@{ Version = '1.0'; BuildNumber = 41 }"
    [IO.File]::WriteAllText($counterPath, $original)
    $failed = $false
    try { & (Join-Path $testRoot 'release.ps1') -OutputPath $outputPath }
    catch {
        if ($_.Exception.Message -notmatch 'Simulated build failure') { throw }
        $failed = $true
    }
    if (-not $failed -or [IO.File]::ReadAllText($counterPath) -cne $original) {
        throw 'A failed release must leave the counter unchanged.'
    }
    if (@(Get-ChildItem -LiteralPath $outputPath -Filter '*.zip').Count -ne 0) {
        throw 'A failed build must not produce ZIPs.'
    }
    [IO.File]::WriteAllText((Join-Path $testRoot 'e2e-test.cmd'), 'exit /b 0')
    $failed = $false
    try { & (Join-Path $testRoot 'release.ps1') -OutputPath $outputPath -E2E full }
    catch {
        $privateRunner = Join-Path $privateRoot 'e2e-test.cmd'
        if (-not $_.Exception.Message.Contains("$privateRunner was not found")) { throw }
        $failed = $true
    }
    if (-not $failed -or [IO.File]::ReadAllText($counterPath) -cne $original) {
        throw 'Full E2E must not fall back to the public suite when the private runner is missing.'
    }
    Write-Host 'All release counter tests passed.'
}
finally {
    Set-Location -LiteralPath $originalLocation.Path
    Remove-Item -LiteralPath $workspaceRoot -Recurse -Force
}
