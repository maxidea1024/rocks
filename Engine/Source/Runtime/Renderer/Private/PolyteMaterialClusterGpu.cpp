#include <Renderer/PolyteMaterialClusterGpu.h>

#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/PolyteCullGpu.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>
#include <Shared/PolyteShadingLayout.h>
#include <Shared/PolyteVisibilityLayout.h>

#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"

namespace rocks::render {

namespace polyte_material_cluster {

namespace layout = polyte_layout;

TraceScopeName ClearPassName("Renderer.PolyteMaterialClusterClear");
TraceScopeName CountPassName("Renderer.PolyteMaterialClusterCount");
TraceScopeName ArgumentsPassName("Renderer.PolyteMaterialClusterArgs");
TraceScopeName ListPassName("Renderer.PolyteMaterialClusterList");

graphics::PipelineBindingNames BindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = PolyteSceneName;
    names.bufferViews[1] = PolytePagesName;
    names.bufferViews[2] = PolyteSectionsName;
    names.bufferViews[3] = PolyteStateReadName;
    names.bufferViews[4] = PolyteVisibleReadName;
    names.bufferViews[5] = PolyteBinRemapName;
    names.writableBuffers[0] = PolyteBinStateName;
    names.writableBuffers[1] = PolyteBinArgumentsName;
    names.writableBuffers[2] = PolyteStateName;
    return names;
}

// 셰이더가 받는 칸 수와 플래그다. 메인 view는 0이다.
uint32 ColumnWordOf(const PolyteMaterialClusterInputs& inputs) noexcept {
    return inputs.columns == 0
               ? 0u
               : inputs.columns | (inputs.everyBin ? layout::PolyteListEveryBin : 0u) |
                     (inputs.voxels ? layout::PolyteListVoxels : 0u) |
                     (inputs.sharedRows ? layout::PolyteListSharedRows : 0u);
}

uint64 RowCountOf(const PolyteMaterialClusterInputs& inputs) noexcept {
    const uint64 viewRows = inputs.sharedRows ? 1 : inputs.viewCount;
    return inputs.columns != 0 ? viewRows * inputs.columns : inputs.binLimit;
}

// 메인 view의 셰이더도 이름을 묶으므로 빈 표를 준다.
Result<GraphBufferView> RemapOf(RenderGraph& graph,
                                const PolyteMaterialClusterInputs& inputs) noexcept {
    constexpr uint32 NoColumn = 0;
    return inputs.columns != 0
               ? Result<GraphBufferView>::Success(inputs.binRemap)
               : UploadUintBuffer(graph, Span<const uint32>(&NoColumn, 1), "PolyteNoBinRemap");
}

} // namespace polyte_material_cluster

PolyteMaterialClusterGpu::PolyteMaterialClusterGpu(Allocator& allocator) noexcept
    : allocator_(&allocator) {
}

Result<void> PolyteMaterialClusterGpu::Open(ShaderSet& shaders) noexcept {
    Shaders opened;
    struct Request {
        const shader::ShaderTypeName* type;
        PostShaderPass* pass;
    };

    const Request requests[] = {{&PolyteMaterialClusterCountComputeType, &opened.count},
                                {&PolyteMaterialClusterArgsComputeType, &opened.arguments},
                                {&PolyteMaterialClusterListComputeType, &opened.list}};
    for (const Request& request : requests) {
        auto pass =
            post_pass::OpenPass(*allocator_, shaders, *request.type, 0,
                                shader::ShaderParameterLayoutOf<PolyteMaterialClusterParameters>(),
                                polyte_material_cluster::BindingNames());
        if (!pass) {
            return Result<void>::Failure(pass.Error());
        }

        *request.pass = Move(pass.Value());
    }

    shaders_ = Move(opened);
    return Result<void>::Success();
}

Result<PolyteMaterialClusterOutput>
PolyteMaterialClusterGpu::AddClusters(const SceneGpuFrame& frame,
                                      const PolyteMaterialClusterInputs& inputs) const noexcept {
    using Out = Result<PolyteMaterialClusterOutput>;
    if (!IsOpen() || inputs.culled == nullptr) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const PolyteCullOutput& culled = *inputs.culled;
    const uint64 rowCount = polyte_material_cluster::RowCountOf(inputs);
    if (culled.IsEmpty() || rowCount == 0) {
        return Out::Success(PolyteMaterialClusterOutput{});
    }

    if (inputs.meshes == nullptr || inputs.sections.IsNull() || inputs.rasterArguments.IsNull() ||
        (inputs.columns != 0 && inputs.binRemap.IsNull()) ||
        inputs.columns >= polyte_layout::PolyteListSharedRows ||
        (inputs.columns == 0 && inputs.sharedRows) ||
        (inputs.columns == 1 && inputs.voxels && !inputs.everyBin) ||
        rowCount >= NumericLimits<uint32>::Max() / polyte_layout::PolyteBinArgumentWords) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    RenderGraph& graph = frame.graph;
    const uint32 rows = static_cast<uint32>(rowCount);
    // 줄 하나를 더 두어 목록의 끝을 센다.
    const uint64 stateWords = (rowCount + 1) * polyte_layout::PolyteBinStateWords;
    // 깊이만 그리는 view는 고정 기능 cluster도 넣는다. material은 그 밖의 여분이다.
    const uint32 listCapacity =
        culled.capacity.material + (inputs.columns != 0 ? culled.capacity.visible : 0u);
    auto bins =
        radia_lighting::CreateRawBuffer(graph, stateWords + listCapacity, "PolyteMaterialClusters");
    auto arguments =
        radia_lighting::CreateRawBuffer(graph, rowCount * polyte_layout::PolyteBinArgumentWords,
                                        "PolyteMaterialClusterArguments", true);
    const auto remap = polyte_material_cluster::RemapOf(graph, inputs);
    auto* read = graph.AllocateParameters<PolyteMaterialClusterParameters>();
    auto* write = graph.AllocateParameters<PolyteMaterialClusterParameters>();
    if (!bins || !arguments || !remap || read == nullptr || write == nullptr) {
        return Out::Failure(!bins        ? bins.Error()
                            : !arguments ? arguments.Error()
                            : !remap     ? remap.Error()
                                         : ErrorCode::OutOfMemory);
    }

    radia_lighting::GraphViews views(graph);
    read->polyteScene.view = culled.scene;
    read->polytePages.view = inputs.meshes->pages;
    read->polyteSections.view = inputs.sections;
    read->polyteBinRemap.view = remap.Value();
    read->polyteStateRead.view = views.Read(culled.state);
    read->polyteVisibleRead.view = views.Read(culled.visible);
    read->polyteBinState.view = views.Write(bins.Value());
    // 카운터를 읽는 CS와 쓰는 CS를 나눈다. 한 pass가 같은 버퍼를 두 상태로 쓸 수 없다.
    write->polyteBinState.view = read->polyteBinState.view;
    write->polyteBinArguments.view = views.Write(arguments.Value());
    write->polyteState.view = views.Write(culled.state);
    if (auto made = views.Status(); !made) {
        return Out::Failure(made.Error());
    }

    // 목록은 쓴 자리만 읽으므로 앞쪽의 줄 상태만 지운다.
    graphics::BufferViewDesc stateRange;
    stateRange.kind = graphics::BufferViewKind::Raw;
    stateRange.access = graphics::ViewAccess::ReadWrite;
    stateRange.elementCount = stateWords;
    auto stateView = graph.CreateBufferView(bins.Value(), stateRange);
    if (!stateView) {
        return Out::Failure(stateView.Error());
    }

    PolyteMaterialClusterConstants constants{};
    constants.polyteMaterialClusterSizes = shader::ShaderUint4{
        rows, listCapacity, culled.capacity.visible, polyte_material_cluster::ColumnWordOf(inputs)};
    const auto dispatch = [&](const PostShaderPass& pass,
                              const PolyteMaterialClusterParameters* parameters,
                              ComputeGroupCount groups, TraceScopeName& name,
                              const engine_compute::IndirectGroups& indirect) noexcept {
        return engine_compute::AddDispatch(graph, frame.cache, frame.shaders, pass.entry, *pass.map,
                                           polyte_material_cluster::BindingNames(), parameters,
                                           constants, GraphTextureView{}, groups, name, indirect);
    };

    const engine_compute::IndirectGroups added{inputs.rasterArguments,
                                               polyte_layout::PolyteRasterAddedDispatchOffset};
    auto status = engine_compute::AddRawClear(
        graph, Span<const GraphBufferView>(&stateView.Value(), 1), 0u,
        polyte_material_cluster::ClearPassName, "Polyte material clusters");
    if (status) {
        status = dispatch(shaders_.count, read, ComputeGroupCount{},
                          polyte_material_cluster::CountPassName, added);
    }

    if (status) {
        status =
            dispatch(shaders_.arguments, write,
                     WrapGroupCount(GroupsFor(rows, polyte_layout::PolyteBinArgsGroupSize)),
                     polyte_material_cluster::ArgumentsPassName, engine_compute::IndirectGroups{});
    }

    if (status) {
        status = dispatch(shaders_.list, read, ComputeGroupCount{},
                          polyte_material_cluster::ListPassName, added);
    }

    return status ? Out::Success(PolyteMaterialClusterOutput{bins.Value(), arguments.Value(), {}})
                  : Out::Failure(status.Error());
}

} // namespace rocks::render
