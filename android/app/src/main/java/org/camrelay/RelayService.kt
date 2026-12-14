package org.camrelay

import android.Manifest
import android.annotation.SuppressLint
import android.app.*
import android.content.Intent
import android.content.pm.ServiceInfo
import android.graphics.ImageFormat
import android.hardware.camera2.*
import android.media.*
import android.os.*
import android.content.pm.PackageManager
import java.io.*
import java.net.InetSocketAddress
import java.net.Socket
import java.security.MessageDigest
import java.security.SecureRandom
import java.security.cert.CertificateException
import java.security.cert.X509Certificate
import javax.net.ssl.*
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicReference
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit

class RelayService : Service() {
    companion object {
        @Volatile var active = false
            private set
        @Volatile var status = "Stopped"
            private set
        @Volatile var connected = false
            private set
        @Volatile var switching = false
            private set
        @Volatile var modeMask = 0
            private set
        @Volatile var frontCamera = false
            private set
        private const val MAX = 1024 * 1024
        private const val AUDIO = 9600
    }
    private val running = AtomicBoolean(false)
    @Volatile private var socket: Socket? = null
    @Volatile private var output: DataOutputStream? = null
    @Volatile private var recorder: AudioRecord? = null
    @Volatile private var player: AudioTrack? = null
    @Volatile private var speakerDecoder:SpeakerDecoder?=null
    private var wake: PowerManager.WakeLock? = null
    private var cameraRun: CameraRun? = null
    private val generation = AtomicInteger(0)
    private data class ModeChange(val mask:Int,val front:Boolean)
    private val pending = AtomicReference<ModeChange?>(null)
    private var foregroundMask=0
    private var useH264=false
    private var highRate=false
    private val writeLock = Any()
    private val mediaQueue=MediaQueue()
    @Volatile private var connectionId=0L
    private val mediaLock = Any()
    private class PairingFailure(message:String):IOException(message)
    private class RemoteStop:IOException("PC stopped streaming")
    private val main = Handler(Looper.getMainLooper())
    override fun onBind(intent: Intent?) = null
    override fun onCreate() {
        super.onCreate()
        getSystemService(NotificationManager::class.java).createNotificationChannel(NotificationChannel("relay","Active media relay",NotificationManager.IMPORTANCE_LOW))
    }
    private fun notification(text: String): Notification {
        val stop = PendingIntent.getService(this, 2, Intent(this, RelayService::class.java).setAction("stop"), PendingIntent.FLAG_IMMUTABLE)
        val open = PendingIntent.getActivity(this, 1, Intent(this, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE)
        return Notification.Builder(this,"relay").setSmallIcon(android.R.drawable.ic_media_play)
            .setContentTitle("CamRelay").setContentText(text).setOngoing(true).setOnlyAlertOnce(true)
            .setContentIntent(open).addAction(Notification.Action.Builder(android.R.drawable.ic_menu_close_clear_cancel,"Stop streaming",stop).build()).build()
    }
    private fun update(text: String) {
        status = text
        main.post { if (running.get()) getSystemService(NotificationManager::class.java).notify(1,notification(text)) }
    }
    private fun hasPermissions(mask:Int):Boolean =
        (mask and 1 == 0 || checkSelfPermission(Manifest.permission.RECORD_AUDIO)==PackageManager.PERMISSION_GRANTED) &&
        (mask and 2 == 0 || checkSelfPermission(Manifest.permission.CAMERA)==PackageManager.PERMISSION_GRANTED)
    private fun foregroundTypes(mask:Int):Int {
        var types=0
        if(mask and 1 != 0)types=types or ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE
        if(mask and 2 != 0)types=types or ServiceInfo.FOREGROUND_SERVICE_TYPE_CAMERA
        if(mask and 4 != 0)types=types or ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK
        return types
    }
    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (intent?.action == "stop") { stopSelf(); return START_NOT_STICKY }
        if(intent?.action=="changeModes"){
            val mask=intent.getIntExtra("modes",0)
            val facing=intent.getBooleanExtra("front",false)
            if(!running.get()||!connected||switching||mask !in 1..7||!hasPermissions(mask))return START_NOT_STICKY
            if(mask==modeMask&&(mask and 2==0||facing==frontCamera))return START_NOT_STICKY
            // This action originates in the visible Activity. Promote any newly needed type
            // before touching hardware; leave the union declared until the session stops.
            try{
                val union=foregroundMask or mask
                startForeground(1,notification("Applying streaming modes…"),foregroundTypes(union))
                foregroundMask=union
            }catch(e:Exception){update("Could not enable requested mode: "+e.message);return START_NOT_STICKY}
            switching=true
            pending.set(ModeChange(mask,facing))
            update("Applying streaming modes…")
            return START_NOT_STICKY
        }
        if (running.get()) return START_NOT_STICKY
        val modes = intent?.getIntExtra("modes",0) ?: 0
        val host = intent?.getStringExtra("host") ?: ""
        val pin = intent?.getStringExtra("pin") ?: ""
        val token = intent?.getStringExtra("token") ?: ""
        val front = intent?.getBooleanExtra("front",false) ?: false
        useH264=intent?.getBooleanExtra("h264",false) ?: false
        highRate=useH264&&(intent?.getBooleanExtra("highRate",false) ?: false)
        val resume = intent?.getBooleanExtra("resume",false) ?: false
        val remember = intent?.getBooleanExtra("remember",false) ?: false
        if (modes !in 1..7 || host.isBlank() || !pin.matches(Regex("[0-9a-f]{64}")) || !token.matches(Regex("[0-9a-f]{48}")) ||
            (modes and 1 != 0 && checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) ||
            (modes and 2 != 0 && checkSelfPermission(Manifest.permission.CAMERA) != PackageManager.PERMISSION_GRANTED)) {
            stopSelf(); return START_NOT_STICKY
        }
        foregroundMask=modes
        try { startForeground(1,notification("Connecting…"),foregroundTypes(modes)) }
        catch (e: Exception) { status = "Foreground service failed: ${e.message}"; stopSelf(); return START_NOT_STICKY }
        running.set(true);active=true;connected=false;switching=false;modeMask=modes;frontCamera=front;update("Connecting…")
        wake = getSystemService(PowerManager::class.java).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK,"CamRelay:stream").apply { setReferenceCounted(false); acquire() }
        Thread({ mediaWriter() },"CamRelay-media-writer").start()
        Thread({ session(host,pin,token,modes,front,resume,remember) },"CamRelay-session").start()
        return START_NOT_STICKY
    }
    private fun context(pin: String): SSLContext {
        val expected = ByteArray(32) { i -> pin.substring(i*2,i*2+2).toInt(16).toByte() }
        val trust = object : X509TrustManager {
            override fun getAcceptedIssuers() = emptyArray<X509Certificate>()
            override fun checkClientTrusted(chain: Array<X509Certificate>, authType: String) { throw CertificateException("Client trust not supported") }
            override fun checkServerTrusted(chain: Array<X509Certificate>, authType: String) {
                val cert = chain.firstOrNull() ?: throw CertificateException("Missing certificate")
                cert.checkValidity()
                if (!MessageDigest.isEqual(expected,MessageDigest.getInstance("SHA-256").digest(cert.encoded))) throw CertificateException("Certificate pin mismatch")
            }
        }
        return SSLContext.getInstance("TLS").apply { init(null,arrayOf<TrustManager>(trust),SecureRandom()) }
    }
    private fun send(type: Int, data: ByteArray = byteArrayOf(), epoch:Int?=null, expectedConnection:Long?=null) {
        synchronized(writeLock) {
            if (!running.get() || (epoch!=null&&epoch!=generation.get()) || (expectedConnection!=null&&expectedConnection!=connectionId)) return
            val out = output ?: return
            try { write(out,type,data) }
            catch (_:IOException) {
                output=null
                try{socket?.close()}catch(_:Exception){}
            }
        }
    }
    private fun enqueue(type:Int,data:ByteArray,epoch:Int){
        val id=connectionId
        if(running.get()&&output!=null&&generation.get()==epoch)mediaQueue.offer(QueuedMedia(type,data,epoch,id))
    }
    private fun mediaWriter(){
        while(running.get()){
            val packet=mediaQueue.poll()
            if(packet==null){try{Thread.sleep(5)}catch(_:InterruptedException){return};continue}
            send(packet.type,packet.data,packet.epoch,packet.connection)
        }
    }
    private fun write(out:DataOutputStream,type:Int,data:ByteArray) {
        out.writeByte(type);out.writeInt(data.size);out.write(data);out.flush()
    }
    private fun read(input: DataInputStream): Pair<Int,ByteArray> {
        val type = input.readUnsignedByte()
        val length = input.readInt()
        if (length !in 0..MAX) throw IOException("Invalid frame length")
        val data = ByteArray(length);input.readFully(data);return type to data
    }
    private fun fail(e: Exception) {
        if (running.getAndSet(false)) {
            status = "Disconnected: ${e.message ?: e.javaClass.simpleName}"
            try { socket?.close() } catch (_: Exception) {}
            main.post { stopSelf() }
        }
    }
    private fun session(host: String,pin: String,token: String,modes: Int,front: Boolean,resume: Boolean,remember: Boolean) {
        var credential=token
        var remembered=resume
        var mediaStarted=false
        var everConnected=false
        var selectedModes=modes
        var selectedFront=front
        var retryUntil=0L
        var backoff=1000L
        try {
            while(running.get()){
                var connection:Socket?=null
                try{
                    connected=false
                    update(if(everConnected)"Reconnecting…" else "Connecting…")
                    val raw=Socket();connection=raw;socket=raw
                    if(!running.get())return
                    raw.connect(InetSocketAddress(host,8443),5000)
                    val tls=context(pin).socketFactory.createSocket(raw,host,8443,true) as SSLSocket
                    connection=tls;socket=tls;tls.soTimeout=12000;tls.tcpNoDelay=true
                    if(!running.get())return
                    tls.enabledProtocols=tls.supportedProtocols.filter { it=="TLSv1.2"||it=="TLSv1.3" }.toTypedArray()
                    tls.startHandshake()
                    val input=DataInputStream(BufferedInputStream(tls.inputStream))
                    val out=DataOutputStream(BufferedOutputStream(tls.outputStream))
                    val auth=if(remembered)9 else if(remember)8 else 1
                    write(out,auth,byteArrayOf((selectedModes or 0x80 or (if(useH264)0x40 else 0)).toByte())+credential.toByteArray(Charsets.US_ASCII))
                    val (ack,data)=read(input)
                    if(ack!=5)throw PairingFailure("Pairing rejected or PC media unavailable")
                    if(auth==8){
                        val issued=String(data,Charsets.US_ASCII)
                        if(!issued.matches(Regex("[0-9a-f]{48}")))throw PairingFailure("Invalid remembered credential")
                        credential=issued;remembered=true
                    }else if(data.isNotEmpty())throw PairingFailure("Unexpected pairing response")
                    if(remember&&remembered&&!PairingStore.save(this,Pairing(host,pin,credential)))
                        throw PairingFailure("Could not save pairing securely; forget phone on PC and retry")
                    if(!running.get())return
                    val connectedForWriting=synchronized(writeLock){
                        if(!running.get())false else {
                            connectionId++;mediaQueue.clear();output=out
                            true
                        }
                    }
                    if(!connectedForWriting)return
                    if(!mediaStarted){
                        startMedia(selectedModes,selectedFront)
                        mediaStarted=true
                    }
                    retryUntil=0;backoff=1000;everConnected=true
                    publishModes(selectedModes,selectedFront)
                    var awaiting=false
                    while(running.get()){
                        val (type,bytes)=read(input)
                        when{
                            type==6&&bytes.isEmpty()->{
                                send(6)
                                if(!awaiting){
                                    val change=pending.getAndSet(null)
                                    if(change!=null){
                                        // Invalidates all previous camera/mic producers before the control frame.
                                        releaseMedia(true);mediaStarted=false
                                        selectedModes=change.mask;selectedFront=change.front
                                        awaiting=true
                                        send(11,byteArrayOf(selectedModes.toByte()))
                                    }
                                }
                            }
                            type==10&&bytes.isEmpty()->throw RemoteStop()
                            type==12&&awaiting&&bytes.size==1&&bytes[0].toInt()==selectedModes->{
                                startMedia(selectedModes,selectedFront);mediaStarted=true;awaiting=false
                                publishModes(selectedModes,selectedFront)
                            }
                            type==13&&awaiting->throw PairingFailure("PC rejected mode change: "+String(bytes.take(256).toByteArray(),Charsets.UTF_8))
                            type==4&&bytes.size in 1..1275->{
                                // Ignore in-flight old audio while the desktop reconfigures.
                                if(!awaiting&&selectedModes and 4 != 0){
                                    val pcm=speakerDecoder?.decode(bytes)?:throw PairingFailure("Invalid Opus speaker packet")
                                    player?.write(pcm,0,pcm.size,AudioTrack.WRITE_NON_BLOCKING)
                                }
                            }
                            else->throw PairingFailure("Unexpected PC frame")
                        }
                    }
                }catch(e:Exception){
                    if(!running.get())return
                    if(e is RemoteStop||e is PairingFailure||e is SSLHandshakeException||e !is IOException||
                        !everConnected||!remembered||!remember)throw e
                    connected=false;switching=false;pending.set(null)
                    val now=SystemClock.elapsedRealtime()
                    if(retryUntil==0L)retryUntil=now+90000
                    if(now>=retryUntil)throw IOException("Reconnect window expired")
                    update("Network interrupted; retrying…")
                }finally{
                    // Close before acquiring the writer lock to unblock any pending capture writes.
                    try{connection?.close()}catch(_:Exception){}
                    synchronized(writeLock){output=null;connectionId++;mediaQueue.clear();socket=null}
                }
                val until=SystemClock.elapsedRealtime()+backoff
                while(running.get()&&SystemClock.elapsedRealtime()<until)Thread.sleep(100)
                backoff=minOf(backoff*2,5000L)
            }
        }catch(e:Exception){fail(e)}
    }
    private fun publishModes(mask:Int,front:Boolean){
        modeMask=mask;frontCamera=front;switching=false;connected=true
        update("Streaming: "+listOfNotNull("mic".takeIf{mask and 1 != 0},"camera".takeIf{mask and 2 != 0},"speaker".takeIf{mask and 4 != 0}).joinToString(", "))
    }
    private fun startMedia(mask:Int,front:Boolean){
        synchronized(mediaLock){
            if(!running.get())return
            val epoch=generation.incrementAndGet()
            try{
                if(mask and 4 != 0)startPlayer()
                if(mask and 1 != 0)startMic(epoch)
                if(mask and 2 != 0)startCamera(front,epoch)
            }catch(e:Exception){throw PairingFailure("Media startup failed: "+e.message)}
        }
    }
    private fun captureFailure(epoch:Int,e:Exception){
        if(generation.get()==epoch&&running.get())fail(e)
    }
    private fun releaseMedia(waitForCamera:Boolean){
        val oldCamera:CameraRun?
        synchronized(mediaLock){
            generation.incrementAndGet();mediaQueue.clear()
            val record=recorder;recorder=null
            try{record?.stop()}catch(_:Exception){}
            try{record?.release()}catch(_:Exception){}
            speakerDecoder?.close();speakerDecoder=null
            val track=player;player=null
            try{track?.stop()}catch(_:Exception){}
            try{track?.release()}catch(_:Exception){}
            oldCamera=cameraRun;cameraRun=null
            oldCamera?.stop()
        }
        if(waitForCamera&&oldCamera!=null&&!oldCamera.awaitClosed())
            throw PairingFailure("Camera did not release in time; reconnect to retry")
    }
    @SuppressLint("MissingPermission")
    private fun startMic(epoch:Int) {
        val min=AudioRecord.getMinBufferSize(48000,AudioFormat.CHANNEL_IN_MONO,AudioFormat.ENCODING_PCM_16BIT)
        if(min<=0)throw IOException("Unsupported mic format")
        val record=AudioRecord(MediaRecorder.AudioSource.VOICE_COMMUNICATION,48000,AudioFormat.CHANNEL_IN_MONO,AudioFormat.ENCODING_PCM_16BIT,maxOf(min,3840))
        recorder=record
        if(record.state!=AudioRecord.STATE_INITIALIZED)throw IOException("Microphone unavailable")
        record.startRecording()
        val encoder=MicEncoder()
        Thread({
            val samples=ByteArray(1920)
            var filled=0
            try {
                while(running.get()&&generation.get()==epoch){
                    val n=record.read(samples,filled,samples.size-filled)
                    if(n<0)throw IOException("Microphone read failed: $n")
                    filled+=n
                    if(filled==samples.size){enqueue(2,encoder.encode(samples),epoch);filled=0}
                }
            }catch(e:Exception){captureFailure(epoch,e)}
            finally{encoder.close()}
        },"CamRelay-mic").start()
    }
    private fun startPlayer() {
        speakerDecoder=SpeakerDecoder()
        val min=AudioTrack.getMinBufferSize(48000,AudioFormat.CHANNEL_OUT_MONO,AudioFormat.ENCODING_PCM_16BIT)
        if(min<=0)throw IOException("Unsupported playback format")
        val track=AudioTrack.Builder().setAudioAttributes(AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build())
            .setAudioFormat(AudioFormat.Builder().setSampleRate(48000).setChannelMask(AudioFormat.CHANNEL_OUT_MONO).setEncoding(AudioFormat.ENCODING_PCM_16BIT).build())
            .setBufferSizeInBytes(maxOf(min,7680)).setTransferMode(AudioTrack.MODE_STREAM).build()
        player=track
        if(track.state!=AudioTrack.STATE_INITIALIZED)throw IOException("Speaker unavailable")
        track.play()
    }
    @SuppressLint("MissingPermission")
    private fun startCamera(front:Boolean,epoch:Int){
        val manager=getSystemService(CameraManager::class.java)
        val facing=if(front) CameraCharacteristics.LENS_FACING_FRONT else CameraCharacteristics.LENS_FACING_BACK
        val id=manager.cameraIdList.firstOrNull { manager.getCameraCharacteristics(it).get(CameraCharacteristics.LENS_FACING)==facing }
            ?:throw IOException("Requested camera unavailable")
        val characteristics=manager.getCameraCharacteristics(id)
        val map=characteristics.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP)
            ?:throw IOException("Camera output sizes unavailable")
        val sizes=(if(useH264)map.getOutputSizes(MediaCodec::class.java) else map.getOutputSizes(ImageFormat.JPEG))
            ?:throw IOException("Requested camera output unavailable")
        val fps=if(highRate)60 else 30
        val size=if(highRate){
            val exact=sizes.firstOrNull{it.width==1920&&it.height==1080}
                ?:throw IOException("Selected camera does not support 1920x1080 H.264")
            val fixed=characteristics.get(CameraCharacteristics.CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES)
                ?.any{it.lower==60&&it.upper==60}==true
            val duration=map.getOutputMinFrameDuration(MediaCodec::class.java,exact)
            if(!fixed||duration<=0||duration>16_666_667L)
                throw IOException("Selected camera cannot guarantee standard 1080p60; turn off the high-rate mode")
            exact
        }else sizes.filter{it.width<=1280&&it.height<=720}.minByOrNull{kotlin.math.abs(it.width*it.height-640*480)}
            ?:throw IOException("No suitable camera size")
        val run=CameraRun(epoch,manager,id,size.width,size.height,useH264,fps);cameraRun=run;run.start()
    }
    // A camera generation owns its own handler, reader and device. A late callback
    // can never install a camera into a newer generation.
    private inner class CameraRun(val epoch:Int,val manager:CameraManager,val id:String,val width:Int,val height:Int,val avc:Boolean,val fps:Int){
        private val thread=HandlerThread("CamRelay-camera").apply{start()}
        private val handler=Handler(thread.looper)
        private val closed=CountDownLatch(1)
        private var opening=false
        private var stopping=false
        private var device:CameraDevice?=null
        private var session:CameraCaptureSession?=null
        private var images:ImageReader?=null
        private var h264Encoder:HardwareAvcEncoder?=null
        private fun valid()=running.get()&&generation.get()==epoch&&!stopping
        private fun finished(){closed.countDown();thread.quitSafely()}
        private fun closeOnThread(){
            if(stopping)return
            stopping=true
            try{session?.close()}catch(_:Exception){}
            session=null
            try{images?.close()}catch(_:Exception){}
            images=null
            try{h264Encoder?.close()}catch(_:Exception){}
            h264Encoder=null
            val current=device
            if(current!=null){try{current.close()}catch(_:Exception){finished()}}
            else if(!opening)finished()
            // If open is pending, its callback closes the device and finishes.
        }
        fun stop(){handler.post{closeOnThread()}}
        fun awaitClosed()=closed.await(3000,TimeUnit.MILLISECONDS)
        @SuppressLint("MissingPermission")
        fun start(){
            handler.post{
                if(!valid()){closeOnThread();return@post}
                try{
                    val target=if(avc){
                        val encoder=HardwareAvcEncoder(width,height,handler,{packet->
                            if(valid())enqueue(14,packet,epoch)
                        },{error->captureFailure(epoch,error)},fps=fps)
                        h264Encoder=encoder
                        encoder.surface
                    }else{
                        val reader=ImageReader.newInstance(width,height,ImageFormat.JPEG,2)
                        images=reader
                        var last=0L
                        reader.setOnImageAvailableListener({source->
                            try{
                                source.acquireLatestImage()?.use{image->
                                    val now=SystemClock.elapsedRealtime()
                                    if(valid()&&now-last>=100){
                                        last=now;val buf=image.planes[0].buffer
                                        if(buf.remaining() in 1..MAX){val bytes=ByteArray(buf.remaining());buf.get(bytes);enqueue(3,bytes,epoch)}
                                    }
                                }
                            }catch(e:Exception){captureFailure(epoch,e)}
                        },handler)
                        reader.surface
                    }
                    opening=true
                    manager.openCamera(id,object:CameraDevice.StateCallback(){
                        override fun onOpened(opened:CameraDevice){
                            opening=false;device=opened
                            if(!valid()){
                                if(!stopping)closeOnThread() else opened.close()
                                return
                            }
                            try{
                                @Suppress("DEPRECATION")
                                opened.createCaptureSession(listOf(target),object:CameraCaptureSession.StateCallback(){
                                    override fun onConfigured(configured:CameraCaptureSession){
                                        if(!valid()){configured.close();return}
                                        session=configured
                                        try{
                                            val request=opened.createCaptureRequest(if(fps==60)CameraDevice.TEMPLATE_RECORD else CameraDevice.TEMPLATE_PREVIEW).apply{
                                                addTarget(target)
                                                if(fps==60)set(CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE,android.util.Range(60,60))
                                            }
                                            configured.setRepeatingRequest(request.build(),null,handler)
                                        }catch(e:Exception){captureFailure(epoch,e)}
                                    }
                                    override fun onConfigureFailed(configured:CameraCaptureSession){
                                        configured.close();captureFailure(epoch,IOException("Camera configuration failed"))
                                    }
                                },handler)
                            }catch(e:Exception){captureFailure(epoch,e)}
                        }
                        override fun onDisconnected(opened:CameraDevice){
                            opening=false;device=opened;captureFailure(epoch,IOException("Camera disconnected"));opened.close()
                        }
                        override fun onError(opened:CameraDevice,error:Int){
                            opening=false;device=opened;captureFailure(epoch,IOException("Camera error $error"));opened.close()
                        }
                        override fun onClosed(opened:CameraDevice){
                            device=null
                            if(stopping)finished()
                        }
                    },handler)
                }catch(e:Exception){opening=false;captureFailure(epoch,e);closeOnThread()}
            }
        }
    }
    override fun onDestroy() {
        val wasRunning=running.getAndSet(false)
        connected=false;switching=false;pending.set(null)
        try{socket?.close()}catch(_:Exception){}
        releaseMedia(false)
        if(wake?.isHeld==true)wake?.release()
        modeMask=0;active=false
        if(wasRunning)status="Stopped"
        stopForeground(STOP_FOREGROUND_REMOVE)
        super.onDestroy()
    }
}
