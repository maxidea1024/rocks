#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 렌즈 왜곡 self-test(Docs/Design/Renderer 51.7.5절 PP4c, Sandbox --renderer-self-test)다. 왜곡
// LUT를 CPU 투영과 비교하고, 필터 셋으로 왜곡한 화면(출력 사각형 밖·화면 밖의 색과 알파 포함)과
// 왜곡한 hit proxy id·깊이를 그 LUT로 계산한 CPU 참조와 비교한다. 활성 엔진 셰이더 집합
// (shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunLensDistortionChecks(const char* name, rocks::graphics::Device& device,
                                      rocks::Allocator& allocator) noexcept;

} // namespace sandbox
