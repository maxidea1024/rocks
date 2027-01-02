#include <Renderer/PolytePatchSplitGpu.h>

#include <Core/Move.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PolyteCullGpu.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/PolyteTessellateGpu.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualShadowPagesGpu.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteMaterialRasterLayout.h>
#include <Shared/PolyteShadingLayout.h>

#include "EngineComputeDispatch.h"
#include "PolyteDisplacementUpload.h"
#include "PolyteNoHzb.h"
#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"

namespace rocks::render {

namespace polyte_patch_split {

namespace layout = polyte_layout;

TraceScopeName ClearPassName("Renderer.PolytePatchSplitClear");
TraceScopeName ArgumentsPassName("Renderer.PolytePatchSplitArgs");
TraceScopeName SplitPassName("Renderer.PolytePatchSplit");
TraceScopeName CountPassName("Renderer.PolytePatchBinCount");
TraceScopeName RowsPassName("Renderer.PolytePatchBinRows");
TraceScopeName ListPassName("Renderer.PolytePatchBinList");

// 셰이더가 uint(R32Uint) 버퍼로 쓰고 읽는 간접 인자다.
struct ArgumentBuffer {
    GraphBuffer buffer;
    GraphBufferView read;
    GraphBufferView write;
};

Result<GraphBufferView> UintView(RenderGraph& graph, GraphBuffer buffer,
                                 graphics::ViewAccess access) noexcept {
    graphics::BufferViewDesc desc;
    desc.format = graphics::PixelFormat::R32Uint;
    desc.access = access;
    return graph.CreateBufferView(buffer, desc);
}

Result<ArgumentBuffer> CreateArguments(RenderGraph& graph, uint64 words,
                                       const char* name) noexcept {
    using Out = Result<ArgumentBuffer>;
    graphics::BufferDesc desc;
    desc.size = words * sizeof(uint32);
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                 graphics::BufferUsage::Indirect;
    auto buffer = graph.CreateBuffer(desc, name);
    if (!buffer) {
        return Out::Failure(buffer.Error());
    }

    auto read = UintView(graph, buffer.Value(), graphics::ViewAccess::Read);
    auto write = UintView(graph, buffer.Value(), graphics::ViewAccess::ReadWrite);
    if (!read || !write) {
        return Out::Failure(!read ? read.Error() : write.Error());
    }

    return Out::Success(ArgumentBuffer{buffer.Value(), read.Value(), write.Value()});
}

// 대기열과 목록의 버퍼를 만들고 카운터와 줄 상태를 비운다. 목록은 쓴 자리만 읽는다.
Result<GraphBuffer> CreatePatches(RenderGraph& graph, uint64 words, uint64 stateWords) noexcept {
    auto patches = radia_lighting::CreateRawBuffer(graph, words, "PolytePatchSplit");
    if (!patches) {
        return Result<GraphBuffer>::Failure(patches.Error());
    }

    graphics::BufferViewDesc range;
    range.kind = graphics::BufferViewKind::Raw;
    range.access = graphics::ViewAccess::ReadWrite;
    range.elementCount = layout::PolytePatchSplitHeaderWords;
    auto header = graph.CreateBufferView(patches.Value(), range);
    range.offset = uint64{layout::PolytePatchRowStart} * sizeof(uint32);
    range.elementCount = stateWords;
    auto state = graph.CreateBufferView(patches.Value(), range);
    if (!header || !state) {
        return Result<GraphBuffer>::Failure(!header ? header.Error() : state.Error());
    }

    const GraphBufferView cleared[] = {header.Value(), state.Value()};
    auto added = engine_compute::AddRawClear(graph, Span<const GraphBufferView>(cleared), 0u,
                                             ClearPassName, "Polyte patch counters");
    return added ? Result<GraphBuffer>::Success(patches.Value())
                 : Result<GraphBuffer>::Failure(added.Error());
}

uint64 RowCountOf(const PolyteMaterialClusterInputs& clusters) noexcept {
    const uint64 viewRows = clusters.sharedRows ? 1 : clusters.viewCount;
    return clusters.columns != 0 ? viewRows * clusters.columns : clusters.binLimit;
}

bool AreValid(const PolyteTessellateInputs& inputs, uint64 rows) noexcept {
    const PolyteMaterialClusterInputs& clusters = inputs.clusters;
    const uint64 columns = clusters.columns != 0 ? clusters.columns : rows;
    bool valid = clusters.meshes != nullptr && !clusters.meshes->patchTable.IsNull() &&
                 !clusters.sections.IsNull() && rows <= layout::PolytePatchMaxRows &&
                 !inputs.views.IsEmpty();
    for (const PolyteDisplacedColumn& column : inputs.columns) {
        valid = valid && column.column < columns;
    }

    return valid;
}

} // namespace polyte_patch_split

PolytePatchSplitGpu::PolytePatchSplitGpu(Allocator& allocator) noexcept : allocator_(&allocator) {
}

Result<void> PolytePatchSplitGpu::Open(ShaderSet& shaders) noexcept {
    shaders_ = Shaders{};
    constexpr uint32 Needed = shader::ShaderFeatureWaveOperations | shader::ShaderFeatureWaveSize32;
    if ((shaders.Library().Facts().features & Needed) != Needed) {
        return Result<void>::Success();
    }

    const auto split = shaders.FindEntry(PolytePatchSplitComputeType.hash);
    if (!split) {
        return Result<void>::Failure(split.Error());
    }

    if (!shaders.EntryFeaturesSupported(split.Value())) {
        return Result<void>::Success();
    }

    Shaders opened;
    struct Request {
        const shader::ShaderTypeName* type;
        PostShaderPass* pass;
    };

    const Request requests[] = {{&PolytePatchSplitArgsComputeType, &opened.arguments},
                                {&PolytePatchSplitComputeType, &opened.split},
                                {&PolytePatchBinCountComputeType, &opened.count},
                                {&PolytePatchBinRowsComputeType, &opened.rows},
                                {&PolytePatchBinListComputeType, &opened.list}};
    for (const Request& request : requests) {
        auto pass =
            post_pass::OpenPass(*allocator_, shaders, *request.type, 0,
                                shader::ShaderParameterLayoutOf<PolytePatchSplitParameters>());
        if (!pass) {
            return Result<void>::Failure(pass.Error());
        }

        *request.pass = Move(pass.Value());
    }

    shaders_ = Move(opened);
    return Result<void>::Success();
}

Result<void> PolytePatchSplitGpu::OpenVirtualShadows(ShaderSet& shaders) noexcept {
    if (!IsOpen()) {
        return Result<void>::Success();
    }

    auto pass = post_pass::OpenPass(*allocator_, shaders, PolytePatchSplitComputeType, 1,
                                    shader::ShaderParameterLayoutOf<PolytePatchSplitParameters>());
    if (!pass) {
        return Result<void>::Failure(pass.Error());
    }

    shaders_.shadowSplit = Move(pass.Value());
    return Result<void>::Success();
}

Result<PolytePatchSplitOutput>
PolytePatchSplitGpu::Begin(const SceneGpuFrame& frame, const PolyteSettings& settings,
                           const PolyteTessellateInputs& inputs) const noexcept {
    using Out = Result<PolytePatchSplitOutput>;
    namespace layout = polyte_layout;
    const PolyteMaterialClusterInputs& clusters = inputs.clusters;
    if (!IsOpen() || clusters.culled == nullptr) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 rowCount = polyte_patch_split::RowCountOf(clusters);
    if (clusters.culled->IsEmpty() || rowCount == 0 || inputs.columns.IsEmpty()) {
        return Out::Success(PolytePatchSplitOutput{});
    }

    if (!polyte_patch_split::AreValid(inputs, rowCount)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    RenderGraph& graph = frame.graph;
    const uint32 rows = static_cast<uint32>(rowCount);
    const uint64 stateWords = rowCount * layout::PolyteBinStateWords;
    const uint64 words =
        layout::PolytePatchRowStart + stateWords +
        uint64{layout::PolytePatchQueueCapacity} * layout::PolyteFinishedPatchWords;
    auto patches = polyte_patch_split::CreatePatches(graph, words, stateWords);
    // 가려진 patch를 Post까지 들고 가는 버퍼는 Post의 나머지 단계도 쓰므로 크기가 같다.
    const bool needsPost = clusters.culled->needsPost;
    auto occluded = needsPost ? polyte_patch_split::CreatePatches(graph, words, stateWords)
                              : Result<GraphBuffer>::Success(GraphBuffer());
    auto arguments = polyte_patch_split::CreateArguments(
        graph, rowCount * layout::PolyteBinArgumentWords, "PolytePatchRowArguments");
    const auto displacement = UploadPolyteDisplacement(graph, rows, settings, inputs);
    if (!patches || !occluded || !arguments || !displacement) {
        return Out::Failure(!patches     ? patches.Error()
                            : !occluded  ? occluded.Error()
                            : !arguments ? arguments.Error()
                                         : displacement.Error());
    }

    PolytePatchSplitOutput out;
    out.patches = patches.Value();
    out.occluded = occluded.Value();
    out.rowArguments = arguments.Value().buffer;
    out.rowArgumentsWrite = arguments.Value().write;
    out.displacement = displacement.Value();
    out.patchTable = clusters.meshes->patchTable;
    return Out::Success(out);
}

Result<void> PolytePatchSplitGpu::AddSplits(const SceneGpuFrame& frame,
                                            const PolyteTessellateInputs& inputs,
                                            const PolytePatchSplitOutput& patches,
                                            GraphTextureView hzb) const noexcept {
    namespace layout = polyte_layout;
    const PolyteMaterialClusterInputs& clusters = inputs.clusters;
    if (patches.IsEmpty()) {
        return Result<void>::Success();
    }

    const PolyteVirtualShadowInputs* const shadows = inputs.virtualShadows;
    if (!IsOpen() || clusters.culled == nullptr || clusters.meshes == nullptr ||
        (shadows != nullptr && (!HasVirtualShadows() || shadows->pages == nullptr))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    RenderGraph& graph = frame.graph;
    const PolyteCullOutput& culled = *clusters.culled;
    // 한 단계가 자기 인자를 읽으면서 다음 단계의 인자를 적으므로 버퍼 둘을 번갈아 쓴다.
    constexpr uint32 LevelWords = layout::PolytePatchSplitArgumentWords;
    constexpr uint64 ArgumentWords = (layout::PolytePatchSplitLevels + 1) * uint64{LevelWords};
    polyte_patch_split::ArgumentBuffer levels[2];
    for (polyte_patch_split::ArgumentBuffer& level : levels) {
        auto made =
            polyte_patch_split::CreateArguments(graph, ArgumentWords, "PolytePatchSplitArguments");
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        level = made.Value();
    }

    // 미룰 자리가 있으면 Main, HZB만 있으면 Post다.
    const uint32 phase = !patches.occluded.IsNull() ? layout::PolyteCullMain
                         : !hzb.IsNull()            ? layout::PolyteCullPost
                                                    : layout::PolyteCullAll;
    if (hzb.IsNull()) {
        auto none = MakePolyteNoHzb(graph);
        if (!none) {
            return Result<void>::Failure(none.Error());
        }

        hzb = none.Value();
    }

    radia_lighting::GraphViews views(graph);
    PolytePatchSplitParameters shared;
    shared.polyteScene.view = culled.scene;
    shared.polyteSkin.view = culled.skin;
    shared.polyteAttachments.view = culled.attachments;
    shared.polyteInstanceCustomData.view = culled.instanceCustomData;
    shared.polytePages.view = clusters.meshes->pages;
    shared.polyteVisibleRead.view = views.Read(culled.visible);
    shared.polyteSections.view = clusters.sections;
    shared.polyteViews.view = culled.views;
    shared.polyteDisplacement.view = patches.displacement;
    shared.polytePatchTable.view = patches.patchTable;
    shared.polytePatchSplit.view = views.Write(patches.patches);
    shared.polytePatchFirstArguments.view = levels[0].write;
    shared.polytePatchNextArguments.view = levels[1].write;
    shared.polytePatchRowArguments.view = patches.rowArgumentsWrite;
    shared.polyteState.view = views.Write(culled.state);
    shared.polyteHzb.view = hzb;
    shared.polytePatchOccluded.view =
        views.Write(patches.occluded.IsNull() ? patches.patches : patches.occluded);
    if (shadows != nullptr) {
        shared.polyteBinRemap.view = clusters.binRemap;
        shared.virtualShadowMaps.view = shadows->pages->maps;
        shared.virtualShadowFlags.view = views.Read(shadows->pages->flags);
        shared.virtualShadowTable.view = views.Read(shadows->pages->table);
        shared.virtualShadowRecords.view = views.Read(shadows->pages->records);
    }

    if (auto made = views.Status(); !made) {
        return made;
    }

    PolytePatchSplitConstants constants{};
    constants.polytePatchSplitShadow = shader::ShaderUint4{
        culled.windowStart, shadows != nullptr ? shadows->rowPages : 0u, 0u, 0u};
    const PostShaderPass& split = shadows != nullptr ? shaders_.shadowSplit : shaders_.split;
    const uint32 rows = static_cast<uint32>(polyte_patch_split::RowCountOf(clusters));
    const auto add = [&](const PostShaderPass& pass, const PolytePatchSplitParameters& values,
                         uint32 step, ComputeGroupCount groups, TraceScopeName& name,
                         const engine_compute::IndirectGroups& indirect) noexcept -> Result<void> {
        auto* parameters = graph.AllocateParameters<PolytePatchSplitParameters>();
        if (parameters == nullptr) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        *parameters = values;
        constants.polytePatchSplitSizes = shader::ShaderUint4{step, rows, phase, 0u};
        return engine_compute::AddDispatch(graph, frame.cache, frame.shaders, pass.entry, *pass.map,
                                           parameters, constants, groups, name, indirect);
    };

    const ComputeGroupCount one{1, 1, 1};
    const engine_compute::IndirectGroups direct{};
    auto status = add(shaders_.arguments, shared, layout::PolytePatchSplitArgsFirst, one,
                      polyte_patch_split::ArgumentsPassName, direct);
    for (uint32 level = 0; level < layout::PolytePatchSplitLevels && status; ++level) {
        const polyte_patch_split::ArgumentBuffer& current = levels[level % 2];
        PolytePatchSplitParameters values = shared;
        values.polytePatchArguments.view = current.read;
        values.polytePatchNextArguments.view = levels[(level + 1) % 2].write;
        status = add(split, values, level, ComputeGroupCount{}, polyte_patch_split::SplitPassName,
                     engine_compute::IndirectGroups{current.buffer,
                                                    uint64{level} * LevelWords * sizeof(uint32)});
    }

    if (status) {
        status = add(shaders_.arguments, shared, layout::PolytePatchSplitArgsBins, one,
                     polyte_patch_split::ArgumentsPassName, direct);
    }

    const engine_compute::IndirectGroups finished{levels[0].buffer, 0};
    if (status) {
        status = add(shaders_.count, shared, 0u, ComputeGroupCount{},
                     polyte_patch_split::CountPassName, finished);
    }

    if (status) {
        status = add(shaders_.rows, shared, 0u,
                     WrapGroupCount(GroupsFor(rows, layout::PolytePatchBinGroupSize)),
                     polyte_patch_split::RowsPassName, direct);
    }

    if (status) {
        status = add(shaders_.list, shared, 0u, ComputeGroupCount{},
                     polyte_patch_split::ListPassName, finished);
    }

    return status;
}

} // namespace rocks::render
