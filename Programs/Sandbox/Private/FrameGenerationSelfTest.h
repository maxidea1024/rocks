#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 창의 프레임 생성(render::FrameGeneration)이 이력을 잇고 끊는 것의
// self-test다(Docs/Design/Renderer 57.7절 FG4): 첫 프레임, 이어진 프레임, 카메라 cut, 실행하지 못한
// 프레임, 장면이 없는 프레임, 껐다 켜기, HDR 창, 되풀이되는 실패. 그림의 값은
// RunFrameInterpolationChecks가 본다.
//
// 활성 엔진 셰이더 집합이 Ready일 때 부른다. 보간을 받지 않는 장치는 건너뛴다. 돌려주는 값은 실패
// 수다.
//
// 사용 예:
//   failures += RunFrameGenerationChecks("d3d12", device, allocator);
rocks::uint32 RunFrameGenerationChecks(const char* name, rocks::graphics::Device& device,
                                       rocks::Allocator& allocator) noexcept;

} // namespace sandbox
