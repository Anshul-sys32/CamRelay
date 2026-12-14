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
import android.content.res.Configuration
import android.content.res.ColorStateList
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.StateListDrawable
import android.view.View
import android.view.Gravity
import android.view.WindowInsets
import android.text.TextWatcher
import android.text.Editable
import org.json.JSONObject

class MainActivity : Activity() {
    private lateinit var host: EditText
    private lateinit var pin: EditText
    private lateinit var token: EditText
    private lateinit var mic: Switch
    private lateinit var cam: Switch
    private lateinit var speaker: Switch
    private lateinit var front: Switch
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
    private lateinit var stopButton:Button
    private lateinit var connectionChip:TextView
    private lateinit var target:TextView
    private lateinit var homePage:ScrollView
    private lateinit var settingsPage:ScrollView
    private lateinit var navigation:Button
    private lateinit var footer:LinearLayout
    private lateinit var headerTitle:TextView
    private var inSettings=false
    private val qrRequest=31
    private lateinit var h264: Switch
    private lateinit var highRate: Switch
    private lateinit var updateStatus:TextView
    private lateinit var checkUpdate:Button
    private lateinit var applyUpdate:Button
    private var updateBusy=false
    private var updateRelease:ReleaseUpdater.Release?=null
    private var updateReady=false
    private val installedVersion:String get()=packageManager.getPackageInfo(packageName,0).versionName?:"0.0.0"
    private fun updateUi(text:String){
        if(isFinishing||isDestroyed)return
        updateStatus.text=text
        checkUpdate.isEnabled=!updateBusy
        applyUpdate.isEnabled=!updateBusy&&!RelayService.active&&(updateRelease!=null||updateReady)
        applyUpdate.text=if(updateReady)"Install update" else "Download update"
    }
    private fun runUpdateWork(task:()->Unit){
        Thread({
            try{task()}catch(e:Exception){runOnUiThread{
                updateBusy=false;updateReady=false;updateUi(e.message?:"Update failed")
            }}
        },"CamRelay-update").start()
    }
    private fun checkForUpdate(){
        if(updateBusy)return
        updateBusy=true;updateReady=false;updateRelease=null;updateUi("Checking GitHub releases…")
        val current=installedVersion
        runUpdateWork{
            val release=ReleaseUpdater.check(current)
            runOnUiThread{
                updateBusy=false;updateRelease=release
                updateUi(if(release==null)"You're up to date." else "Update available: "+release.tag+" (experimental release)")
            }
        }
    }
    private fun downloadOrInstallUpdate(){
        if(updateBusy||RelayService.active)return
        if(updateReady){
            try{
                val launched=ReleaseUpdater.install(this)
                updateUi(if(launched)"Confirm installation in Android. Reopen CamRelay after updating." else "Allow installs from CamRelay, return here, then tap Install update.")
            }catch(e:Exception){updateUi(e.message?:"Unable to open Android installer")}
            return
        }
        val release=updateRelease?:return
        updateBusy=true;updateUi("Downloading "+release.tag+"…")
        runUpdateWork{
            ReleaseUpdater.download(this,release){percent->runOnUiThread{updateUi("Downloading "+release.tag+" · "+percent+"%")}}
            runOnUiThread{
                updateBusy=false;updateReady=true;updateUi("APK verified. Tap Install update to open Android's installer.")
            }
        }
    }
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
            start.visibility=if(active)View.GONE else View.VISIBLE
            applyModes.visibility=if(active)View.VISIBLE else View.GONE
            stopButton.visibility=if(active)View.VISIBLE else View.GONE
            val connected=RelayService.connected
            val label=if(connected)"Connected" else if(active)"Connecting" else "Offline"
            if(connectionChip.text.toString()!=label){
                connectionChip.text=label
                connectionChip.setTextColor(if(connected)accent else muted)
                connectionChip.background=round(if(connected)accentSurface else surfaceAlt,12)
            }
            updateTarget()
            scanQr.isEnabled = !active
            h264.isEnabled=!active
            highRate.isEnabled=!active&&h264.isChecked
            if(::applyUpdate.isInitialized)applyUpdate.isEnabled=!updateBusy&&!active&&(updateRelease!=null||updateReady)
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
    private val night get()=(resources.configuration.uiMode and Configuration.UI_MODE_NIGHT_MASK)==Configuration.UI_MODE_NIGHT_YES
    private fun color(light:String,dark:String)=Color.parseColor(if(night)dark else light)
    private val pageColor get()=color("#F2F5F8","#101419")
    private val surface get()=color("#FFFFFF","#171D25")
    private val surfaceAlt get()=color("#E8EEF4","#222C37")
    private val ink get()=color("#172535","#EAF0F7")
    private val muted get()=color("#536477","#A0AEC0")
    private val line get()=color("#D8E1E9","#303B49")
    private val accent get()=color("#087F73","#91E4D1")
    private val accentSurface get()=color("#E0F3EE","#1D3734")
    private val accentInk get()=color("#FFFFFF","#102B25")
    private val danger get()=color("#A62336","#FFA8A8")
    private fun dp(n:Int)=(n*resources.displayMetrics.density+.5f).toInt()
    private fun round(fill:Int,radius:Int=16,border:Int?=null)=GradientDrawable().apply{
        setColor(fill);cornerRadius=dp(radius).toFloat();if(border!=null)setStroke(dp(1),border)
    }
    private fun vertical()=LinearLayout(this).apply{orientation=LinearLayout.VERTICAL}
    private fun horizontal()=LinearLayout(this).apply{orientation=LinearLayout.HORIZONTAL;gravity=Gravity.CENTER_VERTICAL}
    private fun LinearLayout.addBlock(view:View,top:Int=0){
        addView(view,LinearLayout.LayoutParams(-1,-2).apply{topMargin=dp(top)})
    }
    private fun label(value:String,size:Float=14f,strong:Boolean=false,tone:Int=ink)=TextView(this).apply{
        text=value;textSize=size;setTextColor(tone);includeFontPadding=false
        if(strong)typeface=Typeface.create("sans-serif-medium",Typeface.NORMAL)
        setLineSpacing(dp(2).toFloat(),1f)
    }
    private fun actionButton(name:String,kind:String="secondary",action:()->Unit)=Button(this).apply{
        text=name;isAllCaps=false;textSize=14f;typeface=Typeface.create("sans-serif-medium",Typeface.NORMAL)
        minHeight=dp(48);minimumHeight=dp(48);minWidth=0;minimumWidth=0
        stateListAnimator=null;backgroundTintList=null
        val fill=if(kind=="primary")accent else surfaceAlt
        val fg=when(kind){"primary"->accentInk;"danger"->danger;else->ink}
        background=StateListDrawable().apply{
            addState(intArrayOf(-android.R.attr.state_enabled),round(pageColor,12,line))
            addState(intArrayOf(android.R.attr.state_pressed),round(if(kind=="primary")accent else accentSurface,12,accent))
            addState(intArrayOf(),round(fill,12,if(kind=="primary")null else line))
        }
        setTextColor(ColorStateList(arrayOf(intArrayOf(-android.R.attr.state_enabled),intArrayOf()),intArrayOf(muted,fg)))
        setPadding(dp(13),dp(9),dp(13),dp(9));setOnClickListener{action()}
    }
    private fun card(parent:LinearLayout,top:Int=12)=vertical().apply{
        setPadding(dp(16),dp(16),dp(16),dp(16));background=round(surface,17,line);parent.addBlock(this,top)
    }
    private fun section(parent:LinearLayout,title:String,subtitle:String?=null){
        parent.addBlock(label(title,19f,true),22)
        if(subtitle!=null)parent.addBlock(label(subtitle,13f,false,muted),6)
    }
    private fun switchControl(title:String,checked:Boolean)=Switch(this).apply{
        text=title;isChecked=checked;setTextColor(ink);textSize=15f;showText=false
        minHeight=dp(48);switchPadding=dp(12)
        thumbTintList=ColorStateList(arrayOf(intArrayOf(-android.R.attr.state_enabled),intArrayOf(android.R.attr.state_checked),intArrayOf()),intArrayOf(muted,accent,muted))
        trackTintList=ColorStateList(arrayOf(intArrayOf(android.R.attr.state_checked),intArrayOf()),intArrayOf(accentSurface,surfaceAlt))
    }
    private fun mode(parent:LinearLayout,title:String,description:String,checked:Boolean):Switch{
        val panel=card(parent,8)
        val row=horizontal();panel.addBlock(row)
        val details=vertical();row.addView(details,LinearLayout.LayoutParams(0,-2,1f))
        details.addBlock(label(title,17f,true));details.addBlock(label(description,13f,false,muted),5)
        val control=switchControl("",checked).apply{contentDescription=title}
        row.addView(control,LinearLayout.LayoutParams(-2,-2))
        fun highlight(){panel.background=round(surface,17,if(control.isChecked)accent else line)}
        highlight();control.setOnCheckedChangeListener{_,_->highlight()}
        row.setOnClickListener{if(control.isEnabled)control.toggle()}
        return control
    }
    private fun showSettings(show:Boolean){
        inSettings=show
        homePage.visibility=if(show)View.GONE else View.VISIBLE
        settingsPage.visibility=if(show)View.VISIBLE else View.GONE
        footer.visibility=if(show)View.GONE else View.VISIBLE
        navigation.text=if(show)"Back" else "Settings"
        headerTitle.text=if(show)"Settings" else "CamRelay"
    }
    private fun openManual(){
        showSettings(true);advanced.visibility=View.VISIBLE;advancedToggle.text="Hide manual connection"
        settingsPage.post{settingsPage.fullScroll(View.FOCUS_DOWN)}
    }
    private fun updateTarget(){
        val address=host.text.toString().trim()
        val ready=address.isNotBlank()&&pin.text.toString().trim().matches(Regex("[0-9a-fA-F]{64}"))&&token.text.toString().trim().matches(Regex("[0-9a-fA-F]{48}"))
        val value=when{RelayService.connected->"Secure session active";address.isBlank()->"No computer selected";ready->"$address · ready to connect";else->"$address · pairing required"}
        if(target.text.toString()!=value)target.text=value
    }
    @Suppress("DEPRECATION")
    private fun launchScanner(){
        if(RelayService.active)return
        try{startActivityForResult(Intent(this,QrScannerActivity::class.java),qrRequest)}
        catch(e:Exception){Toast.makeText(this,"Scanner unavailable. Use manual pairing.",Toast.LENGTH_LONG).show();openManual()}
    }
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val root=vertical().apply{setBackgroundColor(pageColor)}
        if(Build.VERSION.SDK_INT>=30){
            window.setDecorFitsSystemWindows(false)
            root.setOnApplyWindowInsetsListener{v,insets->
                val bars=insets.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout())
                val keyboard=insets.getInsets(WindowInsets.Type.ime())
                v.setPadding(bars.left,bars.top,bars.right,maxOf(bars.bottom,keyboard.bottom));insets
            }
        }
        setContentView(root)
        val header=horizontal().apply{setPadding(dp(20),dp(14),dp(20),dp(12))}
        val brand=vertical();headerTitle=label("CamRelay",27f,true);brand.addBlock(headerTitle)
        brand.addBlock(label("LOCAL MEDIA RELAY",11f,true,muted),4)
        header.addView(brand,LinearLayout.LayoutParams(0,-2,1f))
        navigation=actionButton("Settings"){showSettings(!inSettings)}
        header.addView(navigation,LinearLayout.LayoutParams(-2,-2));root.addBlock(header)
        val pageHost=FrameLayout(this);root.addView(pageHost,LinearLayout.LayoutParams(-1,0,1f))
        fun page():Pair<ScrollView,LinearLayout>{
            val body=vertical().apply{setPadding(dp(20),0,dp(20),dp(20))}
            val scroll=ScrollView(this).apply{isFillViewport=true;clipToPadding=false;addView(body)}
            pageHost.addView(scroll,FrameLayout.LayoutParams(-1,-1));return scroll to body
        }
        val (home,body)=page();homePage=home
        val (settings,preferences)=page();settingsPage=settings
        val connection=card(body,0)
        val top=horizontal();top.addView(label("Connection",19f,true),LinearLayout.LayoutParams(0,-2,1f))
        connectionChip=label("Offline",12f,true,muted).apply{setPadding(dp(11),dp(7),dp(11),dp(7));background=round(surfaceAlt,12)}
        top.addView(connectionChip);connection.addBlock(top)
        target=label("No computer selected",15f,true);connection.addBlock(target,14)
        status=label("Stopped",13f,false,muted);connection.addBlock(status,6)
        scanQr=actionButton("Scan pairing QR","primary"){launchScanner()};connection.addBlock(scanQr,16)
        savedButton=actionButton("Use remembered PC"){
            PairingStore.load(this)?.let{saved->
                if(host.text.isBlank())host.setText(saved.host)
                pin.setText(saved.pin);token.setText(saved.token);updateTarget()
            }
        };connection.addBlock(savedButton,8)
        section(body,"Media modes","Choose the features you want to relay.")
        mic=mode(body,"Microphone","Phone → computer",true)
        cam=mode(body,"Camera","Phone → computer",true)
        speaker=mode(body,"Speaker","Computer → phone",false)
        val cameraOptions=card(body,8)
        front=switchControl("Use front camera",false);cameraOptions.addBlock(front)
        section(body,"Nearby computers","Devices on your network · unverified")
        nearby=vertical();body.addBlock(nearby,8)
        body.addBlock(label("Streaming can continue when you leave the app. Stop from the notification at any time.",12f,false,muted),16)

        section(preferences,"Connection preferences")
        val connectionPrefs=card(preferences)
        val discover=switchControl("Local device discovery",true)
        discover.setOnCheckedChangeListener{_,enabled->scanEnabled=enabled;if(enabled)startDiscovery()else stopDiscovery()}
        connectionPrefs.addBlock(discover)
        remember=CheckBox(this).apply{text="Remember PC and reconnect";textSize=15f;setTextColor(ink);isChecked=true;buttonTintList=ColorStateList.valueOf(accent);minHeight=dp(48)}
        connectionPrefs.addBlock(remember,4)
        forgetButton=actionButton("Forget remembered PC","danger"){
            if(PairingStore.clear(this)){pin.text.clear();token.text.clear()
                Toast.makeText(this,"Also revoke access on PC to fully unpair.",Toast.LENGTH_LONG).show();refreshPairingButtons();updateTarget()}
        };connectionPrefs.addBlock(forgetButton,8)
        section(preferences,"Video")
        val video=card(preferences)
        h264=switchControl("Experimental hardware H.264",false);video.addBlock(h264)
        video.addBlock(label("Requires a compatible hardware encoder and PC decoder. Leave off for JPEG.",13f,false,muted),6)
        highRate=switchControl("1080p / 60 FPS (experimental)",false).apply{isEnabled=false}
        video.addBlock(highRate,6)
        video.addBlock(label("Requires hardware H.264, a camera supporting fixed 60 FPS at 1080p, and the matching Windows camera mode. Unsupported hardware reports an error instead of silently lowering quality.",13f,false,muted),6)
        h264.setOnCheckedChangeListener{_,enabled->if(!enabled)highRate.isChecked=false;highRate.isEnabled=enabled&&!RelayService.active}
        section(preferences,"Advanced connection","Manual pairing if QR scanning or discovery fails.")
        val manual=card(preferences)
        advancedToggle=actionButton("Show manual connection"){
            val visible=advanced.visibility!=View.VISIBLE
            advanced.visibility=if(visible)View.VISIBLE else View.GONE
            advancedToggle.text=if(visible)"Hide manual connection"else "Show manual connection"
        };manual.addBlock(advancedToggle)
        advanced=vertical().apply{visibility=View.GONE};manual.addBlock(advanced,8)
        fun field(title:String,secret:Boolean=false):EditText{
            advanced.addBlock(label(title,13f,true,muted),12)
            return EditText(this).apply{
                isSingleLine=true;textSize=14f;setTextColor(ink);setHintTextColor(muted)
                inputType=if(secret)InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_PASSWORD else InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
                isSaveEnabled=false;backgroundTintList=null;background=round(pageColor,10,line)
                minHeight=dp(48);setPadding(dp(12),dp(10),dp(12),dp(10));advanced.addBlock(this,6)
            }
        }
        host=field("Computer IP address or hostname");pin=field("SHA-256 certificate pin");token=field("Pairing token",true)
        manual.addBlock(label("Verify the fingerprint directly on your computer. Never share pairing secrets.",12f,false,muted),12)
        val watcher=object:TextWatcher{
            override fun beforeTextChanged(s:CharSequence?,start:Int,count:Int,after:Int){}
            override fun onTextChanged(s:CharSequence?,start:Int,before:Int,count:Int){updateTarget()}
            override fun afterTextChanged(s:Editable?){}
        }
        listOf(host,pin,token).forEach{it.addTextChangedListener(watcher)}
        section(preferences,"About & Updates")
        val about=card(preferences)
        about.addBlock(label("CamRelay "+installedVersion,17f,true))
        about.addBlock(label("Developed by Anshul Chauhan",13f,false,muted),6)
        updateStatus=label("Check for a newer release.",13f,false,muted)
        about.addBlock(updateStatus,8)
        checkUpdate=actionButton("Check for updates"){checkForUpdate()};about.addBlock(checkUpdate,8)
        applyUpdate=actionButton("Download update"){downloadOrInstallUpdate()}.apply{isEnabled=false}
        about.addBlock(applyUpdate,8)
        runCatching{ReleaseUpdater.cleanup(this)}
        about.addBlock(actionButton("GitHub · Anshul-sys32"){ try { startActivity(Intent(Intent.ACTION_VIEW, android.net.Uri.parse("https://github.com/Anshul-sys32"))) }
                catch (_: android.content.ActivityNotFoundException) { Toast.makeText(this, "GitHub: https://github.com/Anshul-sys32", Toast.LENGTH_LONG).show() } },10)
        about.addBlock(actionButton("Buy me a coffee"){ try { startActivity(Intent(Intent.ACTION_VIEW, android.net.Uri.parse("https://support.anshulchauhan405405.workers.dev/"))) }
                catch (_: android.content.ActivityNotFoundException) { Toast.makeText(this, "Support: https://support.anshulchauhan405405.workers.dev/", Toast.LENGTH_LONG).show() } },10)
        footer=horizontal().apply{setPadding(dp(20),dp(10),dp(20),dp(14));setBackgroundColor(pageColor)}
        start=actionButton("Connect","primary"){requestStart()}
        applyModes=actionButton("Apply modes","primary"){requestModeChange()}.apply{visibility=View.GONE;isEnabled=false}
        stopButton=actionButton("Stop","danger"){stopService(Intent(this,RelayService::class.java))}.apply{visibility=View.GONE}
        footer.addView(start,LinearLayout.LayoutParams(0,-2,1f))
        footer.addView(applyModes,LinearLayout.LayoutParams(0,-2,1f))
        footer.addView(stopButton,LinearLayout.LayoutParams(-2,-2).apply{leftMargin=dp(8)})
        root.addBlock(footer)
        showSettings(false);updateTarget();refreshPairingButtons();root.requestApplyInsets()
    }
    @Deprecated("Native back navigation returns from settings to overview")
    override fun onBackPressed(){if(inSettings)showSettings(false)else super.onBackPressed()}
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
            openManual()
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
            putExtra("highRate",h264.isChecked&&highRate.isChecked)
        }
        try { startForegroundService(intent) }
        catch (e: Exception) { Toast.makeText(this, "Unable to start service: ${e.message}", Toast.LENGTH_LONG).show() }
    }
    @Deprecated("Native QR activity returns a result")
    override fun onActivityResult(requestCode:Int,resultCode:Int,data:Intent?){
        super.onActivityResult(requestCode,resultCode,data)
        if(requestCode!=qrRequest)return
        if(resultCode!=RESULT_OK){openManual();return}
        val raw=data?.getStringExtra("qr")?:return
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
                    host.setText(ip);pin.setText(p);token.setText(t);showSettings(false);updateTarget()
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
        nearby.addBlock(label("Searching local network…",14f,false,muted),6)
        val scan = LanDiscovery { devices ->
            handler.post {
                if (discovery == null || !scanEnabled || isDestroyed) return@post
                nearby.removeAllViews()
                if(devices.isEmpty())card(nearby,0).addBlock(label("No computers found yet. Start listening on your PC or use manual pairing in Settings.",13f,false,muted))
                for (device in devices) {
                    val panel=card(nearby,8)
                    val row=horizontal();panel.addBlock(row)
                    val details=vertical();row.addView(details,LinearLayout.LayoutParams(0,-2,1f))
                    details.addBlock(label(device.name,15f,true))
                    details.addBlock(label(device.host+(if(device.busy)" · Busy"else " · Available"),12f,false,muted),4)
                    row.addView(actionButton("Select"){
                        if(!RelayService.active){
                            if(host.text.toString()!=device.host){pin.text.clear();token.text.clear()}
                            host.setText(device.host);updateTarget()
                            Toast.makeText(this,"Scan the PC QR or use remembered credentials.",Toast.LENGTH_SHORT).show()
                        }
                    }.apply{isEnabled=!device.busy&&!RelayService.active},LinearLayout.LayoutParams(-2,-2))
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
            nearby.addBlock(label("Discovery paused. Manual pairing is available in Settings.",13f,false,muted),6)
        }
    }
    override fun onResume() { super.onResume(); lastActive=null;handler.post(refresh); startDiscovery() }
    override fun onPause() { stopDiscovery(); handler.removeCallbacks(refresh); super.onPause() }
}
