# Draws the "Edge graph" app icon at each size and writes src\sys-monitor.ico.
# Not part of the build. Run it only to change the icon.
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing
$root = Split-Path $PSScriptRoot -Parent

$sizes = 16, 20, 24, 32, 36, 40, 48, 64, 256
# Graph line on a 64-unit tile, left to right. The area below it is filled.
$curve = @(@(0, 48), @(14, 46), @(24, 34), @(34, 38), @(46, 18), @(64, 18))

function Color([string]$hex) { [System.Drawing.ColorTranslator]::FromHtml($hex) }
function RoundRect([float]$x, [float]$y, [float]$w, [float]$h, [float]$r) {
  $p = New-Object System.Drawing.Drawing2D.GraphicsPath
  $d = 2 * $r
  $p.AddArc($x, $y, $d, $d, 180, 90)
  $p.AddArc($x + $w - $d, $y, $d, $d, 270, 90)
  $p.AddArc($x + $w - $d, $y + $h - $d, $d, $d, 0, 90)
  $p.AddArc($x, $y + $h - $d, $d, $d, 90, 90)
  $p.CloseFigure()
  return $p
}
function NewCanvas([int]$n) {
  $b = New-Object System.Drawing.Bitmap $n, $n, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $c = [System.Drawing.Graphics]::FromImage($b)
  $c.SmoothingMode = "AntiAlias"; $c.PixelOffsetMode = "Half"
  return $b, $c
}

$images = @()
foreach ($n in $sizes) {
  $k = $n / 64
  $pen = [Math]::Max(2, [Math]::Round(4 * $k))
  $half = ($pen % 2) / 2  # keeps the flat end of the line on whole pixels

  # The graph goes on its own square, then fills the tile as a brush so the corners stay smooth.
  $art, $ag = NewCanvas $n
  $ag.Clear((Color "#080808"))
  $pts = [System.Drawing.PointF[]]@($curve | ForEach-Object {
    New-Object System.Drawing.PointF ([float]($_[0] * $k)), ([float]([Math]::Round($_[1] * $k) + $half))
  })
  $area = $pts + (New-Object System.Drawing.PointF $n, $n) + (New-Object System.Drawing.PointF 0, $n)
  $fill = New-Object System.Drawing.SolidBrush (Color "#343434")
  $ag.FillPolygon($fill, [System.Drawing.PointF[]]$area)
  $edge = New-Object System.Drawing.Pen (Color "#F5F5F5"), $pen
  $edge.LineJoin = "Round"; $edge.StartCap = "Square"; $edge.EndCap = "Square"
  $ag.DrawLines($edge, $pts)
  $fill.Dispose(); $edge.Dispose(); $ag.Dispose()

  $bmp, $g = NewCanvas $n
  $m = if ($n -ge 32) { [Math]::Round($k) } else { 0 }
  if ($n -ge 32 -and $m -lt 1) { $m = 1 }
  $line = [Math]::Max(1, [Math]::Round(1.5 * $k))
  $r = 14 * $k
  $outer = RoundRect $m $m ($n - 2 * $m) ($n - 2 * $m) $r
  $inner = RoundRect ($m + $line) ($m + $line) ($n - 2 * ($m + $line)) ($n - 2 * ($m + $line)) ($r - $line)
  $rim = New-Object System.Drawing.SolidBrush (Color "#5A5A5A")
  $tex = New-Object System.Drawing.TextureBrush $art
  $g.FillPath($rim, $outer)
  $g.FillPath($tex, $inner)
  $rim.Dispose(); $tex.Dispose(); $outer.Dispose(); $inner.Dispose(); $art.Dispose(); $g.Dispose()

  $ms = New-Object IO.MemoryStream
  if ($n -eq 256) {
    $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
  } else {
    $w = New-Object IO.BinaryWriter $ms
    $w.Write([int]40); $w.Write([int]$n); $w.Write([int](2 * $n)); $w.Write([int16]1); $w.Write([int16]32)
    1..6 | ForEach-Object { $w.Write([int]0) }
    for ($y = $n - 1; $y -ge 0; $y--) { for ($x = 0; $x -lt $n; $x++) { $w.Write([int]$bmp.GetPixel($x, $y).ToArgb()) } }
    $w.Write((New-Object byte[] ([int]([Math]::Ceiling($n / 32) * 4 * $n))))
    $w.Flush()
  }
  $images += , @($n, $ms.ToArray())
  $bmp.Dispose()
}

$out = New-Object IO.MemoryStream
$w = New-Object IO.BinaryWriter $out
$w.Write([int16]0); $w.Write([int16]1); $w.Write([int16]$images.Count)
$off = 6 + 16 * $images.Count
foreach ($i in $images) {
  $b = [byte]($i[0] % 256)
  $w.Write($b); $w.Write($b); $w.Write([int16]0); $w.Write([int16]1); $w.Write([int16]32)
  $w.Write([int]$i[1].Length); $w.Write([int]$off)
  $off += $i[1].Length
}
foreach ($i in $images) { $w.Write([byte[]]$i[1]) }
$w.Flush()
[IO.File]::WriteAllBytes("$root\src\sys-monitor.ico", $out.ToArray())
"sys-monitor.ico: $($images.Count) sizes, $($out.Length) bytes"
