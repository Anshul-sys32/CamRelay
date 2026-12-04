# Architecture

## Target product

Android microphone and camera -> WebRTC -> PC virtual capture devices.
PC audio -> WebRTC -> Android speaker. A single peer connection can carry all three directions.

Native target: Kotlin + Jetpack Compose + maintained Android WebRTC distribution; desktop Rust + Tauri/React with a native media backend (select after a codec/latency integration spike). Pin all dependency versions once selected. Do not assume a Rust WebRTC library supplies hardware encoders or decoded PCM/video automatically.

Windows: WASAPI capture/loopback; initially route decoded PCM to VB-CABLE **CABLE Input**, applications capture CABLE Output. Windows 11 Media Foundation virtual camera or a documented Windows 10 fallback. Distribution of third-party drivers requires license review; no driver bundled here.
Linux: PipeWire virtual source and sink monitor, v4l2loopback camera; handle permissions and distro differences. USB tethering uses the same IP transport; direct USB is separate work.

## Current transport spike

Python HTTPS signaling -> role-specific 256-bit random bearer tokens -> one offer/answer exchange, non-trickle ICE. Browser WebRTC supplies DTLS-SRTP media encryption, codec negotiation, capture, decoding and rendering. No external ICE servers. Browser audio and video codec negotiation is not forced to Opus/H.264. A real native implementation should negotiate Opus 48 kHz and H.264 where supported, with fallback or clear errors.

The PC prepares first; the phone offers send-only mic and camera, and optional receive-only audio. The PC answers and attaches captured display audio to the designated transceiver. Signaling is ephemeral, no media is intentionally stored. Pairing links are separate, single-session credentials. HTTPS certificates must be trusted out-of-band. A device with access to a role token can impersonate that role; do not share links. The development server is not hardened against hostile clients or denial of service.

## Milestones

1. Validate browser signaling, audio/video directions, packet loss, reconnect failure behavior, USB tethered IP, secure context setup.
2. Native Android client with microphone/camera foreground service, permission lifecycle, audio routing, device controls, no background capture without user action.
3. Native desktop media pipeline and OS-specific virtual devices; choose libraries after decoding/encoding spike.
4. mDNS discovery, authenticated device identity, QR pairing, reconnect with session epochs and ICE restart, configurable buffering and codec preferences.
5. Native installers, CI builds, physical device tests, latency and CPU measurements, security and dependency audits.

## Acceptance

Measure end-to-end latency rather than treating ICE RTT as media latency. Verify simultaneous mic/camera/speaker, 30-minute sessions, disconnect and resource cleanup, screen lock, permissions denied, device changes, network loss, and virtual devices recognized by common conferencing tools. No target numbers are measured yet.
