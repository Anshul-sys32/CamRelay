param([Parameter(Mandatory=$true)][string]$OutputDir)
$ErrorActionPreference = 'Stop'
$commit = 'a4831804b33d9e8575c075d83e1584ca133c77f6'
$root = Join-Path ([IO.Path]::GetTempPath()) ("camrelay-camera-" + [Guid]::NewGuid())
New-Item -ItemType Directory -Force $OutputDir | Out-Null
$out = (Resolve-Path $OutputDir).Path
function Run([scriptblock]$command) {
    & $command
    if ($LASTEXITCODE -ne 0) { throw "Native command failed: $LASTEXITCODE" }
}
function Replace-Exact([string]$path,[string]$old,[string]$new) {
    $s = [IO.File]::ReadAllText($path)
    if (!$s.Contains($old)) { throw "Pinned source changed: $path" }
    [IO.File]::WriteAllText($path,$s.Replace($old,$new),[Text.UTF8Encoding]::new($false))
}
try {
    Run { git init $root }
    Run { git -C $root fetch --depth 1 https://github.com/tshino/softcam.git $commit }
    Run { git -C $root checkout --detach FETCH_HEAD }
    if ((git -C $root rev-parse HEAD).Trim() -ne $commit) { throw 'Wrong Softcam revision' }
    $filter = Join-Path $root 'src/softcam/softcam.cpp'
    Replace-Exact $filter '0xaef3b972, 0x5fa5, 0x4647, 0x95, 0x71, 0x35, 0x8e, 0xb4, 0x72, 0xbc, 0x9e' '0xe6f5f927, 0x8ea4, 0x4b9d, 0xb7, 0x2c, 0x2b, 0xe4, 0x0d, 0x7d, 0x02, 0xc1'
    Replace-Exact $filter 'AEF3B972-5FA5-4647-9571-358EB472BC9E' 'E6F5F927-8EA4-4B9D-B72C-2BE40D7D02C1'
    Replace-Exact $filter 'DirectShow Softcam' 'CamRelay Virtual Camera'
    $buffer = Join-Path $root 'src/softcamcore/FrameBuffer.cpp'
    Replace-Exact $buffer 'DirectShow Softcam/NamedMutex' 'CamRelay/E6F5F927/NamedMutex'
    Replace-Exact $buffer 'DirectShow Softcam/SharedMemory' 'CamRelay/E6F5F927/SharedMemory'
    $stream = Join-Path $root 'src/softcamcore/DShowSoftcam.cpp'
    Replace-Exact $stream 'DirectShow Softcam' 'CamRelay Virtual Camera'
    # Default format even when the sender is not open; black output, never stale phone frames.
    Replace-Exact $stream 'm_valid(m_frame_buffer ? true : false)' 'm_valid(true)'
    Replace-Exact $stream 'm_width(m_frame_buffer.width())' 'm_width(m_frame_buffer ? m_frame_buffer.width() : 1280)'
    Replace-Exact $stream 'm_height(m_frame_buffer.height())' 'm_height(m_frame_buffer ? m_frame_buffer.height() : 720)'
    Replace-Exact $stream 'm_framerate(m_frame_buffer.framerate())' 'm_framerate(m_frame_buffer ? m_frame_buffer.framerate() : 30.0f)'
    Replace-Exact $stream 'pData[i] /= 4;' 'pData[i] = 0;'
    Replace-Exact $stream 'Timer::sleep(0.100f);' 'Timer::sleep(1.0f / getParent()->framerate());'
    Replace-Exact $stream 'std::memcpy(pData, m_screenshot.get(), size);' 'ZeroMemory(pData, size);'
    $sender = Join-Path $root 'src/softcamcore/SenderAPI.cpp'
    Replace-Exact $sender 'if (0.0f < framerate)' 'if (false && 0.0f < framerate)'
    $vswhere = Join-Path ([Environment]::GetEnvironmentVariable('ProgramFiles(x86)')) 'Microsoft Visual Studio/Installer/vswhere.exe'
    $msbuild = & $vswhere -latest -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\MSBuild.exe' | Select-Object -First 1
    if (!$msbuild) { throw 'Visual Studio MSBuild missing' }
    Run { & $msbuild (Join-Path $root 'softcam.sln') /m /t:softcam /p:Configuration=Release /p:Platform=x64 }
    Copy-Item (Join-Path $root 'dist/bin/x64/softcam.dll') (Join-Path $out 'camrelay_camera.dll') -Force
    Copy-Item (Join-Path $root 'LICENSE') (Join-Path $out 'CamRelay-Camera-LICENSE.txt') -Force
    @"
CamRelay Virtual Camera is based on tshino/softcam at $commit (MIT).
Changes: unique COM CLSID, filter name, shared memory and mutex; black idle/disconnect
output and default 720p format; sender cadence delegated to CamRelay.
Source: https://github.com/tshino/softcam/tree/$commit
DirectShow base classes: see the copyright notices in upstream src/baseclasses.
"@ | Set-Content (Join-Path $out 'CamRelay-Camera-NOTICE.txt') -Encoding utf8
    # Keep the original source notices with the redistributed library.
    Compress-Archive -Path (Join-Path $root 'src/baseclasses/*') -DestinationPath (Join-Path $out 'CamRelay-Camera-BaseClasses-Source.zip') -Force
} finally {
    if (Test-Path $root) { Remove-Item -Recurse -Force $root }
}
