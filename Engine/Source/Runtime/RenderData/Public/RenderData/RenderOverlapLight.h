#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderLightDesc.h>

// 보기 모드 Stationary Light Overlap이 세는 광원 하나다(Docs/Design/Ignis 14.19.4절). 편집기가
// 목록을 만들어 장면에 넘긴다(SceneChangeList::stationaryLightOverlap). 숨긴 광원도 굽기에서 채널을
// 차지하므로 넣는다. 검은 광원은 화면에서 세지 않으므로 넣지 않는다.
namespace rocks::render {

struct RenderOverlapLight {
    RenderLightKind kind = RenderLightKind::Point;
    // 월드 위치(cm)다. Directional은 보지 않는다.
    Vec3d position;
    // 빛이 나아가는 단위 방향이다. Spot만 본다.
    Vec3d direction{0.0, 0.0, -1.0};
    // 감쇠 반지름(cm)이다. Directional은 보지 않는다.
    double attenuationRadius = 0.0;
    // 바깥 원뿔 반각의 cos이다. Spot만 본다.
    float cosOuterConeAngle = RenderPointLightCosOuterCone;
    // 그림자맵 채널(0–3)이다. 받지 못한 광원은 RenderNoShadowMapChannel이다.
    int32 shadowMapChannel = RenderNoShadowMapChannel;

    bool operator==(const RenderOverlapLight&) const noexcept = default;
};

} // namespace rocks::render
