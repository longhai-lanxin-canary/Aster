// ADR-017 Linux backend: system OpenSSL (libssl / libcrypto) + 0600 file keystore.
// This translation unit is only compiled into aster-sync (SYNC class); CORE targets
// never see these symbols. Keys never leave the local keystore directory in this build.

#include "platform_tls.hpp"

#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>

#include <aster/base/sha256.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <unistd.h>

namespace aster::sync::platform {
namespace {

namespace fs = std::filesystem;

using PkeyPtr = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
using X509Ptr = std::unique_ptr<X509, decltype(&X509_free)>;
using BioPtr = std::unique_ptr<BIO, decltype(&BIO_free)>;
using CtxPtr = std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)>;
using SslPtr = std::unique_ptr<SSL, decltype(&SSL_free)>;

constexpr const char* kCipherSuites =
    "TLS_AES_256_GCM_SHA384:TLS_AES_128_GCM_SHA256:TLS_CHACHA20_POLY1305_SHA256";
constexpr std::int64_t kCertValiditySeconds = 10LL * 365LL * 24LL * 60LL * 60LL;
constexpr std::size_t kPumpBufferBytes = 16384u;

std::string openssl_error(std::string_view what) {
    std::string message{what};
    const unsigned long code = ERR_get_error();
    if (code == 0) {
        message += ": unknown OpenSSL failure";
        return message;
    }
    char buffer[256];
    ERR_error_string_n(code, buffer, sizeof buffer);
    message += ": ";
    message += buffer;
    while (ERR_get_error() != 0) {
    }
    return message;
}

std::string digest_hex(const unsigned char* data, std::size_t size) {
    return base::sha256(reinterpret_cast<const std::uint8_t*>(data), size).hex();
}

std::string spki_sha256(EVP_PKEY* key) {
    if (key == nullptr) return {};
    const int length = i2d_PUBKEY(key, nullptr);
    if (length <= 0) return {};
    std::vector<unsigned char> der(static_cast<std::size_t>(length));
    unsigned char* cursor = der.data();
    if (i2d_PUBKEY(key, &cursor) != length) return {};
    return digest_hex(der.data(), der.size());
}

std::string cert_sha256(X509* cert) {
    const int length = i2d_X509(cert, nullptr);
    if (length <= 0) return {};
    std::vector<unsigned char> der(static_cast<std::size_t>(length));
    unsigned char* cursor = der.data();
    if (i2d_X509(cert, &cursor) != length) return {};
    return digest_hex(der.data(), der.size());
}

std::string bio_text(BIO* bio) {
    char* data = nullptr;
    const long length = BIO_get_mem_data(bio, &data);
    if (length <= 0 || data == nullptr) return {};
    return std::string{data, static_cast<std::size_t>(length)};
}

std::string name_attr(X509_NAME* name, int nid) {
    char buffer[256];
    const int length = X509_NAME_get_text_by_NID(name, nid, buffer, static_cast<int>(sizeof buffer));
    if (length < 0) return {};
    return std::string{buffer, static_cast<std::size_t>(length)};
}

bool valid_device_id(std::string_view device_id) noexcept {
    if (device_id.empty() || device_id.size() > 64u) return false;
    if (device_id == "." || device_id == "..") return false;
    for (const char c : device_id) {
        const bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                             (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
        if (!allowed) return false;
    }
    return true;
}

bool read_text_file(const fs::path& path, std::string* out) {
    std::ifstream in{path, std::ios::binary};
    if (!in) return false;
    *out = std::string{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
    return true;
}

/// 0600 原子写入：临时文件以 O_CREAT|0600 创建，再 rename 覆盖目标。
bool write_secret_file(const fs::path& path, std::string_view text) {
    const std::string temporary = path.string() + ".tmp";
    const int fd = ::open(temporary.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return false;
    bool ok = true;
    std::size_t offset = 0;
    while (offset < text.size()) {
        const ssize_t written = ::write(fd, text.data() + offset, text.size() - offset);
        if (written <= 0) {
            ok = false;
            break;
        }
        offset += static_cast<std::size_t>(written);
    }
    const int close_rc = ::close(fd);
    if (close_rc != 0) ok = false;
    if (!ok) {
        ::unlink(temporary.c_str());
        return false;
    }
    if (::rename(temporary.c_str(), path.c_str()) != 0) {
        ::unlink(temporary.c_str());
        return false;
    }
    return true;
}

struct IdentityMaterial {
    TlsIdentity identity;
    std::string key_pem;
};

bool fill_identity(X509* cert, std::string_view device_id, std::string cert_pem,
                   IdentityMaterial* out, std::string* error) {
    const std::string subject_cn = name_attr(X509_get_subject_name(cert), NID_commonName);
    if (subject_cn != device_id) {
        *error = "keystore identity belongs to a different device id";
        return false;
    }
    EVP_PKEY* public_key = X509_get0_pubkey(cert);
    if (public_key == nullptr) {
        *error = openssl_error("certificate has no public key");
        return false;
    }
    IdentityMaterial material;
    material.identity.device_id = subject_cn;
    material.identity.alias = name_attr(X509_get_subject_name(cert), NID_organizationalUnitName);
    if (material.identity.alias.empty()) material.identity.alias = subject_cn;
    material.identity.certificate_pem = std::move(cert_pem);
    material.identity.fingerprint = cert_sha256(cert);
    material.identity.public_key_hash = spki_sha256(public_key);
    if (material.identity.fingerprint.size() != kTlsPinHexLength ||
        material.identity.public_key_hash.size() != kTlsPinHexLength) {
        *error = openssl_error("cannot derive certificate digests");
        return false;
    }
    *out = std::move(material);
    return true;
}

bool load_identity(const fs::path& cert_path, const fs::path& key_path,
                   std::string_view device_id, IdentityMaterial* out, std::string* error) {
    std::string cert_pem;
    std::string key_pem;
    if (!read_text_file(cert_path, &cert_pem) || !read_text_file(key_path, &key_pem)) {
        *error = "cannot read identity files from keystore";
        return false;
    }
    if (cert_pem.size() > kMaxCertificatePemBytes) {
        *error = "stored certificate exceeds maximum PEM size";
        return false;
    }
    BioPtr cert_bio{BIO_new_mem_buf(cert_pem.data(), static_cast<int>(cert_pem.size())), &BIO_free};
    BioPtr key_bio{BIO_new_mem_buf(key_pem.data(), static_cast<int>(key_pem.size())), &BIO_free};
    if (!cert_bio || !key_bio) {
        *error = openssl_error("cannot allocate PEM buffers");
        return false;
    }
    X509Ptr cert{PEM_read_bio_X509(cert_bio.get(), nullptr, nullptr, nullptr), &X509_free};
    PkeyPtr key{PEM_read_bio_PrivateKey(key_bio.get(), nullptr, nullptr, nullptr), &EVP_PKEY_free};
    if (!cert || !key) {
        *error = openssl_error("cannot parse stored identity");
        return false;
    }
    if (EVP_PKEY_eq(X509_get0_pubkey(cert.get()), key.get()) != 1) {
        *error = "stored private key does not match stored certificate";
        return false;
    }
    IdentityMaterial material;
    if (!fill_identity(cert.get(), device_id, std::move(cert_pem), &material, error)) return false;
    material.key_pem = std::move(key_pem);
    *out = std::move(material);
    return true;
}

bool generate_identity(std::string_view device_id, std::string_view alias,
                       IdentityMaterial* out, std::string* error) {
    PkeyPtr key{EVP_PKEY_Q_keygen(nullptr, nullptr, "EC", "P-256"), &EVP_PKEY_free};
    if (!key) {
        *error = openssl_error("ECDSA P-256 key generation failed");
        return false;
    }
    X509Ptr cert{X509_new(), &X509_free};
    if (!cert) {
        *error = openssl_error("cannot allocate certificate");
        return false;
    }
    if (X509_set_version(cert.get(), 2) != 1) {
        *error = openssl_error("cannot set certificate version");
        return false;
    }
    // 确定性序列号（由 device id 派生），避免随机数依赖并保持跨次生成可比。
    const auto serial_digest = base::sha256(std::string{"aster-cert-serial:"} + std::string{device_id});
    std::uint64_t serial = 0;
    for (std::size_t i = 0; i < 8u; ++i) serial = (serial << 8) | serial_digest.bytes[i];
    serial &= 0x7fffffffffffffffULL;
    if (serial == 0) serial = 1;
    if (ASN1_INTEGER_set_uint64(X509_get_serialNumber(cert.get()), serial) != 1) {
        *error = openssl_error("cannot set certificate serial");
        return false;
    }
    if (X509_gmtime_adj(X509_getm_notBefore(cert.get()), 0) == nullptr ||
        X509_gmtime_adj(X509_getm_notAfter(cert.get()), kCertValiditySeconds) == nullptr) {
        *error = openssl_error("cannot set certificate validity");
        return false;
    }
    X509_NAME* name = X509_get_subject_name(cert.get());
    if (X509_NAME_add_entry_by_txt(
            name, "CN", MBSTRING_UTF8,
            reinterpret_cast<const unsigned char*>(device_id.data()),
            static_cast<int>(device_id.size()), -1, 0) != 1) {
        *error = openssl_error("cannot set certificate subject");
        return false;
    }
    if (!alias.empty() &&
        X509_NAME_add_entry_by_txt(
            name, "OU", MBSTRING_UTF8,
            reinterpret_cast<const unsigned char*>(alias.data()),
            static_cast<int>(alias.size()), -1, 0) != 1) {
        *error = openssl_error("cannot set certificate alias");
        return false;
    }
    if (X509_set_issuer_name(cert.get(), name) != 1 ||
        X509_set_pubkey(cert.get(), key.get()) != 1 ||
        X509_sign(cert.get(), key.get(), EVP_sha256()) <= 0) {
        *error = openssl_error("cannot sign self-signed certificate");
        return false;
    }
    BioPtr cert_bio{BIO_new(BIO_s_mem()), &BIO_free};
    BioPtr key_bio{BIO_new(BIO_s_mem()), &BIO_free};
    if (!cert_bio || !key_bio) {
        *error = openssl_error("cannot allocate PEM output buffers");
        return false;
    }
    if (PEM_write_bio_X509(cert_bio.get(), cert.get()) != 1 ||
        PEM_write_bio_PKCS8PrivateKey(key_bio.get(), key.get(), nullptr, nullptr, 0, nullptr,
                                      nullptr) != 1) {
        *error = openssl_error("cannot encode identity as PEM");
        return false;
    }
    std::string cert_pem = bio_text(cert_bio.get());
    std::string key_pem = bio_text(key_bio.get());
    if (cert_pem.empty() || key_pem.empty()) {
        *error = "PEM encoding produced no output";
        return false;
    }
    if (cert_pem.size() > kMaxCertificatePemBytes) {
        *error = "certificate exceeds maximum PEM size";
        return false;
    }
    IdentityMaterial material;
    if (!fill_identity(cert.get(), device_id, std::move(cert_pem), &material, error)) return false;
    material.key_pem = std::move(key_pem);
    *out = std::move(material);
    return true;
}

int verify_allow_self_signed(int /*preverify_ok*/, X509_STORE_CTX* /*store_ctx*/) {
    // 自签证书的信任来自 ADR-017 的公钥固定（evaluate_tls_pin），而非 CA 链；
    // 握手完成后再按 SPKI SHA-256 校验，失败即丢弃连接（无明文回退）。
    return 1;
}

class OpenSslChannel final : public ITlsChannel {
public:
    OpenSslChannel(SSL* ssl, const lan::Socket& socket) noexcept
        : ssl_(ssl), socket_(&socket) {}
    ~OpenSslChannel() override {
        if (ssl_ != nullptr) SSL_free(ssl_);
    }
    OpenSslChannel(const OpenSslChannel&) = delete;
    OpenSslChannel& operator=(const OpenSslChannel&) = delete;

    bool write_all(std::string_view bytes, std::string* error) override {
        std::size_t offset = 0;
        while (offset < bytes.size()) {
            const std::size_t remaining = bytes.size() - offset;
            const int chunk = static_cast<int>(std::min(remaining, kPumpBufferBytes));
            const int written = SSL_write(ssl_, bytes.data() + offset, chunk);
            if (written > 0) {
                offset += static_cast<std::size_t>(written);
                if (!flush(error)) return false;
                continue;
            }
            const int err = SSL_get_error(ssl_, written);
            if (err == SSL_ERROR_WANT_WRITE) {
                if (!flush(error)) return false;
                continue;
            }
            if (err == SSL_ERROR_WANT_READ) {
                if (!flush(error) || !fill(error)) return false;
                continue;
            }
            *error = openssl_error("TLS write failed");
            return false;
        }
        return flush(error);
    }

    std::string read_all(std::string* error) override {
        std::string raw;
        std::size_t header_end = std::string::npos;
        std::size_t expected = 0;
        for (;;) {
            if (header_end != std::string::npos && raw.size() >= expected) break;
            char buffer[kPumpBufferBytes];
            const int got = SSL_read(ssl_, buffer, static_cast<int>(sizeof buffer));
            if (got > 0) {
                raw.append(buffer, static_cast<std::size_t>(got));
                if (raw.size() > lan::kMaxHttpMessageBytes) {
                    *error = "message exceeds bounded size";
                    return {};
                }
                if (header_end == std::string::npos) {
                    const std::size_t pos = raw.find("\r\n\r\n");
                    if (pos != std::string::npos) {
                        header_end = pos + 4u;
                        expected = header_end + lan::parse_content_length(raw.substr(0, header_end));
                        if (expected > lan::kMaxHttpMessageBytes) {
                            *error = "message exceeds bounded size";
                            return {};
                        }
                    }
                }
                continue;
            }
            const int err = SSL_get_error(ssl_, got);
            if (err == SSL_ERROR_WANT_READ) {
                if (!flush(error) || !fill(error)) return {};
                continue;
            }
            if (err == SSL_ERROR_WANT_WRITE) {
                if (!flush(error)) return {};
                continue;
            }
            if (err == SSL_ERROR_ZERO_RETURN) break;
            *error = openssl_error("TLS read failed");
            return {};
        }
        if (header_end == std::string::npos || raw.size() < expected) {
            *error = "incomplete HTTP message";
            return {};
        }
        return raw.substr(0, expected);
    }

    TlsVerdict verdict() const noexcept override { return verdict_; }
    void set_verdict(TlsVerdict verdict) noexcept { verdict_ = verdict; }

    SSL* ssl() const noexcept { return ssl_; }

    bool flush(std::string* error) {
        BIO* write_bio = SSL_get_wbio(ssl_);
        while (BIO_ctrl_pending(write_bio) > 0) {
            char buffer[kPumpBufferBytes];
            const int got = BIO_read(write_bio, buffer, static_cast<int>(sizeof buffer));
            if (got <= 0) break;
            if (!lan::send_all(*socket_, std::string_view{buffer, static_cast<std::size_t>(got)},
                               error)) {
                return false;
            }
        }
        return true;
    }

    bool fill(std::string* error) {
        std::string bytes;
        if (!lan::receive_some(*socket_, &bytes, error)) return false;
        BIO* read_bio = SSL_get_rbio(ssl_);
        const int written = BIO_write(read_bio, bytes.data(), static_cast<int>(bytes.size()));
        if (written <= 0 || static_cast<std::size_t>(written) != bytes.size()) {
            *error = "TLS: cannot buffer peer bytes";
            return false;
        }
        return true;
    }

private:
    SSL* ssl_{nullptr};
    const lan::Socket* socket_{nullptr};
    TlsVerdict verdict_{TlsVerdict::HandshakeFailed};
};

bool pump_handshake(OpenSslChannel& channel, std::string* error) {
    SSL* ssl = channel.ssl();
    for (;;) {
        const int rc = SSL_do_handshake(ssl);
        if (rc == 1) break;
        const int err = SSL_get_error(ssl, rc);
        if (err == SSL_ERROR_WANT_READ) {
            if (!channel.flush(error)) return false;
            if (!channel.fill(error)) return false;
            continue;
        }
        if (err == SSL_ERROR_WANT_WRITE) {
            if (!channel.flush(error)) return false;
            continue;
        }
        std::string ignored;
        channel.flush(&ignored);   // 尽量把 alert 发给对端，不覆盖真实错误
        *error = openssl_error("TLS handshake failed");
        return false;
    }
    return channel.flush(error);
}

std::unique_ptr<ITlsChannel> perform_handshake(const IdentityMaterial& local,
                                              const lan::Socket& socket, bool server,
                                              const TlsPeerPolicy& policy, TlsIdentity* peer_out,
                                              std::string* error) {
    CtxPtr ctx{SSL_CTX_new(server ? TLS_server_method() : TLS_client_method()), &SSL_CTX_free};
    if (!ctx) {
        *error = openssl_error("cannot create TLS context");
        return nullptr;
    }
    if (SSL_CTX_set_min_proto_version(ctx.get(), TLS1_3_VERSION) != 1 ||
        SSL_CTX_set_ciphersuites(ctx.get(), kCipherSuites) != 1) {
        *error = openssl_error("cannot enforce TLS 1.3 contract");
        return nullptr;
    }
    SSL_CTX_set_options(ctx.get(), SSL_OP_NO_COMPRESSION | SSL_OP_NO_RENEGOTIATION);
    {
        const std::string& cert_pem = local.identity.certificate_pem;
        BioPtr cert_bio{BIO_new_mem_buf(cert_pem.data(), static_cast<int>(cert_pem.size())),
                        &BIO_free};
        X509Ptr cert{PEM_read_bio_X509(cert_bio.get(), nullptr, nullptr, nullptr), &X509_free};
        if (!cert || SSL_CTX_use_certificate(ctx.get(), cert.get()) != 1) {
            *error = openssl_error("cannot load local certificate");
            return nullptr;
        }
        const std::string& key_pem = local.key_pem;
        BioPtr key_bio{BIO_new_mem_buf(key_pem.data(), static_cast<int>(key_pem.size())),
                       &BIO_free};
        PkeyPtr key{PEM_read_bio_PrivateKey(key_bio.get(), nullptr, nullptr, nullptr),
                    &EVP_PKEY_free};
        if (!key || SSL_CTX_use_PrivateKey(ctx.get(), key.get()) != 1 ||
            SSL_CTX_check_private_key(ctx.get()) != 1) {
            *error = openssl_error("cannot load local private key");
            return nullptr;
        }
    }
    SSL_CTX_set_verify(ctx.get(), SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT,
                       verify_allow_self_signed);
    SslPtr ssl{SSL_new(ctx.get()), &SSL_free};
    if (!ssl) {
        *error = openssl_error("cannot allocate TLS session");
        return nullptr;
    }
    BIO* read_bio = BIO_new(BIO_s_mem());
    BIO* write_bio = BIO_new(BIO_s_mem());
    if (read_bio == nullptr || write_bio == nullptr) {
        BIO_free(read_bio);
        BIO_free(write_bio);
        *error = "cannot allocate TLS transport buffers";
        return nullptr;
    }
    SSL_set_bio(ssl.get(), read_bio, write_bio);   // SSL 接管两个 BIO 的所有权
    if (server) {
        SSL_set_accept_state(ssl.get());
    } else {
        SSL_set_connect_state(ssl.get());
    }
    std::unique_ptr<OpenSslChannel> channel{
        new OpenSslChannel(ssl.release(), socket)};
    if (!pump_handshake(*channel, error)) return nullptr;
    SSL* raw = channel->ssl();
    if (SSL_version(raw) != TLS1_3_VERSION) {
        *error = "TLS: negotiated protocol is not TLS 1.3";
        return nullptr;
    }
    X509* peer_raw = SSL_get1_peer_certificate(raw);
    if (peer_raw == nullptr) {
        *error = "TLS: peer presented no certificate";
        return nullptr;
    }
    X509Ptr peer_cert{peer_raw, &X509_free};
    EVP_PKEY* peer_key = X509_get0_pubkey(peer_cert.get());
    if (peer_key == nullptr || EVP_PKEY_is_a(peer_key, "EC") != 1 ||
        EVP_PKEY_get_bits(peer_key) != 256) {
        *error = "TLS: peer certificate key is not ECDSA P-256";
        return nullptr;
    }
    const std::string pin = spki_sha256(peer_key);
    const TlsVerdict verdict = evaluate_tls_pin(pin, policy);
    if (verdict != TlsVerdict::Allow && verdict != TlsVerdict::FirstContact) {
        *error = std::string{"TLS peer rejected: "} + std::string{tls_verdict_name(verdict)};
        return nullptr;
    }
    if (peer_out != nullptr) {
        TlsIdentity peer;
        peer.device_id = name_attr(X509_get_subject_name(peer_cert.get()), NID_commonName);
        peer.alias = name_attr(X509_get_subject_name(peer_cert.get()), NID_organizationalUnitName);
        if (peer.alias.empty()) peer.alias = peer.device_id;
        peer.fingerprint = cert_sha256(peer_cert.get());
        peer.public_key_hash = pin;
        BioPtr pem{BIO_new(BIO_s_mem()), &BIO_free};
        if (pem && PEM_write_bio_X509(pem.get(), peer_cert.get()) == 1) {
            peer.certificate_pem = bio_text(pem.get());
        }
        *peer_out = std::move(peer);
    }
    channel->set_verdict(verdict);
    return channel;
}

class OpenSslBackend final : public ITlsBackend {
public:
    explicit OpenSslBackend(std::string keystore_dir) : dir_(std::move(keystore_dir)) {}

    std::string backend_name() const noexcept override { return "system-openssl"; }
    std::string keystore_name() const noexcept override { return "file-0600"; }

    bool ensure_identity(std::string_view device_id, std::string_view alias, TlsIdentity* out,
                         std::string* error) override {
        if (!valid_device_id(device_id)) {
            *error = "invalid device id (allowed: [A-Za-z0-9._-], max 64 chars)";
            return false;
        }
        if (out == nullptr) {
            *error = "missing identity output";
            return false;
        }
        std::error_code ec;
        fs::create_directories(dir_, ec);
        if (ec) {
            *error = "cannot create keystore directory: " + ec.message();
            return false;
        }
        fs::permissions(dir_, fs::perms::owner_all, fs::perm_options::replace, ec);
        const fs::path base_dir{dir_};
        const fs::path cert_path = base_dir / (std::string{device_id} + ".crt.pem");
        const fs::path key_path = base_dir / (std::string{device_id} + ".key.pem");
        const bool have_cert = fs::exists(cert_path, ec);
        const bool have_key = fs::exists(key_path, ec);
        IdentityMaterial material;
        if (have_cert && have_key) {
            if (!load_identity(cert_path, key_path, device_id, &material, error)) return false;
        } else if (have_cert || have_key) {
            *error = "incomplete identity material in keystore (cert or key missing)";
            return false;
        } else {
            const std::string display_alias =
                alias.empty() ? std::string{device_id} : std::string{alias};
            if (!generate_identity(device_id, display_alias, &material, error)) return false;
            if (!write_secret_file(cert_path, material.identity.certificate_pem)) {
                *error = "cannot write certificate into keystore";
                return false;
            }
            if (!write_secret_file(key_path, material.key_pem)) {
                ::unlink(cert_path.c_str());
                *error = "cannot write private key into keystore";
                return false;
            }
        }
        material_ = std::move(material);
        has_material_ = true;
        *out = material_.identity;
        return true;
    }

    std::unique_ptr<ITlsChannel> client_handshake(const lan::Socket& socket,
                                                  const TlsPeerPolicy& policy, TlsIdentity* peer,
                                                  std::string* error) override {
        return handshake(socket, false, policy, peer, error);
    }

    std::unique_ptr<ITlsChannel> server_handshake(const lan::Socket& socket,
                                                  const TlsPeerPolicy& policy, TlsIdentity* peer,
                                                  std::string* error) override {
        return handshake(socket, true, policy, peer, error);
    }

private:
    std::unique_ptr<ITlsChannel> handshake(const lan::Socket& socket, bool server,
                                           const TlsPeerPolicy& policy, TlsIdentity* peer,
                                           std::string* error) {
        if (!has_material_) {
            *error = "no local TLS identity loaded (call ensure_identity first)";
            return nullptr;
        }
        return perform_handshake(material_, socket, server, policy, peer, error);
    }

    std::string dir_;
    IdentityMaterial material_;
    bool has_material_{false};
};

} // namespace

std::unique_ptr<ITlsBackend> make_tls_backend(std::string keystore_dir) {
    return std::make_unique<OpenSslBackend>(std::move(keystore_dir));
}

} // namespace aster::sync::platform
