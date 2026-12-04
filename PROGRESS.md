# CamRelay progress

## Milestone 0: browser transport spike

- [x] Repository architecture and roadmap
- [x] HTTPS signaling with independent random role tokens
- [x] Offer/answer exchange and local-only ICE configuration
- [x] Browser UI and media track wiring for phone mic/camera and PC display audio
- [x] Signaling unit tests authored
- [ ] Run unit tests and JS syntax checks in CI
- [ ] Verify actual Android/Windows/Linux end-to-end streaming and TLS setup
- [ ] Native Android app
- [ ] Native desktop client
- [ ] Windows/Linux virtual audio and camera devices
- [ ] mDNS, QR pairing, persistent authenticated identity and reconnect
- [ ] Packaging, installers and performance benchmarks

Implemented source is not equivalent to verified streaming. Current browser spike is a single-use pairing and does not supply native virtual devices.

Resume: run tests, establish trusted TLS on both physical devices, test mic/camera first, then PC audio capture; record browser/OS, errors and observed metrics. Do not claim native functionality until system device integration is verified.
