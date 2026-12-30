#pragma once

#include "MaterialSceneInstanceGroups.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>

// 장면 IG와 SM을 광선 추적 장면의 법선으로 그린 run의 대조다(Docs/Design/RayScene 4.9·4.10절,
// RT5c). 낱개 메시와 인스턴스 묶음, 구운 메시와 휜 스플라인 메시를 견준다. run은
// InstanceGroupSceneReadback::Frame의 sceneColor와 ray 값만 채운다.
namespace sandbox {

// 한 프레임에 빌드하고 갱신한 BLAS 수다.
struct InstanceRayExpectation {
    rocks::uint32 built = 0;
    rocks::uint32 updated = 0;
};

// (a) 프레임마다 두 run의 법선이 같다(물체의 경계는 조금 다를 수 있다). (b) 광선 추적 장면에 넣은
// 인스턴스의 수가 같다. (c) actual이 빌드하고 갱신한 BLAS의 수가 counts와 같다. (d) 그림이 프레임
// 사이에서 바뀐다.
void CheckInstanceSceneRays(const char* name, const InstanceGroupSceneReadback& expected,
                            const InstanceGroupSceneReadback& actual,
                            rocks::Span<const InstanceRayExpectation> counts,
                            InstanceGroupSceneCheck check) noexcept;

// 장면 IG의 묶음 셋은 메시의 BLAS를 나눠 쓴다. 첫 프레임이 cube와 벽을 빌드하고 그 뒤에는 없다.
rocks::Span<const InstanceRayExpectation> InstanceGroupRayCounts() noexcept;

// 장면 SM의 조각은 저마다 BLAS를 갖는다. 곡선이 바뀐 조각과, 정점 변위를 평가하는 조각만 갱신한다.
rocks::Span<const InstanceRayExpectation> SplineMeshRayCounts() noexcept;

} // namespace sandbox
