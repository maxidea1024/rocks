#include <Renderer/VirtualShadowVisualizeGpu.h>

#include <RendererShaders/VirtualShadowShaderParameters.h>
#include <RendererShaders/VirtualShadowShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualShadowShaderTypes.h>
#include <Shared/VirtualShadowVisualizeLayout.h>

#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"
#include "VirtualShadowSharedPass.h"

namespace rocks::render {

static_assert(virtual_shadow_layout::VirtualShadowVisualizeDetail ==
                  static_cast<uint32>(VirtualShadowVisualization::Detail) &&
              virtual_shadow_layout::VirtualShadowVisualizeCache ==
                  static_cast<uint32>(VirtualShadowVisualization::Cache));

namespace virtual_shadow_visualize_gpu {

TraceScopeName PassName("Renderer.VirtualShadowVisualize");

graphics::PipelineBindingNames BindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = VirtualShadowMapsName;
    names.bufferViews[1] = VirtualShadowLightDataName;
    names.bufferViews[2] = VirtualShadowLightGridName;
    names.bufferViews[3] = VirtualShadowRecordsName;
    names.writableTextures[0] = VirtualShadowVisualizedName;
    return names;
}

bool HasInputs(const VirtualShadowVisualizeInputs& inputs) noexcept {
    return inputs.mode != VirtualShadowVisualization::None && inputs.bindings != nullptr &&
           !inputs.reads.pages.IsNull() && !inputs.reads.pool.IsNull() &&
           !inputs.records.IsNull() && !inputs.lightData.IsNull() && !inputs.lightGrid.IsNull() &&
           !inputs.depth.IsNull() && !inputs.gbufferA.IsNull() && !inputs.gbufferB.IsNull() &&
           inputs.targetSize.x > 0 && inputs.targetSize.y > 0;
}

} // namespace virtual_shadow_visualize_gpu

Result<void> OpenVirtualShadowVisualize(Allocator& allocator, ShaderSet& shaders,
                                        const SharedConstantSlotTable& slots,
                                        VirtualShadowVisualizeShaders& out) noexcept {
    return OpenVirtualShadowSharedPass(
        allocator, shaders, slots, VirtualShadowVisualizeComputeType,
        shader::ShaderParameterLayoutOf<VirtualShadowVisualizeParameters>(),
        virtual_shadow_visualize_gpu::BindingNames(), out.pass, out.slots);
}

Result<GraphTexture>
AddVirtualShadowVisualizePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                              const VirtualShadowVisualizeShaders& opened,
                              const VirtualShadowVisualizeInputs& inputs) noexcept {
    using Out = Result<GraphTexture>;
    if (!opened.IsOpen() || !virtual_shadow_visualize_gpu::HasInputs(inputs)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto target = post_pass::CreateTarget(graph, true, inputs.targetSize,
                                          VirtualShadowVisualizeFormat, "VirtualShadowVisualized");
    if (!target) {
        return Out::Failure(target.Error());
    }

    auto* parameters = graph.AllocateParameters<VirtualShadowVisualizeParameters>();
    if (parameters == nullptr) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    parameters->virtualShadowMaps.view = inputs.reads.pages;
    parameters->virtualShadowPool.texture = inputs.reads.pool;
    parameters->virtualShadowLightData.view = inputs.lightData;
    parameters->virtualShadowLightGrid.view = inputs.lightGrid;
    parameters->virtualShadowRecords.view = inputs.records;
    parameters->sceneDepth.texture = inputs.depth;
    parameters->gbufferA.texture = inputs.gbufferA;
    parameters->gbufferB.texture = inputs.gbufferB;
    parameters->virtualShadowVisualized.view = target.Value().write;
    VirtualShadowVisualizeConstants constants{};
    constants.virtualShadowVisualize = shader::ShaderUint4{
        static_cast<uint32>(inputs.mode), 0u, static_cast<uint32>(inputs.targetSize.x),
        static_cast<uint32>(inputs.targetSize.y)};
    if (auto added = engine_compute::AddSharedDispatch(
            graph, cache, shaders, opened.pass.entry, *opened.pass.map,
            virtual_shadow_visualize_gpu::BindingNames(), parameters, constants, *inputs.bindings,
            opened.slots, post_pass::GroupsOf(inputs.targetSize),
            virtual_shadow_visualize_gpu::PassName);
        !added) {
        return Out::Failure(added.Error());
    }

    return Out::Success(target.Value().texture);
}

} // namespace rocks::render
