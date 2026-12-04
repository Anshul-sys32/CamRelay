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

## Discovery v1 (separate from TLS media)

UDP desktop port 8444. UTF-8 JSON, datagrams strictly below 1024 bytes. Phone sends `{ "protocol":"camrelay/1", "type":"discover", "nonce":"<32 lowercase hex>", "name":"<phone model>" }` from an ephemeral port to IPv4 broadcast. Desktop replies unicast from 8444 with `{ "protocol":"camrelay/1", "type":"offer", "nonce":"<echo>", "name":"<computer hostname>", "port":8443, "busy":false }`. Phone trusts only the source IP as a candidate connection address, never as identity. Nonce is not authentication. Never transmit keys, pins, tokens or media over discovery. Entries expire after 12 seconds; manual IP remains available.

## Remembered pairing extension

Type 8 is initial authentication with a request to remember (same payload as type 1). PC may refuse. Type 5 returns a fresh 48-character lowercase hex credential for type 8 only; empty otherwise. Type 9 authenticates using the same mode byte followed by the saved credential. PC persists a hash, not the credential; phone encrypts the credential in app-private storage. A new remembered pairing replaces the previous hash. Type 10 is an empty PC-to-phone explicit stop (best effort). TLS pin validation applies to every connection. Discovery remains unauthenticated. QR payload is JSON `{ "protocol":"camrelay/pair/1", "host":"<IPv4>", "pin":"<64 hex>", "token":"<48 hex>" }`, displayed locally, never broadcast. The initial token rotates after an authenticated disconnect or listener restart. Retrying is limited to established remembered sessions at the same host; no silent capture after process death.

## Live mode change extension

Type 11 (phone -> PC) carries a single mode mask byte (1..7), authenticated only. The phone invalidates its old media producers and serializes the control frame after any pending old media. Desktop tears down old media, starts the requested resources and replies type 12 with the applied mask byte. Type 13 is UTF-8 failure text and terminal transition failure; desktop closes the session. Phone waits for acknowledgement before starting new capture, discards old in-flight speaker frames, and stops on failure. Changes are processed at the next heartbeat. No pairing or TLS renegotiation is needed for success. Existing foreground service type union is retained until stop; camera and microphone capture themselves are released when disabled. Both peers require this protocol revision.

Media queue policy: Android retains at most five pending audio packets and one latest camera frame. A single media writer checks capture generation and connection ID before transmission. Control messages remain serialized with media writes. Desktop drops outgoing speaker frames above its backpressure threshold; control messages are not intentionally dropped. This is not a congestion-control algorithm or a real-time UDP transport.

## Opus capability

Bit 7 in initial authentication mode byte requests native Opus audio; low bits still select modes, all other bits rejected. If set, types 2 and 4 carry one mono 48 kHz Opus packet representing exactly 960 samples (20 ms), 1..1275 bytes. Desktop and Android decode to PCM before playback. Type 11 mode changes do not carry the flag; codec choice remains fixed for the authenticated connection. Legacy initial auth without bit 7 continues to use PCM on new desktop. New Android does not silently downgrade to PCM. Video type 3 remains JPEG.

## Optional AVC capability

Bit 6 in initial auth requests H.264 video for the session. Desktop accepts only low mode bits and bits 6/7. If enabled, type 14 carries a byte 0 (dependent picture) or 1 (IDR) followed by one complete Annex B access unit. IDR must include SPS/PPS. Max frame size remains 1 MiB. Type 3 JPEG is allowed only without the flag. The sender queues at most four AVC access units in decode order; after overflow or connection reset it waits for IDR before enqueueing. Capability remains fixed across live mode switches. Current decoder and encoder are experimental; no RTP fragmentation, RTCP feedback or WebRTC.
