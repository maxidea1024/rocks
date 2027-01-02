#include <Renderer/VirtualShadowMeshGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LightGridGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/VirtualShadowPageRun.h>
#include <Renderer/VirtualShadowPagesGpu.h>
#include <RendererShaders/VirtualShadowShaderParameters.h>
#include <RendererShaders/VirtualShadowShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualShadowShaderTypes.h>
#include <Shared/VirtualShadowMeshLayout.h>

#include "EngineComputeDispatch.h"
#include "ListCapacity.h"
#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"

namespace rocks::render {

namespace virtual_shadow_mesh_gpu {

namespace layout = virtual_shadow_layout;

TraceScopeName ClearBoardPassName("Renderer.VirtualShadowClearMeshCounts");
TraceScopeName ClearPassName("Renderer.VirtualShadowClearMeshes");
TraceScopeName CullPassName("Renderer.VirtualShadowCullMeshes");
TraceScopeName ArgumentsPassName("Renderer.VirtualShadowMeshArguments");
TraceScopeName SortPassName("Renderer.VirtualShadowSortMeshes");

constexpr char BoardLabel[] = "VirtualShadowMeshCounts";

// 셰이더의 VirtualShadowMeshGroupSize다.
constexpr uint32 GroupThreads = 64;

graphics::PipelineBindingNames BindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = VirtualShadowSceneName;
    names.bufferViews[1] = VirtualShadowInstanceGroupsName;
    names.bufferViews[2] = VirtualShadowMeshInputsName;
    names.bufferViews[3] = VirtualShadowMapsName;
    names.bufferViews[4] = VirtualShadowFlagsName;
    names.bufferViews[5] = VirtualShadowTableName;
    names.bufferViews[6] = VirtualShadowOffsetsName;
    names.writableBuffers[0] = VirtualShadowRecordsName;
    names.writableBuffers[1] = VirtualShadowMeshStateName;
    names.writableBuffers[2] = VirtualShadowMeshItemsName;
    names.writableBuffers[3] = VirtualShadowMeshCountsName;
    names.writableBuffers[4] = VirtualShadowMeshArgumentsName;
    names.writableBuffers[5] = VirtualShadowMeshInstancesName;
    names.writableTextures[6] = VirtualShadowMeshStatsName;
    return names;
}

Result<GraphBufferView> UploadInputs(RenderGraph& graph, const VirtualShadowMeshViewInputs& inputs,
                                     const VirtualShadowMeshPlaces& places) noexcept {
    auto words = graph.Arena().TryNewArray<uint32>(places.words);
    if (!words) {
        return Result<GraphBufferView>::Failure(words.Error());
    }

    EncodeVirtualShadowMeshInputs(inputs.draws, inputs.templates, places,
                                  Span<uint32>(words.Value().Data(), words.Value().Size()));
    return engine_compute::UploadRawBuffer(
        graph,
        engine_compute::BytesOf(Span<const uint32>(words.Value().Data(), words.Value().Size())),
        "VirtualShadowMeshInputs");
}

// raw로 쓴 버퍼를 형식이 있는 uint로 읽는 view다.
Result<GraphBufferView> UintView(RenderGraph& graph, GraphBuffer buffer) noexcept {
    graphics::BufferViewDesc desc;
    desc.format = graphics::PixelFormat::R32Uint;
    return graph.CreateBufferView(buffer, desc);
}

// 가림을 보지 않을 때 셰이더의 HZB 자리를 채우는 1×1 텍스처다.
Result<GraphTextureView> MakeNoHzb(RenderGraph& graph) noexcept {
    auto texture =
        post_pass::AddEmptyTexture(graph, 1, graphics::PixelFormat::R32Float, "VirtualShadowNoHzb");
    return texture ? graph.CreateTextureView(texture.Value(), graphics::TextureViewDesc{})
                   : Result<GraphTextureView>::Failure(texture.Error());
}

} // namespace virtual_shadow_mesh_gpu

uint32 VirtualShadowMeshItemLimit(const graphics::DeviceLimits& limits, uint32 slots) noexcept {
    using namespace virtual_shadow_layout;
    const uint64 heads = uint64{slots} * VirtualShadowMeshHeadWords;
    // 버퍼 하나의 한도는 raw로 쓸 때의 것도 지킨다. 두 한도 모두 word로 센다.
    const uint64 bufferWords =
        math::Min(limits.bufferBytes, limits.storageBufferBytes) / sizeof(uint32);
    const uint64 instanceWords = math::Min(bufferWords, uint64{limits.texelBufferElements});
    if (instanceWords <= heads) {
        return 0;
    }

    const uint64 items = math::Min((instanceWords - heads) / VirtualShadowMeshInstanceWords,
                                   bufferWords / VirtualShadowMeshItemWords);
    return static_cast<uint32>(math::Min(items, uint64{VirtualShadowMeshMaxItems}));
}

uint64 VirtualShadowMeshArgumentOffset(uint32 slot) noexcept {
    using namespace virtual_shadow_layout;
    return (VirtualShadowMeshDrawArguments + uint64{slot} * VirtualShadowMeshDrawArgumentWords) *
           sizeof(uint32);
}

VirtualShadowMeshGpu::VirtualShadowMeshGpu(Allocator& allocator) noexcept
    : allocator_(&allocator), board_(allocator, virtual_shadow_mesh_gpu::BoardLabel) {
}

Result<void> VirtualShadowMeshGpu::Open(ShaderSet& shaders) noexcept {
    Shaders opened;
    struct Request {
        const shader::ShaderTypeName* type;
        PostShaderPass* pass;
    };

    const Request requests[] = {{&VirtualShadowMeshCullComputeType, &opened.cull},
                                {&VirtualShadowMeshArgsComputeType, &opened.arguments},
                                {&VirtualShadowMeshSortComputeType, &opened.sort}};
    for (const Request& request : requests) {
        auto pass =
            post_pass::OpenPass(*allocator_, shaders, *request.type, 0,
                                shader::ShaderParameterLayoutOf<VirtualShadowMeshParameters>(),
                                virtual_shadow_mesh_gpu::BindingNames());
        if (!pass) {
            return Result<void>::Failure(pass.Error());
        }

        *request.pass = Move(pass.Value());
    }

    shaders_ = Move(opened);
    return Result<void>::Success();
}

void VirtualShadowMeshGpu::Collect(graphics::Device& device) noexcept {
    namespace layout = virtual_shadow_layout;
    StatsBoardInfo info;
    while (board_.TryRead(device, info)) {
        const Span<const uint32> words = board_.Words();
        uint32 wanted = 0;
        uint32 hidden = 0;
        for (usize row = 0; row < words.Size(); row += layout::VirtualShadowMeshStatWords) {
            wanted = math::Max(wanted, words[row + layout::VirtualShadowMeshStateItems]);
            hidden += words[row + layout::VirtualShadowMeshStateHidden];
        }

        wanted_ = wanted;
        hidden_ = hidden;
        if (wanted > info.capacity) {
            bool full = false;
            capacity_ = math::Max(capacity_, GrownListCapacity(info.capacity, wanted,
                                                               VirtualShadowMeshMaxItems, full));
            if (full) {
                ReportOverflow(VirtualShadowMeshMaxItems);
            }
        }
    }
}

void VirtualShadowMeshGpu::ReportOverflow(uint32 limit) noexcept {
    if (!overflowReported_) {
        overflowReported_ = true;
        Log::Warning(LogRenderer,
                     "Virtual shadows need {Items} mesh page entries but hold at most {Limit}, so "
                     "some mesh shadows are not drawn. Lower the shadow resolution or the number "
                     "of shadow-casting instances",
                     wanted_, limit);
    }
}

void VirtualShadowMeshGpu::RequestReadback(const SceneGpuFrame& frame) noexcept {
    board_.RequestReadback(frame);
}

Result<void> VirtualShadowMeshGpu::BeginFrame(const SceneGpuFrame& frame,
                                              uint32 viewCount) noexcept {
    viewCount_ = 0;
    views_ = 0;
    if (!IsOpen() || viewCount == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto board = board_.Create(frame.graph, virtual_shadow_layout::VirtualShadowMeshStatWords,
                               viewCount, virtual_shadow_mesh_gpu::ClearBoardPassName);
    if (!board) {
        return Result<void>::Failure(board.Error());
    }

    boardView_ = board.Value();
    viewCount_ = viewCount;
    frameCapacity_ = capacity_;
    return Result<void>::Success();
}

Result<VirtualShadowMeshList>
VirtualShadowMeshGpu::AddView(const SceneGpuFrame& frame,
                              const VirtualShadowMeshViewInputs& inputs) noexcept {
    using namespace virtual_shadow_mesh_gpu;
    using Out = Result<VirtualShadowMeshList>;
    if (inputs.draws.overflowed) {
        Log::Error(LogRenderer,
                   "The instances of the virtual shadow meshes do not fit in one list");
        return Out::Failure(ErrorCode::CapacityExceeded);
    }

    if (views_ >= viewCount_ || inputs.draws.batches.IsEmpty() ||
        inputs.templates.Size() != inputs.draws.drawCount || inputs.pages == nullptr ||
        inputs.pages->redraw == nullptr || inputs.scans == nullptr || !inputs.scans->ready) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    RenderGraph& graph = frame.graph;
    const uint32 batches = static_cast<uint32>(inputs.draws.batches.Size());
    const uint32 slots =
        static_cast<uint32>(inputs.templates.Size()) * layout::VirtualShadowMeshWindowSizes;
    const uint32 capacity =
        math::Min(frameCapacity_, VirtualShadowMeshItemLimit(frame.device.Caps().limits, slots));
    if (capacity == 0) {
        Log::Error(LogRenderer,
                   "Virtual shadow mesh lists for {Slots} draw slots do not fit in a buffer of "
                   "this device",
                   slots);
        return Out::Failure(ErrorCode::CapacityExceeded);
    }

    if (capacity < frameCapacity_ && wanted_ > capacity) {
        ReportOverflow(capacity);
    }

    const VirtualShadowMeshPlaces places = PlaceVirtualShadowMeshInputs(inputs.draws);
    auto uploaded = UploadInputs(graph, inputs, places);
    auto state = radia_lighting::CreateRawBuffer(graph, layout::VirtualShadowMeshStateWords,
                                                 "VirtualShadowMeshState");
    auto items = radia_lighting::CreateRawBuffer(
        graph, uint64{capacity} * layout::VirtualShadowMeshItemWords, "VirtualShadowMeshItems");
    auto counts = radia_lighting::CreateRawBuffer(graph, slots, "VirtualShadowMeshSlotCounts");
    auto arguments = radia_lighting::CreateRawBuffer(
        graph,
        layout::VirtualShadowMeshDrawArguments +
            uint64{slots} * layout::VirtualShadowMeshDrawArgumentWords,
        "VirtualShadowMeshArguments", true);
    auto instances = radia_lighting::CreateRawBuffer(
        graph,
        uint64{slots} * layout::VirtualShadowMeshHeadWords +
            uint64{capacity} * layout::VirtualShadowMeshInstanceWords,
        "VirtualShadowMeshInstances");
    auto* parameters = graph.AllocateParameters<VirtualShadowMeshParameters>();
    if (!uploaded || !state || !items || !counts || !arguments || !instances) {
        return Out::Failure(!uploaded    ? uploaded.Error()
                            : !state     ? state.Error()
                            : !items     ? items.Error()
                            : !counts    ? counts.Error()
                            : !arguments ? arguments.Error()
                                         : instances.Error());
    }

    const bool occlusion = !inputs.pages->hzb.IsNull();
    auto hzb = occlusion ? Result<GraphTextureView>::Success(inputs.pages->hzb) : MakeNoHzb(graph);
    if (!hzb) {
        return Out::Failure(hzb.Error());
    }

    auto countsView = UintView(graph, counts.Value());
    auto instancesView = UintView(graph, instances.Value());
    if (parameters == nullptr || !countsView || !instancesView) {
        return Out::Failure(parameters == nullptr ? ErrorCode::OutOfMemory
                            : !countsView         ? countsView.Error()
                                                  : instancesView.Error());
    }

    radia_lighting::GraphViews views(graph);
    parameters->virtualShadowScene.view = inputs.scene;
    parameters->virtualShadowInstanceGroups.view = inputs.instanceGroups;
    parameters->virtualShadowMeshInputs.view = uploaded.Value();
    parameters->virtualShadowMaps.view = inputs.pages->maps;
    parameters->virtualShadowFlags.view = views.Read(inputs.pages->flags);
    parameters->virtualShadowTable.view = views.Read(inputs.pages->table);
    parameters->virtualShadowHzb.view = hzb.Value();
    parameters->virtualShadowRecords.view = views.Write(inputs.pages->records);
    parameters->virtualShadowMeshState.view = views.Write(state.Value());
    parameters->virtualShadowMeshItems.view = views.Write(items.Value());
    parameters->virtualShadowMeshCounts.view = views.Write(counts.Value());
    parameters->virtualShadowMeshArguments.view = views.Write(arguments.Value());
    parameters->virtualShadowMeshInstances.view = views.Write(instances.Value());
    parameters->virtualShadowMeshStats.view = boardView_;
    if (auto made = views.Status(); !made) {
        return Out::Failure(made.Error());
    }

    const GraphBufferView cleared[] = {parameters->virtualShadowMeshState.view,
                                       parameters->virtualShadowMeshCounts.view};
    if (auto done = engine_compute::AddRawClear(graph, cleared, 0, ClearPassName,
                                                "Virtual shadow mesh counts");
        !done) {
        return Out::Failure(done.Error());
    }

    VirtualShadowMeshConstants constants{};
    constants.virtualShadowMeshSizes =
        shader::ShaderUint4{batches, slots, capacity, VirtualShadowPoolRowPages(inputs.poolPages)};
    constants.virtualShadowMeshPlaces =
        shader::ShaderUint4{places.drawLists, places.lights, places.cameras, places.templates};
    constants.virtualShadowMeshRuns = shader::ShaderUint4{places.runs, places.groups, 0, 0};
    shader::ShaderFloat3 high;
    shader::ShaderFloat3 low;
    SplitDoubleFloat(inputs.camera, high, low);
    constants.virtualShadowMeshCameraHigh =
        shader::ShaderFloat4{high.x, high.y, high.z, static_cast<float>(views_)};
    constants.virtualShadowMeshCameraLow =
        shader::ShaderFloat4{low.x, low.y, low.z, occlusion ? 1.0f : 0.0f};
    const auto dispatch = [&](const PostShaderPass& pass, TraceScopeName& name,
                              ComputeGroupCount groups,
                              const engine_compute::IndirectGroups& indirect = {}) noexcept {
        return engine_compute::AddDispatch(graph, frame.cache, frame.shaders, pass.entry, *pass.map,
                                           BindingNames(), parameters, constants,
                                           GraphTextureView{}, groups, name, indirect);
    };
    if (auto added = dispatch(shaders_.cull, CullPassName, WrapGroupCount(batches)); !added) {
        return Out::Failure(added.Error());
    }

    const VirtualShadowListCount wanted[] = {{layout::VirtualShadowMeshStateItems, capacity}};
    if (auto noted = inputs.pages->redraw->Note(frame, state.Value(), wanted); !noted) {
        return Out::Failure(noted.Error());
    }

    auto offsets = AddExclusiveScanPasses(graph, *inputs.scans, countsView.Value(), slots,
                                          "VirtualShadowMeshOffsets");
    if (!offsets) {
        return Out::Failure(offsets.Error());
    }

    // 앞의 pass는 이 자원을 쓰지 않아 접근으로 적지 않았다.
    parameters->virtualShadowOffsets.view = offsets.Value().read;
    if (auto added = dispatch(shaders_.arguments, ArgumentsPassName,
                              WrapGroupCount(GroupsFor(slots, GroupThreads)));
        !added) {
        return Out::Failure(added.Error());
    }

    if (auto added = dispatch(
            shaders_.sort, SortPassName, ComputeGroupCount{},
            engine_compute::IndirectGroups{
                arguments.Value(), layout::VirtualShadowMeshSortArguments * sizeof(uint32)});
        !added) {
        return Out::Failure(added.Error());
    }

    ++views_;
    VirtualShadowMeshList list;
    list.arguments = arguments.Value();
    list.instanceBuffer = instances.Value();
    list.instances = instancesView.Value();
    return Out::Success(list);
}

Result<void> VirtualShadowMeshGpu::EndFrame(const SceneGpuFrame& frame) noexcept {
    if (viewCount_ == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StatsBoardInfo info{viewCount_, frameCapacity_};
    viewCount_ = 0;
    return board_.Export(frame, info);
}

void VirtualShadowMeshGpu::Release(graphics::Device& device,
                                   Array<RenderHandle>& retired) noexcept {
    board_.Release(device, retired);
    viewCount_ = 0;
    views_ = 0;
}

} // namespace rocks::render
