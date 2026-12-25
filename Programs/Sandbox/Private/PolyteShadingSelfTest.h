#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// Polyte 픽셀을 셰이딩 bin과 타일로 나누는 GPU self-test(Docs/Design/Polyte 7.2절, Sandbox
// --renderer-self-test)다. 장면 깊이보다 작고 8로 나누어지지 않는 view 사각형에 구 여럿을 그린다.
// - 머티리얼 깊이는 보이는 픽셀의 bin 번호와 bit까지 같다. 더 가까운 장면 깊이에 가린 픽셀, bin이
//   0인 섹션, 사각형 밖은 0이다.
// - bin마다의 타일 목록은 머티리얼 깊이를 CPU로 센 집합과 같고, 겹치거나 섞이지 않는다.
// - 스텐실은 decal을 받는 bin의 픽셀에만 선다.
// Polyte를 쓰지 않는 장치와 PolyteBuild가 없는 빌드(Release)에서는 돌지 않는다. 실패 수를 돌려준다.
rocks::uint32 RunPolyteShadingChecks(const char* name, rocks::graphics::Device& device,
                                     rocks::Allocator& allocator) noexcept;

} // namespace sandbox
