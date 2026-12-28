#pragma once

#include <Core/Text/StringView.h>
#include <Terrain/Actors/TerrainSharedPropertyKind.h>

namespace rocks {

// 지형 공유 속성 테이블의 항목 하나다(Docs/Design/Terrain 2.2절 TN2b2a·2.5절 테이블). name은
// TerrainProxy 필드 이름(리플렉션 필드 이름과 같다 — 정적 문자열이라 수명 걱정이 없다)이고 kind는
// 상속·덮어쓰기 가능이다. 테이블은 TerrainSharedProperties()가 준다. 예: for (const
// TerrainSharedProperty& property : TerrainSharedProperties()) { ... }
struct TerrainSharedProperty {
    StringView name;
    TerrainSharedPropertyKind kind = TerrainSharedPropertyKind::Inherited;
};

} // namespace rocks
