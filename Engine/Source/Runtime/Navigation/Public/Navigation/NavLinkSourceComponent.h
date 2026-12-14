#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Navigation/NavLink.h>
#include <World/Primitives/PrimitiveComponent.h>

namespace rocks {

// navmesh에 off-mesh link를 내는 컴포넌트의 공통 부모다(Docs/Design/Navigation 6.3.2절·6.11절).
// NavLinkComponent(link 배열)와 NavLinkCustomComponent(smart link 하나)가 잇는다. navigation은 이
// 클래스로 link 컴포넌트를 알아보고(관여면 link 종류), 바뀐 다음 Tick에 AppendNavigationLinks의
// 점을 월드로 바꿔 link 표에 둔다. 충돌이 없고 navigation 형상이 아니다.
//
// 사용 예(파생):
//   Result<void> AppendNavigationLinks(Array<NavLink>& out) const noexcept override {
//       return out.TryPushBack(link_) ? Result<void>::Success()
//                                     : Result<void>::Failure(ErrorCode::OutOfMemory);
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_NAVIGATION_API NavLinkSourceComponent : public PrimitiveComponent {
    ROCKS_GENERATED_BODY()

public:
    // 클래스 기본 충돌 profile이다(UE UNavLinkComponent — 충돌 없음).
    static constexpr const char* LinkCollisionProfileName = "NoCollision";

    // 충돌·겹침 없음, navigation 관여(modifier)로 만든다(UE UNavLinkComponent 생성자).
    explicit NavLinkSourceComponent(Allocator& allocator) noexcept;

    StringView DefaultCollisionProfileName() const noexcept override {
        return StringView(LinkCollisionProfileName);
    }

    // 낼 link를 out 끝에 붙인다(컴포넌트 공간 점). 오류: OutOfMemory(out은 붙이기 전 길이가
    // 아닐 수 있다 — 부른 쪽이 버린다).
    virtual Result<void> AppendNavigationLinks(Array<NavLink>& out) const noexcept = 0;

    // link마다 Detour 연결 userId다(smart link id — 6.11절). 기본 0(일반 link)이다.
    virtual uint32 NavigationLinkUserId() const noexcept {
        return 0;
    }

    // link와 같이 낼 상자 area modifier다(UE UNavLinkCustomComponent의 box obstacle —
    // FAreaNavModifier). 있으면 참이고 localBox(컴포넌트 공간)·area 이름을 쓴다. 기본 거짓이다.
    virtual bool NavigationLinkObstacle(Box<double>& localBox, Name& area) const noexcept {
        (void)localBox;
        (void)area;
        return false;
    }

protected:
    // 경계를 다시 계산하게 하고 navigation에 DataChanged를 알린다(link 값이 바뀌면 파생이 부른다).
    void NotifyLinksChanged() noexcept;

    // link 점 상자 + snapRadius(UE UNavLinkComponent::CalcBounds)에 obstacle(null이 아니면 컴포넌트
    // 공간 상자)을 더한 경계를 local에 쓴다. 둘 다 없으면 빈 경계다.
    static void LinkLocalBounds(Span<const NavLink> links, const Box<double>* obstacle,
                                ComponentBounds& local) noexcept;
};

} // namespace rocks
