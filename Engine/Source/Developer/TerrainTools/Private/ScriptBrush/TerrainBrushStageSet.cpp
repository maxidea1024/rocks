// 스크립트 brush의 단 모으기와 저장된 행 맞추기(Docs/Design/Terrain 18.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStageSet.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushBinding.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushOrder.h>
#include <World/World.h>

namespace rocks {

namespace {

// 붙은 것이 맞아 결과를 낼 수 있는 brush인지다. 지형에 없는 칠 layer는 그 layer만 건너뛴다.
bool BrushStageAccepts(TerrainScriptBrushProblem problem) noexcept {
    return problem == TerrainScriptBrushProblem::None ||
           problem == TerrainScriptBrushProblem::PaintLayerMissing;
}

// 이름이 name인 칠 layer의 정의 에셋이다. 지형에 없으면 null이다.
AssetId BrushStagePaintLayer(World& world, const TerrainInfo& info, StringView text) noexcept {
    const NamePool* const pool = world.Objects().Names();
    if (pool == nullptr) {
        return {};
    }

    auto name = pool->TryFind(text);
    const TerrainInfoLayer* const layer =
        name && !name.Value().IsNone() ? info.FindLayer(name.Value()) : nullptr;
    return layer != nullptr ? layer->layerInfo : AssetId{};
}

Result<void> BrushStageAddPaintLayer(const AssetId& layerInfo, TerrainBrushStage& stage) noexcept {
    return layerInfo.IsNull() || stage.paintLayers.Contains(layerInfo)
               ? Result<void>::Success()
               : stage.paintLayers.TryPushBack(layerInfo);
}

// brush가 layer에서 바꾸는 것을 stage에 더한다. 아무것도 바꾸지 않으면 넣지 않는다.
Result<void> BrushStageAddBrush(World& world, const TerrainInfo& info,
                                const TerrainWorldEditLayer& layer, ObjectHandle brush,
                                TerrainBrushStage& stage) noexcept {
    auto problem = TerrainScriptBrushBinding::Check(world, brush);
    if (!problem || !BrushStageAccepts(problem.Value())) {
        return problem ? Result<void>::Success() : Result<void>::Failure(problem.Error());
    }

    return world.With<TerrainBrush>(brush, [&](TerrainBrush& value) noexcept -> Result<void> {
        if (!value.IsBrushVisible()) {
            return Result<void>::Success();
        }

        // alpha가 0이면 그 종류를 그리지 않는다. 그 밖의 alpha는 결과에 걸지 않는다(UE). 구멍은
        // alpha를 보지 않는다.
        const bool changesHeights = value.AffectsHeight() && layer.state.heightAlpha != 0.0f;
        const bool changesWeights = value.AffectsWeights() && layer.weightAlpha > 0.0f;
        bool isUsed = changesHeights || value.AffectsVisibility();
        stage.changesHeights = stage.changesHeights || changesHeights;
        if (value.AffectsVisibility()) {
            if (auto added = BrushStageAddPaintLayer(EngineTerrainHoleLayerId, stage); !added) {
                return added;
            }
        }

        for (usize index = 0; changesWeights && index < value.AffectedLayers().Size(); ++index) {
            const AssetId paintLayer =
                BrushStagePaintLayer(world, info, value.AffectedLayers()[index].View());
            isUsed = isUsed || !paintLayer.IsNull();
            if (auto added = BrushStageAddPaintLayer(paintLayer, stage); !added) {
                return added;
            }
        }

        return isUsed ? stage.brushes.TryPushBack(brush) : Result<void>::Success();
    });
}

// row에서 kind의 결과와 낡음을 지운다. 바뀐 것이 있으면 참이다.
bool ClearBrushStageKind(TerrainMergeKind kind, TerrainBrushStageData& row) noexcept {
    const auto without = [&](TerrainMergeKind kinds) noexcept {
        return static_cast<TerrainMergeKind>(static_cast<uint8>(kinds) & ~static_cast<uint8>(kind));
    };
    bool isChanged = HasTerrainMergeKind(row.StaleKinds(), kind);
    row.staleInputs = without(row.staleInputs);
    row.staleStates = without(row.staleStates);
    if (HasTerrainMergeKind(kind, TerrainMergeKind::Heightmap)) {
        isChanged = isChanged || row.heightState != ContentHash{};
        row.heightState = ContentHash{};
        row.heightInput = ContentHash{};
        row.heights = Array<uint16>(TerrainAllocator());
        row.inputHeights = Array<uint16>(TerrainAllocator());
    }

    if (HasTerrainMergeKind(kind, TerrainMergeKind::Weightmap)) {
        isChanged = isChanged || row.weightState != ContentHash{};
        row.weightState = ContentHash{};
        row.weights = Array<TerrainBrushStageWeights>(TerrainAllocator());
    }

    return isChanged;
}

// row에 kind의 내용이 있는지다.
bool HasBrushStageKind(const TerrainBrushStageData& row, TerrainMergeKind kind) noexcept {
    const ContentHash& state =
        kind == TerrainMergeKind::Heightmap ? row.heightState : row.weightState;
    return state != ContentHash{} || HasTerrainMergeKind(row.StaleKinds(), kind);
}

} // namespace

Result<TerrainBrushStageSet>
TerrainBrushStageSet::Collect(World& world, const TerrainInfo& info,
                              Span<const TerrainWorldEditLayer> layers) noexcept {
    using SetResult = Result<TerrainBrushStageSet>;
    TerrainBrushStageSet set;
    const auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr || subsystem->Brushes().IsEmpty()) {
        return SetResult::Success(Move(set));
    }

    Array<ObjectHandle> attached(TerrainAllocator());
    for (const TerrainWorldEditLayer& layer : layers) {
        if (!layer.state.visible) {
            continue;
        }

        attached.Clear();
        if (auto listed =
                TerrainScriptBrushOrder::List(world, info.Owner(), layer.state.layerGuid, attached);
            !listed) {
            return SetResult::Failure(listed.Error());
        }

        TerrainBrushStage stage;
        stage.layer = layer.state.layerGuid;
        for (const ObjectHandle brush : attached) {
            if (auto added = BrushStageAddBrush(world, info, layer, brush, stage); !added) {
                return SetResult::Failure(added.Error());
            }
        }

        if (stage.brushes.IsEmpty()) {
            continue;
        }

        if (auto added = set.stages_.TryPushBack(Move(stage)); !added) {
            return SetResult::Failure(added.Error());
        }
    }

    return SetResult::Success(Move(set));
}

const TerrainBrushStage* TerrainBrushStageSet::Find(const Guid& layer) const noexcept {
    for (const TerrainBrushStage& stage : stages_) {
        if (stage.layer == layer) {
            return &stage;
        }
    }

    return nullptr;
}

bool TerrainBrushStageSet::Changes(const Guid& layer, TerrainMergeKind kind) const noexcept {
    const TerrainBrushStage* const stage = Find(layer);
    if (stage == nullptr) {
        return false;
    }

    return kind == TerrainMergeKind::Heightmap ? stage->changesHeights
                                               : !stage->paintLayers.IsEmpty();
}

TerrainMergeKind
TerrainBrushStageSet::CompareRows(Span<const TerrainBrushStageData> rows) const noexcept {
    constexpr TerrainMergeKind Kinds[] = {TerrainMergeKind::Heightmap, TerrainMergeKind::Weightmap};
    TerrainMergeKind different = TerrainMergeKind::None;
    for (const TerrainMergeKind kind : Kinds) {
        for (const TerrainBrushStageData& row : rows) {
            if (HasBrushStageKind(row, kind) && !Changes(row.layer, kind)) {
                different = different | kind;
            }
        }

        for (const TerrainBrushStage& stage : stages_) {
            bool isKnown = !Changes(stage.layer, kind);
            for (const TerrainBrushStageData& row : rows) {
                isKnown = isKnown || (row.layer == stage.layer && HasBrushStageKind(row, kind));
            }

            different = isKnown ? different : different | kind;
        }
    }

    return different;
}

bool TerrainBrushStageSet::AreRowsCurrent(Span<const TerrainBrushStageData> rows) const noexcept {
    for (const TerrainBrushStage& stage : stages_) {
        const TerrainBrushStageData* found = nullptr;
        for (const TerrainBrushStageData& row : rows) {
            found = row.layer == stage.layer ? &row : found;
        }

        if (found == nullptr) {
            return false;
        }

        const bool hasHeights = !stage.changesHeights || found->heightState != ContentHash{};
        const bool hasWeights = stage.paintLayers.IsEmpty() || found->weightState != ContentHash{};
        if (!hasHeights || !hasWeights || found->StaleKinds() != TerrainMergeKind::None) {
            return false;
        }
    }

    return true;
}

Result<void> TerrainBrushStageSet::UpdateRows(TerrainMergeKind kind,
                                              Span<const TerrainBrushStageUse> uses,
                                              Array<TerrainBrushStageData>& rows) const noexcept {
    // 할당은 고치기 전에 모두 한다.
    if (auto reserved = rows.TryReserve(rows.Size() + uses.Size()); !reserved) {
        return reserved;
    }

    for (TerrainBrushStageData& row : rows) {
        if (!Changes(row.layer, kind)) {
            (void)ClearBrushStageKind(kind, row);
        }
    }

    for (const TerrainBrushStageUse& use : uses) {
        TerrainBrushStageData* found = nullptr;
        for (TerrainBrushStageData& row : rows) {
            found = row.layer == use.layer ? &row : found;
        }

        if (found == nullptr) {
            TerrainBrushStageData added;
            added.layer = use.layer;
            (void)rows.TryPushBack(Move(added)); // 자리를 확보했다
            found = &rows.Last();
        }

        const uint8 others =
            static_cast<uint8>(static_cast<uint8>(found->staleInputs) & ~static_cast<uint8>(kind));
        found->staleInputs = static_cast<TerrainMergeKind>(others);
        if (use.isStale) {
            found->staleInputs = found->staleInputs | kind;
        }
    }

    for (usize index = rows.Size(); index > 0; --index) {
        if (rows[index - 1].IsEmpty()) {
            (void)rows.TryRemoveAt(index - 1);
        }
    }

    rows.Sort(&TerrainBrushStageData::Less);
    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
