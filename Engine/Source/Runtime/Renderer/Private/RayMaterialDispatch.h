#pragma once

#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/RenderGraph.h>

#include "RendererMaterialDraw.h"
#include "RendererMeshDraw.h"

namespace rocks::render {

// 광선 추적 장면이 실행하는 머티리얼 CS dispatch 하나의 파이프라인과 묶기다. 값은 그래프 arena에
// 있다.
//
// 사용 예(pass 실행):
//   if (const char* failed = BindRayMaterial(pass, bindings, record.material); failed != nullptr) {
//   ... } pass.Commands().Dispatch(...);
struct RayMaterialDispatch {
    graphics::PipelineHandle pipeline;
    const MaterialDraw* material = nullptr;
    const MeshPassParameters* parameters = nullptr;
    MeshDrawConstants draw;
};

// 묶지 못한 것의 이름이다. 모두 묶었으면 null이다.
inline const char* BindRayMaterial(GraphPassContext& pass, const SharedConstantBindings& bindings,
                                   const RayMaterialDispatch& dispatch) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(dispatch.pipeline);
    if (!bindings.Apply(commands, dispatch.material->slotMap)) {
        return "shared constants";
    }

    if (!pass.SetParameters(*dispatch.material->resourceMap, dispatch.parameters)) {
        return "scene resources";
    }

    if (!BindMaterial(pass, *dispatch.material)) {
        return "material constants or textures";
    }

    return commands.SetDrawConstants(graphics::DrawConstantBytes(dispatch.draw)) ? nullptr
                                                                                 : "draw constants";
}

} // namespace rocks::render
