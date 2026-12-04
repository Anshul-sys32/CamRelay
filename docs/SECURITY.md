# Security notes and open audit

CamRelay is a trusted-LAN application with explicit capture consent. Discovery messages are untrusted hints; no secret is broadcast. Pairing uses out-of-band certificate pin verification and random credentials, TLS 1.2+, hashed desktop persistent credential, and Android Keystore encryption. No auto capture on boot. Stop/forget controls and foreground service notification are required.

Residual issues:
- TCP media/control share one ordered stream. Backpressure bounds userspace queues but kernel buffering and head-of-line delay remain.
- Temporary tokens are high entropy and rotate after authentication, on a new QR request and every 120 seconds while idle. QR display timeout alone is not expiry. An absolute unauthenticated deadline limits slow partial authentication.
- Discovery packets can be spoofed; firewall and subnet isolation still matter. Do not expose TCP 8443 or UDP 8444 to public networks.
- One active client and one stored phone credential; a stalled connection can temporarily prevent other clients. Test connection timeout and malformed input.
- Windows Softcam is explicit external native code loading; only use trusted DLLs from their intended installation directory. CamRelay does not distribute/register them. Signed distribution and dependency verification are pending.
- Local TLS key is per-user and must stay private. Do not add private certificates, signing material, build logs with secrets or real pairing QR images to Git.
- Foreground service and camera lifecycle require hardware testing, including denied/revoked permissions, OEM process limits, and stop during reconnection.
- No formal security review has occurred. Review certificate rotation, token expiry, bounded parsing, dependency provenance, UI consent and revocation before public production release.
