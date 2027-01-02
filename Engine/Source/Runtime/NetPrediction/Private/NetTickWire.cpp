#include "NetTickWire.h"

#include <Core/Math/MathUtility.h>
#include <Core/Time/GameClock.h>
#include <NetReplication/NetReferenceCodec.h>
#include <NetReplication/NetReplicationMessages.h>

namespace rocks::net {
namespace {

constexpr uint32 TickCountBits = 4;
// 구성의 번호와 자리 번호의 폭이다.
constexpr uint32 ControlBits = 8;
constexpr uint32 LayoutCountBits = 5;
constexpr uint32 InputTypeBits = 16;
constexpr uint32 MarginBits = 12;
constexpr double MarginUnits = 16.0;
constexpr int32 MarginZero = 1 << (MarginBits - 1);
constexpr double MaxTickNs = 3.6e12;

static_assert(NetMaxInputTicks == 1U << TickCountBits);
static_assert(NetMaxInputMembers < 1U << LayoutCountBits);

NetTick ReadTick(NetBitReader& reader) noexcept {
    return NetTick::FromWire(static_cast<uint32>(reader.ReadBits(NetSequenceWireBits)));
}

bool EndsHere(NetBitReader& reader) noexcept {
    reader.AlignToByte();
    return !reader.HasFailed() && reader.RemainingBits() == 0;
}

} // namespace

uint64 ScaleTickNs(uint64 tickNs, float scale) noexcept {
    return static_cast<uint64>(
        math::Min(static_cast<double>(tickNs) / static_cast<double>(scale), MaxTickNs));
}

uint32 CountInputTicksThatFit(NetTick first, uint64 wanted, const NetInputHistory* history,
                              usize remainingBits) noexcept {
    const NetInputPieces none;
    const auto most = static_cast<uint32>(math::Min(wanted, uint64{NetMaxInputTicks}));
    usize bits = NetWorldEpochBits + NetSequenceWireBits + TickCountBits;
    for (uint32 count = 0; count < most; ++count) {
        const NetInputPieces* pieces = history != nullptr ? history->Find(first + count) : nullptr;
        bits += (pieces != nullptr ? *pieces : none).BitCount();
        if (bits > remainingBits) {
            return count;
        }
    }

    return most;
}

uint32 WriteInputFrame(NetBitWriter& writer, const NetInputFrame& frame,
                       const NetInputHistory* history) noexcept {
    writer.WriteBits(frame.worldEpoch & NetWorldEpochMask, NetWorldEpochBits);
    writer.WriteBits(frame.newest.ToWire(), NetSequenceWireBits);
    const usize countPosition = writer.BitPosition();
    writer.WriteBits(frame.count - 1, TickCountBits);
    const NetInputPieces none;
    uint32 written = 0;
    while (written < frame.count && !writer.HasOverflowed()) {
        const NetInputPieces* pieces =
            history != nullptr ? history->Find(NetTick(frame.newest.value - written)) : nullptr;
        const NetBitMark mark = writer.Mark();
        (pieces != nullptr ? *pieces : none).Write(writer);
        if (writer.HasOverflowed() && written > 0) {
            writer.RollBack(mark);
            break;
        }

        written += writer.HasOverflowed() ? 0 : 1;
    }

    if (written > 0) {
        writer.PatchBits(countPosition, written - 1, TickCountBits);
    }

    return written;
}

bool ReadInputFrame(NetBitReader& reader, NetInputFrame& frame,
                    Span<NetBitReader> entries) noexcept {
    frame.worldEpoch = static_cast<uint8>(reader.ReadBits(NetWorldEpochBits));
    frame.newest = ReadTick(reader);
    frame.count = static_cast<uint32>(reader.ReadBits(TickCountBits)) + 1;
    for (uint32 index = 0; index < frame.count; ++index) {
        entries[index] = reader;
        if (!NetInputPieces::Skip(reader)) {
            return false;
        }
    }

    // 0번 tick은 없다.
    return EndsHere(reader) && frame.newest.value >= frame.count;
}

usize MostClockFrameBytes(uint32 count) noexcept {
    // 머리는 종류와 길이다. 나머지는 문법의 차례다.
    constexpr usize HeadBytes = 4;
    constexpr usize FixedBits = NetWorldEpochBits + NetSequenceWireBits + 2 + NetSequenceWireBits +
                                1 + MarginBits + NetSequenceWireBits + 1 + ControlBits + 1 +
                                LayoutCountBits + 2;
    constexpr usize MemberBits = ControlBits + InputTypeBits + NetMaxReferenceBits;
    return HeadBytes + (FixedBits + count * MemberBits + NetBitsPerByte - 1) / NetBitsPerByte;
}

void WriteClockFrame(NetBitWriter& writer, const NetClockFrame& frame) noexcept {
    writer.WriteBits(frame.worldEpoch & NetWorldEpochMask, NetWorldEpochBits);
    writer.WriteBits(frame.serverTick.ToWire(), NetSequenceWireBits);
    writer.WriteBool(frame.paused);
    writer.WriteBool(frame.timeScale != 1.0F);
    if (frame.timeScale != 1.0F) {
        writer.WriteFloat(frame.timeScale);
    }

    writer.WriteBool(frame.hasMargin);
    if (frame.hasMargin) {
        // 내림이다. 여유가 잰 것보다 커 보이지 않는다.
        const auto units = math::Clamp(static_cast<int32>(math::Floor(frame.margin * MarginUnits)),
                                       -MarginZero, MarginZero - 1);
        writer.WriteBits(static_cast<uint32>(units + MarginZero), MarginBits);
        writer.WriteBits(frame.marginTick.ToWire(), NetSequenceWireBits);
    }

    writer.WriteBool(frame.hasControl);
    if (!frame.hasControl) {
        return;
    }

    writer.WriteBits(frame.layout.version, ControlBits);
    writer.WriteBool(frame.hasLayout);
    if (frame.hasLayout) {
        writer.WriteBits(frame.layout.count, LayoutCountBits);
        for (const NetControlMember& member : frame.layout.Members()) {
            writer.WriteBits(member.slot, ControlBits);
            writer.WriteBits(member.input, InputTypeBits);
            WriteObjectReference(writer, member.object, NetObjectId::IndexBits);
        }
    }

    writer.WriteBool(frame.isComplete);
    writer.WriteBool(frame.usedInput);
}

namespace {

// 구성원의 수와, 자리 번호가 겹치지 않는 것과, null이 아닌 것을 확인한다.
bool ReadLayout(NetBitReader& reader, NetControlLayout& layout) noexcept {
    const auto count = static_cast<uint32>(reader.ReadBits(LayoutCountBits));
    if (count > NetMaxInputMembers) {
        return false;
    }

    for (; layout.count < count; ++layout.count) {
        NetControlMember& member = layout.members[layout.count];
        member.slot = static_cast<uint8>(reader.ReadBits(ControlBits));
        member.input = static_cast<uint16>(reader.ReadBits(InputTypeBits));
        member.object =
            ReadObjectReference(reader, NetObjectId::IndexBits, NetObjectId::MaxIndex + 1);
        bool repeats = false;
        for (const NetControlMember& other : layout.Members()) {
            repeats = repeats || other.slot == member.slot;
        }

        if (repeats || !member.object.IsNumbered()) {
            return false;
        }
    }

    return true;
}

} // namespace

bool ReadClockFrame(NetBitReader& reader, NetClockFrame& frame) noexcept {
    frame.worldEpoch = static_cast<uint8>(reader.ReadBits(NetWorldEpochBits));
    frame.serverTick = ReadTick(reader);
    frame.paused = reader.ReadBool();
    frame.timeScale = reader.ReadBool() ? reader.ReadFloat() : 1.0F;
    frame.hasMargin = reader.ReadBool();
    if (frame.hasMargin) {
        const auto units = static_cast<int32>(reader.ReadBits(MarginBits)) - MarginZero;
        frame.margin = static_cast<double>(units) / MarginUnits;
        frame.marginTick = ReadTick(reader);
    }

    frame.hasControl = reader.ReadBool();
    frame.layout = {};
    if (frame.hasControl) {
        frame.layout.version = static_cast<uint8>(reader.ReadBits(ControlBits));
        frame.hasLayout = reader.ReadBool();
        if (frame.hasLayout && !ReadLayout(reader, frame.layout)) {
            return false;
        }

        frame.isComplete = reader.ReadBool();
        frame.usedInput = reader.ReadBool();
    }

    // NaN은 견주기에서 거짓이다.
    const bool isScale =
        frame.timeScale >= 0.0F && frame.timeScale <= static_cast<float>(GameClock::MaxTimeScale);
    return EndsHere(reader) && isScale && frame.serverTick.IsValid() &&
           (!frame.hasMargin || frame.marginTick.IsValid());
}

} // namespace rocks::net
