#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// Polyte를 가상 그림자의 풀에 그리는 GPU self-test(Docs/Design/VirtualShadows 7.2절 "Polyte",
// Sandbox
// --renderer-self-test)다. 점광원, spot, 방향광의 맵에 정적인 구와 움직이는 구를 그리고, 구가 닿는
// 자리의 페이지를 임의로 골라 풀의 깊이를 구의 식(PolyteShadowExpectation)과 견준다.
// - 정적 층에는 정적인 구만, 읽는 층에는 모든 구의 가장 가까운 표면이 있다.
// - 페이지와 창의 경계에서 빠지거나 넘친 texel이 없다. mip이 달라도 같다.
// - 방향광의 가까운 면보다 앞에 있는 구는 그 면에 눌려 그려진다.
// - 지난 프레임에 그린 페이지도 다음 프레임에 그대로 맞는다.
// - voxel로 줄인 구는 표면의 두께 안에 있고 구멍이 드물다.
// 가상 그림자를 쓰지 않는 장치와 PolyteBuild가 없는 빌드(Release)에서는 돌지 않는다. 실패 수를
// 돌려준다.
rocks::uint32 RunPolyteVirtualShadowChecks(const char* name, rocks::graphics::Device& device,
                                           rocks::Allocator& allocator) noexcept;

} // namespace sandbox
