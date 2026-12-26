param(
    [string]$OutputPath = (Join-Path (Split-Path -Parent $PSScriptRoot) "src\app\quickview.ico")
)

$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing

function New-QuickViewBitmap([int]$size) {
    $bmp = New-Object System.Drawing.Bitmap($size, $size, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.Clear([System.Drawing.Color]::Transparent)

    $pad = [float]($size * 0.06)
    $w = [float]($size - 2 * $pad)
    $r = [float]($size * 0.24)
    $d = $r * 2.0

    # Rounded blue background
    $bgPath = New-Object System.Drawing.Drawing2D.GraphicsPath
    $bgPath.AddArc($pad, $pad, $d, $d, 180, 90)
    $bgPath.AddArc($pad + $w - $d, $pad, $d, $d, 270, 90)
    $bgPath.AddArc($pad + $w - $d, $pad + $w - $d, $d, $d, 0, 90)
    $bgPath.AddArc($pad, $pad + $w - $d, $d, $d, 90, 90)
    $bgPath.CloseFigure()

    $bgBrush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 37, 99, 235))
    $g.FillPath($bgBrush, $bgPath)

    # Stylized white eye glyph matching TrayController::createAppIcon()
    $cx = [float]($size * 0.5)
    $cy = [float]($size * 0.5)
    $rx = [float]($size * 0.30)
    $ry = [float]($size * 0.20)

    $eyePath = New-Object System.Drawing.Drawing2D.GraphicsPath
    $pLeft = New-Object System.Drawing.PointF(($cx - $rx), $cy)
    $pTopCtrl1 = New-Object System.Drawing.PointF(($cx - $rx * 0.35), ($cy - $ry * 1.35))
    $pTopCtrl2 = New-Object System.Drawing.PointF(($cx + $rx * 0.35), ($cy - $ry * 1.35))
    $pRight = New-Object System.Drawing.PointF(($cx + $rx), $cy)
    $pBotCtrl1 = New-Object System.Drawing.PointF(($cx + $rx * 0.35), ($cy + $ry * 1.35))
    $pBotCtrl2 = New-Object System.Drawing.PointF(($cx - $rx * 0.35), ($cy + $ry * 1.35))
    $eyePath.AddBezier($pLeft, $pTopCtrl1, $pTopCtrl2, $pRight)
    $eyePath.AddBezier($pRight, $pBotCtrl1, $pBotCtrl2, $pLeft)
    $eyePath.CloseFigure()

    $whiteBrush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::White)
    $g.FillPath($whiteBrush, $eyePath)

    # Pupil
    $pr = [float]($size * 0.105)
    $g.FillEllipse($bgBrush, $cx - $pr, $cy - $pr, $pr * 2, $pr * 2)

    # Highlight dot
    $hr = [float]($size * 0.032)
    $g.FillEllipse($whiteBrush, $cx + [float]($size * 0.03) - $hr, $cy - [float]($size * 0.03) - $hr, $hr * 2, $hr * 2)

    $whiteBrush.Dispose()
    $bgBrush.Dispose()
    $eyePath.Dispose()
    $bgPath.Dispose()
    $g.Dispose()
    return $bmp
}

$sizes = @(16, 24, 32, 48, 64, 128, 256)
$pngStreams = @()

foreach ($sz in $sizes) {
    $bmp = New-QuickViewBitmap $sz
    $ms = New-Object System.IO.MemoryStream
    $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    $pngStreams += ,@{ Size = $sz; Bytes = $ms.ToArray() }
    $ms.Dispose()
}

$parentDir = Split-Path -Parent $OutputPath
if (-not (Test-Path $parentDir)) { New-Item -ItemType Directory -Force -Path $parentDir | Out-Null }

$fs = [System.IO.File]::Create($OutputPath)
$bw = New-Object System.IO.BinaryWriter($fs)
try {
    # ICONDIR header
    $bw.Write([uint16]0)             # reserved
    $bw.Write([uint16]1)             # type = ICO
    $bw.Write([uint16]$sizes.Count)  # image count

    $offset = [uint32](6 + 16 * $sizes.Count)
    foreach ($entry in $pngStreams) {
        $dimByte = if ($entry.Size -ge 256) { [byte]0 } else { [byte]$entry.Size }
        $len = [uint32]$entry.Bytes.Length
        $bw.Write($dimByte)     # width
        $bw.Write($dimByte)     # height
        $bw.Write([byte]0)      # color count
        $bw.Write([byte]0)      # reserved
        $bw.Write([uint16]1)    # planes
        $bw.Write([uint16]32)   # bit count
        $bw.Write($len)         # byte size
        $bw.Write($offset)      # offset
        $offset += $len
    }

    foreach ($entry in $pngStreams) {
        $bw.Write($entry.Bytes)
    }
} finally {
    $bw.Close()
    $fs.Close()
}

Write-Host "Generated multi-res icon: $OutputPath ($((Get-Item $OutputPath).Length) bytes)" -ForegroundColor Green
