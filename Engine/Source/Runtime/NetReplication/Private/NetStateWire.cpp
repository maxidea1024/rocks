#include "NetStateWire.h"

#include <Core/Assert.h>
#include <Core/Hash/Crc32.h>
#include <NetBase/NetBits.h>
#include <NetBase/NetMemory.h>
#include <Platform/PlatformMath.h>

namespace rocks::net {

namespace {

constexpr uint32 RevisionBits = 32;
constexpr uint32 TickBits = 32;
constexpr uint32 IndexWidthBits = 5;

constexpr uint32 RawMaskFields = 8;
constexpr uint32 GuardLengthBits = 24; // 메시지 하나(256 KiB)의 bit 수를 담는다
constexpr uint32 GuardMarkBits = NetRecordGuardWriter::TailBits;
constexpr uint64 GuardMark = 0xA5;

// 필드가 9개 이상인 mask의 방식이다.
enum class MaskForm : uint8 {
    List = 0,
    Bitmap = 1,
    All = 2,
};

constexpr uint32 MaskFormBits = 2;

uint32 CountFields(const NetFieldMask& mask) noexcept {
    uint32 count = 0;
    for (const uint64 word : mask.words) {
        count += platform::PlatformMath::PopCount64(word);
    }

    return count;
}

} // namespace

void WriteStateHeader(NetBitWriter& writer, const NetStateHeader& header) noexcept {
    writer.WriteBits(header.worldEpoch, NetWorldEpochBits);
    writer.WriteBits(header.revision, RevisionBits);
    writer.WriteBits(header.serverTick, TickBits);
    writer.WriteBits(header.indexBits, IndexWidthBits);
}

NetStateHeader ReadStateHeader(NetBitReader& reader) noexcept {
    NetStateHeader header;
    header.worldEpoch = static_cast<uint8>(reader.ReadBits(NetWorldEpochBits));
    header.revision = static_cast<uint32>(reader.ReadBits(RevisionBits));
    header.serverTick = static_cast<uint32>(reader.ReadBits(TickBits));
    header.indexBits = static_cast<uint32>(reader.ReadBits(IndexWidthBits));
    // 순번 0은 "보낸 적 없음"이고 NetRevisionPending은 쓰지 않는 값이다.
    if (header.revision == 0 || header.revision == NumericLimits<uint32>::Max() ||
        header.indexBits == 0 || header.indexBits > NetObjectId::IndexBits) {
        reader.MarkFailed();
    }

    return header;
}

uint32 MostFieldMaskBits(uint32 count) noexcept {
    // 번호를 늘어놓는 것은 이보다 짧을 때만 쓴다.
    return count <= RawMaskFields ? count : MaskFormBits + count;
}

void WriteFieldMask(NetBitWriter& writer, const NetFieldMask& mask, uint32 count) noexcept {
    ROCKS_ASSERT(count != 0 && count <= NetMaxSchemaFields);
    if (count <= RawMaskFields) {
        writer.WriteBits(mask.words[0], count);
        return;
    }

    const uint32 set = CountFields(mask);
    if (set == count) {
        writer.WriteBits(static_cast<uint8>(MaskForm::All), MaskFormBits);
        return;
    }

    if (NetBitsForRange(count) + set * NetBitsForRange(count - 1) < count) {
        writer.WriteBits(static_cast<uint8>(MaskForm::List), MaskFormBits);
        writer.WriteBounded(set, count);
        for (uint32 field = 0; field < count; ++field) {
            if (mask.Test(field)) {
                writer.WriteBounded(field, count - 1);
            }
        }

        return;
    }

    writer.WriteBits(static_cast<uint8>(MaskForm::Bitmap), MaskFormBits);
    for (uint32 first = 0; first < count; first += NetFieldMask::WordBits) {
        const uint32 rest = count - first;
        writer.WriteBits(mask.words[first / NetFieldMask::WordBits],
                         rest < NetFieldMask::WordBits ? rest : NetFieldMask::WordBits);
    }
}

NetFieldMask ReadFieldMask(NetBitReader& reader, uint32 count) noexcept {
    ROCKS_ASSERT(count != 0 && count <= NetMaxSchemaFields);
    NetFieldMask mask;
    if (count <= RawMaskFields) {
        mask.words[0] = reader.ReadBits(count);
        return mask;
    }

    switch (static_cast<MaskForm>(reader.ReadBits(MaskFormBits))) {
    case MaskForm::All:
        for (uint32 field = 0; field < count; ++field) {
            mask.Set(field);
        }

        break;
    case MaskForm::List: {
        const auto set = static_cast<uint32>(reader.ReadBounded(count));
        uint32 next = 0; // 번호는 오름차순이다
        for (uint32 index = 0; index < set && !reader.HasFailed(); ++index) {
            const auto field = static_cast<uint32>(reader.ReadBounded(count - 1));
            if (field < next) {
                reader.MarkFailed();
                break;
            }

            mask.Set(field);
            next = field + 1;
        }

        break;
    }
    case MaskForm::Bitmap:
        for (uint32 first = 0; first < count; first += NetFieldMask::WordBits) {
            const uint32 rest = count - first;
            mask.words[first / NetFieldMask::WordBits] =
                reader.ReadBits(rest < NetFieldMask::WordBits ? rest : NetFieldMask::WordBits);
        }

        break;
    default:
        reader.MarkFailed();
        break;
    }

    return reader.HasFailed() ? NetFieldMask{} : mask;
}

void WriteObjectReference(NetBitWriter& writer, const NetObjectReference& reference,
                          uint32 indexBits) noexcept {
    ROCKS_ASSERT(!reference.IsPlaced());
    writer.WriteBool(!reference.IsNull());
    if (reference.IsNull()) {
        return;
    }

    writer.WriteBits(reference.object.Index(), indexBits);
    writer.WriteBits(reference.object.Generation(), NetObjectId::GenerationBits);
    writer.WriteBool(reference.part != 0);
    if (reference.part == 0) {
        return;
    }

    const bool added = reference.part >= NetObjectReference::AddedPart;
    writer.WriteBool(added);
    if (added) {
        writer.WriteBits(reference.part - NetObjectReference::AddedPart, NetPartSerialBits);
    } else {
        writer.WriteBounded(reference.part, NetMaxObjectParts - 1);
    }
}

NetObjectReference ReadObjectReference(NetBitReader& reader, uint32 indexBits, uint32 maxObjects,
                                       bool* placed) noexcept {
    if (!reader.ReadBool()) {
        return NetObjectReference{};
    }

    const auto index = static_cast<uint32>(reader.ReadBits(indexBits));
    if (index == 0 && placed != nullptr && !reader.HasFailed()) {
        *placed = true;
        return NetObjectReference{};
    }

    const auto generation = static_cast<uint8>(reader.ReadBits(NetObjectId::GenerationBits));
    uint32 part = 0;
    bool valid = index != 0 && index < maxObjects;
    if (reader.ReadBool()) {
        const bool added = reader.ReadBool();
        part = static_cast<uint32>(added ? reader.ReadBits(NetPartSerialBits)
                                         : reader.ReadBounded(NetMaxObjectParts - 1));
        valid = valid && part != 0;
        part += added ? NetObjectReference::AddedPart : 0;
    }

    if (!valid || reader.HasFailed()) {
        reader.MarkFailed();
        return NetObjectReference{};
    }

    return NetObjectReference{.object = NetObjectId(index, generation), .part = part};
}

Result<uint32> SumFields(const NetSchema& schema, Span<const uint8> state,
                         const NetFieldMask& fields, NetAudience audience,
                         const NetValueContext& context, Array<uint8>& scratch) noexcept {
    // 대개는 작은 자리로 된다. writer가 자리를 모두 지우므로 큰 자리는 넘칠 때만 쓴다.
    constexpr usize SmallBytes = NetSumScratchBytes;
    // 필드 하나의 상한(NetMaxKeyedBits)에 문자열로 실리는 참조까지 넉넉히 담는다. 그래도 넘치면
    // 넘쳤다는 것만 더한다. 양쪽이 같은 bit를 쓰므로 함께 넘친다.
    constexpr usize LargeBytes = NetMaxKeyedBits / NetBitsPerByte * 2;
    constexpr uint8 Overflowed[] = {0xFF, 0x00, 0xFF};
    if (scratch.Size() < SmallBytes) {
        if (auto sized = scratch.TryResize(SmallBytes); !sized) {
            return Result<uint32>::Failure(sized.Error());
        }
    }

    NetBitWriter writer(Span<uint8>(scratch.Data(), SmallBytes));
    const NetBitMark start = writer.Mark();
    uint32 sum = 0;
    for (usize field = 0; field < schema.Fields().Size(); ++field) {
        if (!fields.Test(field)) {
            continue;
        }

        schema.Write(field, state, writer, audience, context);
        if (!writer.HasOverflowed()) {
            sum = Crc32(writer.View(), sum);
            writer.RollBack(start);
            continue;
        }

        writer.RollBack(start);
        Array<uint8> space(NetAllocator());
        if (auto sized = space.TryResize(LargeBytes); !sized) {
            return Result<uint32>::Failure(sized.Error());
        }

        NetBitWriter large(Span<uint8>(space.Data(), space.Size()));
        schema.Write(field, state, large, audience, context);
        sum = Crc32(large.HasOverflowed() ? Span<const uint8>(Overflowed) : large.View(), sum);
    }

    return Result<uint32>::Success(sum);
}

NetRecordGuardWriter::NetRecordGuardWriter(NetBitWriter& writer, bool enabled) noexcept
    : writer_(writer), start_(writer.BitPosition()), enabled_(enabled) {
    if (enabled_) {
        writer_.WriteBits(0, GuardLengthBits);
    }
}

void NetRecordGuardWriter::Finish() noexcept {
    // 넘친 레코드는 되돌린다. 고칠 자리도 없을 수 있다.
    if (!enabled_ || writer_.HasOverflowed()) {
        return;
    }

    const usize length = writer_.BitPosition() - start_ - GuardLengthBits;
    writer_.PatchBits(start_, length, GuardLengthBits);
    writer_.WriteBits(GuardMark, GuardMarkBits);
}

NetRecordGuardReader::NetRecordGuardReader(NetBitReader& reader, bool enabled) noexcept
    : reader_(reader), start_(0), enabled_(enabled) {
    if (enabled_) {
        length_ = static_cast<usize>(reader_.ReadBits(GuardLengthBits));
        start_ = reader_.BitPosition();
    }
}

bool NetRecordGuardReader::Finish() noexcept {
    if (!enabled_) {
        return !reader_.HasFailed();
    }

    if (reader_.HasFailed() || reader_.BitPosition() - start_ != length_ ||
        reader_.ReadBits(GuardMarkBits) != GuardMark) {
        reader_.MarkFailed();
        return false;
    }

    return true;
}

} // namespace rocks::net
