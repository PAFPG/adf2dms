[CmdletBinding()]
param(
  [Parameter(Mandatory = $true)][string]$PackageRoot,
  [AllowEmptyString()][string]$FixtureRoot,
  [Parameter(Mandatory = $true)][string]$WorkRoot
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

function Read-UInt16BE([byte[]]$Bytes, [int]$Offset) {
  return ([int]$Bytes[$Offset] -shl 8) -bor $Bytes[$Offset + 1]
}

function Get-Crc16Arc([byte[]]$Bytes, [int]$Offset, [int]$Length) {
  $crc = 0
  for ($i = $Offset; $i -lt ($Offset + $Length); $i++) {
    $crc = $crc -bxor $Bytes[$i]
    for ($bit = 0; $bit -lt 8; $bit++) {
      $lowBit = $crc -band 1
      $crc = $crc -shr 1
      if ($lowBit) { $crc = $crc -bxor 0xA001 }
    }
  }
  return $crc
}

$exe = Join-Path $PackageRoot 'adf2dms.exe'
if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) {
  throw 'The baseline package is missing adf2dms.exe.'
}
$adf = Join-Path $WorkRoot 'blank.adf'
$dms = Join-Path $WorkRoot 'blank.dms'
$cylinders = 80
$cylinderSize = 2 * 11 * 512
[IO.File]::WriteAllBytes($adf, [byte[]]::new($cylinders * $cylinderSize))
& $exe $adf $dms
if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $dms -PathType Leaf)) {
  throw "Conversion did not produce blank.dms (exit code $LASTEXITCODE)."
}

$archive = [IO.File]::ReadAllBytes($dms)
if ($archive.Length -lt 56 -or [Text.Encoding]::ASCII.GetString($archive, 0, 4) -cne 'DMS!' -or
    (Get-Crc16Arc $archive 4 50) -ne (Read-UInt16BE $archive 54)) {
  throw 'The generated DMS has an invalid archive header.'
}

# A standard double-density ADF has one DMS track record per cylinder.
$offset = 56
for ($cylinder = 0; $cylinder -lt $cylinders; $cylinder++) {
  if ($archive.Length - $offset -lt 20 -or [Text.Encoding]::ASCII.GetString($archive, $offset, 2) -cne 'TR' -or
      (Read-UInt16BE $archive ($offset + 2)) -ne $cylinder -or
      (Read-UInt16BE $archive ($offset + 10)) -ne $cylinderSize -or
      (Read-UInt16BE $archive ($offset + 14)) -ne 0 -or
      (Get-Crc16Arc $archive $offset 18) -ne (Read-UInt16BE $archive ($offset + 18))) {
    throw "The generated DMS has an invalid header for cylinder $cylinder."
  }
  $packedLength = Read-UInt16BE $archive ($offset + 6)
  $payload = $offset + 20
  if ($packedLength -eq 0 -or $packedLength -gt ($archive.Length - $payload) -or
      (Get-Crc16Arc $archive $payload $packedLength) -ne (Read-UInt16BE $archive ($offset + 16))) {
    throw "The generated DMS has invalid packed data for cylinder $cylinder."
  }
  $offset = $payload + $packedLength
}
if ($offset -ne $archive.Length) {
  throw 'The generated DMS contains unexpected trailing data.'
}

Write-Host 'Converted a blank 880 KiB ADF and verified all 80 DMS records.'
