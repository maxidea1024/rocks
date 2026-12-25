// component에 적힌 패치 행과 지금의 패치를 견주고 고치기(Docs/Design/Terrain 15.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Hash/ContentHash.h>
#include <Core/Move.h>
#include <TerrainTools/Patch/TerrainPatchSet.h>

namespace rocks {

namespace {

const TerrainAppliedPatch* FindAppliedPatch(Span<const TerrainAppliedPatch> rows,
                                            const TerrainAppliedPatch& patch) noexcept {
    for (const TerrainAppliedPatch& row : rows) {
        if (row.IsSamePatch(patch)) {
            return &row;
        }
    }

    return nullptr;
}

// 두 행의 상태가 다른 종류다.
TerrainMergeKind DifferentPatchKinds(const TerrainAppliedPatch& left,
                                     const TerrainAppliedPatch& right) noexcept {
    TerrainMergeKind kinds = TerrainMergeKind::None;
    if (left.heightState != right.heightState) {
        kinds = kinds | TerrainMergeKind::Heightmap;
    }

    if (left.weightState != right.weightState) {
        kinds = kinds | TerrainMergeKind::Weightmap;
    }

    return kinds;
}

// merged의 종류의 상태를 source의 것으로 바꾼다. 있던 값을 지웠으면 참이다.
bool TakePatchStates(TerrainMergeKind merged, const TerrainAppliedPatch& source,
                     TerrainAppliedPatch& target) noexcept {
    const ContentHash none;
    bool cleared = false;
    if (HasTerrainMergeKind(merged, TerrainMergeKind::Heightmap)) {
        cleared = target.heightState != none && source.heightState == none;
        target.heightState = source.heightState;
    }

    if (HasTerrainMergeKind(merged, TerrainMergeKind::Weightmap)) {
        cleared = cleared || (target.weightState != none && source.weightState == none);
        target.weightState = source.weightState;
    }

    return cleared;
}

} // namespace

TerrainAppliedPatch TerrainPatchSet::MakeRow(const TerrainPatch& patch,
                                             ObjectHandle componentLevel) noexcept {
    TerrainAppliedPatch row;
    row.key = patch.key;
    row.layer = patch.layer;
    // 같은 레벨이면 비워 둔다: 레벨을 처음 저장하거나 다른 이름으로 저장하거나 레벨 인스턴스로
    // 넣어도 행이 그대로 맞는다.
    if (patch.levelObject != componentLevel) {
        row.level = patch.level;
        row.levelInstance = patch.levelInstance;
    }

    row.heightState = patch.heightState;
    row.weightState = patch.weightState;
    return row;
}

bool TerrainPatchSet::HasPatch(IntVec2 component, ObjectHandle componentLevel,
                               const TerrainAppliedPatch& row) const noexcept {
    for (const TerrainPatch& patch : patches_) {
        if (patch.key == row.key && Touches(patch, component) &&
            MakeRow(patch, componentLevel).IsSamePatch(row)) {
            return true;
        }
    }

    return false;
}

bool TerrainPatchSet::IsRemoved(const TerrainAppliedPatch& row) const noexcept {
    if (row.level.IsNull() && row.levelInstance == Guid{}) {
        return true;
    }

    bool hasLayer = false;
    for (const Guid& layer : layers_) {
        hasLayer = hasLayer || layer == row.layer;
    }

    // 붙은 layer를 지웠으면 레벨을 다시 로드해도 이 지형을 바꾸지 않는다.
    if (!hasLayer) {
        return true;
    }

    for (const LoadedLevel& loaded : levels_) {
        if (loaded.level == row.level && loaded.instance == row.levelInstance) {
            return true;
        }
    }

    return false;
}

TerrainMergeKind TerrainPatchSet::CompareRows(IntVec2 component, ObjectHandle componentLevel,
                                              Span<const TerrainAppliedPatch> rows) const noexcept {
    TerrainMergeKind kinds = TerrainMergeKind::None;
    for (const TerrainPatch& patch : patches_) {
        if (!Touches(patch, component)) {
            continue;
        }

        const TerrainAppliedPatch wanted = MakeRow(patch, componentLevel);
        const TerrainAppliedPatch* const row = FindAppliedPatch(rows, wanted);
        kinds = kinds | DifferentPatchKinds(wanted, row != nullptr ? *row : TerrainAppliedPatch{});
    }

    for (const TerrainAppliedPatch& row : rows) {
        if (!IsRemoved(row) || HasPatch(component, componentLevel, row)) {
            continue;
        }

        const TerrainMergeKind applied = DifferentPatchKinds(row, TerrainAppliedPatch{});
        // 빠진 채 병합한 패치가 정말 없어졌다. 땅은 맞지만 행을 지우려면 병합이 한 번 돌아야 한다.
        kinds = kinds | (applied != TerrainMergeKind::None ? applied : TerrainMergeKind::Heightmap);
    }

    return kinds;
}

Result<void> TerrainPatchSet::UpdateRows(IntVec2 component, ObjectHandle componentLevel,
                                         TerrainMergeKind merged, Array<TerrainAppliedPatch>& rows,
                                         Array<AssetId>& missingLevels) const noexcept {
    Array<TerrainAppliedPatch> updated(TerrainAllocator());
    for (const TerrainPatch& patch : patches_) {
        if (!Touches(patch, component)) {
            continue;
        }

        const TerrainAppliedPatch wanted = MakeRow(patch, componentLevel);
        const TerrainAppliedPatch* const row = FindAppliedPatch(rows.View(), wanted);
        TerrainAppliedPatch next = row != nullptr ? *row : TerrainAppliedPatch{};
        next.key = wanted.key;
        next.layer = wanted.layer;
        next.level = wanted.level;
        next.levelInstance = wanted.levelInstance;
        (void)TakePatchStates(merged, wanted, next);
        next.missing = next.missing && DifferentPatchKinds(next, wanted) != TerrainMergeKind::None;
        if (next.IsEmpty()) {
            continue;
        }

        if (auto added = updated.TryPushBack(next); !added) {
            return added;
        }
    }

    for (const TerrainAppliedPatch& row : rows) {
        if (HasPatch(component, componentLevel, row)) {
            continue;
        }

        TerrainAppliedPatch next = row;
        const bool cleared = TakePatchStates(merged, TerrainAppliedPatch{}, next);
        const bool isRemoved = IsRemoved(row);
        next.missing = !isRemoved && (next.missing || cleared);
        if (next.IsEmpty()) {
            continue;
        }

        if (auto added = updated.TryPushBack(next); !added) {
            return added;
        }

        if (!isRemoved && cleared && !missingLevels.Contains(row.level)) {
            if (auto added = missingLevels.TryPushBack(row.level); !added) {
                return added;
            }
        }
    }

    updated.Sort(&TerrainAppliedPatch::Less);
    rows = Move(updated);
    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
