#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks::ignis {

// 표본점이 메시에 없는 광선(볼륨·하늘 capture)의 컴포넌트 번호다.
inline constexpr uint32 BakeNoComponent = NumericLimits<uint32>::Max();

// 굽기 광선 하나다(Docs/Design/Ignis 14.10.8절). 시작점은 OffsetBakeRayOrigin으로 민 값이다.
struct BakeRay {
    Vec3 origin;
    // 단위 벡터다.
    Vec3 direction;
    float maxDistance = 0.0f;
    // 이보다 가까운 표면은 없는 것으로 친다. 하늘 광선(BakeRayQuery::TraceVisible)만 본다.
    float minDistance = 0.0f;
    // 표본점의 컴포넌트 번호(BakeTraceScene::ComponentOf)와 LOD다. LOD 거르기가 쓴다.
    uint32 component = BakeNoComponent;
    uint32 lod = 0;
    // 광원에서 표면 쪽으로 가는 광선이다(그림자 깊이 맵). DirectShadow의 앞뒤 판정을 뒤집는다(UE
    // LIGHTRAY_FLIP_SIDEDNESS).
    bool isFromLight = false;
};

} // namespace rocks::ignis
