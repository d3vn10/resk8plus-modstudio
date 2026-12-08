#Requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [string] $CasPath,

    [ValidateRange(0, [long]::MaxValue)]
    [long] $Offset = 0,

    [Parameter(Mandatory)]
    [string[]] $DictionaryPath
)

$ErrorActionPreference = 'Stop'
$casFile = Get-Item -LiteralPath $CasPath
$cas = [IO.File]::OpenRead($casFile.FullName)
try {
    $cas.Position = $Offset
    $header = [byte[]]::new(8)
    if ($cas.Read($header, 0, 8) -ne 8) {
        throw 'Truncated CAS block header.'
    }
    if (($header[4] -band 0x7f) -ne 0x0f -or $header[0] -eq 0) {
        throw 'The CAS block is not flagged for dictionary-backed Zstandard.'
    }
    $encodedSize = (($header[5] -band 0x0f) -shl 16) -bor
        ([int] $header[6] -shl 8) -bor $header[7]
    if ($encodedSize -gt ($cas.Length - $cas.Position)) {
        throw 'Truncated CAS block payload.'
    }
    $frame = [byte[]]::new($encodedSize)
    if ($cas.Read($frame, 0, $encodedSize) -ne $encodedSize) {
        throw 'Truncated CAS block payload.'
    }
} finally {
    $cas.Dispose()
}

# RFC 8878 places the dictionary ID after the optional window descriptor.
if ($frame.Length -lt 5 -or [BitConverter]::ToUInt32($frame, 0) -ne 0xfd2fb528u) {
    throw 'The CAS payload does not start with a standard Zstandard frame.'
}
$descriptor = $frame[4]
$idSize = @(0, 1, 2, 4)[$descriptor -band 3]
$idOffset = 6
if ($descriptor -band 0x20) {
    $idOffset = 5
}
if ($frame.Length -lt ($idOffset + $idSize)) {
    throw 'Truncated Zstandard frame header.'
}
$id = [uint32] 0
for ($index = 0; $index -lt $idSize; ++$index) {
    $id = $id -bor ([uint32] $frame[$idOffset + $index] -shl (8 * $index))
}
if ($id -eq 0) {
    throw 'The frame has no nonzero dictionary ID. A header match is unavailable.'
}

$files = foreach ($path in $DictionaryPath) {
    $item = Get-Item -LiteralPath $path
    if ($item.PSIsContainer) {
        Get-ChildItem -LiteralPath $item.FullName -File -Recurse
    } else {
        $item
    }
}
$candidates = foreach ($file in ($files | Sort-Object FullName -Unique)) {
    $stream = [IO.File]::OpenRead($file.FullName)
    try {
        $header = [byte[]]::new(8)
        # Standard dictionary magic followed by the little-endian dictionary ID.
        if ($stream.Read($header, 0, 8) -eq 8 -and
            [BitConverter]::ToUInt32($header, 0) -eq 0xec30a437u -and
            [BitConverter]::ToUInt32($header, 4) -eq $id) {
            $file.FullName
        }
    } finally {
        $stream.Dispose()
    }
}

[pscustomobject] @{
    DictionaryId = $id
    CandidatePaths = @($candidates | Where-Object { $_ })
}
