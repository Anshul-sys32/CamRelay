#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dshow.h>
#include <wrl/client.h>
#include <iostream>
#include <vector>
#include <string>
using Microsoft::WRL::ComPtr;
int main(int argc,char** argv){
    if(argc!=2)return 1;
    if(FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)))return 2;
    struct ComGuard{~ComGuard(){CoUninitialize();}} guard;
    DWORD n=GetFullPathNameA(argv[1],0,nullptr,nullptr);
    if(!n)return 3;
    std::vector<char> path(n);
    if(!GetFullPathNameA(argv[1],n,path.data(),nullptr))return 3;
    HMODULE dll=LoadLibraryExA(path.data(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if(!dll)return 3;
    struct ModuleGuard{HMODULE h;~ModuleGuard(){FreeLibrary(h);}} module{dll};
    using Create=void* (__cdecl*)(int,int,float);
    using Send=void (__cdecl*)(void*,const void*);
    using Destroy=void (__cdecl*)(void*);
    const auto create=reinterpret_cast<Create>(GetProcAddress(dll,"scCreateCamera"));
    const auto send=reinterpret_cast<Send>(GetProcAddress(dll,"scSendFrame"));
    const auto destroy=reinterpret_cast<Destroy>(GetProcAddress(dll,"scDeleteCamera"));
    if(!create||!send||!destroy)return 4;
    ComPtr<ICreateDevEnum> devices;
    if(FAILED(CoCreateInstance(CLSID_SystemDeviceEnum,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&devices))))return 6;
    ComPtr<IEnumMoniker> enumerator;
    if(devices->CreateClassEnumerator(CLSID_VideoInputDeviceCategory,&enumerator,0)!=S_OK)return 7;
    ComPtr<IMoniker> item;
    int matches=0;
    while(enumerator->Next(1,item.ReleaseAndGetAddressOf(),nullptr)==S_OK){
        ComPtr<IPropertyBag> bag;
        if(FAILED(item->BindToStorage(nullptr,nullptr,IID_PPV_ARGS(&bag))))continue;
        VARIANT name;VariantInit(&name);
        const bool match=SUCCEEDED(bag->Read(L"FriendlyName",&name,nullptr))&&name.vt==VT_BSTR&&name.bstrVal&&
            std::wstring(name.bstrVal)==L"CamRelay Virtual Camera";
        VariantClear(&name);
        if(!match)continue;
        ++matches;
        ComPtr<IBaseFilter> first,second;
        // Open one client before the sender, another after it is active.
        if(FAILED(item->BindToObject(nullptr,nullptr,IID_PPV_ARGS(&first))))return 8;
        void* camera=create(1280,720,30.0f);
        if(!camera)return 5;
        struct SenderGuard{void* p;Destroy f;~SenderGuard(){f(p);}} sender{camera,destroy};
        std::vector<unsigned char> black(1280*720*3);send(camera,black.data());
        if(FAILED(item->BindToObject(nullptr,nullptr,IID_PPV_ARGS(&second))))return 8;
        for(auto* filter:{first.Get(),second.Get()}){
            ComPtr<IAMStreamConfig> config;
            if(FAILED(filter->QueryInterface(IID_PPV_ARGS(&config))))return 9;
            AM_MEDIA_TYPE* type=nullptr;
            if(FAILED(config->GetFormat(&type))||!type)return 10;
            bool valid=type->formattype==FORMAT_VideoInfo&&type->cbFormat>=sizeof(VIDEOINFOHEADER);
            if(valid){auto* v=reinterpret_cast<VIDEOINFOHEADER*>(type->pbFormat);
                valid=v->bmiHeader.biWidth==1280&&v->bmiHeader.biHeight==720&&v->AvgTimePerFrame>0;}
            if(type->pUnk)type->pUnk->Release();
            CoTaskMemFree(type->pbFormat);CoTaskMemFree(type);
            if(!valid)return 11;
        }
    }
    if(matches!=1)return 12;
    std::cout<<"CamRelay registration, two filter instances and 720p format passed\n";
    return 0;
}
