#pragma once

#include <Base/Types.h>

namespace rocks {

// World가 navigation system에 알리는 Primitive 바뀜이다(Docs/Design/Navigation 2.5절 NV4 — UE
// FNavigationSystem::OnComponentRegistered·OnComponentUnregistered·UpdateComponentData·
// SceneComponent 이동의 UpdateNavigationData).
//
// 사용 예(NavigationSystem 구현):
//   void OnNavigationElementChanged(PrimitiveComponent& primitive,
//                                   NavElementChange change) noexcept override {
//       if (change == NavElementChange::Registered) {
//           primitive.SetNavigationTrackTag(primitive.IsNavigationRelevant() ? 1 : 0);
//       }
//   }
enum class NavElementChange : uint8 {
    // 등록이 끝났다(OnRegister 끝 — 관여 여부와 관계없이 모든 Primitive).
    Registered,
    // 등록을 푼다(OnUnregister 처음 — 받은 뒤 World가 navigationTracked를 끈다).
    Unregistered,
    // 월드 transform이 바뀌었다(navigationTracked가 참일 때만 — 부착 자식도 각자 받는다).
    Moved,
    // 관여나 수집 결과를 바꿀 수 있는 값이 바뀌었다(형상 크기·메시 읽기 끝·충돌 설정·
    // canEverAffectNavigation·동적 장애물·NavModifierVolume area).
    DataChanged,
};

} // namespace rocks
