# 从已部署的 Release 目录生成独立本机演示包。拒绝覆盖旧目录，不收集凭据或个人数据库。
param(
    [string]$Release = "build-desktop/Release",
    [string]$Output = "out/Inspection-x64",
    [string]$VCRuntime = "",
    [switch]$WithNeu
)
$ErrorActionPreference="Stop"
$root=Split-Path $PSScriptRoot -Parent
Push-Location $root
try {
    if ((Test-Path $Output) -or (Test-Path "$Output.zip")) { throw "Output already exists. Choose a new -Output." }
    New-Item -ItemType Directory -Path $Output | Out-Null
    $files=@("DefectInspection.exe","line_benchmark.exe","main_test.exe","predict_neu.exe",
        "Qt5Core.dll","Qt5Gui.dll","Qt5Widgets.dll","Qt5Sql.dll","Qt5Charts.dll","Qt5Concurrent.dll",
        "Qt5Network.dll","onnxruntime.dll","opencv_world4120.dll","opencv_videoio_ffmpeg4120_64.dll",
        "platforms/qwindows.dll","platforms/qoffscreen.dll","imageformats/qjpeg.dll",
        "sqldrivers/qsqlite.dll","sqldrivers/qsqlmysql.dll","libmysql.dll","libcrypto-3-x64.dll",
        "libssl-3-x64.dll","models/inspection_sample.onnx")
    if ($WithNeu) { $files+="models/neu-steel.onnx" }
    foreach($file in $files) {
        $target=Join-Path $Output $file
        New-Item -Force -ItemType Directory -Path (Split-Path $target) | Out-Null
        Copy-Item -LiteralPath (Join-Path $Release $file) -Destination $target
    }
    if ($VCRuntime) { Copy-Item "$VCRuntime/*.dll" $Output }
    if ($WithNeu) {
        $photos=Get-ChildItem -LiteralPath "$Release/data/neu/images" -File -Filter "*.jpg"
        if ($photos.Count -ne 360) { throw "Run python tools/prepare_neu.py first" }
        New-Item -ItemType Directory -Path "$Output/data/neu/images" -Force | Out-Null
        $photos | Copy-Item -Destination "$Output/data/neu/images"
    }
    Copy-Item -LiteralPath "docs/neu.md","docs/results","sql" -Destination $Output -Recurse
    New-Item -ItemType Directory "$Output/notices" | Out-Null
    $noticeFiles=@("build/sdk/onnxruntime-win-x64-1.23.2/LICENSE",
        "build/sdk/onnxruntime-win-x64-1.23.2/ThirdPartyNotices.txt","build/sdk/opencv/build/LICENSE",
        "build/sdk/opencv/build/etc/licenses","build/sdk/mysql-8.0.43-winx64/LICENSE")
    foreach($file in $noticeFiles) {
        $tag=$file.Split('/')[2]
        New-Item -ItemType Directory -Path "$Output/notices/$tag" -Force | Out-Null
        Copy-Item -LiteralPath $file -Destination "$Output/notices/$tag" -Recurse
    }
    if ($env:QT_SRC) {
        Copy-Item "$env:QT_SRC/qtbase/LICENSE.*" "$Output/notices"
    }
    '@echo off','start "" /D "%~dp0" "%~dp0DefectInspection.exe" --sqlite' |
        Set-Content "$Output/Start-SQLite.cmd" -Encoding ASCII
    '@echo off','start "" /D "%~dp0" "%~dp0DefectInspection.exe"' |
        Set-Content "$Output/Start-MySQL.cmd" -Encoding ASCII
    Copy-Item "docs/windows.md" "$Output/README.md"
    tar.exe -a -cf "$Output.zip" -C (Split-Path $Output -Parent) (Split-Path $Output -Leaf)
    if ($LASTEXITCODE -ne 0) { throw "Packaging failed" }
    Get-FileHash "$Output.zip" | Format-List
} finally { Pop-Location }
