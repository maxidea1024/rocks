#include <Core/Assert.h>
#include <RenderBase/LcgFractionStream.h>
#include <RenderData/RenderInstanceSlotFlag.h>
#include <WorldIntegration/Components/InstancedRenderChanges.h>

#include "InstancedRenderPayload.h"

// 렌더러에 보낼 인스턴스 변경을 모은다(Docs/Design/EngineRuntime 43.12절, 렌더러 55.2절).
namespace rocks {

namespace {

// 자리에 적는 비트다.
constexpr uint8 MarkTransform = 1u << 0;
constexpr uint8 MarkRandom = 1u << 1;
constexpr uint8 MarkCustom = 1u << 2;
constexpr uint8 MarkEmptied = 1u << 3;
constexpr uint8 MarkReset = 1u << 4;
constexpr uint8 MarkTeleport = 1u << 5;
// touched_에 들어 있다.
constexpr uint8 MarkListed = 1u << 6;
constexpr uint8 KeepAll = 0xffu;

constexpr uint32 OccupancyBits = 64;

uint8 SlotFlagsOf(uint8 mark) noexcept {
    uint8 flags = 0;
    flags |= (mark & MarkReset) != 0 ? render::RenderInstanceSlotReset : 0;
    flags |= (mark & MarkTeleport) != 0 ? render::RenderInstanceSlotTeleport : 0;
    return flags;
}

// 확보한 용량 안의 변경은 실패하지 않는다.
void RequireChangeCapacity(const Result<void>& result) noexcept {
    ROCKS_ASSERT(result.IsOk());
}

} // namespace

InstancedRenderChanges::InstancedRenderChanges(Allocator& allocator) noexcept
    : marks_(allocator), touched_(allocator) {
}

void InstancedRenderChanges::Start(uint32 slotCount) noexcept {
    // 워커가 만든 배열은 등록 전에 넣은 인스턴스의 것이라 그대로 쓴다.
    const SharedPtr<const render::RenderInstancePayload> prepared = prepared_;
    tracking_ = true;
    NoteRebuilt(slotCount);
    prepared_ = prepared;
}

void InstancedRenderChanges::Stop() noexcept {
    ClearPending();
    tracking_ = false;
    marks_ = Array<uint8>(marks_.GetAllocator());
    touched_ = Array<uint32>(touched_.GetAllocator());
}

Result<void> InstancedRenderChanges::TryReserve(uint32 slotCount) noexcept {
    const usize slots = static_cast<usize>(slotCount);
    if (!tracking_ || slots <= marks_.Size()) {
        return Result<void>::Success();
    }

    // 목록 용량이 먼저다: marks_의 길이만큼은 늘 적을 수 있어야 한다.
    if (auto reserved = touched_.TryEnsureCapacity(slots); !reserved) {
        return reserved;
    }

    if (auto reserved = marks_.TryEnsureCapacity(slots); !reserved) {
        return reserved;
    }

    return marks_.TryResize(slots);
}

void InstancedRenderChanges::Changed() noexcept {
    ++serial_;
    prepared_ = SharedPtr<const render::RenderInstancePayload>();
}

void InstancedRenderChanges::Touch(uint32 slot, uint8 add, uint8 keep) noexcept {
    Changed();
    if (!tracking_ || rebuilt_) {
        // 모두 새 자리로 보낼 것이라 자리마다 적을 것이 없다.
        return;
    }

    if (static_cast<usize>(slot) >= marks_.Size()) {
        // 다시 만들 때 배열을 잡지 못했다. 표시를 둘 곳이 없으므로 모두 새 자리로 보낸다.
        rebuilt_ = true;
        all_ = true;
        return;
    }

    uint8& mark = marks_[slot];
    if ((mark & MarkListed) == 0) {
        RequireChangeCapacity(touched_.TryPushBack(slot));
    }

    mark = static_cast<uint8>((mark & keep) | add | MarkListed);
}

void InstancedRenderChanges::NoteAdded(uint32 slot, int32 index) noexcept {
    // 같은 프레임에 비운 자리일 수 있다. 앞에 적은 것은 옛 인스턴스의 것이라 버린다.
    Touch(slot, MarkTransform | MarkCustom | MarkReset, 0);
    randomFrom_ = index < randomFrom_ ? index : randomFrom_;
}

void InstancedRenderChanges::NoteRemoved(uint32 slot, int32 shiftedFrom) noexcept {
    Touch(slot, MarkEmptied, 0);
    randomFrom_ = shiftedFrom < randomFrom_ ? shiftedFrom : randomFrom_;
}

void InstancedRenderChanges::NoteRenumbered(uint32 slot) noexcept {
    Touch(slot, MarkRandom, KeepAll);
}

void InstancedRenderChanges::NoteTransform(uint32 slot, bool teleport) noexcept {
    // 앞에 적은 표시는 남는다: 받아들여지기 전의 보통 이동이 teleport를 덮지 않는다.
    Touch(slot, static_cast<uint8>(MarkTransform | (teleport ? MarkTeleport : 0)), KeepAll);
}

void InstancedRenderChanges::NoteCustomData(uint32 slot) noexcept {
    Touch(slot, MarkCustom, KeepAll);
}

void InstancedRenderChanges::NoteValues() noexcept {
    // 인스턴스는 그대로라 미리 만든 배열을 버리지 않는다.
    ++serial_;
    values_ = tracking_;
}

void InstancedRenderChanges::NoteRandomSeed() noexcept {
    Changed();
    randomFrom_ = 0;
}

void InstancedRenderChanges::NoteLayout() noexcept {
    Changed();
    all_ = true;
}

void InstancedRenderChanges::NoteRebuilt(uint32 slotCount) noexcept {
    Changed();
    if (!tracking_) {
        return;
    }

    ClearPending();
    all_ = true;
    rebuilt_ = true;
    // 실패하면 다음 변경이 모두 다시 보낸다(Touch).
    (void)TryReserve(slotCount);
}

void InstancedRenderChanges::SetPrepared(
    const SharedPtr<const render::RenderInstancePayload>& payload, int32 randomSeed) noexcept {
    prepared_ = payload;
    preparedSeed_ = randomSeed;
}

bool InstancedRenderChanges::HasChanges() const noexcept {
    return tracking_ && (all_ || values_ || !touched_.IsEmpty() || randomFrom_ != NoIndex);
}

void InstancedRenderChanges::ClearPending() noexcept {
    for (const uint32 slot : touched_) {
        marks_[slot] = 0;
    }

    touched_.Clear();
    all_ = false;
    rebuilt_ = false;
    values_ = false;
    randomFrom_ = NoIndex;
}

Result<bool> InstancedRenderChanges::Build(FrameArena& arena, const InstancedRenderSource& source,
                                           render::RenderInstanceGroupUpdate& out) noexcept {
    // 실패한 Build 뒤의 Commit이 앞의 것으로 보고 지우지 않게 한다.
    builtSerial_ = NotBuilt;
    out = render::RenderInstanceGroupUpdate{};
    if (!HasChanges()) {
        return Result<bool>::Success(false);
    }

    const uint32 slotCount = source.ids.SlotCount();
    // 앞에서 잡지 못한 배열을 다시 잡아 본다. 또 실패해도 이번에 보낼 것은 바뀌지 않는다.
    (void)TryReserve(slotCount);
    if (source.randomSeed != sentSeed_) {
        randomFrom_ = 0;
    }

    ROCKS_ASSERT(static_cast<usize>(source.ids.Count()) == source.instances.Size());
    ROCKS_ASSERT(source.customData.Size() ==
                 source.instances.Size() * static_cast<usize>(source.values.customDataCount));
    ROCKS_ASSERT(source.randoms.IsEmpty() || source.randoms.Size() == source.instances.Size());
    out.values = source.values;
    out.values.slotCount = slotCount;

    usize moved = 0;
    for (const uint32 slot : touched_) {
        moved += (marks_[slot] & MarkTransform) != 0 ? 1u : 0u;
    }

    const bool mostMoved = slotCount >= MinPayloadSlots && moved * 2 > slotCount;
    auto built = all_ || mostMoved ? BuildAll(source, out) : BuildLists(arena, source, out);
    if (!built) {
        return Result<bool>::Failure(built.Error());
    }

    builtSerial_ = serial_;
    builtSeed_ = source.randomSeed;
    return Result<bool>::Success(true);
}

void InstancedRenderChanges::Commit(bool accepted) noexcept {
    const bool sent = accepted && builtSerial_ == serial_;
    builtSerial_ = NotBuilt;
    if (!sent) {
        return;
    }

    ClearPending();
    sentSeed_ = builtSeed_;
    prepared_ = SharedPtr<const render::RenderInstancePayload>();
}

Result<void>
InstancedRenderChanges::BuildLists(FrameArena& arena, const InstancedRenderSource& source,
                                   render::RenderInstanceGroupUpdate& out) const noexcept {
    const int32 count = source.ids.Count();
    const usize floats = static_cast<usize>(source.values.customDataCount);
    usize transforms = 0;
    usize customs = 0;
    usize emptied = 0;
    usize randoms = randomFrom_ < count ? static_cast<usize>(count - randomFrom_) : 0u;
    for (const uint32 slot : touched_) {
        const uint8 mark = marks_[slot];
        transforms += (mark & MarkTransform) != 0 ? 1u : 0u;
        customs += (mark & MarkCustom) != 0 && floats > 0 ? 1u : 0u;
        emptied += (mark & MarkEmptied) != 0 ? 1u : 0u;
        // randomFrom_부터는 위에서 셌다.
        randoms += (mark & MarkRandom) != 0 && source.ids.IndexOfSlot(slot) < randomFrom_ ? 1u : 0u;
    }

    auto transformSlots = arena.TryNewArray<uint32>(transforms);
    auto matrices = arena.TryNewArray<render::RenderInstanceMatrix>(transforms);
    auto flags = arena.TryNewArray<uint8>(transforms);
    auto generations = arena.TryNewArray<uint32>(transforms);
    auto randomSlots = arena.TryNewArray<uint32>(randoms);
    auto randomValues = arena.TryNewArray<float>(randoms);
    auto customSlots = arena.TryNewArray<uint32>(customs);
    auto customValues = arena.TryNewArray<float>(customs * floats);
    auto emptiedSlots = arena.TryNewArray<uint32>(emptied);
    if (!transformSlots || !matrices || !flags || !generations || !randomSlots || !randomValues ||
        !customSlots || !customValues || !emptiedSlots) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    usize transformAt = 0;
    usize customAt = 0;
    usize emptiedAt = 0;
    usize randomAt = 0;
    for (const uint32 slot : touched_) {
        const uint8 mark = marks_[slot];
        if ((mark & MarkEmptied) != 0) {
            emptiedSlots.Value()[emptiedAt] = slot;
            ++emptiedAt;
            continue;
        }

        const int32 index = source.ids.IndexOfSlot(slot);
        const usize instance = static_cast<usize>(index);
        if ((mark & MarkTransform) != 0) {
            transformSlots.Value()[transformAt] = slot;
            matrices.Value()[transformAt] =
                instanced_render::ToMatrix(source.instances[instance].transform);
            flags.Value()[transformAt] = SlotFlagsOf(mark);
            generations.Value()[transformAt] = source.ids.IdAt(index).generation;
            ++transformAt;
        }

        if ((mark & MarkCustom) != 0 && floats > 0) {
            customSlots.Value()[customAt] = slot;
            for (usize value = 0; value < floats; ++value) {
                customValues.Value()[customAt * floats + value] =
                    source.customData[instance * floats + value];
            }

            ++customAt;
        }

        if ((mark & MarkRandom) != 0 && index < randomFrom_) {
            randomSlots.Value()[randomAt] = slot;
            randomValues.Value()[randomAt] =
                source.randoms.IsEmpty()
                    ? instanced_render::RandomAt(source.randomSeed, static_cast<uint32>(index))
                    : source.randoms[instance];
            ++randomAt;
        }
    }

    if (randomAt < randoms) {
        const Span<float> tail = randomValues.Value().Slice(randomAt, randoms - randomAt);
        if (source.randoms.IsEmpty()) {
            instanced_render::FillRandoms(source.randomSeed, static_cast<uint32>(randomFrom_),
                                          tail);
        } else {
            for (usize at = 0; at < tail.Size(); ++at) {
                tail[at] = source.randoms[static_cast<usize>(randomFrom_) + at];
            }
        }

        for (int32 index = randomFrom_; index < count; ++index) {
            randomSlots.Value()[randomAt] = source.ids.IdAt(index).slot;
            ++randomAt;
        }
    }

    out.transformSlots = transformSlots.Value();
    out.transforms = matrices.Value();
    out.transformFlags = flags.Value();
    out.generations = generations.Value();
    out.randomSlots = randomSlots.Value();
    out.randoms = randomValues.Value();
    out.customSlots = customSlots.Value();
    out.customData = customValues.Value();
    out.emptied = emptiedSlots.Value();
    return Result<void>::Success();
}

Result<void>
InstancedRenderChanges::BuildAll(const InstancedRenderSource& source,
                                 render::RenderInstanceGroupUpdate& out) const noexcept {
    const usize count = source.instances.Size();
    const usize slots = static_cast<usize>(source.ids.SlotCount());
    const usize floats = static_cast<usize>(source.values.customDataCount);
    out.allFlags = rebuilt_ ? static_cast<uint8>(render::RenderInstanceSlotReset) : uint8{0};
    out.allGeneration = count > 0 ? source.ids.IdAt(0).generation : 0u;
    // 다시 만든 뒤 바뀐 것이 없으면 워커가 만든 배열이 지금 값과 같다. 그때 자리는 번호와 같다.
    const bool sameRandoms = !source.randoms.IsEmpty() || preparedSeed_ == source.randomSeed;
    if (prepared_ && rebuilt_ && sameRandoms && prepared_->transforms.Size() == slots &&
        prepared_->customData.Size() == slots * floats) {
        out.all = prepared_;
        return Result<void>::Success();
    }

    auto made = SharedPtr<render::RenderInstancePayload>::TryMake(marks_.GetAllocator(),
                                                                  marks_.GetAllocator());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    render::RenderInstancePayload& payload = *made.Value();
    // 한 번도 지우지 않았으면 자리가 번호와 같다: 빈 자리가 없고 세대도 모두 같다.
    const bool dense = !source.ids.HasArrays();
    const bool flagged = !rebuilt_ && !touched_.IsEmpty();
    if (auto sized = payload.transforms.TryResize(slots); !sized) {
        return sized;
    }

    if (auto sized = payload.randoms.TryResize(slots); !sized) {
        return sized;
    }

    if (auto sized = payload.customData.TryResize(slots * floats); !sized) {
        return sized;
    }

    if (!dense) {
        if (auto sized = payload.occupied.TryResize((slots + OccupancyBits - 1) / OccupancyBits);
            !sized) {
            return sized;
        }

        if (auto sized = payload.generations.TryResize(slots); !sized) {
            return sized;
        }
    }

    if (flagged) {
        if (auto sized = payload.flags.TryResize(slots); !sized) {
            return sized;
        }

        for (const uint32 slot : touched_) {
            payload.flags[slot] = SlotFlagsOf(marks_[slot]);
        }
    }

    render::LcgFractionStream random(static_cast<uint32>(source.randomSeed));
    for (usize index = 0; index < count; ++index) {
        const PrimitiveInstanceId id = source.ids.IdAt(static_cast<int32>(index));
        const usize slot = static_cast<usize>(id.slot);
        payload.transforms[slot] = instanced_render::ToMatrix(source.instances[index].transform);
        payload.randoms[slot] =
            source.randoms.IsEmpty() ? random.NextFraction() : source.randoms[index];
        for (usize value = 0; value < floats; ++value) {
            payload.customData[slot * floats + value] = source.customData[index * floats + value];
        }

        if (!dense) {
            payload.occupied[slot / OccupancyBits] |= uint64{1} << (slot % OccupancyBits);
            payload.generations[slot] = id.generation;
        }
    }

    out.all = Move(made.Value());
    return Result<void>::Success();
}

} // namespace rocks
