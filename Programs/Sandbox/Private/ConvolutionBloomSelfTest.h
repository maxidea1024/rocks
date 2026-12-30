#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// convolution bloom self-test(Docs/Design/Renderer 51.8.11절 PP5c, Sandbox --renderer-self-test)다.
// 후처리 사슬이 그린 bloom과 커널 에너지·배율을 CPU로 직접 합성곱한 값과 비교한다(가로·세로·홀수
// 크기, 치우친 커널, 줄이는 커널, 내장 커널, 절반 해상도). 준비한 커널을 다시 쓴 bloom이 같은지,
// tone map이 장면 배율을 곱하는지도 본다. 활성 엔진 셰이더 집합(shaders::ActiveSet)을 쓴다. 실패
// 수를 돌려준다.
rocks::uint32 RunConvolutionBloomChecks(const char* name, rocks::graphics::Device& device,
                                        rocks::Allocator& allocator) noexcept;

} // namespace sandbox
