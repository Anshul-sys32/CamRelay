#pragma once
#include <cstdint>
#include <cstddef>
namespace camrelay_fallback {
// Diagnostic stripes exist ONLY on a synthetic fallback frame, never on
// a fresh phone image. The fixed grayscale cells survive RGB-to-NV12
// conversion. Read errors remain observable even when ETW and IPC fail.
constexpr uint32_t magic=0x43524642u;
constexpr uint32_t revision=0x0000010cu;
constexpr unsigned words=11, cell=3, x0=8, y0=8, rows=12;
constexpr unsigned span=words*32*cell;
struct Info{
    uint32_t build=revision,pid=0,hostSession=0,clientPid=0,routeSession=0,routeMethod=0,routeError=0,readError=0,readOk=0;
};
inline uint32_t checksum(const uint32_t* v){
    uint32_t c=0x72834ae1u;
    for(unsigned i=0;i<words-1;++i)c=(c^v[i])*16777619u;
    return c;
}
inline void encode(uint8_t* bgra,unsigned width,unsigned height,const Info& i){
    if(!bgra||width<x0+span||height<y0+rows)return;
    uint32_t v[words]={magic,i.build,i.pid,i.hostSession,i.clientPid,i.routeSession,i.routeMethod,i.routeError,i.readError,i.readOk,0};
    v[words-1]=checksum(v);
    for(unsigned y=y0;y<y0+rows;++y){
        for(unsigned n=0;n<words*32;++n){
            uint8_t level=(v[n/32]>>(31-n%32))&1?224:32;
            for(unsigned x=0;x<cell;++x){
                auto* p=bgra+(size_t(y)*width+x0+n*cell+x)*4;
                p[0]=p[1]=p[2]=level;p[3]=255;
            }
        }
    }
}
inline bool decode(const uint8_t* luma,unsigned width,unsigned height,size_t stride,size_t capacity,Info& out){
    if(!luma||width<x0+span||height<y0+rows||stride<width||
       stride*(y0+rows-1)+x0+span>capacity)return false;
    uint32_t v[words]={};
    for(unsigned n=0;n<words*32;++n){
        unsigned sum=0;
        for(unsigned y=y0+3;y<y0+9;++y)sum+=luma[size_t(y)*stride+x0+n*cell+1];
        v[n/32]=(v[n/32]<<1)|(sum>=6*128?1u:0u);
    }
    if(v[0]!=magic||v[words-1]!=checksum(v))return false;
    out={v[1],v[2],v[3],v[4],v[5],v[6],v[7],v[8],v[9]};
    return true;
}
}
