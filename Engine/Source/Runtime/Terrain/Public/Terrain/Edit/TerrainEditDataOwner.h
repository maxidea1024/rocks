#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Math/IntVector.h>

namespace rocks {

// 편집 소스의 byte가 누구의 것인지다(Docs/Design/Terrain 2.3절 "byte 형식"). 레벨 본문을 풀지 않고
// 저장된 byte만 읽는 쪽(Polyte 메시 생성기 — 16.3절)이 component의 자리를 안다. 편집용으로 읽을
// 때는 component의 값이 진실이라 쓰지 않는다.
//
// 에디터 데이터 빌드에만 있다.
struct TerrainEditDataOwner {
    // component가 속한 지형이다(TerrainProxy::terrainGuid). null이면 모른다: World의 지형에
    // 등록하지 않은 component를 적었거나 판 7보다 앞선 byte다.
    Guid terrainGuid;
    // component의 자리다(TerrainComponent::sectionBase). terrainGuid가 null이면 뜻이 없다.
    IntVec2 sectionBase{};

    friend bool operator==(const TerrainEditDataOwner&,
                           const TerrainEditDataOwner&) noexcept = default;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
