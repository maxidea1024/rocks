#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// motion blur self-test(Docs/Design/Renderer 51.6.5·51.6.6절 PP3b, Sandbox --renderer-self-test)다.
// 렌더러 없이 움직이는 판들의 깊이·velocity·색을 합성해 velocity 펴기 → 타일 범위 → 넓히기 → 필터를
// 돌리고 pass마다 CPU 참조와 대조한다. 색이 하나인 장면은 흐려도 그대로인지, 멈춘 장면은 입력과
// 같은 값인지도 본다. 활성 엔진 셰이더 집합(shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunMotionBlurChecks(const char* name, rocks::graphics::Device& device,
                                  rocks::Allocator& allocator) noexcept;

} // namespace sandbox
