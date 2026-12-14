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
#   Install-LarpSpeedometer.cmd /install   "<LarpCity folder>" [/quiet]   (keeps your settings)
#   Install-LarpSpeedometer.cmd /classic   "<LarpCity folder>" [/quiet]   (the original dials on every vehicle)
#   Install-LarpSpeedometer.cmd /uninstall "<LarpCity folder>" [/quiet]   (/quiet keeps your settings)
# It copies files into the LarpCity folder and nothing else: no downloads, no registry, no admin rights.

$ErrorActionPreference = 'Stop'
$Version = '1.0.10'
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

# One setting in hud.ini: changes the line if the key is there, adds it if not. Everything else in the file stays.
function Set-Ini($path, $key, $value) {
    $lines = @(Get-Content -LiteralPath $path)
    $done = $false
    $out = foreach ($line in $lines) {
        if (-not $done -and $line -match ('^\s*' + [regex]::Escape($key) + '\s*=')) { $done = $true; "$key=$value" } else { $line }
    }
    if (-not $done) { $out = @($out) + "$key=$value" }
    Set-Content -LiteralPath $path -Value $out -Encoding ASCII
    Say "  set        $key=$value"
}

function Ask($question, $choices) {
    Say ''
    Say $question 'White'
    for ($i = 0; $i -lt $choices.Count; $i++) { Say ("  [{0}] {1}" -f ($i + 1), $choices[$i]) }
    while ($true) {
        $a = Read-Host ("Choose 1-{0} (Enter = 1)" -f $choices.Count)
        if (-not "$a".Trim()) { return 1 }
        $n = 0
        if ([int]::TryParse($a, [ref]$n) -and $n -ge 1 -and $n -le $choices.Count) { return $n }
    }
}

# $setup: 'keep' (settings stay as they are), 'classic' (the original dials on every vehicle) or 'custom' (asks)
function Install($root, $setup) {
    foreach ($need in 'mods\speedo\SpeedoHUD.dll', 'mods\Speedometer.asi', 'mods\speedo\hud.bin', 'mods\speedo\hud.ini', 'vicehook\ViceHook.dll') {
        if (-not (Test-Path -LiteralPath (Join-Path $Files $need))) { Fail "the installer's own file 'files\$need' is missing. Extract the whole zip first, then run this again." }
    }
    if (Test-GameRunning $root) { Fail 'the game is running. Close it and run this again.' }

    $settings = @{}
    if ($setup -eq 'classic') { $settings['class_themes'] = '0' }
    if ($setup -eq 'custom') {
        $a = Ask 'Should the dials change with the vehicle you drive?' @('Yes: sedans, SUVs, muscle cars, sports cars, trucks and pickups each get their own dials', 'No: the original dials on every vehicle')
        $settings['class_themes'] = @('1', '0')[$a - 1]
        $a = Ask 'How should the speed and gear numbers look?' @('Automatic: red LED digits on modern vehicles, plain numbers on classic ones', 'Red LED digits on every vehicle', 'Plain numbers on every vehicle')
        $settings['led'] = @('auto', 'on', 'off')[$a - 1]
        $a = Ask 'How solid should the background of the dials be?' @('Solid', 'Half see-through', 'No background, only the markings and needle')
        $settings['background'] = @('100', '50', '0')[$a - 1]
    }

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
        # The plugin goes where the script hook looks: bin\plugins for VISE, mods for ViceHook. Everything else is in mods\speedo.
        $now = @()                                                  # what this version installs, for the list kept in mods\speedo
        $visePlugin = Join-Path $root 'bin\plugins\Speedometer.asi'
        $hookPlugin = Join-Path $mods 'Speedometer.asi'
        if ($hasVise) { Put (Join-Path $Files 'mods\Speedometer.asi') $visePlugin; $now += 'bin\plugins\Speedometer.asi' }
        if ($hasViceHook -or -not $hasVise) { Put (Join-Path $Files 'mods\Speedometer.asi') $hookPlugin; $now += 'mods\Speedometer.asi' }
        # Left loose in mods by 1.0.8 or older: the renderer (now mods\speedo\SpeedoHUD.dll; an old one would load first and
        # not match the new artwork), and with VISE alone the plugin copy that only ViceHook uses.
        $loose = @((Join-Path $mods 'SpeedoHUD.dll'))
        if ($hasVise -and -not $hasViceHook) { $loose += $hookPlugin }
        foreach ($f in $loose) {
            if (Test-Path -LiteralPath $f -PathType Leaf) { Remove-Item -LiteralPath $f -Force; Say "  removed    $f (moved: no longer needed here)" }
        }

        $speedo = Join-Path $mods 'speedo'
        $ini = Join-Path $speedo 'hud.ini'
        $keptIni = Test-Path -LiteralPath $ini
        Get-ChildItem -LiteralPath (Join-Path $Files 'mods\speedo') -Recurse -File | ForEach-Object {
            $rel = $_.FullName.Substring((Join-Path $Files 'mods\speedo').Length + 1)
            if ($rel -ieq 'hud.ini' -and $keptIni) { Say "  kept       $ini (your settings and layout)" 'DarkGray' }
            else { Put $_.FullName (Join-Path $speedo $rel) }
            if ($rel -ine 'hud.ini') { $now += "mods\speedo\$rel" }
        }
        foreach ($key in $settings.Keys) { Set-Ini $ini $key $settings[$key] }

        # Files an earlier version of this installer put here and this version no longer has are removed.
        # Only files on its own list: never your settings, never anything it did not install.
        $list = Join-Path $speedo 'installed-files.txt'
        if (Test-Path -LiteralPath $list) {
            foreach ($old in @(Get-Content -LiteralPath $list)) {
                $old = "$old".Trim()
                if (-not $old -or $old -match '\.\.' -or $old -notmatch '^(mods\\speedo\\|mods\\SpeedoHUD\.dll$|mods\\Speedometer\.asi$|bin\\plugins\\Speedometer\.asi$)') { continue }
                if ($old -imatch '\\hud\.ini$' -or ($now -icontains $old)) { continue }
                $path = Join-Path $root $old
                if (Test-Path -LiteralPath $path -PathType Leaf) { Remove-Item -LiteralPath $path -Force; Say "  removed    $path (from an earlier version)" }
            }
        }
        Set-Content -LiteralPath $list -Value $now -Encoding ASCII
    } catch {
        Fail "$($_.Exception.Message). The install is incomplete: close the game and anything using these files, then run this again."
    }
    Say ''
    Say 'Done. Start the game and get in a vehicle.' 'Green'
    if ($setup -eq 'classic') { Say 'Classic: the original dials on every vehicle. Run this again and pick Custom to change that.' }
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
    Say '  [1] Install or update   dials that change with the vehicle; if you had the mod, your settings stay'
    Say '  [2] Classic             the original dials on every vehicle'
    Say '  [3] Custom              answer three questions and choose for yourself'
    Say '  [4] Uninstall'
    Say '  [Q] Quit'
    $pick = Read-Host 'Choose'
    $Mode = @{ '1' = '/install'; '2' = '/classic'; '3' = '/custom'; '4' = '/uninstall' }["$pick".Trim()]
    if (-not $Mode) { exit 0 }
}
if ('/install', '/classic', '/custom', '/uninstall' -notcontains $Mode) { Fail "unknown option '$Mode'. Use /install, /classic or /uninstall." }
if ($Mode -eq '/custom' -and $Quiet) { Fail '/custom asks questions, so it cannot be used with /quiet.' }
if ($Target) {
    $Root = Resolve-Root $Target
    if (-not $Root) { Fail "'$Target' is not a LarpCity folder (no bin\larp.exe in it)." }
} elseif ($Quiet) { Fail 'with /quiet the LarpCity folder must be given.' }
else { $Root = Choose-Root }

if ($Mode -eq '/uninstall') { Uninstall $Root } else { Install $Root @{ '/install' = 'keep'; '/classic' = 'classic'; '/custom' = 'custom' }[$Mode] }
Finish 0
