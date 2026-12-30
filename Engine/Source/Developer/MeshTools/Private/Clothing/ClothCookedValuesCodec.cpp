#include <MeshTools/Clothing/ClothCookedValuesCodec.h>

#include <Base/NumericLimits.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Mesh/SkeletalMesh/Clothing/ClothRenderMappingCodec.h>

// 천 계산 값 byte 쓰기·읽기다(Docs/Design/ClothSimulation 8.10절).
namespace rocks {
namespace {

// tether 하나(kinematicIndex·dynamicIndex·referenceLength)의 byte 수다.
constexpr usize ClothCodecTetherBytes = 4 + 4 + 4;
// 고정부(버전·천 수)다.
constexpr usize ClothCodecFixedBytes = 4 + 4;

bool ClothCodecFits(usize count) noexcept {
    return count <= NumericLimits<uint32>::Max();
}

bool ClothCodecLodFits(const ClothingLod& lod) noexcept {
    const ClothSimMesh& mesh = lod.simMesh;
    return ClothCodecFits(mesh.selfCollisionVertices.Size()) &&
           ClothCodecFits(mesh.euclideanTethers.tethers.Size()) &&
           ClothCodecFits(mesh.euclideanTethers.batchStarts.Size()) &&
           ClothCodecFits(mesh.geodesicTethers.tethers.Size()) &&
           ClothCodecFits(mesh.geodesicTethers.batchStarts.Size()) &&
           ClothCodecFits(lod.transitionUpSkinData.Size()) &&
           ClothCodecFits(lod.transitionDownSkinData.Size());
}

void ClothCodecPutTethers(ByteWriter& writer, const ClothTethers& tethers) noexcept {
    writer.WriteU32LE(static_cast<uint32>(tethers.tethers.Size()));
    for (const ClothTether& tether : tethers.tethers) {
        writer.WriteU32LE(static_cast<uint32>(tether.kinematicIndex));
        writer.WriteU32LE(static_cast<uint32>(tether.dynamicIndex));
        writer.WriteF32LE(tether.referenceLength);
    }

    writer.WriteU32LE(static_cast<uint32>(tethers.batchStarts.Size()));
    for (const uint32 start : tethers.batchStarts) {
        writer.WriteU32LE(start);
    }
}

void ClothCodecPutMappings(ByteWriter& writer, Span<const ClothRenderMapping> mappings) noexcept {
    writer.WriteU32LE(static_cast<uint32>(mappings.Size()));
    uint8 bytes[ClothRenderMappingBytes];
    for (const ClothRenderMapping& mapping : mappings) {
        WriteClothRenderMapping(mapping, bytes);
        writer.WriteBytes(Span<const uint8>(bytes, ClothRenderMappingBytes));
    }
}

// 목록 수 하나를 읽는다(원소 elementBytes byte가 남은 byte 안에 들어가야 한다 — 손상 byte로 큰
// 할당을 하지 않게).
Result<uint32> ClothCodecCount(ByteReader& reader, usize elementBytes) noexcept {
    const uint32 count = reader.ReadU32LE();
    if (reader.Failed() || reader.Remaining() / elementBytes < count) {
        return Result<uint32>::Failure(ErrorCode::CorruptData);
    }

    return Result<uint32>::Success(count);
}

Result<void> ClothCodecReadInt32s(ByteReader& reader, Array<int32>& out) noexcept {
    auto count = ClothCodecCount(reader, sizeof(int32));
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    if (auto resized = out.TryResize(count.Value()); !resized) {
        return resized;
    }

    for (int32& value : out) {
        value = static_cast<int32>(reader.ReadU32LE());
    }

    return Result<void>::Success();
}

Result<void> ClothCodecReadTethers(ByteReader& reader, ClothTethers& out) noexcept {
    auto count = ClothCodecCount(reader, ClothCodecTetherBytes);
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    if (auto resized = out.tethers.TryResize(count.Value()); !resized) {
        return resized;
    }

    for (ClothTether& tether : out.tethers) {
        tether.kinematicIndex = static_cast<int32>(reader.ReadU32LE());
        tether.dynamicIndex = static_cast<int32>(reader.ReadU32LE());
        tether.referenceLength = reader.ReadF32LE();
    }

    auto batches = ClothCodecCount(reader, sizeof(uint32));
    if (!batches) {
        return Result<void>::Failure(batches.Error());
    }

    if (auto resized = out.batchStarts.TryResize(batches.Value()); !resized) {
        return resized;
    }

    for (uint32& start : out.batchStarts) {
        start = reader.ReadU32LE();
    }

    return Result<void>::Success();
}

Result<void> ClothCodecReadMappings(ByteReader& reader, Array<ClothRenderMapping>& out) noexcept {
    auto count = ClothCodecCount(reader, ClothRenderMappingBytes);
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    if (auto resized = out.TryResize(count.Value()); !resized) {
        return resized;
    }

    for (ClothRenderMapping& mapping : out) {
        const Span<const uint8> bytes = reader.Take(ClothRenderMappingBytes);
        if (!IsClothRenderMappingPaddingZero(bytes.Data())) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        mapping = ReadClothRenderMapping(bytes.Data());
    }

    return Result<void>::Success();
}

} // namespace

Result<void> WriteClothCookedValues(Span<const ClothingData* const> cloths,
                                    Span<const bool> mappingDegenerate,
                                    Array<uint8>& out) noexcept {
    out.Clear();
    if (cloths.Size() != mappingDegenerate.Size() || !ClothCodecFits(cloths.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const ClothingData* cloth : cloths) {
        if (cloth == nullptr || !ClothCodecFits(cloth->lods.Size())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const ClothingLod& lod : cloth->lods) {
            if (!ClothCodecLodFits(lod)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    ByteWriter writer(out);
    writer.WriteU32LE(ClothCookedValuesVersion);
    writer.WriteU32LE(static_cast<uint32>(cloths.Size()));
    for (usize index = 0; index < cloths.Size(); ++index) {
        const ClothingData& cloth = *cloths[index];
        writer.WriteU32LE(static_cast<uint32>(cloth.lods.Size()));
        for (const ClothingLod& lod : cloth.lods) {
            const ClothSimMesh& mesh = lod.simMesh;
            writer.WriteU32LE(static_cast<uint32>(mesh.selfCollisionVertices.Size()));
            for (const int32 vertex : mesh.selfCollisionVertices) {
                writer.WriteU32LE(static_cast<uint32>(vertex));
            }

            ClothCodecPutTethers(writer, mesh.euclideanTethers);
            ClothCodecPutTethers(writer, mesh.geodesicTethers);
            ClothCodecPutMappings(writer, lod.transitionUpSkinData.View());
            ClothCodecPutMappings(writer, lod.transitionDownSkinData.View());
        }

        writer.WriteU8(mappingDegenerate[index] ? 1 : 0);
    }

    if (auto status = writer.Status(); !status) {
        out.Clear();
        return status;
    }

    return Result<void>::Success();
}

Result<void> ReadClothCookedValues(Span<const uint8> bytes, Span<ClothingData* const> cloths,
                                   Array<bool>& mappingDegenerate) noexcept {
    mappingDegenerate.Clear();
    for (const ClothingData* cloth : cloths) {
        if (cloth == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    ByteReader reader(bytes);
    if (bytes.Size() < ClothCodecFixedBytes || reader.ReadU32LE() != ClothCookedValuesVersion ||
        reader.ReadU32LE() != cloths.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto reserved = mappingDegenerate.TryReserve(cloths.Size()); !reserved) {
        return reserved;
    }

    for (ClothingData* cloth : cloths) {
        if (reader.ReadU32LE() != cloth->lods.Size() || reader.Failed()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        for (ClothingLod& lod : cloth->lods) {
            ClothSimMesh& mesh = lod.simMesh;
            if (auto read = ClothCodecReadInt32s(reader, mesh.selfCollisionVertices); !read) {
                return read;
            }

            if (auto read = ClothCodecReadTethers(reader, mesh.euclideanTethers); !read) {
                return read;
            }

            if (auto read = ClothCodecReadTethers(reader, mesh.geodesicTethers); !read) {
                return read;
            }

            if (auto read = ClothCodecReadMappings(reader, lod.transitionUpSkinData); !read) {
                return read;
            }

            if (auto read = ClothCodecReadMappings(reader, lod.transitionDownSkinData); !read) {
                return read;
            }
        }

        const uint8 degenerate = reader.ReadU8();
        if (reader.Failed() || degenerate > 1) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        (void)mappingDegenerate.TryPushBack(degenerate == 1);
    }

    return reader.Failed() || reader.Remaining() != 0
               ? Result<void>::Failure(ErrorCode::CorruptData)
               : Result<void>::Success();
}

} // namespace rocks
