# Renders resources\som.ico from the som mark (the same path as the website's Logo.tsx):
# a white "s" on a near-black rounded square, at every size Windows asks for.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$paths = @(
  'M368 455C368 300 600 165 760 165C880 165 980 240 980 335C980 420 910 477 810 477C720 477 620 413 575 415C520 417 487 450 487 495C487 570 580 610 650 640C800 705 945 800 945 925C945 1040 830 1105 685 1105C480 1105 303 950 303 815C303 740 370 688 445 688C530 688 575 740 610 800C645 860 665 905 705 905C740 905 765 880 765 840C765 780 720 710 640 680C520 625 368 580 368 455Z',
  'M860 503C930 503 1015 570 1015 660C1015 710 990 752 955 752C930 752 905 730 880 710C820 660 767 625 767 570C767 530 805 503 860 503Z'
)
$viewBox = @{ X = 290; Y = 150; W = 740; H = 970 }

function New-LogoPath([float]$scale, [float]$ox, [float]$oy) {
  $gp = New-Object System.Drawing.Drawing2D.GraphicsPath ([System.Drawing.Drawing2D.FillMode]::Winding)
  foreach ($d in $paths) {
    $tokens = [regex]::Matches($d, '[MCZ]|-?\d+(\.\d+)?') | ForEach-Object { $_.Value }
    $i = 0; $cur = $null; $gp.StartFigure()
    $pt = { param($x, $y) New-Object System.Drawing.PointF (($x - $viewBox.X) * $scale + $ox), (($y - $viewBox.Y) * $scale + $oy) }
    while ($i -lt $tokens.Count) {
      $t = $tokens[$i]
      if ($t -eq 'M') { $cur = & $pt ([float]$tokens[$i + 1]) ([float]$tokens[$i + 2]); $i += 3 }
      elseif ($t -eq 'C') {
        $i++
        while ($i -lt $tokens.Count -and $tokens[$i] -notmatch '[MCZ]') {
          $c1 = & $pt ([float]$tokens[$i]) ([float]$tokens[$i + 1])
          $c2 = & $pt ([float]$tokens[$i + 2]) ([float]$tokens[$i + 3])
          $end = & $pt ([float]$tokens[$i + 4]) ([float]$tokens[$i + 5])
          $gp.AddBezier($cur, $c1, $c2, $end); $cur = $end; $i += 6
        }
      }
      elseif ($t -eq 'Z') { $gp.CloseFigure(); $i++ }
      else { $i++ }
    }
  }
  return $gp
}

function New-IconPng([int]$size) {
  $bmp = New-Object System.Drawing.Bitmap $size, $size, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.SmoothingMode = 'AntiAlias'; $g.PixelOffsetMode = 'HighQuality'; $g.Clear([System.Drawing.Color]::Transparent)
  $r = [Math]::Max(2, $size * 0.225); $d = $r * 2
  $bg = New-Object System.Drawing.Drawing2D.GraphicsPath
  $bg.AddArc(0, 0, $d, $d, 180, 90); $bg.AddArc($size - $d - 0.01, 0, $d, $d, 270, 90)
  $bg.AddArc($size - $d - 0.01, $size - $d - 0.01, $d, $d, 0, 90); $bg.AddArc(0, $size - $d - 0.01, $d, $d, 90, 90); $bg.CloseFigure()
  $g.FillPath((New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 5, 5, 5))), $bg)
  $g.DrawPath((New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(40, 255, 255, 255)), ([Math]::Max(1, $size / 128))), $bg)
  # The mark fills 64% of the tile height (small sizes a little more, so it stays legible).
  $fill = if ($size -le 24) { 0.74 } else { 0.64 }
  $scale = $size * $fill / $viewBox.H
  $ox = ($size - $viewBox.W * $scale) / 2; $oy = ($size - $viewBox.H * $scale) / 2
  $g.FillPath([System.Drawing.Brushes]::White, (New-LogoPath $scale $ox $oy))
  $g.Dispose()
  $ms = New-Object System.IO.MemoryStream
  $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
  return , $ms.ToArray()
}

$sizes = 16, 20, 24, 32, 40, 48, 64, 128, 256
$images = foreach ($s in $sizes) { , (New-IconPng $s) }
$out = Join-Path $PSScriptRoot '..\resources\som.ico'
$fs = [System.IO.File]::Create($out)
$w = New-Object System.IO.BinaryWriter $fs
$w.Write([uint16]0); $w.Write([uint16]1); $w.Write([uint16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($k = 0; $k -lt $sizes.Count; $k++) {
  $s = $sizes[$k]; $len = $images[$k].Length
  $w.Write([byte]($(if ($s -ge 256) { 0 } else { $s }))); $w.Write([byte]($(if ($s -ge 256) { 0 } else { $s })))
  $w.Write([byte]0); $w.Write([byte]0); $w.Write([uint16]1); $w.Write([uint16]32)
  $w.Write([uint32]$len); $w.Write([uint32]$offset); $offset += $len
}
foreach ($img in $images) { $w.Write($img) }
$w.Close()
Write-Host "Wrote $((Resolve-Path $out).Path) ($((Get-Item $out).Length) bytes)"
