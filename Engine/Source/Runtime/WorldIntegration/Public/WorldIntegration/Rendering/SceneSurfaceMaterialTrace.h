#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Object/ObjectHandle.h>
#include <World/WorldSettingsValues.h>

namespace rocks {

// 광선이 맞은 메시 표면의 물리 재질을 묻는 요청이다(RenderSceneSubsystem::
// RequestSurfaceMaterialTrace — Docs/Design/MaterialSystem 21.7절). 머티리얼 그래프의 물리 재질
// 출력을 GPU에서 그 자리에 그려 읽는다.
struct SceneSurfaceMaterialTrace {
    // 맞을 수 있는 메시 컴포넌트다(부르는 동안만 유효하면 된다). 장면에 없는 것은 건너뛴다.
    Span<const ObjectHandle> components;
    // 광선의 시작점이다(월드 cm). 물리 trace가 맞은 점을 그대로 주어도 된다.
    Vec3d start;
    // 광선의 방향이다. 단위 벡터가 아니어도 된다.
    Vec3d direction;
    // 답을 찾는 거리다(cm).
    double maxDistance = HalfWorldMax;
};

} // namespace rocks
