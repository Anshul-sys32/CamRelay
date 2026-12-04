"use strict";
const $ = id => document.getElementById(id);
const params = new URLSearchParams(location.hash.slice(1));
const role = params.get("role"), token = params.get("token");
// Remove credentials from the address bar; reload requires the original pairing URL.
history.replaceState(null, "", location.pathname);
let peer, controller, streams = [], statsTimer, used = false;
const status = message => { $("status").textContent = message; };
const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));

async function signal(method, payload, abort) {
  const response = await fetch("/signal", {
    method, headers: {Authorization: "Bearer " + token, "Content-Type": "application/json"},
    body: payload ? JSON.stringify(payload) : undefined, signal: abort, cache: "no-store"
  });
  if (!response.ok) throw new Error("Signaling rejected (" + response.status + ")");
  return response.json();
}
async function waitForMessage(abort) {
  const deadline = Date.now() + 120000;
  while (!abort.aborted && Date.now() < deadline) {
    const {message} = await signal("GET", null, abort);
    if (message) return message;
    await sleep(500);
  }
  throw new Error("Pairing canceled or timed out");
}
async function gather(connection, abort) {
  const deadline = Date.now() + 15000;
  while (connection.iceGatheringState !== "complete") {
    if (abort.aborted || Date.now() > deadline) throw new Error("ICE gathering canceled or timed out");
    await sleep(100);
  }
}
function stop() {
  controller?.abort();
  clearInterval(statsTimer);
  if (peer) {
    peer.onconnectionstatechange = null;
    peer.ontrack = null;
    peer.close();
  }
  streams.forEach(stream => stream.getTracks().forEach(track => track.stop()));
  streams = [];
  peer = null;
  $("remoteAudio").srcObject = null;
  $("remoteVideo").srcObject = null;
  $("stats").textContent = "Not connected";
  $("stop").disabled = true;
  $("play").disabled = true;
  $("start").disabled = true;
}
function remember(stream, abort) {
  if (abort.aborted) {
    stream.getTracks().forEach(track => track.stop());
    throw new Error("Canceled");
  }
  streams.push(stream);
  return stream;
}
function createPeer() {
  const connection = new RTCPeerConnection({iceServers: []});
  connection.ontrack = ({track}) => {
    const element = $(track.kind === "video" ? "remoteVideo" : "remoteAudio");
    element.srcObject = new MediaStream([track]);
    if (track.kind === "audio") $("play").disabled = false;
    element.play().catch(() => status("Remote track available; use Play audio if needed."));
  };
  connection.onconnectionstatechange = () => {
    status("Connection: " + connection.connectionState);
    if (connection.connectionState === "failed" || connection.connectionState === "closed") {
      stop();
      status("Connection ended. Restart server for a new pairing.");
    }
  };
  return connection;
}
async function phone(connection, abort) {
  const mic = $("mic").checked, camera = $("camera").checked, speaker = $("speaker").checked;
  if (!mic && !camera && !speaker) throw new Error("Select at least one mode");
  if (mic || camera) {
    const media = remember(await navigator.mediaDevices.getUserMedia({
      audio: mic ? {echoCancellation: true, noiseSuppression: true, sampleRate: 48000} : false,
      video: camera ? {facingMode: {ideal: $("facing").value}, width: {ideal: 1280}, height: {ideal: 720}, frameRate: {ideal: 30}} : false
    }), abort);
    for (const track of media.getTracks()) connection.addTransceiver(track, {direction: "sendonly"});
  }
  const speakerTransceiver = speaker ? connection.addTransceiver("audio", {direction: "recvonly"}) : null;
  await connection.setLocalDescription(await connection.createOffer());
  await gather(connection, abort);
  await signal("POST", {...connection.localDescription.toJSON(), speakerMid: speakerTransceiver?.mid ?? null}, abort);
  status("Waiting for computer…");
  const answer = await waitForMessage(abort);
  await connection.setRemoteDescription({type: answer.type, sdp: answer.sdp});
}
async function desktop(connection, abort) {
  let audioTrack;
  if ($("share").checked) {
    if (!navigator.mediaDevices.getDisplayMedia) throw new Error("Screen audio capture unsupported in this browser");
    const media = remember(await navigator.mediaDevices.getDisplayMedia({video: true, audio: true}), abort);
    audioTrack = media.getAudioTracks()[0];
    if (!audioTrack) throw new Error("No audio was shared. Select an audio-enabled source.");
    audioTrack.onended = () => { stop(); status("Audio sharing ended. Restart server."); };
    for (const track of media.getVideoTracks()) {
      track.onended = () => { stop(); status("Screen sharing ended. Restart server."); };
    }
  }
  status("Waiting for phone…");
  const offer = await waitForMessage(abort);
  await connection.setRemoteDescription({type: offer.type, sdp: offer.sdp});
  if (offer.speakerMid !== null && offer.speakerMid !== undefined) {
    const receiver = connection.getTransceivers().find(t => t.mid === offer.speakerMid && t.receiver.track.kind === "audio");
    if (!receiver) throw new Error("Invalid speaker transceiver");
    if (audioTrack) {
      await receiver.sender.replaceTrack(audioTrack);
      receiver.direction = "sendonly";
    } else {
      receiver.direction = "inactive";
    }
  }
  await connection.setLocalDescription(await connection.createAnswer());
  await gather(connection, abort);
  await signal("POST", connection.localDescription.toJSON(), abort);
}
$("start").onclick = async () => {
  if (used) return;
  used = true;
  $("start").disabled = true;
  $("stop").disabled = false;
  controller = new AbortController();
  const abort = controller.signal;
  try {
    peer = createPeer();
    const connection = peer;
    await (role === "phone" ? phone(connection, abort) : desktop(connection, abort));
    if (abort.aborted) return;
    status("Connection: " + connection.connectionState);
    statsTimer = setInterval(async () => {
      if (connection.connectionState !== "connected") return;
      try {
        const report = await connection.getStats();
        const parts = [];
        for (const stat of report.values()) {
          if (stat.type === "inbound-rtp") {
            parts.push((stat.kind || stat.mediaType || "media") + ": " + (stat.packetsLost ?? 0) + " lost packets");
          }
          if (stat.type === "candidate-pair" && stat.state === "succeeded" && stat.nominated && stat.currentRoundTripTime !== undefined) {
            parts.push("RTT " + Math.round(stat.currentRoundTripTime * 1000) + " ms");
          }
        }
        if (!abort.aborted) $("stats").textContent = parts.join(" · ") || "Connected";
      } catch (_) { /* Stats unavailable during shutdown. */ }
    }, 1000);
  } catch (error) {
    if (!abort.aborted) { stop(); status(error.message + ". Restart server for a new session."); }
  }
};
$("stop").onclick = () => { stop(); status("Disconnected. Restart server to pair again."); };
$("play").onclick = () => $("remoteAudio").play().catch(error => status(error.message));
window.addEventListener("pagehide", stop);
if (!["phone", "pc"].includes(role) || !token) {
  status("Open the private pairing URL printed by the server.");
} else if (!window.isSecureContext || !window.RTCPeerConnection || !navigator.mediaDevices) {
  status("A trusted HTTPS origin and WebRTC-capable browser are required.");
} else {
  $("role").textContent = role === "phone" ? "Phone" : "Computer";
  $(role === "phone" ? "phone" : "desktop").hidden = false;
  $("start").textContent = role === "phone" ? "Connect" : "Prepare receiver";
  $("start").disabled = false;
  status("Ready. Start the computer receiver first.");
}
