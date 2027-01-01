#include <Renderer/VirtualShadowRedrawGpu.h>

#include <Graphics/Device.h>
#include <RenderGraph/RenderGraph.h>
#include <RendererShaders/VirtualShadowShaderParameters.h>
#include <RendererShaders/VirtualShadowShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualShadowShaderTypes.h>
#include <Shared/VirtualShadowPageLayout.h>

#include "EngineComputeDispatch.h"
#include "OwnedBuffer.h"
#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"
#include "ViewHistory.h"

namespace rocks::render {

namespace virtual_shadow_redraw_gpu {

namespace layout = virtual_shadow_layout;

TraceScopeName PlanPassName("Renderer.VirtualShadowPlanRedraw");
TraceScopeName NotePassName("Renderer.VirtualShadowNoteOverflow");

constexpr char RedrawLabel[] = "VirtualShadowRedraw";

graphics::PipelineBindingNames BindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = VirtualShadowOverflowCountersName;
    names.writableBuffers[0] = VirtualShadowRedrawName;
    return names;
}

} // namespace virtual_shadow_redraw_gpu

VirtualShadowRedrawGpu::VirtualShadowRedrawGpu(Allocator& allocator) noexcept
    : allocator_(&allocator) {
}

Result<void> VirtualShadowRedrawGpu::Open(ShaderSet& shaders) noexcept {
    const auto open = [&](const shader::ShaderTypeName& type) noexcept {
        return post_pass::OpenPass(*allocator_, shaders, type, 0,
                                   shader::ShaderParameterLayoutOf<VirtualShadowRedrawParameters>(),
                                   virtual_shadow_redraw_gpu::BindingNames());
    };
    auto note = open(VirtualShadowNoteOverflowComputeType);
    if (!note) {
        return Result<void>::Failure(note.Error());
    }

    auto plan = open(VirtualShadowPlanRedrawComputeType);
    if (!plan) {
        return Result<void>::Failure(plan.Error());
    }

    note_ = Move(note.Value());
    plan_ = Move(plan.Value());
    return Result<void>::Success();
}

Result<void> VirtualShadowRedrawGpu::BeginFrame(const SceneGpuFrame& frame, uint32 poolPages,
                                                uint32 frameNumber, bool reset) noexcept {
    using namespace virtual_shadow_redraw_gpu;
    buffer_ = GraphBuffer{};
    view_ = GraphBufferView{};
    if (plan_.map == nullptr || poolPages == 0 || (handle_.IsNull() && !reset)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    RenderGraph& graph = frame.graph;
    const bool creates = handle_.IsNull();
    auto buffer = creates ? radia_lighting::CreateRawBuffer(graph, layout::VirtualShadowRedrawWords,
                                                            RedrawLabel)
                          : graph.ImportBuffer(handle_, RedrawLabel);
    auto* parameters = graph.AllocateParameters<VirtualShadowRedrawParameters>();
    if (!buffer || parameters == nullptr) {
        return Result<void>::Failure(!buffer ? buffer.Error() : ErrorCode::OutOfMemory);
    }

    if (creates) {
        auto exported = graph.ExportBuffer(buffer.Value(), graphics::ResourceAccess::SrvCompute);
        if (!exported) {
            return Result<void>::Failure(exported.Error());
        }

        handle_ = exported.Value();
    }

    radia_lighting::GraphViews views(graph);
    const GraphBufferView read = views.Read(buffer.Value());
    parameters->virtualShadowRedraw.view = views.Write(buffer.Value());
    if (auto made = views.Status(); !made) {
        return made;
    }

    VirtualShadowRedrawConstants constants{};
    constants.virtualShadowRedrawRun =
        shader::ShaderUint4{frameNumber, poolPages, reset ? 1u : 0u, 0};
    if (auto added = engine_compute::AddDispatch(
            graph, frame.cache, frame.shaders, plan_.entry, *plan_.map, BindingNames(), parameters,
            constants, GraphTextureView{}, ComputeGroupCount{1, 1, 1}, PlanPassName);
        !added) {
        return added;
    }

    buffer_ = buffer.Value();
    view_ = read;
    return Result<void>::Success();
}

Result<void>
VirtualShadowRedrawGpu::Note(const SceneGpuFrame& frame, GraphBuffer counters,
                             Span<const VirtualShadowListCount> counts) const noexcept {
    using namespace virtual_shadow_redraw_gpu;
    if (buffer_.IsNull() || counters.IsNull() || counts.IsEmpty() ||
        counts.Size() > layout::VirtualShadowOverflowLists) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    RenderGraph& graph = frame.graph;
    auto* parameters = graph.AllocateParameters<VirtualShadowRedrawParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    radia_lighting::GraphViews views(graph);
    parameters->virtualShadowOverflowCounters.view = views.Read(counters);
    parameters->virtualShadowRedraw.view = views.Write(buffer_);
    if (auto made = views.Status(); !made) {
        return made;
    }

    VirtualShadowListCount all[layout::VirtualShadowOverflowLists];
    for (usize index = 0; index < layout::VirtualShadowOverflowLists; ++index) {
        all[index] = index < counts.Size() ? counts[index]
                                           : VirtualShadowListCount{layout::VirtualShadowNone, 0};
    }

    VirtualShadowRedrawConstants constants{};
    constants.virtualShadowOverflowWords0 =
        shader::ShaderUint4{all[0].word, all[1].word, all[2].word, all[3].word};
    constants.virtualShadowOverflowWords1 =
        shader::ShaderUint4{all[4].word, all[5].word, all[6].word, all[7].word};
    constants.virtualShadowOverflowLimits0 =
        shader::ShaderUint4{all[0].limit, all[1].limit, all[2].limit, all[3].limit};
    constants.virtualShadowOverflowLimits1 =
        shader::ShaderUint4{all[4].limit, all[5].limit, all[6].limit, all[7].limit};
    static_assert(layout::VirtualShadowOverflowLists == 8);
    return engine_compute::AddDispatch(graph, frame.cache, frame.shaders, note_.entry, *note_.map,
                                       BindingNames(), parameters, constants, GraphTextureView{},
                                       ComputeGroupCount{1, 1, 1}, NotePassName);
}

void VirtualShadowRedrawGpu::Release(Array<RenderHandle>& retired) noexcept {
    HandBackResource(handle_, retired, virtual_shadow_redraw_gpu::RedrawLabel);
    buffer_ = GraphBuffer{};
    view_ = GraphBufferView{};
}

} // namespace rocks::render
