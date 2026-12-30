#include <Renderer/RayOpacityCache.h>

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/RendererLog.h>
#include <Shared/RaySceneLayout.h>

#include "RayOpacityTable.h"

namespace rocks::render {

namespace {

constexpr uint64 PackedSlotOf(const SlotHandle& slot) noexcept {
    return static_cast<uint64>(slot.generation) << 32 | static_cast<uint64>(slot.index);
}

constexpr uint32 CellsPerTriangleOf(const RayOpacityKey& key, uint32 level) noexcept {
    return RayOpacityLayout{key.transmission}.CellsPerTriangle(level);
}

} // namespace

uint64 RayOpacityKeyHash::operator()(const RayOpacityKey& key) const noexcept {
    const uint64 mesh = HashCombine(MixHash(PackedSlotOf(key.mesh.slot)), key.section);
    uint64 hash = HashCombine(mesh, PackedSlotOf(key.material.slot));
    hash = HashCombine(hash, key.scene.session);
    hash = HashCombine(hash, uint64{key.scene.worldEpoch} << 32 | key.scene.index);
    hash = HashCombine(hash, key.row);
    hash = HashCombine(hash, key.transmission ? 1u : 0u);
    return HashCombine(hash, PackedSlotOf(key.view.slot));
}

RayOpacityCache::RayOpacityCache(Allocator& allocator, RayGeometryCache& geometries) noexcept
    : geometries_(&geometries), slots_(allocator), freeSlots_(allocator), slotOfKey_(allocator),
      waiting_(allocator) {
}

void RayOpacityCache::SetLimits(uint64 bytes, uint32 evaluationsPerFrame) noexcept {
    evaluationLimit_ = evaluationsPerFrame;
    const uint64 words = bytes / sizeof(uint32);
    if (words == limitWords_) {
        return;
    }

    limitWords_ = words;
    ++releases_;
    if (usedWords_ > limitWords_) {
        Clear();
    }
}

void RayOpacityCache::BeginRequests(uint64 frame) noexcept {
    ++request_;
    waiting_.Clear();
    waitingNext_ = 0;
    staleSweep_.visited = 0;
    readySweep_.visited = 0;
    if (frame_ == frame) {
        return;
    }

    frame_ = frame;
    evaluated_ = 0;
    for (uint32 slot = 0; slot < SlotCount(); ++slot) {
        if (slots_[slot].serial != 0 &&
            frame > slots_[slot].requestedFrame + RayOpacityKeepFrames) {
            Release(slot);
        }
    }
}

Result<void> RayOpacityCache::Request(RayOpacityRef& ref, const RayOpacityKey& key,
                                      const RayOpacityRequest& request) noexcept {
    if (!Holds(ref) || slots_[ref.slot].key != key) {
        ref = RayOpacityRef{};
        const uint32* const found = slotOfKey_.Find(key);
        auto slot = found != nullptr ? Result<uint32>::Success(*found)
                                     : Acquire(key, request.triangleCount);
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        ref = RayOpacityRef{slot.Value(), slots_[slot.Value()].serial};
    }

    RayOpacitySlot& slot = slots_[ref.slot];
    if (slot.triangleCount != request.triangleCount) {
        // 지형의 LOD가 바뀌었다.
        FreeWords(slot);
        slot.triangleCount = request.triangleCount;
        slot.level = 0;
        slot.deniedRelease = 0;
        slot.nextTriangle = 0;
        slot.evaluatedFrame = NumericLimits<uint64>::Max();
        slot.ready = false;
    }

    if (slot.stamp != request.stamp) {
        RestartRefresh(slot);
        slot.stamp = request.stamp;
    }

    if (slot.level == 0 && slot.deniedRelease != releases_) {
        if (auto taken = TakeWords(slot); !taken) {
            return taken;
        }
    }

    slot.requestedFrame = frame_;
    slot.gpuRow = request.gpuRow;
    slot.terrain = request.terrain;
    if (slot.request != request_) {
        slot.request = request_;
        if (slot.level != 0 && !slot.ready) {
            // 자리는 Acquire가 칸 수만큼 잡았다.
            (void)waiting_.TryPushBack(ref.slot);
        }
    }

    return Result<void>::Success();
}

// 내용이 바뀌기 전에 부른다. 순환하며 다시 구하던 것은 옛 내용이므로 처음부터 구한다. 낡은 것을
// 구하는 중이면 끝까지 구한다.
void RayOpacityCache::RestartRefresh(RayOpacitySlot& slot) noexcept {
    if (slot.ready && !slot.IsStale()) {
        slot.nextTriangle = 0;
    }
}

void RayOpacityCache::SetTextures(RayOpacitySlot& slot, uint64 contents) noexcept {
    if (slot.textures != contents) {
        RestartRefresh(slot);
        slot.textures = contents;
    }
}

bool RayOpacityCache::Holds(const RayOpacityRef& ref) const noexcept {
    return ref.slot < slots_.Size() && ref.serial != 0 && slots_[ref.slot].serial == ref.serial;
}

Result<uint32> RayOpacityCache::Acquire(const RayOpacityKey& key, uint32 triangleCount) noexcept {
    using Out = Result<uint32>;
    // 놓을 때와 목록에 넣을 때 할당하지 않도록 칸을 늘리면서 자리를 잡는다.
    if (freeSlots_.IsEmpty()) {
        const uint32 added = SlotCount();
        if (auto reserved = freeSlots_.TryEnsureCapacity(usize{added} + 1); !reserved) {
            return Out::Failure(reserved.Error());
        }

        if (auto reserved = waiting_.TryEnsureCapacity(usize{added} + 1); !reserved) {
            return Out::Failure(reserved.Error());
        }

        if (auto pushed = slots_.TryPushBack(RayOpacitySlot{}); !pushed) {
            return Out::Failure(pushed.Error());
        }

        (void)freeSlots_.TryPushBack(added);
    }

    const uint32 number = freeSlots_.Last();
    if (auto inserted = slotOfKey_.Insert(key, number); !inserted) {
        return Out::Failure(inserted.Error());
    }

    (void)freeSlots_.TryResize(freeSlots_.Size() - 1);
    RayOpacitySlot& slot = slots_[number];
    slot = RayOpacitySlot{};
    slot.key = key;
    slot.serial = nextSerial_++;
    slot.triangleCount = triangleCount;
    return Out::Success(number);
}

// 상한 안에 드는 가장 큰 level의 자리를 잡는다. 없으면 level은 0이다.
Result<void> RayOpacityCache::TakeWords(RayOpacitySlot& slot) noexcept {
    slot.deniedRelease = releases_;
    const RayOpacityLayout layout{slot.key.transmission};
    for (uint32 level = layout.LevelFor(slot.triangleCount); level >= layout.MinLevel(); --level) {
        // 첫 word를 짝수로 맞출 하나를 더 잡는다.
        const uint64 count = uint64{slot.triangleCount} * layout.WordsPerTriangle(level) + 1u;
        if (usedWords_ + count > limitWords_ || count > MaxRayTriangles) {
            continue;
        }

        auto first = geometries_->AllocateWords(static_cast<uint32>(count));
        if (first) {
            slot.words = ElementRange{first.Value(), static_cast<uint32>(count)};
            slot.firstWord = first.Value() + first.Value() % RayOpacityWordStep;
            slot.level = level;
            usedWords_ += count;
            return Result<void>::Success();
        }

        if (first.Error() != ErrorCode::CapacityExceeded) {
            // 다음 요청이 다시 해 본다.
            slot.deniedRelease = 0;
            return Result<void>::Failure(first.Error());
        }
    }

    if (!fullReported_) {
        fullReported_ = true;
        Log::Warning(LogRenderer,
                     "The opacity tables of the ray scene are full; beyond that, rays see masked "
                     "surfaces without holes and translucent surfaces cast no shadows (reported "
                     "once). Raise render.ray_scene.opacity.memory_megabytes");
    }

    return Result<void>::Success();
}

bool RayOpacityCache::NextJob(uint32 wordCapacity, RayOpacityJob& out) noexcept {
    while (waitingNext_ < waiting_.Size()) {
        const uint32 slot = waiting_[waitingNext_++];
        if (!slots_[slot].ready && Offer(slot, wordCapacity, out)) {
            return true;
        }
    }

    for (Sweep* const sweep : {&staleSweep_, &readySweep_}) {
        const SweepStep step = Advance(*sweep, sweep == &staleSweep_, wordCapacity, out);
        if (step != SweepStep::Finished) {
            return step == SweepStep::Found;
        }
    }

    return false;
}

// 다 구한 테이블(staleOnly면 낡은 것만) 가운데 이번 프레임에 아직 구하지 않은 다음 것이다.
RayOpacityCache::SweepStep RayOpacityCache::Advance(Sweep& sweep, bool staleOnly,
                                                    uint32 wordCapacity,
                                                    RayOpacityJob& out) noexcept {
    while (sweep.visited < SlotCount()) {
        const uint32 slot = sweep.cursor < SlotCount() ? sweep.cursor : 0;
        const RayOpacitySlot& table = slots_[slot];
        if (table.ready && table.evaluatedFrame == frame_ && table.nextTriangle != 0) {
            // 이번 프레임의 몫을 다 쓴 테이블이다. 다음 프레임이 남은 구간부터 잇는다.
            return SweepStep::OutOfBudget;
        }

        const bool wanted =
            table.ready && table.evaluatedFrame != frame_ && (!staleOnly || table.IsStale());
        if (wanted && evaluated_ != 0 &&
            evaluated_ + CellsPerTriangleOf(table.key, table.level) > evaluationLimit_) {
            // 몫이 모자란 테이블을 넘기지 않는다. 다음 프레임이 여기서 시작한다.
            return SweepStep::OutOfBudget;
        }

        ++sweep.visited;
        sweep.cursor = slot + 1;
        if (wanted && Offer(slot, wordCapacity, out)) {
            return SweepStep::Found;
        }
    }

    return SweepStep::Finished;
}

bool RayOpacityCache::Offer(uint32 slot, uint32 wordCapacity, RayOpacityJob& out) const noexcept {
    const RayOpacitySlot& table = slots_[slot];
    if (table.serial == 0 || table.request != request_ || table.level == 0 ||
        uint64{table.words.first} + table.words.count > wordCapacity) {
        return false;
    }

    const uint64 left = evaluationLimit_ > evaluated_ ? evaluationLimit_ - evaluated_ : 0u;
    uint64 room = left / CellsPerTriangleOf(table.key, table.level);
    if (evaluated_ == 0) {
        room = math::Max(room, uint64{1});
    }

    if (room == 0) {
        return false;
    }

    out = RayOpacityJob{};
    out.slot = slot;
    out.key = table.key;
    out.gpuRow = table.gpuRow;
    out.terrain = table.terrain;
    out.level = table.level;
    out.firstTriangle = table.nextTriangle;
    out.triangleCount =
        static_cast<uint32>(math::Min(room, uint64{table.triangleCount - table.nextTriangle}));
    out.firstWord =
        table.firstWord +
        table.nextTriangle * RayOpacityLayout{table.key.transmission}.WordsPerTriangle(table.level);
    return true;
}

void RayOpacityCache::Accept(const RayOpacityJob& job) noexcept {
    RayOpacitySlot& table = slots_[job.slot];
    table.isUnevaluable = false;
    evaluated_ += uint64{job.triangleCount} * CellsPerTriangleOf(job.key, job.level);
    table.evaluatedFrame = frame_;
    if (job.firstTriangle == 0) {
        table.passStamp = table.stamp;
        table.passTextures = table.textures;
    }

    // 남은 구간이 있으면 다음 프레임에 여기서 잇는다.
    Sweep& sweep = table.IsStale() ? staleSweep_ : readySweep_;
    table.nextTriangle += job.triangleCount;
    if (table.nextTriangle == table.triangleCount) {
        table.nextTriangle = 0;
        table.readyStamp = table.passStamp;
        if (table.readyTextures != table.passTextures) {
            table.readyTextures = table.passTextures;
            table.texturesSerial = ++texturesSerial_;
        }

        table.ready = true;
    } else if (table.ready) {
        sweep.cursor = job.slot;
    }
}

void RayOpacityCache::Decline(const RayOpacityJob& job, bool isImpossible) noexcept {
    slots_[job.slot].isUnevaluable = isImpossible;
}

bool RayOpacityCache::IsSettled(const RayOpacityRef& ref) const noexcept {
    if (!Holds(ref)) {
        return false;
    }

    const RayOpacitySlot& table = slots_[ref.slot];
    return table.ready || table.level == 0 || table.isUnevaluable;
}

bool RayOpacityCache::HasUnfinishedTables(uint32 wordLimit) const noexcept {
    for (const RayOpacitySlot& table : slots_) {
        if (table.serial != 0 && table.request == request_ && table.level != 0 && !table.ready &&
            !table.isUnevaluable && uint64{table.words.first} + table.words.count <= wordLimit) {
            return true;
        }
    }

    return false;
}

void RayOpacityCache::ResetBuilds() noexcept {
    waiting_.Clear();
    waitingNext_ = 0;
    for (uint32 slot = 0; slot < SlotCount(); ++slot) {
        RayOpacitySlot& table = slots_[slot];
        table.ready = false;
        table.nextTriangle = 0;
        if (table.serial != 0 && table.request == request_ && table.level != 0) {
            (void)waiting_.TryPushBack(slot);
        }
    }
}

void RayOpacityCache::RemoveMesh(RenderMeshId id) noexcept {
    for (uint32 slot = 0; slot < SlotCount(); ++slot) {
        if (slots_[slot].serial != 0 && slots_[slot].key.mesh == id) {
            Release(slot);
        }
    }
}

void RayOpacityCache::Clear() noexcept {
    for (uint32 slot = 0; slot < SlotCount(); ++slot) {
        if (slots_[slot].serial != 0) {
            Release(slot);
        }
    }

    waiting_.Clear();
    waitingNext_ = 0;
}

uint32 RayOpacityCache::PlaceOf(const RayOpacityRef& ref) const noexcept {
    const RayOpacitySlot* const table = FindReady(ref);
    return table != nullptr ? EncodeRayOpacityPlace(table->firstWord, table->level) : 0;
}

const RayOpacitySlot* RayOpacityCache::FindReady(const RayOpacityRef& ref) const noexcept {
    return Holds(ref) && slots_[ref.slot].ready ? &slots_[ref.slot] : nullptr;
}

uint32 RayOpacityCache::TableCount() const noexcept {
    uint32 count = 0;
    for (const RayOpacitySlot& slot : slots_) {
        count += slot.level != 0 ? 1u : 0u;
    }

    return count;
}

uint32 RayOpacityCache::WaitingCount() const noexcept {
    uint32 count = 0;
    for (const RayOpacitySlot& slot : slots_) {
        count += slot.level != 0 && !slot.ready ? 1u : 0u;
    }

    return count;
}

void RayOpacityCache::FreeWords(RayOpacitySlot& slot) noexcept {
    if (slot.words.count != 0) {
        geometries_->FreeWords(slot.words);
        usedWords_ -= slot.words.count;
        slot.words = ElementRange{};
        ++releases_;
    }
}

// 목록에 남은 번호는 요청 번호가 달라 NextJob이 건너뛴다.
void RayOpacityCache::Release(uint32 slot) noexcept {
    RayOpacitySlot& table = slots_[slot];
    (void)slotOfKey_.Erase(table.key);
    FreeWords(table);
    table = RayOpacitySlot{};
    (void)freeSlots_.TryPushBack(slot);
}

} // namespace rocks::render
