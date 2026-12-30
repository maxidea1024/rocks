#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 머티리얼 래스터의 cluster 목록 GPU self-test(Docs/Design/Polyte 5.7.2절, Sandbox
// --renderer-self-test)다. 섹션이 둘인 구 여럿을 고르고, bin마다의 목록과 간접 인자를 보이는
// 목록과 page에서 CPU로 만든 답과 대조한다.
// - 섹션마다 머티리얼 래스터, 고정 기능, 숨김이 섞여 있고, 두 섹션이 bin 하나를 쓰는 cluster는 한
//   번만 든다.
// - 가까운 것은 Main이, 먼 것은 Post가 고른 프레임에서 단계마다 그 단계의 cluster만 든다.
// - 목록이 넘치면 들어간 만큼만 그리고, 필요한 수가 카운터에 남는다.
// Polyte를 쓰지 않는 장치와 PolyteBuild가 없는 빌드(Release)에서는 돌지 않는다. 실패 수를 돌려준다.
rocks::uint32 RunPolyteMaterialClusterChecks(const char* name, rocks::graphics::Device& device,
                                             rocks::Allocator& allocator) noexcept;

} // namespace sandbox
