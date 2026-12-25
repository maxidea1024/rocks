#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <RenderData/ViewDesc.h>

#include "MaterialSceneRadiaCommon.h"

// 장면 RG의 거친 반사 확인이다(Docs/Design/Renderer 37.5o절 4). 화면 probe의 빛으로 구한 반사를 CPU
// 경로 추적과 견주고, 장면 색에 더하는 몫의 답을 낸다. Deferred view에서만 쓴다.
namespace sandbox {

using RadiaRoughCheckFn = void (*)(bool, const char*) noexcept;

// gather의 셋째 칸(RadiaGatherImageRoughRow)이 거친 반사다.
void CheckRadiaRoughReflection(const rocks::render::ViewDesc& view,
                               const rocks::Array<rocks::uint8>& gather,
                               const radia_test::RadiaSceneLight& light,
                               RadiaRoughCheckFn check) noexcept;

// 화소의 거친 반사가 장면 색에 더하는 값이다. openDirection은 짧은 거리 AO의 열린 방향 × 열린
// 비율이고 null이면 가리지 않는다. toCamera는 단위 벡터다.
rocks::Vec3d RadiaRoughContribution(const rocks::Vec3d& radiance, const rocks::Vec3d& normal,
                                    const rocks::Vec3d& toCamera,
                                    const rocks::Vec3d* openDirection) noexcept;

} // namespace sandbox
