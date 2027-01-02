#include <Renderer/PolyteCullGpu.h>

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/RadiaCaptureDraws.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualShadowPagesGpu.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>
#include <RendererShaders/VirtualShadowShaderTypes.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteMaterialRasterLayout.h>
#include <Shared/VirtualShadowLayout.h>

#include "EngineComputeDispatch.h"
#include "OwnedBuffer.h"
#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"

namespace rocks::render {

static_assert(RadiaMaxPolytePages == polyte_layout::PolyteMaxCullViews);

namespace {

namespace layout = polyte_layout;

TraceScopeName PolyteCullClearPassName("Renderer.PolyteCullClear");
TraceScopeName PolyteCullArgsPassName("Renderer.PolyteCullArgs");
TraceScopeName PolyteInstanceCullPassName("Renderer.PolyteInstanceCull");
TraceScopeName PolyteNodeCullPassName("Renderer.PolyteNodeCull");
TraceScopeName PolyteClusterCullPassName("Renderer.PolyteClusterCull");
TraceScopeName PolyteCullCountersPassName("Renderer.PolyteCullCounters");
TraceScopeName PolyteNoHzbPassName("Renderer.PolyteNoHzb");

constexpr char PolyteCullBoardLabel[] = "PolyteCullCounters";
constexpr uint64 PolyteItemBytes = uint64{layout::PolyteItemWords} * sizeof(uint32);

static_assert(sizeof(PolyteCullCandidate) == layout::PolyteCandidateWords * sizeof(uint32));
// 구간의 payload에 첫 view와 플래그가 모두 든다.
static_assert(PolyteMapRun::RowBits == layout::PolyteRowBits &&
              PolyteMapRun::ViewBits == layout::PolyteMapRunViewBits);
static_assert(layout::PolyteRowMask == (1u << layout::PolyteRowBits) - 1u);
static_assert(layout::PolyteMaxCullViews == 1u << layout::PolyteMapRunViewBits);
static_assert(PolyteMapRun::Payload(PolyteMapRun::ViewMask, ~layout::PolyteRowMask) <=
              InstanceRun::MaxPayload);

// 가림을 보지 않는 단계에서 셰이더의 HZB 자리만 채우는 1×1 텍스처다.
Result<GraphTextureView> MakePolyteNoHzb(RenderGraph& graph) noexcept {
    using Out = Result<GraphTextureView>;
    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = graphics::PixelFormat::R32Float;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto texture = graph.CreateTexture(desc, "PolyteNoHzb");
    if (!texture) {
        return Out::Failure(texture.Error());
    }

    GraphPassAccesses accesses(graph);
    accesses.RenderTarget(texture.Value(), GraphLoadAction::Clear, graphics::ClearColor{});
    auto cleared = graph.AddPass(PolyteNoHzbPassName, GraphPassKind::Raster, GraphPassFlags::None,
                                 accesses, [](GraphPassContext&) noexcept {});
    return cleared ? graph.CreateTextureView(texture.Value(), graphics::TextureViewDesc{})
                   : Out::Failure(cleared.Error());
}

// 한 단계의 pass들을 차례로 넣는다. 처음 난 오류 뒤로는 넣지 않는다.
class PolyteCullRecorder {
public:
    PolyteCullRecorder(const SceneGpuFrame& frame, const PolyteCullParameters* parameters,
                       const PolyteCullConstants& constants) noexcept
        : frame_(frame), parameters_(parameters), constants_(constants) {
    }

    void Dispatch(const PostShaderPass& pass, TraceScopeName& name, ComputeGroupCount groups,
                  const engine_compute::IndirectGroups& indirect = {}) noexcept {
        if (!status_) {
            return;
        }

        status_ =
            engine_compute::AddDispatch(frame_.graph, frame_.cache, frame_.shaders, pass.entry,
                                        *pass.map, parameters_, constants_, groups, name, indirect);
    }

    // 인자를 만들고 그 수만큼 부른다. first는 노드의 첫 구간인가다.
    void DispatchCounted(const PostShaderPass& arguments, uint32 kind, bool first,
                         GraphBuffer buffer, const PostShaderPass& pass,
                         TraceScopeName& name) noexcept {
        constants_.polyteControl.z = kind;
        constants_.polyteControl.w = first ? 0u : 1u;
        Dispatch(arguments, PolyteCullArgsPassName, ComputeGroupCount{1, 1, 1});
        Dispatch(pass, name, ComputeGroupCount{}, engine_compute::IndirectGroups{buffer, 0});
    }

    Result<void> Status() const noexcept {
        return status_ ? Result<void>::Success() : Result<void>::Failure(status_.Error());
    }

private:
    const SceneGpuFrame& frame_;
    const PolyteCullParameters* parameters_;
    PolyteCullConstants constants_;
    Result<void> status_ = Result<void>::Success();
};

bool AreCandidatesValid(const PolyteCullInputs& inputs) noexcept {
    if (inputs.views.IsEmpty() || inputs.views.Size() > layout::PolyteMaxCullViews) {
        return false;
    }

    for (const PolyteCullCandidate& candidate : inputs.candidates) {
        if (candidate.view >= inputs.views.Size()) {
            return false;
        }
    }

    return true;
}

// 셰이더가 구간과 그 맵 mask를 펴서 얻는 인스턴스(맵과 mip마다 하나)의 수다. view가 모자란 구간이
// 있으면 0이다.
uint64 MapInstancesOf(const PolyteVirtualShadowInputs& shadows,
                      Span<const PolyteCullView> views) noexcept {
    if (shadows.pages == nullptr || shadows.rowPages == 0 ||
        views.Size() > layout::PolyteMaxCullViews) {
        return 0;
    }

    uint64 instances = 0;
    for (const InstanceRun& run : shadows.runs) {
        const uint32 firstView = PolyteMapRun::FirstView(run.Payload());
        if (run.mask == 0 || firstView >= views.Size()) {
            return 0;
        }

        // 방향광의 맵은 mip이 하나다.
        const PolyteCullView& first = views[firstView];
        const uint32 mips = IsOrthographicPolyteCamera(first.current)
                                ? 1u
                                : virtual_shadow_layout::VirtualShadowMipCount - first.shadowMip;
        const uint32 maps = 32u - platform::PlatformMath::CountLeadingZeros32(run.mask);
        if (views.Size() - firstView < uint64{maps} * mips) {
            return 0;
        }

        instances += uint64{platform::PlatformMath::PopCount32(run.mask)} * mips * run.Count();
    }

    return instances;
}

// 묶음과 구간을 셰이더가 읽는 차례로 잇는다. 구간은 묶음의 수만큼의 word 뒤에서 시작한다.
Result<GraphBufferView> UploadPolyteRuns(RenderGraph& graph,
                                         const PolyteVirtualShadowInputs& shadows) noexcept {
    const Span<const uint8> batches = engine_compute::BytesOf(shadows.runBatches);
    const Span<const uint8> runs = engine_compute::BytesOf(shadows.runs);
    auto bytes = graph.Arena().TryNewArray<uint8>(batches.Size() + runs.Size());
    if (!bytes) {
        return Result<GraphBufferView>::Failure(bytes.Error());
    }

    platform::MemoryCopy(bytes.Value().Data(), batches.Data(), batches.Size());
    platform::MemoryCopy(bytes.Value().Data() + batches.Size(), runs.Data(), runs.Size());
    return engine_compute::UploadRawBuffer(
        graph, Span<const uint8>(bytes.Value().Data(), bytes.Value().Size()), "PolyteRuns");
}

bool HasCandidates(const PolyteCullInputs& inputs) noexcept {
    return inputs.virtualShadows != nullptr ? !inputs.virtualShadows->runBatches.IsEmpty()
                                            : !inputs.candidates.IsEmpty();
}

} // namespace

PolyteCullGpu::PolyteCullGpu(Allocator& allocator) noexcept : allocator_(&allocator) {
}

Result<void> PolyteCullGpu::Open(ShaderSet& shaders) noexcept {
    Shaders opened;
    struct Request {
        const shader::ShaderTypeName* type;
        PostShaderPass* pass;
    };

    if (auto view = OpenViewShaders(shaders, 0, opened.view); !view) {
        return view;
    }

    const Request requests[] = {{&PolyteCullArgsComputeType, &opened.arguments},
                                {&PolyteCullCountersComputeType, &opened.counters}};
    for (const Request& request : requests) {
        auto pass = post_pass::OpenPass(*allocator_, shaders, *request.type, 0,
                                        shader::ShaderParameterLayoutOf<PolyteCullParameters>());
        if (!pass) {
            return Result<void>::Failure(pass.Error());
        }

        *request.pass = Move(pass.Value());
    }

    shaders_ = Move(opened);
    return Result<void>::Success();
}

Result<void> PolyteCullGpu::OpenViewShaders(ShaderSet& shaders, uint32 permutation,
                                            ViewShaders& out) noexcept {
    ViewShaders opened;
    struct Request {
        const shader::ShaderTypeName* type;
        PostShaderPass* pass;
    };

    const Request requests[] = {{&PolyteInstanceCullComputeType, &opened.instances},
                                {&PolyteNodeCullComputeType, &opened.nodes},
                                {&PolyteClusterCullComputeType, &opened.clusters}};
    for (const Request& request : requests) {
        auto pass = post_pass::OpenPass(*allocator_, shaders, *request.type, permutation,
                                        shader::ShaderParameterLayoutOf<PolyteCullParameters>());
        if (!pass) {
            return Result<void>::Failure(pass.Error());
        }

        *request.pass = Move(pass.Value());
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<void> PolyteCullGpu::OpenVirtualShadows(ShaderSet& shaders) noexcept {
    return OpenViewShaders(shaders, 1, virtualShadow_);
}

Result<PolyteCullOutput> PolyteCullGpu::AddMain(const SceneGpuFrame& frame,
                                                const PolyteSettings& settings,
                                                const PolyteCullInputs& inputs) noexcept {
    using Out = Result<PolyteCullOutput>;
    lists_ = Lists{};
    if (inputs.meshes == nullptr || !HasCandidates(inputs)) {
        return Out::Success(PolyteCullOutput{});
    }

    const PolyteVirtualShadowInputs* const shadows = inputs.virtualShadows;
    const uint64 mapInstances =
        shadows != nullptr ? MapInstancesOf(*shadows, inputs.views) : uint64{0};
    const bool valid =
        shadows != nullptr ? HasVirtualShadows() && mapInstances != 0 : AreCandidatesValid(inputs);
    const usize candidateCount =
        shadows != nullptr ? shadows->runs.Size() : inputs.candidates.Size();
    if (!IsOpen() || inputs.instanceGroups.IsNull() || inputs.instanceCustomData.IsNull() ||
        !valid) {
        Log::Error(
            LogRenderer,
            "Polyte culling cannot run: {Views} views, {Candidates} candidates, shaders open "
            "{Open}, instance group values {Groups}, custom data {Custom}, virtual shadows "
            "{Shadows}",
            inputs.views.Size(), candidateCount, IsOpen(), !inputs.instanceGroups.IsNull(),
            !inputs.instanceCustomData.IsNull(), shadows != nullptr);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto made = CreateLists(frame, settings, inputs, mapInstances);
    if (made) {
        made = AddPhase(frame, lists_.needsPost ? layout::PolyteCullMain : layout::PolyteCullAll,
                        shadows != nullptr ? shadows->pages->hzb : inputs.previousHzb);
    }

    if (!made) {
        lists_ = Lists{};
        return Out::Failure(made.Error());
    }

    PolyteCullOutput output;
    output.state = lists_.state;
    output.visible = lists_.visible;
    output.scene = lists_.scene;
    output.skin = lists_.skin;
    output.attachments = inputs.meshes->attachments;
    output.instanceCustomData = lists_.instanceCustomData;
    output.views = lists_.views;
    output.capacity = lists_.capacity;
    output.hasVoxels = inputs.meshes->hasVoxels;
    output.windowStart =
        shadows != nullptr
            ? lists_.capacity.visible * (layout::PolyteItemWords + layout::PolyteVoxelDrawWords)
            : 0u;
    output.needsPost = lists_.needsPost;
    return Out::Success(output);
}

Result<void> PolyteCullGpu::CreateLists(const SceneGpuFrame& frame, const PolyteSettings& settings,
                                        const PolyteCullInputs& inputs,
                                        uint64 mapInstances) noexcept {
    RenderGraph& graph = frame.graph;
    // 장치가 셰이더 버퍼 하나로 묶을 수 있는 크기를 넘지 않는다.
    const uint64 deviceBytes = frame.device.Caps().limits.storageBufferBytes;
    const auto itemLimit = [deviceBytes](uint64 itemBytes) noexcept {
        return static_cast<uint32>(
            math::Min(deviceBytes / itemBytes, uint64{NumericLimits<uint32>::Max()}));
    };
    const uint32 deviceLimit = itemLimit(PolyteItemBytes);
    // 가상 그림자는 voxel 목록의 자리를 늘 두고 그 뒤에 창을 둔다.
    const PolyteVirtualShadowInputs* const shadows = inputs.virtualShadows;
    const uint32 extraWords = shadows != nullptr
                                  ? layout::PolyteVoxelDrawWords + layout::PolyteWindowWords
                              : inputs.meshes->hasVoxels ? layout::PolyteVoxelDrawWords
                                                         : 0u;
    const uint32 visibleLimit = itemLimit(PolyteItemBytes + uint64{extraWords} * sizeof(uint32));
    lists_.capacity.nodes = math::Clamp(capacity_.nodes, 1u, deviceLimit);
    lists_.capacity.clusters = math::Clamp(capacity_.clusters, 1u, deviceLimit);
    lists_.capacity.visible = math::Clamp(capacity_.visible, 1u, visibleLimit);
    lists_.capacity.material = math::Clamp(capacity_.material, 1u, deviceLimit);
    // 변위의 버퍼 하나에 함께 드는 둘은 PolyteTessellateGpu가 장치 크기에 맞춘다.
    lists_.capacity.patches = math::Max(capacity_.patches, 1u);
    lists_.capacity.microTriangles = math::Max(capacity_.microTriangles, 1u);
    lists_.candidateCount = static_cast<uint32>(shadows != nullptr ? shadows->runBatches.Size()
                                                                   : inputs.candidates.Size());
    lists_.postCapacity = lists_.candidateCount;
    if (shadows != nullptr) {
        // 맵과 mip마다 보류한다. 자리가 없으면 셰이더가 보류하지 않고 그리므로 노드의 용량까지만
        // 둔다. HZB가 없으면 묶을 자리만 채운다.
        lists_.needsPost = !shadows->pages->hzb.IsNull();
        const uint32 most = math::Min(lists_.capacity.nodes, deferredLimit_);
        lists_.postCapacity =
            lists_.needsPost ? static_cast<uint32>(math::Min(mapInstances, uint64{most})) : 1u;
    } else if (!inputs.previousHzb.IsNull()) {
        for (const PolyteCullView& view : inputs.views) {
            lists_.needsPost = lists_.needsPost || view.occlusion;
        }
    }

    struct Request {
        GraphBuffer* target;
        uint64 words;
        const char* name;
        bool indirect;
    };

    constexpr uint64 ArgumentWords = sizeof(graphics::DispatchIndirectArguments) / sizeof(uint32);
    const Request requests[] = {
        {&lists_.state, layout::PolyteStateWords, "PolyteState", false},
        {&lists_.nodes, uint64{lists_.capacity.nodes} * layout::PolyteItemWords, "PolyteNodes",
         false},
        {&lists_.clusters, uint64{lists_.capacity.clusters} * layout::PolyteItemWords,
         "PolyteClusters", false},
        {&lists_.visible, uint64{lists_.capacity.visible} * (layout::PolyteItemWords + extraWords),
         "PolyteVisible", false},
        {&lists_.postInstances, uint64{lists_.postCapacity} * layout::PolyteCandidateWords,
         "PolytePostInstances", false},
        {&lists_.arguments, ArgumentWords, "PolyteCullArguments", true}};
    for (const Request& request : requests) {
        auto made =
            radia_lighting::CreateRawBuffer(graph, request.words, request.name, request.indirect);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        *request.target = made.Value();
    }

    auto rows =
        graph.Arena().TryNewArray<shader::ShaderFloat4>(inputs.views.Size() * PolyteCullViewRows);
    if (!rows) {
        return Result<void>::Failure(rows.Error());
    }

    for (usize index = 0; index < inputs.views.Size(); ++index) {
        EncodePolyteCullView(inputs.views[index], settings,
                             rows.Value().Slice(index * PolyteCullViewRows, PolyteCullViewRows));
    }

    auto candidates =
        shadows != nullptr
            ? UploadPolyteRuns(graph, *shadows)
            : engine_compute::UploadRawBuffer(graph, engine_compute::BytesOf(inputs.candidates),
                                              "PolyteCandidates");
    auto views = UploadFloat4Buffer(
        graph, Span<const shader::ShaderFloat4>(rows.Value().Data(), rows.Value().Size()),
        "PolyteCullViews");
    radia_lighting::GraphViews made(graph);
    const GraphBufferView state = made.Write(lists_.state);
    auto status = made.Status();
    if (!candidates || !views || !status) {
        return Result<void>::Failure(!candidates ? candidates.Error()
                                     : !views    ? views.Error()
                                                 : status.Error());
    }

    lists_.skin = inputs.skin;
    if (lists_.skin.IsNull()) {
        // 셰이더가 묶는 이름을 채운다. 스킨 메시가 없으면 아무도 읽지 않는다.
        const shader::ShaderFloat4 noSkin{};
        auto empty =
            UploadFloat4Buffer(graph, Span<const shader::ShaderFloat4>(&noSkin, 1), "PolyteNoSkin");
        if (!empty) {
            return Result<void>::Failure(empty.Error());
        }

        lists_.skin = empty.Value();
    }

    lists_.sections = inputs.sections;
    lists_.findsFlat = !lists_.sections.IsNull();
    if (!lists_.findsFlat) {
        const uint32 noSection = 0;
        auto empty = UploadUintBuffer(graph, Span<const uint32>(&noSection, 1), "PolyteNoSections");
        if (!empty) {
            return Result<void>::Failure(empty.Error());
        }

        lists_.sections = empty.Value();
    }

    lists_.scene = inputs.scene;
    lists_.instanceGroups = inputs.instanceGroups;
    lists_.instanceCustomData = inputs.instanceCustomData;
    lists_.candidates = candidates.Value();
    lists_.views = views.Value();
    lists_.meshes = inputs.meshes;
    if (shadows != nullptr) {
        lists_.shadowMaps = shadows->pages->maps;
        lists_.shadowFlags = shadows->pages->flags;
        lists_.shadowTable = shadows->pages->table;
        lists_.shadowRecords = shadows->pages->records;
        lists_.shadowRowPages = shadows->rowPages;
    }

    return engine_compute::AddRawClear(graph, Span<const GraphBufferView>(&state, 1), 0,
                                       PolyteCullClearPassName, "Polyte culling counters");
}

Result<void> PolyteCullGpu::AddPhase(const SceneGpuFrame& frame, uint32 phase,
                                     GraphTextureView hzb) noexcept {
    RenderGraph& graph = frame.graph;
    const bool shadows = lists_.shadowRowPages != 0;
    const ViewShaders& shaders = shadows ? virtualShadow_ : shaders_.view;
    if (hzb.IsNull()) {
        auto none = MakePolyteNoHzb(graph);
        if (!none) {
            return Result<void>::Failure(none.Error());
        }

        hzb = none.Value();
    }

    auto* parameters = graph.AllocateParameters<PolyteCullParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    radia_lighting::GraphViews views(graph);
    parameters->polyteScene.view = lists_.scene;
    parameters->polyteSkin.view = lists_.skin;
    parameters->polyteAttachments.view = lists_.meshes->attachments;
    parameters->polyteCandidates.view = lists_.candidates;
    parameters->polyteViews.view = lists_.views;
    parameters->polytePages.view = lists_.meshes->pages;
    parameters->polyteHierarchy.view = lists_.meshes->hierarchy;
    parameters->polyteMeshes.view = lists_.meshes->meshes;
    parameters->polyteLeaves.view = lists_.meshes->leaves;
    parameters->polyteSections.view = lists_.sections;
    parameters->polyteInstanceGroups.view = lists_.instanceGroups;
    parameters->polyteInstanceCustomData.view = lists_.instanceCustomData;
    parameters->polyteHzb.view = hzb;
    parameters->polytePageRequests.view = lists_.meshes->requests.view;
    parameters->polyteState.view = views.Write(lists_.state);
    parameters->polyteNodes.view = views.Write(lists_.nodes);
    parameters->polyteClusters.view = views.Write(lists_.clusters);
    parameters->polyteVisible.view = views.Write(lists_.visible);
    parameters->polytePostInstances.view = views.Write(lists_.postInstances);
    parameters->polyteArguments.view = views.Write(lists_.arguments);
    if (shadows) {
        parameters->virtualShadowMaps.view = lists_.shadowMaps;
        parameters->virtualShadowFlags.view = views.Read(lists_.shadowFlags);
        parameters->virtualShadowTable.view = views.Read(lists_.shadowTable);
        parameters->virtualShadowRecords.view = views.Write(lists_.shadowRecords);
    }

    if (auto made = views.Status(); !made) {
        return made;
    }

    PolyteCullConstants constants{};
    constants.polyteControl = shader::ShaderUint4{phase, lists_.candidateCount, 0u, 0u};
    constants.polyteCapacity =
        shader::ShaderUint4{lists_.capacity.nodes, lists_.capacity.clusters,
                            lists_.capacity.visible, lists_.meshes->requests.count};
    constants.polyteShadowPool =
        shader::ShaderUint4{lists_.shadowRowPages, lists_.meshes->revision, lists_.postCapacity,
                            lists_.findsFlat ? 1u : 0u};
    PolyteCullRecorder recorder(frame, parameters, constants);
    if (phase == layout::PolyteCullPost) {
        recorder.DispatchCounted(shaders_.arguments, layout::PolyteArgsPostInstances, true,
                                 lists_.arguments, shaders.instances, PolyteInstanceCullPassName);
    } else {
        // 구간의 묶음 하나를 group 하나가 편다.
        const uint32 groups = shadows
                                  ? lists_.candidateCount
                                  : GroupsFor(lists_.candidateCount, layout::PolyteCullGroupSize);
        recorder.Dispatch(shaders.instances, PolyteInstanceCullPassName, WrapGroupCount(groups));
    }

    for (uint32 level = 0; level < lists_.meshes->maxHierarchyDepth; ++level) {
        recorder.DispatchCounted(shaders_.arguments, layout::PolyteArgsNodes, level == 0,
                                 lists_.arguments, shaders.nodes, PolyteNodeCullPassName);
    }

    recorder.DispatchCounted(shaders_.arguments, layout::PolyteArgsClusters, true, lists_.arguments,
                             shaders.clusters, PolyteClusterCullPassName);
    return recorder.Status();
}

Result<void> PolyteCullGpu::AddPost(const SceneGpuFrame& frame,
                                    GraphTextureView currentHzb) noexcept {
    if (!lists_.needsPost) {
        return Result<void>::Success();
    }

    if (currentHzb.IsNull()) {
        Log::Error(LogRenderer, "Polyte culling needs the HZB of this frame for its second pass; "
                                "occluded clusters are not drawn");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    lists_.needsPost = false;
    return AddPhase(frame, layout::PolyteCullPost, currentHzb);
}

Result<void> PolyteCullGpu::AddCounters(const SceneGpuFrame& frame) noexcept {
    if (lists_.state.IsNull()) {
        return Result<void>::Success();
    }

    RenderGraph& graph = frame.graph;
    auto* parameters = graph.AllocateParameters<PolyteCullParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    graphics::TextureDesc desc;
    desc.width = PolyteCullCountersWidth;
    desc.height = 1;
    desc.format = PolyteCullCountersFormat;
    // 장치 readback은 렌더 타깃만 받는다.
    desc.usage = graphics::TextureUsage::RenderTarget | graphics::TextureUsage::Storage;
    auto board = graph.CreateTexture(desc, PolyteCullBoardLabel);
    if (!board) {
        return Result<void>::Failure(board.Error());
    }

    radia_lighting::GraphViews views(graph);
    parameters->polyteState.view = views.Write(lists_.state);
    parameters->polyteCounterTarget.view = views.Write(board.Value());
    if (auto made = views.Status(); !made) {
        return made;
    }

    PolyteCullRecorder recorder(frame, parameters, PolyteCullConstants{});
    recorder.Dispatch(shaders_.counters, PolyteCullCountersPassName, ComputeGroupCount{1, 1, 1});
    if (auto added = recorder.Status(); !added) {
        return added;
    }

    auto exported = graph.ExportTexture(board.Value(), graphics::ResourceAccess::CopySource);
    if (!exported) {
        return Result<void>::Failure(exported.Error());
    }

    HandBackResource(board_, frame.retired, PolyteCullBoardLabel);
    board_ = exported.Value();
    boardDicing_ = dicing_.Scale();
    return Result<void>::Success();
}

void PolyteCullGpu::RestartDicing() noexcept {
    dicing_.Reset();
    boardDicing_ = 0.0f;
    for (float& scale : ringDicing_) {
        scale = 0.0f;
    }
}

void PolyteCullGpu::Collect(graphics::Device& device, const PolyteSettings& settings) noexcept {
    // 아직 센 프레임이 없어도 설정의 상한을 따른다.
    capacity_ = GrowPolyteCullCapacity(capacity_, PolyteCullCounters{}, settings).capacity;
    while (ring_.pending > 0) {
        uint8 bytes[PolyteCullCountersBytes] = {};
        const graphics::ReadbackHandle handle = ring_.Oldest();
        const Result<bool> read = device.TryReadback(handle, Span<uint8>(bytes));
        if (read && !read.Value()) {
            return;
        }

        device.ReleaseReadback(handle);
        const float usedDicing = ringDicing_[ring_.OldestIndex()];
        ring_.PopOldest();
        if (read) {
            Accept(DecodePolyteCullCounters(Span<const uint8>(bytes)), settings, usedDicing);
        } else if (!failureReported_) {
            failureReported_ = true;
            Log::Error(LogRenderer,
                       "Polyte culling counters could not be read: {Error}; list overflow is not "
                       "reported for that frame",
                       ErrorCodeName(read.Error()));
        }
    }
}

void PolyteCullGpu::Accept(const PolyteCullCounters& counters, const PolyteSettings& settings,
                           float usedDicing) noexcept {
    counters_ = counters;
    const PolyteCullGrowth grown = GrowPolyteCullCapacity(capacity_, counters, settings);
    if (grown.overflow && !overflowReported_) {
        overflowReported_ = true;
        Log::Warning(LogRenderer,
                     "Polyte culling lists are full: {Nodes} nodes, {Clusters} candidate clusters, "
                     "{Visible} visible clusters and {Material} material clusters are needed, so "
                     "some surfaces are not drawn. Raise render.polyte.max_nodes, "
                     "render.polyte.max_candidate_clusters, render.polyte.max_visible_clusters or "
                     "render.polyte.max_material_clusters",
                     counters.nodes, counters.clusters, counters.visible,
                     counters.materialClusters);
    }

    const bool grows =
        grown.capacity.nodes > capacity_.nodes || grown.capacity.clusters > capacity_.clusters ||
        grown.capacity.visible > capacity_.visible || grown.capacity.material > capacity_.material;
    if (grows && !growthReported_) {
        growthReported_ = true;
        Log::Info(LogRenderer,
                  "Polyte culling lists were too small for a few frames, so some surfaces were not "
                  "drawn; they now hold {Nodes} nodes, {Clusters} candidate clusters, {Visible} "
                  "visible clusters and {Material} material clusters",
                  grown.capacity.nodes, grown.capacity.clusters, grown.capacity.visible,
                  grown.capacity.material);
    }

    const bool lowered =
        usedDicing > 0.0f &&
        dicing_.Update(PolyteDicingDemand{counters.patches, counters.microTriangles,
                                          settings.maxPatches, settings.maxMicroTriangles},
                       usedDicing);
    if (lowered && !dicingReported_) {
        dicingReported_ = true;
        Log::Warning(LogRenderer,
                     "Displaced Polyte surfaces need {Patches} patches and {Triangles} triangles, "
                     "which is close to or over the limits {MaxPatches} and {MaxTriangles}; they "
                     "are split into larger triangles (scale {Scale}) until they fit. Raise "
                     "render.polyte.dicing_rate, fade the displacement out with distance, or raise "
                     "render.polyte.max_patches and render.polyte.max_micro_triangles",
                     counters.patches, counters.microTriangles, settings.maxPatches,
                     settings.maxMicroTriangles, dicing_.Scale());
    }

    // 배율을 더 낮출 수 있으면 다음 프레임부터 든다. 가장 낮은 배율로 그린 프레임만 본다.
    const bool usedLowest = usedDicing > 0.0f && usedDicing <= dicing_.Scale();
    if (grown.dicingOverflow && dicing_.IsLowest() && usedLowest && !dicingOverflowReported_) {
        dicingOverflowReported_ = true;
        Log::Warning(LogRenderer,
                     "Displaced Polyte surfaces do not fit even with the largest triangles: "
                     "{Patches} patches and {Triangles} triangles are needed, so some surfaces are "
                     "not drawn. Raise render.polyte.max_patches or "
                     "render.polyte.max_micro_triangles",
                     counters.patches, counters.microTriangles);
    }

    const bool patchesLost = counters.queuedPatches > polyte_layout::PolytePatchQueueCapacity ||
                             counters.finishedPatches > polyte_layout::PolytePatchQueueCapacity ||
                             counters.droppedTriangles != 0 || counters.unfinishedPatches != 0;
    if (patchesLost && !patchesLostReported_) {
        patchesLostReported_ = true;
        Log::Warning(LogRenderer,
                     "Displaced Polyte surfaces lost pixels: {Queued} patches to split and "
                     "{Finished} patches to draw for {Capacity} places, {Unfinished} patches that "
                     "stay too large after every split and {Dropped} triangles that cover too many "
                     "pixels. Raise render.polyte.dicing_rate or fade the displacement out with "
                     "distance",
                     counters.queuedPatches, counters.finishedPatches,
                     polyte_layout::PolytePatchQueueCapacity, counters.unfinishedPatches,
                     counters.droppedTriangles);
    }

    overflows_ += patchesLost || counters.nodes > capacity_.nodes ||
                          counters.clusters > capacity_.clusters ||
                          counters.visible > capacity_.visible ||
                          counters.materialClusters > capacity_.material ||
                          counters.patches > capacity_.patches ||
                          counters.microTriangles > capacity_.microTriangles
                      ? 1u
                      : 0u;
    // 상한을 낮춘 설정은 다음 프레임부터 따른다.
    capacity_ = grown.capacity;
}

void PolyteCullGpu::Request(graphics::Device& device, RenderHandleTable& handles,
                            Array<RenderHandle>& retired) noexcept {
    if (board_.IsNull()) {
        return;
    }

    // 고리가 차면 이번 판은 건너뛴다. 다음 판이 거의 같은 값을 준다.
    if (!ring_.Full()) {
        auto texture = handles.Texture(board_);
        auto requested = texture ? device.RequestReadback(texture.Value())
                                 : Result<graphics::ReadbackRequest>::Failure(texture.Error());
        if (requested) {
            ringDicing_[ring_.writeIndex] = boardDicing_;
            ring_.Push(requested.Value().handle);
        } else if (!failureReported_) {
            failureReported_ = true;
            Log::Error(LogRenderer,
                       "Polyte culling counters could not be requested: {Error}; list overflow is "
                       "not reported",
                       ErrorCodeName(requested.Error()));
        }
    }

    // 요청 뒤 이번 프레임에 회수한다(복사가 먼저다).
    HandBackResource(board_, retired, PolyteCullBoardLabel);
}

void PolyteCullGpu::Release(graphics::Device& device, Array<RenderHandle>& retired) noexcept {
    while (ring_.pending > 0) {
        device.ReleaseReadback(ring_.Oldest());
        ring_.PopOldest();
    }

    HandBackResource(board_, retired, PolyteCullBoardLabel);
    lists_ = Lists{};
}

} // namespace rocks::render
