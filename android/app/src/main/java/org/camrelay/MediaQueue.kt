package org.camrelay

import java.util.ArrayDeque

internal data class QueuedMedia(val type:Int,val data:ByteArray,val epoch:Int,val connection:Long)

/** Audio priority; JPEG is latest-frame-only; inter-frame AVC is retained in
 * decode order. On overflow discard the GOP and wait for a complete IDR. */
internal class MediaQueue {
    private val audio=ArrayDeque<QueuedMedia>()
    private var video:QueuedMedia?=null
    private val avc=ArrayDeque<QueuedMedia>()
    private var needIdr=true
    @Synchronized fun offer(packet:QueuedMedia){
        when(packet.type){
            2->{if(packet.data.size !in 1..9600)return
                if(audio.size>=5)audio.removeFirst()
                audio.addLast(packet)}
            3->{if(packet.data.size in 1..1048576)video=packet}
            14->{
                if(packet.data.size !in 6..1048576)return
                val key=packet.data[0]==1.toByte()
                if(packet.data[0]!=0.toByte()&&!key)return
                if(avc.size>=4){avc.clear();needIdr=true}
                if(needIdr&&!key)return
                if(key)needIdr=false
                avc.addLast(packet)
            }
        }
    }
    @Synchronized fun poll():QueuedMedia?=when{
        audio.isNotEmpty()->audio.removeFirst()
        avc.isNotEmpty()->avc.removeFirst()
        else->video.also{video=null}
    }
    @Synchronized fun clear(){audio.clear();video=null;avc.clear();needIdr=true}
}
