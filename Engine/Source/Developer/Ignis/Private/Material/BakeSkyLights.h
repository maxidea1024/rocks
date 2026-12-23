#pragma once

#include <Core/Math/Vector3.h>
#include <RenderData/RenderLightDesc.h>

// sky 재질의 대기·광원 문맥 값 가운데 자리와 관계없는 값이다(Docs/Design/Ignis 14.14.4·14.14.5절).
// 방향은 모두 광원 쪽 단위 벡터(world)이고, 노출을 곱하기 전이다.
namespace rocks::bake_material {

struct BakeSkyLights {
    // 주 directional이다. 없으면 (0, 0, 1)과 0이다.
    Vec3d mainDirection = Vec3d::UnitZ();
    Vec3d mainIlluminance;
    // 대기 광원마다의 방향과 지면 투과율 뒤의 조도다.
    Vec3d directions[render::RenderAtmosphereLightCount] = {Vec3d::UnitZ(), Vec3d::UnitZ()};
    Vec3d groundIlluminance[render::RenderAtmosphereLightCount];
    // 대기가 주는 고른 하늘빛이다.
    Vec3d distantLight;
};

} // namespace rocks::bake_material
