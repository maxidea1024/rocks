#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 후처리 사슬 안의 motion blur 자리 self-test(Docs/Design/Renderer 51.6.7절 PP3c, Sandbox
// --renderer-self-test)다. 사슬의 motion blur 결과가 같은 입력으로 바로 부른 pass와 같은지,
// AfterMotionBlur 반투명이 흐린 색 위에 얹히는지, TAA가 있으면 TAA 출력을 흐리는지, 끄면 pass가
// 없는지를 본다. 활성 엔진 셰이더 집합(shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunPostChainMotionBlurChecks(const char* name, rocks::graphics::Device& device,
                                           rocks::Allocator& allocator) noexcept;

} // namespace sandbox
