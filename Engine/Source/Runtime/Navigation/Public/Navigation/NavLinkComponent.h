#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Meta/Annotations.h>
#include <Navigation/NavLink.h>
#include <World/Primitives/PrimitiveComponent.h>

namespace rocks {

// navmesh에 off-mesh link를 내는 컴포넌트다(Docs/Design/Navigation 6.3.2절 — UE UNavLinkComponent).
// links의 점은 이 컴포넌트 공간 값이다. 충돌이 없고(NoCollision) navigation 형상이 아니며
// modifier로 다룬다: DynamicModifiersOnly·Dynamic이면 놓기·옮기기·지우기·SetLinks가 그 둘레 tile을
// 다시 짓는다(Static은 시작 빌드에만 든다). 기본은 link 하나다(NavLink 기본 — UE와 같다).
//
// navigation은 link를 바뀐 다음 Tick 처음에 월드 점으로 바꾸고 떨어짐 trace를 한다(ND27 — 그 뒤
// 땅이 바뀌어도 다시 하지 않는다). 모르는 area 이름은 기본 area로 짓고 Warning을 낸다. 빠지는
// link(tile 둘 넘게 건넘, 시작점이 navmesh에서 멂)는 link마다 agent마다 Warning이 한 번이다.
//
// 사용 예:
//   world.With<NavLinkComponent>(component, [&](NavLinkComponent& links) noexcept {
//       NavLink jump;
//       jump.right = Vec3d(300.0, 0.0, -200.0);
//       jump.direction = NavLinkDirection::LeftToRight;
//       (void)links.SetLinks(Span<const NavLink>(&jump, 1));
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_NAVIGATION_API NavLinkComponent : public PrimitiveComponent {
    ROCKS_GENERATED_BODY()

public:
    // 클래스 기본 충돌 profile이다(UE UNavLinkComponent — 충돌 없음).
    static constexpr const char* LinkCollisionProfileName = "NoCollision";

    // 기본 link 하나로 만든다(할당 실패면 link가 없다).
    explicit NavLinkComponent(Allocator& allocator) noexcept;

    StringView DefaultCollisionProfileName() const noexcept override {
        return StringView(LinkCollisionProfileName);
    }

    // link 목록이다(컴포넌트 공간).
    Span<const NavLink> Links() const noexcept {
        return links.View();
    }

    // link 목록을 바꾸고 DataChanged를 알린다(UE UpdateNavigationData). 오류: OutOfMemory(목록은
    // 그대로다).
    Result<void> SetLinks(Span<const NavLink> value) noexcept;

    // index번 link를 바꾸고 DataChanged를 알린다. 범위 밖이면 거짓이다(바꾸지 않는다).
    bool SetLink(usize index, const NavLink& value) noexcept;

protected:
    // link 점 상자 + snapRadius다(컴포넌트 공간 — UE UNavLinkComponent::CalcBounds).
    bool TryLocalBounds(ComponentBounds& local) const noexcept override;

private:
    // 경계를 다시 계산하게 하고 navigation에 DataChanged를 알린다.
    void NotifyLinksChanged() noexcept;

    ROCKS_PROPERTY(Edit, Category = "Navigation", Help = "Point links in the component space.")
    Array<NavLink> links;
};

} // namespace rocks
