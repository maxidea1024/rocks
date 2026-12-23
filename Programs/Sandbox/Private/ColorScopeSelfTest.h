#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 색 보정 가시화 self-test(Docs/Design/Renderer 51.8.7절 PP5b, Sandbox --renderer-self-test)다. RGB
// parade·vector scope·histogram을 겹친 화면을 CPU로 센 값과 비교하고, 사슬이 같은 화면을 만드는지
// 본다. 활성 엔진 셰이더 집합(shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunColorScopeChecks(const char* name, rocks::graphics::Device& device,
                                  rocks::Allocator& allocator) noexcept;

} // namespace sandbox
