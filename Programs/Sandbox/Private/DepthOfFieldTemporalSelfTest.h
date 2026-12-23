#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// DOF 입력 시간 필터 self-test(Docs/Design/Renderer 51.5.6절 PP2a2, Sandbox
// --renderer-self-test)다. 렌더러 없이 그래프에 AddDepthOfFieldTemporalPass 하나를 넣고 결과를 CPU
// float 이식과 대조한다. 입력은 합성이다: 움직이는 덩어리의 velocity, 카메라 이동 행렬, jitter,
// 밝은 점, 전경·배경 CoC. 판은 여덟 퍼뮤테이션과 전체 해상도, 크기가 바뀐 이력, 카메라 cut,
// divisor가 다른 이력, 출력이 더 작은 upsampling, velocity·노출이 없는 입력이다. 활성 엔진 셰이더
// 집합(shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunDepthOfFieldTemporalChecks(const char* name, rocks::graphics::Device& device,
                                            rocks::Allocator& allocator) noexcept;

} // namespace sandbox
