#pragma once

#include <Core/Result.h>
#include <Graphics/PipelineState.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/RadiaLightingGpu.h>

#include "RadiaLightingPasses.h"

// surface cache 간접광(radiosity)의 pass들이다(Docs/Design/Renderer 37.5k절, Renderer 내부).
namespace rocks::render::radia_lighting {

graphics::PipelineBindingNames RadiosityNames() noexcept;

// 간접광을 다시 비출 타일을 고르고, 광선을 추적하고, 조도를 구해 최종 조명까지 합친다. 직접광을
// 합친 뒤에 부른다. viewTable은 view 행이 앞에 있는 표다. targets.radiosity가 켜져 있고
// inputs.skyCube와 view마다의 객체 격자가 있어야 한다. 오류: 할당·그래프·파이프라인 오류.
Result<void> AddRadiosityPasses(const SceneGpuFrame& frame, const RadiaLightingShaders& shaders,
                                const RadiaLightingInputs& inputs, const Targets& targets,
                                GraphBufferView viewTable) noexcept;

} // namespace rocks::render::radia_lighting
