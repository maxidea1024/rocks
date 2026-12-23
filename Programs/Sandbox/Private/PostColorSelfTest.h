#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 톤 매핑 LUT self-test(Docs/Design/Renderer 51.8절 PP5a, Sandbox --renderer-self-test)다. 설정마다
// LUT를 만들어 모든 칸을 CPU로 계산한 값과 비교한다: 흰색 균형, 구간 색 보정, LUT 텍스처, 이차식,
// fade, PQ 간격, BT.1886 화면, ACES 1.3과 2.0. 활성 엔진 셰이더 집합(shaders::ActiveSet)을 쓴다.
// 실패 수를 돌려준다.
rocks::uint32 RunPostColorChecks(const char* name, rocks::graphics::Device& device,
                                 rocks::Allocator& allocator) noexcept;

} // namespace sandbox
