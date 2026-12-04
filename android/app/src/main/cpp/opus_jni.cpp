#include <jni.h>
#include <new>
#include "opus_codec.h"
using namespace camrelay;
template<typename T> static jlong make(){
    auto p=new(std::nothrow) T;
    if(!p)return 0;
    if(!p->ok()){delete p;return 0;}
    return reinterpret_cast<jlong>(p);
}
extern "C" JNIEXPORT jlong JNICALL Java_org_camrelay_NativeOpus_createEncoder(JNIEnv*,jobject){return make<Encoder>();}
extern "C" JNIEXPORT jlong JNICALL Java_org_camrelay_NativeOpus_createDecoder(JNIEnv*,jobject){return make<Decoder>();}
extern "C" JNIEXPORT void JNICALL Java_org_camrelay_NativeOpus_deleteEncoder(JNIEnv*,jobject,jlong h){delete reinterpret_cast<Encoder*>(h);}
extern "C" JNIEXPORT void JNICALL Java_org_camrelay_NativeOpus_deleteDecoder(JNIEnv*,jobject,jlong h){delete reinterpret_cast<Decoder*>(h);}
extern "C" JNIEXPORT jbyteArray JNICALL Java_org_camrelay_NativeOpus_encode(JNIEnv* e,jobject,jlong h,jbyteArray data){
    if(!h||!data||e->GetArrayLength(data)!=PcmBytes)return nullptr;
    std::array<uint8_t,PcmBytes> pcm{};
    std::array<uint8_t,PacketBytes> packet{};
    e->GetByteArrayRegion(data,0,PcmBytes,reinterpret_cast<jbyte*>(pcm.data()));
    if(e->ExceptionCheck())return nullptr;
    const int n=reinterpret_cast<Encoder*>(h)->encode(pcm.data(),pcm.size(),packet.data());
    if(n<=0)return nullptr;
    auto out=e->NewByteArray(n);if(out)e->SetByteArrayRegion(out,0,n,reinterpret_cast<jbyte*>(packet.data()));return out;
}
extern "C" JNIEXPORT jbyteArray JNICALL Java_org_camrelay_NativeOpus_decode(JNIEnv* e,jobject,jlong h,jbyteArray data){
    if(!h||!data)return nullptr;
    const int n=e->GetArrayLength(data);
    if(n<1||n>PacketBytes)return nullptr;
    std::array<uint8_t,PacketBytes> packet{};
    std::array<uint8_t,PcmBytes> pcm{};
    e->GetByteArrayRegion(data,0,n,reinterpret_cast<jbyte*>(packet.data()));
    if(e->ExceptionCheck())return nullptr;
    const int size=reinterpret_cast<Decoder*>(h)->decode(packet.data(),n,pcm.data());
    if(size!=PcmBytes)return nullptr;
    auto out=e->NewByteArray(size);if(out)e->SetByteArrayRegion(out,0,size,reinterpret_cast<jbyte*>(pcm.data()));return out;
}
