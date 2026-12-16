# CamRelay

[![License: Proprietary](https://img.shields.io/badge/License-Proprietary-lightgrey.svg)](LICENSE)

Native Android and desktop media relay. No browser, WebView, local web server or JavaScript runtime.

**Experimental native MVP. Earlier Android, Windows and Linux builds passed; new changes and hardware streaming require validation.** Android uses Kotlin, Camera2, AudioRecord/AudioTrack and a foreground service. Desktop uses C++17 and Qt 6 Widgets/Multimedia/Network, with system-tray operation on Windows and Linux.


## Quick install — Linux

Run as your regular desktop user, not root. Inspect [install.sh](install.sh) before execution.

```bash
curl -fL https://raw.githubusercontent.com/Anshul-sys32/CamRelay/main/install.sh -o camrelay-install.sh && bash camrelay-install.sh --persist-camera
```

The installer detects the distribution, running kernel, existing v4l2loopback module and matching kernel development files. It installs missing dependencies, builds a fresh checkout, runs the codec tests and installs the executable in `~/.local/bin/camrelay`, with an application-menu launcher and icon. It does not modify your existing clone or perform a full system upgrade.

| Distribution family | Virtual webcam strategy |
| --- | --- |
| Arch, Garuda, EndeavourOS, Manjaro | Existing module, or DKMS with the running kernel's package-base headers (standard, LTS, Zen, hardened, distro-specific variants) |
| Debian, Ubuntu, Mint, Pop!_OS | Existing module, or DKMS with exact `linux-headers-$(uname -r)` |
| Fedora and compatible mutable systems | Existing module, or akmods with exact kernel-devel; configured RPM Fusion packages may be required |
| openSUSE | Existing module, or available kernel-flavor-specific KMP |
| Other/custom/immutable distributions | Use preinstalled build tools, Qt and a compatible preinstalled loopback module; no automated package changes |

An existing compatible module does not require headers. If headers do not match the booted kernel, the installer stops before requesting package changes. Custom kernels need a correctly prepared matching build tree; no script can guarantee support for every kernel or ABI. Secure Boot may require signing/enrolling the module using your distribution's procedure. The installer never disables Secure Boot, adds external repositories or unloads existing webcam drivers.

### Installation modes

```bash
# Read-only diagnostics and package plan
bash camrelay-install.sh --check
# Webcam setup only, including recreation at boot on systemd
bash camrelay-install.sh --camera-only --persist-camera
# Desktop app only; no kernel modules or headers required
bash camrelay-install.sh --desktop-only
```

Omit `--persist-camera` to create the webcam for the current boot only. Persistence requires systemd and an on-disk compatible module. Older loopback versions can use initial modprobe parameters; if already loaded, dynamic creation requires compatible v4l2loopback utilities. No devices are removed or reconfigured. If a previous version of the boot service/helper exists and differs, the installer refuses to overwrite it; inspect and migrate those files manually. To disable the boot service later, use `sudo systemctl disable --now camrelay-camera.service`; this does not remove an active camera.

CamRelay requires Qt 6.5+ (Widgets, Network, Multimedia), CMake 3.21+ and C++17. Some otherwise supported distributions ship an older Qt (including Ubuntu 24.04's stock Qt 6.4). Set the environment variable `CMAKE_PREFIX_PATH` to a compatible preinstalled Qt SDK before invoking the script, or use camera-only mode with an existing application. Packages are resolved using your configured repositories, without automatically refreshing package databases; if dependencies conflict, use your distribution's supported update procedure. Already installed packages are not explicitly requested for upgrade, though package managers may update dependencies needed for new packages.

Create/use a local certificate, then confirm the automatically detected CamRelay webcam in Media devices. Click Detect CamRelay webcam if an earlier saved path is stale. Enable the camera on Android and connect before refreshing the browser camera list. Access permissions are reported but group memberships are not changed automatically. No firewall rules, capture autostart, audio-server replacements or Android SDK are installed. Android installation remains separate.

**Validation:** shell checks and read-only diagnostics are covered by CI; physical installation and kernel/module compatibility across all listed distributions remain unverified.

## Build

Desktop: install Qt 6.5+ (Widgets, Network, Multimedia), a working Qt TLS backend, CMake 3.21+ and a C++17 compiler. Use a Qt-configured shell:

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/gcc_64
cmake --build build --config Release
```

Run build/camrelay on Linux or build/Release/camrelay.exe on multi-config Windows builds (Qt DLLs and TLS backend must be available; Windows setup requires administrator approval to register the system-wide camera).

Android: open android/ in Android Studio with JDK 17, Android SDK 35 and Gradle 8.9. Run the app on a physical Android 10+ device or build via `gradle -p android :app:assembleDebug`. A Gradle wrapper is not included yet.

## Pair

Click **Create / use local certificate** on the desktop (uses the bundled OpenSSL in Windows installer/portable builds; Linux and developer builds require OpenSSL on PATH). The app generates a local RSA identity in its per-user application-data directory and reuses it on future launches. Existing keys are not overwritten. Alternatively generate a development RSA TLS certificate manually:
```sh
openssl req -x509 -newkey rsa:2048 -nodes -days 30 -keyout key.pem -out cert.pem -subj "/CN=CamRelay"
```
Keep the key private. Restrict file access. Desktop: select certificate/key and audio devices; start listening. Phone: nearby listening computers appear automatically. Tap one to fill its IP, or enter the address manually. Enter the SHA-256 certificate pin and random pairing token displayed by the PC. Verify the pin on the PC itself, grant requested permissions and tap Connect while the Activity is visible. Allow TCP 8443 and UDP 8444 only on a trusted LAN or USB tethering network. Do not expose the server to the Internet.

## Background operation

Android streaming lives in a foreground service, not the Activity. A persistent notification opens the app or stops capture; the service holds a partial wake lock while streaming. It is not restarted silently after process death or boot. Android permission policy, thermal management and OEM battery restrictions may still interrupt capture. Desktop closing hides to the tray where available; minimize if a tray is unavailable. Tray Stop and Quit release the session. No autostart is enabled.

## System devices

* Phone mic -> selected desktop audio output. Windows: select an installed VB-CABLE CABLE Input; other applications select CABLE Output as microphone. Linux: create a virtual sink using PipeWire/PulseAudio compatibility and select its monitor as microphone in the target app. External virtual devices are not installed by CamRelay.
* Phone camera -> desktop preview and experimental Linux v4l2loopback YUYV output. Create a loopback device separately, e.g. `sudo modprobe v4l2loopback video_nr=10 card_label=CamRelay exclusive_caps=1`, ensure access, then enter /dev/video10 before listening. Windows setup bundles and registers **CamRelay Virtual Camera**, an x64 DirectShow filter with independent CLSID and shared memory based on MIT-licensed Softcam. Choose 480p, 720p or 1080p at nominal 30 FPS before listening; JPEG still supplies at most 10 FPS. Output is black without a phone and resumes when it reconnects. Open or reopen the receiving application after starting the listener, especially when using a non-default resolution. Preview-only mode remains available. Native Windows 11 Media Foundation registration, 32-bit clients, 60 FPS and physical multi-client streaming are pending.
* PC audio -> phone: explicitly enable sharing and select an audio capture device (e.g. a PipeWire sink monitor or an available Windows loopback/stereo-mix source). Windows offers native WASAPI loopback of the default multimedia playback endpoint; no Stereo Mix required. Enable PC audio sharing and leave Capture default Windows playback checked. For simultaneous mic and speaker, select a separate virtual mic output (VB-CABLE) to avoid direct feedback. The Windows audio engine is requested to convert to 48 kHz mono PCM; unsupported endpoints report an error. Default-device changes and protected audio may interrupt or prevent capture; automatic routing is pending. No hidden capture.

All audio devices must support 48 kHz mono signed 16-bit PCM. Current camera uses JPEG frames capped at 10 fps (actual rate depends on device); camera orientation, H.264/Opus, WebRTC, congestion control remain planned. TLS TCP is a temporary native integration transport, not a final latency solution.

See [architecture](docs/ARCHITECTURE.md), [progress](PROGRESS.md) and [protocol](docs/PROTOCOL.md).

## LAN discovery

Open the Android app and start listening on the PC. The phone sends IPv4 UDP discovery probes every three seconds; desktop replies with its hostname and availability and displays recent phone models/IPs. Entries expire after 12 seconds. Desktop discovery continues in the tray while listening; Android scans only while its UI is visible, and streaming continues separately in its foreground service. Discovery can be disabled on Android. Device names and IPs are unverified; the certificate pin and token are never advertised. No cloud or Internet service is used. Wi-Fi client isolation, firewall rules, VPNs or different subnets may block broadcasts; manual IP is the fallback. This is a small native UDP protocol, not mDNS/DNS-SD. QR and remembered pairing are available; see below.

## QR pairing and reconnect

With the PC listening, click Show pairing QR, select the LAN IP and scan from CamRelay on Android. Only scan a QR displayed directly on your own PC; it contains a pairing secret. Select modes and connect. Manual pin/token entry is still available. The QR display closes after 60 seconds. Fresh pairing tokens rotate every 120 seconds while idle, on a new QR request and immediately after authentication. The listener stop invalidates all temporary tokens. The PC can allow remembering one phone; a new remembered phone replaces it. Android encrypts the separate credential using Android Keystore-backed AES-GCM; PC stores only its SHA-256 hash in user settings. Use remembered credentials to reconnect later, optionally selecting a new IP manually. Forget on PC revokes saved access; forget on phone removes local credentials. Revoke on both for full unpairing. A remembered active session retries network interruptions at the same address for up to approximately 90 seconds with capped backoff; mic/camera stay active under the notification and discard media while offline. Stop streaming explicitly to end retries; PC Stop sends a best-effort stop frame. Changed IP during a background session and seamless capture restart remain pending. QR generation uses Nayuki QR Code generator v1.8.0 (MIT); scanning uses JourneyApps ZXing Android Embedded 4.3.0 (Apache-2.0). First desktop configure needs access to the dependency repository.

## Build artifacts

The Native builds workflow uploads an Android debug APK, a Windows portable directory with Qt runtime deployment, and a Linux x86-64 tarball (requires compatible Qt 6 libraries/plugins and system dependencies). Download from a successful GitHub Actions run. The Windows package is not a signed installer, and OpenSSL command-line availability, TLS backends and virtual-device setup still depend on the target machine. No AppImage is claimed yet. Runtime validation on clean machines remains pending.

## Change modes during a session

While connected, change microphone/camera/speaker checkboxes (or front/rear camera) and tap Apply modes to active connection. Grant any newly required permission and tap Apply again. The phone requests the new mask at the next heartbeat, stops old capture, and the PC reconfigures media and acknowledges on the same encrypted connection. A brief media gap is expected; all-off uses Stop streaming. If PC audio sharing is disabled or a requested device/format cannot be opened, the transition fails and the session stops. Desktop routing settings remain fixed while listening; select them before connecting. Use matching current app versions. Hardware transition tests pending.

## Media backpressure

Android capture callbacks feed a bounded queue (five audio packets plus latest camera frame); a separate writer drains audio first and discards stale frames across mode changes or reconnect. Desktop drops speaker audio when its outbound queue is congested. These limits reduce capture-thread stalls and unbounded latency growth, but TCP head-of-line blocking remains. Queue tests run in Android CI.

## Native interface and installers

Desktop separates connection, media routing and advanced credentials in native Qt tabs; Android presents discovery, pairing, mode selection and status with manual credentials collapsed by default and system light/dark themes. The CI workflow builds an unsigned elevated Windows installer (Inno Setup) and an experimental x86-64 Linux AppImage using version-pinned linuxdeploy tools. The installer registers the user-mode DirectShow camera filter and removes it on uninstall; no kernel driver, firewall rule, autostart task or signing key is installed. Installer and AppImage execution on clean machines remain unverified. Windows packages bundle OpenSSL CLI and its runtime; Linux requires a system OpenSSL CLI. External virtual device setup may still be needed. AppImage is built on Ubuntu 24.04; older distributions may not be compatible.

## Native Opus audio

Current Android requests Opus audio using the protocol capability flag. Both apps link pinned libopus v1.5.2 (BSD-3-Clause); mono 48 kHz audio is encoded in 20 ms packets at a target 48 kbps and decoded before platform audio playback. New desktop retains legacy PCM support for earlier Android builds; current Android needs the new desktop. Android native build requires NDK 27.0.12077973 and CMake 3.22.1. Codec roundtrip tests are part of desktop CI. Video remains JPEG and transport remains TLS/TCP; this is not WebRTC, packet-loss concealment or H.264 yet. Benchmark on hardware before claiming latency improvements.

## Experimental hardware H.264

Optional, disabled by default. On desktop select a trusted native OpenH264 2.7.0 decoder DLL/shared object in Media devices before listening (not bundled; matching upstream headers are fetched at build time). On Android select Experimental hardware H.264 before connecting. Camera2 feeds a hardware MediaCodec AVC baseline encoder surface; codec requests 30 fps, 1.5 Mbps, one-second keyframes, no B frames. Decoder outputs local RGB to preview or configured virtual camera. Encoder availability, actual frame rate, rotation and bitstream compatibility depend on hardware. On unsupported devices stop and reconnect with H.264 unchecked to use JPEG; no silent fallback. Video queue preserves inter-frame order and discards dependent frames after overflow until a complete IDR with SPS/PPS. This still uses TLS TCP, not RTP/WebRTC. This experimental path needs physical validation and distribution/license review.

## License

CamRelay is proprietary software owned by Anshul Chauhan (Fameless). Copyright © 2026 Anshul Chauhan. All rights reserved. See the [Proprietary Software License](LICENSE). Existing third-party licenses and previously granted license rights remain unaffected. Official releases may be used as intended, including professional use. Third-party libraries, frameworks, codecs and optional virtual-device drivers retain their respective licenses, patent terms and distribution requirements. Review applicable notices before distributing binary packages.

## Camera orientation

In the desktop Overview, use the rotation controls above the live preview to rotate clockwise/counterclockwise in 90-degree steps, select 0/90/180/270 degrees, or enable horizontal mirroring. Rotation and mirroring apply to JPEG and H.264 frames, to the preview immediately when a cached frame exists, and to subsequent virtual-camera frames on Windows and Linux. Linux loopback output retains its negotiated dimensions with aspect-preserving black padding. Preferences are stored locally on the desktop and survive restart. No phone-side changes or stream restart are required. Physical virtual-device verification is pending.

## Support the developer

[☕ Buy me a coffee](https://support.anshulchauhan405405.workers.dev/) — optional support for Anshul Chauhan's independent development work. The contribution page is currently in test mode; real payments are not yet enabled.

## Windows camera setup and upgrade

Uninstall the earlier per-user CamRelay application first (keep your settings), then run the new setup with administrator approval. The system camera DLL is installed under Program Files. Launch normally, enable CamRelay Virtual Camera in Media devices, start listening, connect the phone with camera enabled and refresh the browser camera list. Black output is intentional while idle or disconnected. If registration is missing, rerun setup; never register the portable DLL from a user-writable directory. Portable/source builds can still use preview-only mode. Other camera apps and their registrations are untouched. CI checks registration, two filter instances, 720p negotiation, icon presence and uninstall cleanup; browser frame delivery and concurrent streaming remain physical tests.

### Windows 11 experimental native camera (v0.1.3)

Setup defaults to the native Media Foundation source on Windows build 22000 or newer. Start listening to create the current-user session camera; stop listening or exit to remove it. Native output is 720p30, with letterboxing, black idle frames, and a bounded local-only frame pipe. The source fails closed to black if the client session cannot be resolved. On Windows 10, or if you select **Use DirectShow compatibility camera** in Setup, the original x64 DirectShow camera and its existing format choices are retained. Close camera clients during upgrade. The native installation unregisters only the previous CamRelay filter at the expected installation path. No browser flags or unrelated registry changes. Windows 11 Frame Server and browser capture are experimental pending physical validation; if unavailable, rerun Setup with DirectShow compatibility mode. The portable ZIP requires installation/registration first.

### Experimental 1080p60 (v0.1.4)

On Windows 11 native-camera installations, choose 1080p / 60 FPS (experimental) under Virtual camera format before listening. On Android enable Experimental hardware H.264, then 1080p / 60 FPS. Use the existing trusted OpenH264 2.7.0 decoder on desktop. The Android preset requests exact 1920x1080 fixed 60 FPS using a standard Camera2 recording session and a supported hardware H.264 encoder at 10 Mbps; devices requiring a separate constrained high-speed session are not supported by this mode. Unsupported cameras report an error rather than silently substituting a lower capture mode. The Windows source is a separate COM class, with the same camera friendly name, only activated when selected. The desktop shows decoded input resolution and FPS (not camera-client delivery FPS); the latest-frame transport may repeat or drop frames under load. Sustained true 60 unique frames per second depends on device, network, decoder, frame-pipe and client. 720p30 remains the native default; DirectShow and JPEG behavior are unchanged. Stop both ends before switching modes.

### About & Updates (v0.1.5)

Both apps can manually check public GitHub releases (including numbered experimental prereleases). On Windows, download the official setup, verify its SHA-256 against the published checksum, confirm the unsigned installer warning and launch interactive Setup. Stop listening before downloading/installing; existing settings are preserved by normal Setup and the next application launch removes cached installers. Portable users should note Setup installs the regular installed version. Linux offers a release-page link instead of replacing system-managed packages. Android downloads into private cache, verifies SHA-256, package name, newer version and exact installed signing certificate, and uses Android's interactive package installer. Allow installation from CamRelay only if prompted. Debug APK signing keys can differ across CI runs; mismatches are refused, not bypassed. Starting with v0.1.13, install `CamRelay-Android-release.apk` manually once to migrate from the old updater. Back up settings before removing a debug install. A matching locally signed v0.1.12 supports an in-place manual upgrade.

### Android release signing

Update CMake, Inno Setup and Android versions together, increment Android versionCode, then use the main commit subject `release: publish CamRelay vX.Y.Z` or the Native builds publish input on main. Only the signing step receives ANDROID_KEYSTORE_BASE64, ANDROID_KEYSTORE_PASSWORD, ANDROID_KEY_ALIAS and ANDROID_KEY_PASSWORD. The job checks the signing certificate SHA-256 against `527c7d62763116d56de982ed86a9a7a2417d8578e85881a92bb74e8f69ea5dd4` before uploading. Keep a secure offline backup of the keystore and credentials. For local signing run `bash android/sign-release.sh --ci` on Linux with GitHub CLI and apksigner installed.

The updater uses public releases without GitHub credentials. Checksums establish integrity against the release manifest. Updates require user confirmation.

### Unified native camera (v0.1.6)

Windows 11 uses one stable native COM source (the original v0.1.3 CLSID ending in 55AB), with RGB32 and NV12 at 1280x720/30 and 1920x1080/60. The webcam client negotiates the output format. The desktop quality setting selects the preferred relay-frame resolution; if the client requests another supported format, the source resizes the latest frame. Repeated frames are possible when input FPS is lower than the negotiated output rate. The camera remains session-lifetime and is activated while listening, using the same name and CLSID for both modes. Setup unregisters the obsolete v0.1.4 1080p60 class ending in 55AC only at the expected install path. Close CamRelay and browser camera clients before updating. DirectShow is unchanged. Actual Windows Camera Frame Server/Brave discovery and sustained 60 unique frames per second still require physical testing.

### Native camera diagnostics and runtime quality (v0.1.7)

The native Windows camera keeps its original CLSID and uses one resolution-independent, session-bound duplex named pipe. The Frame Server source prefers the known interactive client session. When hosted in Session 0 without an interactive client context, it may resolve only the active physical console; the broker checks the console session again and rejects remote connections and other interactive sessions. No global shared-memory creation privilege is required. The broker's ACL allows only the current user, LocalService and SYSTEM; the protocol bounds frame sizes and I/O deadlines. Each request advertises the negotiated client format and acknowledges the preceding sample. Media devices shows requests, transfers, source errors, approximate published/queued/fresh queued FPS, and a copy diagnostics button. The counters describe samples queued in the media source, not proof of browser display or unique-frame rate. A reader which cannot connect cannot report its error through that pipe. Native preferred quality can change while listening without reopening the virtual camera or phone connection. Receiving apps select their negotiated resolution and cadence; reconnect their camera if necessary. DirectShow and Android capture settings still require stopping/reconnecting for a format change. The cross-session named-pipe approach is informed by OBS2MF (https://github.com/mbales-tech/OBS2MF) and Microsoft's VirtualCamera sample; the broker implementation is original, retaining the existing MIT VCamSample source foundation. Windows Frame Server and browser runtime testing remains necessary.

### Native source lifecycle correction (v0.1.8)

The Media Foundation lifecycle follows the official Windows-Camera VirtualCamera reference (https://github.com/microsoft/Windows-Camera/tree/master/Samples/VirtualCamera). The source initializes at activation, advertises stream attributes on its descriptor, uses the documented allocator interface, retains separate legacy/high-rate profiles, and does not hold a source/stream lock while waiting for an event. The installed source test now requests a 720p NV12 sample directly. CI does not validate actual browser capture in a user session. No Edge, external diagnostics, or phone/network pipeline changes are required.

### Native diagnostics (v0.1.9)

Broker peer session checks use GetNamedPipeClientSessionId and GetNamedPipeServerSessionId instead of requiring access to the peer process. The original local-only ACL and session match checks remain. Diagnostics distinguish pipe connections from valid frame requests. Release builds emit targeted lifecycle markers through the existing VCamSample ETW provider `{964d4572-adb9-4f3a-8170-fcbecec27467}`; capture using administrator logman and tracerpt, without additional tools. These markers do not log video payloads. The in-process COM smoke test is not a physical Frame Server/Brave test.

### Native capture verification (v0.1.10)

Media devices displays the exact symbolic link returned by `IMFVirtualCamera::Start`. Close other camera consumers and click **Test actual virtual camera** to open that link using the bundled native Media Foundation source-reader helper; it enumerates formats, selects 720p30 NV12, reads samples and reports HRESULTs and broker transfer counts. The helper runs with the desktop user's permissions, may temporarily acquire exclusive camera control, times out after 12 seconds, and never saves images. This is separate from the in-process COM test. The direct buffer-fill implementation avoids synthetic WIC/Direct2D initialization and explicitly sets sample length. References: OBS2MF (https://github.com/mbales-tech/OBS2MF), RealTimeWebCam (https://github.com/AndreaGreco/RealTimeWebCam), framecam (https://github.com/jsuppe/framecam), and Microsoft's VirtualCameraTest (https://github.com/microsoft/Windows-Camera/tree/master/Samples/VirtualCamera/VirtualCameraTest). The camera's existing identity and live preferred-quality control are retained. Actual Frame Server testing on a Windows system is still required.

### Independent source diagnostics (v0.1.11)

After upgrading, restart Windows once to unload any older camera DLL in Frame Server. The source passes its selected route directly to the stream, retaining strict session checks and the original resolution failure. If no fresh phone frame is available, the source writes a small grayscale signature to its synthetic fallback only (never to live video). The built-in camera probe recognizes its build, hosting PID/session, client PID, route session/method and Win32 errors from the delivered NV12 sample even when the pipe and ETW do not work. No images are saved. No signature with zero broker traffic warrants investigating stale source loading but does not by itself prove it. CI validates the signature in the in-process source test; physical Frame Server verification remains necessary.

### Frame Server session resolution (v0.1.12)

The v0.1.11 native signature confirmed that Frame Server was denied access while resolving its activation client PID, before any broker connection. v0.1.12 first tries a limited process/token query. If that too is denied from session zero, it contacts the active console's candidate v3 endpoint, with the original activation PID. The desktop broker must independently verify that PID's actual session matches its own before sending video; otherwise it returns only an error status. The broker never blindly trusts the console guess. Existing local-only pipe ACL, peer session checks and stable camera CLSID remain. This deferred path is limited to the physical console, not arbitrary RDP sessions. A denied broker-side query still fails closed. Restart after installing to clear old DLLs; the built-in probe continues to report the source build and route/read errors. CI regression tests cover denied resolution and mismatched sessions; the real Frame Server transport still needs local verification.
