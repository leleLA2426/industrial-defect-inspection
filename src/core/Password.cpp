#include "Password.h"
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#else
#include <openssl/evp.h>
#endif
#include <QRandomGenerator>
#include <QStringList>
#include <array>
#include <stdexcept>

namespace {
constexpr int iterations = 600000;
constexpr int keyBytes = 32;

QByteArray derive(const QString& password, const QByteArray& salt)
{
    // Qt 5.12 没有 QPasswordDigestor。沿用原有 UTF-8 输入及 PBKDF2 格式。
    auto bytes = password.toUtf8();
    QByteArray key(keyBytes, 0);
#ifdef _WIN32
    auto saltBytes = salt;
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) < 0)
        throw std::runtime_error("无法打开 SHA-256 提供程序");
    const auto status = BCryptDeriveKeyPBKDF2(alg, reinterpret_cast<PUCHAR>(bytes.data()), bytes.size(),
        reinterpret_cast<PUCHAR>(saltBytes.data()), saltBytes.size(), iterations,
        reinterpret_cast<PUCHAR>(key.data()), keyBytes, 0);
    BCryptCloseAlgorithmProvider(alg, 0);
    if (status < 0) throw std::runtime_error("密码派生失败");
#else
    if (PKCS5_PBKDF2_HMAC(bytes.constData(), bytes.size(),
        reinterpret_cast<const unsigned char*>(salt.constData()), salt.size(), iterations,
        EVP_sha256(), keyBytes, reinterpret_cast<unsigned char*>(key.data())) != 1)
        throw std::runtime_error("密码派生失败");
#endif
    return key;
}
} // namespace

QString Password::encode(const QString& password)
{
    if (password.isEmpty()) throw std::invalid_argument("密码不能为空");
    std::array<quint32, 4> random{};
    QRandomGenerator::system()->fillRange(random.data(), random.size());
    const QByteArray salt(reinterpret_cast<const char*>(random.data()), int(sizeof(random)));
    return QString("pbkdf2-sha256$%1$%2$%3").arg(iterations)
        .arg(QString::fromLatin1(salt.toHex()), QString::fromLatin1(derive(password, salt).toHex()));
}

bool Password::verify(const QString& password, const QString& encoded)
{
    const auto fields = encoded.split('$');
    const auto salt = QByteArray::fromHex(fields.value(2).toLatin1());
    const auto key = QByteArray::fromHex(fields.value(3).toLatin1());
    const bool valid = fields.size() == 4 && fields[0] == "pbkdf2-sha256" &&
        fields[1] == QString::number(iterations) && salt.size() == 16 && key.size() == keyBytes &&
        fields[2] == QString::fromLatin1(salt.toHex()) && fields[3] == QString::fromLatin1(key.toHex());
    // 未知账号和无效存储格式也执行同样的派生。逐字节累计差异，不在首个不同字节返回。
    const auto computed = derive(password, valid ? salt : QByteArray(16, 0));
    const auto expected = valid ? key : QByteArray(keyBytes, 0);
    unsigned difference = 0;
    for (int i = 0; i < keyBytes; ++i)
        difference |= static_cast<unsigned char>(computed[i] ^ expected[i]);
    return valid && !password.isEmpty() && difference == 0;
}
