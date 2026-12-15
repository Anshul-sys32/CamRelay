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
  # Explicit release-safe lifecycle markers, using VCamSample's existing ETW provider.
  # No video contents, command lines or arbitrary system paths in diagnostic events.
  Replace-Exact "$src/dllmain.cpp" 'WINTRACE(L"DllGetClassObject rclsid:%s riid:%s", GUID_ToStringW(rclsid).c_str(), GUID_ToStringW(riid).c_str());' 'WinTraceFormat(4,0,L"CamRelay 0.1.12: DllGetClassObject pid=%u",GetCurrentProcessId());'
  Replace-Exact "$src/dllmain.cpp" 'RETURN_IF_FAILED(vcam->Initialize());' 'WinTraceFormat(4,0,L"CamRelay: CreateInstance"); RETURN_IF_FAILED(vcam->Initialize());'
  Replace-Exact "$src/Activator.cpp" 'WINTRACE(L"Activator::ActivateObject ''%s''", GUID_ToStringW(riid).c_str());' 'WinTraceFormat(4,0,L"CamRelay: ActivateObject");'
  Copy-Item (Join-Path $PSScriptRoot '../../native/windows/camrelay_pipe.h') (Join-Path $src 'CamRelayPipe.h')
  Copy-Item (Join-Path $PSScriptRoot '../../native/windows/camrelay_fallback.h') (Join-Path $src 'CamRelayFallback.h')
  Replace-Exact "$src/dllmain.cpp" '0x3cad447d,0xf283,0x4af4,{0xa3,0xb2,0x6f,0x53,0x63,0x30,0x9f,0x52}' '0xd06172ce,0x4d47,0x45ad,{0x8e,0x50,0x7c,0x59,0xc0,0xda,0x55,0xab}'
  Replace-Exact "$src/Activator.cpp" '#include "Activator.h"' ('#include "Activator.h"'+[Environment]::NewLine+'#include "CamRelayPipe.h"')
  Replace-Exact "$src/Activator.cpp" '_source = winrt::make_self<MediaSource>();' '// Source is created at activation, after Frame Server supplies attributes.'
  Replace-Exact "$src/Activator.cpp" 'RETURN_IF_FAILED(_source->Initialize(this));' '// Initialization deferred to ActivateObject.'
  $activate=@'
    // Known client session first; absent service context uses only the active console.
    if(!_source){
        auto source=winrt::make_self<MediaSource>();
        RETURN_IF_FAILED(source->Initialize(this));
        _source=std::move(source);
    }
    const auto route=camrelay_pipe::resolve(pid);
    WinTraceFormat(4,0,L"CamRelay: activation route clientPid=%u session=%u method=%u",pid,route.session,route.method);
    _source->SetCamRelayRoute(route);
'@
  $query='RETURN_IF_FAILED_MSG(_source->QueryInterface(riid, ppv), "Activator::ActivateObject failed on IID %s", GUID_ToStringW(riid).c_str());'
  Replace-Exact "$src/Activator.cpp" $query ($activate+[Environment]::NewLine+$query)
  Replace-Exact "$src/FrameGenerator.h" 'class FrameGenerator' ('#include "CamRelayPipe.h"'+[Environment]::NewLine+'class FrameGenerator')
  Replace-Exact "$src/FrameGenerator.h" 'UINT _width;' ('camrelay_pipe::Route _route; camrelay_pipe::Reader _reader; ULONGLONG _next=0; UINT _rate=30; bool _readOk=false; std::vector<BYTE> _pixels; DWORD _lastReadError=0xffffffff; DWORD _lastReadSession=0xffffffff; UINT _width;')
  $methods=@'
void Configure(UINT width,UINT height){_width=width;_height=height;}
void SetRoute(camrelay_pipe::Route route){_route=route;}
void Report(DWORD result,DWORD error=0){
    if(result==camrelay_pipe::resultDelivered&&!_readOk)_reader.report(camrelay_pipe::resultReadFailed,_reader.lastError);
    else _reader.report(result,error);
}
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
  Replace-Exact $frame '#include "FrameGenerator.h"' ('#include "FrameGenerator.h"'+[Environment]::NewLine+'#include "CamRelayFallback.h"')
  $s=[IO.File]::ReadAllText($frame)
  $a=$s.IndexOf('HRESULT FrameGenerator::Generate(IMFSample* sample, REFGUID format, IMFSample** outSample)')
  if($a -lt 0){throw 'Pinned renderer changed'}
  # The pinned Generate implementation is the final function in this file.
  # Produce directly into the provided sample, as in the OBS2MF/RealTimeWebCam
  # design. No Direct2D, DirectWrite, WIC bitmap or GPU renderer required.
  $render=@'
HRESULT FrameGenerator::Generate(IMFSample* sample, REFGUID format, IMFSample** outSample)
{
    RETURN_HR_IF_NULL(E_POINTER,sample);
    RETURN_HR_IF_NULL(E_POINTER,outSample);
    *outSample=nullptr;
    if(!camrelay_pipe::dimensions(_width,_height))return MF_E_INVALIDMEDIATYPE;
    const bool nv12=format==MFVideoFormat_NV12;
    if(!nv12&&format!=MFVideoFormat_RGB32)return MF_E_INVALIDMEDIATYPE;
    const DWORD rgbSize=_width*_height*4;
    const DWORD sampleSize=nv12?_width*_height*3/2:rgbSize;
    try{_pixels.resize(rgbSize);}catch(...){return E_OUTOFMEMORY;}
    // Read first, independent of allocator buffer type and render resources.
    _readOk=_reader.read(_route,_width,_height,_width*4,rgbSize,_rate,
        nv12?camrelay_pipe::fmtNv12:camrelay_pipe::fmtRgb,_pixels.data());
    if(!_readOk||!_reader.fresh){
        DWORD hostSession=0xffffffff;
        ProcessIdToSessionId(GetCurrentProcessId(),&hostSession);
        camrelay_fallback::Info info;
        info.pid=GetCurrentProcessId();info.hostSession=hostSession;
        info.clientPid=_route.clientPid;info.routeSession=_route.session;info.routeMethod=_route.method;
        info.routeError=_route.resolveError;info.readError=_reader.lastError;info.readOk=_readOk?1:0;
        camrelay_fallback::encode(_pixels.data(),_width,_height,info);
    }
    if(_lastReadError!=_reader.lastError||_lastReadSession!=_route.session){
        _lastReadError=_reader.lastError;_lastReadSession=_route.session;
        WinTraceFormat(4,0,L"CamRelay: broker read ok=%u session=%u route=%u win32=%u",UINT(_readOk),_route.session,_route.method,_reader.lastError);
    }

    wil::com_ptr_nothrow<IMFMediaBuffer> mediaBuffer;
    RETURN_IF_FAILED(sample->GetBufferByIndex(0,&mediaBuffer));
    auto fill=[&](BYTE* scan,LONG pitch,BYTE* base,DWORD capacity)->HRESULT{
        if(!scan||!base||!pitch)return E_POINTER;
        const auto offset=reinterpret_cast<uintptr_t>(scan)-reinterpret_cast<uintptr_t>(base);
        if(offset>=capacity)return MF_E_BUFFERTOOSMALL;
        if(nv12){
            if(pitch<LONG(_width)||ULONGLONG(offset)+ULONGLONG(pitch)*(_height+_height/2-1)+_width>capacity)
                return MF_E_BUFFERTOOSMALL;
            return RGB32ToNV12(_pixels.data(),rgbSize,_width*4,_width,_height,scan,capacity-DWORD(offset),pitch);
        }
        const auto absPitch=pitch<0?-int64_t(pitch):int64_t(pitch);
        if(absPitch<_width*4)return MF_E_BUFFERTOOSMALL;
        for(UINT y=0;y<_height;++y){
            const int64_t row=int64_t(offset)+int64_t(y)*pitch;
            if(row<0||uint64_t(row)+_width*4>capacity)return MF_E_BUFFERTOOSMALL;
            std::memcpy(base+row,_pixels.data()+size_t(y)*_width*4,_width*4);
        }
        return S_OK;
    };
    HRESULT hr=S_OK;
    wil::com_ptr_nothrow<IMF2DBuffer2> buffer2D;
    if(SUCCEEDED(mediaBuffer->QueryInterface(IID_PPV_ARGS(&buffer2D)))){
        BYTE* scan=nullptr,*base=nullptr;LONG pitch=0;DWORD length=0;
        RETURN_IF_FAILED(buffer2D->Lock2DSize(MF2DBuffer_LockFlags_Write,&scan,&pitch,&base,&length));
        hr=fill(scan,pitch,base,length);
        const auto unlock=buffer2D->Unlock2D();
        if(SUCCEEDED(hr))hr=unlock;
    }else{
        BYTE* data=nullptr;DWORD capacity=0;
        RETURN_IF_FAILED(mediaBuffer->Lock(&data,&capacity,nullptr));
        hr=fill(data,nv12?LONG(_width):LONG(_width*4),data,capacity);
        const auto unlock=mediaBuffer->Unlock();
        if(SUCCEEDED(hr))hr=unlock;
    }
    RETURN_IF_FAILED(hr);
    RETURN_IF_FAILED(mediaBuffer->SetCurrentLength(sampleSize));
    _frame++;
    sample->AddRef();
    *outSample=sample;
    return S_OK;
}
'@
  [IO.File]::WriteAllText($frame,$s.Substring(0,$a)+$render+[Environment]::NewLine,[Text.UTF8Encoding]::new($false))
  $stream="$src/MediaStream.cpp"
  Replace-Exact $stream '#define NUM_IMAGE_ROWS 960 //480' '#define NUM_IMAGE_ROWS 720'
  Replace-Exact $stream '(UINT)(NUM_IMAGE_COLS * 1.5)' 'NUM_IMAGE_COLS'
  Replace-Exact $stream 'RETURN_IF_FAILED(_allocator->SetDirectXManager(manager));' '// CPU-backed sample allocator.'
  Replace-Exact $stream 'RETURN_IF_FAILED(_generator.SetD3DManager(manager, NUM_IMAGE_COLS, NUM_IMAGE_ROWS));' '// Direct sample delivery; no renderer.'
  Replace-Exact $stream 'if (_state = value)' 'if (_state == value)'
  # Match the Windows-Camera reference: blocking GetEvent must not hold the
  # source/stream lock while other calls need that lock to queue events.
  foreach($kind in @('MediaSource','MediaStream')){
    $path="$src/$kind.cpp"
    $s=[IO.File]::ReadAllText($path)
    $a=$s.IndexOf("STDMETHODIMP $kind"+'::GetEvent(')
    $b=$s.IndexOf("STDMETHODIMP $kind"+'::QueueEvent(', $a)
    if($a -lt 0 -or $b -le $a){throw 'Pinned event implementation changed'}
    $event=@'
STDMETHODIMP CLASSNAME::GetEvent(DWORD dwFlags, IMFMediaEvent** ppEvent)
{
    RETURN_HR_IF_NULL(E_POINTER,ppEvent);
    *ppEvent=nullptr;
    wil::com_ptr_nothrow<IMFMediaEventQueue> queue;
    {
        winrt::slim_lock_guard lock(_lock);
        RETURN_HR_IF(MF_E_SHUTDOWN,!_queue);
        queue=_queue;
    }
    return queue->GetEvent(dwFlags,ppEvent);
}

'@
    [IO.File]::WriteAllText($path,$s.Substring(0,$a)+$event.Replace('CLASSNAME',$kind)+[Environment]::NewLine+$s.Substring($b),[Text.UTF8Encoding]::new($false))
  }
  # Stream attributes must be available on the descriptor as well as the stream.
  $descriptor=@'
RETURN_IF_FAILED_MSG(MFCreateStreamDescriptor(_index, (DWORD)types.size(), types.get(), &_descriptor), "MFCreateStreamDescriptor failed");
    RETURN_IF_FAILED(_descriptor->SetGUID(MF_DEVICESTREAM_STREAM_CATEGORY,PINNAME_VIDEO_CAPTURE));
    RETURN_IF_FAILED(_descriptor->SetUINT32(MF_DEVICESTREAM_STREAM_ID,_index));
    RETURN_IF_FAILED(_descriptor->SetUINT32(MF_DEVICESTREAM_FRAMESERVER_SHARED,1));
    RETURN_IF_FAILED(_descriptor->SetUINT32(MF_DEVICESTREAM_ATTRIBUTE_FRAMESOURCE_TYPES,MFFrameSourceTypes::MFFrameSourceTypes_Color));
'@
  Replace-Exact $stream 'RETURN_IF_FAILED_MSG(MFCreateStreamDescriptor(_index, (DWORD)types.size(), types.get(), &_descriptor), "MFCreateStreamDescriptor failed");' $descriptor
  # Entry markers before frame requests or allocator calls, even when no broker is reachable.
  Replace-Exact "$src/MediaSource.cpp" 'WINTRACE(L"MediaSource::Start pPresentationDescriptor:%p pguidTimeFormat:%p pvarStartPosition:%p", pPresentationDescriptor, pguidTimeFormat, pvarStartPosition);' 'WinTraceFormat(4,0,L"CamRelay: MediaSource Start");'
  Replace-Exact "$src/MediaSource.cpp" 'WINTRACE(L"MediaSource::SetDefaultAllocator dwOutputStreamID:%u pAllocator:%p", dwOutputStreamID, pAllocator);' 'WinTraceFormat(4,0,L"CamRelay: SetDefaultAllocator stream=%u",dwOutputStreamID);'
  Replace-Exact $stream '//WINTRACE(L"MediaStream::RequestSample pToken:%p", pToken);' 'static thread_local ULONGLONG lastTrace=0;const auto traceNow=GetTickCount64();if(!lastTrace||traceNow-lastTrace>=2000){lastTrace=traceNow;WinTraceFormat(4,0,L"CamRelay: RequestSample");}'
  $timestamp=@'
    _generator.Pace();
    RETURN_IF_FAILED(sample->SetSampleTime(MFGetSystemTime()));
'@
  Replace-Exact $stream 'RETURN_IF_FAILED(sample->SetSampleTime(MFGetSystemTime()));' $timestamp
  Replace-Exact "$src/Activator.cpp" 'MF_VIRTUALCAMERA_PROVIDE_ASSOCIATED_CAMERA_SOURCES, 1' 'MF_VIRTUALCAMERA_PROVIDE_ASSOCIATED_CAMERA_SOURCES, 0'
  # Keep the original camera CLSID. Expose both modes through one stream descriptor.
  $sourceHeader="$src/MediaSource.h"
  Replace-Exact $sourceHeader 'HRESULT Initialize(IMFAttributes* attributes);' ('HRESULT Initialize(IMFAttributes* attributes);'+[Environment]::NewLine+'void SetCamRelayRoute(camrelay_pipe::Route route);')
  $routeMethod=@'
void MediaSource::SetCamRelayRoute(camrelay_pipe::Route route)
{
    winrt::slim_lock_guard lock(_lock);
    for(uint32_t i=0;i<_streams.size();++i)_streams[i]->SetCamRelayRoute(route);
}
HRESULT MediaSource::Initialize(IMFAttributes* attributes)
'@
  Replace-Exact "$src/MediaSource.cpp" 'HRESULT MediaSource::Initialize(IMFAttributes* attributes)' $routeMethod
  $streamRoute=@'
void MediaStream::SetCamRelayRoute(camrelay_pipe::Route route)
{
    winrt::slim_lock_guard lock(_lock);
    _generator.SetRoute(route);
}
HRESULT MediaStream::Initialize(IMFMediaSource* source, int index)
'@
  Replace-Exact $stream 'HRESULT MediaStream::Initialize(IMFMediaSource* source, int index)' $streamRoute
  Replace-Exact "$src/MediaStream.h" 'HRESULT Initialize(IMFMediaSource* source, int index);' ('HRESULT Initialize(IMFMediaSource* source, int index);'+[Environment]::NewLine+'void SetCamRelayRoute(camrelay_pipe::Route route);')
  Replace-Exact $sourceHeader 'stream->Initialize(this, i);' '// Initialized with checked HRESULT in MediaSource::Initialize.'
  Replace-Exact "$src/MediaSource.cpp" 'auto streams = wil::make_unique_cotaskmem_array' ('for (uint32_t i=0;i<_streams.size();++i){RETURN_IF_FAILED(_streams[i]->Initialize(this,i));}'+[Environment]::NewLine+'auto streams = wil::make_unique_cotaskmem_array')
  $s=[IO.File]::ReadAllText($stream)
  $a=$s.IndexOf('// set 1 here to force RGB32 only')
  $b=$s.IndexOf('RETURN_IF_FAILED_MSG(MFCreateStreamDescriptor', $a)
  if($a -lt 0 -or $b -le $a){throw 'Pinned media types changed'}
  $types=@'
auto types = wil::make_unique_cotaskmem_array<wil::com_ptr_nothrow<IMFMediaType>>(4);
    for(UINT32 i=0;i<4;++i){
        const bool high=i>=2, nv12=(i%2)==0;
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
  Replace-Exact $header 'IMFVideoSampleAllocatorEx> _allocator' 'IMFVideoSampleAllocator> _allocator'
  Replace-Exact $header 'GUID _format;' 'GUID _format; UINT32 _frameRate=30; wil::com_ptr_nothrow<IMFMediaType> _activeType;'
  $s=[IO.File]::ReadAllText($stream)
  $a=$s.IndexOf('HRESULT MediaStream::Start(IMFMediaType* type)')
  $b=$s.IndexOf('MFSampleAllocatorUsage MediaStream::GetAllocatorUsage()', $a)
  if($a -lt 0 -or $b -le $a){throw 'Pinned stream lifecycle changed'}
  $lifecycle=@'
HRESULT MediaStream::Start(IMFMediaType* type)
{
    winrt::slim_lock_guard lock(_lock);
    WinTraceFormat(4,0,L"CamRelay: stream Start allocator=%u state=%u",UINT(bool(_allocator)),UINT(_state));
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
    if(_state==MF_STREAM_STATE_RUNNING&&_activeType){
        BOOL match=FALSE;
        if(SUCCEEDED(_activeType->Compare(selected.get(),MF_ATTRIBUTES_MATCH_ALL_ITEMS,&match))&&match)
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
    _generator.Configure(w,h);
    RETURN_IF_FAILED(_allocator->InitializeSampleAllocator(10,selected.get()));
    WinTraceFormat(4,0,L"CamRelay: allocator ready %ux%u %u FPS",w,h,n);
    _activeType=selected;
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
  Replace-Exact $stream 'RETURN_IF_FAILED(_generator.Generate(sample.get(), _format, &outSample));' 'auto generated=_generator.Generate(sample.get(),_format,&outSample); if(FAILED(generated)){_generator.Report(camrelay_pipe::resultConvertFailed,DWORD(generated));return generated;}'
  Replace-Exact $stream 'RETURN_IF_FAILED(_queue->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, outSample.get()));' 'auto queued=_queue->QueueEventParamUnk(MEMediaSample,GUID_NULL,S_OK,outSample.get()); _generator.Report(SUCCEEDED(queued)?camrelay_pipe::resultDelivered:camrelay_pipe::resultQueueFailed,DWORD(queued)); RETURN_IF_FAILED(queued);'
  Replace-Exact $stream 'RETURN_HR_IF(MF_E_SHUTDOWN, !_allocator || !_queue);' 'RETURN_HR_IF(MF_E_SHUTDOWN, !_allocator || !_queue); RETURN_HR_IF(MF_E_INVALIDREQUEST,_state!=MF_STREAM_STATE_RUNNING);'
  # Preserve the reference's separate legacy (30 FPS) and high-rate (60 FPS) profiles.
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
            wil::com_ptr_nothrow<IUnknown> unk;
            RETURN_IF_FAILED(_streams[index].copy_to(&unk));
            RETURN_IF_FAILED(_queue->QueueEventParamUnk(MEUpdatedStream,GUID_NULL,S_OK,unk.get()));
            RETURN_IF_FAILED(_streams[index]->Start(type.get()));
        }
        else if (selected != thisSelected)
'@
  Replace-Exact $source $needle $restart
  $vswhere=Join-Path ([Environment]::GetEnvironmentVariable('ProgramFiles(x86)')) 'Microsoft Visual Studio/Installer/vswhere.exe'
  $msbuild=& $vswhere -latest -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\MSBuild.exe' | Select-Object -First 1
  if(!$msbuild){throw 'MSBuild missing'}
  Run {nuget restore "$src/packages.config" -PackagesDirectory "$root/packages" -NonInteractive}
  $bin=Join-Path $root 'bin'
  Run {& $msbuild "$src/VCamSampleSource.vcxproj" /m /p:Configuration=Release /p:Platform=x64 /p:PlatformToolset=v143 "/p:OutDir=$bin/"}
  Copy-Item "$bin/VCamSampleSource.dll" (Join-Path $out 'camrelay_mf_camera.dll') -Force
  Copy-Item "$root/LICENSE" (Join-Path $out 'CamRelay-MF-Camera-LICENSE.txt') -Force
  "CamRelay Media Foundation source based on MIT smourier/VCamSample $commit. CPU BGRA/NV12 frames from a restricted resolution-independent frame broker, one stable CLSID with negotiated 720p30 and 1080p60 RGB32/NV12 formats. Source: https://github.com/smourier/VCamSample/tree/$commit" | Set-Content (Join-Path $out 'CamRelay-MF-Camera-NOTICE.txt') -Encoding utf8
}finally{if(Test-Path $root){Remove-Item -Recurse -Force $root}}
