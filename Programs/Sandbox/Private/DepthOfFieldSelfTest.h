#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 피사계 심도(DOF) pass self-test(Docs/Design/Renderer 51.5.5절 PP2a1, Sandbox
// --renderer-self-test)다. 렌더러 없이 그래프에 setup·타일 flatten·dilate·이웃 비교용 축소·gather
// 입력 밉 pass를 넣고, 모든 출력을 readback해 CPU 참조와 대조한다. 앞 단계의 GPU 출력이 뒤 단계
// 참조의 입력이라 오차가 쌓이지 않는다. 판은 half·전체 해상도, 알파 view, dilate 한 번·두 번·세 번,
// 거리 흐림, 입력이 gather보다 큰 경우(TAA upsampling 입력 대신 합성 입력)다. 활성 엔진 셰이더
// 집합(shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunDepthOfFieldChecks(const char* name, rocks::graphics::Device& device,
                                    rocks::Allocator& allocator) noexcept;

} // namespace sandbox
