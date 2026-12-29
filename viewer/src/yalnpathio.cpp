#include "../include/yalnpathio.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>

#include <cmath>

namespace
{
bool setError(QString* error, const QString& text)
{
    if (error != nullptr)
    {
        *error = text;
    }
    return false;
}

bool readNumber(const QJsonValue& value, double& out)
{
    if (!value.isDouble())
    {
        return false;
    }
    out = value.toDouble();
    return std::isfinite(out);
}

bool parseVec3(const QJsonValue& value, glm::vec3& out, QString* error,
               const QString& where)
{
    if (value.isArray())
    {
        const QJsonArray arr = value.toArray();
        if (arr.size() != 3)
        {
            return setError(error, where + QString::fromUtf8(" 需要 3 个数字 [x, y, z]"));
        }
        double v[3];
        for (int i = 0; i < 3; ++i)
        {
            if (!readNumber(arr[i], v[i]))
            {
                return setError(error, where + QString::fromUtf8(" 含无效数字"));
            }
        }
        out = glm::vec3(static_cast<float>(v[0]), static_cast<float>(v[1]),
                        static_cast<float>(v[2]));
        return true;
    }
    if (value.isObject())
    {
        const QJsonObject obj = value.toObject();
        double v[3];
        const char* keys[3] = { "x", "y", "z" };
        for (int i = 0; i < 3; ++i)
        {
            if (!readNumber(obj.value(keys[i]), v[i]))
            {
                return setError(error, where + QString::fromUtf8(" 缺少或无效分量 ") + keys[i]);
            }
        }
        out = glm::vec3(static_cast<float>(v[0]), static_cast<float>(v[1]),
                        static_cast<float>(v[2]));
        return true;
    }
    return setError(error, where + QString::fromUtf8(" 需要数组 [x,y,z] 或对象 {x,y,z}"));
}

bool parseQuat(const QJsonValue& value, YalnQuat& out, QString* error,
               const QString& where)
{
    double v[4] = { 1.0, 0.0, 0.0, 0.0 };  // w, x, y, z
    if (value.isArray())
    {
        const QJsonArray arr = value.toArray();
        if (arr.size() != 4)
        {
            return setError(error, where + QString::fromUtf8(" 需要 4 个数字 [w, x, y, z]"));
        }
        for (int i = 0; i < 4; ++i)
        {
            if (!readNumber(arr[i], v[i]))
            {
                return setError(error, where + QString::fromUtf8(" 含无效数字"));
            }
        }
    }
    else if (value.isObject())
    {
        const QJsonObject obj = value.toObject();
        const char* keys[4] = { "w", "x", "y", "z" };
        for (int i = 0; i < 4; ++i)
        {
            if (!readNumber(obj.value(keys[i]), v[i]))
            {
                return setError(error, where + QString::fromUtf8(" 缺少或无效分量 ") + keys[i]);
            }
        }
    }
    else
    {
        return setError(error, where + QString::fromUtf8(" 需要数组 [w,x,y,z] 或对象 {w,x,y,z}"));
    }

    out = YalnQuat(static_cast<float>(v[0]), static_cast<float>(v[1]),
                   static_cast<float>(v[2]), static_cast<float>(v[3]));
    if (out.norm() < 1e-4f)
    {
        return setError(error, where + QString::fromUtf8(" 四元数模长接近 0"));
    }
    out.normalize();
    return true;
}

QJsonArray vec3ToJson(const glm::vec3& v)
{
    return QJsonArray{ v.x, v.y, v.z };
}

QJsonObject quatToJson(const YalnQuat& q)
{
    QJsonObject obj;
    obj.insert("w", q.w());
    obj.insert("x", q.x());
    obj.insert("y", q.y());
    obj.insert("z", q.z());
    return obj;
}
}  // namespace

bool YalnPathIO::fromJson(const QByteArray& json, YalnPathDocument& out,
                          QString* error)
{
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError)
    {
        return setError(error, QString::fromUtf8("JSON 解析失败（偏移 %1）：%2")
                                   .arg(parseError.offset)
                                   .arg(parseError.errorString()));
    }
    if (!doc.isObject())
    {
        return setError(error, QString::fromUtf8("路径文件根节点必须是 JSON 对象"));
    }
    const QJsonObject root = doc.object();
    if (!root.value("waypoints").isArray())
    {
        return setError(error, QString::fromUtf8("缺少 waypoints 数组"));
    }

    YalnPathDocument parsed;
    double speed = parsed.linearSpeed;
    double angSpeed = parsed.angularSpeedDeg;
    if (root.value("linearSpeed").isDouble() &&
        readNumber(root.value("linearSpeed"), speed) && speed >= 0.0)
    {
        parsed.linearSpeed = static_cast<float>(speed);
    }
    if (root.value("angularSpeedDeg").isDouble() &&
        readNumber(root.value("angularSpeedDeg"), angSpeed) && angSpeed >= 0.0)
    {
        parsed.angularSpeedDeg = static_cast<float>(angSpeed);
    }
    if (root.value("looping").isBool())
    {
        parsed.looping = root.value("looping").toBool();
    }
    if (!root.value("angularVelocityQuat").isUndefined() &&
        !parseQuat(root.value("angularVelocityQuat"), parsed.angularVelocity,
                   error, QString::fromUtf8("angularVelocityQuat")))
    {
        return false;
    }

    const QJsonArray wps = root.value("waypoints").toArray();
    for (int i = 0; i < wps.size(); ++i)
    {
        const QString where = QString::fromUtf8("路径点 #%1").arg(i);
        if (!wps[i].isObject())
        {
            return setError(error, where + QString::fromUtf8(" 必须是对象"));
        }
        const QJsonObject wpObj = wps[i].toObject();
        YalnPathWaypoint wp;
        if (!parseVec3(wpObj.value("position"), wp.position, error,
                       where + QString::fromUtf8(" position")))
        {
            return false;
        }
        if (!wpObj.value("orientation").isUndefined() &&
            !parseQuat(wpObj.value("orientation"), wp.orientation, error,
                       where + QString::fromUtf8(" orientation")))
        {
            return false;
        }
        double wpSpeed = 0.0;
        if (!wpObj.value("speed").isUndefined())
        {
            if (!readNumber(wpObj.value("speed"), wpSpeed) || wpSpeed < 0.0)
            {
                return setError(error, where + QString::fromUtf8(" speed 必须是非负数字"));
            }
            wp.speed = static_cast<float>(wpSpeed);
        }
        parsed.waypoints.push_back(wp);
    }

    out = std::move(parsed);
    return true;
}

bool YalnPathIO::loadFile(const QString& filePath, YalnPathDocument& out,
                          QString* error)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        return setError(error, QString::fromUtf8("无法打开路径文件：%1").arg(file.errorString()));
    }
    return fromJson(file.readAll(), out, error);
}

QByteArray YalnPathIO::toJson(const YalnPathDocument& doc)
{
    QJsonObject root;
    root.insert("version", 1);
    root.insert("linearSpeed", doc.linearSpeed);
    root.insert("angularSpeedDeg", doc.angularSpeedDeg);
    root.insert("angularVelocityQuat", quatToJson(doc.angularVelocity));
    root.insert("looping", doc.looping);

    QJsonArray wps;
    for (const auto& wp : doc.waypoints)
    {
        QJsonObject obj;
        obj.insert("position", vec3ToJson(wp.position));
        obj.insert("orientation", quatToJson(wp.orientation));
        if (wp.speed > 0.0f)
        {
            obj.insert("speed", wp.speed);
        }
        wps.append(obj);
    }
    root.insert("waypoints", wps);
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

bool YalnPathIO::saveFile(const QString& filePath, const YalnPathDocument& doc,
                          QString* error)
{
    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate))
    {
        return setError(error, QString::fromUtf8("无法写入路径文件：%1").arg(file.errorString()));
    }
    const QByteArray json = toJson(doc);
    if (file.write(json) != json.size())
    {
        return setError(error, QString::fromUtf8("写入路径文件失败：%1").arg(file.errorString()));
    }
    return true;
}
