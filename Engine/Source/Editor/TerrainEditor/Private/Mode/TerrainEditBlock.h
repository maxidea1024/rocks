#pragma once

#include <Base/Types.h>

namespace rocks {

// 지금 지형 도구를 쓸 수 없는 까닭이다(Docs/Design/Terrain 7.9.4절 — UE ELandscapeEditingState).
enum class TerrainEditBlock : uint8 {
    // 쓸 수 있다.
    None,
    // 열린 레벨이 없다.
    NoLevel,
    // Tryout 중이다.
    Tryout,
    // 레벨에 지형이 없다. New는 쓸 수 있다.
    NoTerrain,
    // 지형의 주인 Terrain Actor가 열려 있지 않다. Add와 Delete를 쓸 수 없다.
    NoOwner
};

} // namespace rocks
