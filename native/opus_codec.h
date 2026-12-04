#pragma once
#include <opus.h>
#include <cstddef>
#include <cstdint>
#include <array>
namespace camrelay {
constexpr int Samples=960, PcmBytes=1920, PacketBytes=1275;
class Encoder {
    OpusEncoder *p=nullptr;
public:
    Encoder(){int e=0;p=opus_encoder_create(48000,1,OPUS_APPLICATION_VOIP,&e);if(e!=OPUS_OK)p=nullptr;
        if(p){opus_encoder_ctl(p,OPUS_SET_BITRATE(48000));opus_encoder_ctl(p,OPUS_SET_COMPLEXITY(5));}}
    ~Encoder(){if(p)opus_encoder_destroy(p);}
    Encoder(const Encoder&)=delete;Encoder& operator=(const Encoder&)=delete;
    bool ok()const{return p!=nullptr;}
    int encode(const uint8_t *pcm,size_t size,uint8_t *out){
        if(!p||size!=PcmBytes)return OPUS_BAD_ARG;
        std::array<opus_int16,Samples> s{};
        for(int i=0;i<Samples;i++){uint16_t u=uint16_t(pcm[i*2])|uint16_t(pcm[i*2+1])<<8;
            s[i]=opus_int16(u<=32767?int(u):int(u)-65536);}
        return opus_encode(p,s.data(),Samples,out,PacketBytes);
    }
};
class Decoder {
    OpusDecoder *p=nullptr;
public:
    Decoder(){int e=0;p=opus_decoder_create(48000,1,&e);if(e!=OPUS_OK)p=nullptr;}
    ~Decoder(){if(p)opus_decoder_destroy(p);}
    Decoder(const Decoder&)=delete;Decoder& operator=(const Decoder&)=delete;
    bool ok()const{return p!=nullptr;}
    int decode(const uint8_t *packet,size_t size,uint8_t *pcm){
        if(!p||size<1||size>PacketBytes||opus_packet_get_nb_samples(packet,opus_int32(size),48000)!=Samples)return OPUS_BAD_ARG;
        std::array<opus_int16,Samples> s{};
        const int n=opus_decode(p,packet,opus_int32(size),s.data(),Samples,0);
        if(n!=Samples)return n<0?n:OPUS_INVALID_PACKET;
        for(int i=0;i<n;i++){auto u=uint16_t(s[i]);pcm[i*2]=uint8_t(u);pcm[i*2+1]=uint8_t(u>>8);}
        return n*2;
    }
};
}
