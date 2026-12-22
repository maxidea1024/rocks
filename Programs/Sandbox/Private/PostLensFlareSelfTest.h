#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// lens flare self-test(Docs/Design/Renderer 51.7.4절 PP4b, Sandbox --renderer-self-test)다. 밝은
// 점이 있는 장면을 후처리 사슬에 넣고, 보케를 그린 그림과 bloom에 더한 결과를 사슬이 읽은 축소
// 단에서 CPU로 계산한 값과 비교한다: 품질 셋, 내장·저작 보케, bloom 있음·없음·문턱. 활성 엔진
// 셰이더 집합(shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunPostLensFlareChecks(const char* name, rocks::graphics::Device& device,
                                     rocks::Allocator& allocator) noexcept;

} // namespace sandbox
