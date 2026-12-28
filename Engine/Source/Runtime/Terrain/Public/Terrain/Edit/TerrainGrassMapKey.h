#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Terrain/Edit/TerrainComponentEditData.h>

namespace rocks {

// TerrainGrassMapKey의 판이다. 키 식을 고치면 올린다: 저장한 grass map이 모두 낡은 것이 되고, 쿠킹
// 키에 들어 이미 쿠킹한 레벨도 다시 본다.
inline constexpr uint32 TerrainGrassMapKeyVersion = 2;

// grass map의 생성 키를 만드는 입력이다(Docs/Design/Terrain 6.8.2절 "생성 키" — UE
// ULandscapeComponent::ComputeGrassMapGenerationHash). 이 값들이 같으면 grass map도 같다.
//
// 머티리얼이 무엇을 읽는지는 가려내지 않는다. 읽지 않는 layer를 칠해도 키가 바뀐다: component를 한
// 번 더 그릴 뿐이다.
//
// 사용 예:
//   auto material = TerrainGrassMaterial::Read(gather, materialAsset);
//   auto key = TerrainGrassMapKey({*component.EditData(), material.Value().hash, bakesHeight});
//   if (key && key.Value() != component.EditData()->grass.key) { ... 다시 만든다 ... }
struct TerrainGrassMapKeyInput {
    // 병합이 끝난 편집 소스다. 병합한 높이, 법선, weight를 읽는다.
    const TerrainComponentEditData& data;
    // component가 LOD 0에 그리는 머티리얼의 해시다(TerrainMaterial의 TerrainGrassMaterial).
    ContentHash material;
    // 지형이 World Position Offset을 충돌에 굽는지다(TerrainProxy::
    // bakeMaterialPositionOffsetIntoCollision — 4.7절). 함께 저장하는 충돌 map이 달라진다.
    bool bakesHeight = false;
};

// 입력의 생성 키다. 칠하지 않은 layer와 모두 0인 layer는 같다. 오류: 구조가 어긋난 편집 소스는
// InvalidArgument다.
ROCKS_TERRAIN_API Result<ContentHash>
TerrainGrassMapKey(const TerrainGrassMapKeyInput& input) noexcept;

// 레벨 안에서 component가 놓인 자리의 해시다. 머티리얼이 world 위치나 world 법선을 읽으면 자리가
// 바뀔 때 grass map도 바뀐다. 키와 따로 저장하고 에디터만 견준다: 품은 레벨은 쿠킹할 때 인스턴스의
// 자리로 옮겨진다. 같은 회전의 두 quaternion은 같은 해시다.
//
// 사용 예:
//   const bool moved = TerrainGrassMapPlacementKey(placement) != data.grass.placement;
ROCKS_TERRAIN_API ContentHash TerrainGrassMapPlacementKey(const Transform& placement) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
