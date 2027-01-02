#include <Renderer/PolyteTessellateGpu.h>

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/PolyteCullGpu.h>
#include <Renderer/PolyteDisplacement.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>
#include <Shared/PolyteShadingLayout.h>
#include <Shared/PolyteTessellationLayout.h>
#include <Shared/PolyteVisibilityLayout.h>

#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"

namespace rocks::render {

struct PolyteTessellationReplay {
    PolyteTessellateParameters parameters;
    PolyteTessellateConstants constants;
    // 완성 patch마다 group 하나인 인자다.
    GraphBuffer dispatch;
};

namespace polyte_tessellate {

namespace layout = polyte_layout;

TraceScopeName ClearPassName("Renderer.PolyteTessellateClear");
TraceScopeName ClustersPassName("Renderer.PolyteTessellateClusters");
TraceScopeName ArgumentsPassName("Renderer.PolyteTessellateArgs");
TraceScopeName TrianglesPassName("Renderer.PolyteTessellateTriangles");
TraceScopeName SplitPassName("Renderer.PolyteTessellateSplit");
TraceScopeName RefitRowsPassName("Renderer.PolyteTessellateRefitRows");
TraceScopeName RowsPassName("Renderer.PolyteTessellateRows");
TraceScopeName ListPassName("Renderer.PolyteTessellateList");
TraceScopeName StatisticsPassName("Renderer.PolyteTessellateStatistics");

// 0으로 나누지 않게 하는 두 픽셀 한계의 아래 한계다.
constexpr float SmallestDicedPixels = 0.01f;

// 메인 view의 셰이더도 이름을 묶으므로 빈 표를 준다.
Result<GraphBufferView> RemapOf(RenderGraph& graph,
                                const PolyteMaterialClusterInputs& clusters) noexcept {
    constexpr uint32 NoColumn = 0;
    return clusters.columns != 0
               ? Result<GraphBufferView>::Success(clusters.binRemap)
               : UploadUintBuffer(graph, Span<const uint32>(&NoColumn, 1), "PolyteNoBinRemap");
}

// 줄마다의 변위 값을 올린다. 변위가 없는 줄은 아무도 읽지 않는다. 줄을 함께 쓰면 view마다의 값이
// 아니라 거리 1 cm에 있는 1 cm가 픽셀 하나인 view의 값을 두고, 셰이더가 자기 view의 값으로 바꾼다
// (PolyteDisplacementTable.rsh의 PolyteDisplacementInView).
Result<GraphBufferView> UploadDisplacement(RenderGraph& graph, uint32 rows,
                                           const PolyteSettings& settings,
                                           const PolyteTessellateInputs& inputs) noexcept {
    auto table = graph.Arena().TryNewArray<shader::ShaderFloat4>(
        usize{rows} * layout::PolyteDisplacementFloat4Count);
    if (!table) {
        return Result<GraphBufferView>::Failure(table.Error());
    }

    const bool shared = inputs.clusters.sharedRows;
    const float diced =
        math::Max(settings.maxPixelsPerEdge * settings.dicingRate, SmallestDicedPixels);
    for (usize index = 0; index < (shared ? usize{1} : inputs.views.Size()); ++index) {
        const PolyteCullCamera& camera = inputs.views[index].current;
        const bool ortho = camera.viewToClip[3][3] >= 1.0f;
        // 거리 1 cm에 있는 1 cm의 픽셀 수다.
        const float pixels =
            shared ? 1.0f : 0.5f * camera.viewToClip[1][1] * static_cast<float>(camera.viewSize.y);
        for (const PolyteDisplacedColumn& column : inputs.columns) {
            RenderMaterialDisplacement displacement = column.displacement;
            if (!settings.tessellation) {
                displacement.magnitude = 0.0f;
            }

            const PolyteDisplacementRow row = MakePolyteDisplacementRow(displacement, pixels);
            shader::ShaderFloat4* const out =
                table.Value().Data() + (index * inputs.clusters.columns + column.column) *
                                           layout::PolyteDisplacementFloat4Count;
            out[0] = shader::ShaderFloat4{row.magnitude, row.center, row.fadeStart, row.fadeEnd};
            out[1] = shader::ShaderFloat4{
                settings.tessellation ? pixels / diced * inputs.dicingQuality : 0.0f,
                ortho ? 1.0f : inputs.views[index].nearPlane, inputs.isShadow ? 1.0f : 0.0f, 0.0f};
        }
    }

    return UploadFloat4Buffer(
        graph, Span<const shader::ShaderFloat4>(table.Value().Data(), table.Value().Size()),
        "PolyteDisplacement");
}

bool AreValid(const PolyteTessellateInputs& inputs, uint64 rows) noexcept {
    const PolyteMaterialClusterInputs& clusters = inputs.clusters;
    if (clusters.meshes == nullptr || clusters.meshes->patchTable.IsNull() ||
        clusters.sections.IsNull() || clusters.rasterArguments.IsNull() ||
        rows > layout::PolytePatchMaxRows ||
        inputs.views.Size() != (clusters.columns != 0 ? clusters.viewCount : 1u) ||
        inputs.views.IsEmpty() || (clusters.columns == 0 && clusters.sharedRows) ||
        clusters.columns >= layout::PolyteListSharedRows ||
        (clusters.columns != 0 && clusters.binRemap.IsNull())) {
        return false;
    }

    const uint64 columns = clusters.columns != 0 ? clusters.columns : rows;
    for (const PolyteDisplacedColumn& column : inputs.columns) {
        if (column.column >= columns) {
            return false;
        }
    }

    return true;
}

} // namespace polyte_tessellate

Result<PolyteTessellationPlaces> PlacePolyteTessellation(uint32 rowCount, uint32 clusterCapacity,
                                                         uint32 patchCapacity, uint32 microCapacity,
                                                         uint64 limitWords) noexcept {
    namespace layout = polyte_layout;
    constexpr uint64 WordsPerPatch = layout::PolytePendingPatchWords + layout::PolytePatchWords;
    const uint64 first =
        layout::PolyteTessellationHeaderWords + uint64{rowCount} * layout::PolyteBinStateWords;
    uint64 patches = math::Clamp(patchCapacity, 1u, layout::PolyteMaxPatches);
    uint64 triangles = math::Max(microCapacity, 1u);
    while (first + clusterCapacity + patches * WordsPerPatch + triangles > limitWords) {
        if (patches == 1 && triangles == 1) {
            return Result<PolyteTessellationPlaces>::Failure(ErrorCode::CapacityExceeded);
        }

        patches = math::Max(patches / 2, uint64{1});
        triangles = math::Max(triangles / 2, uint64{1});
    }

    PolyteTessellationPlaces places;
    places.clusters = static_cast<uint32>(first);
    places.pending = places.clusters + clusterCapacity;
    places.patches =
        places.pending + static_cast<uint32>(patches * layout::PolytePendingPatchWords);
    places.microTriangles =
        places.patches + static_cast<uint32>(patches * layout::PolytePatchWords);
    places.end = places.microTriangles + static_cast<uint32>(triangles);
    places.patchCapacity = static_cast<uint32>(patches);
    places.microCapacity = static_cast<uint32>(triangles);
    return Result<PolyteTessellationPlaces>::Success(places);
}

PolyteTessellateGpu::PolyteTessellateGpu(Allocator& allocator) noexcept : allocator_(&allocator) {
}

Result<void> PolyteTessellateGpu::Open(ShaderSet& shaders) noexcept {
    Shaders opened;
    struct Request {
        const shader::ShaderTypeName* type;
        PostShaderPass* pass;
    };

    const Request requests[] = {{&PolyteTessellateClustersComputeType, &opened.clusters},
                                {&PolyteTessellateArgsComputeType, &opened.arguments},
                                {&PolyteTessellateTrianglesComputeType, &opened.triangles},
                                {&PolyteTessellateSplitComputeType, &opened.split},
                                {&PolyteTessellateRefitRowsComputeType, &opened.refitRows},
                                {&PolyteTessellateRowsComputeType, &opened.rows},
                                {&PolyteTessellateListComputeType, &opened.list},
                                {&PolyteTessellateStatisticsComputeType, &opened.statistics}};
    for (const Request& request : requests) {
        auto pass =
            post_pass::OpenPass(*allocator_, shaders, *request.type, 0,
                                shader::ShaderParameterLayoutOf<PolyteTessellateParameters>());
        if (!pass) {
            return Result<void>::Failure(pass.Error());
        }

        *request.pass = Move(pass.Value());
    }

    shaders_ = Move(opened);
    return Result<void>::Success();
}

PolyteSettings PolyteTessellateGpu::FittingSettings(const PolyteSettings& settings) const noexcept {
    PolyteSettings fitting = settings;
    // 설정이 바뀐 프레임은 다음 AddTessellation이 다시 구한다.
    if (wantedLimits_[0] == settings.maxPatches && wantedLimits_[1] == settings.maxMicroTriangles) {
        fitting.maxPatches = fittingLimits_[0];
        fitting.maxMicroTriangles = fittingLimits_[1];
    }

    return fitting;
}

Result<PolyteTessellationOutput>
PolyteTessellateGpu::AddTessellation(const SceneGpuFrame& frame, const PolyteSettings& settings,
                                     const PolyteTessellateInputs& inputs) noexcept {
    using Out = Result<PolyteTessellationOutput>;
    namespace layout = polyte_layout;
    const PolyteMaterialClusterInputs& clusters = inputs.clusters;
    if (!IsOpen() || clusters.culled == nullptr) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const PolyteCullOutput& culled = *clusters.culled;
    const uint64 viewRows = clusters.sharedRows ? 1 : clusters.viewCount;
    const uint64 rowCount = clusters.columns != 0 ? viewRows * clusters.columns : clusters.binLimit;
    if (culled.IsEmpty() || rowCount == 0 || inputs.columns.IsEmpty()) {
        return Out::Success(PolyteTessellationOutput{});
    }

    if (!polyte_tessellate::AreValid(inputs, rowCount)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    RenderGraph& graph = frame.graph;
    const uint32 rows = static_cast<uint32>(rowCount);
    const uint64 limitWords =
        math::Min(frame.device.Caps().limits.storageBufferBytes / sizeof(uint32),
                  uint64{NumericLimits<uint32>::Max() / sizeof(uint32)});
    // 드는 상한은 지금의 용량이 아니라 설정의 상한에서 구한다. 용량은 따로 자라므로, 지금의 용량을
    // 줄인 값을 상한으로 삼으면 한쪽이 필요보다 작게 묶인다.
    const auto most = PlacePolyteTessellation(rows, culled.capacity.material, settings.maxPatches,
                                              settings.maxMicroTriangles, limitWords);
    if (!most) {
        return Out::Failure(most.Error());
    }

    const uint32 fitting[] = {most.Value().patchCapacity, most.Value().microCapacity};
    const auto placed = PlacePolyteTessellation(
        rows, culled.capacity.material, math::Min(culled.capacity.patches, fitting[0]),
        math::Min(culled.capacity.microTriangles, fitting[1]), limitWords);
    if (!placed) {
        return Out::Failure(placed.Error());
    }

    const PolyteTessellationPlaces& places = placed.Value();
    // 줄의 수는 목록마다 다르다. 한 프레임의 카운터를 함께 쓰므로 가장 작은 것을 쓴다.
    const bool sameLimits =
        wantedLimits_[0] == settings.maxPatches && wantedLimits_[1] == settings.maxMicroTriangles;
    fittingLimits_[0] = sameLimits ? math::Min(fittingLimits_[0], fitting[0]) : fitting[0];
    fittingLimits_[1] = sameLimits ? math::Min(fittingLimits_[1], fitting[1]) : fitting[1];
    wantedLimits_[0] = settings.maxPatches;
    wantedLimits_[1] = settings.maxMicroTriangles;
    if ((fitting[0] < settings.maxPatches || fitting[1] < settings.maxMicroTriangles) &&
        !clampReported_) {
        clampReported_ = true;
        Log::Warning(LogRenderer,
                     "Polyte displacement lists do not fit in one buffer of this device: at most "
                     "{Patches} patches and {Triangles} triangles are kept, so displaced surfaces "
                     "may be split into larger triangles",
                     fitting[0], fitting[1]);
    }

    constexpr uint64 DispatchWords = sizeof(graphics::DispatchIndirectArguments) / sizeof(uint32);
    auto tessellation = radia_lighting::CreateRawBuffer(graph, places.end, "PolyteTessellation");
    auto dispatch =
        radia_lighting::CreateRawBuffer(graph, DispatchWords, "PolyteTessellateArguments", true);
    auto draws = radia_lighting::CreateRawBuffer(graph, rowCount * layout::PolyteBinArgumentWords,
                                                 "PolyteTessellationDraws", true);
    const auto remap = polyte_tessellate::RemapOf(graph, clusters);
    const auto displacement = polyte_tessellate::UploadDisplacement(graph, rows, settings, inputs);
    auto* read = graph.AllocateParameters<PolyteTessellateParameters>();
    auto* counted = graph.AllocateParameters<PolyteTessellateParameters>();
    auto* drawn = graph.AllocateParameters<PolyteTessellateParameters>();
    if (!tessellation || !dispatch || !draws || !remap || !displacement || read == nullptr ||
        counted == nullptr || drawn == nullptr) {
        return Out::Failure(!tessellation   ? tessellation.Error()
                            : !dispatch     ? dispatch.Error()
                            : !draws        ? draws.Error()
                            : !remap        ? remap.Error()
                            : !displacement ? displacement.Error()
                                            : ErrorCode::OutOfMemory);
    }

    radia_lighting::GraphViews views(graph);
    read->polyteScene.view = culled.scene;
    read->polyteSkin.view = culled.skin;
    read->polyteAttachments.view = culled.attachments;
    read->polyteInstanceCustomData.view = culled.instanceCustomData;
    read->polyteViews.view = culled.views;
    read->polytePages.view = clusters.meshes->pages;
    read->polyteSections.view = clusters.sections;
    read->polyteBinRemap.view = remap.Value();
    read->polyteDisplacement.view = displacement.Value();
    read->polytePatchTable.view = clusters.meshes->patchTable;
    read->polyteStateRead.view = views.Read(culled.state);
    read->polyteVisibleRead.view = views.Read(culled.visible);
    read->polyteTessellation.view = views.Write(tessellation.Value());
    // culling의 카운터를 읽는 CS와 쓰는 CS를 나눈다. 한 pass가 같은 버퍼를 두 상태로 쓸 수 없다.
    counted->polyteTessellation.view = read->polyteTessellation.view;
    counted->polyteArguments.view = views.Write(dispatch.Value());
    counted->polyteState.view = views.Write(culled.state);
    drawn->polyteTessellation.view = read->polyteTessellation.view;
    drawn->polyteBinArguments.view = views.Write(draws.Value());
    if (auto made = views.Status(); !made) {
        return Out::Failure(made.Error());
    }

    // 목록은 쓴 자리만 읽으므로 카운터와 줄 상태만 지운다.
    graphics::BufferViewDesc stateRange;
    stateRange.kind = graphics::BufferViewKind::Raw;
    stateRange.access = graphics::ViewAccess::ReadWrite;
    stateRange.elementCount = places.clusters;
    auto stateView = graph.CreateBufferView(tessellation.Value(), stateRange);
    if (!stateView) {
        return Out::Failure(stateView.Error());
    }

    PolyteTessellateConstants constants{};
    constants.polyteTessellationSizes = shader::ShaderUint4{
        rows, culled.capacity.material, culled.capacity.visible,
        clusters.columns | (clusters.sharedRows ? layout::PolyteListSharedRows : 0u)};
    constants.polyteTessellationPlaces =
        shader::ShaderUint4{places.clusters, places.pending, places.patches, places.microTriangles};
    auto status = engine_compute::AddRawClear(
        graph, Span<const GraphBufferView>(&stateView.Value(), 1), 0u,
        polyte_tessellate::ClearPassName, "Polyte tessellation counters");
    const auto add = [&](const PostShaderPass& pass, const PolyteTessellateParameters* parameters,
                         ComputeGroupCount groups, TraceScopeName& name,
                         const engine_compute::IndirectGroups& indirect, uint32 kind,
                         bool lastSplit) noexcept {
        if (status) {
            constants.polyteTessellationLimits = shader::ShaderUint4{
                places.patchCapacity, places.microCapacity, kind, lastSplit ? 1u : 0u};
            status = engine_compute::AddDispatch(graph, frame.cache, frame.shaders, pass.entry,
                                                 *pass.map, parameters, constants, groups, name,
                                                 indirect);
        }
    };
    // 앞 pass가 센 수로 다음 간접 dispatch의 인자를 적고 그 pass를 넣는다.
    const auto addCounted = [&](const PostShaderPass& pass, TraceScopeName& name, uint32 kind,
                                bool lastSplit) noexcept {
        add(shaders_.arguments, counted, ComputeGroupCount{1, 1, 1},
            polyte_tessellate::ArgumentsPassName, engine_compute::IndirectGroups{}, kind, false);
        add(pass, read, ComputeGroupCount{}, name,
            engine_compute::IndirectGroups{dispatch.Value(), 0}, kind, lastSplit);
    };

    add(shaders_.clusters, read, ComputeGroupCount{}, polyte_tessellate::ClustersPassName,
        engine_compute::IndirectGroups{clusters.rasterArguments,
                                       layout::PolyteRasterAddedDispatchOffset},
        0u, false);
    const auto addDicing = [&](uint32 trianglesKind) noexcept {
        addCounted(shaders_.triangles, polyte_tessellate::TrianglesPassName, trianglesKind, false);
        for (uint32 split = 0; split < layout::PolytePatchSplits; ++split) {
            addCounted(shaders_.split, polyte_tessellate::SplitPassName,
                       layout::PolyteTessellationArgsSplit, split + 1 == layout::PolytePatchSplits);
        }
    };

    addDicing(layout::PolyteTessellationArgsTriangles);
    // 카운터는 몇 프레임 늦게 오므로 처음 넘친 프레임은 CPU의 배율이 따라가지 못한다. 그 프레임은
    // GPU가 더 성기게 다시 나눈다. 넘치지 않았으면 빈 dispatch다.
    addCounted(shaders_.refitRows, polyte_tessellate::RefitRowsPassName,
               layout::PolyteTessellationArgsRefit, false);
    addDicing(layout::PolyteTessellationArgsRefitTriangles);
    add(shaders_.rows, drawn, WrapGroupCount(GroupsFor(rows, layout::PolyteTessellationGroupSize)),
        polyte_tessellate::RowsPassName, engine_compute::IndirectGroups{}, 0u, false);
    addCounted(shaders_.list, polyte_tessellate::ListPassName, layout::PolyteTessellationArgsList,
               false);
    if (!status) {
        return Out::Failure(status.Error());
    }

    PolyteTessellationOutput out{tessellation.Value(), draws.Value(), displacement.Value(),
                                 clusters.meshes->patchTable};
    if (settings.dicingStatistics) {
        auto replay = graph.Arena().TryNew<PolyteTessellationReplay>();
        if (!replay) {
            return Out::Failure(replay.Error());
        }

        PolyteTessellationReplay& kept = *replay.Value();
        kept.parameters = *read;
        kept.parameters.polyteStateRead = {};
        kept.parameters.polyteState = counted->polyteState;
        // 목록을 만든 마지막 dispatch의 인자와 한도가 그대로다.
        kept.constants = constants;
        kept.dispatch = dispatch.Value();
        out.replay = &kept;
    }

    return Out::Success(out);
}

Result<void> PolyteTessellateGpu::AddStatistics(const SceneGpuFrame& frame,
                                                const PolyteTessellationOutput& pieces,
                                                GraphTextureView hzb) const noexcept {
    if (pieces.replay == nullptr) {
        return Result<void>::Success();
    }

    auto* parameters = frame.graph.AllocateParameters<PolyteTessellateParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    *parameters = pieces.replay->parameters;
    parameters->polyteHzb.view = hzb;
    return engine_compute::AddDispatch(frame.graph, frame.cache, frame.shaders,
                                       shaders_.statistics.entry, *shaders_.statistics.map,
                                       parameters, pieces.replay->constants, ComputeGroupCount{},
                                       polyte_tessellate::StatisticsPassName,
                                       engine_compute::IndirectGroups{pieces.replay->dispatch, 0});
}

} // namespace rocks::render
