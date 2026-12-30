#include "Password.h"
#include <QPasswordDigestor>
#include <QRandomGenerator>
#include <QStringList>
#include <array>
#include <stdexcept>

namespace {
constexpr int iterations = 600000;
constexpr int keyBytes = 32;

QByteArray derive(const QString& password, const QByteArray& salt)
{
    const auto key = QPasswordDigestor::deriveKeyPbkdf2(
        QCryptographicHash::Sha256, password.toUtf8(), salt, iterations, keyBytes);
    if (key.size() != keyBytes) throw std::runtime_error("密码派生失败");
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
