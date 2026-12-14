package org.camrelay

import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaCodecList
import android.media.MediaFormat
import android.os.Handler
import android.view.Surface
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.nio.ByteBuffer

/** Camera2 feeds a hardware MediaCodec input surface. All codec callbacks and
 * teardown run on the camera generation's handler. JPEG is a separate mode. */
internal class HardwareAvcEncoder(
    width:Int,height:Int,handler:Handler,
    private val emit:(ByteArray)->Unit,private val fail:(Exception)->Unit,
    fps:Int=30
):AutoCloseable {
    private val codec:MediaCodec
    val surface:Surface
    private var closed=false
    private var config=byteArrayOf()
    init{
        val mime=MediaFormat.MIMETYPE_VIDEO_AVC
        val name=MediaCodecList(MediaCodecList.REGULAR_CODECS).codecInfos.firstOrNull{info->
            info.isEncoder&&info.isHardwareAccelerated&&info.supportedTypes.any{it.equals(mime,true)}&&
                runCatching{val caps=info.getCapabilitiesForType(mime)
                    caps.colorFormats.contains(MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface)&&
                    caps.videoCapabilities.areSizeAndRateSupported(width,height,fps.toDouble())
                }.getOrDefault(false)
        }?.name?:throw IOException("No hardware H.264 encoder supports ${width}x${height} at ${fps} FPS; choose a lower video mode")
        codec=MediaCodec.createByCodecName(name)
        var created:Surface?=null
        try{
            val format=MediaFormat.createVideoFormat(mime,width,height).apply{
                setInteger(MediaFormat.KEY_COLOR_FORMAT,MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface)
                setInteger(MediaFormat.KEY_BIT_RATE,if(fps==60)10_000_000 else 1_500_000)
                setInteger(MediaFormat.KEY_FRAME_RATE,fps)
                setInteger(MediaFormat.KEY_I_FRAME_INTERVAL,1)
                setInteger(MediaFormat.KEY_PROFILE,MediaCodecInfo.CodecProfileLevel.AVCProfileBaseline)
                setInteger(MediaFormat.KEY_MAX_B_FRAMES,0)
            }
            codec.setCallback(object:MediaCodec.Callback(){
                override fun onInputBufferAvailable(codec:MediaCodec,index:Int) {}
                override fun onError(codec:MediaCodec,e:MediaCodec.CodecException){if(!closed)fail(e)}
                override fun onOutputFormatChanged(codec:MediaCodec,format:MediaFormat){
                    if(closed)return
                    try{
                        val parts=listOfNotNull(format.getByteBuffer("csd-0"),format.getByteBuffer("csd-1"))
                        if(parts.isNotEmpty())config=parts.fold(byteArrayOf()){acc,buf->acc+AnnexB.normalize(copy(buf))}
                    }catch(e:Exception){fail(e)}
                }
                override fun onOutputBufferAvailable(codec:MediaCodec,index:Int,info:MediaCodec.BufferInfo){
                    if(closed)return
                    try{
                        if(info.size==0)return
                        if(info.size>1048575)throw IOException("H.264 access unit too large")
                        val buffer=codec.getOutputBuffer(index)?:throw IOException("Missing encoded buffer")
                        val view=buffer.duplicate().apply{position(info.offset);limit(info.offset+info.size)}
                        val bytes=AnnexB.normalize(copy(view))
                        if(info.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG != 0){
                            if(bytes.isNotEmpty())config=bytes
                            return
                        }
                        val types=AnnexB.types(bytes)
                        if(types.isEmpty())throw IOException("Invalid H.264 access unit")
                        val idr=5 in types
                        val payload=if(idr&&!(7 in types&&8 in types))config+bytes else bytes
                        if(idr){val all=AnnexB.types(payload);if(7 !in all||8 !in all)throw IOException("H.264 IDR missing SPS/PPS")}
                        if(payload.size in 1..1048575)emit(byteArrayOf(if(idr)1 else 0)+payload)
                    }catch(e:Exception){if(!closed)fail(e)}
                    finally{runCatching{codec.releaseOutputBuffer(index,false)}}
                }
            },handler)
            codec.configure(format,null,null,MediaCodec.CONFIGURE_FLAG_ENCODE)
            created=codec.createInputSurface()
            codec.start()
            surface=created
        }catch(e:Exception){runCatching{created?.release()};runCatching{codec.release()};throw e}
    }
    private fun copy(buffer:ByteBuffer):ByteArray=ByteArray(buffer.remaining()).also{buffer.duplicate().get(it)}
    override fun close(){
        if(closed)return
        closed=true
        runCatching{codec.stop()};runCatching{codec.release()};runCatching{surface.release()}
    }
}

/** Accept Annex B or the usual four-byte length-prefixed access unit. */
internal object AnnexB {
    private fun startCode(b:ByteArray,i:Int):Int {
        if(i+3<=b.size&&b[i]==0.toByte()&&b[i+1]==0.toByte()){
            if(b[i+2]==1.toByte())return 3
            if(i+4<=b.size&&b[i+2]==0.toByte()&&b[i+3]==1.toByte())return 4
        }
        return 0
    }
    fun normalize(bytes:ByteArray):ByteArray {
        if(startCode(bytes,0)>0)return bytes
        val out=ByteArrayOutputStream()
        var i=0
        while(i<bytes.size){
            if(bytes.size-i<4)throw IOException("Truncated AVC length")
            val n=((bytes[i].toLong() and 255) shl 24) or ((bytes[i+1].toLong() and 255) shl 16) or
                ((bytes[i+2].toLong() and 255) shl 8) or (bytes[i+3].toLong() and 255)
            i+=4
            if(n<=0||n>bytes.size-i)throw IOException("Unsupported AVC packet format")
            out.write(byteArrayOf(0,0,0,1));out.write(bytes,i,n.toInt());i+=n.toInt()
        }
        return out.toByteArray()
    }
    fun types(bytes:ByteArray):Set<Int>{
        val result=mutableSetOf<Int>();var i=0
        while(i<bytes.size){
            val code=startCode(bytes,i)
            if(code>0){i+=code;if(i<bytes.size)result.add(bytes[i].toInt() and 31)}
            else i++
        }
        return result
    }
}
