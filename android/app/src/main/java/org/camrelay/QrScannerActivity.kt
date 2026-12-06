package org.camrelay

import android.Manifest
import android.annotation.SuppressLint
import android.app.Activity
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.*
import android.hardware.camera2.*
import android.media.ImageReader
import android.os.*
import android.view.*
import android.widget.*
import com.google.zxing.*
import com.google.zxing.common.HybridBinarizer
import java.util.concurrent.atomic.AtomicBoolean

/** Dedicated native scanner: no legacy CaptureActivity or application-context display access. */
class QrScannerActivity : Activity() {
    private lateinit var preview: TextureView
    private lateinit var message: TextView
    private var current: ScanRun?=null
    private var resumed=false
    private val completed=AtomicBoolean(false)
    private fun dp(n:Int)=(n*resources.displayMetrics.density+.5f).toInt()
    override fun onCreate(state:Bundle?){
        super.onCreate(state)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        window.statusBarColor=Color.rgb(16,20,25);window.navigationBarColor=Color.rgb(16,20,25)
        window.decorView.systemUiVisibility=0
        val root=LinearLayout(this).apply{orientation=LinearLayout.VERTICAL;setBackgroundColor(Color.rgb(16,20,25));setPadding(dp(20),dp(18),dp(20),dp(18))}
        root.setOnApplyWindowInsetsListener{v,i->
            if(Build.VERSION.SDK_INT>=30){val b=i.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout());v.setPadding(b.left+dp(20),b.top+dp(18),b.right+dp(20),b.bottom+dp(18))}
            i
        }
        fun label(value:String,size:Float)=TextView(this).apply{text=value;textSize=size;setTextColor(Color.rgb(234,240,247))}
        root.addView(label("Scan pairing QR",24f))
        root.addView(label("Point your camera at the code displayed on your computer.",14f).apply{setPadding(0,dp(8),0,dp(16))})
        val frame=FrameLayout(this).apply{setBackgroundColor(Color.BLACK)}
        preview=TextureView(this);frame.addView(preview,FrameLayout.LayoutParams(-1,-1))
        frame.addView(object:View(this){
            val paint=Paint(Paint.ANTI_ALIAS_FLAG).apply{color=Color.rgb(145,228,209);style=Paint.Style.STROKE;strokeWidth=dp(3).toFloat();strokeCap=Paint.Cap.ROUND}
            override fun onDraw(c:Canvas){super.onDraw(c)
                val edge=minOf(width,height)*.68f;val l=(width-edge)/2;val t=(height-edge)/2;val r=l+edge;val b=t+edge;val d=edge*.16f
                for(p in listOf(floatArrayOf(l,t+d,l,t,l+d,t),floatArrayOf(r-d,t,r,t,r,t+d),floatArrayOf(l,b-d,l,b,l+d,b),floatArrayOf(r-d,b,r,b,r,b-d))){
                    val path=Path().apply{moveTo(p[0],p[1]);lineTo(p[2],p[3]);lineTo(p[4],p[5])};c.drawPath(path,paint)
                }
            }
        },FrameLayout.LayoutParams(-1,-1))
        root.addView(frame,LinearLayout.LayoutParams(-1,0,1f))
        message=label("Waiting for camera…",14f).apply{setPadding(0,dp(16),0,dp(8))}
        root.addView(message)
        root.addView(Button(this).apply{text="Cancel · use manual pairing";isAllCaps=false;setOnClickListener{finish()}})
        setContentView(root);root.requestApplyInsets()
        preview.surfaceTextureListener=object:TextureView.SurfaceTextureListener{
            override fun onSurfaceTextureAvailable(t:SurfaceTexture,w:Int,h:Int){startIfReady()}
            override fun onSurfaceTextureSizeChanged(t:SurfaceTexture,w:Int,h:Int){current?.let{transform(it.width,it.height,it.sensorOrientation)}}
            override fun onSurfaceTextureDestroyed(t:SurfaceTexture):Boolean{stopCamera();return true}
            override fun onSurfaceTextureUpdated(t:SurfaceTexture){}
        }
        if(checkSelfPermission(Manifest.permission.CAMERA)!=PackageManager.PERMISSION_GRANTED)
            requestPermissions(arrayOf(Manifest.permission.CAMERA),4)
    }
    override fun onResume(){super.onResume();resumed=true;startIfReady()}
    override fun onPause(){resumed=false;stopCamera();super.onPause()}
    override fun onDestroy(){stopCamera();super.onDestroy()}
    override fun onRequestPermissionsResult(code:Int,permissions:Array<out String>,results:IntArray){
        super.onRequestPermissionsResult(code,permissions,results)
        if(code==4){if(results.firstOrNull()==PackageManager.PERMISSION_GRANTED)startIfReady()
            else message.text="Camera permission denied. Return to CamRelay and use manual pairing."}
    }
    private fun stopCamera(){val old=current;current=null;old?.close()}
    @SuppressLint("MissingPermission")
    private fun startIfReady(){
        if(!resumed||completed.get()||current!=null||!preview.isAvailable||checkSelfPermission(Manifest.permission.CAMERA)!=PackageManager.PERMISSION_GRANTED)return
        try{
            val manager=getSystemService(CameraManager::class.java)
            val id=manager.cameraIdList.firstOrNull{manager.getCameraCharacteristics(it).get(CameraCharacteristics.LENS_FACING)==CameraCharacteristics.LENS_FACING_BACK}
                ?:manager.cameraIdList.firstOrNull()?:throw IllegalStateException("No camera available")
            val characteristics=manager.getCameraCharacteristics(id)
            val map=characteristics.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP)?:throw IllegalStateException("Camera configuration unavailable")
            val sizes=map.getOutputSizes(ImageFormat.YUV_420_888).filter{it.width<=1280&&it.height<=960}
            val previewSizes=map.getOutputSizes(SurfaceTexture::class.java).toSet()
            val size=sizes.filter{it in previewSizes}.minByOrNull{kotlin.math.abs(it.width*it.height-640*480)}
                ?:throw IllegalStateException("Compatible QR preview unavailable")
            val texture=preview.surfaceTexture?:return
            texture.setDefaultBufferSize(size.width,size.height)
            val sensorOrientation=characteristics.get(CameraCharacteristics.SENSOR_ORIENTATION)?:0
            transform(size.width,size.height,sensorOrientation)
            val run=ScanRun(manager,id,size.width,size.height,sensorOrientation,Surface(texture));current=run;run.start()
        }catch(e:Exception){message.text="Camera unavailable. Return and use manual pairing."}
    }
    private fun transform(w:Int,h:Int,sensorOrientation:Int){
        val vw=preview.width.toFloat();val vh=preview.height.toFloat()
        if(vw<=0||vh<=0||w<=0||h<=0)return
        // Camera2/TextureView already applies sensor orientation to the texture.
        // Undo only the view's default stretch, then compensate display rotation.
        // https://developer.android.com/media/camera/camera2/camera-preview
        @Suppress("DEPRECATION")
        val displayDegrees=(preview.display?.rotation?:windowManager.defaultDisplay.rotation)*90
        val naturalW=if(sensorOrientation%180==0)w.toFloat()else h.toFloat()
        val naturalH=if(sensorOrientation%180==0)h.toFloat()else w.toFloat()
        val rotatedW=if(displayDegrees%180==0)naturalW else naturalH
        val rotatedH=if(displayDegrees%180==0)naturalH else naturalW
        val scale=minOf(vw/rotatedW,vh/rotatedH)
        val matrix=Matrix().apply{
            setScale(naturalW/vw,naturalH/vh)
            postTranslate(-naturalW/2f,-naturalH/2f)
            postRotate(-displayDegrees.toFloat())
            postScale(scale,scale)
            postTranslate(vw/2f,vh/2f)
        }
        preview.setTransform(matrix)
    }
    private fun failure(run:ScanRun){runOnUiThread{
        if(current===run){stopCamera();message.text="Camera unavailable or busy. Close other camera apps, or use manual pairing."}
    }}
    private inner class ScanRun(val manager:CameraManager,val id:String,val width:Int,val height:Int,val sensorOrientation:Int,val surface:Surface){
        private val thread=HandlerThread("CamRelay-QR").apply{start()}
        private val handler=Handler(thread.looper)
        private val stopped=AtomicBoolean(false)
        private var camera:CameraDevice?=null
        private var session:CameraCaptureSession?=null
        private var reader:ImageReader?=null
        private var opening=false
        private var cleaned=false
        private var lastDecode=0L
        private val decoder=MultiFormatReader().apply{setHints(mapOf(DecodeHintType.POSSIBLE_FORMATS to listOf(BarcodeFormat.QR_CODE),DecodeHintType.TRY_HARDER to true))}
        @SuppressLint("MissingPermission")
        fun start(){handler.post{
            if(stopped.get())return@post
            try{
                val images=ImageReader.newInstance(width,height,ImageFormat.YUV_420_888,2);reader=images
                images.setOnImageAvailableListener({source->
                    try{source.acquireLatestImage()?.use{image->
                        if(stopped.get()||completed.get())return@use
                        val now=SystemClock.elapsedRealtime();if(now-lastDecode<150)return@use;lastDecode=now
                        val p=image.planes[0];val buffer=p.buffer;val luminance=ByteArray(width*height)
                        val base=buffer.position()
                        for(y in 0 until height)for(x in 0 until width){
                            val index=base+y*p.rowStride+x*p.pixelStride
                            if(index>=buffer.limit())return@use
                            luminance[y*width+x]=buffer.get(index)
                        }
                        val sourceImage=PlanarYUVLuminanceSource(luminance,width,height,0,0,width,height,false)
                        val result=try{decoder.decodeWithState(BinaryBitmap(HybridBinarizer(sourceImage))).text}catch(_:ReaderException){null}finally{decoder.reset()}
                        if(result!=null&&result.length<=1024&&completed.compareAndSet(false,true))runOnUiThread{
                            if(!isFinishing&&current===this@ScanRun){setResult(RESULT_OK,Intent().putExtra("qr",result));finish()}
                            else completed.set(false)
                        }
                    }}catch(_:Exception){if(!stopped.get())failure(this)}
                },handler)
                opening=true
                manager.openCamera(id,object:CameraDevice.StateCallback(){
                    override fun onOpened(device:CameraDevice){
                        opening=false;camera=device
                        if(stopped.get()){cleanup();return}
                        try{
                            @Suppress("DEPRECATION")
                            device.createCaptureSession(listOf(surface,images.surface),object:CameraCaptureSession.StateCallback(){
                                override fun onConfigured(configured:CameraCaptureSession){
                                    if(stopped.get()){configured.close();return}
                                    session=configured
                                    try{
                                        val request=device.createCaptureRequest(CameraDevice.TEMPLATE_PREVIEW).apply{
                                            addTarget(surface);addTarget(images.surface)
                                            set(CaptureRequest.CONTROL_AF_MODE,CaptureRequest.CONTROL_AF_MODE_CONTINUOUS_PICTURE)
                                        };configured.setRepeatingRequest(request.build(),null,handler)
                                        runOnUiThread{if(current===this@ScanRun)message.text="Align the QR code inside the guide."}
                                    }catch(_:Exception){failure(this@ScanRun)}
                                }
                                override fun onConfigureFailed(configured:CameraCaptureSession){configured.close();failure(this@ScanRun)}
                            },handler)
                        }catch(_:Exception){failure(this@ScanRun)}
                    }
                    override fun onDisconnected(device:CameraDevice){opening=false;camera=device;failure(this@ScanRun);close()}
                    override fun onError(device:CameraDevice,error:Int){opening=false;camera=device;failure(this@ScanRun);close()}
                },handler)
            }catch(_:Exception){opening=false;failure(this);close()}
        }}
        fun close(){stopped.set(true);handler.post{cleanup()}}
        private fun cleanup(){
            if(cleaned||opening)return
            cleaned=true
            runCatching{session?.close()};runCatching{camera?.close()};runCatching{reader?.close()};runCatching{surface.release()}
            thread.quitSafely()
        }
    }
}
