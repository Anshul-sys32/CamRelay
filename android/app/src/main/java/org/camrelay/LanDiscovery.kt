package org.camrelay

import android.os.Build
import android.os.SystemClock
import org.json.JSONObject
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.Inet4Address
import java.net.InetAddress
import java.net.NetworkInterface
import java.net.SocketTimeoutException
import java.security.SecureRandom
import java.util.concurrent.atomic.AtomicBoolean

internal data class NearbyPc(val name: String, val host: String, val busy: Boolean)

internal class LanDiscovery(private val changed: (List<NearbyPc>) -> Unit) : AutoCloseable {
    private data class Seen(val pc: NearbyPc, val time: Long)
    private val running = AtomicBoolean(false)
    @Volatile private var socket: DatagramSocket? = null
    private val nonce = ByteArray(16).also { SecureRandom().nextBytes(it) }.joinToString("") { "%02x".format(it.toInt() and 255) }

    fun start() {
        if (!running.compareAndSet(false,true)) return
        Thread({ scan() }, "CamRelay-discovery").start()
    }
    private fun broadcasts(): Set<InetAddress> {
        val addresses = mutableSetOf(InetAddress.getByName("255.255.255.255"))
        try {
            for (network in NetworkInterface.getNetworkInterfaces()?.toList().orEmpty()) {
                if (!network.isUp || network.isLoopback) continue
                for (address in network.interfaceAddresses) {
                    val broadcast = address.broadcast
                    if (broadcast is Inet4Address) addresses.add(broadcast)
                }
            }
        } catch (_: Exception) { /* Limited broadcast remains available. */ }
        return addresses
    }
    private fun scan() {
        val seen = mutableMapOf<String,Seen>()
        var last: List<NearbyPc>? = null
        try {
            DatagramSocket().use { udp ->
                socket = udp
                if (!running.get()) return
                udp.broadcast = true
                udp.soTimeout = 500
                val name = Build.MODEL.filterNot { it.isISOControl() }.take(48).ifBlank { "Android phone" }
                val query = JSONObject().put("protocol","camrelay/1").put("type","discover")
                    .put("nonce",nonce).put("name",name).toString().toByteArray(Charsets.UTF_8)
                var nextProbe = 0L
                val buffer = ByteArray(1024)
                while (running.get()) {
                    val now = SystemClock.elapsedRealtime()
                    if (now >= nextProbe) {
                        for (address in broadcasts()) {
                            try { udp.send(DatagramPacket(query,query.size,address,8444)) } catch (_: Exception) {}
                        }
                        nextProbe = now + 3000
                    }
                    val packet = DatagramPacket(buffer,buffer.size)
                    try {
                        udp.receive(packet)
                        if (packet.length < buffer.size && packet.address is Inet4Address &&
                            !packet.address.isMulticastAddress && packet.port == 8444) {
                            val reply = JSONObject(String(packet.data,packet.offset,packet.length,Charsets.UTF_8))
                            if (reply.optString("protocol") == "camrelay/1" && reply.optString("type") == "offer" &&
                                reply.optString("nonce") == nonce && reply.optInt("port") == 8443) {
                                val ip = packet.address.hostAddress ?: continue
                                val label = reply.optString("name").filterNot { it.isISOControl() }.take(48).ifBlank { "CamRelay PC" }
                                if (seen.containsKey(ip) || seen.size < 64) {
                                    seen[ip] = Seen(NearbyPc(label,ip,reply.optBoolean("busy",false)),SystemClock.elapsedRealtime())
                                }
                            }
                        }
                    } catch (_: SocketTimeoutException) {
                    } catch (_: org.json.JSONException) { /* Untrusted discovery traffic. */ }
                    val tick = SystemClock.elapsedRealtime()
                    seen.entries.removeAll { tick - it.value.time > 12000 }
                    val current = seen.values.map { it.pc }.sortedWith(compareBy({ it.name.lowercase() }, { it.host }))
                    if (current != last && running.get()) { last=current;changed(current) }
                }
            }
        } catch (_: Exception) {
            if (running.get()) changed(emptyList())
        } finally {
            socket = null
            running.set(false)
        }
    }
    override fun close() {
        running.set(false)
        socket?.close()
    }
}
