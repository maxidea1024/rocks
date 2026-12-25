#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RadiaSettings.h>

// 장면 RG의 짧은 거리 AO(Docs/Design/Renderer 37.5n절 7)를 CPU 답과 견준다. 답은 같은 거리에서 같은
// 규칙으로 수평선을 찾되, 깊이는 방에 쏜 광선에서 얻고 방향과 걸음을 촘촘히 나눈 평균이다.
namespace sandbox {

using RadiaOcclusionCheckFn = void (*)(bool, const char*) noexcept;

// 열린 비율만큼 받은 빛에 여러 번 튕긴 빛을 더한 배율이다(색마다).
rocks::Vec3d OcclusionTint(const rocks::Vec3d& diffuse, double open) noexcept;

// gather는 view 사각형을 위아래로 둔 RGBA16Float 그림이고 마지막 칸(RadiaGatherImageOcclusionRow)이
// AO다.
void CheckRadiaOcclusion(const rocks::render::ViewDesc& view,
                         const rocks::render::RadiaSettings& settings,
                         const rocks::Array<rocks::uint8>& gather,
                         RadiaOcclusionCheckFn check) noexcept;

} // namespace sandbox
