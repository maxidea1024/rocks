#include "NetRpcWire.h"

#include "NetStateWire.h"

#include <NetReplication/NetReplicationMessages.h>

namespace rocks::net {
namespace {

constexpr uint32 IndexBitsBits = 5;
constexpr uint32 GenerationBits = NetObjectId::GenerationBits;
constexpr uint32 BasePartBits = 8;
constexpr uint32 NumberBits = 8;
constexpr uint32 ShortLengthBits = 7;
constexpr uint32 WholeSequenceBits = 16;
constexpr uint32 ServerTickBits = 32;
constexpr uint32 FractionBits = 8;
constexpr uint32 BehindBits = 12;
constexpr float FractionSteps = static_cast<float>(1U << FractionBits);
static_assert(NetRpcTimeBits == 1 + ServerTickBits + FractionBits + 1 + BehindBits + FractionBits);
static_assert(NetBitsPerByte + NetWorldEpochBits + IndexBitsBits + NetRpcTimeBits +
                  NetObjectId::IndexBits + GenerationBits + NetRpcStreamBits + WholeSequenceBits +
                  1 + NetPartSerialBits + NumberBits + NetRpcLargeLengthBits + NetBitsPerByte <=
              NetRpcMessageOverheadBytes * NetBitsPerByte);

void WritePart(NetBitWriter& writer, uint32 part) noexcept {
    const bool added = part >= NetObjectReference::AddedPart;
    writer.WriteBool(added);
    if (added) {
        writer.WriteBits(part - NetObjectReference::AddedPart, NetPartSerialBits);
    } else {
        writer.WriteBits(part, BasePartBits);
    }
}

uint32 ReadPart(NetBitReader& reader) noexcept {
    if (!reader.ReadBool()) {
        return static_cast<uint32>(reader.ReadBits(BasePartBits));
    }

    const auto serial = static_cast<uint32>(reader.ReadBits(NetPartSerialBits));
    if (serial == 0) {
        reader.MarkFailed();
    }

    return NetObjectReference::AddedPart + serial;
}

void WriteObject(NetBitWriter& writer, const NetRpcItem& item, uint32 indexBits) noexcept {
    writer.WriteBits(item.object.Index(), indexBits);
    writer.WriteBits(item.object.Generation(), GenerationBits);
    writer.WriteBits(item.stream, NetRpcStreamBits);
}

bool ReadObject(NetBitReader& reader, NetRpcItem& item, uint32 indexBits,
                uint32 maxObjects) noexcept {
    const auto index = static_cast<uint32>(reader.ReadBits(indexBits));
    if (index == 0 || index >= maxObjects) {
        reader.MarkFailed();
        return false;
    }

    item.object = NetObjectId(index, static_cast<uint8>(reader.ReadBits(GenerationBits)));
    item.stream = static_cast<uint8>(reader.ReadBits(NetRpcStreamBits));
    return true;
}

// [0, 1)의 값을 그보다 크지 않은 칸으로 한다. 유한하지 않은 것과 범위 밖은 끝으로 모은다.
uint32 FractionStep(float fraction) noexcept {
    constexpr uint32 Last = (1U << FractionBits) - 1;
    if (!(fraction > 0.0F)) {
        return 0;
    }

    return fraction < 1.0F ? static_cast<uint32>(fraction * FractionSteps) : Last;
}

float ReadFraction(NetBitReader& reader) noexcept {
    return static_cast<float>(reader.ReadBits(FractionBits)) / FractionSteps;
}

void WriteWholeTime(NetBitWriter& writer, const RpcTime& time) noexcept {
    writer.WriteBits(static_cast<uint32>(time.tick), ServerTickBits);
    if (time.tick == 0) {
        return;
    }

    writer.WriteBits(FractionStep(time.fraction), FractionBits);
    writer.WriteBool(time.viewTick != 0);
    if (time.viewTick != 0) {
        writer.WriteBits(time.tick - time.viewTick, BehindBits);
        writer.WriteBits(FractionStep(time.viewFraction), FractionBits);
    }
}

RpcTime ReadWholeTime(NetBitReader& reader) noexcept {
    RpcTime time{.tick = reader.ReadBits(ServerTickBits)};
    if (time.tick == 0) {
        return time;
    }

    time.fraction = ReadFraction(reader);
    if (reader.ReadBool()) {
        const uint64 behind = reader.ReadBits(BehindBits);
        if (behind >= time.tick) {
            reader.MarkFailed(); // 0번 tick은 없다
            return {};
        }

        time.viewTick = time.tick - behind;
        time.viewFraction = ReadFraction(reader);
    }

    return time;
}

// 거짓이면 빈 순번이라 뒤가 없다.
bool WriteOrder(NetBitWriter& writer, const NetRpcItem& item) noexcept {
    writer.WriteBool(item.reliable);
    if (item.reliable) {
        writer.WriteBits(item.sequence, NetRpcSequenceBits);
        writer.WriteBool(item.live);
    }

    return !item.reliable || item.live;
}

bool ReadOrder(NetBitReader& reader, NetRpcItem& item) noexcept {
    item.reliable = reader.ReadBool();
    if (item.reliable) {
        item.sequence = static_cast<uint16>(reader.ReadBits(NetRpcSequenceBits));
        item.live = reader.ReadBool();
    }

    return item.live;
}

void ReadCall(NetBitReader& reader, NetRpcItem& item, uint32 lengthBits) noexcept {
    item.length = static_cast<uint32>(reader.ReadBits(lengthBits));
    if (item.length > reader.RemainingBits()) {
        reader.MarkFailed();
    }
}

} // namespace

void WriteRpcHeader(NetBitWriter& writer, uint8 worldEpoch, uint32 indexBits) noexcept {
    writer.WriteBits(worldEpoch, NetWorldEpochBits);
    writer.WriteBits(indexBits, IndexBitsBits);
}

NetRpcHeader ReadRpcHeader(NetBitReader& reader) noexcept {
    NetRpcHeader header;
    header.worldEpoch = static_cast<uint8>(reader.ReadBits(NetWorldEpochBits));
    header.indexBits = static_cast<uint32>(reader.ReadBits(IndexBitsBits));
    return header;
}

RpcTime QuantizeRpcTime(const RpcTime& time) noexcept {
    if (time.tick == 0) {
        return {};
    }

    RpcTime sent{.tick = time.tick,
                 .fraction = static_cast<float>(FractionStep(time.fraction)) / FractionSteps};
    // 프레임이 오래 걸리면 이쪽의 tick이 본 것보다 잠시 뒤처진다.
    if (time.viewTick > time.tick) {
        sent.viewTick = sent.tick;
        sent.viewFraction = sent.fraction;
    } else if (time.viewTick != 0 && time.tick - time.viewTick < uint64{1} << BehindBits) {
        sent.viewTick = time.viewTick;
        sent.viewFraction = static_cast<float>(FractionStep(time.viewFraction)) / FractionSteps;
    }

    return sent;
}

void WriteRpcItem(NetBitWriter& writer, const NetRpcItem& item, uint32 indexBits,
                  const RpcTime* previous) noexcept {
    writer.WriteBool(true);
    WriteObject(writer, item, indexBits);
    if (!WriteOrder(writer, item)) {
        return;
    }

    const bool same = previous != nullptr && *previous == item.time;
    writer.WriteBool(same);
    if (!same) {
        WriteWholeTime(writer, item.time);
    }

    WritePart(writer, item.part);
    writer.WriteBits(item.number, NumberBits);
    writer.WriteBits(item.length, NetRpcLengthBits);
}

NetRpcItem ReadRpcItem(NetBitReader& reader, uint32 indexBits, uint32 maxObjects,
                       const RpcTime* previous) noexcept {
    NetRpcItem item;
    if (!ReadObject(reader, item, indexBits, maxObjects) || !ReadOrder(reader, item)) {
        return item;
    }

    if (!reader.ReadBool()) {
        item.time = ReadWholeTime(reader);
    } else if (previous != nullptr) {
        item.time = *previous;
    } else {
        reader.MarkFailed(); // 앞 항목이 없다
        return item;
    }

    item.part = ReadPart(reader);
    item.number = static_cast<uint8>(reader.ReadBits(NumberBits));
    ReadCall(reader, item, NetRpcLengthBits);
    return item;
}

void WriteRpcBits(NetBitWriter& writer, Span<const uint8> bits, uint32 length) noexcept {
    const usize whole = length / NetBitsPerByte;
    writer.WriteBytes(bits.Slice(0, whole));
    if (const uint32 rest = length % NetBitsPerByte; rest != 0) {
        writer.WriteBits(bits[whole], rest);
    }
}

void WriteRecordRpc(NetBitWriter& writer, const NetRpcItem& item) noexcept {
    writer.WriteBool(true);
    if (!WriteOrder(writer, item)) {
        return;
    }

    writer.WriteBool(item.part != 0);
    if (item.part != 0) {
        WritePart(writer, item.part);
    }

    const bool isLong = item.length >= uint32{1} << ShortLengthBits;
    writer.WriteBits(item.number, NumberBits);
    writer.WriteBool(isLong);
    writer.WriteBits(item.length, isLong ? NetRpcLengthBits : ShortLengthBits);
}

NetRpcItem ReadRecordRpc(NetBitReader& reader) noexcept {
    NetRpcItem item;
    if (!ReadOrder(reader, item)) {
        return item;
    }

    if (reader.ReadBool()) {
        item.part = ReadPart(reader);
        if (item.part == 0) {
            reader.MarkFailed(); // 루트는 앞의 bit로 온다
        }
    }

    item.number = static_cast<uint8>(reader.ReadBits(NumberBits));
    ReadCall(reader, item, reader.ReadBool() ? NetRpcLengthBits : ShortLengthBits);
    return item;
}

void WriteRpcMessage(NetBitWriter& writer, const NetRpcHeader& header, const uint32* serverTick,
                     const NetRpcItem& item) noexcept {
    writer.WriteBits(NetRpcMessageKind, NetBitsPerByte);
    WriteRpcHeader(writer, header.worldEpoch, header.indexBits);
    if (serverTick != nullptr) {
        writer.WriteBits(*serverTick, ServerTickBits);
    } else {
        WriteWholeTime(writer, item.time);
    }

    WriteObject(writer, item, header.indexBits);
    writer.WriteBits(item.sequence, WholeSequenceBits);
    WritePart(writer, item.part);
    writer.WriteBits(item.number, NumberBits);
    writer.WriteBits(item.length, NetRpcLargeLengthBits);
}

NetRpcItem ReadRpcMessage(NetBitReader& reader, uint32 indexBits, uint32 maxObjects,
                          uint32* serverTick) noexcept {
    NetRpcItem item{.reliable = true, .large = true};
    if (serverTick != nullptr) {
        *serverTick = static_cast<uint32>(reader.ReadBits(ServerTickBits));
    } else {
        item.time = ReadWholeTime(reader);
    }

    if (!ReadObject(reader, item, indexBits, maxObjects)) {
        return item;
    }

    item.sequence = static_cast<uint16>(reader.ReadBits(WholeSequenceBits));
    item.part = ReadPart(reader);
    item.number = static_cast<uint8>(reader.ReadBits(NumberBits));
    ReadCall(reader, item, NetRpcLargeLengthBits);
    if (reader.HasFailed() || item.length > NetRpcMaxLargeBits) {
        reader.MarkFailed();
        return item;
    }

    NetBitReader end = reader;
    end.SkipBits(item.length);
    end.AlignToByte();
    if (end.HasFailed() || end.RemainingBits() != 0) {
        reader.MarkFailed();
    }

    return item;
}

} // namespace rocks::net
