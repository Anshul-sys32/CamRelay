package org.camrelay

import java.io.IOException

internal object NativeOpus {
    init { System.loadLibrary("camrelay_codec") }
    external fun createEncoder():Long
    external fun createDecoder():Long
    external fun deleteEncoder(handle:Long)
    external fun deleteDecoder(handle:Long)
    external fun encode(handle:Long,pcm:ByteArray):ByteArray?
    external fun decode(handle:Long,packet:ByteArray):ByteArray?
}
internal class MicEncoder:AutoCloseable {
    private var handle=NativeOpus.createEncoder()
    init{if(handle==0L)throw IOException("Opus encoder initialization failed")}
    @Synchronized fun encode(pcm:ByteArray):ByteArray =
        NativeOpus.encode(handle,pcm)?:throw IOException("Opus encoding failed")
    @Synchronized override fun close(){if(handle!=0L){NativeOpus.deleteEncoder(handle);handle=0}}
}
internal class SpeakerDecoder:AutoCloseable {
    private var handle=NativeOpus.createDecoder()
    init{if(handle==0L)throw IOException("Opus decoder initialization failed")}
    @Synchronized fun decode(packet:ByteArray):ByteArray?=if(handle==0L)null else NativeOpus.decode(handle,packet)
    @Synchronized override fun close(){if(handle!=0L){NativeOpus.deleteDecoder(handle);handle=0}}
}
