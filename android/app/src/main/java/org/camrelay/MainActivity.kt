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
    private val handler = Handler(Looper.getMainLooper())
    private val refresh = object : Runnable {
        override fun run() {
            status.text = RelayService.status
            start.isEnabled = !RelayService.active
            handler.postDelayed(this, 500)
        }
    }
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val body = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL; setPadding(32,32,32,32) }
        val scroll = ScrollView(this).apply { addView(body) }
        setContentView(scroll)
        body.addView(TextView(this).apply { text = "CamRelay"; textSize = 30f })
        fun field(label: String, secret: Boolean = false): EditText {
            body.addView(TextView(this).apply { text = label })
            return EditText(this).apply {
                isSingleLine = true
                inputType = if (secret) InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_PASSWORD else InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
                isSaveEnabled = false
                body.addView(this)
            }
        }
        host = field("Computer LAN IPv4 or hostname")
        pin = field("SHA-256 certificate pin")
        token = field("Pairing token", true)
        fun option(label: String, checked: Boolean = false) = CheckBox(this).apply { text = label; isChecked = checked; body.addView(this) }
        mic = option("Microphone to PC", true)
        cam = option("Camera to PC", true)
        speaker = option("PC audio to phone")
        front = option("Use front camera")
        start = Button(this).apply { text = "Connect"; setOnClickListener { requestStart() }; body.addView(this) }
        body.addView(Button(this).apply { text = "Stop streaming"; setOnClickListener { stopService(Intent(this@MainActivity, RelayService::class.java)) } })
        status = TextView(this).apply { textSize = 16f; body.addView(this) }
        body.addView(TextView(this).apply { text = "Streaming remains active when you leave this screen. Use the persistent notification to stop. Verify the certificate pin directly on your computer." })
    }
    private fun requestStart() {
        if (RelayService.active) return
        val mask = (if (mic.isChecked) 1 else 0) or (if (cam.isChecked) 2 else 0) or (if (speaker.isChecked) 4 else 0)
        if (mask == 0 || host.text.toString().trim().isEmpty() ||
            !pin.text.toString().trim().matches(Regex("[0-9a-fA-F]{64}")) ||
            !token.text.toString().trim().matches(Regex("[0-9a-fA-F]{48}"))) {
            Toast.makeText(this,"Enter host, pin, token and select a mode",Toast.LENGTH_LONG).show(); return
        }
        val needed = mutableListOf<String>()
        if (mic.isChecked) needed.add(Manifest.permission.RECORD_AUDIO)
        if (cam.isChecked) needed.add(Manifest.permission.CAMERA)
        if (Build.VERSION.SDK_INT >= 33) needed.add(Manifest.permission.POST_NOTIFICATIONS)
        val missing = needed.filter { checkSelfPermission(it) != PackageManager.PERMISSION_GRANTED }
        if (missing.isNotEmpty()) { requestPermissions(missing.toTypedArray(), 1); return }
        val intent = Intent(this, RelayService::class.java).apply {
            putExtra("host", host.text.toString().trim()); putExtra("pin", pin.text.toString().trim().lowercase())
            putExtra("token", token.text.toString().trim().lowercase()); putExtra("modes", mask); putExtra("front", front.isChecked)
        }
        try { startForegroundService(intent) }
        catch (e: Exception) { Toast.makeText(this, "Unable to start service: ${e.message}", Toast.LENGTH_LONG).show() }
    }
    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<out String>, grantResults: IntArray) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode == 1 && grantResults.isNotEmpty() && grantResults.all { it == PackageManager.PERMISSION_GRANTED }) {
            Toast.makeText(this,"Permissions granted. Tap Connect to start.",Toast.LENGTH_SHORT).show()
        }
    }
    override fun onResume() { super.onResume(); handler.post(refresh) }
    override fun onPause() { handler.removeCallbacks(refresh); super.onPause() }
}
