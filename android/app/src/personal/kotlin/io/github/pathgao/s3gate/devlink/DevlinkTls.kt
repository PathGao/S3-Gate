package io.github.pathgao.s3gate.devlink

import android.annotation.SuppressLint
import java.security.KeyStore
import java.security.MessageDigest
import java.security.cert.CertificateException
import java.security.cert.CertificateFactory
import java.security.cert.X509Certificate
import javax.net.ssl.HostnameVerifier
import javax.net.ssl.ManagerFactoryParameters
import javax.net.ssl.TrustManager
import javax.net.ssl.TrustManagerFactory
import javax.net.ssl.TrustManagerFactorySpi
import javax.net.ssl.X509TrustManager

/**
 * 连 VPS 的 TLS 信任设置（VPS 是自签 CA）。两种填法：
 * - 证书指纹：服务器发来的证书链里有一张的 SHA-256 和它相同才连。一般填服务器证书的；服务器把 CA 也放进证书链时，填 CA 的也行。
 *   指纹已经钉死了是哪张证书，不再核主机名
 * - CA 证书 PEM：只信这一个（或几个）CA，主机名照常核对
 * 都没填时用系统自带的 CA（自签的 VPS 会连不上）
 */
internal class DevlinkTls(
    val trust: TrustManagerFactory,
    /** null = 交给 HiveMQ 按 HTTPS 规则核主机名（它在安卓上也处理好了） */
    val hostname: HostnameVerifier?,
) {
    companion object {
        /** 设置有错时抛 IllegalArgumentException，消息直接给界面 */
        fun of(pin: String, caPem: String): DevlinkTls = when {
            pin.isNotEmpty() -> DevlinkTls(Single(PinTrust(pin)), HostnameVerifier { _, _ -> true })
            caPem.isNotBlank() -> {
                val certs = runCatching { CertificateFactory.getInstance("X.509").generateCertificates(caPem.trim().byteInputStream()) }.getOrNull()
                require(!certs.isNullOrEmpty()) { "CA 证书读不出来，要 PEM 格式（-----BEGIN CERTIFICATE----- 开头）" }
                val ks = KeyStore.getInstance(KeyStore.getDefaultType()).apply {
                    load(null); certs.forEachIndexed { i, c -> setCertificateEntry("ca$i", c) }
                }
                DevlinkTls(TrustManagerFactory.getInstance(TrustManagerFactory.getDefaultAlgorithm()).apply { init(ks) }, null)
            }
            else -> DevlinkTls(TrustManagerFactory.getInstance(TrustManagerFactory.getDefaultAlgorithm()).apply { init(null as KeyStore?) }, null)
        }
    }

    /** 只认指纹（小写十六进制，已经过 Devlink.normalizePin） */
    @SuppressLint("CustomX509TrustManager")
    private class PinTrust(private val pin: String) : X509TrustManager {
        override fun checkServerTrusted(chain: Array<out X509Certificate>?, authType: String?) {
            val ok = chain.orEmpty().any { c -> MessageDigest.getInstance("SHA-256").digest(c.encoded).joinToString("") { "%02x".format(it) } == pin }
            if (!ok) throw CertificateException("服务器证书的指纹和设置里的不一样")
        }
        override fun checkClientTrusted(chain: Array<out X509Certificate>?, authType: String?) = throw CertificateException("不接受客户端连接")
        override fun getAcceptedIssuers(): Array<X509Certificate> = emptyArray()
    }

    /** HiveMQ 只收 TrustManagerFactory：包一层，只吐出 [tm] */
    private class Single(tm: TrustManager) : TrustManagerFactory(object : TrustManagerFactorySpi() {
        override fun engineInit(ks: KeyStore?) {}
        override fun engineInit(spec: ManagerFactoryParameters?) {}
        override fun engineGetTrustManagers(): Array<TrustManager> = arrayOf(tm)
    }, null, "devlink-pin")
}
