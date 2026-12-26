#include <Renderer/RayOpacityCache.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/RayGeometryCache.h>
#include <Renderer/RayOpacityTable.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

namespace {

constexpr uint64 PackedSlotOf(const SlotHandle& slot) noexcept {
    return static_cast<uint64>(slot.generation) << 32 | static_cast<uint64>(slot.index);
}

} // namespace

uint64 RayOpacityKeyHash::operator()(const RayOpacityKey& key) const noexcept {
    const uint64 mesh = HashCombine(MixHash(PackedSlotOf(key.mesh.slot)), key.section);
    return HashCombine(mesh, PackedSlotOf(key.material.slot));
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
    visited_ = 0;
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
                                      uint32 triangleCount, uint32 gpuRow) noexcept {
    if (!Holds(ref) || slots_[ref.slot].key != key) {
        ref = RayOpacityRef{};
        const uint32* const found = slotOfKey_.Find(key);
        auto slot =
            found != nullptr ? Result<uint32>::Success(*found) : Acquire(key, triangleCount);
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        ref = RayOpacityRef{slot.Value(), slots_[slot.Value()].serial};
    }

    RayOpacitySlot& slot = slots_[ref.slot];
    if (slot.level == 0 && slot.deniedRelease != releases_) {
        if (auto taken = TakeWords(slot); !taken) {
            return taken;
        }
    }

    slot.requestedFrame = frame_;
    slot.gpuRow = gpuRow;
    if (slot.request != request_) {
        slot.request = request_;
        if (slot.level != 0 && !slot.ready) {
            // 자리는 Acquire가 칸 수만큼 잡았다.
            (void)waiting_.TryPushBack(ref.slot);
        }
    }

    return Result<void>::Success();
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
    for (uint32 level = RayOpacityLevelFor(slot.triangleCount); level >= RayOpacityMinLevel;
         --level) {
        // 첫 word를 짝수로 맞출 하나를 더 잡는다.
        const uint64 count = uint64{slot.triangleCount} * RayOpacityWordsPerTriangle(level) + 1u;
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
                     "The opacity tables of the ray scene are full; rays see masked surfaces "
                     "beyond that without holes (reported once). Raise "
                     "render.ray_scene.opacity.memory_megabytes");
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

    while (visited_ < SlotCount()) {
        const uint32 slot = cursor_ < SlotCount() ? cursor_ : 0;
        const RayOpacitySlot& table = slots_[slot];
        if (table.ready && table.evaluatedFrame != frame_ &&
            evaluated_ + RayOpacityMicroTriangles(table.level) > evaluationLimit_ &&
            evaluated_ != 0) {
            // 몫이 모자란 테이블을 넘기지 않는다. 다음 프레임이 여기서 시작한다.
            return false;
        }

        ++visited_;
        cursor_ = slot + 1;
        if (table.ready && table.evaluatedFrame != frame_ && Offer(slot, wordCapacity, out)) {
            return true;
        }
    }

    return false;
}

bool RayOpacityCache::Offer(uint32 slot, uint32 wordCapacity, RayOpacityJob& out) const noexcept {
    const RayOpacitySlot& table = slots_[slot];
    if (table.serial == 0 || table.request != request_ || table.level == 0 ||
        uint64{table.words.first} + table.words.count > wordCapacity) {
        return false;
    }

    const uint64 left = evaluationLimit_ > evaluated_ ? evaluationLimit_ - evaluated_ : 0u;
    uint64 room = left / RayOpacityMicroTriangles(table.level);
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
    out.level = table.level;
    out.firstTriangle = table.nextTriangle;
    out.triangleCount =
        static_cast<uint32>(math::Min(room, uint64{table.triangleCount - table.nextTriangle}));
    out.firstWord = table.firstWord + table.nextTriangle * RayOpacityWordsPerTriangle(table.level);
    return true;
}

void RayOpacityCache::Accept(const RayOpacityJob& job) noexcept {
    RayOpacitySlot& table = slots_[job.slot];
    evaluated_ += uint64{job.triangleCount} * RayOpacityMicroTriangles(job.level);
    table.evaluatedFrame = frame_;
    table.nextTriangle += job.triangleCount;
    if (table.nextTriangle == table.triangleCount) {
        table.nextTriangle = 0;
        table.ready = true;
    } else if (table.ready) {
        // 남은 구간을 다음 프레임에 잇는다.
        cursor_ = job.slot;
    }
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
    if (!Holds(ref) || !slots_[ref.slot].ready) {
        return 0;
    }

    return EncodeRayOpacityPlace(slots_[ref.slot].firstWord, slots_[ref.slot].level);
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

// 목록에 남은 번호는 요청 번호가 달라 NextJob이 건너뛴다.
void RayOpacityCache::Release(uint32 slot) noexcept {
    RayOpacitySlot& table = slots_[slot];
    (void)slotOfKey_.Erase(table.key);
    if (table.words.count != 0) {
        geometries_->FreeWords(table.words);
        usedWords_ -= table.words.count;
        ++releases_;
    }

    table = RayOpacitySlot{};
    (void)freeSlots_.TryPushBack(slot);
}

} // namespace rocks::render
