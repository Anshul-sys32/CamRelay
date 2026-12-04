package org.camrelay

import android.Manifest
import android.app.Activity
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.text.InputType
import android.widget.*
import android.app.AlertDialog
import com.google.zxing.integration.android.IntentIntegrator
import org.json.JSONObject

class MainActivity : Activity() {
    private lateinit var host: EditText
    private lateinit var pin: EditText
    private lateinit var token: EditText
    private lateinit var mic: CheckBox
    private lateinit var cam: CheckBox
    private lateinit var speaker: CheckBox
    private lateinit var front: CheckBox
    private lateinit var status: TextView
    private lateinit var start: Button
    private lateinit var nearby: LinearLayout
    private var discovery: LanDiscovery? = null
    private var scanEnabled = true
    private lateinit var remember: CheckBox
    private lateinit var scanQr: Button
    private lateinit var savedButton: Button
    private lateinit var forgetButton: Button
    private lateinit var advanced:LinearLayout
    private lateinit var advancedToggle:Button
    private var lastActive: Boolean? = null
    private var lastSwitching=false
    private lateinit var applyModes:Button
    private lateinit var h264:CheckBox
    private fun refreshPairingButtons() {
        val available=!RelayService.active && PairingStore.load(this)!=null
        savedButton.isEnabled=available
        forgetButton.isEnabled=available
    }
    private val handler = Handler(Looper.getMainLooper())
    private val refresh = object : Runnable {
        override fun run() {
            status.text = RelayService.status
            val active=RelayService.active
            start.isEnabled = !active
            scanQr.isEnabled = !active
            h264.isEnabled=!active
            host.isEnabled=!active;pin.isEnabled=!active;token.isEnabled=!active;remember.isEnabled=!active
            val changing=RelayService.switching
            if((lastActive!=active&&active)||(lastSwitching&&!changing&&active)){
                val mask=RelayService.modeMask
                mic.isChecked=mask and 1 != 0;cam.isChecked=mask and 2 != 0;speaker.isChecked=mask and 4 != 0
                front.isChecked=RelayService.frontCamera
            }
            for(control in listOf(mic,cam,speaker,front))control.isEnabled=!active||(RelayService.connected&&!changing)
            applyModes.isEnabled=active&&RelayService.connected&&!changing
            if(lastActive!=active){lastActive=active;refreshPairingButtons()}
            lastSwitching=changing
            handler.postDelayed(this, 500)
        }
    }
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        fun dp(value:Int)=(value*resources.displayMetrics.density).toInt()
        val body = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL; setPadding(dp(20),dp(16),dp(20),dp(24)) }
        fun section(title:String){body.addView(TextView(this).apply{text=title;textSize=19f;setTypeface(typeface,android.graphics.Typeface.BOLD);setPadding(0,dp(20),0,dp(6))})}
        val scroll = ScrollView(this).apply { addView(body) }
        setContentView(scroll)
        body.addView(TextView(this).apply { text = "CamRelay"; textSize = 30f;setTypeface(typeface,android.graphics.Typeface.BOLD) })
        body.addView(TextView(this).apply{text="Your phone. Your camera, mic and speaker.";textSize=15f})
        fun field(label: String, secret: Boolean = false, container:LinearLayout=body): EditText {
            container.addView(TextView(this).apply { text = label })
            return EditText(this).apply {
                isSingleLine = true
                inputType = if (secret) InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_PASSWORD else InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
                isSaveEnabled = false
                container.addView(this)
            }
        }
        section("1. Find your computer")
        body.addView(TextView(this).apply { text = "Nearby devices are unverified until securely paired." })
        body.addView(CheckBox(this).apply {
            text = "Discover computers on local network"; isChecked = true
            setOnCheckedChangeListener { _, enabled ->
                scanEnabled = enabled
                if (enabled) startDiscovery() else stopDiscovery()
            }
        })
        nearby = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL; body.addView(this) }
        section("2. Pair securely")
        advancedToggle=Button(this).apply{text="Show manual connection";body.addView(this)}
        advanced=LinearLayout(this).apply{orientation=LinearLayout.VERTICAL;visibility=android.view.View.GONE;body.addView(this)}
        advancedToggle.setOnClickListener{
            val visible=advanced.visibility!=android.view.View.VISIBLE
            advanced.visibility=if(visible)android.view.View.VISIBLE else android.view.View.GONE
            advancedToggle.text=if(visible)"Hide manual connection" else "Show manual connection"
        }
        host = field("Computer LAN IPv4 or hostname",container=advanced)
        pin = field("SHA-256 certificate pin",container=advanced)
        token = field("Pairing token",true,advanced)
        scanQr=Button(this).apply { text="Scan PC pairing QR"; setOnClickListener {
            if(!RelayService.active) IntentIntegrator(this@MainActivity).setDesiredBarcodeFormats(IntentIntegrator.QR_CODE)
                .setPrompt("Scan the QR on your CamRelay PC").setBeepEnabled(false).setOrientationLocked(false).initiateScan()
        };body.addView(this) }
        savedButton=Button(this).apply { text="Use remembered PC credentials";setOnClickListener {
            PairingStore.load(this@MainActivity)?.let { saved ->
                if(host.text.isBlank()) host.setText(saved.host)
                pin.setText(saved.pin);token.setText(saved.token)
            }
        };body.addView(this) }
        forgetButton=Button(this).apply { text="Forget saved credentials on phone";setOnClickListener {
            if(PairingStore.clear(this@MainActivity)){pin.text.clear();token.text.clear()
                Toast.makeText(this@MainActivity,"Also revoke access on PC to fully unpair.",Toast.LENGTH_LONG).show();refreshPairingButtons()}
        };body.addView(this) }
        remember=CheckBox(this).apply{text="Remember PC and reconnect after network interruptions";isChecked=true;body.addView(this)}
        section("3. Choose media")
        fun option(label: String, checked: Boolean = false) = CheckBox(this).apply { text = label; isChecked = checked; minHeight=dp(48);body.addView(this) }
        mic = option("Microphone to PC", true)
        cam = option("Camera to PC", true)
        speaker = option("PC audio to phone")
        front = option("Use front camera")
        h264 = option("Experimental hardware H.264 (requires PC decoder)")
        start = Button(this).apply { text = "Connect"; setOnClickListener { requestStart() }; body.addView(this) }
        applyModes=Button(this).apply { text="Apply modes to active connection";isEnabled=false;setOnClickListener{requestModeChange()};body.addView(this) }
        body.addView(Button(this).apply { text = "Stop streaming"; setOnClickListener { stopService(Intent(this@MainActivity, RelayService::class.java)) } })
        section("Session status")
        status = TextView(this).apply { textSize = 16f;setTypeface(typeface,android.graphics.Typeface.BOLD);body.addView(this) }
        body.addView(TextView(this).apply { text = "Streaming remains active when you leave this screen. Use the persistent notification to stop. Verify the certificate pin directly on your computer." })
    }
    private fun requestModeChange(){
        if(!RelayService.connected||RelayService.switching)return
        val mask=(if(mic.isChecked)1 else 0) or (if(cam.isChecked)2 else 0) or (if(speaker.isChecked)4 else 0)
        if(mask==0){Toast.makeText(this,"Select a mode or use Stop streaming",Toast.LENGTH_SHORT).show();return}
        val needed=mutableListOf<String>()
        if(mask and 1 != 0)needed.add(Manifest.permission.RECORD_AUDIO)
        if(mask and 2 != 0)needed.add(Manifest.permission.CAMERA)
        val missing=needed.filter{checkSelfPermission(it)!=PackageManager.PERMISSION_GRANTED}
        if(missing.isNotEmpty()){requestPermissions(missing.toTypedArray(),2);return}
        try{
            startService(Intent(this,RelayService::class.java).setAction("changeModes")
                .putExtra("modes",mask).putExtra("front",front.isChecked))
        }catch(e:Exception){Toast.makeText(this,"Unable to change modes: "+e.message,Toast.LENGTH_LONG).show()}
    }
    private fun requestStart() {
        if (RelayService.active) return
        val mask = (if (mic.isChecked) 1 else 0) or (if (cam.isChecked) 2 else 0) or (if (speaker.isChecked) 4 else 0)
        if (mask == 0 || host.text.toString().trim().isEmpty() ||
            !pin.text.toString().trim().matches(Regex("[0-9a-fA-F]{64}")) ||
            !token.text.toString().trim().matches(Regex("[0-9a-fA-F]{48}"))) {
            advanced.visibility=android.view.View.VISIBLE;advancedToggle.text="Hide manual connection"
            Toast.makeText(this,"Scan a pairing QR or enter host, pin and token; select a mode",Toast.LENGTH_LONG).show(); return
        }
        val needed = mutableListOf<String>()
        if (mic.isChecked) needed.add(Manifest.permission.RECORD_AUDIO)
        if (cam.isChecked) needed.add(Manifest.permission.CAMERA)
        if (Build.VERSION.SDK_INT >= 33) needed.add(Manifest.permission.POST_NOTIFICATIONS)
        val missing = needed.filter { checkSelfPermission(it) != PackageManager.PERMISSION_GRANTED }
        if (missing.isNotEmpty()) { requestPermissions(missing.toTypedArray(), 1); return }
        val intent = Intent(this, RelayService::class.java).apply {
            putExtra("host", host.text.toString().trim()); putExtra("pin", pin.text.toString().trim().lowercase())
            val supplied=token.text.toString().trim().lowercase()
            val verifiedPin=pin.text.toString().trim().lowercase()
            val saved=PairingStore.load(this@MainActivity)
            putExtra("token", supplied); putExtra("modes", mask); putExtra("front", front.isChecked)
            putExtra("resume",saved!=null&&saved.token==supplied&&saved.pin==verifiedPin)
            putExtra("remember",remember.isChecked)
            putExtra("h264",h264.isChecked)
        }
        try { startForegroundService(intent) }
        catch (e: Exception) { Toast.makeText(this, "Unable to start service: ${e.message}", Toast.LENGTH_LONG).show() }
    }
    @Deprecated("Uses the scanner library's Activity result interface")
    override fun onActivityResult(requestCode: Int,resultCode: Int,data: Intent?) {
        val result=IntentIntegrator.parseActivityResult(requestCode,resultCode,data)
        if(result==null){super.onActivityResult(requestCode,resultCode,data);return}
        val raw=result.contents?:return
        try {
            require(raw.length<=1024)
            val qr=JSONObject(raw)
            require(qr.getString("protocol")=="camrelay/pair/1")
            val ip=qr.getString("host")
            val parts=ip.split(".")
            require(parts.size==4&&parts.all{it.matches(Regex("[0-9]{1,3}"))&&(it.toIntOrNull()?:256) in 0..255})
            val p=qr.getString("pin");val t=qr.getString("token")
            require(p.matches(Regex("[0-9a-f]{64}"))&&t.matches(Regex("[0-9a-f]{48}")))
            AlertDialog.Builder(this).setTitle("Pair with this PC?")
                .setMessage("Only accept a QR displayed directly on your own PC. Address: "+ip)
                .setNegativeButton("Cancel",null).setPositiveButton("Use QR"){_,_->
                    host.setText(ip);pin.setText(p);token.setText(t)
                }.show()
        }catch(_:Exception){Toast.makeText(this,"Invalid CamRelay pairing QR",Toast.LENGTH_LONG).show()}
    }
    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<out String>, grantResults: IntArray) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode == 2 && grantResults.isNotEmpty() && grantResults.all { it == PackageManager.PERMISSION_GRANTED }) {
            Toast.makeText(this,"Permissions granted. Tap Apply modes.",Toast.LENGTH_SHORT).show()
        }
        if (requestCode == 1 && grantResults.isNotEmpty() && grantResults.all { it == PackageManager.PERMISSION_GRANTED }) {
            Toast.makeText(this,"Permissions granted. Tap Connect to start.",Toast.LENGTH_SHORT).show()
        }
    }
    private fun startDiscovery() {
        if (!scanEnabled || discovery != null || !::nearby.isInitialized) return
        nearby.removeAllViews()
        nearby.addView(TextView(this).apply { text = "Searching local network…" })
        val scan = LanDiscovery { devices ->
            handler.post {
                if (discovery == null || !scanEnabled || isDestroyed) return@post
                nearby.removeAllViews()
                if (devices.isEmpty()) nearby.addView(TextView(this).apply {
                    text = "No computers found. Start listening on PC, check Wi-Fi/firewall, or enter IP manually."
                })
                for (device in devices) {
                    nearby.addView(Button(this).apply {
                        text = device.name + " (" + device.host + ")" + if (device.busy) " · busy" else ""
                        isEnabled = !device.busy
                        setOnClickListener {
                            if(RelayService.active)return@setOnClickListener
                            if (host.text.toString() != device.host) { pin.text.clear(); token.text.clear() }
                            host.setText(device.host)
                            advanced.visibility=android.view.View.VISIBLE;advancedToggle.text="Hide manual connection"
                            Toast.makeText(this@MainActivity,"Scan the PC QR or enter its verified pin and token.",Toast.LENGTH_LONG).show()
                        }
                    })
                }
            }
        }
        discovery = scan
        scan.start()
    }
    private fun stopDiscovery() {
        discovery?.close()
        discovery = null
        if (::nearby.isInitialized) {
            nearby.removeAllViews()
            nearby.addView(TextView(this).apply { text = "Discovery paused. Manual IP remains available." })
        }
    }
    override fun onResume() { super.onResume(); lastActive=null;handler.post(refresh); startDiscovery() }
    override fun onPause() { stopDiscovery(); handler.removeCallbacks(refresh); super.onPause() }
}
