#include <Mesh/SkeletalMesh/Clothing/ClothRenderMappingCodec.h>

#include <Base/Endian.h>
#include <Platform/Memory.h>

// 렌더 매핑 64 byte 읽기·쓰기다(Docs/Design/ClothSimulation 7.7.3절).
namespace rocks {
namespace {

// 칸 시작 byte다(UE FMeshToMeshVertData 칸 순서).
constexpr usize ClothMappingPositionAt = 0;
constexpr usize ClothMappingNormalAt = 16;
constexpr usize ClothMappingTangentAt = 32;
constexpr usize ClothMappingIndicesAt = 48;
constexpr usize ClothMappingWeightAt = 56;
constexpr usize ClothMappingPaddingAt = 60;
constexpr usize ClothMappingFloatBytes = sizeof(float);
constexpr usize ClothMappingIndexBytes = sizeof(uint16);
static_assert(ClothMappingPaddingAt + ClothMappingFloatBytes == ClothRenderMappingBytes);

void ClothMappingStoreFloat(uint8* out, float value) noexcept {
    StoreLittleEndian<uint32>(out, platform::BitCast<uint32>(value));
}

float ClothMappingLoadFloat(const uint8* bytes) noexcept {
    return platform::BitCast<float>(LoadLittleEndian<uint32>(bytes));
}

void ClothMappingStoreVec4(uint8* out, const Vec4& value) noexcept {
    ClothMappingStoreFloat(out, value.x);
    ClothMappingStoreFloat(out + ClothMappingFloatBytes, value.y);
    ClothMappingStoreFloat(out + 2 * ClothMappingFloatBytes, value.z);
    ClothMappingStoreFloat(out + 3 * ClothMappingFloatBytes, value.w);
}

Vec4 ClothMappingLoadVec4(const uint8* bytes) noexcept {
    return Vec4(ClothMappingLoadFloat(bytes), ClothMappingLoadFloat(bytes + ClothMappingFloatBytes),
                ClothMappingLoadFloat(bytes + 2 * ClothMappingFloatBytes),
                ClothMappingLoadFloat(bytes + 3 * ClothMappingFloatBytes));
}

} // namespace

void WriteClothRenderMapping(const ClothRenderMapping& mapping, uint8* out) noexcept {
    ClothMappingStoreVec4(out + ClothMappingPositionAt, mapping.positionBaryCoordsAndDist);
    ClothMappingStoreVec4(out + ClothMappingNormalAt, mapping.normalBaryCoordsAndDist);
    ClothMappingStoreVec4(out + ClothMappingTangentAt, mapping.tangentBaryCoordsAndDist);
    for (uint32 slot = 0; slot < ClothRenderMappingIndexSlots; ++slot) {
        StoreLittleEndian<uint16>(out + ClothMappingIndicesAt + slot * ClothMappingIndexBytes,
                                  mapping.sourceIndices[slot]);
    }

    ClothMappingStoreFloat(out + ClothMappingWeightAt, mapping.weight);
    StoreLittleEndian<uint32>(out + ClothMappingPaddingAt, 0);
}

ClothRenderMapping ReadClothRenderMapping(const uint8* bytes) noexcept {
    ClothRenderMapping mapping;
    mapping.positionBaryCoordsAndDist = ClothMappingLoadVec4(bytes + ClothMappingPositionAt);
    mapping.normalBaryCoordsAndDist = ClothMappingLoadVec4(bytes + ClothMappingNormalAt);
    mapping.tangentBaryCoordsAndDist = ClothMappingLoadVec4(bytes + ClothMappingTangentAt);
    for (uint32 slot = 0; slot < ClothRenderMappingIndexSlots; ++slot) {
        mapping.sourceIndices[slot] =
            LoadLittleEndian<uint16>(bytes + ClothMappingIndicesAt + slot * ClothMappingIndexBytes);
    }

    mapping.weight = ClothMappingLoadFloat(bytes + ClothMappingWeightAt);
    return mapping;
}

bool IsClothRenderMappingPaddingZero(const uint8* bytes) noexcept {
    return LoadLittleEndian<uint32>(bytes + ClothMappingPaddingAt) == 0;
}

} // namespace rocks
