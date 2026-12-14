param([Parameter(Mandatory=$true)][string]$OutputDir,[switch]$HighRate)
$ErrorActionPreference='Stop'
$commit='58b6d4b0e0c2c97fdffd66d23e7c8da6b89f570d'
$root=Join-Path $env:TEMP ("camrelay-mf-"+[Guid]::NewGuid())
$out=(Resolve-Path $OutputDir).Path
function Run([scriptblock]$cmd){ & $cmd; if($LASTEXITCODE -ne 0){throw "Native command failed: $LASTEXITCODE"} }
function Replace-Exact([string]$path,[string]$old,[string]$new){
  $s=[IO.File]::ReadAllText($path)
  if(!$s.Contains($old)){throw "Pinned source changed: $path : $old"}
  [IO.File]::WriteAllText($path,$s.Replace($old,$new),[Text.UTF8Encoding]::new($false))
}
try{
  Run {git init $root}
  Run {git -C $root fetch --depth 1 https://github.com/smourier/VCamSample.git $commit}
  Run {git -C $root checkout --detach FETCH_HEAD}
  if((git -C $root rev-parse HEAD).Trim() -ne $commit){throw 'Wrong VCamSample revision'}
  $src=Join-Path $root 'VCamSampleSource'
  Copy-Item (Join-Path $PSScriptRoot '../../native/windows/camrelay_pipe.h') (Join-Path $src 'CamRelayPipe.h')
  Replace-Exact "$src/dllmain.cpp" '0x3cad447d,0xf283,0x4af4,{0xa3,0xb2,0x6f,0x53,0x63,0x30,0x9f,0x52}' '0xd06172ce,0x4d47,0x45ad,{0x8e,0x50,0x7c,0x59,0xc0,0xda,0x55,0xab}'
  Replace-Exact "$src/Activator.cpp" '#include "Activator.h"' ('#include "Activator.h"'+[Environment]::NewLine+'#include "CamRelayPipe.h"')
  $activate=@'
    // Bind to the Frame Server client session, never an arbitrary session.
    DWORD session=0;
    if(pid) ProcessIdToSessionId(pid,&session);
    else ProcessIdToSessionId(GetCurrentProcessId(),&session);
    RETURN_IF_FAILED(_source->SetUINT32(camrelay_pipe::sessionAttribute,session));
'@
  $query='RETURN_IF_FAILED_MSG(_source->QueryInterface(riid, ppv), "Activator::ActivateObject failed on IID %s", GUID_ToStringW(riid).c_str());'
  Replace-Exact "$src/Activator.cpp" $query ($activate+[Environment]::NewLine+$query)
  Replace-Exact "$src/FrameGenerator.h" 'class FrameGenerator' ('#include "CamRelayPipe.h"'+[Environment]::NewLine+'class FrameGenerator')
  Replace-Exact "$src/FrameGenerator.h" 'UINT _width;' ('DWORD _session=0; ULONGLONG _next=0; UINT _width;')
  $methods=@'
void SetSession(DWORD session){_session=session;}
void Pace(){auto now=GetTickCount64();if(_next>now&&_next-now<=34)Sleep(DWORD(_next-now));_next=GetTickCount64()+33;}
HRESULT SetD3DManager(IUnknown* manager, UINT width, UINT height);
'@
  Replace-Exact "$src/FrameGenerator.h" 'HRESULT SetD3DManager(IUnknown* manager, UINT width, UINT height);' $methods
  $frame="$src/FrameGenerator.cpp"
  $s=[IO.File]::ReadAllText($frame)
  $a=$s.IndexOf('// render something on image common to CPU & GPU')
  $b=$s.IndexOf('// build a sample using either D3D/DXGI (GPU) or WIC (CPU)')
  if($a -lt 0 -or $b -le $a){throw 'Pinned renderer changed'}
  $render=@'
    // Use the WIC bitmap as a CPU snapshot; no synthetic image.
    {
        wil::com_ptr_nothrow<IWICBitmapLock> writeLock;
        RETURN_IF_FAILED(_bitmap->Lock(nullptr,WICBitmapLockWrite,&writeLock));
        UINT size=0,stride=0; WICInProcPointer data=nullptr;
        RETURN_IF_FAILED(writeLock->GetStride(&stride));
        RETURN_IF_FAILED(writeLock->GetDataPointer(&size,&data));
        ZeroMemory(data,size);
        if(stride==camrelay_pipe::width*4 && size==camrelay_pipe::bytes)
            camrelay_pipe::read(_session,data,size);
    }

'@
  [IO.File]::WriteAllText($frame,$s.Substring(0,$a)+$render+$s.Substring($b),[Text.UTF8Encoding]::new($false))
  $stream="$src/MediaStream.cpp"
  Replace-Exact $stream '#define NUM_IMAGE_ROWS 960 //480' '#define NUM_IMAGE_ROWS 720'
  Replace-Exact $stream '(UINT)(NUM_IMAGE_COLS * 1.5)' 'NUM_IMAGE_COLS'
  Replace-Exact $stream 'RETURN_IF_FAILED(_allocator->SetDirectXManager(manager));' '// CPU-backed sample allocator for this experimental source.'
  Replace-Exact $stream 'RETURN_IF_FAILED(_generator.SetD3DManager(manager, NUM_IMAGE_COLS, NUM_IMAGE_ROWS));' '// Do not allocate a GPU render target for a CPU frame pipe.'
  Replace-Exact $stream 'if (_state = value)' 'if (_state == value)'
  $timestamp=@'
    wil::com_ptr_nothrow<IMFAttributes> attrs;
    UINT32 session=0;
    if(SUCCEEDED(_source->QueryInterface(IID_PPV_ARGS(&attrs))))
        attrs->GetUINT32(camrelay_pipe::sessionAttribute,&session);
    _generator.SetSession(session);
    _generator.Pace();
    RETURN_IF_FAILED(sample->SetSampleTime(MFGetSystemTime()));
'@
  Replace-Exact $stream 'RETURN_IF_FAILED(sample->SetSampleTime(MFGetSystemTime()));' $timestamp
  Replace-Exact "$src/Activator.cpp" 'MF_VIRTUALCAMERA_PROVIDE_ASSOCIATED_CAMERA_SOURCES, 1' 'MF_VIRTUALCAMERA_PROVIDE_ASSOCIATED_CAMERA_SOURCES, 0'
  # Build a second source class with a fixed 1080p60 media type. The existing
  # 720p30 source remains byte-for-byte equivalent apart from common pipe validation.
  if($HighRate){
    Replace-Exact "$src/dllmain.cpp" '0x8e,0x50,0x7c,0x59,0xc0,0xda,0x55,0xab' '0x8e,0x50,0x7c,0x59,0xc0,0xda,0x55,0xac'
    Replace-Exact $stream '#define NUM_IMAGE_COLS 1280 // 640' '#define NUM_IMAGE_COLS 1920'
    Replace-Exact $stream '#define NUM_IMAGE_ROWS 720' '#define NUM_IMAGE_ROWS 1080'
    Replace-Exact $stream 'MF_MT_FRAME_RATE, 30, 1' 'MF_MT_FRAME_RATE, 60, 1'
    Replace-Exact $stream 'NUM_IMAGE_COLS * NUM_IMAGE_ROWS * 4 * 8 * 30' 'uint64_t(NUM_IMAGE_COLS) * NUM_IMAGE_ROWS * 4 * 8 * 60'
    Replace-Exact $stream 'NUM_IMAGE_COLS * 1.5 * NUM_IMAGE_ROWS * 8 * 30' 'NUM_IMAGE_COLS * 1.5 * NUM_IMAGE_ROWS * 8 * 60'
    Replace-Exact $stream 'SetSampleDuration(333333)' 'SetSampleDuration(166667)'
    Replace-Exact "$src/MediaSource.cpp" 'FRT<=30,1' 'FRT<=60,1'
    Replace-Exact $frame 'camrelay_pipe::width*4 && size==camrelay_pipe::bytes' 'camrelay_pipe::highWidth*4 && size==camrelay_pipe::highBytes'
    $pace=@'
void Pace(){
    const auto now=MFGetSystemTime();
    if(_next>ULONGLONG(now)&&_next-ULONGLONG(now)<=200000){
        HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,2,TIMER_MODIFY_STATE|SYNCHRONIZE);
        if(timer){
            LARGE_INTEGER due{};due.QuadPart=-LONGLONG(_next-ULONGLONG(now));
            if(SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE))WaitForSingleObject(timer,20);
            CloseHandle(timer);
        }else Sleep(DWORD((_next-ULONGLONG(now))/10000));
    }
    const auto actual=ULONGLONG(MFGetSystemTime());
    _next=actual+166667;
}
'@
    Replace-Exact "$src/FrameGenerator.h" 'void Pace(){auto now=GetTickCount64();if(_next>now&&_next-now<=34)Sleep(DWORD(_next-now));_next=GetTickCount64()+33;}' $pace
  }
  $vswhere=Join-Path ([Environment]::GetEnvironmentVariable('ProgramFiles(x86)')) 'Microsoft Visual Studio/Installer/vswhere.exe'
  $msbuild=& $vswhere -latest -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\MSBuild.exe' | Select-Object -First 1
  if(!$msbuild){throw 'MSBuild missing'}
  Run {nuget restore "$src/packages.config" -PackagesDirectory "$root/packages" -NonInteractive}
  $bin=Join-Path $root 'bin'
  Run {& $msbuild "$src/VCamSampleSource.vcxproj" /m /p:Configuration=Release /p:Platform=x64 /p:PlatformToolset=v143 "/p:OutDir=$bin/"}
  $dll=if($HighRate){'camrelay_mf_1080p60.dll'}else{'camrelay_mf_camera.dll'}
  Copy-Item "$bin/VCamSampleSource.dll" (Join-Path $out $dll) -Force
  Copy-Item "$root/LICENSE" (Join-Path $out 'CamRelay-MF-Camera-LICENSE.txt') -Force
  "CamRelay Media Foundation source based on MIT smourier/VCamSample $commit. CPU BGRA/NV12 frames from a session-bound local pipe, distinct CLSIDs, fixed 720p30 and experimental 1080p60. Source: https://github.com/smourier/VCamSample/tree/$commit" | Set-Content (Join-Path $out 'CamRelay-MF-Camera-NOTICE.txt') -Encoding utf8
}finally{if(Test-Path $root){Remove-Item -Recurse -Force $root}}
