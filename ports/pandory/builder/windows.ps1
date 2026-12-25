# The builder on Windows: the work is done in WSL (Windows' own Linux), which this sets up if needed.
# Started by "Build Pandory Games (Windows).bat"; a ROM folder can be dropped on that file.
param([string]$Roms = "")
$ErrorActionPreference = 'Stop'
$Kit = Split-Path -Parent $PSScriptRoot
$Distro = 'Ubuntu-24.04'

Write-Host "== neogeo-launcher builder for the Pandory DX (Windows, through WSL) =="
Write-Host ""

if (-not (Get-Command wsl.exe -ErrorAction SilentlyContinue)) {
    Write-Host "This needs WSL (Windows Subsystem for Linux): Windows 10 version 2004 or newer, or Windows 11."
    exit 1
}
$names = @()
try {
    $names = (& wsl.exe -l -q 2>$null) | ForEach-Object { ($_ -replace "`0", "").Trim() } | Where-Object { $_ }
} catch { $names = @() }
# an Ubuntu already there will do if it is 24.04 or newer (glibc 2.39)
$found = $null
foreach ($name in @($Distro) + ($names | Where-Object { $_ -like 'Ubuntu*' -and $_ -ne $Distro })) {
    if (-not ($names -contains $name)) { continue }
    $line = ""
    try { $line = (& wsl.exe -d $name -e sh -c "ldd --version 2>/dev/null | head -1") | Select-Object -First 1 } catch { }
    if ($line -match '(\d+)\.(\d+)\s*$' -and ([int]$Matches[1] -gt 2 -or [int]$Matches[2] -ge 39)) { $found = $name; break }
}
if (-not $found) {
    Write-Host "The builder runs in WSL's $Distro, which is not installed yet."
    Write-Host "Installing it is a download of a few hundred MB. Windows will ask for administrator rights and may ask"
    Write-Host "to restart. When Ubuntu first opens it asks you to choose a user name and a password (remember the"
    Write-Host "password: the builder asks for it to install its tools)."
    $answer = Read-Host "Install $Distro now? [Y/n]"
    if ($answer -match '^[Nn]') { Write-Host "Nothing built."; exit 1 }
    Start-Process -FilePath wsl.exe -ArgumentList @('--install', '-d', $Distro) -Verb RunAs -Wait
    Write-Host ""
    Write-Host "When Ubuntu is set up (and Windows restarted, if it asked), run this again."
    exit 0
}
$Distro = $found

if (-not $Roms) {
    Add-Type -AssemblyName System.Windows.Forms
    $dialog = New-Object System.Windows.Forms.FolderBrowserDialog
    $dialog.Description = 'Choose the folder with your Neo Geo games'
    $dialog.ShowNewFolderButton = $false
    if ($dialog.ShowDialog() -ne [System.Windows.Forms.DialogResult]::OK) { Write-Host "No folder chosen; nothing built."; exit 1 }
    $Roms = $dialog.SelectedPath
}
if (-not (Test-Path -LiteralPath $Roms -PathType Container)) { Write-Host "Not a folder: $Roms"; exit 1 }
Write-Host "ROM folder: $Roms"
Write-Host ""

# no backslash at the end: Windows PowerShell would pass "D:\" with its closing quote lost
$wslKit = (& wsl.exe -d $Distro -e wslpath -a $Kit.TrimEnd('\')).Trim()
$romArg = $Roms.TrimEnd('\')
if ($romArg -match '^[A-Za-z]:$') { $romArg = "$romArg\." }
$wslRoms = (& wsl.exe -d $Distro -e wslpath -a $romArg).Trim()
& wsl.exe -d $Distro -e bash "$wslKit/builder/windows-run.sh" "$wslKit" "$wslRoms"
$status = $LASTEXITCODE

$out = Join-Path $Kit 'output'
if (Test-Path -LiteralPath (Join-Path $out 'pandory')) {
    Write-Host ""
    Write-Host "Your files are in $out : copy the folders 'pandory' and 'roms_pandory' to the root of the card."
    Start-Process explorer.exe -ArgumentList "`"$out`""
}
exit $status
