#pragma once
#include <QString>

// 只负责密码派生与校验。返回值包含算法、迭代数、盐和派生密钥，无需单独存盐。
namespace Password {
QString encode(const QString& password);
bool verify(const QString& password, const QString& encoded);
}
