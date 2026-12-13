<#
  Puts the speedometer into NVIDIA's HDR screenshots (Alt+F1), which can't see ViceHook's overlay window.

  When Alt+F1 goes down, Speedometer.asi saves what it drew that frame as speedo\last-shot.txt. This
  script waits for the new .jxr in the Videos folder, draws the same thing into it at the brightness
  Windows shows SDR overlays at (its "SDR content brightness"), and writes beside the original:
      <name> speedo.jxr   HDR, for an HDR screen (Photos app)
      <name> speedo.png   SDR, tone-mapped, for sharing
  The original screenshot is left as it is.

  -Watch          run until the game closes (user.ps1 starts it this way at each game start)
  -Jxr / -Shot    compose one screenshot by hand, for testing
#>
param(
    [switch]$Watch,
    [string]$Jxr,
    [string]$Shot,
    [string]$Videos = [Environment]::GetFolderPath('MyVideos')
)
$ErrorActionPreference = 'Stop'
$speedoDir = $PSScriptRoot
$logFile = Join-Path $speedoDir 'shot-compose.log'
function Write-Log($m) { "$(Get-Date -f 'yyyy-MM-dd HH:mm:ss')  $m" | Add-Content $logFile }

Add-Type -AssemblyName PresentationCore, WindowsBase, System.Windows.Forms
if (-not ('ShotCompose' -as [type])) {
$refs = @([System.Windows.Media.Visual].Assembly.Location, [System.Windows.DependencyObject].Assembly.Location, [System.Xaml.XamlType].Assembly.Location)
Add-Type -ReferencedAssemblies $refs -TypeDefinition @'
using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;

public static class ShotCompose
{
    // ---- SDR white level of a display (Windows "SDR content brightness"), in nits ----------------
    [StructLayout(LayoutKind.Sequential)] struct LUID { public uint Low; public int High; }
    [StructLayout(LayoutKind.Sequential)] struct PathSource { public LUID adapterId; public uint id; public uint modeInfoIdx; public uint statusFlags; }
    [StructLayout(LayoutKind.Sequential)] struct Rational { public uint n, d; }
    [StructLayout(LayoutKind.Sequential)] struct PathTarget { public LUID adapterId; public uint id; public uint modeInfoIdx; public uint outputTechnology, rotation, scaling; public Rational refreshRate; public uint scanLineOrdering; public int targetAvailable; public uint statusFlags; }
    [StructLayout(LayoutKind.Sequential)] struct PathInfo { public PathSource source; public PathTarget target; public uint flags; }
    [StructLayout(LayoutKind.Sequential, Size = 64)] struct ModeInfo { public uint infoType; }
    [StructLayout(LayoutKind.Sequential)] struct Header { public uint type, size; public LUID adapterId; public uint id; }
    [StructLayout(LayoutKind.Sequential)] struct SdrWhite { public Header header; public uint level; }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)] struct SourceName { public Header header; [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string gdiName; }
    [DllImport("user32.dll")] static extern int GetDisplayConfigBufferSizes(uint flags, out uint paths, out uint modes);
    [DllImport("user32.dll")] static extern int QueryDisplayConfig(uint flags, ref uint paths, [Out] PathInfo[] p, ref uint modes, [Out] ModeInfo[] m, IntPtr topo);
    [DllImport("user32.dll")] static extern int DisplayConfigGetDeviceInfo(ref SdrWhite r);
    [DllImport("user32.dll")] static extern int DisplayConfigGetDeviceInfo(ref SourceName r);

    public static double SdrWhiteNits(string gdiDevice)
    {
        uint np, nm;
        if (GetDisplayConfigBufferSizes(2, out np, out nm) != 0) return 0;
        var paths = new PathInfo[np]; var modes = new ModeInfo[nm];
        if (QueryDisplayConfig(2, ref np, paths, ref nm, modes, IntPtr.Zero) != 0) return 0;
        double first = 0;
        for (int i = 0; i < np; i++)
        {
            var sn = new SourceName();
            sn.header.type = 1; sn.header.size = (uint)Marshal.SizeOf(typeof(SourceName));
            sn.header.adapterId = paths[i].source.adapterId; sn.header.id = paths[i].source.id;
            DisplayConfigGetDeviceInfo(ref sn);
            var w = new SdrWhite();
            w.header.type = 11; w.header.size = (uint)Marshal.SizeOf(typeof(SdrWhite));
            w.header.adapterId = paths[i].target.adapterId; w.header.id = paths[i].target.id;
            if (DisplayConfigGetDeviceInfo(ref w) != 0) continue;
            double nits = w.level / 1000.0 * 80.0;
            if (first == 0) first = nits;
            if (string.Equals(sn.gdiName, gdiDevice, StringComparison.OrdinalIgnoreCase)) return nits;
        }
        return first;
    }

    // ---- the overlay, drawn the way the mod drew it -----------------------------------------------
    static Color Rgba(string hex)
    {
        uint v = Convert.ToUInt32(hex, 16);
        return Color.FromArgb((byte)(v & 0xFF), (byte)(v >> 24), (byte)((v >> 16) & 0xFF), (byte)((v >> 8) & 0xFF));
    }

    // Returns premultiplied BGRA bytes of the overlay at w x h.
    public static byte[] RenderOverlay(string shotFile, string imageDir, int w, int h)
    {
        var dv = new DrawingVisual();
        using (var dc = dv.RenderOpen())
        {
            var inv = System.Globalization.CultureInfo.InvariantCulture;
            foreach (var raw in File.ReadAllLines(shotFile))
            {
                var p = raw.Split(' ');
                if (p[0] == "image" && p.Length >= 6)
                {
                    var bmp = new BitmapImage();
                    bmp.BeginInit(); bmp.CacheOption = BitmapCacheOption.OnLoad;
                    bmp.UriSource = new Uri(Path.Combine(imageDir, p[1])); bmp.EndInit();
                    dc.DrawImage(bmp, new Rect(double.Parse(p[2], inv) * w, double.Parse(p[3], inv) * h,
                                               double.Parse(p[4], inv) * w, double.Parse(p[5], inv) * h));
                }
                else if (p[0] == "rect" && p.Length >= 6)
                {
                    dc.DrawRectangle(new SolidColorBrush(Rgba(p[5])), null,
                        new Rect(double.Parse(p[1], inv) * w, double.Parse(p[2], inv) * h,
                                 double.Parse(p[3], inv) * w, double.Parse(p[4], inv) * h));
                }
                else if (p[0] == "text" && p.Length >= 7)
                {
                    string text = string.Join(" ", p, 6, p.Length - 6);
                    double size = double.Parse(p[3], inv) * h;
                    var ft = new FormattedText(text, inv, FlowDirection.LeftToRight,
                        new Typeface(new FontFamily("Segoe UI"), FontStyles.Normal, FontWeights.SemiBold, FontStretches.Normal),
                        size, new SolidColorBrush(Rgba(p[4])), 1.0);
                    double x = double.Parse(p[1], inv) * w, y = double.Parse(p[2], inv) * h;
                    int align = int.Parse(p[5]);
                    if (align == 1) x -= ft.Width / 2; else if (align == 2) x -= ft.Width;
                    dc.DrawText(ft, new Point(x, y));
                }
            }
        }
        var rtb = new RenderTargetBitmap(w, h, 96, 96, PixelFormats.Pbgra32);
        rtb.Render(dv);
        var px = new byte[w * h * 4];
        rtb.CopyPixels(px, w * 4, 0);
        return px;
    }

    static float ToLinear(float c) { return c <= 0.04045f ? c / 12.92f : (float)Math.Pow((c + 0.055f) / 1.055f, 2.4f); }
    static byte ToSrgb8(float c)
    {
        if (c <= 0) return 0; if (c >= 1) return 255;
        float s = c <= 0.0031308f ? c * 12.92f : 1.055f * (float)Math.Pow(c, 1 / 2.4f) - 0.055f;
        return (byte)(s * 255f + 0.5f);
    }

    // ---- compose into the HDR screenshot and write HDR + SDR copies -------------------------------
    public static string Compose(string jxrIn, string shotFile, string imageDir, string jxrOut, string pngOut,
                                 double sdrWhite, double paperWhite, double peak)
    {
        BitmapSource src;
        using (var fs = File.OpenRead(jxrIn))
        {
            var dec = new WmpBitmapDecoder(fs, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad);
            src = dec.Frames[0];
        }
        if (src.Format != PixelFormats.Rgba128Float)
            src = new FormatConvertedBitmap(src, PixelFormats.Rgba128Float, null, 0);
        int w = src.PixelWidth, h = src.PixelHeight;
        var hdr = new float[w * h * 4];
        src.CopyPixels(hdr, w * 16, 0);

        var ov = RenderOverlay(shotFile, imageDir, w, h);

        // overlay is SDR desktop content: Windows shows its white at sdrWhite nits (scRGB 1.0 = 80 nits)
        float scale = (float)(sdrWhite / 80.0);
        var lut = new float[256];
        for (int i = 0; i < 256; i++) lut[i] = ToLinear(i / 255f);
        for (int i = 0, j = 0; i < w * h; i++, j += 4)
        {
            byte a8 = ov[j + 3];
            if (a8 == 0) continue;
            float a = a8 / 255f;
            // premultiplied BGRA -> straight colour -> linear
            float b = lut[Math.Min(255, ov[j] * 255 / a8)], g = lut[Math.Min(255, ov[j + 1] * 255 / a8)], r = lut[Math.Min(255, ov[j + 2] * 255 / a8)];
            hdr[j]     = r * a * scale + hdr[j]     * (1 - a);
            hdr[j + 1] = g * a * scale + hdr[j + 1] * (1 - a);
            hdr[j + 2] = b * a * scale + hdr[j + 2] * (1 - a);
            hdr[j + 3] = 1f;
        }

        var outBmp = BitmapSource.Create(w, h, 96, 96, PixelFormats.Rgba128Float, null, hdr, w * 16);
        var enc = new WmpBitmapEncoder();
        enc.ImageQualityLevel = 1.0f;
        enc.Frames.Add(BitmapFrame.Create(outBmp));
        using (var fs = File.Create(jxrOut)) enc.Save(fs);

        // SDR copy: paper white maps to 0.75, linear below 0.6, then a soft shoulder towards 1.0
        var sdr = new byte[w * h * 4];
        float k = (float)(0.75 / paperWhite * 80.0), knee = 0.6f;

        for (int i = 0, j = 0; i < w * h; i++, j += 4)
        {
            float r = Math.Max(0, hdr[j]) * k, g = Math.Max(0, hdr[j + 1]) * k, b = Math.Max(0, hdr[j + 2]) * k;
            float m = Math.Max(r, Math.Max(g, b));
            if (m > knee)
            {
                float mapped = knee + (1 - knee) * (1 - (float)Math.Exp(-(m - knee) / (1 - knee)));
                float f = mapped / m; r *= f; g *= f; b *= f;
            }
            sdr[j] = ToSrgb8(b); sdr[j + 1] = ToSrgb8(g); sdr[j + 2] = ToSrgb8(r); sdr[j + 3] = 255;
        }
        var png = new PngBitmapEncoder();
        png.Frames.Add(BitmapFrame.Create(BitmapSource.Create(w, h, 96, 96, PixelFormats.Bgra32, null, sdr, w * 4)));
        using (var fs = File.Create(pngOut)) png.Save(fs);
        return string.Format("{0}x{1}, SDR white {2:F0} nits", w, h, sdrWhite);
    }
}
'@
}

function Get-SdrWhite {
    $nits = [ShotCompose]::SdrWhiteNits([System.Windows.Forms.Screen]::PrimaryScreen.DeviceName)
    if ($nits -le 0) { $nits = 203 }
    $nits
}

function Invoke-Compose([string]$jxrFile, [string]$shotFile) {
    $base = [IO.Path]::Combine([IO.Path]::GetDirectoryName($jxrFile), [IO.Path]::GetFileNameWithoutExtension($jxrFile))
    $sdrWhite = Get-SdrWhite
    $r = [ShotCompose]::Compose($jxrFile, $shotFile, $speedoDir, "$base speedo.jxr", "$base speedo.png", $sdrWhite, 203, 890)
    Write-Log "composed $(Split-Path $jxrFile -Leaf): $r"
    "$base speedo.jxr"
}

function Read-ShotTime([string]$shotFile) {
    $line = Get-Content $shotFile -TotalCount 1
    if ($line -match '^time (\d+)') { [DateTimeOffset]::FromUnixTimeMilliseconds([long]$matches[1]).LocalDateTime } else { [datetime]::MinValue }
}

if ($Jxr) {
    if (-not $Shot) { $Shot = Join-Path $speedoDir 'last-shot.txt' }
    Invoke-Compose $Jxr $Shot
    return
}

if ($Watch) {
    $mutex = New-Object System.Threading.Mutex($false, 'Local\LarpSpeedoShotCompose')
    if (-not $mutex.WaitOne(0)) { return }      # already running
    try {
        Write-Log "watching $Videos"
        $deadline = (Get-Date).AddMinutes(3)
        while (-not (Get-Process larp -ErrorAction SilentlyContinue)) {
            if ((Get-Date) -gt $deadline) { Write-Log 'game never started; stopping'; return }
            Start-Sleep -Seconds 2
        }
        $fsw = New-Object IO.FileSystemWatcher($Videos, '*.jxr')
        $fsw.IncludeSubdirectories = $true
        $fsw.EnableRaisingEvents = $true
        $queue = [System.Collections.Generic.Queue[string]]::new()
        Register-ObjectEvent $fsw Created -Action { $Event.MessageData.Enqueue($Event.SourceEventArgs.FullPath) } -MessageData $queue | Out-Null
        $shotFile = Join-Path $speedoDir 'last-shot.txt'
        while (Get-Process larp -ErrorAction SilentlyContinue) {
            Start-Sleep -Milliseconds 500
            while ($queue.Count -gt 0) {
                $f = $queue.Dequeue()
                if ($f -like '* speedo.jxr') { continue }
                try {
                    # wait until NVIDIA has finished writing it
                    $last = -1
                    for ($i = 0; $i -lt 40; $i++) {
                        Start-Sleep -Milliseconds 250
                        $len = (Get-Item $f).Length
                        if ($len -gt 0 -and $len -eq $last) { try { [IO.File]::Open($f, 'Open', 'Read', 'None').Close(); break } catch {} }
                        $last = $len
                    }
                    Start-Sleep -Milliseconds 300
                    if (-not (Test-Path $shotFile)) { Write-Log "no last-shot.txt for $(Split-Path $f -Leaf)"; continue }
                    $age = [math]::Abs(((Get-Item $f).CreationTime - (Read-ShotTime $shotFile)).TotalSeconds)
                    $drawn = @(Get-Content $shotFile | Where-Object { $_ -match '^(image|rect|text) ' }).Count
                    if ($age -gt 10) { Write-Log "skipped $(Split-Path $f -Leaf): speedometer record is $([int]$age) s away"; continue }
                    if ($drawn -eq 0) { Write-Log "skipped $(Split-Path $f -Leaf): speedometer wasn't on screen"; continue }
                    Invoke-Compose $f $shotFile | Out-Null
                } catch { Write-Log "error on $(Split-Path $f -Leaf): $_" }
            }
        }
        Write-Log 'game closed; stopping'
    } finally { $mutex.ReleaseMutex() }
}
