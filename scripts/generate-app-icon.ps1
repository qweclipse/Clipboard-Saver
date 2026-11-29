$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName WindowsBase,PresentationCore,PresentationFramework
$resources = Join-Path (Split-Path -Parent $PSScriptRoot) resources
[xml]$source = Get-Content -LiteralPath (Join-Path $resources icons/clipboard.svg) -Raw
$white = [Windows.Media.Brushes]::White
$pen = [Windows.Media.Pen]::new($white, 2)
$pen.StartLineCap = $pen.EndLineCap = [Windows.Media.PenLineCap]::Round
$pen.LineJoin = [Windows.Media.PenLineJoin]::Round
$accent = [Windows.Media.SolidColorBrush]::new([Windows.Media.Color]::FromRgb(18, 103, 220))
$frames = foreach ($size in (16, 20, 24, 32, 40, 48, 64, 128, 256)) {
    $visual = [Windows.Media.DrawingVisual]::new()
    $dc = $visual.RenderOpen()
    try {
        $dc.PushTransform([Windows.Media.ScaleTransform]::new($size / 32.0, $size / 32.0))
        $dc.DrawRoundedRectangle($accent, $null, [Windows.Rect]::new(1,1,30,30), 7, 7)
        $dc.PushTransform([Windows.Media.TranslateTransform]::new(4,4))
        foreach ($node in $source.DocumentElement.ChildNodes) {
            if ($node.LocalName -eq 'path') {
                $dc.DrawGeometry($null, $pen, [Windows.Media.Geometry]::Parse($node.d))
            }
            if ($node.LocalName -eq 'rect') {
                $dc.DrawRoundedRectangle($null, $pen,
                    [Windows.Rect]::new([double]$node.x,[double]$node.y,[double]$node.width,[double]$node.height),
                    [double]$node.rx, [double]$node.rx)
            }
        }
    } finally { $dc.Close() }
    $bitmap = [Windows.Media.Imaging.RenderTargetBitmap]::new($size,$size,96,96,[Windows.Media.PixelFormats]::Pbgra32)
    $bitmap.Render($visual)
    $encoder = [Windows.Media.Imaging.PngBitmapEncoder]::new()
    $encoder.Frames.Add([Windows.Media.Imaging.BitmapFrame]::Create($bitmap))
    $stream = [IO.MemoryStream]::new()
    try {
        $encoder.Save($stream)
        [pscustomobject]@{ Size = $size; Bytes = $stream.ToArray() }
    } finally { $stream.Dispose() }
}
$stream = [IO.File]::Create((Join-Path $resources ClipboardSaver.ico))
$writer = [IO.BinaryWriter]::new($stream)
try {
    $writer.Write([uint16]0)
    $writer.Write([uint16]1)
    $writer.Write([uint16]$frames.Count)
    $offset = 6 + 16 * $frames.Count
    foreach ($frame in $frames) {
        $writer.Write([byte]($frame.Size % 256))
        $writer.Write([byte]($frame.Size % 256))
        $writer.Write([uint16]0)
        $writer.Write([uint16]1)
        $writer.Write([uint16]32)
        $writer.Write([uint32]$frame.Bytes.Length)
        $writer.Write([uint32]$offset)
        $offset += $frame.Bytes.Length
    }
    foreach ($frame in $frames) { $writer.Write([byte[]]$frame.Bytes) }
} finally { $writer.Dispose() }
