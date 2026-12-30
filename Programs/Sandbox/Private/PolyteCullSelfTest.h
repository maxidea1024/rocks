#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// Polyte culling GPU self-test(Docs/Design/Polyte 7.2절, Sandbox --renderer-self-test)다. 구를 그
// 자리에서 Polyte로 빌드해 스트리밍으로 올리고, culling CS들이 고른 cluster를 같은 표를 읽는 CPU
// 기준(Renderer/PolyteCullReference.h)과 대조한다.
// - page가 올라오는 동안의 프레임마다 원근과 직교 view가 고른 집합이 기준과 같다.
// - 이전 HZB가 모두 가려도 Post까지 하면 가림이 없을 때와 같은 집합이다. 두 번 고른 것은 없다.
// - 두 HZB가 같으면 그 깊이로 본 기준과 같다.
// - 목록이 넘치면 몇 프레임 안에 자라 다시 같아진다.
// Polyte를 쓰지 않는 장치와 PolyteBuild가 없는 빌드(Release)에서는 돌지 않는다. 실패 수를 돌려준다.
rocks::uint32 RunPolyteCullChecks(const char* name, rocks::graphics::Device& device,
                                  rocks::Allocator& allocator) noexcept;

} // namespace sandbox
