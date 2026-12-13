<# : LarpCity Speedometer installer. Plain text: the first lines are a batch file that starts the PowerShell below.
@echo off
setlocal
set "LSP_SELF=%~f0"
set "LSP_A1=%~1"
set "LSP_A2=%~2"
set "LSP_A3=%~3"
powershell -NoProfile -ExecutionPolicy Bypass -Command "iex (Get-Content -Raw -LiteralPath $env:LSP_SELF)"
exit /b %ERRORLEVEL%
#>

# LarpCity Speedometer installer
#   Double-click:                          menu
#   Install-LarpSpeedometer.cmd /install   "<LarpCity folder>" [/quiet]
#   Install-LarpSpeedometer.cmd /uninstall "<LarpCity folder>" [/quiet]   (/quiet keeps your settings)
# It copies files into the LarpCity folder and nothing else: no downloads, no registry, no admin rights.

$ErrorActionPreference = 'Stop'
$Version = '1.0.3'
$Here    = Split-Path -Parent $env:LSP_SELF
$Files   = Join-Path $Here 'files'
$Mode    = "$env:LSP_A1".ToLower()
$Target  = "$env:LSP_A2"
$Quiet   = ("$env:LSP_A3".ToLower() -eq '/quiet') -or ("$env:LSP_A2".ToLower() -eq '/quiet')
if ($Target.ToLower() -eq '/quiet') { $Target = '' }

function Say($text, $color = 'Gray') { Write-Host $text -ForegroundColor $color }
function Finish($code) {
    if (-not $Quiet) { Write-Host ''; [void](Read-Host 'Press Enter to close') }
    exit $code
}
function Fail($text) { Say ''; Say "STOPPED: $text" 'Red'; Finish 1 }

# The LarpCity folder is the one that holds bin\larp.exe. Accepts that folder, its bin folder, or larp.exe itself.
function Resolve-Root($path) {
    $p = "$path".Trim().Trim('"')
    if (-not $p) { return $null }
    if (Test-Path -LiteralPath $p -PathType Leaf) { $p = Split-Path -Parent $p }
    if (-not (Test-Path -LiteralPath $p -PathType Container)) { return $null }
    $p = (Resolve-Path -LiteralPath $p).ProviderPath.TrimEnd('\')
    if (Test-Path -LiteralPath (Join-Path $p 'bin\larp.exe')) { return $p }
    if ((Split-Path -Leaf $p) -eq 'bin' -and (Test-Path -LiteralPath (Join-Path $p 'larp.exe'))) { return Split-Path -Parent $p }
    return $null
}

function Find-Roots {
    $found = @()
    $places = @($env:LOCALAPPDATA, $Here, (Split-Path -Parent $Here)) | Where-Object { $_ }
    foreach ($place in $places) {
        $r = Resolve-Root $place
        if ($r) { $found += $r }
        Get-ChildItem -LiteralPath $place -Directory -ErrorAction SilentlyContinue | ForEach-Object {
            $r = Resolve-Root $_.FullName
            if ($r) { $found += $r }
        }
    }
    return @($found | Select-Object -Unique)
}

function Choose-Root {
    $roots = @(Find-Roots)
    while ($true) {
        Say ''
        if ($roots.Count) {
            Say 'LarpCity folders found:' 'White'
            for ($i = 0; $i -lt $roots.Count; $i++) { Say ("  [{0}] {1}" -f ($i + 1), $roots[$i]) }
            $answer = Read-Host 'Type a number, or paste the path of another LarpCity folder (Q to quit)'
        } else {
            Say 'No LarpCity folder found automatically.' 'Yellow'
            $answer = Read-Host 'Paste the path of your LarpCity folder, the one that contains "bin" and "mods" (Q to quit)'
        }
        if ($answer -match '^\s*q\s*$') { exit 0 }
        $n = 0
        if ([int]::TryParse($answer, [ref]$n) -and $n -ge 1 -and $n -le $roots.Count) { return $roots[$n - 1] }
        $r = Resolve-Root $answer
        if ($r) { return $r }
        Say 'That is not a LarpCity folder (no bin\larp.exe in it).' 'Yellow'
    }
}

function Test-GameRunning($root) {
    $exe = Join-Path $root 'bin\larp.exe'
    foreach ($p in @(Get-Process -Name larp -ErrorAction SilentlyContinue)) {
        $path = $null
        try { $path = $p.Path } catch { }
        if (-not $path -or $path -ieq $exe) { return $true }
    }
    return $false
}

function Get-Sha256($path) {
    $sha = [System.Security.Cryptography.SHA256]::Create()
    try { return [BitConverter]::ToString($sha.ComputeHash([System.IO.File]::ReadAllBytes($path))) } finally { $sha.Dispose() }
}

function Same-File($a, $b) {
    if (-not (Test-Path -LiteralPath $b)) { return $false }
    return (Get-Sha256 $a) -eq (Get-Sha256 $b)
}

function Put($from, $to) {
    $dir = Split-Path -Parent $to
    if (-not (Test-Path -LiteralPath $dir)) { [void](New-Item -ItemType Directory -Path $dir -Force) }
    if (Same-File $from $to) { Say "  unchanged  $to" 'DarkGray'; return }
    $was = Test-Path -LiteralPath $to
    Copy-Item -LiteralPath $from -Destination $to -Force
    if (-not (Same-File $from $to)) { throw "could not write $to" }
    Say ("  {0}  {1}" -f $(if ($was) { 'updated  ' } else { 'added    ' }), $to)
}

function Install($root) {
    foreach ($need in 'mods\SpeedoHUD.dll', 'mods\Speedometer.asi', 'mods\speedo\hud.bin', 'mods\speedo\hud.ini', 'vicehook\ViceHook.dll') {
        if (-not (Test-Path -LiteralPath (Join-Path $Files $need))) { Fail "the installer's own file 'files\$need' is missing. Extract the whole zip first, then run this again." }
    }
    if (Test-GameRunning $root) { Fail 'the game is running. Close it and run this again.' }

    $mods = Join-Path $root 'mods'
    $hasVise = Test-Path -LiteralPath (Join-Path $root 'bin\vise_core.dll')
    $hasViceHook = Test-Path -LiteralPath (Join-Path $mods 'ViceHook.dll')
    Say ''
    Say "Installing LarpCity Speedometer $Version into" 'White'
    Say "  $root"
    if ($hasVise -and $hasViceHook) { Say 'Script hook: VISE and ViceHook are BOTH installed. Two script hooks can conflict; the speedometer is installed for both, nothing is removed.' 'Yellow' }
    elseif ($hasVise)     { Say 'Script hook: VISE found (bin\vise_core.dll). ViceHook is not added.' 'Green' }
    elseif ($hasViceHook) { Say 'Script hook: ViceHook found (mods\ViceHook.dll). It is left as it is.' 'Green' }
    else                  { Say 'Script hook: none found. ViceHook 0.9.0 is added (mods\ViceHook.dll).' 'Green' }
    Say ''

    try {
        if (-not $hasVise -and -not $hasViceHook) {
            Put (Join-Path $Files 'vicehook\ViceHook.dll') (Join-Path $mods 'ViceHook.dll')
            Put (Join-Path $Files 'vicehook\ViceHook-LICENSE.txt') (Join-Path $mods 'ViceHook-LICENSE.txt')
        }
        Put (Join-Path $Files 'mods\SpeedoHUD.dll') (Join-Path $mods 'SpeedoHUD.dll')
        Put (Join-Path $Files 'mods\Speedometer.asi') (Join-Path $mods 'Speedometer.asi')
        $visePlugin = Join-Path $root 'bin\plugins\Speedometer.asi'
        if ($hasVise -or (Test-Path -LiteralPath $visePlugin)) { Put (Join-Path $Files 'mods\Speedometer.asi') $visePlugin }

        $speedo = Join-Path $mods 'speedo'
        $ini = Join-Path $speedo 'hud.ini'
        $keptIni = Test-Path -LiteralPath $ini
        Get-ChildItem -LiteralPath (Join-Path $Files 'mods\speedo') -Recurse -File | ForEach-Object {
            $rel = $_.FullName.Substring((Join-Path $Files 'mods\speedo').Length + 1)
            if ($rel -ieq 'hud.ini' -and $keptIni) { Say "  kept       $ini (your settings and layout)" 'DarkGray' }
            else { Put $_.FullName (Join-Path $speedo $rel) }
        }
    } catch {
        Fail "$($_.Exception.Message). The install is incomplete: close the game and anything using these files, then run this again."
    }
    Say ''
    Say 'Done. Start the game and get in a vehicle.' 'Green'
    Say 'Arrange the dials with the number pad: * starts and ends arrange mode. More in mods\speedo\README.txt.'
}

function Uninstall($root) {
    if (Test-GameRunning $root) { Fail 'the game is running. Close it and run this again.' }
    $mods = Join-Path $root 'mods'
    Say ''
    Say 'Removing LarpCity Speedometer from' 'White'
    Say "  $root"
    Say ''
    try {
        foreach ($f in (Join-Path $mods 'SpeedoHUD.dll'), (Join-Path $mods 'Speedometer.asi'), (Join-Path $root 'bin\plugins\Speedometer.asi')) {
            if (Test-Path -LiteralPath $f) { Remove-Item -LiteralPath $f -Force; Say "  removed    $f" }
        }
        $speedo = Join-Path $mods 'speedo'
        if (Test-Path -LiteralPath $speedo) {
            $all = $false
            if (-not $Quiet) { $all = (Read-Host 'Also delete your settings and layout (mods\speedo\hud.ini)? [y/N]') -match '^\s*y' }
            if ($all) { Remove-Item -LiteralPath $speedo -Recurse -Force; Say "  removed    $speedo" }
            else {
                Get-ChildItem -LiteralPath $speedo -Force | Where-Object { $_.Name -ine 'hud.ini' } | Remove-Item -Recurse -Force
                Say "  kept       $(Join-Path $speedo 'hud.ini') (your settings and layout)" 'DarkGray'
            }
        }
    } catch { Fail $_.Exception.Message }
    Say ''
    Say 'Done. ViceHook and VISE were not touched: other mods may use them.' 'Green'
}

Say "LarpCity Speedometer $Version" 'Cyan'
if (-not $Mode) {
    Say ''
    Say '  [1] Install or update'
    Say '  [2] Uninstall'
    Say '  [Q] Quit'
    $pick = Read-Host 'Choose'
    if ($pick -eq '1') { $Mode = '/install' } elseif ($pick -eq '2') { $Mode = '/uninstall' } else { exit 0 }
}
if ($Mode -ne '/install' -and $Mode -ne '/uninstall') { Fail "unknown option '$Mode'. Use /install or /uninstall." }
if ($Target) {
    $Root = Resolve-Root $Target
    if (-not $Root) { Fail "'$Target' is not a LarpCity folder (no bin\larp.exe in it)." }
} elseif ($Quiet) { Fail 'with /quiet the LarpCity folder must be given.' }
else { $Root = Choose-Root }

if ($Mode -eq '/install') { Install $Root } else { Uninstall $Root }
Finish 0
