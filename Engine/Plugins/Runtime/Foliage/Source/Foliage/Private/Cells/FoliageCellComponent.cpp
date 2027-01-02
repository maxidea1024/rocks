#include <Foliage/Cells/FoliageCellComponent.h>

#include "../FoliageLog.h"

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <ContentHashing/PlacementHasher.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellEditData.h>
#include <Foliage/Cells/FoliageEditDataFormat.h>
#include <Foliage/Cells/FoliageVariation.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/CookedLevelData.h>
#include <Platform/Atomics.h>
#include <World/World.h>
#if ROCKS_WITH_EDITOR_DATA
#include <Object/NativeEditData.h>
#endif

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA
namespace {

// 묶음이 바뀔 때마다 주는 수다. 프로세스 전체에서 늘기만 한다. 칸마다 세면, 지웠다 되살린 칸이 옛
// 묶음과 같은 수를 가져 옛 내용을 기억한 쪽이 바뀐 줄 모른다.
platform::Atomic<uint64> lastFoliageRevision{0};

// 할당기도 함께 옮겨 간다. 실패하지 않는다.
template <class Row>
void SwapFoliageRows(Array<Row>& left, Array<Row>& right) noexcept {
    Array<Row> kept(Move(left));
    left = Move(right);
    right = Move(kept);
}

Result<void> CopyEntityId(const SoftEntityId& from, SoftEntityId& to) noexcept {
    to.entity = from.entity;
    return to.subPath.TryAssign(from.subPath.View());
}

} // namespace
#endif

FoliageCellComponent::FoliageCellComponent(Allocator& allocator) noexcept
    : SceneComponent(allocator), types_(allocator),
#if ROCKS_WITH_EDITOR_DATA
      bases_(allocator), actors_(allocator), volumes_(allocator),
#endif
      blocks_(FoliageAllocator()), cookedBlocks_(FoliageAllocator()), removed_(FoliageAllocator()) {
    SetMobility(ComponentMobility::Static);
}

Result<void> FoliageCellComponent::OnRegister() noexcept {
#if ROCKS_WITH_EDITOR_DATA
    if (blocks_.Size() > types_.Size()) {
        Log::Error(foliage::LogFoliage,
                   "Foliage cell of actor {Entity} holds {Blocks} instance blocks for {Types} "
                   "foliage types; the cell is not shown",
                   GetWorld().GetEntityId(GetOwner()), blocks_.Size(), types_.Size());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto filled = FillBlocks(); !filled) {
        return filled;
    }

    if (!actors_.IsEmpty()) {
        MarkActorsChanged();
    }

    if (!bases_.IsEmpty()) {
        MarkBasesChanged();
    }
#endif

    if (auto registered = SceneComponent::OnRegister(); !registered) {
        return registered;
    }

    if (auto* foliage = GetWorld().GetSubsystem<FoliageWorldSubsystem>()) {
        foliage->RegisterCell(*this);
    }

    return Result<void>::Success();
}

void FoliageCellComponent::OnUnregister() noexcept {
    if (auto* foliage = GetWorld().GetSubsystem<FoliageWorldSubsystem>()) {
        foliage->UnregisterCell(Handle());
    }

    SceneComponent::OnUnregister();
}

uint64 FoliageCellComponent::BlockRevision([[maybe_unused]] uint32 block) const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    return block < blocks_.Size() ? blocks_[block].revision : 0;
#else
    return 0;
#endif
}

uint32 FoliageCellComponent::DuplicateNumber(uint32 block) const noexcept {
    uint32 count = 0;
    for (uint32 index = 0; block < types_.Size() && index < block; ++index) {
        count += types_[index].asset == types_[block].asset ? 1u : 0u;
    }

    return count;
}

usize FoliageCellComponent::InstanceCount(uint32 block) const noexcept {
    if (block < cookedBlocks_.Size()) {
        return cookedBlocks_[block].instances.Size();
    }

    return block < blocks_.Size() ? blocks_[block].instances.Size() : 0;
}

Result<void> FoliageCellComponent::ReadCookedLevelData(CookedLevelDataReader& in) noexcept {
    cookedBlocks_.Clear();
    auto read = FoliageCookedCellData::TryRead(in.Bytes(), types_.Size());
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    cookedBlocks_ = Move(read.Value());
    return Result<void>::Success();
}

Result<void>
FoliageCellComponent::CollectInstances(uint32 block, [[maybe_unused]] IntVec2 cell,
                                       Array<FoliagePlacedInstance>& out) const noexcept {
    out.Clear();
    if (block < cookedBlocks_.Size()) {
        const Array<FoliageCookedInstance>& cooked = cookedBlocks_[block].instances;
        if (auto reserved = out.TryReserve(cooked.Size()); !reserved) {
            return reserved;
        }

        for (const FoliageCookedInstance& instance : cooked) {
            (void)out.TryPushBack(instance.ToPlaced());
        }

        return Result<void>::Success();
    }

#if ROCKS_WITH_EDITOR_DATA
    if (block >= blocks_.Size() || block >= types_.Size()) {
        return Result<void>::Success();
    }

    const Array<FoliageInstance>& instances = blocks_[block].instances;
    if (auto reserved = out.TryReserve(instances.Size()); !reserved) {
        return reserved;
    }

    const AssetId& type = types_[block].asset;
    for (const FoliageInstance& instance : instances) {
        (void)out.TryPushBack(
            FoliagePlacedInstance{.position = instance.position,
                                  .rotation = instance.rotation,
                                  .scale = instance.scale,
                                  .variation = FoliageVariation::Of(cell, type, instance.id)});
    }
#endif

    return Result<void>::Success();
}

Span<const uint32> FoliageCellComponent::RemovedInstances(uint32 block) const noexcept {
    return block < removed_.Size() ? removed_[block].indices.View() : Span<const uint32>();
}

Result<void> FoliageCellComponent::ReserveRemovedInstance(uint32 block) noexcept {
    if (block >= removed_.Size()) {
        if (auto resized = removed_.TryResize(usize{block} + 1); !resized) {
            return resized;
        }
    }

    Array<uint32>& indices = removed_[block].indices;
    return indices.TryReserve(indices.Size() + 1);
}

void FoliageCellComponent::AddRemovedInstance(uint32 block, uint32 index) noexcept {
    Array<uint32>& indices = removed_[block].indices;
    usize at = indices.Size();
    while (at != 0 && indices[at - 1] > index) {
        --at;
    }

    (void)indices.TryInsert(index, at);
}

#if ROCKS_WITH_EDITOR_DATA

ContentHash FoliageCellComponent::PlacementHash(uint32 block) const noexcept {
    if (block >= blocks_.Size()) {
        return PlacementHasher().Finish();
    }

    const FoliageEditBlock& source = blocks_[block];
    if (source.placementHashRevision != source.revision || source.revision == 0) {
        PlacementHasher hasher;
        for (const FoliageInstance& instance : source.instances) {
            const Vector3<float>& at = instance.position;
            const Quaternion<float>& turn = instance.rotation;
            const Vector3<float>& scale = instance.scale;
            hasher.Add(Vec3d(at.x, at.y, at.z), Quatd(turn.x, turn.y, turn.z, turn.w),
                       Vec3d(scale.x, scale.y, scale.z));
        }

        source.placementHash = hasher.Finish();
        source.placementHashRevision = source.revision;
    }

    return source.placementHash;
}

FoliageEditBlock* FoliageCellComponent::FindBlock(uint32 block) noexcept {
    return block < blocks_.Size() && block < types_.Size() ? &blocks_[block] : nullptr;
}

void FoliageCellComponent::MarkBlockChanged(FoliageEditBlock& block) noexcept {
    block.revision = lastFoliageRevision.FetchAdd<platform::MemoryOrder::Relaxed>(1) + 1;
    const usize index = static_cast<usize>(&block - blocks_.Data());
    if (index < removed_.Size()) {
        removed_[index].indices.Clear();
    }
}

Result<void> FoliageCellComponent::FillBlocks() noexcept {
    if (auto reserved = blocks_.TryReserve(types_.Size()); !reserved) {
        return reserved;
    }

    while (blocks_.Size() < types_.Size()) {
        (void)blocks_.TryEmplaceBack();
        MarkBlockChanged(blocks_[blocks_.Size() - 1]);
    }

    return Result<void>::Success();
}

Result<uint32>
FoliageCellComponent::FindOrAddType(const SoftObjectRef<FoliageType>& type) noexcept {
    using Out = Result<uint32>;
    if (type.asset.IsNull()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < types_.Size(); ++index) {
        if (types_[index] == type) {
            return Out::Success(static_cast<uint32>(index));
        }
    }

    if (types_.Size() >= static_cast<usize>(NumericLimits<uint32>::Max())) {
        return Out::Failure(ErrorCode::CapacityExceeded);
    }

    auto copy = type.TryClone(types_.GetAllocator());
    if (!copy) {
        return Out::Failure(copy.Error());
    }

    // 묶음 자리를 먼저 잡는다. 타입만 늘고 묶음이 없는 상태를 남기지 않는다.
    if (auto reserved = blocks_.TryReserve(types_.Size() + 1); !reserved) {
        return Out::Failure(reserved.Error());
    }

    if (auto pushed = types_.TryPushBack(Move(copy.Value())); !pushed) {
        return Out::Failure(pushed.Error());
    }

    (void)FillBlocks();
    return Out::Success(static_cast<uint32>(types_.Size() - 1));
}

Result<uint32> FoliageCellComponent::FindOrAddBase(const FoliageBaseRef& base) noexcept {
    using Out = Result<uint32>;
    if (base.component.IsNull()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < bases_.Size(); ++index) {
        if (bases_[index].IsSameBase(base)) {
            return Out::Success(static_cast<uint32>(index));
        }
    }

    if (bases_.Size() >= static_cast<usize>(FoliageInstance::NoBase)) {
        return Out::Failure(ErrorCode::CapacityExceeded);
    }

    FoliageBaseRef copy(bases_.GetAllocator());
    if (auto copied = base.CopyTo(copy); !copied) {
        return Out::Failure(copied.Error());
    }

    if (auto pushed = bases_.TryPushBack(Move(copy)); !pushed) {
        return Out::Failure(pushed.Error());
    }

    MarkBasesChanged();
    return Out::Success(static_cast<uint32>(bases_.Size() - 1));
}

Result<void> FoliageCellComponent::SetBase(uint32 base, const FoliageBaseRef& value) noexcept {
    if (base >= bases_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    FoliageBaseRef copy(bases_.GetAllocator());
    if (auto copied = value.CopyTo(copy); !copied) {
        return copied;
    }

    bases_[base] = Move(copy);
    MarkBasesChanged();
    return Result<void>::Success();
}

Result<uint32> FoliageCellComponent::FindOrAddVolume(const SoftEntityId& volume) noexcept {
    using Out = Result<uint32>;
    if (volume.IsNull()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < volumes_.Size(); ++index) {
        if (volumes_[index].entity == volume.entity &&
            volumes_[index].subPath.View() == volume.subPath.View()) {
            return Out::Success(static_cast<uint32>(index));
        }
    }

    if (volumes_.Size() >= static_cast<usize>(FoliageInstance::NoVolume)) {
        return Out::Failure(ErrorCode::CapacityExceeded);
    }

    SoftEntityId copy(volumes_.GetAllocator());
    if (auto copied = CopyEntityId(volume, copy); !copied) {
        return Out::Failure(copied.Error());
    }

    if (auto pushed = volumes_.TryPushBack(Move(copy)); !pushed) {
        return Out::Failure(pushed.Error());
    }

    return Out::Success(static_cast<uint32>(volumes_.Size() - 1));
}

Result<void> FoliageCellComponent::SetVolume(uint32 volume, const SoftEntityId& value) noexcept {
    if (volume >= volumes_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SoftEntityId copy(volumes_.GetAllocator());
    if (auto copied = CopyEntityId(value, copy); !copied) {
        return copied;
    }

    volumes_[volume] = Move(copy);
    return Result<void>::Success();
}

Result<void> FoliageCellComponent::AddInstances(uint32 block, Span<const FoliageInstance> instances,
                                                Array<uint32>& ids) noexcept {
    FoliageEditBlock* target = FindBlock(block);
    if (target == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const FoliageInstance& instance : instances) {
        if (auto valid = instance.Validate(bases_.Size(), volumes_.Size()); !valid) {
            return valid;
        }
    }

    if (instances.IsEmpty()) {
        return Result<void>::Success();
    }

    // nextId는 마지막 번호를 준 뒤에도 uint32 안이어야 한다.
    if (instances.Size() > static_cast<usize>(NumericLimits<uint32>::Max() - target->nextId)) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto reserved = ids.TryReserve(ids.Size() + instances.Size()); !reserved) {
        return reserved;
    }

    // 값을 쓰는 곳이 자기 묶음을 가리켜도 되게, 자리를 늘리는 일은 배열이 맡는다.
    const usize first = target->instances.Size();
    if (auto appended = target->instances.TryAppend(instances); !appended) {
        return appended;
    }

    for (usize index = first; index < target->instances.Size(); ++index) {
        target->instances[index].id = target->nextId;
        (void)ids.TryPushBack(target->nextId);
        ++target->nextId;
    }

    MarkBlockChanged(*target);
    return Result<void>::Success();
}

Result<void>
FoliageCellComponent::RestoreInstances(uint32 block,
                                       Span<const FoliageInstance> instances) noexcept {
    FoliageEditBlock* target = FindBlock(block);
    if (target == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    uint32 previous = 0;
    for (const FoliageInstance& instance : instances) {
        if (instance.id <= previous || instance.id >= target->nextId ||
            !instance.Validate(bases_.Size(), volumes_.Size())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (target->Find(instance.id) < target->instances.Size()) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        previous = instance.id;
    }

    if (instances.IsEmpty()) {
        return Result<void>::Success();
    }

    // 둘 다 번호 순이므로 새 배열에 차례로 합친다.
    Array<FoliageInstance> merged(FoliageAllocator());
    if (auto reserved = merged.TryReserve(target->instances.Size() + instances.Size()); !reserved) {
        return reserved;
    }

    usize next = 0;
    for (const FoliageInstance& kept : target->instances) {
        while (next < instances.Size() && instances[next].id < kept.id) {
            (void)merged.TryPushBack(instances[next]);
            ++next;
        }

        (void)merged.TryPushBack(kept);
    }

    (void)merged.TryAppend(instances.Slice(next, instances.Size() - next));
    target->instances = Move(merged);
    MarkBlockChanged(*target);
    return Result<void>::Success();
}

Result<void> FoliageCellComponent::RemoveInstances(uint32 block, Span<const uint32> ids) noexcept {
    FoliageEditBlock* target = FindBlock(block);
    if (target == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<uint32> sorted(FoliageAllocator());
    if (auto copied = sorted.TryAppend(ids); !copied) {
        return copied;
    }

    algo::Sort(sorted.View());
    for (usize index = 0; index < sorted.Size(); ++index) {
        if (index != 0 && sorted[index - 1] == sorted[index]) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (target->Find(sorted[index]) == target->instances.Size()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }

    if (sorted.IsEmpty()) {
        return Result<void>::Success();
    }

    // 순서를 지키며 당긴다. 번호로 찾기가 이분 탐색이기 때문이다.
    usize kept = 0;
    usize removed = 0;
    for (usize index = 0; index < target->instances.Size(); ++index) {
        if (removed < sorted.Size() && target->instances[index].id == sorted[removed]) {
            ++removed;
            continue;
        }

        target->instances[kept] = target->instances[index];
        ++kept;
    }

    (void)target->instances.TryResize(kept);
    MarkBlockChanged(*target);

    // 지운 식생의 Actor도 표에서 뺀다.
    const usize first = LowerActor(block, 0);
    kept = first;
    removed = 0;
    for (usize index = first; index < actors_.Size(); ++index) {
        const FoliageActorRef& row = actors_[index];
        while (removed < sorted.Size() && sorted[removed] < row.id) {
            ++removed;
        }

        if (row.block == block && removed < sorted.Size() && sorted[removed] == row.id) {
            continue;
        }

        if (kept != index) {
            actors_[kept] = Move(actors_[index]);
        }

        ++kept;
    }

    if (kept != actors_.Size()) {
        (void)actors_.TryRemoveAt(kept, actors_.Size() - kept);
        MarkActorsChanged();
    }

    return Result<void>::Success();
}

Result<void> FoliageCellComponent::SetInstances(uint32 block,
                                                Span<const FoliageInstance> instances) noexcept {
    FoliageEditBlock* target = FindBlock(block);
    if (target == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const FoliageInstance& instance : instances) {
        if (auto valid = instance.Validate(bases_.Size(), volumes_.Size()); !valid) {
            return valid;
        }

        if (target->Find(instance.id) == target->instances.Size()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }

    if (instances.IsEmpty()) {
        return Result<void>::Success();
    }

    for (const FoliageInstance& instance : instances) {
        target->instances[target->Find(instance.id)] = instance;
    }

    MarkBlockChanged(*target);
    return Result<void>::Success();
}

usize FoliageCellComponent::LowerActor(uint32 block, uint32 id) const noexcept {
    usize first = 0;
    usize last = actors_.Size();
    while (first < last) {
        const usize middle = first + (last - first) / 2;
        const FoliageActorRef& row = actors_[middle];
        if (row.block < block || (row.block == block && row.id < id)) {
            first = middle + 1;
        } else {
            last = middle;
        }
    }

    return first;
}

void FoliageCellComponent::MarkActorsChanged() noexcept {
    actorsRevision_ = lastFoliageRevision.FetchAdd<platform::MemoryOrder::Relaxed>(1) + 1;
}

void FoliageCellComponent::MarkBasesChanged() noexcept {
    basesRevision_ = lastFoliageRevision.FetchAdd<platform::MemoryOrder::Relaxed>(1) + 1;
}

Guid FoliageCellComponent::FindActor(uint32 block, uint32 id) const noexcept {
    const usize at = LowerActor(block, id);
    return at < actors_.Size() && actors_[at].block == block && actors_[at].id == id
               ? actors_[at].actor.entity
               : Guid{};
}

Result<void> FoliageCellComponent::SetActors(uint32 block,
                                             Span<const FoliageInstanceActor> actors) noexcept {
    const FoliageEditBlock* target = FindBlock(block);
    if (target == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < actors.Size(); ++index) {
        if (index != 0 && actors[index - 1].id >= actors[index].id) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!(actors[index].actor == Guid{}) &&
            target->Find(actors[index].id) == target->instances.Size()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }

    if (actors.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<FoliageActorRef> merged(actors_.GetAllocator());
    if (auto reserved = merged.TryReserve(actors_.Size() + actors.Size()); !reserved) {
        return reserved;
    }

    const auto append = [&](const FoliageInstanceActor& actor) noexcept {
        if (actor.actor == Guid{}) {
            return;
        }

        FoliageActorRef row(actors_.GetAllocator());
        row.block = block;
        row.id = actor.id;
        row.actor.entity = actor.actor;
        (void)merged.TryPushBack(Move(row));
    };
    // 자리를 잡았으므로 여기부터 실패하지 않는다.
    usize next = 0;
    for (FoliageActorRef& row : actors_) {
        while (next < actors.Size() &&
               (block < row.block || (block == row.block && actors[next].id < row.id))) {
            append(actors[next]);
            ++next;
        }

        if (next < actors.Size() && block == row.block && actors[next].id == row.id) {
            append(actors[next]);
            ++next;
            continue;
        }

        (void)merged.TryPushBack(Move(row));
    }

    for (; next < actors.Size(); ++next) {
        append(actors[next]);
    }

    actors_ = Move(merged);
    MarkActorsChanged();
    return Result<void>::Success();
}

Result<void> FoliageCellComponent::CopyEditData(FoliageCellEditData& out) const noexcept {
    const auto copy = [this](FoliageCellEditData& data) noexcept -> Result<void> {
        for (const SoftObjectRef<FoliageType>& type : types_) {
            auto cloned = type.TryClone(FoliageAllocator());
            if (!cloned) {
                return Result<void>::Failure(cloned.Error());
            }

            if (auto pushed = data.types.TryPushBack(Move(cloned.Value())); !pushed) {
                return pushed;
            }
        }

        for (const FoliageBaseRef& base : bases_) {
            FoliageBaseRef row(FoliageAllocator());
            if (auto copied = base.CopyTo(row); !copied) {
                return copied;
            }

            if (auto pushed = data.bases.TryPushBack(Move(row)); !pushed) {
                return pushed;
            }
        }

        for (const SoftEntityId& volume : volumes_) {
            SoftEntityId row(FoliageAllocator());
            if (auto copied = CopyEntityId(volume, row); !copied) {
                return copied;
            }

            if (auto pushed = data.volumes.TryPushBack(Move(row)); !pushed) {
                return pushed;
            }
        }

        for (const FoliageActorRef& actor : actors_) {
            FoliageActorRef row(FoliageAllocator());
            if (auto copied = CopyEntityId(actor.actor, row.actor); !copied) {
                return copied;
            }

            row.block = actor.block;
            row.id = actor.id;
            if (auto pushed = data.actors.TryPushBack(Move(row)); !pushed) {
                return pushed;
            }
        }

        for (const FoliageEditBlock& block : blocks_) {
            auto made = data.blocks.TryEmplaceBack();
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            made.Value()->nextId = block.nextId;
            if (auto copied = made.Value()->instances.TryAppend(block.instances.View()); !copied) {
                return copied;
            }
        }

        return Result<void>::Success();
    };
    out = FoliageCellEditData{};
    auto copied = copy(out);
    if (!copied) {
        out = FoliageCellEditData{};
    }

    return copied;
}

Result<void> FoliageCellComponent::SwapEditData(FoliageCellEditData& data) noexcept {
    if (data.types.Size() != data.blocks.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SwapFoliageRows(types_, data.types);
    SwapFoliageRows(bases_, data.bases);
    SwapFoliageRows(volumes_, data.volumes);
    SwapFoliageRows(actors_, data.actors);
    SwapFoliageRows(blocks_, data.blocks);
    // 묶음의 번호가 바뀌었으므로 게임이 없앤 것의 번호도 맞지 않는다.
    removed_.Clear();
    for (FoliageEditBlock& block : blocks_) {
        MarkBlockChanged(block);
    }

    if (!actors_.IsEmpty() || !data.actors.IsEmpty()) {
        MarkActorsChanged();
    }

    if (!bases_.IsEmpty() || !data.bases.IsEmpty()) {
        MarkBasesChanged();
    }

    return Result<void>::Success();
}

Result<void> FoliageCellComponent::WriteNativeEditData(NativeEditDataWriter& out) const noexcept {
    if (types_.IsEmpty() && blocks_.IsEmpty()) {
        return Result<void>::Success();
    }

    // Tryout은 본문을 쿠킹처럼 다시 쓰므로 편집 전용인 바닥과 볼륨의 표가 가지 않는다.
    const FoliageEditTables tables = out.Purpose() == NativeEditDataPurpose::Tryout
                                         ? FoliageEditTables::Left
                                         : FoliageEditTables::Moved;
    if (blocks_.Size() != types_.Size()) {
        // 등록하지 않아 빈 묶음을 아직 만들지 않은 칸은 채운 것과 같게 쓴다.
        if (!blocks_.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Array<FoliageEditBlock> filled(FoliageAllocator());
        if (auto resized = filled.TryResize(types_.Size()); !resized) {
            return resized;
        }

        Array<uint8> bytes(FoliageAllocator());
        if (auto written = FoliageEditDataFormat::TryWrite(filled.View(), bytes); !written) {
            return written;
        }

        return out.Write(bytes.View());
    }

    Array<uint8> bytes(FoliageAllocator());
    if (auto written = FoliageEditDataFormat::TryWrite(blocks_.View(), bytes, tables); !written) {
        return written;
    }

    return out.Write(bytes.View());
}

Result<void> FoliageCellComponent::ReadNativeEditData(NativeEditDataReader& in) noexcept {
    blocks_.Clear();
    const Span<const uint8> bytes = in.Bytes();
    if (bytes.IsEmpty()) {
        return types_.IsEmpty() ? Result<void>::Success()
                                : Result<void>::Failure(ErrorCode::CorruptData);
    }

    auto read =
        FoliageEditDataFormat::TryRead(bytes, types_.Size(), bases_.Size(), volumes_.Size());
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    blocks_ = Move(read.Value());
    for (FoliageEditBlock& block : blocks_) {
        MarkBlockChanged(block);
    }

    return Result<void>::Success();
}

#endif

} // namespace rocks
