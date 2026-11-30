# Generates assets/hud.ico: a dark rounded tile with three teal "meter" bars,
# matching the HUD's colors. Each size is drawn separately so small sizes
# stay crisp. Run:  powershell -ExecutionPolicy Bypass -File assets\make-icon.ps1
param(
    [string]$OutFile = (Join-Path $PSScriptRoot 'hud.ico'),
    [string]$PreviewFile = ''
)

Add-Type -AssemblyName System.Drawing

$Background = [System.Drawing.Color]::FromArgb(255, 25, 28, 36)    # PANEL_COLOR
$Border     = [System.Drawing.Color]::FromArgb(255, 70, 85, 105)   # HUD border
$Accent     = [System.Drawing.Color]::FromArgb(255, 80, 200, 160)  # ACCENT_COLOR
$BarHeights = 0.45, 0.85, 0.65                                     # fraction of bar area
$Sizes      = 16, 20, 24, 32, 40, 48, 64, 256

function New-IconBitmap([int]$s) {
    $bmp = New-Object System.Drawing.Bitmap $s, $s, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.Clear([System.Drawing.Color]::Transparent)
    $g.SmoothingMode = 'AntiAlias'
    $g.PixelOffsetMode = 'HighQuality'

    # Rounded tile
    $r = [Math]::Max(2.0, $s * 0.22); $d = $r * 2; $e = $s - 0.5
    $path = New-Object System.Drawing.Drawing2D.GraphicsPath
    $path.AddArc(0.5, 0.5, $d, $d, 180, 90)
    $path.AddArc($e - $d, 0.5, $d, $d, 270, 90)
    $path.AddArc($e - $d, $e - $d, $d, $d, 0, 90)
    $path.AddArc(0.5, $e - $d, $d, $d, 90, 90)
    $path.CloseFigure()
    $g.FillPath((New-Object System.Drawing.SolidBrush $Background), $path)
    if ($s -ge 32) {
        $g.DrawPath((New-Object System.Drawing.Pen $Border, ([Math]::Max(1.0, $s / 48.0))), $path)
    }

    # Three bars, snapped to whole pixels so small sizes are sharp
    $g.SmoothingMode = 'None'
    $margin = [Math]::Round($s * 0.22)
    $area   = $s - 2 * $margin
    $barW   = [Math]::Max(1, [Math]::Floor($area / 4))
    $gap    = [Math]::Max(1, [Math]::Floor(($area - 3 * $barW) / 2))
    $left   = [Math]::Floor(($s - (3 * $barW + 2 * $gap)) / 2)
    $bottom = $s - $margin
    $brush  = New-Object System.Drawing.SolidBrush $Accent
    for ($i = 0; $i -lt 3; $i++) {
        $h = [Math]::Max(2, [Math]::Round($area * $BarHeights[$i]))
        $g.FillRectangle($brush, [int]($left + $i * ($barW + $gap)), [int]($bottom - $h), [int]$barW, [int]$h)
    }

    $g.Dispose()
    return $bmp
}

# Classic (BMP) icon image: header + bottom-up BGRA pixels + empty AND mask.
# Used for sizes under 256, which every Windows API can read.
function Get-DibBytes($bmp) {
    $s = $bmp.Width
    $ms = New-Object System.IO.MemoryStream
    $w = New-Object System.IO.BinaryWriter $ms
    $w.Write([UInt32]40); $w.Write([Int32]$s); $w.Write([Int32]($s * 2))
    $w.Write([UInt16]1); $w.Write([UInt16]32); $w.Write([UInt32]0)
    $maskStride = [Math]::Floor(($s + 31) / 32) * 4
    $w.Write([UInt32]($s * $s * 4 + $maskStride * $s))
    $w.Write([Int32]0); $w.Write([Int32]0); $w.Write([UInt32]0); $w.Write([UInt32]0)
    for ($y = $s - 1; $y -ge 0; $y--) {
        for ($x = 0; $x -lt $s; $x++) {
            $c = $bmp.GetPixel($x, $y)
            $w.Write([Byte]$c.B); $w.Write([Byte]$c.G); $w.Write([Byte]$c.R); $w.Write([Byte]$c.A)
        }
    }
    $w.Write((New-Object Byte[] ($maskStride * $s)))
    $w.Flush()
    return ,$ms.ToArray()
}

# Build the .ico: header + directory + images (BMP for small sizes, PNG for 256)
$images = foreach ($s in $Sizes) {
    $bmp = New-IconBitmap $s
    $ms = New-Object System.IO.MemoryStream
    if ($s -ge 256) { $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png) }
    else { $bytes = Get-DibBytes $bmp; $ms.Write($bytes, 0, $bytes.Length) }
    if ($PreviewFile -and $s -eq 256) { $bmp.Save($PreviewFile, [System.Drawing.Imaging.ImageFormat]::Png) }
    $bmp.Dispose()
    ,@($s, $ms.ToArray())
}

$out = New-Object System.IO.MemoryStream
$w = New-Object System.IO.BinaryWriter $out
$w.Write([UInt16]0); $w.Write([UInt16]1); $w.Write([UInt16]$images.Count)
$offset = 6 + 16 * $images.Count
foreach ($img in $images) {
    $s = $img[0]; $data = $img[1]
    $dim = if ($s -ge 256) { 0 } else { $s }
    $w.Write([Byte]$dim); $w.Write([Byte]$dim); $w.Write([Byte]0); $w.Write([Byte]0)
    $w.Write([UInt16]1); $w.Write([UInt16]32)
    $w.Write([UInt32]$data.Length); $w.Write([UInt32]$offset)
    $offset += $data.Length
}
foreach ($img in $images) { $w.Write([Byte[]]$img[1]) }
$w.Flush()
[System.IO.File]::WriteAllBytes($OutFile, $out.ToArray())
Write-Host "Wrote $OutFile ($($images.Count) sizes)"
