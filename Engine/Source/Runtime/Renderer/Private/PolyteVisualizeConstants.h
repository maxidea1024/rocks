#pragma once

#include <RendererShaders/PolyteShaderParameters.h>

namespace rocks::render {

struct PolyteVisualizeInputs;

// 시각화 셰이더들의 root 상수다(뜻은 Polyte/PolyteVisualize.rsf). inputs.drawn과 inputs.view가
// 있어야 한다.
PolyteVisualizeConstants MakePolyteVisualizeConstants(const PolyteVisualizeInputs& inputs) noexcept;

} // namespace rocks::render
