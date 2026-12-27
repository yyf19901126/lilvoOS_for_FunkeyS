# tools/write-card.ps1: write a card image from Windows, with nothing to install (Windows PowerShell 5.1 or later, as administrator).
#   powershell -ExecutionPolicy Bypass -File write-card.ps1 -Image lilvo-s.img -Disk 2
# It erases the whole disk. It only accepts USB / SD disks, asks before writing, and reads everything back to check it.
# The first block goes last: until then the card has no partition table, so Windows cannot mount it and block the writing.
param([Parameter(Mandatory = $true)][string]$Image, [Parameter(Mandatory = $true)][int]$Disk)
$ErrorActionPreference = 'Stop'
$Block = 4MB

function Get-Target([int]$n) {
    $me = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
    if (-not $me.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { throw 'Open PowerShell with "Run as administrator" first.' }
    $d = Get-Disk -Number $n
    if ($d.IsSystem -or $d.IsBoot) { throw "Disk $n is a Windows system disk. Nothing was written." }
    if (@('USB', 'SD', 'MMC') -notcontains [string]$d.BusType) { throw "Disk $n is not a USB or SD disk ($($d.BusType)). Nothing was written." }
    $d
}
function Clear-Target([int]$n) {
    "select disk $n", 'clean' | diskpart | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "diskpart could not clear disk $n. Close Explorer windows showing the card and try again." }
    Start-Sleep -Seconds 2
}
function Open-Target([int]$n) {
    # .NET Framework refuses \\.\ paths, so open the disk through the Windows API
    Add-Type -Namespace LilvoS -Name Native -MemberDefinition @'
[DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
public static extern Microsoft.Win32.SafeHandles.SafeFileHandle CreateFile(string name, uint access, uint share, IntPtr security, uint mode, uint flags, IntPtr template);
'@
    $h = [LilvoS.Native]::CreateFile("\\.\PhysicalDrive$n", [uint32]3221225472, [uint32]3, [IntPtr]::Zero, [uint32]3, [uint32]0, [IntPtr]::Zero)
    if ($h.IsInvalid) { throw "Cannot open disk $n (Windows error $([Runtime.InteropServices.Marshal]::GetLastWin32Error()))." }
    New-Object IO.FileStream($h, [IO.FileAccess]::ReadWrite, $Block)
}
function Read-Block($stream, [byte[]]$buf, [int]$count) {
    $got = 0
    while ($got -lt $count) { $r = $stream.Read($buf, $got, $count - $got); if ($r -le 0) { throw 'Unexpected end of data.' }; $got += $r }
}

$path = (Resolve-Path -LiteralPath $Image).ProviderPath
$size = (Get-Item -LiteralPath $path).Length
if ($path -notlike '*.img') { throw 'Unzip the download first and choose the .img file.' }
if ($size -lt 100MB -or $size % 512 -ne 0) { throw 'This is not a complete card image.' }
$t = Get-Target $Disk
if ($t.Size -lt $size) { throw 'The card is too small.' }
Write-Host ("Disk {0}: {1}, {2:N1} GB" -f $Disk, $t.FriendlyName, ($t.Size / 1GB))
Write-Host 'EVERYTHING on this disk will be erased.'
if ((Read-Host "Type the disk number again to start") -ne [string]$Disk) { throw 'Stopped. Nothing was written.' }

Clear-Target $Disk
$in = [IO.File]::OpenRead($path); $out = $null; $sha = [Security.Cryptography.SHA256]::Create()
try {
    $out = Open-Target $Disk
    $a = New-Object byte[] $Block; $b = New-Object byte[] $Block
    $n = [int][Math]::Ceiling($size / $Block)
    $sum = New-Object string[] $n
    foreach ($pass in 'Writing', 'Checking', 'Finishing') {
        $from = 1; $to = $n - 1; if ($pass -eq 'Finishing') { $from = 0; $to = 0 }
        for ($i = $from; $i -le $to; $i++) {
            $pos = [long]$i * $Block; $len = [int][Math]::Min([long]$Block, $size - $pos)
            if ($pass -ne 'Checking') {
                $null = $in.Seek($pos, 'Begin'); Read-Block $in $a $len
                $sum[$i] = [BitConverter]::ToString($sha.ComputeHash($a, 0, $len))
                $null = $out.Seek($pos, 'Begin'); $out.Write($a, 0, $len)
            }
            if ($pass -ne 'Writing') {
                $out.Flush(); $null = $out.Seek($pos, 'Begin'); Read-Block $out $b $len
                if ([BitConverter]::ToString($sha.ComputeHash($b, 0, $len)) -ne $sum[$i]) { throw "The card returned wrong data at $([int]($pos / 1MB)) MB. Try again or use another card." }
            }
            Write-Progress -Activity $pass -PercentComplete (100 * ($i + 1) / $n)
        }
        $out.Flush()
    }
} finally { if ($out) { $out.Dispose() }; $in.Dispose() }
Write-Host 'Done. If Windows offers to format the card, choose Cancel. Eject the card and take it out.'
