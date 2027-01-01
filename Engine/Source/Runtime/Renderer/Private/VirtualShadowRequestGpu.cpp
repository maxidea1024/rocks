#include <Renderer/VirtualShadowRequestGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/VirtualShadowShaderParameters.h>
#include <RendererShaders/VirtualShadowShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualShadowShaderTypes.h>

#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"

namespace rocks::render {

namespace virtual_shadow_request_gpu {

TraceScopeName RequestPassName("Renderer.VirtualShadowRequest");
TraceScopeName WaterRequestPassName("Renderer.VirtualShadowWaterRequest");

// 셰이더가 가로세로로 건너뛰는 화소 수다(VirtualShadowRequest.rsf).
constexpr int32 RequestStride = 2;

graphics::PipelineBindingNames BindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = VirtualShadowMapsName;
    names.bufferViews[1] = VirtualShadowLightDataName;
    names.bufferViews[2] = VirtualShadowLightGridName;
    names.writableBuffers[0] = VirtualShadowRequestsName;
    names.writableBuffers[1] = VirtualShadowFlagsName;
    return names;
}

bool HasInputs(const VirtualShadowRequestInputs& inputs) noexcept {
    return inputs.bindings != nullptr && !inputs.pages.table.IsNull() &&
           !inputs.pages.requests.IsNull() && !inputs.pages.flags.IsNull() &&
           !inputs.lightData.IsNull() && !inputs.lightGrid.IsNull() && !inputs.depth.IsNull() &&
           !inputs.gbufferA.IsNull() && !inputs.gbufferB.IsNull() && inputs.renderSize.x > 0 &&
           inputs.renderSize.y > 0;
}

// 장면이나 물의 화소로 요청하는 pass 하나다.
Result<void> AddPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                     const VirtualShadowRequestShaders& opened,
                     const VirtualShadowRequestInputs& inputs, bool water) noexcept {
    auto* parameters = graph.AllocateParameters<VirtualShadowRequestParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    radia_lighting::GraphViews views(graph);
    // 광원 데이터의 맵 번호가 읽는 쪽의 것이므로 표의 끝에 있는 맵 자료를 읽는다.
    parameters->virtualShadowMaps.view = views.Read(inputs.pages.table);
    parameters->virtualShadowLightData.view = inputs.lightData;
    parameters->virtualShadowLightGrid.view = inputs.lightGrid;
    parameters->sceneDepth.texture = inputs.depth;
    parameters->gbufferA.texture = inputs.gbufferA;
    parameters->gbufferB.texture = inputs.gbufferB;
    parameters->waterDepth.texture = water ? inputs.waterDepth : inputs.depth;
    parameters->virtualShadowRequests.view = views.Write(inputs.pages.requests);
    parameters->virtualShadowFlags.view = views.Write(inputs.pages.flags);
    if (auto status = views.Status(); !status) {
        return status;
    }

    VirtualShadowRequestConstants constants{};
    constants.virtualShadowRequest.x = inputs.includeCoarseOnly ? 1 : 0;
    constants.virtualShadowRequest.y = water ? 1 : 0;
    const IntVec2 threads{(inputs.renderSize.x + RequestStride - 1) / RequestStride,
                          (inputs.renderSize.y + RequestStride - 1) / RequestStride};
    return engine_compute::AddSharedDispatch(
        graph, cache, shaders, opened.pass.entry, *opened.pass.map, BindingNames(), parameters,
        constants, *inputs.bindings, opened.slots, post_pass::GroupsOf(threads),
        water ? WaterRequestPassName : RequestPassName);
}

} // namespace virtual_shadow_request_gpu

Result<void> OpenVirtualShadowRequest(Allocator& allocator, ShaderSet& shaders,
                                      const SharedConstantSlotTable& slots,
                                      VirtualShadowRequestShaders& out) noexcept {
    auto pass =
        post_pass::OpenPass(allocator, shaders, VirtualShadowRequestComputeType, 0,
                            shader::ShaderParameterLayoutOf<VirtualShadowRequestParameters>(),
                            virtual_shadow_request_gpu::BindingNames());
    if (!pass) {
        return Result<void>::Failure(pass.Error());
    }

    if (!shaders.EntryFeaturesSupported(pass.Value().entry)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const char* reason = nullptr;
    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(pass.Value().entry)};
    auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer, "Virtual shadow request shared constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    out.pass = Move(pass.Value());
    out.slots = slotMap.Value();
    return Result<void>::Success();
}

Result<void> AddVirtualShadowRequestPass(RenderGraph& graph, PipelineCache& cache,
                                         ShaderSet& shaders,
                                         const VirtualShadowRequestShaders& opened,
                                         const VirtualShadowRequestInputs& inputs) noexcept {
    if (!opened.IsOpen() || !virtual_shadow_request_gpu::HasInputs(inputs)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto added =
            virtual_shadow_request_gpu::AddPass(graph, cache, shaders, opened, inputs, false);
        !added || inputs.waterDepth.IsNull()) {
        return added;
    }

    return virtual_shadow_request_gpu::AddPass(graph, cache, shaders, opened, inputs, true);
}

} // namespace rocks::render
