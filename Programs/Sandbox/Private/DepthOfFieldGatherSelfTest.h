#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 피사계 심도(DOF) 조리개 모양 LUT·gather·postfilter self-test(Docs/Design/Renderer 51.5.7절 PP2b,
// Sandbox --renderer-self-test)다. 렌더러 없이 합성 입력(고른 배경·고른 전경·경사·약한 흐림·밝은
// 점)에 타일·밉·LUT·gather·postfilter pass를 넣고, LUT와 네 층을 CPU 참조와 대조한다. 앞 단계의 GPU
// 출력이 참조의 입력이다. 판마다 품질·조리개 모양·알파·고리 수·입력 크기가 다르고, 고른 색 입력이
// 고른 색으로 나오는지도 본다. 활성 엔진 셰이더 집합(shaders::ActiveSet)을 쓴다. 실패 수를
// 돌려준다.
rocks::uint32 RunDepthOfFieldGatherChecks(const char* name, rocks::graphics::Device& device,
                                          rocks::Allocator& allocator) noexcept;

} // namespace sandbox
