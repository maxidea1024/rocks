// 바닥을 따라가기(Docs/Design/Foliage 12장).
#include <FoliageTools/Edit/FoliageBaseEdit.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Surface/FoliageTerrainAreas.h"
#include "../Surface/FoliageTerrainGround.h"
#include "FoliageBaseMotion.h"
#include "FoliageEditState.h"

#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Foliage/Cells/FoliageBaseRef.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <FoliageTools/Edit/FoliageTerrainSnap.h>
#include <FoliageTools/Stroke/FoliageChangeSink.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr LogCategory LogFoliageBases{"FoliageBases"};

// 한 번에 옮길 바닥 하나다.
struct FoliageBaseShift {
    FoliageRowKey row;
    Transform before;
    Transform after;
};

} // namespace

FoliageBaseEdit::FoliageBaseEdit(UniquePtr<FoliageEditState>&& state) noexcept
    : state_(rocks::Move(state)) {
}

FoliageBaseEdit::FoliageBaseEdit(FoliageBaseEdit&& other) noexcept = default;

FoliageBaseEdit::~FoliageBaseEdit() noexcept {
    Cancel();
}

Result<FoliageBaseEdit> FoliageBaseEdit::Begin(World& world, FoliageChangeSink& sink) noexcept {
    using Out = Result<FoliageBaseEdit>;
    if (auto recording = sink.CheckRecording(); !recording) {
        return Out::Failure(recording.Error());
    }

    auto made = UniquePtr<FoliageEditState>::TryMake(FoliageAllocator(), world, sink);
    return made ? Out::Success(FoliageBaseEdit(rocks::Move(made.Value())))
                : Out::Failure(made.Error());
}

Result<void> FoliageBaseEdit::CheckOpen() noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    auto recording = state_->sink.CheckRecording();
    if (!recording) {
        Cancel();
    }

    return recording;
}

Result<void> FoliageBaseEdit::Move(Span<const FoliageBaseMove> moves) noexcept {
    auto open = CheckOpen();
    return open ? state_->MoveBases(moves) : rocks::Move(open);
}

Result<void> FoliageBaseEdit::Copy(Span<const FoliageBaseCopy> copies) noexcept {
    auto open = CheckOpen();
    return open ? state_->CopyBases(copies) : rocks::Move(open);
}

Result<void> FoliageBaseEdit::Remove(Span<const FoliageRowKey> rows) noexcept {
    auto open = CheckOpen();
    return open ? state_->RemoveBases(rows) : rocks::Move(open);
}

Result<void> FoliageBaseEdit::RemoveVolumes(Span<const FoliageRowKey> rows) noexcept {
    auto open = CheckOpen();
    return open ? state_->RemoveVolumes(rows) : rocks::Move(open);
}

Result<void> FoliageBaseEdit::Rebind(Span<const FoliageBaseRebind> rebinds) noexcept {
    auto open = CheckOpen();
    return open ? state_->RebindBases(rebinds) : rocks::Move(open);
}

Result<void> FoliageBaseEdit::SnapToTerrain(const FoliageTerrainSnap& snap) noexcept {
    auto open = CheckOpen();
    return open ? state_->SnapToTerrain(snap) : rocks::Move(open);
}

void FoliageBaseEdit::KeepInCells() noexcept {
    if (state_) {
        state_->canCrossCells = false;
    }
}

Result<bool> FoliageBaseEdit::Finish(Array<FoliageKeyChange>& keys) noexcept {
    using Out = Result<bool>;
    keys.Clear();
    if (auto open = CheckOpen(); !open) {
        return Out::Failure(open.Error());
    }

    auto committed = state_->isChanged ? state_->Commit(keys) : Out::Success(false);
    if (!committed || !committed.Value()) {
        Cancel();
        return committed;
    }

    state_.Reset();
    return committed;
}

void FoliageBaseEdit::Cancel() noexcept {
    if (state_) {
        state_->Revert();
        state_.Reset();
    }
}

Optional<Transform> FoliageEditState::StoredBasePlace(const FoliageRowKey& row) noexcept {
    Optional<Transform> place;
    (void)world.With<FoliageCellComponent>(
        row.cell, [&](const FoliageCellComponent& cell) noexcept {
            if (row.row < cell.Bases().Size() && !cell.Bases()[row.row].component.IsNull()) {
                place = cell.Bases()[row.row].worldTransform;
            }
        });
    return place;
}

Vec3d FoliageEditState::FootOf(const Cell& cell, const FoliageInstance& instance) const noexcept {
    const Transform pose(Quatd(instance.rotation), Vec3d(instance.position), Vec3d(instance.scale));
    return cell.place.TransformPoint(
        pose.TransformPoint(Vec3d(0.0, 0.0, -static_cast<double>(instance.zOffset))));
}

Result<void> FoliageEditState::CollectRows(usize cell, const HashSet<FoliageRowKey>& rows,
                                           const GroundAreas* within,
                                           uint32 FoliageInstance::* table) noexcept {
    static_assert(FoliageInstance::NoBase == FoliageInstance::NoVolume);
    using Out = Result<void>;
    const ObjectHandle component = cells[cell].component;
    const auto isWithin = [&](const FoliageInstance& instance) noexcept {
        const Optional<Vec3d> local = within->ground.LocalOf(FootOf(cells[cell], instance));
        return local && within->areas.Contains(within->ground, *local);
    };
    return world.With<FoliageCellComponent>(
        component, [&](const FoliageCellComponent& value) noexcept -> Out {
            for (usize block = 0; block < value.Blocks().Size(); ++block) {
                for (const FoliageInstance& instance : value.Blocks()[block].instances) {
                    const FoliageInstanceKey key{component, static_cast<uint32>(block),
                                                 instance.id};
                    if (instance.*table == FoliageInstance::NoBase ||
                        !rows.Contains(FoliageRowKey{component, instance.*table}) ||
                        keys.Contains(key) || (within != nullptr && !isWithin(instance))) {
                        continue;
                    }

                    Target target;
                    target.cell = cell;
                    target.original = key;
                    target.key = key;
                    target.before = instance;
                    target.now = instance;
                    if (auto pushed = targets.TryPushBack(target); !pushed) {
                        return pushed;
                    }

                    if (auto added = keys.Add(key); !added) {
                        return Out::Failure(added.Error());
                    }
                }
            }

            return Out::Success();
        });
}

Result<void> FoliageEditState::MoveBases(Span<const FoliageBaseMove> moves) noexcept {
    using Out = Result<void>;
    Array<FoliageBaseShift> shifts(FoliageAllocator());
    HashMap<FoliageRowKey, usize> numbers(FoliageAllocator());
    HashSet<FoliageRowKey> moving(FoliageAllocator());
    Array<usize> moved(FoliageAllocator());
    for (const FoliageBaseMove& move : moves) {
        auto cell = FindOrReadCell(move.row.cell);
        if (!cell) {
            return Out::Failure(cell.Error());
        }

        const Optional<Transform> stored = StoredBasePlace(move.row);
        if (cell.Value() == cells.Size() || !cells[cell.Value()].canEdit || !stored ||
            !CanMoveWithFoliageBase(*stored, move.after) || numbers.Contains(move.row)) {
            continue;
        }

        if (auto added = numbers.Insert(move.row, shifts.Size()); !added) {
            return Out::Failure(added.Error());
        }

        if (auto pushed = shifts.TryPushBack(FoliageBaseShift{move.row, *stored, move.after});
            !pushed) {
            return pushed;
        }

        if (move.keepsPlants) {
            continue;
        }

        if (auto added = moving.Add(move.row); !added) {
            return Out::Failure(added.Error());
        }

        // 부르는 쪽은 칸의 차례로 넘긴다. 아니어도 두 번 모으지 않을 뿐이다.
        if (moved.IsEmpty() || moved[moved.Size() - 1] != cell.Value()) {
            if (auto pushed = moved.TryPushBack(cell.Value()); !pushed) {
                return pushed;
            }
        }
    }

    // 모든 식생을 먼저 잡고, 모든 줄을 고친 뒤에 옮긴다. 칸을 넘을 때 줄을 그대로 복사하기
    // 때문이다.
    for (const usize cell : moved) {
        if (auto collected = CollectRows(cell, moving); !collected) {
            return collected;
        }
    }

    SortTargets();
    for (const FoliageBaseShift& shift : shifts) {
        FoliageBaseRef row(FoliageAllocator());
        auto read = world.With<FoliageCellComponent>(
            shift.row.cell, [&](const FoliageCellComponent& cell) noexcept {
                return cell.Bases()[shift.row.row].CopyTo(row);
            });
        if (!read) {
            return read;
        }

        row.worldTransform = shift.after;
        if (auto set = edits.SetBase(shift.row.cell, shift.row.row, row); !set) {
            return set;
        }

        isChanged = true;
    }

    Array<FoliageInstance> values(FoliageAllocator());
    if (auto reserved = values.TryReserve(targets.Size()); !reserved) {
        return reserved;
    }

    for (const Target& target : targets) {
        const FoliageRowKey row{target.key.cell, target.now.base};
        if (target.now.base == FoliageInstance::NoBase || !moving.Contains(row)) {
            (void)values.TryPushBack(target.now);
            continue;
        }

        const FoliageBaseShift& shift = shifts[*numbers.Find(row)];
        auto value =
            MovedWithFoliageBase(target.now, cells[target.cell].place, shift.before, shift.after);
        if (!value) {
            return Out::Failure(value.Error());
        }

        (void)values.TryPushBack(value.Value());
    }

    return SetAll(values.View());
}

Result<void> FoliageEditState::CollectOnBases(Span<const FoliageRowKey> rows,
                                              HashSet<FoliageRowKey>& usable,
                                              const GroundAreas* within) noexcept {
    using Out = Result<void>;
    Array<usize> touched(FoliageAllocator());
    for (const FoliageRowKey& row : rows) {
        auto cell = FindOrReadCell(row.cell);
        if (!cell) {
            return Out::Failure(cell.Error());
        }

        if (cell.Value() == cells.Size() || !cells[cell.Value()].canEdit || !StoredBasePlace(row)) {
            continue;
        }

        if (auto added = usable.Add(row); !added) {
            return Out::Failure(added.Error());
        }

        if (touched.IsEmpty() || touched[touched.Size() - 1] != cell.Value()) {
            if (auto pushed = touched.TryPushBack(cell.Value()); !pushed) {
                return pushed;
            }
        }
    }

    for (const usize cell : touched) {
        if (auto collected = CollectRows(cell, usable, within); !collected) {
            return collected;
        }
    }

    SortTargets();
    return Out::Success();
}

Result<void> FoliageEditState::RemoveBases(Span<const FoliageRowKey> rows) noexcept {
    HashSet<FoliageRowKey> gone(FoliageAllocator());
    if (auto collected = CollectOnBases(rows, gone); !collected) {
        return collected;
    }

    if (auto removed = RemoveRows(gone, &FoliageInstance::base); !removed) {
        return removed;
    }

    for (const FoliageRowKey& row : rows) {
        if (!gone.Contains(row)) {
            continue;
        }

        if (auto cleared = ClearBase(row); !cleared) {
            return cleared;
        }
    }

    return Result<void>::Success();
}

Result<void> FoliageEditState::RemoveVolumes(Span<const FoliageRowKey> rows) noexcept {
    using Out = Result<void>;
    HashSet<FoliageRowKey> gone(FoliageAllocator());
    HashSet<usize> touched(FoliageAllocator());
    usize locked = 0;
    for (const FoliageRowKey& row : rows) {
        auto cell = FindOrReadCell(row.cell);
        if (!cell) {
            return Out::Failure(cell.Error());
        }

        bool hasRow = false;
        (void)world.With<FoliageCellComponent>(row.cell,
                                               [&](const FoliageCellComponent& component) noexcept {
                                                   hasRow = row.row < component.Volumes().Size() &&
                                                            !component.Volumes()[row.row].IsNull();
                                               });
        if (cell.Value() == cells.Size() || !hasRow) {
            continue;
        }

        if (!cells[cell.Value()].canEdit) {
            ++locked;
            continue;
        }

        if (auto added = gone.Add(row); !added) {
            return Out::Failure(added.Error());
        }

        if (auto added = touched.Add(cell.Value()); !added) {
            return Out::Failure(added.Error());
        }
    }

    if (locked > 0) {
        Log::Warning(LogFoliageBases,
                     "{Count} foliage cells are in a read-only level and keep the plants of a "
                     "removed volume",
                     locked);
    }

    for (const usize cell : touched) {
        if (auto collected = CollectRows(cell, gone, nullptr, &FoliageInstance::volume);
            !collected) {
            return collected;
        }
    }

    SortTargets();
    if (auto removed = RemoveRows(gone, &FoliageInstance::volume); !removed) {
        return removed;
    }

    for (const FoliageRowKey& row : gone) {
        isChanged = true;
        if (auto cleared = edits.SetVolume(row.cell, row.row, SoftEntityId(FoliageAllocator()));
            !cleared) {
            return cleared;
        }
    }

    return Out::Success();
}

Result<void> FoliageEditState::RemoveRows(const HashSet<FoliageRowKey>& rows,
                                          uint32 FoliageInstance::* table) noexcept {
    Array<bool> marks(FoliageAllocator());
    if (auto reserved = marks.TryReserve(targets.Size()); !reserved) {
        return reserved;
    }

    for (const Target& target : targets) {
        (void)marks.TryPushBack(target.now.*table != FoliageInstance::NoBase &&
                                rows.Contains(FoliageRowKey{target.key.cell, target.now.*table}));
    }

    return RemoveMarked(marks.View());
}

Result<void> FoliageEditState::ClearBase(const FoliageRowKey& row) noexcept {
    isChanged = true;
    return edits.SetBase(row.cell, row.row, FoliageBaseRef(FoliageAllocator()));
}

Result<void> FoliageEditState::RemoveMarked(Span<const bool> marks) noexcept {
    Array<uint32> ids(FoliageAllocator());
    for (usize first = 0; first < targets.Size();) {
        const Group group = GroupAt(first);
        ids.Clear();
        for (usize index = group.first; index < group.last; ++index) {
            if (!marks[index]) {
                continue;
            }

            if (auto pushed = ids.TryPushBack(targets[index].key.id); !pushed) {
                return pushed;
            }
        }

        const FoliageInstanceKey& key = targets[first].key;
        if (!ids.IsEmpty()) {
            if (auto removed = edits.Remove(key.cell, key.block, ids.View()); !removed) {
                return removed;
            }

            hasRemoved = true;
            isChanged = true;
        }

        first = group.last;
    }

    usize kept = 0;
    for (usize index = 0; index < targets.Size(); ++index) {
        if (!marks[index]) {
            targets[kept++] = targets[index];
        }
    }

    (void)targets.TryRemoveAt(kept, targets.Size() - kept);
    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
