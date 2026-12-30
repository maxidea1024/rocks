#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <IgnisCore/Estimate/BakeTexelPoint.h>

namespace rocks::ignis {

// 경로의 첫 정점이다(Docs/Design/Ignis 14.10.9절). 양면 texel의 뒷면은 FlippedBakePathStart로
// 만든다.
struct BakePathStart {
    Vec3 position;
    // 굽는 반구 쪽 단위 벡터다.
    Vec3 geometricNormal;
    Vec3 shadingNormal;
    uint32 component = 0;
    uint32 lod = 0;
    // 양면 texel의 뒷면이다. 뒤쪽에서 오는 빛을 앞쪽 방향의 빛으로 저장한다(UE
    // LightingSystem.cpp:2607).
    bool isFlipped = false;
};

// texel 표본점의 앞면이다. component는 BakeTraceScene::ComponentOf 값이다.
inline BakePathStart BakePathStartOf(const BakeTexelPoint& point, uint32 component,
                                     uint32 lod) noexcept {
    return BakePathStart{.position = point.position,
                         .geometricNormal = point.geometricNormal,
                         .shadingNormal = point.shadingNormal,
                         .component = component,
                         .lod = lod};
}

// 같은 점의 반대쪽 면이다.
inline BakePathStart FlippedBakePathStart(BakePathStart start) noexcept {
    start.geometricNormal = -start.geometricNormal;
    start.shadingNormal = -start.shadingNormal;
    start.isFlipped = !start.isFlipped;
    return start;
}

} // namespace rocks::ignis
