param(
    [ValidatePattern('^COM[0-9]+$')]
    [string]$Port = 'COM5',
    [switch]$PrepareOnly,
    [switch]$ProbeOnly,
    [switch]$WaitForBsl,
    [switch]$VerifyOnly
)

$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot)

if (!$ProbeOnly -and !$VerifyOnly) {
    & "$PSScriptRoot/build.ps1"
    if ($LASTEXITCODE -ne 0) { throw 'Build failed. Flash cancelled.' }
}

# Use the same TI compiler installation as build.ps1. Never reuse an old binary.
$copy = Get-Item 'ccs/ccs/tools/compiler/ti-cgt-armllvm_*/bin/tiarmobjcopy.exe' |
    Select-Object -First 1
$image = Get-Item 'build/TexasFinalTask.out'
& $copy.FullName -O binary $image.FullName build/TexasFinalTask.bin
if ($LASTEXITCODE) { throw 'TI firmware conversion failed.' }
$data = [IO.File]::ReadAllBytes((Resolve-Path 'build/TexasFinalTask.bin').Path)

# G3507 main Flash starts at zero. Reject invalid stack and Thumb reset vectors.
if ($data.Length -lt 8 -or $data.Length -gt 128KB) { throw 'Invalid image size.' }
$stack = [BitConverter]::ToUInt32($data, 0)
$reset = [BitConverter]::ToUInt32($data, 4)
if ($stack -le 0x20200000 -or $stack -gt 0x20208000 -or
    $reset -ge $data.Length -or $reset -lt 9 -or !($reset -band 1)) {
    throw 'Invalid MSPM0G3507 vector table.'
}
# Use complete 1 KB verification blocks, also satisfying 8-byte Flash writes.
# Fill the tail with erased Flash bytes so host and target cover the same range.
$imageLength = $data.Length
$paddedLength = [int]([Math]::Ceiling($imageLength / 1024.0) * 1024)
[byte[]]$padded = New-Object byte[] $paddedLength
for ($i = $imageLength; $i -lt $paddedLength; $i++) { $padded[$i] = 255 }
[Array]::Copy($data, $padded, $imageLength)
$data = $padded

# CRC-32/JAMCRC covers the command and payload only, without final inversion.
Add-Type -TypeDefinition @'
public static class BslChecksum {
    public static uint Compute(byte[] bytes) {
        uint crc = uint.MaxValue;
        foreach (byte value in bytes) {
            crc ^= value;
            for (int bit = 0; bit < 8; bit++)
                crc = (crc >> 1) ^ ((crc & 1) == 1 ? 0xEDB88320u : 0u);
        }
        return crc;
    }
}
'@

function Invoke-BslCommand([byte[]]$Body, [int]$Reply = 0x3B) {
    [byte[]]$packet = @(0x80) + [BitConverter]::GetBytes([uint16]$Body.Length) +
        $Body + [BitConverter]::GetBytes([BslChecksum]::Compute($Body))
    $serial.Write($packet, 0, $packet.Length)
    $ack = $serial.ReadByte()
    if ($ack -ne 0) { throw ('Unexpected reply 0x{0:X2}. Check the COM port and UART BSL mode.' -f $ack) }
    if (!$Reply) { return }

    # Validate each response before proceeding to the next Flash operation.
    if ($serial.ReadByte() -ne 8) { throw 'Invalid BSL response header.' }
    $length = $serial.ReadByte() + 256 * $serial.ReadByte()
    if ($length -lt 1 -or $length -gt 256) { throw 'Invalid BSL response size.' }
    [byte[]]$response = for ($i = 0; $i -lt $length; $i++) { $serial.ReadByte() }
    [byte[]]$crc = foreach ($i in 1..4) { $serial.ReadByte() }
    if ([BitConverter]::ToUInt32($crc, 0) -ne [BslChecksum]::Compute($response)) {
        throw 'BSL response CRC mismatch.'
    }
    if ($response[0] -eq 0x3B -and ($length -ne 2 -or $response[1])) {
        throw ('BSL command 0x{0:X2} failed, status 0x{1:X2}' -f $Body[0], $response[1])
    }
    if ($response[0] -ne $Reply) { throw 'Unexpected BSL response.' }
    if ($Reply -ne 0x3B) { return ,$response }
}

Write-Host "$($image.Name) | $($image.LastWriteTime) | $imageLength bytes; verification range: $($data.Length) bytes"
$expected = [BslChecksum]::Compute($data)
if ($PrepareOnly) { Write-Host ('CRC: {0:X8}' -f $expected); return }

$serial = [IO.Ports.SerialPort]::new($Port, 9600, 'None', 8, 'One')
$serial.ReadTimeout = 5000
$serial.WriteTimeout = 5000
try {
    Write-Host "Waiting for UART BSL on $Port. Hold BSL, press/release RESET, then release BSL."
    $attempt = 0
    while ($true) {
        $attempt++
        try {
            if (!$serial.IsOpen) { $serial.Open() }
            # Remove bytes left by the running application or a failed handshake.
            $serial.DiscardInBuffer()
            $serial.DiscardOutBuffer()
            Invoke-BslCommand @(0x12) 0
            $info = Invoke-BslCommand @(0x19) 0x31
            if ($info.Length -ne 25) { throw 'Unexpected BSL device information.' }
            $capacity = [BitConverter]::ToUInt16($info, 11)
            $chunk = [Math]::Min(240, [int]$capacity - 12) -band (-8)
            if ($chunk -lt 8) { throw 'Invalid BSL buffer size.' }
            break
        } catch {
            if (!$WaitForBsl) { throw }
            if ($serial.IsOpen) { $serial.Close() }
            if ($attempt -eq 1 -or $attempt % 10 -eq 0) {
                Write-Host "Still waiting for BSL (attempt $attempt): $($_.Exception.Message)"
            }
            Start-Sleep -Milliseconds 300
        }
    }
    Write-Host 'BSL connected.'
    if ($ProbeOnly) { return }

    # Keep this connection open from detection through verification. A second
    # process would reconnect to an already active BSL and could lose framing.
    # No retries are allowed below this point, including password rejection.
    # Only use with the factory BSL password. Never retry a rejected password.
    Invoke-BslCommand (@(0x21) + (@(255) * 32))
    if (!$VerifyOnly) {
        Write-Host 'Erasing main Flash...'
        Invoke-BslCommand @(0x15)
        for ($offset = 0; $offset -lt $data.Length; $offset += $chunk) {
            $last = [Math]::Min($offset + $chunk, $data.Length) - 1
            Write-Host "Writing through byte $($last + 1) of $($data.Length)"
            Invoke-BslCommand (@(0x20) + [BitConverter]::GetBytes([int]$offset) + $data[$offset..$last])
        }
    }
    # The standalone command accepts at most 64 KB per request. Verify every
    # block, including the erased tail, without weakening CRC mismatch checks.
    for ($verifyOffset = 0; $verifyOffset -lt $data.Length; $verifyOffset += 64KB) {
        $verifyLength = [Math]::Min(64KB, $data.Length - $verifyOffset)
        [byte[]]$verifyData = $data[$verifyOffset..($verifyOffset + $verifyLength - 1)]
        $blockExpected = [BslChecksum]::Compute($verifyData)
        # Some G3507 ROM sessions return an incorrect first digest. Repeat only
        # the read-only CRC request on mismatch, keeping the same connection.
        [byte[]]$request = @(0x26) + [BitConverter]::GetBytes([uint32]$verifyOffset) +
            [BitConverter]::GetBytes([uint32]$verifyLength)
        foreach ($check in 1..2) {
            $result = Invoke-BslCommand $request 0x32
            if ($result.Length -ne 5) {
                throw "Invalid verification response length: $($result.Length), expected 5."
            }
            $actual = [BitConverter]::ToUInt32($result, 1)
            Write-Host ('CRC check {0} at 0x{1:X8}, {2} bytes: expected 0x{3:X8}, device 0x{4:X8}' -f
                $check, $verifyOffset, $verifyLength, $blockExpected, $actual)
            if ($actual -eq $blockExpected) { break }
        }
        if ($actual -ne $blockExpected) {
            throw ('Flash verification failed at 0x{0:X8}: expected 0x{1:X8}, device 0x{2:X8}.' -f
                $verifyOffset, $blockExpected, $actual)
        }
    }
    Write-Host 'Flash verified. Release BOOT and press RESET to run.'
} finally {
    $serial.Dispose()
}
