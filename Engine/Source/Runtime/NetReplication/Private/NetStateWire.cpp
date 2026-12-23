#include "NetStateWire.h"

#include <Core/Assert.h>
#include <NetBase/NetBits.h>
#include <Platform/PlatformMath.h>

namespace rocks::net {

namespace {

constexpr uint32 WorldEpochBits = 4;
constexpr uint32 RevisionBits = 32;
constexpr uint32 TickBits = 32;
constexpr uint32 IndexWidthBits = 5;

constexpr uint32 RawMaskFields = 8;
constexpr uint32 GuardLengthBits = 16;
constexpr uint32 GuardMarkBits = 8;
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
    writer.WriteBits(header.worldEpoch, WorldEpochBits);
    writer.WriteBits(header.revision, RevisionBits);
    writer.WriteBits(header.serverTick, TickBits);
    writer.WriteBits(header.indexBits, IndexWidthBits);
}

NetStateHeader ReadStateHeader(NetBitReader& reader) noexcept {
    NetStateHeader header;
    header.worldEpoch = static_cast<uint8>(reader.ReadBits(WorldEpochBits));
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
