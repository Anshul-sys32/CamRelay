# CamRelay

Use your Android phone as a camera, microphone or speaker for your computer. CamRelay is a local-first media relay targeting Android, Windows and Linux.

**Status: experimental browser transport prototype (not a native virtual-device product yet).** No binaries or system drivers are shipped. See [progress](PROGRESS.md) and [architecture](docs/ARCHITECTURE.md).

## Try the prototype

Requires Python 3.10+, OpenSSL, and recent Chromium-based browsers on both devices. Connect them to a trusted LAN or USB-tethered IP network. No external server or third-party Python package is required.

1. Find the computer's LAN IPv4 address (e.g. 192.168.1.20). From the repository directory, substitute it in the following command. Use a certificate trusted by both devices; the example creates a short-lived self-signed certificate for local development, which must be explicitly trusted on both devices.

```sh
openssl req -x509 -newkey rsa:2048 -nodes -days 7 -keyout key.pem -out cert.pem -subj "/CN=CamRelay local development" -addext "subjectAltName=IP:192.168.1.20"
python server.py --advertise 192.168.1.20 --cert cert.pem --key key.pem
```

2. Open the two distinct private URLs printed by the server on the computer and phone respectively. Keep them private. Allow the listening port (8443) only on your trusted network if prompted by your firewall. Browser media capture requires a genuinely trusted secure context; simply bypassing a certificate warning may not work.
3. On the computer, click **Prepare receiver** first. Optionally enable speaker mode and share a source containing audio (browser/OS support varies). On the phone select microphone, camera and/or speaker and press **Connect**.
4. Remote media plays in the browser. Use the Play audio button if autoplay is blocked. Restart the server to create a fresh pairing session after disconnecting.

Microphone and camera are NOT exposed as system-wide devices yet. Speaker mode uses browser display-media audio, not native WASAPI/PipeWire loopback. USB tethering is an IP transport, not direct USB accessory support. There is no STUN/TURN server, cloud account or recording feature.

## Development

```sh
python -m unittest discover -s tests -v
```

Never publish certificate private keys or pairing URLs. Stop the development server when finished. This prototype is intended for a trusted private LAN, not Internet exposure.
