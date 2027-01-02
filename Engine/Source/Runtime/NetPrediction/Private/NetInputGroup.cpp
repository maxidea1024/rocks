#include <Core/Math/MathUtility.h>
#include <NetBase/NetMemory.h>
#include <NetPrediction/NetInputGroup.h>
#include <Platform/Memory.h>

namespace rocks::net {

NetInputGroup::NetInputGroup() noexcept : entries_(NetAllocator()) {
}

void NetInputGroup::SetMaxRepeat(uint32 ticks) noexcept {
    maxRepeat_ = math::Min(ticks, MostRepeat);
}

uint32 NetInputGroup::BitsOf(const Member& member) noexcept {
    return member.schema ? member.schema->MaxBits() : 0;
}

Span<uint8> NetInputGroup::Cell(Entry& entry, usize index) noexcept {
    const usize size = entry.cells.Size() / 2 * sizeof(uint64);
    return Span<uint8>(reinterpret_cast<uint8*>(entry.cells.Data()) + index * size, size);
}

Result<void> NetInputGroup::TryAdd(uint8 slot, SharedPtr<const NetInputSchema> schema) noexcept {
    if (Find(slot) != Count()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const uint32 bits = bits_ + (schema ? schema->MaxBits() : 0);
    if (Count() >= NetMaxInputMembers || bits > NetMaxInputTickBits) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Entry entry{.member = {.schema = Move(schema), .slot = slot, .edgeTick = {}},
                .cells = Array<uint64>(NetAllocator()),
                .held = Array<uint64>(NetAllocator()),
                .heldTicks = Array<NetTick>(NetAllocator()),
                .valueTick = {}};
    if (const NetInputSchema* own = entry.member.schema.Get()) {
        if (auto sized = entry.cells.TryResize(2 * own->StateSize() / sizeof(uint64)); !sized) {
            return sized;
        }

        own->SetNeutral(Cell(entry, 0));
        own->SetNeutral(Cell(entry, 1));
    } else {
        entry.member.source = NetInputSource::Received;
    }

    if (auto added = entries_.TryPushBack(Move(entry)); !added) {
        return added;
    }

    bits_ = bits;
    return Result<void>::Success();
}

bool NetInputGroup::Remove(uint8 slot) noexcept {
    const usize index = Find(slot);
    if (index == Count()) {
        return false;
    }

    bits_ -= BitsOf(At(index));
    return static_cast<bool>(entries_.TryRemoveAt(index));
}

void NetInputGroup::Clear() noexcept {
    entries_.Clear();
    bits_ = 0;
}

usize NetInputGroup::Find(uint8 slot) const noexcept {
    usize index = 0;
    while (index < Count() && At(index).slot != slot) {
        ++index;
    }

    return index;
}

Span<const uint8> NetInputGroup::StateOf(usize index) const noexcept {
    const Entry& entry = entries_[index];
    return Span<const uint8>(reinterpret_cast<const uint8*>(entry.cells.Data()),
                             entry.cells.Size() / 2 * sizeof(uint64));
}

bool NetInputGroup::ReadPiece(Entry& entry, const NetInputPieces& pieces,
                              const NetValueContext& context) noexcept {
    const auto read =
        pieces.ReadState(entry.member.slot, *entry.member.schema, Cell(entry, 1), context);
    counts_.rejected += !read && read.Error() == ErrorCode::CorruptData ? 1 : 0;
    return static_cast<bool>(read);
}

void NetInputGroup::Advance(NetTick tick, const NetInputPieces* pieces,
                            const NetValueContext& context) noexcept {
    for (Entry& entry : entries_) {
        entry.member.edgeTick = tick;
        if (!entry.member.schema) {
            continue;
        }

        const NetInputSchema& schema = *entry.member.schema;
        const Span<uint8> state = Cell(entry, 0);
        if (pieces != nullptr && ReadPiece(entry, *pieces, context)) {
            platform::MemoryCopy(state.Data(), Cell(entry, 1).Data(), state.Size());
            entry.valueTick = tick;
            entry.member.source = NetInputSource::Received;
        } else if (entry.valueTick.IsValid() && tick > entry.valueTick &&
                   tick - entry.valueTick <= int64{maxRepeat_}) {
            schema.ClearEdges(state);
            entry.member.source = NetInputSource::Repeated;
            ++counts_.repeated;
        } else {
            schema.SetNeutral(state);
            entry.valueTick = NetTick{};
            entry.member.source = NetInputSource::Neutral;
            ++counts_.neutral;
        }

        TakeHeld(entry, tick);
    }
}

void NetInputGroup::TakeHeld(Entry& entry, NetTick tick) noexcept {
    usize expired = 0;
    while (expired < entry.heldTicks.Size() &&
           tick - entry.heldTicks[expired] > int64{maxRepeat_}) {
        ++expired;
    }

    counts_.lostEdges += expired;
    const Span<uint8> state = Cell(entry, 0);
    const usize words = state.Size() / sizeof(uint64);
    usize taken = expired;
    if (expired < entry.heldTicks.Size() && !entry.member.schema->HasEdge(state)) {
        entry.member.schema->CopyEdges(
            Span<const uint8>(reinterpret_cast<const uint8*>(entry.held.Data() + expired * words),
                              state.Size()),
            state);
        entry.member.edgeTick = entry.heldTicks[expired];
        ++counts_.movedEdges;
        ++taken;
    }

    if (taken > 0) {
        // 줄이기만 하므로 실패하지 않는다.
        (void)entry.held.TryRemoveAt(0, taken * words);
        (void)entry.heldTicks.TryRemoveAt(0, taken);
    }
}

void NetInputGroup::AddLate(NetTick tick, NetTick next, const NetInputPieces& pieces,
                            const NetValueContext& context) noexcept {
    for (Entry& entry : entries_) {
        if (!entry.member.schema || !ReadPiece(entry, pieces, context)) {
            continue;
        }

        const NetInputSchema& schema = *entry.member.schema;
        const Span<uint8> late = Cell(entry, 1);
        if (schema.HasEdge(late)) {
            if (next - tick <= int64{maxRepeat_}) {
                Hold(entry, tick);
            } else {
                ++counts_.lostEdges;
            }
        }

        if (tick > entry.valueTick) {
            const Span<uint8> state = Cell(entry, 0);
            // 눌림은 다음 Advance가 뗀다.
            platform::MemoryCopy(state.Data(), late.Data(), state.Size());
            entry.valueTick = tick;
        }
    }
}

void NetInputGroup::Hold(Entry& entry, NetTick tick) noexcept {
    usize place = entry.heldTicks.Size();
    while (place > 0 && entry.heldTicks[place - 1] > tick) {
        --place;
    }

    const Span<const uint8> late = Cell(entry, 1);
    const usize words = late.Size() / sizeof(uint64);
    const usize old = entry.held.Size();
    if (!entry.heldTicks.TryEnsureCapacity(entry.heldTicks.Size() + 1) ||
        !entry.held.TryResize(old + words)) {
        // 눌림 하나를 잃는다. 패킷을 잃은 것과 같다.
        ++counts_.lostEdges;
        return;
    }

    for (usize word = old; word-- > place * words;) {
        entry.held[word + words] = entry.held[word];
    }

    platform::MemoryCopy(entry.held.Data() + place * words, late.Data(), late.Size());
    (void)entry.heldTicks.TryInsert(tick, place);
}

Result<void> NetInputGroup::Capture(usize index, NetTick tick, const void* input,
                                    const NetValueContext& context) noexcept {
    Entry& entry = entries_[index];
    ROCKS_ASSERT(entry.member.schema);
    const Span<uint8> state = Cell(entry, 0);
    entry.member.edgeTick = tick;
    if (auto done = entry.member.schema->Capture(input, state, context); !done) {
        entry.member.schema->SetNeutral(state);
        entry.member.source = NetInputSource::Neutral;
        entry.valueTick = NetTick{};
        return done;
    }

    entry.member.source = NetInputSource::Received;
    entry.valueTick = tick;
    return Result<void>::Success();
}

Result<void> NetInputGroup::Record(NetInputPieces& pieces,
                                   const NetValueContext& context) const noexcept {
    pieces.Clear();
    for (usize index = 0; index < Count(); ++index) {
        if (!At(index).schema) {
            continue;
        }

        if (auto added = pieces.TryAdd(At(index).slot, *At(index).schema, StateOf(index), context);
            !added) {
            pieces.Clear();
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::net
