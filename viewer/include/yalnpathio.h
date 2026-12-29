#ifndef YALN_PATH_IO_H
#define YALN_PATH_IO_H

#include <QByteArray>
#include <QString>
#include <vector>

#include "yalnmath.h"
#include "yalnpathcamera.h"

// ============================================================================
//  YalnPathDocument —— 可导入/导出的完整路径配置（路径点 + 全局播放参数）
// ============================================================================
struct YalnPathDocument
{
    std::vector<YalnPathWaypoint> waypoints;
    float      linearSpeed      = 10.0f;
    float      angularSpeedDeg  = 90.0f;
    YalnQuat   angularVelocity  = YalnQuat::Identity();
    bool       looping          = true;
};

// ============================================================================
//  YalnPathIO —— 路径 JSON 读写入口（基于 Qt QJsonDocument，无额外依赖）
//
//  JSON 格式见 docs/village_tour_path.json：
//    linearSpeed / angularSpeedDeg / angularVelocityQuat / looping / waypoints
//  四元数支持 {"w":...,"x":...,"y":...,"z":...} 与 [w,x,y,z] 两种写法。
// ============================================================================
class YalnPathIO
{
public:
    static bool loadFile(const QString& filePath, YalnPathDocument& out,
                         QString* error = nullptr);
    static bool saveFile(const QString& filePath, const YalnPathDocument& doc,
                         QString* error = nullptr);

    static bool fromJson(const QByteArray& json, YalnPathDocument& out,
                         QString* error = nullptr);
    static QByteArray toJson(const YalnPathDocument& doc);
};

#endif // YALN_PATH_IO_H
