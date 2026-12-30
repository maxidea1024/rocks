#pragma once

namespace rocks {

class NavAreaTable;
class NavCollectWarnings;
class World;
struct PhysicsSettings;

// nav 관여 컴포넌트가 area modifier를 낼 때 받는 수집 문맥이다(Docs/Design/Navigation 2.7.1절 —
// NavRelevantComponent::AppendNavigationModifiers). world는 컴포넌트의 World, areas는 그
// navigation의 area 표(이름 → 번호), physics는 쿠킹 convex 표면 정점을 꺼낼 물리 설정이다.
// warnings가 있으면 컴포넌트가 남기는 건너뜀 Warning을 대상마다 한 번으로 줄인다. null이면(시험·
// 도구가 AppendNavigationModifiers를 바로 부를 때) 건너뜀마다 Warning을 낸다.
//
// 사용 예:
//   Result<NavModifierAreas> resolved = ResolveNavModifierAreas(context.areas, area, replace);
//
// 수명: 부른 동안만 빌린다(참조를 쥐어 두지 않는다).
struct NavModifierCollectContext {
    World& world;
    const NavAreaTable& areas;
    const PhysicsSettings& physics;
    NavCollectWarnings* warnings = nullptr;
};

} // namespace rocks
