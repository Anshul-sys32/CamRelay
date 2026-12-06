# CamRelay progress

## Native rewrite

- [x] Remove browser prototype from main (retained in Git history)
- [x] Native Android activity, camera/mic/player and foreground service source
- [x] Native Qt Widgets receiver, TLS pairing, audio devices and tray source
- [x] Linux v4l2loopback output source
- [x] Native build configuration and protocol documentation
- [x] Android/Windows/Linux compilation verified on b47eac2 (run 47380120072)
- [x] WASAPI/identity/artifact workflow passed on 036f80d (run 47382715202)
- [x] In-session mode renegotiation source (phone Apply modes, desktop acknowledgement)
- [x] Mode-change builds passed on e442d40 (run 47384941817)
- [ ] Test all mode transitions on hardware
- [ ] Physical device streaming, screen-off, tray and long-duration testing
- [ ] Fix hardware lifecycle and latency issues discovered in tests
- [x] Native Windows WASAPI default playback loopback source
- [x] Desktop GUI local certificate generation/reuse (OpenSSL executable required)
- [x] CI portable Windows and Linux artifact staging configured
- [ ] Test native WASAPI on real hardware, endpoint changes and feedback
- [x] Optional Windows DirectShow Softcam sender source
- [ ] Verify Windows DirectShow registration and real consumer compatibility
- [ ] First-party Windows Media Foundation virtual camera
- [ ] Automatic Linux virtual device setup, resampling, robust device changes
- [ ] Native WebRTC with Opus/H.264, bounded queues and adaptive transport
- [x] Native two-way LAN discovery using UDP broadcast/unicast; manual IP fallback
- [ ] Physical LAN discovery tests (Wi-Fi, tray, network changes, firewall, USB tethering)
- [x] QR pairing, remembered credential, revocation UI, bounded same-IP reconnect source
- [ ] Physical pairing, reconnect, revocation and screen-off tests
- [ ] Background discovery for changed-IP reconnect and installers

Status: source implementation, not a tested production application. The temporary transport uses TLS TCP/JPEG/PCM rather than WebRTC. Background service and tray are implemented in source but OS behavior is not yet tested.

Previous native commit 5e1bbd8: Windows and Linux build jobs passed; Android failed at SDK setup (obsolete `tools` package), before compilation. Updated workflow uses the runner's preinstalled Android SDK; new build results pending.

Discovery commit e39e5ad: Windows/Linux builds passed; Android failed before compilation because sdkmanager was not on PATH. Workflow now resolves the installed SDK directly and skips package installation when already present. New build results pending.

Pairing and UI commit b47eac2: all three jobs succeeded in run 47380120072. New sprint adds WASAPI capture, persistent local certificate setup and desktop artifacts; hardware and clean-machine validation are pending. Next: Windows Media Foundation virtual camera (requires actual COM media source and registration), codec transport migration, live mode switching, signed installer/AppImage.

Mode-change sprint: Android requests changes from the visible Activity, updates required foreground types, invalidates old capture generations, and renegotiates mode mask over the existing TLS socket. Desktop restarts selected media resources and acknowledges. This is not gapless; incompatible devices or camera release timeout stop the session. Physical tests pending.

- [x] Bounded Android media queue with latest-frame replacement, audio priority and connection/generation guards; unit tests authored.
- [ ] Native Opus/H.264/WebRTC migration remains open; this commit does not change codecs.

- [x] Native UI organization: desktop tabs; Android progressive manual pairing and day/night theme.
- [x] Windows unsigned per-user Inno Setup and experimental Linux AppImage build definitions.
- [ ] Confirm package generation and clean-machine installation; signing and older Linux compatibility remain open.

- [x] Native Opus encoder/decoder source, Android JNI, desktop capability flag and codec roundtrip tests.
- [ ] Verify Opus CI and real microphone/speaker audio; native H.264 and WebRTC remain open.

DirectShow integration commit 9cb2e7e: all three builds passed (47385889745). Queue commit ffde66f: all builds including Android queue tests passed (47386110429). UI/package commit 95c5d9e Android passed; desktop compile exposed incorrect Qt enum, corrected here. Added expiring fresh tokens (120-second rotation while idle), immediate invalidation after authentication, and absolute unauthenticated connection timeout. Latest combined build pending.

- [x] Experimental Android hardware MediaCodec H.264 and desktop OpenH264 decoder integration source, IDR-aware bounded queue and Annex B tests.
- [ ] Confirm new codec builds, hardware bitstreams, frame rotation, decode recovery, license review; WebRTC migration remains open.

## Native interface and QR scanner redesign (2026-12-06)

- Desktop dashboard/sidebar, media states, preview and persistent light/dark theme implemented in 7f0e193; Windows/Linux CI jobs passed (47622705435).
- Android dashboard, media switches, separate settings, fixed connection controls and native Camera2 QR scanner implemented in 5de7dd2. Removed old ZXing CaptureActivity dependency; retained ZXing core for decoding. Scanner permissions, camera errors and manual fallback handled. Original reported scanner crash has no Logcat trace; root cause and physical-device fix not yet verified.
- CI JDK override in cdce25a preserves local Gradle settings from 336824e. Combined build and physical-device tests pending.
