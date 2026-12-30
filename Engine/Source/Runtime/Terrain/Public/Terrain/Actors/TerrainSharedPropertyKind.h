#pragma once

#include <Base/Types.h>

namespace rocks {

// 지형 공유 속성의 종류다(Docs/Design/Terrain 2.5절 표 — UE meta LandscapeInherited·
// LandscapeOverridable, L/Classes/LandscapeProxy.h). 공유 속성 복사(CopyTerrainSharedProperties)가
// region에 주인 값을 쓸지 정한다.
// - Inherited: region은 늘 주인 값이다(복사가 덮는다).
// - Overridable: region이 덮어쓸 수 있다(TerrainRegion::overriddenSharedProperties에 이름이 있으면
//   복사가 건너뛴다).
// 예: if (property.kind == TerrainSharedPropertyKind::Inherited) { /* 주인 값만 */ }
enum class TerrainSharedPropertyKind : uint8 {
    Inherited,
    Overridable
};

} // namespace rocks
