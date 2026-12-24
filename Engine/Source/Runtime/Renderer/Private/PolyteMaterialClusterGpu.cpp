#include <Renderer/PolyteMaterialClusterGpu.h>

#include <Core/Move.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderGraph/RenderGraph.h>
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
    names.writableBuffers[0] = PolyteBinStateName;
    names.writableBuffers[1] = PolyteBinArgumentsName;
    names.writableBuffers[2] = PolyteStateName;
    return names;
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
    if (culled.IsEmpty() || inputs.binLimit == 0) {
        return Out::Success(PolyteMaterialClusterOutput{});
    }

    if (inputs.meshes == nullptr || inputs.sections.IsNull() || inputs.rasterArguments.IsNull()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    RenderGraph& graph = frame.graph;
    const uint64 stateWords = uint64{inputs.binLimit} * polyte_layout::PolyteBinStateWords;
    auto bins = radia_lighting::CreateRawBuffer(graph, stateWords + culled.capacity.material,
                                                "PolyteMaterialClusters");
    auto arguments = radia_lighting::CreateRawBuffer(
        graph, uint64{inputs.binLimit} * polyte_layout::PolyteBinArgumentWords,
        "PolyteMaterialClusterArguments", true);
    auto* read = graph.AllocateParameters<PolyteMaterialClusterParameters>();
    auto* write = graph.AllocateParameters<PolyteMaterialClusterParameters>();
    if (!bins || !arguments || read == nullptr || write == nullptr) {
        return Out::Failure(!bins        ? bins.Error()
                            : !arguments ? arguments.Error()
                                         : ErrorCode::OutOfMemory);
    }

    radia_lighting::GraphViews views(graph);
    read->polyteScene.view = culled.scene;
    read->polytePages.view = inputs.meshes->pages;
    read->polyteSections.view = inputs.sections;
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

    // 목록은 쓴 자리만 읽으므로 앞쪽의 bin 상태만 지운다.
    graphics::BufferViewDesc stateRange;
    stateRange.kind = graphics::BufferViewKind::Raw;
    stateRange.access = graphics::ViewAccess::ReadWrite;
    stateRange.elementCount = stateWords;
    auto stateView = graph.CreateBufferView(bins.Value(), stateRange);
    if (!stateView) {
        return Out::Failure(stateView.Error());
    }

    PolyteMaterialClusterConstants constants{};
    constants.polyteMaterialClusterSizes =
        shader::ShaderUint4{inputs.binLimit, culled.capacity.material, culled.capacity.visible, 0u};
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
        status = dispatch(
            shaders_.arguments, write,
            WrapGroupCount(GroupsFor(inputs.binLimit, polyte_layout::PolyteBinArgsGroupSize)),
            polyte_material_cluster::ArgumentsPassName, engine_compute::IndirectGroups{});
    }

    if (status) {
        status = dispatch(shaders_.list, read, ComputeGroupCount{},
                          polyte_material_cluster::ListPassName, added);
    }

    return status ? Out::Success(PolyteMaterialClusterOutput{bins.Value(), arguments.Value()})
                  : Out::Failure(status.Error());
}

} // namespace rocks::render
