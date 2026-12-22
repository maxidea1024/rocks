#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 피사계 심도(DOF) 합치기와 전체 사슬 self-test(Docs/Design/Renderer 51.5.9절 PP2d, Sandbox
// --renderer-self-test)다. 렌더러 없이 합성한 장면 색·깊이와 손으로 만든 층으로 합치기를 돌려 CPU
// 참조와 대조한다. 사슬은 초점 면만 있는 장면이 그대로인지, 한 색 장면이 흐려져도 그 색인지, 이력을
// 이은 두 프레임이 도는지를 본다. 활성 엔진 셰이더 집합(shaders::ActiveSet)을 쓴다. 실패 수를
// 돌려준다.
rocks::uint32 RunDepthOfFieldRecombineChecks(const char* name, rocks::graphics::Device& device,
                                             rocks::Allocator& allocator) noexcept;

} // namespace sandbox
