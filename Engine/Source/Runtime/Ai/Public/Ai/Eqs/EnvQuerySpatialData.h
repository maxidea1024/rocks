#pragma once

#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// context 값 하나의 위치와 회전이다(UE FEnvQuerySpatialData — Docs/Design/AiRuntime 11.5절).
//
// 사용 예:
//   Array<EnvQuerySpatialData> centers(allocator);
//   if (instance.PrepareContext(centerContext, centers)) { const Vec3d at = centers[0].location; }
struct EnvQuerySpatialData {
    Vec3d location{};
    Rotator<double> rotation{};
};

} // namespace rocks
