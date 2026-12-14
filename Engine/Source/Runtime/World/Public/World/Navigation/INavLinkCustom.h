#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <World/Navigation/NavLinkId.h>
#include <World/Navigation/NavPathPoint.h>

namespace rocks {

// smart link — 경로 추종이 link에 닿으면 알리는 off-mesh link 주인이다(UE INavLinkCustomInterface의
// 경로 추종 몫, Docs/Design/AiRuntime 10.2절). Navigation NavLinkCustomComponent가 구현한다.
// navigation은 등록된 객체를 id로 찾고(NavigationSystem::CustomLink), 경로 추종(Gameplay)과
// crowd가 link 이동 시작·끝을 이 interface로 알린다. World는 Gameplay를 모르므로 경로 추종은
// handle(PathFollowingAgentComponent)로 넘긴다.
//
// 사용 예(경로 추종 쪽):
//   if (auto cast = ObjectCast<INavLinkCustom>(borrow.Value()); cast && cast.Value() != nullptr) {
//       const bool custom = cast.Value()->OnLinkMoveStarted(Handle(), destination);
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_INTERFACE(NativeOnly)
class ROCKS_WORLD_API INavLinkCustom {
    ROCKS_GENERATED_BODY()

public:
    // 이 link의 id다(UE GetLinkId). navmesh off-mesh 연결의 userId와 같다.
    virtual NavLinkId NavLinkCustomId() const noexcept = 0;

    // 등록이 id 충돌로 새 id를 정했다(UE UpdateLinkId — Docs/Design/Navigation 6.11절 ND46).
    // 구현은 id를 바꾸고 navigation 데이터 바뀜(DataChanged)을 내 둘레 tile을 다시 짓게 한다.
    virtual void UpdateLinkId(NavLinkId id) noexcept = 0;

    // 지금 쓰는 area 이름이다(켬이면 켠 area, 끔이면 끈 area — UE GetLinkAreaClass). navigation이
    // tile의 link 다각형을 칠할 때 묻는다(ND47).
    virtual Name LinkAreaName() const noexcept = 0;

    // 경로 추종(pathFollowing — PathFollowingAgentComponent handle)이 이 link를 쓰기 시작한다(UE
    // OnLinkMoveStarted). destination은 link 끝 점(cm)이다. 참이면 이 link가 이동을 맡는다(사용자
    // 이동 — 끝나면 맡은 쪽이 경로 추종의 FinishUsingCustomLink를 부른다). 거짓이면 알림만이다.
    virtual bool OnLinkMoveStarted(ObjectHandle pathFollowing,
                                   const Vec3d& destination) noexcept = 0;

    // 사용자 이동이 끝났거나 경로 추종이 강제로 끝냈다(UE OnLinkMoveFinished).
    virtual void OnLinkMoveFinished(ObjectHandle pathFollowing) noexcept = 0;

    // link 시작 도착을 사용자 조건(HasReachedLinkStart)으로 판정하는지다(UE
    // IsLinkUsingCustomReachCondition — 기본 거짓).
    virtual bool IsLinkUsingCustomReachCondition(ObjectHandle pathFollowing) const noexcept {
        (void)pathFollowing;
        return false;
    }

    // 사용자 도착 조건이다(UE HasReachedLinkStart — 기본 참). current는 움직이는 Actor 위치,
    // linkStart·linkEnd는 경로의 link 시작·끝 점이다.
    virtual bool HasReachedLinkStart(ObjectHandle pathFollowing, const Vec3d& current,
                                     const NavPathPoint& linkStart,
                                     const NavPathPoint& linkEnd) const noexcept {
        (void)pathFollowing;
        (void)current;
        (void)linkStart;
        (void)linkEnd;
        return true;
    }

protected:
    ~INavLinkCustom() = default;
};

} // namespace rocks
