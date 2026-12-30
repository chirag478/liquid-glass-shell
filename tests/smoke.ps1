# Runs the built program on real Windows: draws the demo window in several
# states, then starts the full shell, kills it, and checks the taskbar returns.
param([string]$Exe, [string]$Out = 'shots')
$ErrorActionPreference = 'Stop'
$Exe = (Resolve-Path $Exe).Path
New-Item -ItemType Directory -Force $Out | Out-Null
$Out = (Resolve-Path $Out).Path
Add-Type -AssemblyName System.Drawing
Add-Type @'
using System; using System.Text; using System.Runtime.InteropServices;
public static class Win {
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string c, string t);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowDisplayAffinity(IntPtr h, out uint a);
}
'@

$shots = [ordered]@{
  light    = '--light --look 0'
  dark     = '--dark --look 2 --backdrop 3 --open control'
  search   = '--dark --open search'
  settings = '--light --look 1 --open settings'
}
foreach ($name in $shots.Keys) {
  $bmp = Join-Path $Out "$name.bmp"
  $p = Start-Process $Exe -ArgumentList "--demo --shot `"$bmp`" $($shots[$name])" -PassThru
  if (-not $p.WaitForExit(60000)) { $p.Kill(); throw "$name did not finish (an error box may be open)" }
  if ($p.ExitCode -ne 0) { throw "$name exited with code $($p.ExitCode)" }
  $img = [Drawing.Bitmap]::new($bmp)
  $colours = @{}
  for ($x = 5; $x -lt $img.Width; $x += 37) { for ($y = 5; $y -lt $img.Height; $y += 37) { $colours[$img.GetPixel($x, $y).ToArgb()] = 1 } }
  $size = "$($img.Width)x$($img.Height)"
  $img.Save((Join-Path $Out "$name.png"), [Drawing.Imaging.ImageFormat]::Png)
  $img.Dispose()
  Remove-Item $bmp
  Write-Host "demo $name`: $size, $($colours.Count) sampled colours"
  if ($colours.Count -lt 50) { throw "$name looks blank" }
}

$bar = [Win]::FindWindow('Shell_TrayWnd', $null)
$hadBar = $bar -ne [IntPtr]::Zero -and [Win]::IsWindowVisible($bar)
Write-Host "Windows build $([Environment]::OSVersion.Version), taskbar visible before: $hadBar"
$stats = Join-Path $Out 'stats.txt'
$p = Start-Process $Exe -ArgumentList "--stats `"$stats`"" -PassThru
Start-Sleep 8
if ($p.HasExited) { throw "the full shell exited with code $($p.ExitCode)" }
$glass = [Win]::FindWindow('LiquidGlassShell', 'Liquid Glass')
if ($glass -eq [IntPtr]::Zero -or -not [Win]::IsWindowVisible($glass)) { $p.Kill(); throw 'the glass overlay is not showing (an error box may be open)' }
$affinity = 0
[void][Win]::GetWindowDisplayAffinity($glass, [ref]$affinity)
Write-Host "full shell running; overlay capture exclusion: 0x$($affinity.ToString('x'))"
if ($affinity -ne 0x11) { $p.Kill(); throw 'the overlay is not excluded from capture' }
if ($hadBar -and [Win]::IsWindowVisible($bar)) { $p.Kill(); throw 'the taskbar was not hidden' }
$cpu = $p.TotalProcessorTime; Start-Sleep 5; $p.Refresh()
Write-Host ("CPU while idle: {0:n0}% of one core" -f (($p.TotalProcessorTime - $cpu).TotalSeconds / 5 * 100))
Write-Host 'busiest threads (seconds):' (($p.Threads | Sort-Object TotalProcessorTime -Descending | Select-Object -First 6 | ForEach-Object { '{0:n1}' -f $_.TotalProcessorTime.TotalSeconds }) -join ', ')
$p.Kill(); $p.WaitForExit()
if (-not (Test-Path $stats)) { throw 'the shell never finished a pass of its main loop' }
Get-Content $stats
if ((Get-Content $stats) -match 'message 0x') { throw 'a window is flooded with messages (see above)' }
Start-Sleep 3
if ($hadBar -and -not [Win]::IsWindowVisible($bar)) { throw 'the taskbar did not come back after a crash' }
if (Get-Process LiquidGlassShell -ErrorAction SilentlyContinue) { throw 'a helper process was left running' }
Write-Host 'full shell: started, hid the taskbar, was killed, taskbar restored'
