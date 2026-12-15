#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Navigation/NavAreaModifier.h>
#include <Navigation/NavAreaTable.h>
#include <Core/Text/Name.h>

namespace rocks {

// modifier 하나가 칠할 area 번호다(ResolveNavModifierAreas 결과). emits가 거짓이면 칠할 것이
// 없다(Default로 칠하고 바꾸기 없음 — 걸을 수 있는 span은 이미 Default다).
struct NavModifierAreas {
    uint8 area = NavAreaNull;
    int replaceArea = NavNoReplaceArea;
    bool emits = false;
};

// area·바꾸기 이름을 area 표 번호로 바꾼다(Docs/Design/Navigation 2.7.1절 — NavModifierVolume과
// nav 관여 컴포넌트 공용 규칙, UE AreaClass·AreaClassToReplace). 빈 area는 Null, 빈 바꾸기는
// 바꾸기 없음이다.
//
// 사용 예:
//   Result<NavModifierAreas> resolved = ResolveNavModifierAreas(areas, Name(), Name());
//   // resolved.Value().area == NavAreaNull, emits 참
//
// 오류(로그 없음 — 부른 쪽이 대상을 밝혀 Warning을 남긴다): 이름이 area 표에 없음(NotFound),
// 바꾸기가 Null·LowHeight(InvalidArgument — Null 바꾸기는 걸을 수 없게 된 span을 다시 걷게 하고
// LowHeight 표시는 없다, Navigation 2.6절).
ROCKS_NAVIGATION_API Result<NavModifierAreas>
ResolveNavModifierAreas(const NavAreaTable& areas, Name area, Name areaToReplace) noexcept;

} // namespace rocks
