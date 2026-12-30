#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// tone map의 렌즈·필름 효과 self-test(Docs/Design/Renderer 51.7.3절 PP4a, Sandbox
// --renderer-self-test)다. 효과를 켠 사슬의 tone map 결과가, CPU로 효과를 미리 적용한 장면을 효과
// 없이 그린 사슬의 결과와 같은지 본다: vignette 종류·tint·색수차·bloom 먼지·film grain(내장과
// 저작 텍스처). 활성 엔진 셰이더 집합(shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunPostLensChecks(const char* name, rocks::graphics::Device& device,
                                rocks::Allocator& allocator) noexcept;

} // namespace sandbox
