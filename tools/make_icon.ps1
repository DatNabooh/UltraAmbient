# Generates src\app.ico (PNG-compressed multi-size icon). Run with Windows PowerShell 5.1.
param([string]$Out = (Join-Path $PSScriptRoot "..\src\app.ico"))
Add-Type -AssemblyName System.Drawing

function New-IconPng([int]$s) {
    $bmp = New-Object System.Drawing.Bitmap $s, $s, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = 'AntiAlias'; $g.InterpolationMode = 'HighQualityBicubic'
    $g.Clear([System.Drawing.Color]::Transparent)

    # Rounded dark background
    $r = [Math]::Max(2, [int]($s * 0.18))
    $path = New-Object System.Drawing.Drawing2D.GraphicsPath
    $path.AddArc(0, 0, 2*$r, 2*$r, 180, 90); $path.AddArc($s-2*$r-1, 0, 2*$r, 2*$r, 270, 90)
    $path.AddArc($s-2*$r-1, $s-2*$r-1, 2*$r, 2*$r, 0, 90); $path.AddArc(0, $s-2*$r-1, 2*$r, 2*$r, 90, 90)
    $path.CloseFigure()
    $g.FillPath((New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 18, 18, 26))), $path)
    $g.SetClip($path)

    # Side glows
    $h = $s * 0.62; $y = ($s - $h) / 2
    $lw = $s * 0.30
    $lr = New-Object System.Drawing.RectangleF 0, $y, $lw, $h
    $lb = New-Object System.Drawing.Drawing2D.LinearGradientBrush $lr, ([System.Drawing.Color]::FromArgb(40, 255, 120, 30)), ([System.Drawing.Color]::FromArgb(255, 255, 150, 40)), 0.0
    $g.FillRectangle($lb, $lr)
    $rr = New-Object System.Drawing.RectangleF ($s - $lw), $y, $lw, $h
    $rb = New-Object System.Drawing.Drawing2D.LinearGradientBrush $rr, ([System.Drawing.Color]::FromArgb(255, 150, 90, 255)), ([System.Drawing.Color]::FromArgb(40, 90, 60, 255)), 0.0
    $g.FillRectangle($rb, $rr)

    # Center "game" screen
    $cw = $s * 0.44; $cx = ($s - $cw) / 2
    $cr = New-Object System.Drawing.RectangleF $cx, $y, $cw, $h
    $cb = New-Object System.Drawing.Drawing2D.LinearGradientBrush $cr, ([System.Drawing.Color]::FromArgb(255, 255, 170, 60)), ([System.Drawing.Color]::FromArgb(255, 140, 100, 255)), 0.0
    $g.FillRectangle($cb, $cr)
    if ($s -ge 32) {
        $pen = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(255, 245, 245, 255)), ([Math]::Max(1, $s / 48))
        $g.DrawRectangle($pen, $cx, $y, $cw, $h)
    }
    $g.Dispose()
    $ms = New-Object System.IO.MemoryStream
    $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
    return ,$ms.ToArray()
}

$sizes = 16, 20, 24, 32, 40, 48, 64, 256
$pngs = foreach ($s in $sizes) { ,(New-IconPng $s) }
$fs = [System.IO.File]::Create($Out); $bw = New-Object System.IO.BinaryWriter $fs
$bw.Write([UInt16]0); $bw.Write([UInt16]1); $bw.Write([UInt16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $s = $sizes[$i]; $d = $pngs[$i]
    $bw.Write([byte]($(if ($s -ge 256) { 0 } else { $s }))); $bw.Write([byte]($(if ($s -ge 256) { 0 } else { $s })))
    $bw.Write([byte]0); $bw.Write([byte]0); $bw.Write([UInt16]1); $bw.Write([UInt16]32)
    $bw.Write([UInt32]$d.Length); $bw.Write([UInt32]$offset); $offset += $d.Length
}
foreach ($d in $pngs) { $bw.Write($d) }
$bw.Close()
Write-Host "Icon written: $Out"
