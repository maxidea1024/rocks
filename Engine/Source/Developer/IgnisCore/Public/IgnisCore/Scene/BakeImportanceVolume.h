#pragma once

#include <Core/Math/VolumeShape.h>
#include <StaticLighting/LightBakeKey.h>

namespace rocks {

// 굽기 중요도 볼륨이다(Docs/Design/Ignis 14.8.2·14.8.3절). 형상은 장면 원점 기준이다.
struct BakeImportanceVolume {
    LightBakeKey key;
    VolumeShape shape;
};

} // namespace rocks
