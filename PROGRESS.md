# CamRelay progress

## Native rewrite

- [x] Remove browser prototype from main (retained in Git history)
- [x] Native Android activity, camera/mic/player and foreground service source
- [x] Native Qt Widgets receiver, TLS pairing, audio devices and tray source
- [x] Linux v4l2loopback output source
- [x] Native build configuration and protocol documentation
- [ ] Confirm Android/desktop compilation and CI results
- [ ] Physical device streaming, screen-off, tray and long-duration testing
- [ ] Fix hardware lifecycle and latency issues discovered in tests
- [ ] Windows virtual camera and native WASAPI loopback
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
