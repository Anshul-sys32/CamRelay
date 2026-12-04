# Native architecture

Android Activity -> foreground RelayService -> Camera2 JPEG / AudioRecord PCM / AudioTrack playback -> pinned TLS socket.
Desktop Qt Widgets -> TLS listener -> bounded frame parser -> QAudioSink / QAudioSource / JPEG preview / Linux v4l2loopback.

Both clients have native platform UI, no WebView. Android starts the service only from explicit user action with appropriate runtime permissions and foreground types. The desktop keeps the window and streaming session alive when hidden in the system tray. Neither side silently starts capture on boot.

The current protocol is a native integration baseline, not WebRTC. Single TCP stream can cause head-of-line blocking. JPEG and PCM are bandwidth-heavy; synchronous camera/mic sends can block one another. Move to native WebRTC or separate bounded media channels after validation, with Opus/H.264, pacing, jitter management, capture orientation and hardware encoding.

Security: TLS 1.2+; Android verifies the exact SHA-256 leaf certificate pin obtained directly from desktop before sending the token. Desktop uses a random 192-bit single-session token, changes it after disconnect, accepts one client, and validates frame sizes/types. A trusted LAN is still required; hostile network/DoS hardening and pairing identity persistence are not complete. No telemetry, recording or cloud service.

Next: verify builds, fix hardware lifecycle races, test actual device capture/lock-screen behavior, native WASAPI loopback and Windows virtual camera, PipeWire routing, real reconnect and discovery, installers, latency measurement and long-duration tests. Do not copy private NFaNG code into this public repository without explicit approval.
