# Native architecture

Android Activity -> foreground RelayService -> Camera2 JPEG / AudioRecord PCM / AudioTrack playback -> pinned TLS socket.
Desktop Qt Widgets -> TLS listener -> bounded frame parser -> QAudioSink / QAudioSource / JPEG preview / Linux v4l2loopback.

Both clients have native platform UI, no WebView. Android starts the service only from explicit user action with appropriate runtime permissions and foreground types. The desktop keeps the window and streaming session alive when hidden in the system tray. Neither side silently starts capture on boot.

The current protocol is a native integration baseline, not WebRTC. Single TCP stream can cause head-of-line blocking. JPEG and PCM are bandwidth-heavy; synchronous camera/mic sends can block one another. Move to native WebRTC or separate bounded media channels after validation, with Opus/H.264, pacing, jitter management, capture orientation and hardware encoding.

Security: TLS 1.2+; Android verifies the exact SHA-256 leaf certificate pin obtained directly from desktop before sending the token. Desktop uses a random 192-bit single-session token, changes it after disconnect, accepts one client, and validates frame sizes/types. A trusted LAN is still required; hostile network/DoS hardening and pairing identity persistence are not complete. No telemetry, recording or cloud service.

Next: verify builds, fix hardware lifecycle races, test actual device capture/lock-screen behavior, native WASAPI loopback and Windows virtual camera, PipeWire routing, real reconnect and discovery hardening, installers, latency measurement and long-duration tests. Do not copy private NFaNG code into this public repository without explicit approval.

## Discovery

Native UDP IPv4 request/reply on desktop port 8444, active only while listening. Phone sends limited and directed broadcast from an ephemeral port; desktop responds to sender, never advertises credentials. Nonce correlation, size limits, bounded device maps and expiry mitigate accidental cross-talk and resource growth. Discovery is unauthenticated: labels and availability are hints only. The TLS pin must be verified directly on the computer. Phone discovery is tied to the visible Activity; the existing streaming service remains independent.

## Pairing lifecycle

QR provides out-of-band address, certificate pin and initial token. A TLS-authenticated enrollment can issue a separate high-entropy persistent credential with explicit PC and Android permission. Desktop keeps a hash in user settings; Android uses Keystore AES-GCM. No token is sent on discovery. Reconnect attempts only while a user-started foreground session remains active, with backoff and a 90-second window. The native capture sources stay alive during retry, dropping data without a connected output. Physical lifecycle and security testing are still required.

## Windows audio and desktop identity

Windows speaker mode can use shared-mode WASAPI loopback on the default multimedia render endpoint. Capture is polled from the Qt timer in bounded batches; audio engine format conversion requests the existing 48 kHz mono PCM protocol. The alternate selected input stays available. Sharing is explicitly enabled; default output feedback guard rejects simultaneous phone mic playback into Qt's default output, but users must still route to a separate virtual input. Device invalidation tears down the session. The GUI optionally generates a persistent local certificate via a bounded OpenSSL subprocess; keys remain in the user's application-data directory and are never overwritten. This is not an installer or a native virtual camera implementation.

## In-session mode reconfiguration

User-visible Android Activity requests mode change and foreground type promotion; session worker serializes media teardown and protocol transition at a heartbeat. Capture generation guards prevent obsolete microphone/camera workers from transmitting after a mode change. A per-generation camera owner handles late callbacks and waits for device closure before opening a replacement. Desktop acknowledges after restarting requested audio/virtual-camera resources. This is a bounded interruption, not gapless switching. Failed mode changes terminate instead of silently enabling a partial selection.

## Optional Windows camera sink

The native desktop may load an explicitly selected, externally installed x64 Softcam DLL and resolve its sender C API. JPEG frames are decoded locally and letterboxed into 640x480 BGR24 before delivery, independent of window visibility. Blank path leaves preview-only mode. This is an optional DirectShow integration, not an implementation of IMFVirtualCamera. CamRelay does not install, download or register external drivers. See https://github.com/tshino/softcam for upstream MIT-licensed code and installation. Hardware and consumer compatibility are unverified.

## Codec step

Both native clients build libopus v1.5.2 from the same pinned source. Android uses JNI ownership wrappers; desktop uses RAII. Audio packets are fixed 20 ms frames and decoded into the existing platform PCM paths. Codec negotiation is an authenticated capability bit; no codec is advertised via UDP discovery. This is an incremental compressed-audio transport, not RTP/WebRTC. Hardware H.264, UDP media security/congestion control and ICE remain open.

## Experimental hardware video

Android optionally routes Camera2 directly to a hardware MediaCodec AVC encoder surface, using callback-driven Annex B access units, cached SPS/PPS and bounded decode-order queue with IDR recovery. Desktop optionally loads a user-provided matching OpenH264 2.7.0 library using upstream version-pinned headers and decodes locally. JPEG remains default. This does not bundle OpenH264 binaries or claim Media Foundation/WebRTC integration. The hardware path requires real-device testing and review before release.
