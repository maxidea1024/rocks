#include "OutwardFloat.h"

#include <Renderer/RenderInstanceGroup.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderInstancePayload.h>
#include <RenderData/RenderInstanceSlotFlag.h>
#include <Renderer/InstanceWorldMatrix.h>
#include <Task/ParallelFor.h>

namespace rocks::render {

namespace {

// 이전 행렬이 이어지지 않는 표시다.
constexpr uint8 CutFlags = RenderInstanceSlotReset | RenderInstanceSlotTeleport;

// 상자 계산을 나누는 단위(chunk)다. 자리 2048개다.
constexpr usize BoundsBatchChunks = 32;

// 검사용 bit 배열 셋이다: 변환이 온 자리, 비운 자리, 지금 보는 목록의 자리.
constexpr usize ScratchPlanes = 3;

bool IsFiniteMatrix(const RenderInstanceMatrix& matrix) noexcept {
    for (const auto& column : matrix.columns) {
        for (const float value : column) {
            if (!math::IsFinite(value)) {
                return false;
            }
        }
    }

    return true;
}

bool SameMatrix(const RenderInstanceMatrix& left, const RenderInstanceMatrix& right) noexcept {
    for (usize column = 0; column < 3; ++column) {
        for (usize row = 0; row < 4; ++row) {
            if (left.columns[column][row] != right.columns[column][row]) {
                return false;
            }
        }
    }

    return true;
}

bool AreFinite(Span<const float> values) noexcept {
    for (const float value : values) {
        if (!math::IsFinite(value)) {
            return false;
        }
    }

    return true;
}

bool TestBit(Span<const uint64> bits, uint32 slot) noexcept {
    return (bits[slot / InstanceChunkSlots] >> (slot % InstanceChunkSlots) & 1u) != 0;
}

void SetBit(Span<uint64> bits, uint32 slot, bool value) noexcept {
    const uint64 bit = uint64{1} << (slot % InstanceChunkSlots);
    uint64& word = bits[slot / InstanceChunkSlots];
    word = value ? word | bit : word & ~bit;
}

// bit가 이미 켜져 있었는가다.
bool TestAndSetBit(Span<uint64> bits, uint32 slot) noexcept {
    const bool was = TestBit(bits, slot);
    SetBit(bits, slot, true);
    return was;
}

void ClearBits(Span<uint64> bits) noexcept {
    for (uint64& word : bits) {
        word = 0;
    }
}

// chunk에서 slotCount보다 작은 자리의 bit다.
uint64 ChunkSlotMask(uint32 chunk, uint32 slotCount) noexcept {
    const uint32 left = slotCount - chunk * InstanceChunkSlots;
    return left >= InstanceChunkSlots ? NumericLimits<uint64>::Max() : (uint64{1} << left) - 1;
}

// all의 chunk 점유 bit다.
uint64 PayloadOccupied(const RenderInstancePayload& payload, uint32 chunk,
                       uint32 slotCount) noexcept {
    const uint64 inside = ChunkSlotMask(chunk, slotCount);
    return payload.occupied.IsEmpty() ? inside : payload.occupied[chunk] & inside;
}

// 자리마다의 경계 구를 갖는 묶음인가다.
bool KeepsSpheres(const RenderInstanceGroupValues& values) noexcept {
    return values.lodSelection == RenderInstanceLodSelection::Instance;
}

// 상자를 모으는 값이다.
struct BoxSum {
    void Add(const Vec3d& low, const Vec3d& high) noexcept {
        minimum = Vec3d(math::Min(minimum.x, low.x), math::Min(minimum.y, low.y),
                        math::Min(minimum.z, low.z));
        maximum = Vec3d(math::Max(maximum.x, high.x), math::Max(maximum.y, high.y),
                        math::Max(maximum.z, high.z));
    }

    BoxSphereBounds<double> Bounds() const noexcept {
        BoxSphereBounds<double> bounds;
        bounds.origin = (minimum + maximum) * 0.5;
        bounds.boxExtent = (maximum - minimum) * 0.5;
        bounds.sphereRadius = bounds.boxExtent.Length();
        return bounds;
    }

    static constexpr double Far = NumericLimits<double>::Max();
    Vec3d minimum = Vec3d(Far, Far, Far);
    Vec3d maximum = Vec3d(-Far, -Far, -Far);
};

Vec3d ToGroupDouble(const Vec3& value) noexcept {
    return Vec3d(static_cast<double>(value.x), static_cast<double>(value.y),
                 static_cast<double>(value.z));
}

bool SameBounds(const RenderLocalBounds& left, const RenderLocalBounds& right) noexcept {
    return left.center == right.center && left.extent == right.extent &&
           left.sphereRadius == right.sphereRadius;
}

} // namespace

RenderInstanceGroup::RenderInstanceGroup(Allocator& allocator) noexcept
    : allocator_(&allocator), locals_(allocator), randoms_(allocator), customData_(allocator),
      generations_(allocator), spheres_(allocator), occupied_(allocator), mirrored_(allocator),
      chunks_(allocator), chunkDirty_(allocator), previous_(allocator), previousLocals_(allocator),
      moving_(allocator), changedSlots_(allocator), shapeChanges_(allocator),
      scratchBits_(allocator) {
}

Result<void> RenderInstanceGroup::Reserve(const RenderInstanceGroupUpdate& update) noexcept {
    const usize slots = update.values.slotCount;
    const usize chunks = InstanceChunkCount(update.values.slotCount);
    const usize moved = update.transformSlots.Size();
    // 이전 행렬을 모두 담는 배열이 필요한가다(ApplyAll·ApplySlots와 같은 조건).
    const bool keepsAll = update.all
                              ? !update.all->flags.IsEmpty() || (update.allFlags & CutFlags) == 0
                              : moved * 2 > slots;
    Result<void> reserved = Result<void>::Success();
    const auto ensure = [&reserved](auto& values, usize capacity) noexcept {
        if (reserved) {
            reserved = values.TryEnsureCapacity(capacity);
        }
    };
    ensure(locals_, slots);
    ensure(randoms_, slots);
    ensure(customData_, slots * update.values.customDataCount);
    ensure(generations_, slots);
    ensure(spheres_, KeepsSpheres(update.values) ? slots : 0u);
    ensure(occupied_, chunks);
    ensure(mirrored_, chunks);
    ensure(chunks_, chunks);
    ensure(chunkDirty_, chunks);
    ensure(scratchBits_, chunks * ScratchPlanes);
    ensure(previous_, moved);
    ensure(previousLocals_, keepsAll ? slots : 0u);
    ensure(moving_, chunks);
    ensure(changedSlots_, previous_.Size() + moved + update.randomSlots.Size() +
                              update.customSlots.Size() + update.emptied.Size());
    ensure(shapeChanges_, moved + update.emptied.Size());
    return reserved;
}

const char* RenderInstanceGroup::Violation(const RenderInstanceGroupUpdate& update,
                                           uint64 frame) noexcept {
    if (updateFrame_ == frame) {
        return "the group already has an update in this frame";
    }

    const RenderInstanceGroupValues& values = update.values;
    if (!math::IsFinite(values.fadeStartDistance) || !math::IsFinite(values.fadeEndDistance) ||
        !math::IsFinite(values.minDrawDistance)) {
        return "a draw distance is not finite";
    }

    if (values.lodSelection > RenderInstanceLodSelection::Instance ||
        !math::IsFinite(values.lodScreenScale) || values.lodScreenScale < 0.0f) {
        return "the LOD selection is unknown or its screen scale is negative or not finite";
    }

    (void)scratchBits_.TryResize(usize{InstanceChunkCount(values.slotCount)} * ScratchPlanes);
    return update.all ? AllViolation(update) : SlotsViolation(update);
}

const char* RenderInstanceGroup::AllViolation(const RenderInstanceGroupUpdate& update) noexcept {
    const RenderInstancePayload& all = *update.all;
    const uint32 slotCount = update.values.slotCount;
    const usize slots = slotCount;
    const uint32 chunks = InstanceChunkCount(slotCount);
    if (!update.transformSlots.IsEmpty() || !update.randomSlots.IsEmpty() ||
        !update.customSlots.IsEmpty() || !update.emptied.IsEmpty()) {
        return "an update with every slot also lists slots";
    }

    if (all.transforms.Size() != slots || all.randoms.Size() != slots ||
        all.customData.Size() != slots * update.values.customDataCount ||
        (!all.occupied.IsEmpty() && all.occupied.Size() != chunks) ||
        (!all.generations.IsEmpty() && all.generations.Size() != slots) ||
        (!all.flags.IsEmpty() && all.flags.Size() != slots)) {
        return "an array of every slot does not match the slot count";
    }

    const bool everySlotReset =
        all.flags.IsEmpty() && (update.allFlags & RenderInstanceSlotReset) != 0;
    for (uint32 chunk = 0; chunk < chunks; ++chunk) {
        const uint64 occupied = PayloadOccupied(all, chunk, slotCount);
        const uint64 before = chunk < occupied_.Size() ? occupied_[chunk] : 0u;
        for (uint64 left = occupied; left != 0; left &= left - 1) {
            const uint32 slot =
                chunk * InstanceChunkSlots + platform::PlatformMath::CountTrailingZeros64(left);
            if (!IsFiniteMatrix(all.transforms[slot])) {
                return "an instance transform is not finite";
            }

            const bool isNew = (before >> (slot % InstanceChunkSlots) & 1u) == 0;
            const bool reset = everySlotReset || (!all.flags.IsEmpty() &&
                                                  (all.flags[slot] & RenderInstanceSlotReset) != 0);
            if (isNew && !reset) {
                return "a slot that was empty has no Reset flag";
            }

            if ((all.generations.IsEmpty() ? update.allGeneration : all.generations[slot]) == 0) {
                return "an instance has generation 0";
            }
        }
    }

    return AreFinite(all.randoms.View()) ? nullptr : "a random value is not finite";
}

const char* RenderInstanceGroup::SlotsViolation(const RenderInstanceGroupUpdate& update) noexcept {
    const uint32 slotCount = update.values.slotCount;
    const usize moved = update.transformSlots.Size();
    if (slotCount < values_.slotCount || update.values.customDataCount != values_.customDataCount) {
        return "the slot count fell or the custom data count changed without every slot";
    }

    if (update.transforms.Size() != moved || update.transformFlags.Size() != moved ||
        update.generations.Size() != moved || update.randoms.Size() != update.randomSlots.Size() ||
        update.customData.Size() != update.customSlots.Size() * update.values.customDataCount) {
        return "a value array does not match its slot array";
    }

    const usize words = InstanceChunkCount(slotCount);
    ClearBits(scratchBits_.View());
    const Span<uint64> movedBits = scratchBits_.View().Slice(0, words);
    const Span<uint64> emptiedBits = scratchBits_.View().Slice(words, words);
    const Span<uint64> listBits = scratchBits_.View().Slice(words * 2, words);
    for (const uint32 slot : update.emptied) {
        if (slot >= slotCount || TestAndSetBit(emptiedBits, slot)) {
            return "an emptied slot is out of range or listed twice";
        }
    }

    for (usize index = 0; index < moved; ++index) {
        const uint32 slot = update.transformSlots[index];
        if (slot >= slotCount || TestAndSetBit(movedBits, slot) || TestBit(emptiedBits, slot)) {
            return "a transform slot is out of range, listed twice or also emptied";
        }

        if (!IsFiniteMatrix(update.transforms[index])) {
            return "an instance transform is not finite";
        }

        if (!IsOccupied(slot) && (update.transformFlags[index] & RenderInstanceSlotReset) == 0) {
            return "a slot that was empty has no Reset flag";
        }

        if (update.generations[index] == 0) {
            return "an instance has generation 0";
        }
    }

    // 값만 바뀌는 자리에는 갱신 뒤 인스턴스가 있어야 한다.
    const auto isValueSlot = [&](uint32 slot) noexcept {
        return slot < slotCount && !TestAndSetBit(listBits, slot) && !TestBit(emptiedBits, slot) &&
               (IsOccupied(slot) || TestBit(movedBits, slot));
    };
    for (const uint32 slot : update.randomSlots) {
        if (!isValueSlot(slot)) {
            return "a random slot is out of range, listed twice or empty";
        }
    }

    ClearBits(listBits);
    for (const uint32 slot : update.customSlots) {
        if (!isValueSlot(slot)) {
            return "a custom data slot is out of range, listed twice or empty";
        }
    }

    return AreFinite(update.randoms) ? nullptr : "a random value is not finite";
}

RenderInstanceGroup::Changes RenderInstanceGroup::Apply(const RenderInstanceGroupUpdate& update,
                                                        uint64 frame) noexcept {
    BeginChanges(frame);
    updateFrame_ = frame;
    boundsStale_ = true;
    Changes changes;
    if (update.all) {
        ApplyAll(update);
        ResizeSpheres();
        allChangedFrame_ = frame;
        changes.shape = true;
        changes.members = true;
        changes.materialInputs = true;
        BuildMoving();
        return changes;
    }

    changes.shape = !update.transformSlots.IsEmpty() || !update.emptied.IsEmpty();
    changes.materialInputs = !update.randomSlots.IsEmpty() || !update.customSlots.IsEmpty();
    ApplySlots(update);
    for (const ShapeChange& change : shapeChanges_) {
        changes.members =
            changes.members || !change.wasOccupied || change.isReset || !IsOccupied(change.slot);
    }

    ResizeSpheres();
    BuildMoving();
    return changes;
}

void RenderInstanceGroup::ApplyAll(const RenderInstanceGroupUpdate& update) noexcept {
    const RenderInstancePayload& all = *update.all;
    const uint32 slotCount = update.values.slotCount;
    const bool everySlotCut = all.flags.IsEmpty() && (update.allFlags & CutFlags) != 0;
    if (!everySlotCut && !locals_.IsEmpty()) {
        // 지금 배열이 이전 배열이 된다(용량은 Reserve가 둘 다 확보했다).
        Array<RenderInstanceMatrix> old = Move(locals_);
        locals_ = Move(previousLocals_);
        previousLocals_ = Move(old);
        (void)previousLocals_.TryResize(slotCount);
        previousAll_ = true;
    }

    values_ = update.values;
    locals_.Clear();
    (void)locals_.TryAppend(all.transforms.View());
    randoms_.Clear();
    (void)randoms_.TryAppend(all.randoms.View());
    customData_.Clear();
    (void)customData_.TryAppend(all.customData.View());
    generations_.Clear();
    if (all.generations.IsEmpty()) {
        (void)generations_.TryResize(slotCount);
        for (uint32& generation : generations_) {
            generation = update.allGeneration;
        }
    } else {
        (void)generations_.TryAppend(all.generations.View());
    }

    if (previousAll_) {
        for (uint32 slot = 0; slot < all.flags.Size(); ++slot) {
            if ((all.flags[slot] & CutFlags) != 0) {
                previousLocals_[slot] = locals_[slot];
            }
        }
    }

    const uint32 chunkCount = InstanceChunkCount(slotCount);
    (void)occupied_.TryResize(chunkCount);
    (void)mirrored_.TryResize(chunkCount);
    (void)chunks_.TryResize(chunkCount);
    (void)chunkDirty_.TryResize(chunkCount);
    liveCount_ = 0;
    for (uint32 chunk = 0; chunk < chunkCount; ++chunk) {
        occupied_[chunk] = PayloadOccupied(all, chunk, slotCount);
        liveCount_ += platform::PlatformMath::PopCount64(occupied_[chunk]);
        chunkDirty_[chunk] = 1;
        uint64 mirrored = 0;
        for (uint64 left = occupied_[chunk]; left != 0; left &= left - 1) {
            const uint32 bit = platform::PlatformMath::CountTrailingZeros64(left);
            mirrored |= IsInstanceMirrored(locals_[chunk * InstanceChunkSlots + bit])
                            ? uint64{1} << bit
                            : 0u;
        }

        mirrored_[chunk] = mirrored;
    }
}

void RenderInstanceGroup::ApplySlots(const RenderInstanceGroupUpdate& update) noexcept {
    const uint32 slotCount = update.values.slotCount;
    const uint32 chunkCount = InstanceChunkCount(slotCount);
    const usize floats = update.values.customDataCount;
    values_ = update.values;
    (void)locals_.TryResize(slotCount);
    (void)randoms_.TryResize(slotCount);
    (void)customData_.TryResize(slotCount * floats);
    (void)generations_.TryResize(slotCount);
    (void)occupied_.TryResize(chunkCount);
    (void)mirrored_.TryResize(chunkCount);
    (void)chunks_.TryResize(chunkCount);
    (void)chunkDirty_.TryResize(chunkCount);
    for (const uint32 slot : update.emptied) {
        if (!IsOccupied(slot)) {
            continue;
        }

        (void)shapeChanges_.TryPushBack(ShapeChange{slot, true, false, locals_[slot]});
        SetBit(occupied_.View(), slot, false);
        --liveCount_;
        MarkChunk(slot);
        (void)changedSlots_.TryPushBack(slot);
    }

    // 절반 넘게 움직이면 이전 행렬을 모두 담고, 아니면 움직인 자리만 담는다.
    const usize count = update.transformSlots.Size();
    previousAll_ = count * 2 > slotCount;
    if (previousAll_) {
        previousLocals_.Clear();
        (void)previousLocals_.TryAppend(locals_.View());
    }

    for (usize index = 0; index < count; ++index) {
        const uint32 slot = update.transformSlots[index];
        const RenderInstanceMatrix& local = update.transforms[index];
        const bool cut = (update.transformFlags[index] & CutFlags) != 0;
        if (previousAll_ && cut) {
            previousLocals_[slot] = local;
        } else if (!previousAll_ && !cut) {
            (void)previous_.TryPushBack(PreviousMatrix{slot, locals_[slot]});
        }

        generations_[slot] = update.generations[index];
        const bool isReset = (update.transformFlags[index] & RenderInstanceSlotReset) != 0;
        (void)shapeChanges_.TryPushBack(
            ShapeChange{slot, IsOccupied(slot), isReset, locals_[slot]});
        SetLocal(slot, local);
        (void)changedSlots_.TryPushBack(slot);
    }

    previous_.Sort([](const PreviousMatrix& left, const PreviousMatrix& right) noexcept {
        return left.slot < right.slot;
    });
    firstValueSlot_ = changedSlots_.Size();
    for (usize index = 0; index < update.randomSlots.Size(); ++index) {
        randoms_[update.randomSlots[index]] = update.randoms[index];
        (void)changedSlots_.TryPushBack(update.randomSlots[index]);
    }

    for (usize index = 0; index < update.customSlots.Size(); ++index) {
        const usize slot = update.customSlots[index];
        for (usize value = 0; value < floats; ++value) {
            customData_[slot * floats + value] = update.customData[index * floats + value];
        }

        (void)changedSlots_.TryPushBack(update.customSlots[index]);
    }
}

void RenderInstanceGroup::ResizeSpheres() noexcept {
    if (!KeepsSpheres(values_)) {
        spheres_ = Array<Vec4>(*allocator_);
        return;
    }

    if (spheres_.IsEmpty()) {
        for (uint8& chunk : chunkDirty_) {
            chunk = 1;
        }
    }

    // 자리는 Reserve가 잡았다.
    (void)spheres_.TryResize(values_.slotCount);
}

void RenderInstanceGroup::SetLocal(uint32 slot, const RenderInstanceMatrix& local) noexcept {
    liveCount_ += TestAndSetBit(occupied_.View(), slot) ? 0u : 1u;
    locals_[slot] = local;
    SetBit(mirrored_.View(), slot, IsInstanceMirrored(local));
    MarkChunk(slot);
}

void RenderInstanceGroup::MarkChunk(uint32 slot) noexcept {
    chunkDirty_[slot / InstanceChunkSlots] = 1;
}

void RenderInstanceGroup::BeginChanges(uint64 frame) noexcept {
    changedSlots_.Clear();
    shapeChanges_.Clear();
    changedFrame_ = frame;
    if (previousAll_) {
        allChangedFrame_ = frame;
    }

    for (const PreviousMatrix& moved : previous_) {
        (void)changedSlots_.TryPushBack(moved.slot);
    }

    firstValueSlot_ = changedSlots_.Size();
    previous_.Clear();
    previousAll_ = false;
}

void RenderInstanceGroup::Settle(uint64 frame) noexcept {
    BeginChanges(frame);
    // 움직임이 끝났다. 모든 자리의 이전 행렬을 담은 배열(자리마다 48 byte)을 돌려준다.
    previousLocals_ = Array<RenderInstanceMatrix>(*allocator_);
}

void RenderInstanceGroup::Reset() noexcept {
    values_ = RenderInstanceGroupValues{};
    locals_.Clear();
    randoms_.Clear();
    customData_.Clear();
    generations_.Clear();
    spheres_.Clear();
    occupied_.Clear();
    mirrored_.Clear();
    chunks_.Clear();
    chunkDirty_.Clear();
    previous_.Clear();
    previousLocals_.Clear();
    previousAll_ = false;
    moving_.Clear();
    changedSlots_.Clear();
    liveCount_ = 0;
    changedFrame_ = 0;
    allChangedFrame_ = 0;
    rowShapeFrame_ = 0;
    firstValueSlot_ = 0;
    shapeChanges_.Clear();
    updateFrame_ = 0;
    boundsStale_ = false;
    boundsLinear_ = Mat4d::Zero();
    boundsMesh_ = RenderLocalBounds{};
    relativeBounds_ = BoxSphereBounds<double>{};
    localBounds_ = RenderLocalBounds{};
}

const RenderInstanceGroup::PreviousMatrix*
RenderInstanceGroup::FindPrevious(uint32 slot) const noexcept {
    usize low = 0;
    usize high = previous_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (previous_[middle].slot < slot) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < previous_.Size() && previous_[low].slot == slot ? &previous_[low] : nullptr;
}

const RenderInstanceMatrix& RenderInstanceGroup::PreviousLocal(uint32 slot) const noexcept {
    if (previousAll_) {
        return previousLocals_[slot];
    }

    const PreviousMatrix* moved = FindPrevious(slot);
    return moved != nullptr ? moved->local : locals_[slot];
}

bool RenderInstanceGroup::IsMoving(uint32 slot) const noexcept {
    return (MovingMask(slot / InstanceChunkSlots) >> (slot % InstanceChunkSlots) & 1u) != 0;
}

void RenderInstanceGroup::BuildMoving() noexcept {
    if (!HasMoving()) {
        return;
    }

    const uint32 chunkCount = ChunkCount();
    (void)moving_.TryResize(chunkCount);
    for (uint32 chunk = 0; chunk < chunkCount; ++chunk) {
        moving_[chunk] = 0;
        if (!previousAll_) {
            continue;
        }

        const uint32 firstSlot = chunk * InstanceChunkSlots;
        uint64 moving = 0;
        for (uint64 left = occupied_[chunk]; left != 0; left &= left - 1) {
            const uint32 bit =
                static_cast<uint32>(platform::PlatformMath::CountTrailingZeros64(left));
            const uint32 slot = firstSlot + bit;
            moving |= SameMatrix(previousLocals_[slot], locals_[slot]) ? 0 : uint64{1} << bit;
        }

        moving_[chunk] = moving;
    }

    for (const PreviousMatrix& moved : previous_) {
        if (IsOccupied(moved.slot) && !SameMatrix(moved.local, locals_[moved.slot])) {
            SetBit(moving_.View(), moved.slot, true);
        }
    }
}

void RenderInstanceGroup::UpdateBounds(const RenderLocalBounds& meshBounds,
                                       const Mat4d& primitiveToWorld,
                                       WorkerScheduler* scheduler) noexcept {
    // 이동은 상자에 들지 않는다(primitive 원점 상대).
    Mat4d linear = primitiveToWorld;
    linear.At(3, 0) = 0.0;
    linear.At(3, 1) = 0.0;
    linear.At(3, 2) = 0.0;
    const bool every = !(linear == boundsLinear_) || !SameBounds(meshBounds, boundsMesh_);
    boundsLinear_ = linear;
    boundsMesh_ = meshBounds;
    usize dirty = 0;
    for (uint8& chunk : chunkDirty_) {
        chunk = every ? uint8{1} : chunk;
        dirty += chunk;
    }

    // 자리가 모두 사라진 묶음은 바뀐 chunk가 없어도 합친 상자를 다시 구한다.
    if (dirty == 0 && !boundsStale_) {
        return;
    }

    boundsStale_ = false;

    const BoxSphereBounds<double> mesh{meshBounds.center, meshBounds.extent,
                                       meshBounds.sphereRadius};
    const auto update = [this, &mesh, &linear](usize begin, usize end) noexcept {
        for (usize chunk = begin; chunk < end; ++chunk) {
            if (chunkDirty_[chunk] != 0) {
                UpdateChunk(static_cast<uint32>(chunk), mesh, linear);
                chunkDirty_[chunk] = 0;
            }
        }
    };
    if (scheduler != nullptr && dirty > BoundsBatchChunks) {
        ParallelForOptions options;
        options.minBatchSize = BoundsBatchChunks;
        // 본문은 실패하지 않고, helper를 못 얻으면 호출 스레드가 모두 한다.
        (void)ParallelFor(*scheduler, *allocator_, chunkDirty_.Size(), update, options);
    } else {
        update(0, chunkDirty_.Size());
    }

    MergeChunks();
}

void RenderInstanceGroup::UpdateChunk(uint32 chunk, const BoxSphereBounds<double>& mesh,
                                      const Mat4d& linearToWorld) noexcept {
    if (occupied_[chunk] == 0) {
        return;
    }

    BoxSum relative;
    BoxSum local;
    double largestRadius = 0.0;
    double smallestRadius = NumericLimits<double>::Max();
    const bool keepsSpheres = !spheres_.IsEmpty();
    for (uint64 left = occupied_[chunk]; left != 0; left &= left - 1) {
        const uint32 slot =
            chunk * InstanceChunkSlots + platform::PlatformMath::CountTrailingZeros64(left);
        const BoxSphereBounds<double> drawn =
            TransformBoxSphereBounds(mesh, InstanceWorldMatrix(locals_[slot], linearToWorld));
        relative.Add(drawn.origin - drawn.boxExtent, drawn.origin + drawn.boxExtent);
        largestRadius = math::Max(largestRadius, drawn.sphereRadius);
        if (keepsSpheres) {
            smallestRadius = math::Min(smallestRadius, drawn.sphereRadius);
            spheres_[slot] =
                Vec4(static_cast<float>(drawn.origin.x), static_cast<float>(drawn.origin.y),
                     static_cast<float>(drawn.origin.z), static_cast<float>(drawn.sphereRadius));
        }

        const BoxSphereBounds<double> placed =
            TransformBoxSphereBounds(mesh, InstanceLocalMatrix(locals_[slot]));
        local.Add(placed.origin - placed.boxExtent, placed.origin + placed.boxExtent);
    }

    InstanceChunk& out = chunks_[chunk];
    out.relativeMin = OutwardFloat3(relative.minimum, false);
    out.relativeMax = OutwardFloat3(relative.maximum, true);
    out.localMin = OutwardFloat3(local.minimum, false);
    out.localMax = OutwardFloat3(local.maximum, true);
    out.largestRadius = OutwardFloat(largestRadius, true);
    out.smallestRadius = keepsSpheres ? math::Max(OutwardFloat(smallestRadius, false), 0.0f) : 0.0f;
}

void RenderInstanceGroup::MergeChunks() noexcept {
    if (liveCount_ == 0) {
        relativeBounds_ = BoxSphereBounds<double>{};
        localBounds_ = RenderLocalBounds{};
        return;
    }

    BoxSum relative;
    BoxSum local;
    for (usize chunk = 0; chunk < chunks_.Size(); ++chunk) {
        if (occupied_[chunk] == 0) {
            continue;
        }

        const InstanceChunk& box = chunks_[chunk];
        relative.Add(ToGroupDouble(box.relativeMin), ToGroupDouble(box.relativeMax));
        local.Add(ToGroupDouble(box.localMin), ToGroupDouble(box.localMax));
    }

    relativeBounds_ = relative.Bounds();
    const BoxSphereBounds<double> merged = local.Bounds();
    localBounds_ = RenderLocalBounds{merged.origin, merged.boxExtent, merged.sphereRadius};
}

} // namespace rocks::render
