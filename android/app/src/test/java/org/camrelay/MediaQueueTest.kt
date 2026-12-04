package org.camrelay

import org.junit.Assert.*
import org.junit.Test

class MediaQueueTest {
    private fun packet(type:Int, value:Int)=QueuedMedia(type,byteArrayOf(value.toByte()),1,1)
    @Test fun latestVideoAndAudioPriority(){
        val q=MediaQueue()
        q.offer(packet(3,1));q.offer(packet(3,2));q.offer(packet(2,3))
        assertEquals(3,q.poll()!!.data[0].toInt())
        assertEquals(2,q.poll()!!.data[0].toInt())
        assertNull(q.poll())
    }
    @Test fun audioBoundAndClear(){
        val q=MediaQueue()
        repeat(10){q.offer(packet(2,it))}
        assertEquals(5,q.poll()!!.data[0].toInt())
        q.offer(packet(3,9));q.clear();assertNull(q.poll())
    }
    @Test fun avcWaitsForKeyframeAfterOverflow(){
        val q=MediaQueue()
        fun avc(key:Boolean)=QueuedMedia(14,byteArrayOf(if(key)1 else 0,0,0,0,1,5),1,1)
        q.offer(avc(false));assertNull(q.poll())
        q.offer(avc(true));repeat(3){q.offer(avc(false))}
        q.offer(avc(false));assertNull(q.poll())
        q.offer(avc(true));assertEquals(1,q.poll()!!.data[0].toInt())
        q.clear();q.offer(avc(false));assertNull(q.poll())
    }
    @Test fun invalidPacketsDropped(){
        val q=MediaQueue()
        q.offer(packet(1,1));q.offer(QueuedMedia(2,ByteArray(9601),1,1))
        assertNull(q.poll())
    }
}
