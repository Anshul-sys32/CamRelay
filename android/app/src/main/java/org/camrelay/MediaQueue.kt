package org.camrelay

import java.util.ArrayDeque

internal data class QueuedMedia(val type:Int,val data:ByteArray,val epoch:Int,val connection:Long)

/** Bounded, audio-priority queue; video is latest-frame-only. No socket operations under its lock. */
internal class MediaQueue {
    private val audio=ArrayDeque<QueuedMedia>()
    private var video:QueuedMedia?=null
    @Synchronized fun offer(packet:QueuedMedia){
        when(packet.type){
            2->{if(packet.data.size !in 1..9600)return
                if(audio.size>=5)audio.removeFirst()
                audio.addLast(packet)}
            3->{if(packet.data.size in 1..1048576)video=packet}
        }
    }
    @Synchronized fun poll():QueuedMedia? = if(audio.isNotEmpty())audio.removeFirst() else video.also{video=null}
    @Synchronized fun clear(){audio.clear();video=null}
}
