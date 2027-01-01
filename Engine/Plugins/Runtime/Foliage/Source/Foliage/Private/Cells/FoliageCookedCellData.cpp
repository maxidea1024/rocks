#include <Foliage/Cells/FoliageCookedCellData.h>

#include <Base/NumericLimits.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VertexPacking.h>
#include <Core/Move.h>

namespace rocks {

namespace {

constexpr uint8 FoliageCookedMagic[] = {'F', 'O', 'L', 'C'};
constexpr usize FoliageCookedHeaderBytes =
    sizeof(FoliageCookedMagic) + sizeof(uint16) + sizeof(uint32);

void WriteCookedVector(ByteWriter& writer, const Vector3<float>& value) noexcept {
    writer.WriteF32LE(value.x);
    writer.WriteF32LE(value.y);
    writer.WriteF32LE(value.z);
}

Vector3<float> ReadCookedVector(ByteReader& reader) noexcept {
    Vector3<float> value{};
    value.x = reader.ReadF32LE();
    value.y = reader.ReadF32LE();
    value.z = reader.ReadF32LE();
    return value;
}

void WriteCookedColumns(ByteWriter& writer,
                        const Array<FoliageCookedInstance>& instances) noexcept {
    for (const FoliageCookedInstance& instance : instances) {
        WriteCookedVector(writer, instance.position);
    }

    for (const FoliageCookedInstance& instance : instances) {
        for (const int16 part : instance.rotation) {
            writer.WriteU16LE(static_cast<uint16>(part));
        }
    }

    for (const FoliageCookedInstance& instance : instances) {
        WriteCookedVector(writer, instance.scale);
    }

    for (const FoliageCookedInstance& instance : instances) {
        writer.WriteU16LE(instance.variation);
    }
}

// 거짓이면 값이 어긋났다.
bool ReadCookedColumns(ByteReader& reader, Array<FoliageCookedInstance>& instances) noexcept {
    bool isValid = true;
    for (FoliageCookedInstance& instance : instances) {
        instance.position = ReadCookedVector(reader);
        isValid = isValid && instance.position.IsFinite();
    }

    for (FoliageCookedInstance& instance : instances) {
        bool isTurn = false;
        for (int16& part : instance.rotation) {
            part = static_cast<int16>(reader.ReadU16LE());
            isTurn = isTurn || part != 0;
        }

        isValid = isValid && isTurn;
    }

    for (FoliageCookedInstance& instance : instances) {
        instance.scale = ReadCookedVector(reader);
        isValid = isValid && instance.scale.IsFinite();
    }

    for (FoliageCookedInstance& instance : instances) {
        instance.variation = reader.ReadU16LE();
    }

    return isValid && !reader.Failed();
}

} // namespace

FoliageCookedInstance FoliageCookedInstance::Of(const FoliagePlacedInstance& plant) noexcept {
    FoliageCookedInstance cooked;
    cooked.position = plant.position;
    cooked.rotation[0] = math::PackSnorm16(plant.rotation.x);
    cooked.rotation[1] = math::PackSnorm16(plant.rotation.y);
    cooked.rotation[2] = math::PackSnorm16(plant.rotation.z);
    cooked.rotation[3] = math::PackSnorm16(plant.rotation.w);
    cooked.scale = plant.scale;
    cooked.variation = plant.variation;
    return cooked;
}

FoliagePlacedInstance FoliageCookedInstance::ToPlaced() const noexcept {
    const float x = math::UnpackSnorm16(rotation[0]);
    const float y = math::UnpackSnorm16(rotation[1]);
    const float z = math::UnpackSnorm16(rotation[2]);
    const float w = math::UnpackSnorm16(rotation[3]);
    const float length = math::Sqrt(x * x + y * y + z * z + w * w);
    FoliagePlacedInstance plant;
    plant.position = position;
    if (length > 0.0f) {
        plant.rotation = Quaternion<float>(x / length, y / length, z / length, w / length);
    }

    plant.scale = scale;
    plant.variation = variation;
    return plant;
}

Result<void> FoliageCookedCellData::TryWrite(Span<const FoliageCookedBlock> blocks,
                                             Array<uint8>& out) noexcept {
    constexpr usize MaxCount = static_cast<usize>(NumericLimits<uint32>::Max());
    const usize start = out.Size();
    usize bytes = FoliageCookedHeaderBytes + blocks.Size() * sizeof(uint32);
    bool fits = blocks.Size() <= MaxCount;
    for (const FoliageCookedBlock& block : blocks) {
        fits = fits && block.instances.Size() <= MaxCount;
        bytes += block.instances.Size() * InstanceBytes;
    }

    if (!fits) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto reserved = out.TryReserve(start + bytes); !reserved) {
        return reserved;
    }

    ByteWriter writer(out);
    writer.WriteBytes(Span<const uint8>(FoliageCookedMagic));
    writer.WriteU16LE(Version);
    writer.WriteU32LE(static_cast<uint32>(blocks.Size()));
    for (const FoliageCookedBlock& block : blocks) {
        writer.WriteU32LE(static_cast<uint32>(block.instances.Size()));
    }

    for (const FoliageCookedBlock& block : blocks) {
        WriteCookedColumns(writer, block.instances);
    }

    if (auto status = writer.Status(); !status) {
        (void)out.TryResize(start);
        return status;
    }

    return Result<void>::Success();
}

Result<Array<FoliageCookedBlock>> FoliageCookedCellData::TryRead(Span<const uint8> bytes,
                                                                 usize blockCount) noexcept {
    using Out = Result<Array<FoliageCookedBlock>>;
    ByteReader reader(bytes);
    bool isKnown = true;
    for (const uint8 expected : FoliageCookedMagic) {
        isKnown = reader.ReadU8() == expected && isKnown;
    }

    // 쿠킹한 패키지의 판은 게임과 늘 같다. 다르면 섞인 것이다.
    isKnown = reader.ReadU16LE() == Version && isKnown;
    isKnown = reader.ReadU32LE() == blockCount && isKnown;
    if (!isKnown || reader.Failed() || blockCount > reader.Remaining() / sizeof(uint32)) {
        return Out::Failure(ErrorCode::CorruptData);
    }

    Array<uint32> counts(FoliageAllocator());
    Array<FoliageCookedBlock> blocks(FoliageAllocator());
    if (!counts.TryResize(blockCount) || !blocks.TryResize(blockCount)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32& count : counts) {
        count = reader.ReadU32LE();
    }

    for (usize index = 0; index < blockCount; ++index) {
        // 수를 믿고 할당하기 전에 남은 byte와 견준다.
        if (counts[index] > reader.Remaining() / InstanceBytes) {
            return Out::Failure(ErrorCode::CorruptData);
        }

        if (auto resized = blocks[index].instances.TryResize(counts[index]); !resized) {
            return Out::Failure(resized.Error());
        }

        if (!ReadCookedColumns(reader, blocks[index].instances)) {
            return Out::Failure(ErrorCode::CorruptData);
        }
    }

    return reader.AtEnd() ? Out::Success(Move(blocks)) : Out::Failure(ErrorCode::CorruptData);
}

} // namespace rocks
