#include "RadiaShadowPasses.h"

#include <Base/InitializerList.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RadiaShadowGrid.h>
#include <RendererShaders/RadiaLightingShaderParameters.h>
#include <RendererShaders/RadiaLightingShaderParameters.shaderparams.h>
#include <RendererShaders/RadiaShaderTypes.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/RadiaLightingLayout.h>
#include <Shared/RadiaShadowLayout.h>

#include "EngineComputeDispatch.h"
#include "RadiaLightingPasses.h"

namespace rocks::render::radia_lighting {

namespace {

TraceScopeName RadiaShadowClearPassName("Renderer.RadiaShadowClear");
TraceScopeName RadiaShadowObjectsPassName("Renderer.RadiaShadowObjects");
TraceScopeName RadiaShadowCountPassName("Renderer.RadiaShadowCount");
TraceScopeName RadiaShadowOffsetsPassName("Renderer.RadiaShadowOffsets");
TraceScopeName RadiaShadowFillPassName("Renderer.RadiaShadowFill");

// 원소마다 thread 하나인 CS의 묶음 크기다.
constexpr uint32 RadiaShadowGroupSize = 64;

} // namespace

graphics::PipelineBindingNames ShadowGridNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RadiaLightingViewsName;
    names.bufferViews[1] = DistanceFieldObjectsName;
    names.bufferViews[2] = RadiaCardsName;
    names.bufferViews[3] = RadiaHeightfieldsName;
    names.writableBuffers[0] = RadiaShadowStateName;
    names.writableBuffers[1] = RadiaShadowBlocksName;
    names.writableBuffers[2] = RadiaShadowTilesName;
    names.writableBuffers[3] = RadiaShadowObjectsName;
    return names;
}

Result<ShadowLists> AddShadowGridPasses(const SceneGpuFrame& frame,
                                        const RadiaLightingShaders& shaders,
                                        const RadiaLightingInputs& inputs,
                                        GraphBufferView viewTable) noexcept {
    using Out = Result<ShadowLists>;
    const uint32 gridCount = static_cast<uint32>(inputs.shadowGrids.Size());
    const uint32 objectCount = inputs.meshFields.objectCount;
    // 지형은 객체 뒤의 번호를 쓴다.
    const uint32 casterCount = objectCount + inputs.scene.heightfieldCount;
    const RadiaShadowCapacity capacity = RadiaShadowCapacityOf(
        inputs.shadowGrids, casterCount, inputs.settings.lighting.objectsPerShadowTile);
    auto state = CreateRawBuffer(frame.graph, RadiaShadowStateUints, "RadiaShadowState");
    auto blocks = CreateRawBuffer(frame.graph, uint64{capacity.blocks} * RadiaShadowBlockUints,
                                  "RadiaShadowBlocks");
    auto tiles = CreateRawBuffer(frame.graph, uint64{capacity.tiles} * RadiaShadowTileUints,
                                 "RadiaShadowTiles");
    auto objects = CreateRawBuffer(frame.graph, capacity.listed, "RadiaShadowObjects");
    auto arguments = CreateRawBuffer(frame.graph, RadiaLightingArgumentsBytes / sizeof(uint32),
                                     "RadiaShadowArguments", true);
    for (const Result<GraphBuffer>* made : {&state, &blocks, &tiles, &objects, &arguments}) {
        if (!*made) {
            return Out::Failure(made->Error());
        }
    }

    auto* parameters = frame.graph.AllocateParameters<RadiaShadowGridParameters>();
    if (parameters == nullptr) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    GraphViews views(frame.graph);
    parameters->radiaLightingViews.view = viewTable;
    parameters->distanceFieldObjects.view = inputs.meshFields.objects;
    parameters->radiaCards.view = inputs.scene.cards;
    parameters->radiaHeightfields.view = inputs.scene.heightfields;
    parameters->radiaShadowState.view = views.Write(state.Value());
    parameters->radiaShadowBlocks.view = views.Write(blocks.Value());
    parameters->radiaShadowTiles.view = views.Write(tiles.Value());
    parameters->radiaShadowObjects.view = views.Write(objects.Value());
    if (auto made = views.Status(); !made) {
        return Out::Failure(made.Error());
    }

    const GraphBufferView cleared[] = {parameters->radiaShadowState.view,
                                       parameters->radiaShadowTiles.view};
    if (auto added = engine_compute::AddRawClear(frame.graph, cleared, 0, RadiaShadowClearPassName,
                                                 "Radia shadow grid");
        !added) {
        return Out::Failure(added.Error());
    }

    RadiaShadowGridConstants constants{};
    constants.shadowControl = shader::ShaderUint4{
        objectCount, gridCount,
        static_cast<uint32>(inputs.views.Size() * RadiaLightingViewFloat4Count), capacity.blocks};
    constants.shadowLimits =
        shader::ShaderUint4{capacity.tiles, capacity.listed, 0u, inputs.scene.heightfieldCount};
    const auto dispatch = [&](const PostShaderPass& pass, ComputeGroupCount groups,
                              TraceScopeName& name,
                              engine_compute::IndirectGroups indirect = {}) noexcept {
        return engine_compute::AddDispatch(frame.graph, frame.cache, frame.shaders, pass.entry,
                                           *pass.map, ShadowGridNames(), parameters, constants,
                                           GraphTextureView{}, groups, name, indirect);
    };
    // 묶음마다 dispatch 묶음 하나다. 묶음 목록이 넘쳤으면 돌지 않는다.
    const engine_compute::IndirectGroups perBlock{arguments.Value(),
                                                  RadiaLightingArgumentsPerElement};
    Result<void> added =
        dispatch(shaders.shadowObjects,
                 WrapGroupCount(GroupsFor(casterCount * gridCount, RadiaShadowGroupSize)),
                 RadiaShadowObjectsPassName);
    if (added) {
        added = AddArgumentsPass(frame, shaders,
                                 ArgumentsRequest{state.Value(), arguments.Value(),
                                                  RadiaShadowStateBlocks, 1, capacity.blocks});
    }

    if (added) {
        added =
            dispatch(shaders.shadowTiles, ComputeGroupCount{}, RadiaShadowCountPassName, perBlock);
    }

    if (added) {
        added = dispatch(shaders.shadowOffsets,
                         WrapGroupCount(GroupsFor(capacity.tiles, RadiaShadowGroupSize)),
                         RadiaShadowOffsetsPassName);
    }

    if (added) {
        constants.shadowLimits.z = 1u;
        added =
            dispatch(shaders.shadowTiles, ComputeGroupCount{}, RadiaShadowFillPassName, perBlock);
    }

    return added ? Out::Success(ShadowLists{tiles.Value(), objects.Value()})
                 : Out::Failure(added.Error());
}

} // namespace rocks::render::radia_lighting
