package io.github.pathgao.s3gate.devlink

import android.content.Context
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import android.util.Base64
import java.security.KeyStore
import javax.crypto.Cipher
import javax.crypto.KeyGenerator
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec

/**
 * 「开发调试」的设置。存在 SharedPreferences `devlink`；两个密码（broker、热点）用 Android Keystore 里的 AES 密钥加密后再存，
 * 密钥不出 Keystore，卸载 App 就没了。
 * 证书二选一：[pin] 非空时只认 SHA-256 指纹对得上的证书；否则用 [caPem] 当唯一信任的 CA。
 */
data class DevlinkConfig(
    val enabled: Boolean = false,
    val host: String = "",
    val port: Int = 8883,
    val user: String = "",
    val pass: String = "",
    val caPem: String = "",
    val pin: String = "",
    val wifiSsid: String = "",
    val wifiPass: String = "",
) {
    companion object {
        private const val PREFS = "devlink"

        fun load(c: Context): DevlinkConfig {
            val p = c.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
            return DevlinkConfig(
                enabled = p.getBoolean("enabled", false),
                host = p.getString("host", "")!!,
                port = p.getInt("port", 8883),
                user = p.getString("user", "")!!,
                pass = Secret.open(p.getString("pass", null)),
                caPem = p.getString("ca", "")!!,
                pin = p.getString("pin", "")!!,
                wifiSsid = p.getString("wifi_ssid", "")!!,
                wifiPass = Secret.open(p.getString("wifi_pass", null)),
            )
        }

        fun save(c: Context, d: DevlinkConfig) {
            c.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit()
                .putBoolean("enabled", d.enabled).putString("host", d.host).putInt("port", d.port).putString("user", d.user)
                .putString("pass", Secret.seal(d.pass)).putString("ca", d.caPem).putString("pin", d.pin)
                .putString("wifi_ssid", d.wifiSsid).putString("wifi_pass", Secret.seal(d.wifiPass))
                .apply()
        }
    }
}

/** Keystore 里的 AES-256-GCM 密钥加解密。存的是 base64(12 字节 IV + 密文) */
private object Secret {
    private const val ALIAS = "s3gate_devlink"

    fun seal(plain: String): String? {
        if (plain.isEmpty()) return null
        val c = Cipher.getInstance("AES/GCM/NoPadding").apply { init(Cipher.ENCRYPT_MODE, key()) }
        return Base64.encodeToString(c.iv + c.doFinal(plain.toByteArray(Charsets.UTF_8)), Base64.NO_WRAP)
    }

    /** 解不开（换了手机、Keystore 被清）就当没填 */
    fun open(stored: String?): String {
        if (stored.isNullOrEmpty()) return ""
        return runCatching {
            val b = Base64.decode(stored, Base64.NO_WRAP)
            val c = Cipher.getInstance("AES/GCM/NoPadding").apply { init(Cipher.DECRYPT_MODE, key(), GCMParameterSpec(128, b, 0, 12)) }
            String(c.doFinal(b, 12, b.size - 12), Charsets.UTF_8)
        }.getOrDefault("")
    }

    private fun key(): SecretKey {
        val ks = KeyStore.getInstance("AndroidKeyStore").apply { load(null) }
        (ks.getKey(ALIAS, null) as? SecretKey)?.let { return it }
        val g = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore")
        g.init(KeyGenParameterSpec.Builder(ALIAS, KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT)
            .setBlockModes(KeyProperties.BLOCK_MODE_GCM).setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE).setKeySize(256).build())
        return g.generateKey()
    }
}
