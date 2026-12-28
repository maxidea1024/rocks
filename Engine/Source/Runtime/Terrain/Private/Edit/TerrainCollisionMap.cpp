// 지형 머티리얼이 충돌을 바꾸는 값(Docs/Design/Terrain 4.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/NumericLimits.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Terrain/Edit/TerrainCollisionMap.h>
#include <Terrain/TerrainSizing.h>

namespace rocks {

namespace {

using CollisionMapResult = Result<SharedPtr<const TerrainCollisionMap>>;

// 해시 식을 고치면 올린다. 저장한 충돌이 모두 다시 만들어진다.
constexpr uint64 CollisionMapHashVersion = 1;

// 해시에 한 번에 넣는 차이 수다.
constexpr usize CollisionMapHashBlock = 256;

bool IsZeroOffset(Span<const int16> offsets) noexcept {
    for (const int16 offset : offsets) {
        if (offset != 0) {
            return false;
        }
    }

    return true;
}

void HashMapValue(ContentHasher& hasher, uint64 value) noexcept {
    uint8 bytes[sizeof(uint64)];
    for (usize index = 0; index < sizeof(bytes); ++index) {
        bytes[index] = static_cast<uint8>(value >> (index * 8));
    }

    hasher.Update(Span<const uint8>(bytes, sizeof(bytes)));
}

void HashMapOffsets(ContentHasher& hasher, Span<const int16> offsets) noexcept {
    HashMapValue(hasher, offsets.Size());
    uint8 bytes[CollisionMapHashBlock * sizeof(int16)];
    for (usize start = 0; start < offsets.Size(); start += CollisionMapHashBlock) {
        const usize count = math::Min(CollisionMapHashBlock, offsets.Size() - start);
        for (usize index = 0; index < count; ++index) {
            const uint16 value = static_cast<uint16>(offsets[start + index]);
            bytes[index * 2] = static_cast<uint8>(value);
            bytes[index * 2 + 1] = static_cast<uint8>(value >> 8);
        }

        hasher.Update(Span<const uint8>(bytes, count * sizeof(int16)));
    }
}

} // namespace

Result<Array<int16>> TerrainCollisionMap::HeightOffsets(Span<const uint16> moved,
                                                        Span<const uint16> base) noexcept {
    using Offsets = Result<Array<int16>>;
    if (moved.Size() != base.Size()) {
        return Offsets::Failure(ErrorCode::InvalidArgument);
    }

    Array<int16> offsets(TerrainAllocator());
    if (auto sized = offsets.TryResize(moved.Size()); !sized) {
        return Offsets::Failure(sized.Error());
    }

    for (usize index = 0; index < moved.Size(); ++index) {
        const int32 offset = static_cast<int32>(moved[index]) - static_cast<int32>(base[index]);
        offsets[index] =
            static_cast<int16>(math::Clamp(offset, static_cast<int32>(NumericLimits<int16>::Min()),
                                           static_cast<int32>(NumericLimits<int16>::Max())));
    }

    return Offsets::Success(Move(offsets));
}

CollisionMapResult TerrainCollisionMap::TryCreate(int32 componentSizeQuads,
                                                  Array<int16>&& heightOffsets,
                                                  Array<uint8>&& materialNumbers,
                                                  Array<AssetId>&& materials) noexcept {
    if (!TerrainSizing::IsValidComponentSizeQuads(componentSizeQuads)) {
        return CollisionMapResult::Failure(ErrorCode::InvalidArgument);
    }

    const usize side = static_cast<usize>(componentSizeQuads) + 1;
    const usize vertices = side * side;
    if ((!heightOffsets.IsEmpty() && heightOffsets.Size() != vertices) ||
        (!materialNumbers.IsEmpty() && materialNumbers.Size() != vertices) ||
        materialNumbers.IsEmpty() != materials.IsEmpty() ||
        materials.Size() > TerrainCollisionMaxOutputMaterials) {
        return CollisionMapResult::Failure(ErrorCode::InvalidArgument);
    }

    for (const uint8 number : materialNumbers) {
        if (number > materials.Size()) {
            return CollisionMapResult::Failure(ErrorCode::InvalidArgument);
        }
    }

    const bool isMoved = !IsZeroOffset(heightOffsets.View());
    if (!isMoved && materialNumbers.IsEmpty()) {
        return CollisionMapResult::Success(SharedPtr<const TerrainCollisionMap>{});
    }

    auto created = SharedPtr<TerrainCollisionMap>::TryMake(TerrainAllocator());
    if (!created) {
        return CollisionMapResult::Failure(created.Error());
    }

    TerrainCollisionMap& map = *created.Value();
    map.componentSizeQuads_ = componentSizeQuads;
    if (isMoved) {
        map.heightOffsets_ = Move(heightOffsets);
    }

    map.materialNumbers_ = Move(materialNumbers);
    map.materials_ = Move(materials);

    ContentHasher hasher;
    HashMapValue(hasher, CollisionMapHashVersion);
    HashMapValue(hasher, static_cast<uint64>(componentSizeQuads));
    HashMapOffsets(hasher, map.heightOffsets_.View());
    HashMapValue(hasher, map.materialNumbers_.Size());
    hasher.Update(map.materialNumbers_.View());
    HashMapValue(hasher, map.materials_.Size());
    for (const AssetId& material : map.materials_) {
        HashMapValue(hasher, material.value.high);
        HashMapValue(hasher, material.value.low);
    }

    map.hash_ = hasher.Finish();
    return CollisionMapResult::Success(SharedPtr<const TerrainCollisionMap>(Move(created.Value())));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
