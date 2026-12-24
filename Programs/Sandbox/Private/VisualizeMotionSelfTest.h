#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 움직임 가시화(motion blur·이전 프레임 재투영) self-test(Docs/Design/Renderer 51.6.8절 PP3d·PP3e,
// Sandbox --renderer-self-test)다. 합성 깊이·velocity로 PS 둘의 출력을 CPU 참조와 비교하고, 후처리
// 사슬 안의 자리(FXAA 끔, 단 순서, gamma만 사슬, 이전 색 없음)를 본다. 활성 엔진 셰이더 집합
// (shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunVisualizeMotionChecks(const char* name, rocks::graphics::Device& device,
                                       rocks::Allocator& allocator) noexcept;

} // namespace sandbox
