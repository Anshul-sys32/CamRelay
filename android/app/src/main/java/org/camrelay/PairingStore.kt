package org.camrelay

import android.content.Context
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import android.util.Base64
import org.json.JSONObject
import java.security.KeyStore
import javax.crypto.Cipher
import javax.crypto.KeyGenerator
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec

internal data class Pairing(val host: String, val pin: String, val token: String)

internal object PairingStore {
    private const val ALIAS = "camrelay-pairing-v1"
    private fun key(): SecretKey {
        val store=KeyStore.getInstance("AndroidKeyStore").apply{load(null)}
        val existing=store.getKey(ALIAS,null) as? SecretKey
        if(existing!=null)return existing
        val generator=KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES,"AndroidKeyStore")
        generator.init(KeyGenParameterSpec.Builder(ALIAS,KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT)
            .setBlockModes(KeyProperties.BLOCK_MODE_GCM).setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE).build())
        return generator.generateKey()
    }
    @Synchronized fun save(context: Context,pairing: Pairing): Boolean = try {
        val json=JSONObject().put("host",pairing.host).put("pin",pairing.pin).put("token",pairing.token)
        val cipher=Cipher.getInstance("AES/GCM/NoPadding").apply{init(Cipher.ENCRYPT_MODE,key())}
        val encrypted=cipher.doFinal(json.toString().toByteArray(Charsets.UTF_8))
        context.getSharedPreferences("paired",Context.MODE_PRIVATE).edit()
            .putString("iv",Base64.encodeToString(cipher.iv,Base64.NO_WRAP))
            .putString("data",Base64.encodeToString(encrypted,Base64.NO_WRAP)).commit()
    }catch(_:Exception){false}
    @Synchronized fun load(context: Context): Pairing? = try {
        val prefs=context.getSharedPreferences("paired",Context.MODE_PRIVATE)
        val iv=prefs.getString("iv",null)
        val data=prefs.getString("data",null)
        if(iv==null||data==null)null else {
            val cipher=Cipher.getInstance("AES/GCM/NoPadding").apply{
                init(Cipher.DECRYPT_MODE,key(),GCMParameterSpec(128,Base64.decode(iv,Base64.NO_WRAP)))
            }
            val json=JSONObject(String(cipher.doFinal(Base64.decode(data,Base64.NO_WRAP)),Charsets.UTF_8))
            Pairing(json.getString("host"),json.getString("pin"),json.getString("token")).takeIf{
                it.host.isNotBlank()&&it.pin.matches(Regex("[0-9a-f]{64}"))&&it.token.matches(Regex("[0-9a-f]{48}"))
            }
        }
    }catch(_:Exception){null}
    @Synchronized fun clear(context: Context): Boolean =
        context.getSharedPreferences("paired",Context.MODE_PRIVATE).edit().clear().commit()
}
