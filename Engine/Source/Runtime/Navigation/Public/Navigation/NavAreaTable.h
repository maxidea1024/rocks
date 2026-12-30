#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Navigation/NavAreaDefinition.h>

namespace rocks {

class NamePool;

// area 번호 수다(UE RECAST_MAX_AREAS — Recast area는 6 bit).
inline constexpr usize NavMaxAreas = 64;
// 기본 area 번호다(UE RECAST_NULL_AREA·RECAST_LOW_AREA·RECAST_DEFAULT_AREA — Docs/Design/Navigation
// 3.6절). Obstacle은 UE GetNewAreaID가 주는 첫 빈 번호다.
inline constexpr uint8 NavAreaNull = 0;
inline constexpr uint8 NavAreaObstacle = 1;
inline constexpr uint8 NavAreaLowHeight = 62;
inline constexpr uint8 NavAreaDefault = 63;
// 프로젝트 area 번호는 설정 순서로 여기부터 61까지다.
inline constexpr uint8 NavFirstProjectArea = 2;
inline constexpr usize NavMaxProjectAreas = 60;
// 기본 area 이름이다(UE 클래스 이름에서 NavArea_를 뺀 것).
inline constexpr const char* NavAreaNullName = "Null";
inline constexpr const char* NavAreaObstacleName = "Obstacle";
inline constexpr const char* NavAreaLowHeightName = "LowHeight";
inline constexpr const char* NavAreaDefaultName = "Default";
// 기본 area 비용이다(UE NavArea_Obstacle·NavArea_LowHeight 생성자 — BIG_NUMBER는 3.4e38).
inline constexpr float NavObstacleAreaCost = 1000000.0f;
inline constexpr float NavLowHeightAreaCost = 3.4e+38f;

// area 번호 → 정의 표다(Docs/Design/Navigation 3.6절 NV3a). 빌드가 받아 navmesh가 사본을 쥔다(기본
// filter·filter 이름 해석). 할당하지 않는 값이라 복사·이동이 자유롭다.
//
// 사용 예:
//   auto table = NavAreaTable::Create(&names, settings.areas.View());
//   if (!table) { ... }                       // InvalidArgument — 설정 검사 실패
//   const int road = table.Value().Find(roadName); // −1이면 없음
//
// 스레드: 만든 뒤에는 읽기만 하므로 여러 스레드가 같이 읽어도 된다.
class ROCKS_NAVIGATION_API NavAreaTable {
public:
    // 기본 area 넷만 있는 표다(이름 없음 — 이름으로 찾을 수 없다).
    NavAreaTable() noexcept;

    // 기본 area 넷과 project area를 담은 표를 만든다. names가 있으면 기본 area 이름을 그 pool에
    // 넣는다(없으면 기본 area는 이름으로 찾을 수 없다). project area 이름이 기본 이름과 같은지는
    // pool로 보므로 project area가 있으면 names가 있어야 한다. 오류: InvalidArgument
    // (ValidateProject 실패, 기본 이름을 쓴 project area, project area가 있는데 names 없음 —
    // Warning), names intern 실패의 오류.
    static Result<NavAreaTable> Create(NamePool* names,
                                       Span<const NavAreaDefinition> project) noexcept;

    // project area 목록을 검사한다: 60개 이하, 이름이 비지 않고 겹치지 않음, 비용이 0 이상 유한.
    // 기본 이름과 겹침은 pool이 필요해 Create가 본다. 오류: InvalidArgument(Warning).
    static Result<void> ValidateProject(Span<const NavAreaDefinition> project) noexcept;

    // 번호에 area가 있는지다.
    bool IsDefined(usize area) const noexcept {
        return area < NavMaxAreas && defined_[area];
    }

    // area 정의다. 전제: IsDefined(area).
    const NavAreaDefinition& Definition(usize area) const noexcept {
        return areas_[area];
    }

    // 이름의 area 번호다(없거나 None이면 −1).
    int Find(Name name) const noexcept;

    // area 이동 비용·진입 비용·flag다(없는 번호는 Null과 같다 — 비용 FLT_MAX, flag 0).
    float TravelCost(usize area) const noexcept;
    float EnteringCost(usize area) const noexcept;
    uint16 Flags(usize area) const noexcept;
    // 디버그 표시의 색이다. 없는 번호는 빨강이다.
    Color DrawColor(usize area) const noexcept;

private:
    NavAreaDefinition areas_[NavMaxAreas];
    bool defined_[NavMaxAreas] = {};
};

} // namespace rocks
