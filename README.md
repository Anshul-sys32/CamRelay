# CamRelay

Native Android and desktop media relay. No browser, WebView, local web server or JavaScript runtime.

**Experimental native MVP source; builds and hardware streaming are not yet verified.** Android uses Kotlin, Camera2, AudioRecord/AudioTrack and a foreground service. Desktop uses C++17 and Qt 6 Widgets/Multimedia/Network, with system-tray operation on Windows and Linux.

## Build

Desktop: install Qt 6.5+ (Widgets, Network, Multimedia), a working Qt TLS backend, CMake 3.21+ and a C++17 compiler. Use a Qt-configured shell:

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/gcc_64
cmake --build build --config Release
```

Run build/camrelay on Linux or build/Release/camrelay.exe on multi-config Windows builds (Qt DLLs and TLS backend must be available; deployment installer is pending).

Android: open android/ in Android Studio with JDK 17, Android SDK 35 and Gradle 8.9. Run the app on a physical Android 10+ device or build via `gradle -p android :app:assembleDebug`. A Gradle wrapper is not included yet.

## Pair

Generate a development RSA TLS certificate on the PC:
```sh
openssl req -x509 -newkey rsa:2048 -nodes -days 30 -keyout key.pem -out cert.pem -subj "/CN=CamRelay"
```
Keep the key private. Restrict file access. Desktop: select certificate/key and audio devices; start listening. Phone: enter the displayed LAN IP, SHA-256 certificate pin and random pairing token. Verify the pin on the PC itself, grant requested permissions and tap Connect while the Activity is visible. Allow TCP 8443 only on a trusted LAN or USB tethering network. Do not expose the server to the Internet.

## Background operation

Android streaming lives in a foreground service, not the Activity. A persistent notification opens the app or stops capture; the service holds a partial wake lock while streaming. It is not restarted silently after process death or boot. Android permission policy, thermal management and OEM battery restrictions may still interrupt capture. Desktop closing hides to the tray where available; minimize if a tray is unavailable. Tray Stop and Quit release the session. No autostart is enabled.

## System devices

* Phone mic -> selected desktop audio output. Windows: select an installed VB-CABLE CABLE Input; other applications select CABLE Output as microphone. Linux: create a virtual sink using PipeWire/PulseAudio compatibility and select its monitor as microphone in the target app. External virtual devices are not installed by CamRelay.
* Phone camera -> desktop preview and experimental Linux v4l2loopback YUYV output. Create a loopback device separately, e.g. `sudo modprobe v4l2loopback video_nr=10 card_label=CamRelay exclusive_caps=1`, ensure access, then enter /dev/video10 before listening. Windows virtual camera is not implemented.
* PC audio -> phone: explicitly enable sharing and select an audio capture device (e.g. a PipeWire sink monitor or an available Windows loopback/stereo-mix source). Native WASAPI loopback and automatic device routing are pending. No hidden capture.

All audio devices must support 48 kHz mono signed 16-bit PCM. Current camera uses JPEG frames capped at 10 fps (actual rate depends on device); camera orientation, H.264/Opus, WebRTC, congestion control, discovery and reconnect remain planned. TLS TCP is a temporary native integration transport, not a final latency solution.

See [architecture](docs/ARCHITECTURE.md), [progress](PROGRESS.md) and [protocol](docs/PROTOCOL.md).
