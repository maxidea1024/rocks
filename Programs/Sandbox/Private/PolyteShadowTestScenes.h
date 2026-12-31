#pragma once

#include "PolyteTestShape.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>

namespace sandbox {

// 시험의 구가 쓰는 섹션 상태의 묶음이다. 구의 위쪽 절반이 섹션 0, 아래쪽이 1이다. 머티리얼 섹션과
// 변위 섹션에는 셰이더가 없다. 그런 섹션은 고정 기능이 밀지 않은 모양으로 대신 그려야 한다.
enum class PolyteShadowSections : rocks::uint32 {
    Whole,
    // 위쪽이 없다. 다음 것은 아래쪽이 양면이다.
    Open,
    OpenTwoSided,
    // 위쪽의 castShadow가 꺼졌다. 물체 전체를 양면으로 드리운다(castShadowTwoSided).
    OpenNoShadow,
    // 위쪽은 머티리얼 섹션, 아래쪽은 변위 섹션이다.
    Unshaded,
    Displaced,
    // 아래쪽만 변위 섹션이다. 한 cluster에 두 섹션이 섞인다.
    HalfDisplaced,
    Count
};

// 섹션 상태 표다. 묶음마다 PolyteTestShape::SectionCount개다(PolyteVisibilityLayout.h의 bit).
rocks::Span<const rocks::uint32> PolyteShadowSectionStates() noexcept;

// 표가 쓰는 셰이딩 bin의 수다. 0번을 포함한다.
inline constexpr rocks::uint32 PolyteShadowTestBins = 3;

// 가상 그림자에 그리는 구 하나다.
struct PolyteShadowInstance {
    // 가운데는 PolytePlace(0, 0)에서 잰 자리(cm)다.
    rocks::Vec3d offset;
    // 반지름 100 cm 구의 배율이다. 음수면 거울로 뒤집는다.
    double scale = 1.0;
    // 0은 삼각형, 1은 거친 단계가 voxel인 구다.
    rocks::uint32 mesh = 0;
    bool still = false;
    double slack = 0.0;
    // 흔들림이 거리로 꺼지는 물체의 끄는 거리(cm)다. 방향광의 성긴 단계에서만 정적이다.
    double offsetDisableDistance = 0.0;
    PolyteShadowSections sections = PolyteShadowSections::Whole;

    bool IsOpen() const noexcept {
        return sections == PolyteShadowSections::Open ||
               sections == PolyteShadowSections::OpenTwoSided ||
               sections == PolyteShadowSections::OpenNoShadow;
    }

    // 안쪽 면도 그림자를 드리우는가다.
    bool IsTwoSided() const noexcept {
        return sections == PolyteShadowSections::OpenTwoSided ||
               sections == PolyteShadowSections::OpenNoShadow;
    }
};

// 막는 물체를 보는 장면에서 앞의 이만큼이 막는 구다.
inline constexpr rocks::uint32 PolyteShadowOccluderCount = 2;

// 시험 하나의 장면과 방법이다.
struct PolyteShadowMode {
    const char* area = "";
    rocks::Span<const PolyteShadowInstance> instances;
    // 그림자가 요청한 page만 올린다. 아니면 모두 올린 뒤에 시작한다.
    bool loadsOnDemand = false;
    bool occlusion = false;
    // 같은 장면을 하드웨어, compute, 둘을 섞은 방식으로 그려 서로 견준다.
    bool rasters = false;
    // 카메라가 구들에서 떨어진 거리다. 0이 아니면 방향광의 맵이 구에 닿지 않는다.
    rocks::Vec3d cameraOffset = {};
    // cluster를 고르는 오차의 한계(texel)다. 작을수록 삼각형이 작아져 compute로 그리는 것이 많다.
    float maxPixelsPerEdge = 1.0f;
};

rocks::Span<const PolyteShadowMode> PolyteShadowModes() noexcept;

} // namespace sandbox
