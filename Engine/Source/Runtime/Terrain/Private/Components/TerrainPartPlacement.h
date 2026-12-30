#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class PrimitiveComponent;

namespace terrain {

// 주인 proxy 원점에서 지형 component의 상대 위치(quad 단위 — 주인 scale 전)다: (sectionBase −
// proxySectionBase, 0). 렌더·충돌 component가 같이 쓴다.
Vec3d ExpectedPartLocation(IntVec2 sectionBase, IntVec2 proxySectionBase) noexcept;

// 렌더·충돌 component의 등록 배치 규칙이다(Docs/Design/Terrain 2.2절 TN2b 세부·4.6절 1 — UE
// ULandscapeComponent PostLoad :1383–1395). 부모가 없으면 root에 붙이고, 다른 부모면 거부한다. 상대
// transform이 (sectionBase − proxySectionBase, 0)·회전 0·scale 1이 아니면 고치고 Warning을 남긴다.
// kind는 로그의 component 이름("Terrain component" 등)이다. 오류(Error 로그): root가 null이거나
// 다른 부모 InvalidArgument, 붙이기·transform 고치기의 오류.
Result<void> PlaceTerrainPart(PrimitiveComponent& part, StringView kind, ObjectHandle root,
                              IntVec2 sectionBase, IntVec2 proxySectionBase) noexcept;

} // namespace terrain
} // namespace rocks
