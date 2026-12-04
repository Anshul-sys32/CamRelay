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

class RelayService : Service() {
    companion object {
        @Volatile var active = false
            private set
        @Volatile var status = "Stopped"
            private set
        private const val MAX = 1024 * 1024
        private const val AUDIO = 9600
    }
    private val running = AtomicBoolean(false)
    @Volatile private var socket: Socket? = null
    @Volatile private var output: DataOutputStream? = null
    @Volatile private var recorder: AudioRecord? = null
    @Volatile private var player: AudioTrack? = null
    private var wake: PowerManager.WakeLock? = null
    private var cameraThread: HandlerThread? = null
    private var camera: CameraDevice? = null
    private var cameraSession: CameraCaptureSession? = null
    private var reader: ImageReader? = null
    private val writeLock = Any()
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
    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (intent?.action == "stop") { stopSelf(); return START_NOT_STICKY }
        if (running.get()) return START_NOT_STICKY
        val modes = intent?.getIntExtra("modes",0) ?: 0
        val host = intent?.getStringExtra("host") ?: ""
        val pin = intent?.getStringExtra("pin") ?: ""
        val token = intent?.getStringExtra("token") ?: ""
        val front = intent?.getBooleanExtra("front",false) ?: false
        val resume = intent?.getBooleanExtra("resume",false) ?: false
        val remember = intent?.getBooleanExtra("remember",false) ?: false
        if (modes !in 1..7 || host.isBlank() || !pin.matches(Regex("[0-9a-f]{64}")) || !token.matches(Regex("[0-9a-f]{48}")) ||
            (modes and 1 != 0 && checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) ||
            (modes and 2 != 0 && checkSelfPermission(Manifest.permission.CAMERA) != PackageManager.PERMISSION_GRANTED)) {
            stopSelf(); return START_NOT_STICKY
        }
        var types = 0
        if (modes and 1 != 0) types = types or ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE
        if (modes and 2 != 0) types = types or ServiceInfo.FOREGROUND_SERVICE_TYPE_CAMERA
        if (modes and 4 != 0) types = types or ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK
        try { startForeground(1,notification("Connecting…"),types) }
        catch (e: Exception) { status = "Foreground service failed: ${e.message}"; stopSelf(); return START_NOT_STICKY }
        running.set(true);active=true;update("Connecting…")
        wake = getSystemService(PowerManager::class.java).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK,"CamRelay:stream").apply { setReferenceCounted(false); acquire() }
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
    private fun send(type: Int, data: ByteArray = byteArrayOf()) {
        synchronized(writeLock) {
            if (!running.get()) return
            val out = output ?: return
            try { write(out,type,data) }
            catch (_:IOException) {
                output=null
                try{socket?.close()}catch(_:Exception){}
            }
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
        var retryUntil=0L
        var backoff=1000L
        try {
            while(running.get()){
                var connection:Socket?=null
                try{
                    update(if(mediaStarted)"Reconnecting…" else "Connecting…")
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
                    write(out,auth,byteArrayOf(modes.toByte())+credential.toByteArray(Charsets.US_ASCII))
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
                    synchronized(writeLock){if(!running.get())return;output=out}
                    if(!mediaStarted){
                        synchronized(mediaLock){
                            if(!running.get())return
                            try {
                                if(modes and 4 != 0)startPlayer()
                                if(modes and 1 != 0)startMic()
                                if(modes and 2 != 0)startCamera(front)
                            }catch(e:Exception){throw PairingFailure("Media startup failed: "+e.message)}
                        }
                        mediaStarted=true
                    }
                    retryUntil=0;backoff=1000
                    update("Streaming: "+listOfNotNull("mic".takeIf{modes and 1 != 0},"camera".takeIf{modes and 2 != 0},"speaker".takeIf{modes and 4 != 0}).joinToString(", "))
                    while(running.get()){
                        val (type,bytes)=read(input)
                        when{
                            type==6&&bytes.isEmpty()->send(6)
                            type==10&&bytes.isEmpty()->throw RemoteStop()
                            type==4&&modes and 4 != 0&&bytes.size in 2..AUDIO&&bytes.size%2==0->{
                                player?.write(bytes,0,bytes.size,AudioTrack.WRITE_NON_BLOCKING)
                            }
                            else->throw PairingFailure("Unexpected PC frame")
                        }
                    }
                }catch(e:Exception){
                    if(!running.get())return
                    if(e is RemoteStop||e is PairingFailure||e is SSLHandshakeException||e !is IOException||
                        !mediaStarted||!remembered||!remember)throw e
                    val now=SystemClock.elapsedRealtime()
                    if(retryUntil==0L)retryUntil=now+90000
                    if(now>=retryUntil)throw IOException("Reconnect window expired")
                    update("Network interrupted; retrying…")
                }finally{
                    // Close before acquiring the writer lock to unblock any pending capture writes.
                    try{connection?.close()}catch(_:Exception){}
                    synchronized(writeLock){output=null;socket=null}
                }
                val until=SystemClock.elapsedRealtime()+backoff
                while(running.get()&&SystemClock.elapsedRealtime()<until)Thread.sleep(100)
                backoff=minOf(backoff*2,5000L)
            }
        }catch(e:Exception){fail(e)}
    }
    @SuppressLint("MissingPermission")
    private fun startMic() {
        val min=AudioRecord.getMinBufferSize(48000,AudioFormat.CHANNEL_IN_MONO,AudioFormat.ENCODING_PCM_16BIT)
        if(min<=0)throw IOException("Unsupported mic format")
        val record=AudioRecord(MediaRecorder.AudioSource.VOICE_COMMUNICATION,48000,AudioFormat.CHANNEL_IN_MONO,AudioFormat.ENCODING_PCM_16BIT,maxOf(min,3840))
        recorder=record
        if(record.state!=AudioRecord.STATE_INITIALIZED)throw IOException("Microphone unavailable")
        record.startRecording()
        Thread({
            val samples=ByteArray(1920)
            try {
                while(running.get()){
                    val n=record.read(samples,0,samples.size)
                    if(n<0)throw IOException("Microphone read failed: $n")
                    if(n>0)send(2,samples.copyOf(n-n%2))
                }
            }catch(e:Exception){fail(e)}
        },"CamRelay-mic").start()
    }
    private fun startPlayer() {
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
    private fun startCamera(front: Boolean) {
        val manager=getSystemService(CameraManager::class.java)
        val facing=if(front) CameraCharacteristics.LENS_FACING_FRONT else CameraCharacteristics.LENS_FACING_BACK
        val id=manager.cameraIdList.firstOrNull { manager.getCameraCharacteristics(it).get(CameraCharacteristics.LENS_FACING)==facing }
            ?: throw IOException("Requested camera unavailable")
        val sizes=manager.getCameraCharacteristics(id).get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP)?.getOutputSizes(ImageFormat.JPEG)
            ?: throw IOException("JPEG capture unavailable")
        val size=sizes.filter{it.width<=1280&&it.height<=720}.minByOrNull { kotlin.math.abs(it.width*it.height-640*480) } ?: throw IOException("No suitable JPEG size")
        val thread=HandlerThread("CamRelay-camera").apply{start()};cameraThread=thread
        val handler=Handler(thread.looper)
        val images=ImageReader.newInstance(size.width,size.height,ImageFormat.JPEG,2);reader=images
        var last=0L
        images.setOnImageAvailableListener({ source ->
            try {
                source.acquireLatestImage()?.use { image ->
                    val now=SystemClock.elapsedRealtime()
                    if(running.get()&&now-last>=100){
                        last=now;val buf=image.planes[0].buffer
                        if(buf.remaining()<=MAX){val bytes=ByteArray(buf.remaining());buf.get(bytes);send(3,bytes)}
                    }
                }
            } catch(e:Exception){fail(e)}
        },handler)
        manager.openCamera(id,object:CameraDevice.StateCallback(){
            override fun onOpened(device: CameraDevice){
                if(!running.get()){device.close();return};camera=device
                try {
                    @Suppress("DEPRECATION")
                    device.createCaptureSession(listOf(images.surface),object:CameraCaptureSession.StateCallback(){
                        override fun onConfigured(session: CameraCaptureSession){
                            if(!running.get()){session.close();return};cameraSession=session
                            try{
                                val request=device.createCaptureRequest(CameraDevice.TEMPLATE_PREVIEW).apply{addTarget(images.surface)}
                                session.setRepeatingRequest(request.build(),null,handler)
                            }catch(e:Exception){fail(e)}
                        }
                        override fun onConfigureFailed(session:CameraCaptureSession){session.close();fail(IOException("Camera configuration failed"))}
                    },handler)
                }catch(e:Exception){fail(e)}
            }
            override fun onDisconnected(device:CameraDevice){device.close();fail(IOException("Camera disconnected"))}
            override fun onError(device:CameraDevice,error:Int){device.close();fail(IOException("Camera error $error"))}
        },handler)
    }
    override fun onDestroy() {
        val wasRunning=running.getAndSet(false)
        try{socket?.close()}catch(_:Exception){}
        synchronized(mediaLock){
        try{recorder?.stop()}catch(_:Exception){}
        try{recorder?.release()}catch(_:Exception){}
        try{player?.stop()}catch(_:Exception){}
        try{player?.release()}catch(_:Exception){}
        cameraThread?.let { thread ->
            Handler(thread.looper).post {
                try{cameraSession?.close()}catch(_:Exception){}
                try{camera?.close()}catch(_:Exception){}
                try{reader?.close()}catch(_:Exception){}
                thread.quitSafely()
            }
        }
        }
        if(wake?.isHeld==true)wake?.release()
        active=false
        if(wasRunning)status="Stopped"
        stopForeground(STOP_FOREGROUND_REMOVE)
        super.onDestroy()
    }
}
