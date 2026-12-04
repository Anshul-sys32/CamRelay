# Release validation matrix

Compilation and automated unit tests do not verify physical streaming. Use matching APK and desktop artifacts from the same successful workflow run. Record OS, phone model, network type, commit, mode, observed result, and logs with secrets removed. Never publish real pairing tokens, QR codes, audio or video.

| Test | Expected result | Status |
|---|---|---|
| Windows/Linux/Android compile at e442d40 | All native targets build | Passed, run 47384941817 |
| Same Wi-Fi discovery, USB tethering | IP candidates appear; manual fallback works | Not run |
| Pair QR, reject wrong pin/token, replay, forget | Only verified device allowed; revoked credential rejected | Not run |
| Seven nonempty mode combinations | Requested devices only, no unwanted capture | Not run |
| Mode transitions and front/rear switch | Same TLS session, brief interruption, correct resources released | Not run |
| Home, lock screen, minimize, tray, Stop | Explicit foreground notification/tray; no capture after stop | Not run |
| Temporary network loss and 90s recovery | Saved session retries; no unbounded retries | Not run |
| Windows VB-CABLE and WASAPI | External apps receive mic, phone receives desktop playback, no feedback | Not run |
| Windows DirectShow Softcam | Registered device receives letterboxed frames after explicit setup | Not run |
| Linux v4l2loopback and PipeWire | Camera/mic visible to real receiving apps | Not run |
| Installer/AppImage on clean OS | Launch, Qt/TLS plugins load, uninstall preserves user identity | Not run |
| Long run (30m), disconnect/reconnect repeatedly | Bounded queues; no accumulating memory/handles | Not run |
| Malformed frame and discovery packet | No crash, no unauthorized media | Not run |

## Performance measurement

Do not use socket RTT as end-to-end latency. Measure video with a high-speed recording of a millisecond timer displayed in front of the phone camera and the desktop output. Measure audio with a recorded impulse reference and receiver output using a common clock. Report median, p95, sample count, codec, resolution, FPS, jitter, drops, CPU and battery drain. Compare idle and simultaneous modes over Wi-Fi and USB tethering. No performance values have been measured.

## Release gates

Do not call a release production-ready until the above hardware tests pass, capture permissions and revocation are audited, driver packaging/license obligations are reviewed, runtime dependencies are verified, and native media transport has measurable latency. Native WebRTC/Opus/H.264 and first-party Media Foundation remain open milestones.
