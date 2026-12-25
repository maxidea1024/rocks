#pragma once

#include <Core/Result.h>
#include <Graphics/PipelineState.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/RadiaLightingGpu.h>

// directional 광원의 그림자 격자를 채우는 pass들이다(Docs/Design/Renderer 37.5i절, Renderer 내부).
namespace rocks::render::radia_lighting {

// 표면이 읽는 격자의 목록이다(이 그래프만).
struct ShadowLists {
    // 타일마다의 목록 자리와, 객체 번호다.
    GraphBuffer tiles;
    GraphBuffer objects;
};

graphics::PipelineBindingNames ShadowGridNames() noexcept;

// 거리장 객체를 격자의 타일로 나눈다. viewTable은 view 행 뒤에 격자 행이 있는 표다. inputs에 격자와
// 거리장 객체가 하나 이상 있어야 한다. 오류: 할당·그래프·파이프라인 오류.
Result<ShadowLists> AddShadowGridPasses(const SceneGpuFrame& frame,
                                        const RadiaLightingShaders& shaders,
                                        const RadiaLightingInputs& inputs,
                                        GraphBufferView viewTable) noexcept;

} // namespace rocks::render::radia_lighting
