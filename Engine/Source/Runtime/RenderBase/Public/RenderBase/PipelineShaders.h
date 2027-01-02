#pragma once

#include <RenderBase/ShaderSet.h>

namespace rocks::render {

// 그래픽 파이프라인 하나의 셰이더다. 등록한 상태(PipelineStateId)와 함께 PipelineCache에서 찾는다.
// pixelSet은 PS를 찾을 집합이고 null이면 set이다.
struct PipelineShaders {
    ShaderSet* set = nullptr;
    uint32 vertexEntry = NoShaderSetEntry;
    uint32 pixelEntry = NoShaderSetEntry;
    ShaderSet* pixelSet = nullptr;
};

} // namespace rocks::render
