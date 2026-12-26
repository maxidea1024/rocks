#include "NetLevelWire.h"

#include <Platform/PlatformMath.h>
#include <NetReplication/NetReplicationMessages.h>

namespace rocks::net {
namespace {

constexpr uint32 GuidHalfBits = 64;

template <usize Count>
void WriteNumbers(NetBitWriter& writer, const double (&values)[Count]) noexcept {
    for (const double value : values) {
        writer.WriteDouble(value);
    }
}

template <usize Count>
void ReadNumbers(NetBitReader& reader, double (&values)[Count]) noexcept {
    for (double& value : values) {
        value = reader.ReadDouble();
        if (!platform::PlatformMath::IsFinite(value)) {
            reader.MarkFailed();
        }
    }
}

} // namespace

void WriteLevelHeader(NetBitWriter& writer, uint8 kind, uint8 worldEpoch) noexcept {
    writer.WriteBits(kind, NetBitsPerByte);
    writer.WriteBits(worldEpoch & NetWorldEpochMask, NetBitsPerByte);
}

uint8 ReadLevelEpoch(NetBitReader& reader) noexcept {
    const auto epoch = static_cast<uint8>(reader.ReadBits(NetBitsPerByte));
    if (epoch > NetWorldEpochMask) {
        reader.MarkFailed();
    }

    return epoch;
}

void WriteGuid(NetBitWriter& writer, const Guid& value) noexcept {
    writer.WriteBits(value.high, GuidHalfBits);
    writer.WriteBits(value.low, GuidHalfBits);
}

Guid ReadGuid(NetBitReader& reader) noexcept {
    Guid value;
    value.high = reader.ReadBits(GuidHalfBits);
    value.low = reader.ReadBits(GuidHalfBits);
    return value;
}

void WriteLevelReportItem(NetBitWriter& writer, const NetLevelReportItem& item) noexcept {
    writer.WriteBits(item.serial, NetLevelSerialBits);
    writer.WriteBool(item.loaded);
    if (!item.loaded) {
        return;
    }

    WriteGuid(writer, item.key);
    writer.WriteBits(item.memberCount, NetLevelMemberCountBits);
    writer.WriteBits(item.rosterHash, NetLevelHashBits);
    writer.WriteBool(item.placed);
    if (item.placed) {
        WriteNumbers(writer, item.place.location);
        WriteNumbers(writer, item.place.rotation);
        WriteNumbers(writer, item.place.scale);
    }
}

NetLevelReportItem ReadLevelReportItem(NetBitReader& reader) noexcept {
    NetLevelReportItem item;
    item.serial = static_cast<uint32>(reader.ReadBits(NetLevelSerialBits));
    item.loaded = reader.ReadBool();
    if (item.loaded) {
        item.key = ReadGuid(reader);
        item.memberCount = static_cast<uint32>(reader.ReadBits(NetLevelMemberCountBits));
        item.rosterHash = reader.ReadBits(NetLevelHashBits);
        item.placed = reader.ReadBool();
    }

    if (item.placed) {
        ReadNumbers(reader, item.place.location);
        ReadNumbers(reader, item.place.rotation);
        ReadNumbers(reader, item.place.scale);
    }

    if (item.serial == 0 || (item.loaded && item.key == Guid{})) {
        reader.MarkFailed();
    }

    return item;
}

void WriteLevelRuns(NetBitWriter& writer, Span<const NetLevelRun> runs) noexcept {
    writer.WriteBits(runs.Size(), NetLevelMemberCountBits);
    for (const NetLevelRun& run : runs) {
        writer.WriteBits(run.first, NetLevelIndexBits);
        writer.WriteBits(run.length, NetLevelMemberCountBits);
        writer.WriteBits(run.generation, NetObjectId::GenerationBits);
    }
}

Result<uint32> ReadLevelRuns(NetBitReader& reader, uint32 maxObjects, uint32 maxMembers,
                             Array<NetLevelRun>& runs) noexcept {
    runs.Clear();
    const auto count = static_cast<uint32>(reader.ReadBits(NetLevelMemberCountBits));
    // 메모리를 잡기 전에 막는다.
    if (count > maxMembers || count > reader.RemainingBits() / NetLevelRunBits) {
        reader.MarkFailed();
        return Result<uint32>::Success(0);
    }

    if (auto reserved = runs.TryEnsureCapacity(count); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    uint32 members = 0;
    for (uint32 at = 0; at < count; ++at) {
        NetLevelRun run;
        run.first = static_cast<uint32>(reader.ReadBits(NetLevelIndexBits));
        run.length = static_cast<uint32>(reader.ReadBits(NetLevelMemberCountBits));
        run.generation = static_cast<uint8>(reader.ReadBits(NetObjectId::GenerationBits));
        if (run.first == 0 || run.length == 0 || run.first >= maxObjects ||
            run.length > maxObjects - run.first || run.length > maxMembers - members) {
            reader.MarkFailed();
            return Result<uint32>::Success(0);
        }

        members += run.length;
        (void)runs.TryPushBack(run);
    }

    return Result<uint32>::Success(members);
}

bool FinishLevelMessage(NetBitReader& reader) noexcept {
    reader.AlignToByte();
    return !reader.HasFailed() && reader.RemainingBits() == 0;
}

} // namespace rocks::net
