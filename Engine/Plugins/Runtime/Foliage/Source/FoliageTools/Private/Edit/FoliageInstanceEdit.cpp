// 고른 식생 고치기(Docs/Design/Foliage 11.5절). 바닥에 붙이기와 칸 넘기는 이 폴더의 다른 파일에
// 있다.
#include <FoliageTools/Edit/FoliageInstanceEdit.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Actors/FoliageActorPlace.h"
#include "../Cells/FoliageCellAccess.h"
#include "FoliageEditState.h"

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellActor.generated.h>
#include <Foliage/Cells/FoliageCellActor.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <FoliageTools/Stroke/FoliageChangeSink.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>

namespace rocks {

namespace {

// 이보다 작은 배율은 받지 않는다. 납작해진 식생은 다시 키울 수 없다.
constexpr double FoliageSmallestScale = 1.0e-4;

bool IsFoliageScaleUsable(const Vec3d& scale) noexcept {
    return scale.IsFinite() && math::Abs(scale.x) >= FoliageSmallestScale &&
           math::Abs(scale.y) >= FoliageSmallestScale && math::Abs(scale.z) >= FoliageSmallestScale;
}

// 칸의 월드 변환이 cell일 때 before를 delta만큼 바꾼 값이다. delta의 회전은 단위 길이다.
Result<FoliageInstance> MovedFoliageInstance(const FoliageInstance& before, const Transform& cell,
                                             const FoliageEditDelta& delta) noexcept {
    using Out = Result<FoliageInstance>;
    if (delta.IsIdentity()) {
        return Out::Success(before);
    }

    // 바꾸지 않는 값은 계산하지 않는다. 칸 공간을 다녀오면 끝자리가 달라진다.
    FoliageInstance after = before;
    if (!(delta.translation == Vec3d::Zero())) {
        auto position = cell.TryInverseTransformPoint(cell.TransformPoint(Vec3d(before.position)) +
                                                      delta.translation);
        if (!position) {
            return Out::Failure(position.Error());
        }

        after.position = Vector3<float>(position.Value());
    }

    if (!(delta.rotation == Quatd::Identity())) {
        const Quatd was(before.rotation);
        auto rotation =
            (cell.rotation.Conjugate() * delta.rotation * cell.rotation * was).TryNormalize();
        if (!rotation) {
            return Out::Failure(rotation.Error());
        }

        // 식생의 축으로 돌린 만큼을 맞추기 전의 회전에도 준다. 바닥에 다시 맞춰도 손으로 돌린 것이
        // 남는다.
        auto upright =
            (Quatd(before.preAlignRotation) * (was.Conjugate() * rotation.Value())).TryNormalize();
        if (!upright) {
            return Out::Failure(upright.Error());
        }

        after.rotation = Quaternion<float>(rotation.Value());
        after.preAlignRotation = Quaternion<float>(upright.Value());
    }

    after.scale = Vector3<float>(Vec3d(before.scale) * delta.scale);
    // 손으로 정한 높이다.
    after.zOffset = 0.0f;
    // 바닥 번호는 before의 것이라 맞다.
    auto valid = after.Validate(NumericLimits<usize>::Max(), NumericLimits<usize>::Max());
    return valid ? Out::Success(after) : Out::Failure(valid.Error());
}

} // namespace

FoliageInstanceEdit::FoliageInstanceEdit(UniquePtr<FoliageEditState>&& state) noexcept
    : state_(rocks::Move(state)) {
}

FoliageInstanceEdit::FoliageInstanceEdit(FoliageInstanceEdit&& other) noexcept = default;

FoliageInstanceEdit::~FoliageInstanceEdit() noexcept {
    Cancel();
}

Result<FoliageInstanceEdit>
FoliageInstanceEdit::Begin(World& world, FoliageChangeSink& sink,
                           Span<const FoliageInstanceKey> keys) noexcept {
    using Out = Result<FoliageInstanceEdit>;
    if (auto recording = sink.CheckRecording(); !recording) {
        return Out::Failure(recording.Error());
    }

    auto made = UniquePtr<FoliageEditState>::TryMake(FoliageAllocator(), world, sink);
    if (!made) {
        return Out::Failure(made.Error());
    }

    if (auto collected = made.Value()->Collect(keys); !collected) {
        return Out::Failure(collected.Error());
    }

    return Out::Success(FoliageInstanceEdit(rocks::Move(made.Value())));
}

Result<void> FoliageInstanceEdit::CheckOpen() noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    auto recording = state_->sink.CheckRecording();
    if (!recording) {
        Cancel();
    }

    return recording;
}

usize FoliageInstanceEdit::Count() const noexcept {
    return state_ ? state_->targets.Size() : 0;
}

usize FoliageInstanceEdit::RefusedByLevel() const noexcept {
    return state_ ? state_->refusedByLevel : 0;
}

Result<void> FoliageInstanceEdit::Move(const FoliageEditDelta& delta) noexcept {
    auto open = CheckOpen();
    return open ? state_->Move(delta) : rocks::Move(open);
}

Result<void> FoliageInstanceEdit::Duplicate() noexcept {
    auto open = CheckOpen();
    return open ? state_->Duplicate() : rocks::Move(open);
}

Result<void> FoliageInstanceEdit::Remove() noexcept {
    auto open = CheckOpen();
    return open ? state_->Remove() : rocks::Move(open);
}

Result<FoliageSnapOutcome>
FoliageInstanceEdit::SnapToGround(Span<const FoliagePaintType* const> types) noexcept {
    auto open = CheckOpen();
    return open ? state_->Snap(types) : Result<FoliageSnapOutcome>::Failure(open.Error());
}

Result<bool> FoliageInstanceEdit::Finish(Array<FoliageKeyChange>& keys) noexcept {
    using Out = Result<bool>;
    keys.Clear();
    if (auto open = CheckOpen(); !open) {
        return Out::Failure(open.Error());
    }

    if (!state_->isChanged) {
        // 움직이지 않은 사본도 여기서 사라진다. 처음 식생과 꼭 겹쳐 있어 있는 줄 모른다.
        Cancel();
        return Out::Success(false);
    }

    auto committed = state_->Commit(keys);
    if (!committed || !committed.Value()) {
        Cancel();
        return committed;
    }

    state_.Reset();
    return committed;
}

void FoliageInstanceEdit::Cancel() noexcept {
    if (state_) {
        state_->Revert();
        state_.Reset();
    }
}

void FoliageEditState::Revert() noexcept {
    edits.Revert();
    if (!spawnedCells.IsEmpty()) {
        sink.Discard(world, spawnedCells.View());
    }
}

Result<usize> FoliageEditState::FindOrReadCell(ObjectHandle component) noexcept {
    using Out = Result<usize>;
    if (const usize* known = cellNumbers.Find(component)) {
        return Out::Success(*known);
    }

    Cell cell;
    cell.component = component;
    ObjectHandle owner;
    auto read = world.With<FoliageCellComponent>(
        component, [&](const FoliageCellComponent& value) noexcept {
            owner = value.GetOwner();
            cell.place = value.WorldTransformOrComponents();
        });
    auto level = read ? world.GetActorLevel(owner) : Result<ObjectHandle>::Failure(read.Error());
    if (!level) {
        // 지워진 칸이다. 고른 것의 집합은 없어진 식생도 기억한다.
        return Out::Success(cells.Size());
    }

    cell.level = level.Value();
    cell.canEdit = !EditableFoliageLevel(world, sink, component).IsNull();
    auto copied = Result<void>::Success();
    // 칸 Actor가 아닌 Actor에 붙은 컴포넌트면 격자의 값이 없다. 그런 칸의 식생은 칸을 바꾸지
    // 않는다.
    (void)world.With<FoliageCellActor>(owner, [&](const FoliageCellActor& actor) noexcept {
        cell.isInPlace = actor.IsInPlace();
        cell.number = actor.cell;
        cell.gridSize = actor.gridSize;
        cell.runtimeGrid = actor.RuntimeGrid();
        copied = CopyFoliageLayers(actor.WorldLayers(), cell.worldLayers);
    });
    if (copied) {
        copied = cells.TryPushBack(rocks::Move(cell));
    }

    if (!copied) {
        return Out::Failure(copied.Error());
    }

    // 실패하면 이 편집을 시작하지 못하므로 cells에 남은 것은 상관없다.
    const usize number = cells.Size() - 1;
    auto added = cellNumbers.Insert(component, number);
    return added ? Out::Success(number) : Out::Failure(added.Error());
}

Result<void> FoliageEditState::Collect(Span<const FoliageInstanceKey> wanted) noexcept {
    for (const FoliageInstanceKey& key : wanted) {
        if (keys.Contains(key)) {
            continue;
        }

        auto cell = FindOrReadCell(key.cell);
        if (!cell) {
            return Result<void>::Failure(cell.Error());
        }

        if (cell.Value() == cells.Size()) {
            continue;
        }

        Target target;
        target.cell = cell.Value();
        target.original = key;
        target.key = key;
        bool isFound = false;
        (void)world.With<FoliageCellComponent>(
            key.cell, [&](const FoliageCellComponent& component) noexcept {
                if (key.block >= component.Blocks().Size()) {
                    return;
                }

                const FoliageEditBlock& block = component.Blocks()[key.block];
                const usize at = block.Find(key.id);
                if (at < block.instances.Size()) {
                    target.before = block.instances[at];
                    isFound = true;
                }
            });
        if (!isFound) {
            continue;
        }

        if (auto added = keys.Add(key); !added) {
            return Result<void>::Failure(added.Error());
        }

        if (!cells[target.cell].canEdit) {
            ++refusedByLevel;
            continue;
        }

        target.now = target.before;
        if (auto pushed = targets.TryPushBack(target); !pushed) {
            return pushed;
        }
    }

    SortTargets();
    return Result<void>::Success();
}

void FoliageEditState::SortTargets() noexcept {
    algo::Sort(targets.View(), [](const Target& left, const Target& right) noexcept {
        if (left.cell != right.cell) {
            return left.cell < right.cell;
        }

        return left.key.block != right.key.block ? left.key.block < right.key.block
                                                 : left.key.id < right.key.id;
    });
}

Result<bool> FoliageEditState::Commit(Array<FoliageKeyChange>& changedKeys) noexcept {
    using Out = Result<bool>;
    auto finished = CrossCells();
    if (finished) {
        finished = changedKeys.TryReserve(targets.Size());
    }

    auto committed = finished ? edits.Commit(sink) : Out::Failure(finished.Error());
    if (!committed || !committed.Value()) {
        return committed;
    }

    for (const Target& target : targets) {
        if (!target.isCopy && !(target.key == target.original)) {
            (void)changedKeys.TryPushBack(FoliageKeyChange{target.original, target.key});
        }
    }

    return committed;
}

FoliageEditState::Group FoliageEditState::GroupAt(usize first) const noexcept {
    Group group{first, first};
    while (group.last < targets.Size() && targets[group.last].cell == targets[first].cell &&
           targets[group.last].key.block == targets[first].key.block) {
        ++group.last;
    }

    return group;
}

Result<void> FoliageEditState::Move(const FoliageEditDelta& delta) noexcept {
    using Out = Result<void>;
    auto rotation = delta.rotation.TryNormalize();
    if (!rotation || !delta.translation.IsFinite() || !IsFoliageScaleUsable(delta.scale)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    FoliageEditDelta unit = delta;
    if (!(delta.rotation == Quatd::Identity())) {
        unit.rotation = rotation.Value();
    }

    // 모두 계산한 뒤에 바꾼다. 하나라도 틀리면 아무것도 바꾸지 않는다.
    Array<FoliageInstance> values(FoliageAllocator());
    if (auto reserved = values.TryReserve(targets.Size()); !reserved) {
        return reserved;
    }

    for (const Target& target : targets) {
        auto moved = MovedFoliageInstance(target.before, cells[target.cell].place, unit);
        if (!moved) {
            return Out::Failure(moved.Error());
        }

        (void)values.TryPushBack(moved.Value());
    }

    if (auto set = SetAll(values.View()); !set) {
        return set;
    }

    isChanged = hasRemoved || !unit.IsIdentity();
    return Out::Success();
}

Result<void> FoliageEditState::SetGroup(const Group& group,
                                        Span<const FoliageInstance> values) noexcept {
    Array<FoliageInstance> changed(FoliageAllocator());
    if (auto reserved = changed.TryReserve(group.last - group.first); !reserved) {
        return reserved;
    }

    for (usize index = group.first; index < group.last; ++index) {
        if (!(values[index] == targets[index].now)) {
            (void)changed.TryPushBack(values[index]);
        }
    }

    if (changed.IsEmpty()) {
        return Result<void>::Success();
    }

    const FoliageInstanceKey& key = targets[group.first].key;
    if (auto set = edits.Set(key.cell, key.block, changed.View()); !set) {
        return set;
    }

    for (usize index = group.first; index < group.last; ++index) {
        targets[index].now = values[index];
    }

    return Result<void>::Success();
}

Result<void> FoliageEditState::SetAll(Span<const FoliageInstance> values) noexcept {
    for (usize first = 0; first < targets.Size();) {
        const Group group = GroupAt(first);
        if (auto set = SetGroup(group, values); !set) {
            return set;
        }

        first = group.last;
    }

    return Result<void>::Success();
}

TypeId FoliageEditState::ActorClassOf(const Group& group) noexcept {
    for (usize index = group.first; index < group.last; ++index) {
        const TypeId found = ActorClassOf(targets[index].key);
        if (!(found == TypeId{})) {
            return found;
        }
    }

    return {};
}

TypeId FoliageEditState::ActorClassOf(const FoliageInstanceKey& key) noexcept {
    auto entity = world.With<FoliageCellComponent>(
        key.cell, [&key](const FoliageCellComponent& component) noexcept {
            return component.FindActor(key.block, key.id);
        });
    const ObjectHandle actor =
        entity ? ResolveFoliageActor(world, key.cell, entity.Value()) : ObjectHandle{};
    if (actor.IsNull()) {
        return {};
    }

    auto type = world.Objects().AcquireType(world.Access(), actor);
    return type ? type.Value().Id() : TypeId{};
}

Result<void> FoliageEditState::Duplicate() noexcept {
    using Out = Result<void>;
    if (isDuplicated) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 고친 뒤에 복사하면 처음 식생은 제자리로 돌아간다.
    if (auto restored = Move(FoliageEditDelta{}); !restored) {
        return restored;
    }

    if (auto reserved = keys.Reserve(keys.Count() + targets.Size()); !reserved) {
        return reserved;
    }

    isDuplicated = true;
    Array<FoliageInstance> copies(FoliageAllocator());
    for (usize first = 0; first < targets.Size();) {
        const Group group = GroupAt(first);
        copies.Clear();
        if (auto reserved = copies.TryReserve(group.last - group.first); !reserved) {
            return reserved;
        }

        for (usize index = group.first; index < group.last; ++index) {
            // 사본은 손으로 놓은 것이다. 볼륨을 다시 뿌려도 남는다.
            FoliageInstance copy = targets[index].before;
            copy.volume = FoliageInstance::NoVolume;
            (void)copies.TryPushBack(copy);
        }

        const TypeId actorClass = ActorClassOf(group);
        const FoliageInstanceKey key = targets[first].key;
        auto added = edits.Add(key.cell, key.block, copies.View(), actorClass);
        if (!added) {
            return added;
        }

        for (usize index = group.first; index < group.last; ++index) {
            Target& target = targets[index];
            target.before = copies[index - group.first];
            target.now = target.before;
            target.key.id = target.before.id;
            target.actorClass = actorClass;
            (void)keys.Add(target.key);
        }

        first = group.last;
    }

    return Out::Success();
}

Result<void> FoliageEditState::Remove() noexcept {
    Array<uint32> ids(FoliageAllocator());
    for (usize first = 0; first < targets.Size();) {
        const Group group = GroupAt(first);
        ids.Clear();
        if (auto reserved = ids.TryReserve(group.last - group.first); !reserved) {
            return reserved;
        }

        for (usize index = group.first; index < group.last; ++index) {
            (void)ids.TryPushBack(targets[index].key.id);
        }

        const FoliageInstanceKey& key = targets[first].key;
        if (auto removed = edits.Remove(key.cell, key.block, ids.View()); !removed) {
            return removed;
        }

        hasRemoved = true;
        isChanged = true;
        first = group.last;
    }

    targets.Clear();
    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
