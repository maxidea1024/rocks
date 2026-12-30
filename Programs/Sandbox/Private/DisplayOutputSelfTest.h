#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// view 표시 출력 self-test(Docs/Design/Renderer 51.8.15절 PP5d1, Sandbox --renderer-self-test)다.
// HDR·선형·Rec.709 출력과 gamma만 사슬을 후처리 사슬로 그려, 색 판마다 화면 값이 LUT에서 CPU로 푼
// 값과 같은지 본다. FXAA·upscale이 뒤에 있어도 1보다 밝은 값이 남는지, 가시화가 float 대상에
// 그려지는지도 본다. LUT의 값은 PostColor self-test가 본다. 활성 엔진 셰이더
// 집합(shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunDisplayOutputChecks(const char* name, rocks::graphics::Device& device,
                                     rocks::Allocator& allocator) noexcept;

} // namespace sandbox
