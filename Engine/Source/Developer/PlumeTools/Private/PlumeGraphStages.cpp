#include <PlumeTools/PlumeEmitterGraphNodes.h>
#include <PlumeTools/PlumeSystemGraphNodes.h>

#include <Plume/PlumeEngineTypes.h>
#include <PlumeTools/PlumeGraphChain.h>

// 이미터·시스템 그래프 단계 틀 구현이다(Docs/Design/Plume/10-Renderers/
// 10.20-Pu6eSandboxScene.ko.md 10.20.3절).
namespace rocks {

namespace {

constexpr StringView StagesMapName = "Map";
constexpr StringView StagesMapType = "parameterMap";
constexpr StringView StagesMapOutputPin = "Output";
constexpr StringView StagesSystemStateName = "System.ExecutionState";
// 활성 실행 상태 값이다(PlumeExecutionState::Active).
constexpr int32 StagesActiveState = 0;

} // namespace

Result<PlumeEmitterGraphNodes> AddPlumeEmitterStages(PlumeGraphBuilder& graph) noexcept {
    PlumeEmitterGraphNodes nodes;
    auto map = graph.Input(StagesMapName, StagesMapType, PlumeInputUsage::Parameter);
    if (!map) {
        return Result<PlumeEmitterGraphNodes>::Failure(map.Error());
    }

    nodes.map = map.Value();
    const PlumeScriptRole roles[] = {PlumeScriptRole::EmitterSpawn, PlumeScriptRole::EmitterUpdate,
                                     PlumeScriptRole::ParticleSpawn,
                                     PlumeScriptRole::ParticleUpdate};
    Guid* outputs[] = {&nodes.emitterSpawn, &nodes.emitterUpdate, &nodes.particleSpawn,
                       &nodes.particleUpdate};
    for (usize index = 0; index < sizeof(roles) / sizeof(roles[0]); ++index) {
        auto output = graph.Output(roles[index]);
        if (!output) {
            return Result<PlumeEmitterGraphNodes>::Failure(output.Error());
        }

        *outputs[index] = output.Value();
    }

    return Result<PlumeEmitterGraphNodes>::Success(nodes);
}

Result<PlumeSystemGraphNodes> AddPlumeSystemStages(PlumeGraphBuilder& graph,
                                                   Span<const Guid> emitterIds,
                                                   Guid systemState) noexcept {
    if (emitterIds.IsEmpty() || emitterIds.Size() > PlumeSystemGraphMaxEmitters) {
        return Result<PlumeSystemGraphNodes>::Failure(ErrorCode::InvalidArgument);
    }

    PlumeSystemGraphNodes nodes;
    nodes.emitterCount = emitterIds.Size();
    auto spawnMap = graph.Input(StagesMapName, StagesMapType, PlumeInputUsage::Parameter);
    if (!spawnMap) {
        return Result<PlumeSystemGraphNodes>::Failure(spawnMap.Error());
    }

    auto spawn = graph.Output(PlumeScriptRole::SystemSpawn);
    if (!spawn) {
        return Result<PlumeSystemGraphNodes>::Failure(spawn.Error());
    }

    nodes.spawn = spawn.Value();
    for (usize slot = 0; slot < emitterIds.Size(); ++slot) {
        auto spawnRef = graph.EmitterRef(emitterIds[slot], PlumeScriptRole::EmitterSpawn);
        if (!spawnRef) {
            return Result<PlumeSystemGraphNodes>::Failure(spawnRef.Error());
        }

        nodes.spawnRefs[slot] = spawnRef.Value();
    }

    PlumeGraphChain spawnChain(graph, spawnMap.Value(), StagesMapOutputPin);
    const int32 active[] = {StagesActiveState};
    if (auto state = spawnChain.WriteInts(StagesSystemStateName, PlumeExecutionStateTypeName,
                                          Span<const int32>(active));
        !state) {
        return Result<PlumeSystemGraphNodes>::Failure(state.Error());
    }

    if (auto refs =
            spawnChain.ThroughEmitterRefs(Span<const Guid>(nodes.spawnRefs, nodes.emitterCount));
        !refs) {
        return Result<PlumeSystemGraphNodes>::Failure(refs.Error());
    }

    if (auto ended = spawnChain.End(nodes.spawn); !ended) {
        return Result<PlumeSystemGraphNodes>::Failure(ended.Error());
    }

    for (usize slot = 0; slot < emitterIds.Size(); ++slot) {
        auto updateRef = graph.EmitterRef(emitterIds[slot], PlumeScriptRole::EmitterUpdate);
        if (!updateRef) {
            return Result<PlumeSystemGraphNodes>::Failure(updateRef.Error());
        }

        nodes.updateRefs[slot] = updateRef.Value();
    }

    auto updateMap = graph.Input(StagesMapName, StagesMapType, PlumeInputUsage::Parameter);
    if (!updateMap) {
        return Result<PlumeSystemGraphNodes>::Failure(updateMap.Error());
    }

    auto update = graph.Output(PlumeScriptRole::SystemUpdate);
    if (!update) {
        return Result<PlumeSystemGraphNodes>::Failure(update.Error());
    }

    nodes.update = update.Value();
    PlumeGraphChain updateChain(graph, updateMap.Value(), StagesMapOutputPin);
    if (systemState != Guid()) {
        if (auto linked = updateChain.Then(systemState); !linked) {
            return Result<PlumeSystemGraphNodes>::Failure(linked.Error());
        }
    }

    if (auto refs =
            updateChain.ThroughEmitterRefs(Span<const Guid>(nodes.updateRefs, nodes.emitterCount));
        !refs) {
        return Result<PlumeSystemGraphNodes>::Failure(refs.Error());
    }

    if (auto ended = updateChain.End(nodes.update); !ended) {
        return Result<PlumeSystemGraphNodes>::Failure(ended.Error());
    }

    return Result<PlumeSystemGraphNodes>::Success(nodes);
}

} // namespace rocks
