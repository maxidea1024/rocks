// 스크립트 brush 단의 상태 해시(Docs/Design/Terrain 18.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainBrushHashing.h"
#include "TerrainBrushPaintLayers.h"
#include "TerrainBrushStateRecord.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <Terrain/Brushes/TerrainBrush.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/ScriptBrush/TerrainBrushCodeSource.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStage.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStageState.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks {

namespace {

// 해시에 넣는 것이나 결과를 만드는 방법을 바꾸면 올린다. 저장된 결과가 모두 낡은 것이 된다.
constexpr uint64 BrushStateVersion = 1;

void AddBrushMatrix(ContentHasher& hasher, const Mat4d& matrix) noexcept {
    for (const double value : matrix.m) {
        AddTerrainBrushHash(hasher, value);
    }
}

// 단의 모든 brush에 같은 값이다.
Result<void> AddBrushTerrain(World& world, const TerrainInfo& info,
                             ContentHasher& hasher) noexcept {
    IntVec2 minimum;
    IntVec2 maximum;
    auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const Optional<Transform> frame = subsystem != nullptr
                                          ? subsystem->TerrainToWorld(info.TerrainGuid())
                                          : Optional<Transform>();
    if (!frame.HasValue() || !info.ComponentBounds(minimum, maximum)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    AddTerrainBrushHash(hasher, BrushStateVersion);
    AddBrushMatrix(hasher, frame->ToMatrix());
    const int32 range[] = {minimum.x, minimum.y, maximum.x, maximum.y, info.ComponentSizeQuads()};
    for (const int32 value : range) {
        AddTerrainBrushHash(hasher, static_cast<uint64>(static_cast<uint32>(value)));
    }

    return Result<void>::Success();
}

// brush가 stage에서 바꾸는 종류다.
TerrainMergeKind BrushStateKinds(const TerrainBrush& brush,
                                 const TerrainBrushStage& stage) noexcept {
    TerrainMergeKind kinds = TerrainMergeKind::None;
    if (stage.changesHeights && brush.AffectsHeight()) {
        kinds = kinds | TerrainMergeKind::Heightmap;
    }

    if (!stage.paintLayers.IsEmpty() && (brush.AffectsWeights() || brush.AffectsVisibility())) {
        kinds = kinds | TerrainMergeKind::Weightmap;
    }

    return kinds;
}

// brush 하나가 바꾸는 종류와 그 상태다.
struct BrushState {
    TerrainMergeKind kinds = TerrainMergeKind::None;
    ContentHash state;
    // 칠 layer를 고른 값이다. weight의 해시에만 든다.
    ContentHash layers;
};

Result<BrushState> ReadBrushState(World& world, const TerrainInfo& info,
                                  const TerrainBrushStage& stage, ObjectHandle brush,
                                  const TerrainBrushCodeSource* code) noexcept {
    using StateResult = Result<BrushState>;
    auto type = world.Objects().AcquireType(world.Access(), brush);
    if (!type) {
        return StateResult::Failure(type.Error());
    }

    const TypeId typeId = type.Value().Schema().id;
    ContentHash codeHash;
    if (code != nullptr) {
        auto hashed = code->CodeHash(typeId);
        if (!hashed) {
            return StateResult::Failure(hashed.Error());
        }

        codeHash = hashed.Value();
    }

    BrushState state;
    ContentHasher hasher;
    ContentHasher layers;
    bool readsFields = false;
    ObjectHandle root;
    auto read = world.With<TerrainBrush>(brush, [&](TerrainBrush& value) noexcept {
        state.kinds = BrushStateKinds(value, stage);
        readsFields = value.UpdatesOnPropertyChange();
        root = value.RootComponent();
        AddTerrainBrushHash(hasher, typeId);
        AddTerrainBrushHash(hasher, uint64{value.CodeVersion()});
        AddTerrainBrushHash(layers, uint64{value.AffectsVisibility() ? 1u : 0u});
        if (!value.AffectsWeights()) {
            return;
        }

        for (const String& name : value.AffectedLayers()) {
            AddTerrainBrushHash(layers, name.View());
            AddTerrainBrushHash(layers, FindTerrainBrushPaintLayer(world, info, name.View()).value);
        }
    });
    if (!read) {
        return StateResult::Failure(read.Error());
    }

    AddTerrainBrushHash(hasher, codeHash);
    auto placed = world.With<SceneComponent>(root, [&](SceneComponent& component) noexcept {
        AddBrushMatrix(hasher, component.WorldMatrix());
    });
    if (!placed) {
        return StateResult::Failure(placed.Error());
    }

    AddTerrainBrushHash(hasher, uint64{readsFields ? 1u : 0u});
    if (readsFields) {
        TerrainBrushStateRecord record(world);
        if (auto added = record.Add(brush, hasher); !added) {
            return StateResult::Failure(added.Error());
        }
    }

    state.state = hasher.Finish();
    state.layers = layers.Finish();
    return StateResult::Success(state);
}

} // namespace

Result<TerrainBrushStageState>
ReadTerrainBrushStageState(World& world, const TerrainInfo& info, const TerrainBrushStage& stage,
                           const TerrainBrushCodeSource* code) noexcept {
    using StateResult = Result<TerrainBrushStageState>;
    ContentHasher heights;
    ContentHasher weights;
    auto begun = AddBrushTerrain(world, info, heights);
    if (begun) {
        begun = AddBrushTerrain(world, info, weights);
    }

    if (!begun) {
        return StateResult::Failure(begun.Error());
    }

    for (const AssetId& layer : stage.paintLayers) {
        AddTerrainBrushHash(weights, layer.value);
    }

    for (const ObjectHandle brush : stage.brushes) {
        auto state = ReadBrushState(world, info, stage, brush, code);
        if (!state) {
            return StateResult::Failure(state.Error());
        }

        if (HasTerrainMergeKind(state.Value().kinds, TerrainMergeKind::Heightmap)) {
            AddTerrainBrushHash(heights, state.Value().state);
        }

        if (HasTerrainMergeKind(state.Value().kinds, TerrainMergeKind::Weightmap)) {
            AddTerrainBrushHash(weights, state.Value().state);
            AddTerrainBrushHash(weights, state.Value().layers);
        }
    }

    TerrainBrushStageState state;
    if (stage.changesHeights) {
        state.heights = heights.Finish();
    }

    if (!stage.paintLayers.IsEmpty()) {
        state.weights = weights.Finish();
    }

    return StateResult::Success(state);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
