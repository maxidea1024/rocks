// 쿠킹한 지형 component의 byte 형식(Docs/Design/Terrain 9.7.3절).
#include <Terrain/Components/TerrainCookedComponentData.h>

#include <Base/NumericLimits.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks {

namespace {

constexpr usize CookedComponentMagicSize = 4;
constexpr uint8 CookedComponentMagic[CookedComponentMagicSize] = {'T', 'N', 'C', 'R'};
constexpr usize CookedComponentBlockBytes = 8;

bool CookedComponentWriteCount(ByteWriter& writer, usize count) noexcept {
    if (count > NumericLimits<uint32>::Max()) {
        return false;
    }

    writer.WriteU32LE(static_cast<uint32>(count));
    return true;
}

void CookedComponentWriteVector(ByteWriter& writer, const Vec3d& value) noexcept {
    writer.WriteF64LE(value.x);
    writer.WriteF64LE(value.y);
    writer.WriteF64LE(value.z);
}

Vec3d CookedComponentReadVector(ByteReader& reader) noexcept {
    Vec3d value;
    value.x = reader.ReadF64LE();
    value.y = reader.ReadF64LE();
    value.z = reader.ReadF64LE();
    return value;
}

// 길이와 byte를 읽어 out에 담는다. 모자란 입력은 reader가 기억한다.
Result<void> CookedComponentReadBytes(ByteReader& reader, Array<uint8>& out) noexcept {
    const uint32 count = reader.ReadU32LE();
    return out.TryAppend(reader.Take(count));
}

} // namespace

Result<void> TerrainCookedComponentData::TryWrite(Array<uint8>& out) const noexcept {
    ByteWriter writer(out);
    writer.WriteBytes(Span<const uint8>(CookedComponentMagic, CookedComponentMagicSize));
    writer.WriteU16LE(Version);
    writer.WriteU16LE(0);
    writer.WriteU32LE(static_cast<uint32>(componentSizeQuads));
    writer.WriteU32LE(static_cast<uint32>(subsectionSizeQuads));
    writer.WriteU32LE(static_cast<uint32>(numSubsections));
    CookedComponentWriteVector(writer, localBox.min);
    CookedComponentWriteVector(writer, localBox.max);
    bool counted = CookedComponentWriteCount(writer, mipToMipMaxDeltas.Size());
    for (const float delta : mipToMipMaxDeltas) {
        writer.WriteF32LE(delta);
    }

    counted = counted && CookedComponentWriteCount(writer, heightBlocks.Size());
    for (const Vec2& block : heightBlocks) {
        writer.WriteF32LE(block.x);
        writer.WriteF32LE(block.y);
    }

    counted = counted && CookedComponentWriteCount(writer, heightmap.Size());
    writer.WriteBytes(heightmap.View());
    counted = counted && CookedComponentWriteCount(writer, weightmaps.Size());
    for (const Array<uint8>& weightmap : weightmaps) {
        counted = counted && CookedComponentWriteCount(writer, weightmap.Size());
        writer.WriteBytes(weightmap.View());
    }

    counted = counted && CookedComponentWriteCount(writer, grassMap.Size());
    writer.WriteBytes(grassMap.View());
    return counted ? writer.Status() : Result<void>::Failure(ErrorCode::CapacityExceeded);
}

Result<TerrainCookedComponentData>
TerrainCookedComponentData::TryRead(Span<const uint8> bytes) noexcept {
    using ReadResult = Result<TerrainCookedComponentData>;
    ByteReader reader(bytes);
    for (const uint8 expected : CookedComponentMagic) {
        if (reader.ReadU8() != expected) {
            return ReadResult::Failure(ErrorCode::CorruptData);
        }
    }

    const uint16 version = reader.ReadU16LE();
    const uint16 reserved = reader.ReadU16LE();
    if (!reader.Failed() && version > Version) {
        return ReadResult::Failure(ErrorCode::Unsupported);
    }

    if (reader.Failed() || version != Version || reserved != 0) {
        return ReadResult::Failure(ErrorCode::CorruptData);
    }

    TerrainCookedComponentData data;
    data.componentSizeQuads = static_cast<int32>(reader.ReadU32LE());
    data.subsectionSizeQuads = static_cast<int32>(reader.ReadU32LE());
    data.numSubsections = static_cast<int32>(reader.ReadU32LE());
    data.localBox.min = CookedComponentReadVector(reader);
    data.localBox.max = CookedComponentReadVector(reader);
    // Box::IsValid는 유한한 값과 축마다 min <= max를 본다.
    if (reader.Failed() || !data.localBox.IsValid()) {
        return ReadResult::Failure(ErrorCode::CorruptData);
    }

    // 원소 수는 남은 byte보다 많을 수 없다. 할당하기 전에 본다.
    const uint32 deltaCount = reader.ReadU32LE();
    if (deltaCount > reader.Remaining() / sizeof(float)) {
        return ReadResult::Failure(ErrorCode::CorruptData);
    }

    if (auto sized = data.mipToMipMaxDeltas.TryResize(deltaCount); !sized) {
        return ReadResult::Failure(sized.Error());
    }

    bool finite = true;
    for (float& delta : data.mipToMipMaxDeltas) {
        delta = reader.ReadF32LE();
        finite = finite && math::IsFinite(delta);
    }

    const uint32 blockCount = reader.ReadU32LE();
    if (blockCount > reader.Remaining() / CookedComponentBlockBytes) {
        return ReadResult::Failure(ErrorCode::CorruptData);
    }

    if (auto sized = data.heightBlocks.TryResize(blockCount); !sized) {
        return ReadResult::Failure(sized.Error());
    }

    for (Vec2& block : data.heightBlocks) {
        block.x = reader.ReadF32LE();
        block.y = reader.ReadF32LE();
        finite = finite && math::IsFinite(block.x) && math::IsFinite(block.y);
    }

    if (!finite) {
        return ReadResult::Failure(ErrorCode::CorruptData);
    }

    if (auto read = CookedComponentReadBytes(reader, data.heightmap); !read) {
        return ReadResult::Failure(read.Error());
    }

    const uint32 weightmapCount = reader.ReadU32LE();
    for (uint32 index = 0; index < weightmapCount && !reader.Failed(); ++index) {
        Array<uint8> weightmap(TerrainAllocator());
        if (auto read = CookedComponentReadBytes(reader, weightmap); !read) {
            return ReadResult::Failure(read.Error());
        }

        if (auto added = data.weightmaps.TryPushBack(Move(weightmap)); !added) {
            return ReadResult::Failure(added.Error());
        }
    }

    if (auto read = CookedComponentReadBytes(reader, data.grassMap); !read) {
        return ReadResult::Failure(read.Error());
    }

    return !reader.Failed() && reader.AtEnd() ? ReadResult::Success(Move(data))
                                              : ReadResult::Failure(ErrorCode::CorruptData);
}

} // namespace rocks
