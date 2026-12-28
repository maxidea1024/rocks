#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 프레임 생성 보간의 그림 self-test다(Docs/Design/Renderer 57.9절 FG2). 움직임을 아는 장면을
// 프레임마다 만들어 보간하고, 가운데 시각에 직접 그린 그림과 비교한다: 멈춘 장면, 물체와 배경의
// 움직임, velocity가 없는 움직임, 장면 바뀜과 다시 시작, 창보다 작은 장면, 렌즈 왜곡, scRGB, 진단
// 그림, 틀린 입력.
//
// 활성 엔진 셰이더 집합이 Ready일 때 부른다. 프레임 생성을 받지 않는 장치는 건너뛴다. 돌려주는 값은
// 실패 수다.
//
// 사용 예:
//   failures += RunFrameInterpolationChecks("d3d12", device, allocator);
rocks::uint32 RunFrameInterpolationChecks(const char* name, rocks::graphics::Device& device,
                                          rocks::Allocator& allocator) noexcept;

} // namespace sandbox
