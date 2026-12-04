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
- [ ] QR pairing, mDNS, reconnection and installers

Status: source implementation, not a tested production application. The temporary transport uses TLS TCP/JPEG/PCM rather than WebRTC. Background service and tray are implemented in source but OS behavior is not yet tested.
