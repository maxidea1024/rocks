#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/Color.h>
#include <Platform/Memory.h>
#include <TerrainTools/Display/TerrainDisplayMaterial.h>
#include <TerrainTools/Display/TerrainDisplayMaterials.h>

namespace rocks::terrain {

// 표시 런타임 머티리얼 하나의 값이다(Docs/Design/Terrain 7.8.4절). 값이 모두 같으면 한 머티리얼을
// 나누어 쓴다. 순서는 TerrainDisplayMaterialInfo의 이름 순서이고, 수만큼만 정한다(나머지는 에셋의
// 기본값).
struct TerrainDisplayMaterialKey {
    static constexpr usize MaxScalars = 4;
    static constexpr usize MaxTextures = 3;

    TerrainDisplayMaterial material = TerrainDisplayMaterial::FlatColor;
    usize vectorCount = 0;
    LinearColor vectors[TerrainDisplayMaterials::MaxUsageColors]{};
    usize scalarCount = 0;
    float scalars[MaxScalars]{};
    usize textureCount = 0;
    // null이면 그 자리는 에셋의 기본 텍스처다.
    SlotHandle textures[MaxTextures]{};
    // 텍스처를 만든 렌더 연결이다. 연결이 바뀌면 삽입 텍스처 값이 지워지고 handle이 되풀이될 수
    // 있어, 같은 handle이라도 다른 값으로 센다. 텍스처가 없으면 0이다.
    uint64 connection = 0;

    bool operator==(const TerrainDisplayMaterialKey&) const noexcept = default;
};

} // namespace rocks::terrain

namespace rocks {

template <>
struct Hash<terrain::TerrainDisplayMaterialKey> {
    uint64 operator()(const terrain::TerrainDisplayMaterialKey& key) const noexcept {
        uint64 hash = HashCombine(MixHash(static_cast<uint64>(key.material)), key.connection);
        for (usize index = 0; index < key.vectorCount; ++index) {
            const LinearColor& value = key.vectors[index];
            hash = HashCombine(hash, Bits(value.r, value.g));
            hash = HashCombine(hash, Bits(value.b, value.a));
        }

        for (usize index = 0; index < key.scalarCount; ++index) {
            hash = HashCombine(hash, Bits(key.scalars[index], 0.0f));
        }

        for (usize index = 0; index < key.textureCount; ++index) {
            const SlotHandle texture = key.textures[index];
            hash =
                HashCombine(hash, (static_cast<uint64>(texture.generation) << 32) | texture.index);
        }

        return hash;
    }

private:
    // −0과 +0은 같은 값이므로 0을 더해 부호를 지운다.
    static uint64 Bits(float left, float right) noexcept {
        return (static_cast<uint64>(platform::BitCast<uint32>(left + 0.0f)) << 32) |
               platform::BitCast<uint32>(right + 0.0f);
    }
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
