#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 피사계 심도(DOF) 밝은 점 흩뿌리기 self-test(Docs/Design/Renderer 51.5.8절 PP2c, Sandbox
// --renderer-self-test)다. 렌더러 없이 밝은 점이 흩어진 합성 입력으로 고르기·gather·흩뿌리기 pass를
// 돌리고, 고르기가 남긴 gather 입력과 층에 더한 빛을 CPU 참조와 대조한다. 입력에서 뺀 빛의 양이
// 층에 더한 양과 같은지, 날 모양의 방향이 도형과 맞는지, 목록이 모자라면 고르지 못한 점이 gather에
// 남는지도 본다. 활성 엔진 셰이더 집합(shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunDepthOfFieldScatterChecks(const char* name, rocks::graphics::Device& device,
                                           rocks::Allocator& allocator) noexcept;

} // namespace sandbox
