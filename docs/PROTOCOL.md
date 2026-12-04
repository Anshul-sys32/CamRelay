# Native protocol v0

TCP 8443 over TLS 1.2+. The phone validates the SHA-256 DER leaf certificate fingerprint and validity period. Every message is one byte type + four-byte unsigned big-endian payload length + payload. Maximum 1 MiB per frame.

| Type | Direction | Payload |
| --- | --- | --- |
| 1 | Phone to PC | Mode mask byte (1 mic, 2 camera, 4 speaker) followed by 48 ASCII hex token characters |
| 2 | Phone to PC | 48 kHz mono PCM signed 16-bit little-endian, max 9600 bytes |
| 3 | Phone to PC | JPEG, max 1 MiB, dimensions <=1920x1080 |
| 4 | PC to phone | Same PCM format |
| 5 | PC to phone | Empty successful pairing acknowledgement |
| 6 | Bidirectional | Empty heartbeat, phone replies to PC |
| 7 | PC to phone | Error text (best effort before disconnect) |

Only auth is accepted before pairing; media begins after acknowledgment. One session at a time; server rotates token on disconnect. No auto reconnect or implicit capture. Current desktop targets little-endian Windows/Linux hosts.
