#include <Renderer/VirtualShadowHzbGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RendererLog.h>
#include <Renderer/VirtualShadowPageRun.h>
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

namespace virtual_shadow_hzb_gpu {

namespace layout = virtual_shadow_layout;

TraceScopeName NewPassName("Renderer.VirtualShadowNewHzb");
TraceScopeName ClearPassName("Renderer.VirtualShadowClearHzbState");
TraceScopeName SelectPassName("Renderer.VirtualShadowSelectHzb");
TraceScopeName BuildPassName("Renderer.VirtualShadowBuildHzb");

constexpr char HzbLabel[] = "VirtualShadowHzb";
// 셰이더의 thread group 크기다(VirtualShadowSelectHzb.rsf).
constexpr uint32 SelectGroupThreads = 64;

graphics::PipelineBindingNames BindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = VirtualShadowMapsName;
    names.writableBuffers[0] = VirtualShadowRecordsName;
    names.writableBuffers[1] = VirtualShadowHzbPagesName;
    names.writableBuffers[2] = VirtualShadowHzbStateName;
    for (uint32 mip = 0; mip < layout::VirtualShadowHzbMips; ++mip) {
        names.writableTextures[3 + mip] = VirtualShadowHzbMipNames[mip];
    }

    return names;
}

} // namespace virtual_shadow_hzb_gpu

VirtualShadowHzbGpu::VirtualShadowHzbGpu(Allocator& allocator) noexcept : allocator_(&allocator) {
}

Result<void> VirtualShadowHzbGpu::Open(ShaderSet& shaders) noexcept {
    const auto open = [&](const shader::ShaderTypeName& type) noexcept {
        return post_pass::OpenPass(*allocator_, shaders, type, 0,
                                   shader::ShaderParameterLayoutOf<VirtualShadowHzbParameters>(),
                                   virtual_shadow_hzb_gpu::BindingNames());
    };
    auto select = open(VirtualShadowSelectHzbComputeType);
    if (!select) {
        return Result<void>::Failure(select.Error());
    }

    auto build = open(VirtualShadowBuildHzbComputeType);
    if (!build) {
        return Result<void>::Failure(build.Error());
    }

    select_ = Move(select.Value());
    build_ = Move(build.Value());
    return Result<void>::Success();
}

Result<void> VirtualShadowHzbGpu::Create(const SceneGpuFrame& frame) noexcept {
    using namespace virtual_shadow_hzb_gpu;
    RenderGraph& graph = frame.graph;
    const uint32 row = VirtualShadowPoolRowPages(poolPages_);
    const IntVec2 size(
        static_cast<int32>(row * layout::VirtualShadowHzbPageTexels),
        static_cast<int32>(GroupsFor(poolPages_, row) * layout::VirtualShadowHzbPageTexels));
    auto texture = post_pass::CreateTexture(graph, size, layout::VirtualShadowHzbMips,
                                            graphics::PixelFormat::R32Float, HzbLabel);
    if (!texture) {
        return Result<void>::Failure(texture.Error());
    }

    // 쓰기 상태로 열기만 한다. 아무도 쓰지 않은 텍스처는 읽거나 내보낼 수 없다. 내용은 정해지지
    // 않지만, 이 프레임의 첫 실행이 모든 페이지의 bit를 꺼서 아무도 믿지 않는다.
    GraphPassAccesses accesses(graph);
    accesses.Texture(texture.Value(), graphics::ResourceAccess::UavCompute);
    auto opened = graph.AddPass(NewPassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
                                [](GraphPassContext&) noexcept {});
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    auto exported = graph.ExportTexture(texture.Value(), graphics::ResourceAccess::SrvCompute);
    if (!exported) {
        return Result<void>::Failure(exported.Error());
    }

    handle_ = exported.Value();
    texture_ = texture.Value();
    new_ = true;
    seenReady_ = false;
    return Result<void>::Success();
}

Result<void> VirtualShadowHzbGpu::BeginFrame(const SceneGpuFrame& frame, uint32 poolPages,
                                             bool wanted) noexcept {
    using namespace virtual_shadow_hzb_gpu;
    texture_ = GraphTexture{};
    view_ = GraphTextureView{};
    new_ = false;
    if (select_.map == nullptr || poolPages == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!wanted || poolPages != poolPages_) {
        Release(frame.retired);
        failed_ = false;
        poolPages_ = poolPages;
    }

    if (!wanted || failed_) {
        return Result<void>::Success();
    }

    RenderGraph& graph = frame.graph;
    const bool ready = !handle_.IsNull() && IsReadyResource(frame.handles, handle_);
    if (!handle_.IsNull() && !ready) {
        const bool neverMade = !seenReady_;
        Release(frame.retired);
        if (neverMade) {
            failed_ = true;
            Log::Warning(LogRenderer,
                         "The occlusion texture of the virtual shadow pool ({Pool} pages) could "
                         "not be created; hidden objects are drawn into the shadows until "
                         "render.virtual_shadows.occlusion or the pool size changes",
                         poolPages);
            return Result<void>::Success();
        }
    }

    if (ready) {
        seenReady_ = true;
        GraphImportOptions options;
        options.mipLevels = layout::VirtualShadowHzbMips;
        auto texture = graph.ImportTexture(handle_, HzbLabel, options);
        if (!texture) {
            return Result<void>::Failure(texture.Error());
        }

        texture_ = texture.Value();
    } else if (auto created = Create(frame); !created) {
        return created;
    }

    radia_lighting::GraphViews views(graph);
    view_ = views.Read(texture_);
    return views.Status();
}

Result<void> VirtualShadowHzbGpu::Build(const SceneGpuFrame& frame,
                                        const VirtualShadowHzbInputs& inputs) const noexcept {
    using namespace virtual_shadow_hzb_gpu;
    if (texture_.IsNull() || inputs.maps.IsNull() || inputs.records.IsNull() ||
        inputs.depths.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    RenderGraph& graph = frame.graph;
    auto pages = radia_lighting::CreateRawBuffer(graph, poolPages_, "VirtualShadowHzbPages");
    auto state = radia_lighting::CreateRawBuffer(graph, layout::VirtualShadowHzbStateWords,
                                                 "VirtualShadowHzbState", true);
    auto* parameters = graph.AllocateParameters<VirtualShadowHzbParameters>();
    if (!pages || !state || parameters == nullptr) {
        return Result<void>::Failure(!pages   ? pages.Error()
                                     : !state ? state.Error()
                                              : ErrorCode::OutOfMemory);
    }

    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR32f>>* const
        mips[] = {&parameters->virtualShadowHzbMip0, &parameters->virtualShadowHzbMip1,
                  &parameters->virtualShadowHzbMip2, &parameters->virtualShadowHzbMip3,
                  &parameters->virtualShadowHzbMip4};
    static_assert(sizeof(mips) / sizeof(mips[0]) == layout::VirtualShadowHzbMips);
    for (uint32 mip = 0; mip < layout::VirtualShadowHzbMips; ++mip) {
        auto view = post_pass::CreateMipView(graph, texture_, mip, graphics::ViewAccess::ReadWrite);
        if (!view) {
            return Result<void>::Failure(view.Error());
        }

        mips[mip]->view = view.Value();
    }

    radia_lighting::GraphViews views(graph);
    parameters->virtualShadowMaps.view = inputs.maps;
    parameters->virtualShadowPool.texture = inputs.depths;
    parameters->virtualShadowRecords.view = views.Write(inputs.records);
    parameters->virtualShadowHzbPages.view = views.Write(pages.Value());
    parameters->virtualShadowHzbState.view = views.Write(state.Value());
    if (auto made = views.Status(); !made) {
        return made;
    }

    const GraphBufferView cleared[] = {parameters->virtualShadowHzbState.view};
    if (auto done = engine_compute::AddRawClear(graph, cleared, 0, ClearPassName,
                                                "Virtual shadow HZB arguments");
        !done) {
        return done;
    }

    VirtualShadowHzbConstants constants{};
    constants.virtualShadowHzbRun = shader::ShaderUint4{
        poolPages_, VirtualShadowPoolRowPages(poolPages_), inputs.last ? 1u : 0u, 0};
    const auto dispatch = [&](const PostShaderPass& pass, TraceScopeName& name,
                              ComputeGroupCount groups,
                              const engine_compute::IndirectGroups& indirect) noexcept {
        return engine_compute::AddDispatch(graph, frame.cache, frame.shaders, pass.entry, *pass.map,
                                           BindingNames(), parameters, constants,
                                           GraphTextureView{}, groups, name, indirect);
    };
    if (auto selected =
            dispatch(select_, SelectPassName,
                     ComputeGroupCount{GroupsFor(poolPages_, SelectGroupThreads), 1, 1}, {});
        !selected) {
        return selected;
    }

    return dispatch(build_, BuildPassName, ComputeGroupCount{},
                    engine_compute::IndirectGroups{state.Value(), 0});
}

void VirtualShadowHzbGpu::Release(Array<RenderHandle>& retired) noexcept {
    HandBackResource(handle_, retired, virtual_shadow_hzb_gpu::HzbLabel);
    seenReady_ = false;
}

} // namespace rocks::render
