#include <Foliage/Cells/FoliageEditDataFormat.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/NumericLimits.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Move.h>

namespace rocks {

namespace {

constexpr uint8 FoliageEditMagic[] = {'F', 'O', 'L', 'E'};
constexpr usize FoliageEditHeaderBytes = sizeof(FoliageEditMagic) + sizeof(uint16) + sizeof(uint32);
constexpr usize FoliageEditBlockBytes = 2 * sizeof(uint32) + sizeof(uint8);
// 열 깃발과 볼륨 번호가 생긴 판이다.
constexpr uint16 FoliageVolumesVersion = 2;

void WriteFoliageVector(ByteWriter& writer, const Vector3<float>& value) noexcept {
    writer.WriteF32LE(value.x);
    writer.WriteF32LE(value.y);
    writer.WriteF32LE(value.z);
}

void WriteFoliageRotation(ByteWriter& writer, const Quaternion<float>& value) noexcept {
    writer.WriteF32LE(value.x);
    writer.WriteF32LE(value.y);
    writer.WriteF32LE(value.z);
    writer.WriteF32LE(value.w);
}

Vector3<float> ReadFoliageVector(ByteReader& reader) noexcept {
    Vector3<float> value{};
    value.x = reader.ReadF32LE();
    value.y = reader.ReadF32LE();
    value.z = reader.ReadF32LE();
    return value;
}

Quaternion<float> ReadFoliageRotation(ByteReader& reader) noexcept {
    Quaternion<float> value = Quaternion<float>::Identity();
    value.x = reader.ReadF32LE();
    value.y = reader.ReadF32LE();
    value.z = reader.ReadF32LE();
    value.w = reader.ReadF32LE();
    return value;
}

bool HasFoliageVolumes(const FoliageEditBlock& block) noexcept {
    for (const FoliageInstance& instance : block.instances) {
        if (instance.volume != FoliageInstance::NoVolume) {
            return true;
        }
    }

    return false;
}

void WriteFoliageBlock(ByteWriter& writer, const FoliageEditBlock& block,
                       FoliageEditTables tables) noexcept {
    const bool hasVolumes = tables == FoliageEditTables::Moved && HasFoliageVolumes(block);
    writer.WriteU32LE(block.nextId);
    writer.WriteU32LE(static_cast<uint32>(block.instances.Size()));
    writer.WriteU8(hasVolumes ? FoliageEditDataFormat::HasVolumes : uint8{0});
    for (const FoliageInstance& instance : block.instances) {
        writer.WriteU32LE(instance.id);
    }

    for (const FoliageInstance& instance : block.instances) {
        WriteFoliageVector(writer, instance.position);
    }

    for (const FoliageInstance& instance : block.instances) {
        WriteFoliageRotation(writer, instance.rotation);
    }

    for (const FoliageInstance& instance : block.instances) {
        WriteFoliageRotation(writer, instance.preAlignRotation);
    }

    for (const FoliageInstance& instance : block.instances) {
        WriteFoliageVector(writer, instance.scale);
    }

    for (const FoliageInstance& instance : block.instances) {
        writer.WriteF32LE(instance.zOffset);
    }

    for (const FoliageInstance& instance : block.instances) {
        writer.WriteU32LE(instance.flags);
    }

    for (const FoliageInstance& instance : block.instances) {
        writer.WriteU32LE(tables == FoliageEditTables::Moved ? instance.base
                                                             : FoliageInstance::NoBase);
    }

    if (!hasVolumes) {
        return;
    }

    for (const FoliageInstance& instance : block.instances) {
        writer.WriteU32LE(instance.volume);
    }
}

void ReadFoliageColumns(ByteReader& reader, bool hasVolumes,
                        Array<FoliageInstance>& instances) noexcept {
    for (FoliageInstance& instance : instances) {
        instance.id = reader.ReadU32LE();
    }

    for (FoliageInstance& instance : instances) {
        instance.position = ReadFoliageVector(reader);
    }

    for (FoliageInstance& instance : instances) {
        instance.rotation = ReadFoliageRotation(reader);
    }

    for (FoliageInstance& instance : instances) {
        instance.preAlignRotation = ReadFoliageRotation(reader);
    }

    for (FoliageInstance& instance : instances) {
        instance.scale = ReadFoliageVector(reader);
    }

    for (FoliageInstance& instance : instances) {
        instance.zOffset = reader.ReadF32LE();
    }

    for (FoliageInstance& instance : instances) {
        instance.flags = reader.ReadU32LE();
    }

    for (FoliageInstance& instance : instances) {
        instance.base = reader.ReadU32LE();
    }

    if (!hasVolumes) {
        return;
    }

    for (FoliageInstance& instance : instances) {
        instance.volume = reader.ReadU32LE();
    }
}

Result<void> ReadFoliageBlock(ByteReader& reader, uint16 version, usize baseCount,
                              usize volumeCount, FoliageEditBlock& block) noexcept {
    const auto corrupt = []() noexcept { return Result<void>::Failure(ErrorCode::CorruptData); };
    block.nextId = reader.ReadU32LE();
    const uint32 count = reader.ReadU32LE();
    const uint8 columns = version >= FoliageVolumesVersion ? reader.ReadU8() : uint8{0};
    const bool hasVolumes = (columns & FoliageEditDataFormat::HasVolumes) != 0;
    const usize instanceBytes = FoliageEditDataFormat::InstanceBytes +
                                (hasVolumes ? FoliageEditDataFormat::VolumeBytes : 0);
    // 수를 믿고 할당하기 전에 남은 byte와 견준다.
    if (reader.Failed() || block.nextId < FoliageEditBlock::FirstId ||
        (columns & ~FoliageEditDataFormat::HasVolumes) != 0 ||
        count > reader.Remaining() / instanceBytes) {
        return corrupt();
    }

    if (auto resized = block.instances.TryResize(count); !resized) {
        return resized;
    }

    ReadFoliageColumns(reader, hasVolumes, block.instances);
    uint32 previous = 0;
    for (const FoliageInstance& instance : block.instances) {
        if (instance.id <= previous || instance.id >= block.nextId ||
            !instance.Validate(baseCount, volumeCount)) {
            return corrupt();
        }

        previous = instance.id;
    }

    return reader.Failed() ? corrupt() : Result<void>::Success();
}

} // namespace

Result<void> FoliageEditDataFormat::TryWrite(Span<const FoliageEditBlock> blocks, Array<uint8>& out,
                                             FoliageEditTables tables) noexcept {
    constexpr usize MaxCount = static_cast<usize>(NumericLimits<uint32>::Max());
    const usize start = out.Size();
    usize bytes = FoliageEditHeaderBytes;
    bool fits = blocks.Size() <= MaxCount;
    for (const FoliageEditBlock& block : blocks) {
        fits = fits && block.instances.Size() <= MaxCount;
        bytes +=
            FoliageEditBlockBytes +
            block.instances.Size() * (InstanceBytes + (HasFoliageVolumes(block) ? VolumeBytes : 0));
    }

    if (!fits) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto reserved = out.TryReserve(start + bytes); !reserved) {
        return reserved;
    }

    ByteWriter writer(out);
    writer.WriteBytes(Span<const uint8>(FoliageEditMagic));
    writer.WriteU16LE(Version);
    writer.WriteU32LE(static_cast<uint32>(blocks.Size()));
    for (const FoliageEditBlock& block : blocks) {
        WriteFoliageBlock(writer, block, tables);
    }

    if (auto status = writer.Status(); !status) {
        (void)out.TryResize(start);
        return status;
    }

    return Result<void>::Success();
}

Result<Array<FoliageEditBlock>> FoliageEditDataFormat::TryRead(Span<const uint8> bytes,
                                                               usize blockCount, usize baseCount,
                                                               usize volumeCount) noexcept {
    using Out = Result<Array<FoliageEditBlock>>;
    ByteReader reader(bytes);
    for (const uint8 expected : FoliageEditMagic) {
        if (reader.ReadU8() != expected) {
            return Out::Failure(ErrorCode::CorruptData);
        }
    }

    const uint16 version = reader.ReadU16LE();
    if (reader.Failed() || version == 0) {
        return Out::Failure(ErrorCode::CorruptData);
    }

    if (version > Version) {
        return Out::Failure(ErrorCode::Unsupported);
    }

    const uint32 stored = reader.ReadU32LE();
    if (reader.Failed() || stored != blockCount) {
        return Out::Failure(ErrorCode::CorruptData);
    }

    Array<FoliageEditBlock> blocks(FoliageAllocator());
    if (auto resized = blocks.TryResize(blockCount); !resized) {
        return Out::Failure(resized.Error());
    }

    for (FoliageEditBlock& block : blocks) {
        if (auto read = ReadFoliageBlock(reader, version, baseCount, volumeCount, block); !read) {
            return Out::Failure(read.Error());
        }
    }

    if (!reader.AtEnd()) {
        return Out::Failure(ErrorCode::CorruptData);
    }

    return Out::Success(Move(blocks));
}

} // namespace rocks

#endif
