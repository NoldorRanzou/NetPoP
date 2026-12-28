# NetPoP: builds the icon of the programs (src/icon.ico) and of the window (data/icon.png).
# Two princes cross their swords in front of a globe. The small sizes only have one prince, so that it can be recognized.
# Run it from the NetPoP folder: powershell -ExecutionPolicy Bypass -File tools\make_icon.ps1
Add-Type -AssemblyName System.Drawing
$root = Split-Path $PSScriptRoot
$sprite = Join-Path $root 'data\KID\res{0}.png'

function Get-Prince($number, $isRed, $flip) {
	$file = New-Object Drawing.Bitmap ($sprite -f $number)
	$image = New-Object Drawing.Bitmap ($file.Width + 2), ($file.Height + 2)
	$solid = @{}
	for ($y = 0; $y -lt $file.Height; $y++) {
		for ($x = 0; $x -lt $file.Width; $x++) {
			$c = $file.GetPixel($x, $y)
			if ($c.A -eq 0 -or ($c.R + $c.G + $c.B) -eq 0) { continue }
			# The clothes are the only light color.
			if ($isRed -and $c.B -gt 140) { $c = [Drawing.Color]::FromArgb($c.R, [int]($c.G * 0.27), [int]($c.B * 0.27)) }
			$image.SetPixel($x + 1, $y + 1, $c); $solid["$($x + 1),$($y + 1)"] = $true
		}
	}
	# Dark outline
	for ($y = 0; $y -lt $image.Height; $y++) {
		for ($x = 0; $x -lt $image.Width; $x++) {
			if ($solid["$x,$y"]) { continue }
			if ($solid["$($x - 1),$y"] -or $solid["$($x + 1),$y"] -or $solid["$x,$($y - 1)"] -or $solid["$x,$($y + 1)"]) {
				$image.SetPixel($x, $y, [Drawing.Color]::FromArgb(8, 14, 34))
			}
		}
	}
	$file.Dispose()
	if ($flip) { $image.RotateFlip('RotateNoneFlipX') }
	return $image
}

function Add-Line($g, $color, $width, $x1, $y1, $x2, $y2) {
	$pen = New-Object Drawing.Pen ([Drawing.Color]$color), $width
	$pen.StartCap = $pen.EndCap = 'Round'
	$g.DrawLine($pen, [single]$x1, [single]$y1, [single]$x2, [single]$y2); $pen.Dispose()
}

function Add-Sword($g, $x1, $y1, $x2, $y2, $width) {
	Add-Line $g ([Drawing.Color]::FromArgb(8, 14, 34)) ($width + 6) $x1 $y1 $x2 $y2
	Add-Line $g ([Drawing.Color]::FromArgb(235, 242, 255)) $width $x1 $y1 $x2 $y2
}

function New-Picture($isSmall) {
	$b = New-Object Drawing.Bitmap 256, 256
	$g = [Drawing.Graphics]::FromImage($b)
	$g.SmoothingMode = 'AntiAlias'; $g.PixelOffsetMode = 'Half'; $g.InterpolationMode = 'NearestNeighbor'
	$path = New-Object Drawing.Drawing2D.GraphicsPath
	$path.AddEllipse(4, 4, 248, 248)
	$fill = New-Object Drawing.Drawing2D.PathGradientBrush $path
	$fill.CenterPoint = New-Object Drawing.PointF 96, 80
	$fill.CenterColor = [Drawing.Color]::FromArgb(44, 124, 214)
	$fill.SurroundColors = @([Drawing.Color]::FromArgb(12, 34, 92))
	$g.FillPath($fill, $path)
	# Meridians and parallels
	$width = if ($isSmall) { 9 } else { 4 }
	$pen = New-Object Drawing.Pen ([Drawing.Color]::FromArgb(110, 200, 255)), $width
	$g.DrawLine($pen, 128, 6, 128, 250); $g.DrawLine($pen, 6, 128, 250, 128)
	$g.DrawEllipse($pen, 64, 6, 128, 244)
	foreach ($h in 62) { $half = [math]::Sqrt(122 * 122 - $h * $h); $g.DrawLine($pen, [single](128 - $half), 128 - $h, [single](128 + $half), 128 - $h); $g.DrawLine($pen, [single](128 - $half), 128 + $h, [single](128 + $half), 128 + $h) }
	$rim = New-Object Drawing.Pen ([Drawing.Color]::FromArgb(255, 196, 64)), $(if ($isSmall) { 14 } else { 9 })
	$g.DrawEllipse($rim, 8, 8, 240, 240)
	if ($isSmall) {
		$p = Get-Prince 581 $false $true
		Add-Sword $g 148 146 226 38 14
		$g.DrawImage($p, 4, 12, $p.Width * 6, $p.Height * 6)
	} else {
		$white = Get-Prince 581 $false $true; $red = Get-Prince 581 $true $false
		$s = 4; $y = 62
		Add-Sword $g 164 128 104 30 7
		Add-Sword $g 92 128 152 30 7
		$g.DrawImage($white, 0, $y, $white.Width * $s, $white.Height * $s)
		$g.DrawImage($red, 256 - $red.Width * $s, $y, $red.Width * $s, $red.Height * $s)
	}
	$g.Dispose()
	return $b
}

function Resize-Picture($source, $size) {
	$b = New-Object Drawing.Bitmap $size, $size
	$g = [Drawing.Graphics]::FromImage($b)
	$g.InterpolationMode = 'HighQualityBicubic'; $g.PixelOffsetMode = 'HighQuality'; $g.CompositingQuality = 'HighQuality'
	$g.DrawImage($source, 0, 0, $size, $size); $g.Dispose()
	return $b
}

$big = New-Picture $false
$small = New-Picture $true
$pictures = foreach ($size in 16, 24, 32, 48, 64, 128, 256) {
	$b = Resize-Picture $(if ($size -le 48) { $small } else { $big }) $size
	if ($size -eq 64) { $b.Save((Join-Path $root 'data\icon.png')) }
	$stream = New-Object IO.MemoryStream
	$b.Save($stream, [Drawing.Imaging.ImageFormat]::Png)
	[pscustomobject]@{Size = $size; Data = $stream.ToArray()}
}
$out = New-Object IO.BinaryWriter ([IO.File]::Create((Join-Path $root 'src\icon.ico')))
$out.Write([uint16]0); $out.Write([uint16]1); $out.Write([uint16]$pictures.Count)
$offset = 6 + 16 * $pictures.Count
foreach ($p in $pictures) {
	$out.Write([byte]($p.Size % 256)); $out.Write([byte]($p.Size % 256)); $out.Write([uint16]0)
	$out.Write([uint16]1); $out.Write([uint16]32); $out.Write([uint32]$p.Data.Length); $out.Write([uint32]$offset)
	$offset += $p.Data.Length
}
foreach ($p in $pictures) { $out.Write($p.Data) }
$out.Close()
