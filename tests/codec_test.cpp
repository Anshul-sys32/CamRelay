#include "opus_codec.h"
#include <cmath>
#include <iostream>
int main(){
    camrelay::Encoder enc;camrelay::Decoder dec;
    if(!enc.ok()||!dec.ok())return 1;
    std::array<uint8_t,camrelay::PcmBytes> pcm{},decoded{};
    std::array<uint8_t,camrelay::PacketBytes> packet{};
    for(int i=0;i<camrelay::Samples;i++){
        auto u=uint16_t(int16_t(10000*std::sin(i*0.0576)));
        pcm[2*i]=uint8_t(u);pcm[2*i+1]=uint8_t(u>>8);
    }
    for(int i=0;i<20;i++){
        int n=enc.encode(pcm.data(),pcm.size(),packet.data());
        if(n<=0||n>camrelay::PacketBytes)return 2;
        if(dec.decode(packet.data(),n,decoded.data())!=camrelay::PcmBytes)return 3;
    }
    if(enc.encode(pcm.data(),1,packet.data())>=0)return 4;
    if(dec.decode(packet.data(),0,decoded.data())>=0)return 5;
    bool nonzero=false;for(auto v:decoded)nonzero|=v!=0;
    if(!nonzero)return 6;
    std::cout<<"Opus 48kHz mono 20ms roundtrip and invalid length checks passed\n";
}
