param([Parameter(Mandatory=$true)][string]$OutputDir)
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
  Replace-Exact "$src/FrameGenerator.h" 'UINT _width;' ('DWORD _session=0; ULONGLONG _next=0; UINT _rate=30; std::vector<BYTE> _scratch; UINT _width;')
  $methods=@'
void SetSession(DWORD session){_session=session;}
void SetRate(UINT rate){_rate=rate;_next=0;}
void Pace(){
    const auto now=ULONGLONG(MFGetSystemTime());
    const auto interval=10000000ULL/_rate;
    if(_next>now&&_next-now<=interval){
        HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,2,TIMER_MODIFY_STATE|SYNCHRONIZE);
        if(timer){
            LARGE_INTEGER due{};due.QuadPart=-LONGLONG(_next-now);
            if(SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE))WaitForSingleObject(timer,40);
            CloseHandle(timer);
        }else Sleep(DWORD((_next-now)/10000));
    }
    _next=ULONGLONG(MFGetSystemTime())+interval;
}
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
        if(stride==_width*4 && size==_width*_height*4)
            camrelay_pipe::readNegotiated(_session,data,size,_scratch);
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
  # Keep the original camera CLSID. Expose both modes through one stream descriptor.
  $s=[IO.File]::ReadAllText($stream)
  $a=$s.IndexOf('// set 1 here to force RGB32 only')
  $b=$s.IndexOf('RETURN_IF_FAILED_MSG(MFCreateStreamDescriptor', $a)
  if($a -lt 0 -or $b -le $a){throw 'Pinned media types changed'}
  $types=@'
auto types = wil::make_unique_cotaskmem_array<wil::com_ptr_nothrow<IMFMediaType>>(4);
    for(UINT32 i=0;i<4;++i){
        const bool high=i>=2, nv12=(i%2)!=0;
        const UINT32 w=high?1920:1280,h=high?1080:720,fps=high?60:30;
        wil::com_ptr_nothrow<IMFMediaType> type;
        RETURN_IF_FAILED(MFCreateMediaType(&type));
        RETURN_IF_FAILED(type->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video));
        RETURN_IF_FAILED(type->SetGUID(MF_MT_SUBTYPE,nv12?MFVideoFormat_NV12:MFVideoFormat_RGB32));
        RETURN_IF_FAILED(MFSetAttributeSize(type.get(),MF_MT_FRAME_SIZE,w,h));
        RETURN_IF_FAILED(MFSetAttributeRatio(type.get(),MF_MT_FRAME_RATE,fps,1));
        RETURN_IF_FAILED(MFSetAttributeRatio(type.get(),MF_MT_PIXEL_ASPECT_RATIO,1,1));
        RETURN_IF_FAILED(type->SetUINT32(MF_MT_DEFAULT_STRIDE,nv12?w:w*4));
        RETURN_IF_FAILED(type->SetUINT32(MF_MT_INTERLACE_MODE,MFVideoInterlace_Progressive));
        RETURN_IF_FAILED(type->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT,TRUE));
        RETURN_IF_FAILED(type->SetUINT32(MF_MT_FIXED_SIZE_SAMPLES,TRUE));
        const UINT32 size=nv12?w*h*3/2:w*h*4;
        RETURN_IF_FAILED(type->SetUINT32(MF_MT_SAMPLE_SIZE,size));
        RETURN_IF_FAILED(type->SetUINT32(MF_MT_AVG_BITRATE,UINT32(uint64_t(size)*8*fps)));
        types[i]=type.detach();
    }

'@
  [IO.File]::WriteAllText($stream,$s.Substring(0,$a)+$types+[Environment]::NewLine+$s.Substring($b),[Text.UTF8Encoding]::new($false))
  # Negotiate frame dimensions and cadence from the selected IMFMediaType.
  $header="$src/MediaStream.h"
  Replace-Exact $header 'GUID _format;' 'GUID _format; UINT32 _frameRate=30;'
  $s=[IO.File]::ReadAllText($stream)
  $a=$s.IndexOf('HRESULT MediaStream::Start(IMFMediaType* type)')
  $b=$s.IndexOf('MFSampleAllocatorUsage MediaStream::GetAllocatorUsage()', $a)
  if($a -lt 0 -or $b -le $a){throw 'Pinned stream lifecycle changed'}
  $lifecycle=@'
HRESULT MediaStream::Start(IMFMediaType* type)
{
    winrt::slim_lock_guard lock(_lock);
    RETURN_HR_IF(MF_E_SHUTDOWN,!_queue||!_allocator||!_descriptor);
    wil::com_ptr_nothrow<IMFMediaTypeHandler> handler;
    RETURN_IF_FAILED(_descriptor->GetMediaTypeHandler(&handler));
    wil::com_ptr_nothrow<IMFMediaType> selected;
    if(type) selected=type;
    else RETURN_IF_FAILED(handler->GetCurrentMediaType(&selected));
    UINT32 w=0,h=0,n=0,d=0;
    GUID format{};
    RETURN_IF_FAILED(selected->GetGUID(MF_MT_SUBTYPE,&format));
    RETURN_IF_FAILED(MFGetAttributeSize(selected.get(),MF_MT_FRAME_SIZE,&w,&h));
    RETURN_IF_FAILED(MFGetAttributeRatio(selected.get(),MF_MT_FRAME_RATE,&n,&d));
    RETURN_HR_IF(MF_E_INVALIDMEDIATYPE,d!=1||
        !((w==1280&&h==720&&n==30)||(w==1920&&h==1080&&n==60))||
        (format!=MFVideoFormat_RGB32&&format!=MFVideoFormat_NV12));
    if(_state==MF_STREAM_STATE_PAUSED&&!type){
        _generator.SetRate(_frameRate);
        _state=MF_STREAM_STATE_RUNNING;
        return _queue->QueueEventParamVar(MEStreamStarted,GUID_NULL,S_OK,nullptr);
    }
    if(_state!=MF_STREAM_STATE_STOPPED){
        RETURN_IF_FAILED(_allocator->UninitializeSampleAllocator());
        _state=MF_STREAM_STATE_STOPPED;
    }
    RETURN_IF_FAILED(handler->SetCurrentMediaType(selected.get()));
    _format=format;
    _frameRate=n;
    _generator.SetRate(n);
    RETURN_IF_FAILED(_generator.EnsureRenderTarget(w,h));
    RETURN_IF_FAILED(_allocator->InitializeSampleAllocator(10,selected.get()));
    _state=MF_STREAM_STATE_RUNNING;
    return _queue->QueueEventParamVar(MEStreamStarted,GUID_NULL,S_OK,nullptr);
}

HRESULT MediaStream::Stop()
{
    winrt::slim_lock_guard lock(_lock);
    RETURN_HR_IF(MF_E_SHUTDOWN,!_queue);
    if(_state==MF_STREAM_STATE_STOPPED)return S_OK;
    RETURN_HR_IF(MF_E_SHUTDOWN,!_allocator);
    RETURN_IF_FAILED(_allocator->UninitializeSampleAllocator());
    _state=MF_STREAM_STATE_STOPPED;
    return _queue->QueueEventParamVar(MEStreamStopped,GUID_NULL,S_OK,nullptr);
}

'@
  [IO.File]::WriteAllText($stream,$s.Substring(0,$a)+$lifecycle+[Environment]::NewLine+$s.Substring($b),[Text.UTF8Encoding]::new($false))
  Replace-Exact $stream 'SetSampleDuration(333333)' 'SetSampleDuration(10000000LL/_frameRate)'
  Replace-Exact $stream 'RETURN_HR_IF(MF_E_SHUTDOWN, !_allocator || !_queue);' 'RETURN_HR_IF(MF_E_SHUTDOWN, !_allocator || !_queue); RETURN_HR_IF(MF_E_INVALIDREQUEST,_state!=MF_STREAM_STATE_RUNNING);'
  # Legacy profile advertises both rates for browser enumeration.
  Replace-Exact "$src/MediaSource.cpp" 'FRT<=30,1' 'FRT<=60,1'
  # On a new start with an already-selected stream, reconfigure the existing
  # stream rather than changing the device or allocating a new identity.
  $source="$src/MediaSource.cpp"
  $s=[IO.File]::ReadAllText($source)
  $needle='if (selected != thisSelected)'
  if(!$s.Contains($needle)){throw 'Pinned source start changed'}
  $restart=@'
if (selected && thisSelected)
        {
            wil::com_ptr_nothrow<IMFMediaTypeHandler> handler;
            wil::com_ptr_nothrow<IMFMediaType> type;
            RETURN_IF_FAILED(desc->GetMediaTypeHandler(&handler));
            RETURN_IF_FAILED(handler->GetCurrentMediaType(&type));
            RETURN_IF_FAILED(_streams[index]->Start(type.get()));
            wil::com_ptr_nothrow<IUnknown> unk;
            RETURN_IF_FAILED(_streams[index].copy_to(&unk));
            RETURN_IF_FAILED(_queue->QueueEventParamUnk(MEUpdatedStream,GUID_NULL,S_OK,unk.get()));
        }
        else if (selected != thisSelected)
'@
  Replace-Exact $source $needle $restart
  # Re-create WIC resources after a format switch, instead of holding old dimensions.
  Replace-Exact $frame '// create a D2D1 render target from WIC bitmap' '_whiteBrush.reset(); _textFormat.reset(); _dwrite.reset(); _renderTarget.reset(); _bitmap.reset(); // recreate WIC resources'
  $vswhere=Join-Path ([Environment]::GetEnvironmentVariable('ProgramFiles(x86)')) 'Microsoft Visual Studio/Installer/vswhere.exe'
  $msbuild=& $vswhere -latest -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\MSBuild.exe' | Select-Object -First 1
  if(!$msbuild){throw 'MSBuild missing'}
  Run {nuget restore "$src/packages.config" -PackagesDirectory "$root/packages" -NonInteractive}
  $bin=Join-Path $root 'bin'
  Run {& $msbuild "$src/VCamSampleSource.vcxproj" /m /p:Configuration=Release /p:Platform=x64 /p:PlatformToolset=v143 "/p:OutDir=$bin/"}
  Copy-Item "$bin/VCamSampleSource.dll" (Join-Path $out 'camrelay_mf_camera.dll') -Force
  Copy-Item "$root/LICENSE" (Join-Path $out 'CamRelay-MF-Camera-LICENSE.txt') -Force
  "CamRelay Media Foundation source based on MIT smourier/VCamSample $commit. CPU BGRA/NV12 frames from a session-bound local pipe, one stable CLSID with negotiated 720p30 and 1080p60 RGB32/NV12 formats. Source: https://github.com/smourier/VCamSample/tree/$commit" | Set-Content (Join-Path $out 'CamRelay-MF-Camera-NOTICE.txt') -Encoding utf8
}finally{if(Test-Path $root){Remove-Item -Recurse -Force $root}}
