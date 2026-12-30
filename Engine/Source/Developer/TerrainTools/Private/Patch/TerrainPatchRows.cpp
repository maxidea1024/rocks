// component에 적힌 패치 행과 지금의 패치를 견주고 고치기(Docs/Design/Terrain 15.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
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

// 텍스처를 읽지 못해 상태를 모르는 종류가 있는지다.
bool HasUnknownPatchState(const TerrainPatch& patch) noexcept {
    return patch.heightFailure != ErrorCode::None || patch.weightFailure != ErrorCode::None;
}

// 텍스처를 읽지 못해 patch의 상태를 모르는 종류는 wanted에 적힌 상태 row를 그대로 둔다. 텍스처가
// 잠깐 없다고 레벨을 여는 것만으로 다시 병합하지 않는다.
void KeepUnknownPatchStates(const TerrainPatch& patch, const TerrainAppliedPatch* row,
                            TerrainAppliedPatch& wanted) noexcept {
    if (patch.heightFailure != ErrorCode::None) {
        wanted.heightState = row != nullptr ? row->heightState : ContentHash{};
    }

    if (patch.weightFailure != ErrorCode::None) {
        wanted.weightState = row != nullptr ? row->weightState : ContentHash{};
    }
}

// 행에 상태가 있는 종류다. 비었으면 높이다: 행을 지우려면 병합이 한 번 돌아야 한다.
TerrainMergeKind PatchRowKinds(const TerrainAppliedPatch& row) noexcept {
    const TerrainMergeKind kinds = DifferentPatchKinds(row, TerrainAppliedPatch{});
    return kinds != TerrainMergeKind::None ? kinds : TerrainMergeKind::Heightmap;
}

} // namespace

TerrainAppliedPatch TerrainPatchSet::MakeRow(const TerrainPatch& patch,
                                             ObjectHandle componentLevel) noexcept {
    TerrainAppliedPatch row;
    row.key = patch.key;
    row.layer = patch.layer;
    // 같은 레벨이면 비워 둔다: 레벨을 처음 저장하거나 다른 이름으로 저장하거나 레벨 인스턴스로
    // 넣어도 행이 그대로 맞는다. 저장한 적 없는 다른 레벨의 패치도 0으로 적힌다: 저장하지 않고
    // 닫으면 다음에 열 때 없어진 패치가 되는 것이 맞다. 저장하면 id가 생겨 행이 달라진다.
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
    for (const PatchLayer& layer : layers_) {
        hasLayer = hasLayer || layer.guid == row.layer;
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

        TerrainAppliedPatch wanted = MakeRow(patch, componentLevel);
        const TerrainAppliedPatch* const row = FindAppliedPatch(rows, wanted);
        KeepUnknownPatchStates(patch, row, wanted);
        const TerrainMergeKind different =
            DifferentPatchKinds(wanted, row != nullptr ? *row : TerrainAppliedPatch{});
        // 빠졌던 패치가 돌아왔다. 상태가 같아도 병합해야 빠졌다는 마커가 지워진다.
        const bool isBack = row != nullptr && row->missing && !HasUnknownPatchState(patch) &&
                            different == TerrainMergeKind::None;
        kinds = kinds | (isBack ? PatchRowKinds(wanted) : different);
    }

    for (const TerrainAppliedPatch& row : rows) {
        if (!IsRemoved(row) || HasPatch(component, componentLevel, row)) {
            continue;
        }

        kinds = kinds | PatchRowKinds(row);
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

        TerrainAppliedPatch wanted = MakeRow(patch, componentLevel);
        const TerrainAppliedPatch* const row = FindAppliedPatch(rows.View(), wanted);
        KeepUnknownPatchStates(patch, row, wanted);
        TerrainAppliedPatch next = row != nullptr ? *row : TerrainAppliedPatch{};
        next.key = wanted.key;
        next.layer = wanted.layer;
        next.level = wanted.level;
        next.levelInstance = wanted.levelInstance;
        (void)TakePatchStates(merged, wanted, next);
        next.missing =
            next.missing && (HasUnknownPatchState(patch) ||
                             DifferentPatchKinds(next, wanted) != TerrainMergeKind::None);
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

Result<void> TerrainPatchSet::AppendUnloadedLevels(Span<const TerrainAppliedPatch> rows,
                                                   Array<AssetId>& levels) const noexcept {
    for (const TerrainAppliedPatch& row : rows) {
        if (IsRemoved(row) || levels.Contains(row.level)) {
            continue;
        }

        if (auto added = levels.TryPushBack(row.level); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
