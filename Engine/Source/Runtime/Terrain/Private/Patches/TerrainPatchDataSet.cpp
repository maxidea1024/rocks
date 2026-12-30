// 텍스처 패치가 쥔 내부 데이터의 묶음과 byte 형식(Docs/Design/Terrain 15.9절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Terrain/Patches/TerrainPatchDataSet.h>

namespace rocks {

namespace {

constexpr usize PatchDataMagicSize = 4;
constexpr uint8 PatchDataMagic[PatchDataMagicSize] = {'T', 'N', 'P', 'D'};

// 묶음의 마커 bit다.
constexpr uint8 PatchDataHasHeights = 1u << 0;
constexpr uint8 PatchDataHasAlpha = 1u << 1;
constexpr uint8 PatchDataKnownFlags = PatchDataHasHeights | PatchDataHasAlpha;

Result<Array<uint8>> ReadPatchDataBytes(ByteReader& reader, usize count) noexcept {
    using BytesResult = Result<Array<uint8>>;
    if (!reader.CanRead(count)) {
        return BytesResult::Failure(ErrorCode::CorruptData);
    }

    Array<uint8> values(TerrainAllocator());
    if (auto resized = values.TryResize(count); !resized) {
        return BytesResult::Failure(resized.Error());
    }

    reader.ReadInto(values.View());
    return BytesResult::Success(Move(values));
}

Result<Array<uint16>> ReadPatchDataWords(ByteReader& reader, usize count) noexcept {
    using WordsResult = Result<Array<uint16>>;
    if (!reader.CanRead(count * sizeof(uint16))) {
        return WordsResult::Failure(ErrorCode::CorruptData);
    }

    Array<uint16> values(TerrainAllocator());
    if (auto resized = values.TryResize(count); !resized) {
        return WordsResult::Failure(resized.Error());
    }

    for (usize index = 0; index < count; ++index) {
        values[index] = reader.ReadU16LE();
    }

    return WordsResult::Success(Move(values));
}

Result<SharedPtr<const TerrainPatchData>> ReadPatchData(ByteReader& reader) noexcept {
    using DataResult = Result<SharedPtr<const TerrainPatchData>>;
    Guid id;
    id.high = reader.ReadU64LE();
    id.low = reader.ReadU64LE();
    const uint8 flags = reader.ReadU8();
    const uint32 sizeX = reader.ReadU32LE();
    const uint32 sizeY = reader.ReadU32LE();
    constexpr uint32 Largest = static_cast<uint32>(TerrainPatchData::MaxSize);
    if (reader.Failed() || (flags & ~PatchDataKnownFlags) != 0 || sizeX == 0 || sizeY == 0 ||
        sizeX > Largest || sizeY > Largest) {
        return DataResult::Failure(ErrorCode::CorruptData);
    }

    const usize count = static_cast<usize>(sizeX) * static_cast<usize>(sizeY);
    Array<uint16> heights(TerrainAllocator());
    Array<uint8> weights(TerrainAllocator());
    Array<uint8> alpha(TerrainAllocator());
    if ((flags & PatchDataHasHeights) != 0) {
        auto read = ReadPatchDataWords(reader, count);
        if (!read) {
            return DataResult::Failure(read.Error());
        }

        heights = Move(read.Value());
    } else {
        auto read = ReadPatchDataBytes(reader, count);
        if (!read) {
            return DataResult::Failure(read.Error());
        }

        weights = Move(read.Value());
    }

    if ((flags & PatchDataHasAlpha) != 0) {
        auto read = ReadPatchDataBytes(reader, count);
        if (!read) {
            return DataResult::Failure(read.Error());
        }

        alpha = Move(read.Value());
    }

    const IntVec2 size(static_cast<int32>(sizeX), static_cast<int32>(sizeY));
    auto made = (flags & PatchDataHasHeights) != 0
                    ? TerrainPatchData::MakeHeights(size, Move(heights), Move(alpha))
                    : TerrainPatchData::MakeWeights(size, Move(weights), Move(alpha));
    if (made && made.Value()->Id() != id) {
        return DataResult::Failure(ErrorCode::CorruptData);
    }

    return made;
}

} // namespace

SharedPtr<const TerrainPatchData> TerrainPatchDataSet::Find(const Guid& id) const noexcept {
    const usize at = LowerBound(id);
    return at < items_.Size() && items_[at]->Id() == id ? items_[at]
                                                        : SharedPtr<const TerrainPatchData>();
}

Result<Guid> TerrainPatchDataSet::Add(const SharedPtr<const TerrainPatchData>& data) noexcept {
    if (!data) {
        return Result<Guid>::Failure(ErrorCode::InvalidArgument);
    }

    const Guid id = data->Id();
    const usize at = LowerBound(id);
    if (at < items_.Size() && items_[at]->Id() == id) {
        return Result<Guid>::Success(id);
    }

    auto added = items_.TryInsert(data, at);
    return added ? Result<Guid>::Success(id) : Result<Guid>::Failure(added.Error());
}

Result<void> TerrainPatchDataSet::Write(Span<const Guid> used,
                                        Array<uint8>& output) const noexcept {
    Array<SharedPtr<const TerrainPatchData>> chosen(TerrainAllocator());
    for (const SharedPtr<const TerrainPatchData>& item : items_) {
        bool isUsed = false;
        for (const Guid& id : used) {
            isUsed = isUsed || id == item->Id();
        }

        if (!isUsed) {
            continue;
        }

        if (auto added = chosen.TryPushBack(item); !added) {
            return added;
        }
    }

    return WriteItems(chosen.View(), output);
}

Result<void> TerrainPatchDataSet::WriteAll(Array<uint8>& output) const noexcept {
    return WriteItems(items_.View(), output);
}

Result<void> TerrainPatchDataSet::WriteItems(Span<const SharedPtr<const TerrainPatchData>> items,
                                             Array<uint8>& output) noexcept {
    if (items.IsEmpty()) {
        return Result<void>::Success();
    }

    ByteWriter writer(output);
    writer.WriteBytes(Span<const uint8>(PatchDataMagic));
    writer.WriteU16LE(Version);
    writer.WriteU32LE(static_cast<uint32>(items.Size()));
    for (const SharedPtr<const TerrainPatchData>& item : items) {
        writer.WriteU64LE(item->Id().high);
        writer.WriteU64LE(item->Id().low);
        writer.WriteU8(static_cast<uint8>((item->HoldsHeights() ? PatchDataHasHeights : 0u) |
                                          (item->HoldsAlpha() ? PatchDataHasAlpha : 0u)));
        writer.WriteU32LE(static_cast<uint32>(item->Size().x));
        writer.WriteU32LE(static_cast<uint32>(item->Size().y));
        for (const uint16 height : item->Heights()) {
            writer.WriteU16LE(height);
        }

        writer.WriteBytes(item->Weights());
        writer.WriteBytes(item->Alpha());
    }

    return writer.Status();
}

Result<TerrainPatchDataSet> TerrainPatchDataSet::Read(Span<const uint8> bytes) noexcept {
    using SetResult = Result<TerrainPatchDataSet>;
    TerrainPatchDataSet set;
    if (bytes.IsEmpty()) {
        return SetResult::Success(Move(set));
    }

    ByteReader reader(bytes);
    for (const uint8 expected : PatchDataMagic) {
        if (reader.ReadU8() != expected) {
            return SetResult::Failure(ErrorCode::CorruptData);
        }
    }

    const uint16 version = reader.ReadU16LE();
    if (reader.Failed() || version == 0) {
        return SetResult::Failure(ErrorCode::CorruptData);
    }

    if (version > Version) {
        return SetResult::Failure(ErrorCode::Unsupported);
    }

    const uint32 count = reader.ReadU32LE();
    if (reader.Failed()) {
        return SetResult::Failure(ErrorCode::CorruptData);
    }

    for (uint32 index = 0; index < count; ++index) {
        auto item = ReadPatchData(reader);
        if (!item) {
            return SetResult::Failure(item.Error());
        }

        if (!set.items_.IsEmpty() && !GuidLess(set.items_.Last()->Id(), item.Value()->Id())) {
            return SetResult::Failure(ErrorCode::CorruptData);
        }

        if (auto added = set.items_.TryPushBack(Move(item.Value())); !added) {
            return SetResult::Failure(added.Error());
        }
    }

    if (reader.Failed() || reader.Remaining() != 0) {
        return SetResult::Failure(ErrorCode::CorruptData);
    }

    return SetResult::Success(Move(set));
}

usize TerrainPatchDataSet::LowerBound(const Guid& id) const noexcept {
    usize low = 0;
    usize high = items_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (GuidLess(items_[middle]->Id(), id)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
