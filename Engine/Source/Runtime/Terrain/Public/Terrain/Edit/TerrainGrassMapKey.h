#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/Edit/TerrainComponentEditData.h>

namespace rocks {

// grass map의 생성 키를 만드는 입력이다(Docs/Design/Terrain 6.8.2절 "생성 키" — UE
// ULandscapeComponent::ComputeGrassMapGenerationHash). 이 값들이 같으면 grass map도 같다.
//
// 사용 예(머티리얼이 Meadow layer 하나를 읽는다):
//   const AssetId layers[] = {meadowLayer};
//   TerrainGrassMapKeyInput input{*component.EditData(), materialHash};
//   input.materialLayers = Span<const AssetId>(layers);
//   auto key = TerrainGrassMapKey(input);
//   if (key && key.Value() != component.EditData()->grass.key) { ... 다시 만든다 ... }
struct TerrainGrassMapKeyInput {
    // 병합이 끝난 편집 소스다. 병합한 높이와 weight, 구멍 weight를 읽는다.
    const TerrainComponentEditData& data;
    // component가 쓰는 머티리얼의 해시다: 인스턴스부터 부모까지의 내용과 정적 파라미터.
    ContentHash material;
    // 머티리얼이 읽는 칠 layer다. 순서와 겹침은 키를 바꾸지 않는다.
    Span<const AssetId> materialLayers;
    // 머티리얼이 world 변환에 기대면(WPO, world 위치, world 법선) component의 world 변환이다.
    // 기대지 않으면 null이다: 지형을 옮기거나 돌려도 다시 만들지 않는다.
    const Transform* placement = nullptr;
    // 머티리얼이 지형 법선을 읽는다(기울기로 나누는 grass). 가장자리 정점의 법선은 이웃 component의
    // 높이에서도 나오므로 이 component의 높이만으로는 바뀐 것을 모른다.
    bool readsNormals = false;
};

// 입력의 생성 키다. 칠하지 않은 layer와 모두 0인 layer는 같다. 구멍은 weight가 아니라 구멍인
// 칸을 본다(배치가 읽는 값이다). 오류: 구조가 어긋난 편집 소스는 InvalidArgument, 할당 실패는
// OutOfMemory다.
ROCKS_TERRAIN_API Result<ContentHash>
TerrainGrassMapKey(const TerrainGrassMapKeyInput& input) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
