#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 렌더러 light grid self-test(Docs/Design/Renderer 24.4절 RS1c3, Sandbox --renderer-self-test)다.
// 렌더 lane 없이 Renderer::ApplyFrame → RendererGpu::AddScenePasses로 light grid CS를 돌리고, grid
// 버퍼와 광원 데이터를 readback해 CPU 참조(Renderer/LightGrid.h)와 대조한다.
// - 광원 데이터 = CPU 묶음(byte 일치).
// - 셀 시작 = 개수의 배타 prefix, 넘침 bit = 시작 + 개수 > 용량(셀마다).
// - 넘치지 않은 셀의 목록 ⊇ 여유를 둔 CPU 참조(엄격), ⊆ 반대 여유의 CPU 참조(넓힘) — 원근·직교·view
//   사각형 offset·큰 월드 카메라·spot.
// - 작은 셀당 용량에서 넘친 셀 수 > 0, local 광원 0개 view는 (0, 0) 머리 하나다.
// 활성 엔진 셰이더 집합(shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunLightGridChecks(const char* name, rocks::graphics::Device& device,
                                 rocks::Allocator& allocator) noexcept;

} // namespace sandbox
