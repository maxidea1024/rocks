#pragma once

#include <Base/Guid.h>
#include <Collision/CollisionTypes.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Navigation/NavLinkDirection.h>
#include <Navigation/NavLinkSourceComponent.h>
#include <Navigation/NavOffMeshLink.h>
#include <World/Navigation/INavLinkCustom.h>

namespace rocks {

class NavLinkCustomComponent;

// smart link에 경로 추종이 닿았다(UE FOnMoveReachedLink). pathFollowing은
// PathFollowingAgentComponent handle, destination은 link 끝 점(cm)이다.
using NavMoveReachedLinkDelegate =
    Delegate<void(NavLinkCustomComponent&, ObjectHandle pathFollowing, const Vec3d& destination)>;

// 켬·끔 알림 대상 목록을 받는다(UE FBroadcastFilter — 목록은 근처 경로 추종 handle, 받는 쪽이
// 거르거나 알린다).
using NavLinkBroadcastFilterDelegate =
    Delegate<void(NavLinkCustomComponent&, Array<ObjectHandle>& agents)>;

// smart link — 경로 추종이 닿으면 처리기에 알리는 off-mesh link 하나다(Docs/Design/AiRuntime
// 10.4절, Docs/Design/Navigation 6.11절 — UE UNavLinkCustomComponent). 점은 이 컴포넌트 공간
// 값이다(UE는 주인 Actor 공간 — 기본 컴포넌트를 root에 붙이면 같다).
//
// 켜면 enabledArea, 끄면 disabledArea로 link 다각형을 칠한다(다시 짓지 않는다 — ND47). area 이름이
// 비면 enabledArea는 Default, disabledArea·obstacleArea는 Null이다. 등록(OnRegister)이 저장 id
// auxiliaryId와 주인 Actor Entity ID로 link id를 정해 navigation에 올린다(id가 겹치면 navigation이
// 새 id를 정하고 둘레 tile을 다시 짓는다).
//
// 사용 예(문 — 닫히면 지나지 못한다):
//   world.With<NavLinkCustomComponent>(link, [&](NavLinkCustomComponent& door) noexcept {
//       door.SetLinkData(Vec3d(-100.0, 0.0, 0.0), Vec3d(100.0, 0.0, 0.0),
//                        NavLinkDirection::BothWays);
//       door.SetMoveReachedLink(NavMoveReachedLinkDelegate::CreateRaw(this, &Door::OnReached));
//       door.SetEnabled(false);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Custom Nav Link", HiddenInPicker)
class ROCKS_NAVIGATION_API NavLinkCustomComponent : public NavLinkSourceComponent,
                                                    public INavLinkCustom {
    ROCKS_GENERATED_BODY()

public:
    // UE UNavLinkCustomComponent 기본 점·상자 크기다(cm).
    static constexpr double DefaultLinkOffset = 70.0;
    static constexpr double DefaultObstacleExtent = 50.0;
    // 이 반경(cm)보다 작으면 알림 대상을 모으지 않는다(UE KINDA_SMALL_NUMBER).
    static constexpr double MinimumBroadcastRadius = 1.0e-4;
    // 두 끝 사이가 반경 × 이 배수보다 멀면 두 끝에서 따로 모은다(UE 0.25).
    static constexpr double BroadcastSplitRatio = 0.25;

    explicit NavLinkCustomComponent(Allocator& allocator) noexcept;

    // --- NavLinkSourceComponent ---

    // 관여면 link 하나(시작·끝·방향·지원 agent·지금 area, 떨어짐 투영 없음 — UE
    // GetNavigationData)다.
    Result<void> AppendNavigationLinks(Array<NavLink>& out) const noexcept override;
    uint32 NavigationLinkUserId() const noexcept override {
        return linkId_.value;
    }

    bool NavigationLinkObstacle(Box<double>& localBox, Name& area) const noexcept override;

    // --- INavLinkCustom ---

    NavLinkId NavLinkCustomId() const noexcept override {
        return linkId_;
    }

    void UpdateLinkId(NavLinkId id) noexcept override;
    Name LinkAreaName() const noexcept override;
    // 움직이는 agent 목록에 넣고, 처리기(SetMoveReachedLink)가 있으면 부른 뒤 참, 없으면
    // 거짓이다(UE OnLinkMoveStarted — 거짓이어도 목록에 남는다, UE와 같다).
    bool OnLinkMoveStarted(ObjectHandle pathFollowing, const Vec3d& destination) noexcept override;
    void OnLinkMoveFinished(ObjectHandle pathFollowing) noexcept override;

    // --- smart link(UE 같은 이름) ---

    // 점·방향을 바꾸고 navigation 데이터 바뀜을 알린다(UE SetLinkData).
    void SetLinkData(const Vec3d& relativeStart, const Vec3d& relativeEnd,
                     NavLinkDirection direction) noexcept;
    // 켠 area·끈 area를 바꾼다. 관여 중이고 지금 쓰는 쪽이면 link 다각형을 다시 칠한다(UE
    // SetEnabledArea·SetDisabledArea).
    void SetEnabledArea(Name area) noexcept;
    void SetDisabledArea(Name area) noexcept;
    // 지원 agent bit를 바꾸고 바뀜을 알린다(bit i = 설정 agent i).
    void SetSupportedAgents(uint32 agentMask) noexcept;
    // 상자 obstacle을 켜고(UE AddNavigationObstacle — extent는 반 크기, offset은 컴포넌트 공간
    // 중심) 바뀜을 알린다. ClearNavigationObstacle은 끈다.
    void AddNavigationObstacle(Name area, const Vec3d& extent, const Vec3d& offset) noexcept;
    void ClearNavigationObstacle() noexcept;
    // 켬·끔을 바꾼다(UE SetEnabled): 다시 칠하고, 알림 예약을 지운 뒤 해당 표지면 근처 agent를
    // 알리고, 바뀜을 알린다.
    void SetEnabled(bool enabled) noexcept;

    bool IsEnabled() const noexcept {
        return linkEnabled;
    }

    // 사용자 이동 중인 살아 있는 agent가 있는지다(UE HasMovingAgents).
    bool HasMovingAgents() const noexcept;
    // 월드 시작·끝 점이다(UE GetStartPoint·GetEndPoint — 컴포넌트 공간 점을 월드로).
    Vec3d StartPoint() const noexcept;
    Vec3d EndPoint() const noexcept;
    // link 처리기다(UE SetMoveReachedLink).
    void SetMoveReachedLink(NavMoveReachedLinkDelegate onReached) noexcept;
    // 알림 반경(cm)·채널·간격(초 — 0이면 한 번)이다(UE SetBroadcastData).
    void SetBroadcastData(double radius, CollisionChannel channel, double interval) noexcept;
    void SendBroadcastWhenEnabled(bool enabled) noexcept {
        notifyWhenEnabled = enabled;
    }

    void SendBroadcastWhenDisabled(bool enabled) noexcept {
        notifyWhenDisabled = enabled;
    }

    // 알림 대상 filter다(UE SetBroadcastFilter).
    void SetBroadcastFilter(NavLinkBroadcastFilterDelegate filter) noexcept;
    // navigation 관여를 켜고 끈다(UE SetNavigationRelevancy — 끄면 link를 내지 않고 등록은 남는다).
    void SetNavigationRelevancy(bool relevant) noexcept {
        SetCanEverAffectNavigation(relevant);
    }

    // 저장 id(UE AuxiliaryCustomLinkId)다.
    const Guid& AuxiliaryId() const noexcept {
        return auxiliaryId;
    }

protected:
    // 재생성 뒤 반사 밖 native handle을 새 객체로 옮긴다(Docs/Design/EngineRuntime 41장).
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;
    void OnTick(const TickContext& context) noexcept override;
    // link 점 상자 + snapRadius와 obstacle 상자다(UE CalcAndCacheBounds).
    bool TryLocalBounds(ComponentBounds& local) const noexcept override;

private:
    // 근처 경로 추종을 모아 filter에 넘기고 간격이 있으면 다시 예약한다(UE BroadcastStateChange).
    void BroadcastStateChange() noexcept;
    // 알림 반경 구 겹침으로 근처 Actor의 경로 추종을 모은다(UE CollectNearbyAgents).
    void CollectNearbyAgents(Array<ObjectHandle>& out) noexcept;
    // 알림 예약을 지운다(UE ClearTimer).
    void ClearBroadcastTimer() noexcept;
    // 비었으면 fallback 이름(World name pool)이다.
    Name AreaOrDefault(Name area, const char* fallback) const noexcept;
    // link 하나 값이다(컴포넌트 공간).
    NavLink MakeLink() const noexcept;

    ROCKS_PROPERTY(Edit, Category = "Smart Link", Units = "Centimeters",
                   Help = "Start point in the component space.")
    Vec3d linkRelativeStart = Vec3d(DefaultLinkOffset, 0.0, 0.0);
    ROCKS_PROPERTY(Edit, Category = "Smart Link", Units = "Centimeters",
                   Help = "End point in the component space.")
    Vec3d linkRelativeEnd = Vec3d(-DefaultLinkOffset, 0.0, 0.0);
    ROCKS_PROPERTY(Edit, Category = "Smart Link")
    NavLinkDirection linkDirection = NavLinkDirection::BothWays;
    ROCKS_PROPERTY(Edit, Category = "Smart Link",
                   Help = "Navigation area while the link is enabled; empty is Default.")
    Name enabledArea;
    ROCKS_PROPERTY(Edit, Category = "Smart Link",
                   Help = "Navigation area while the link is disabled; empty is Null.")
    Name disabledArea;
    ROCKS_PROPERTY(Edit, Category = "Smart Link",
                   Help = "Bit i selects supported agent i of the navigation settings.")
    uint32 supportedAgents = NavAllAgentsMask;
    ROCKS_PROPERTY(Edit, Category = "Smart Link")
    bool linkEnabled = true;
    ROCKS_PROPERTY(Edit, Category = "Obstacle")
    bool createBoxObstacle = false;
    ROCKS_PROPERTY(Edit, Category = "Obstacle", Units = "Centimeters",
                   Help = "Box center in the component space.")
    Vec3d obstacleOffset;
    ROCKS_PROPERTY(Edit, Category = "Obstacle", Units = "Centimeters", Help = "Box half size.")
    Vec3d obstacleExtent =
        Vec3d(DefaultObstacleExtent, DefaultObstacleExtent, DefaultObstacleExtent);
    ROCKS_PROPERTY(Edit, Category = "Obstacle",
                   Help = "Navigation area of the obstacle box; empty is Null.")
    Name obstacleArea;
    ROCKS_PROPERTY(Edit, Category = "Broadcast")
    bool notifyWhenEnabled = false;
    ROCKS_PROPERTY(Edit, Category = "Broadcast")
    bool notifyWhenDisabled = false;
    ROCKS_PROPERTY(Edit, Category = "Broadcast", Min = 0, Units = "Centimeters")
    double broadcastRadius = 0.0;
    ROCKS_PROPERTY(Edit, Category = "Broadcast", Min = 0, Units = "Seconds",
                   Help = "Repeat interval of the state broadcast; 0 broadcasts once.")
    double broadcastInterval = 0.0;
    ROCKS_PROPERTY(Edit, Category = "Broadcast")
    CollisionChannel broadcastChannel = CollisionChannel::Pawn;
    // 저장 id다(비었으면 등록 때 새로 정한다 — UE AuxiliaryCustomLinkId).
    ROCKS_PROPERTY(DisplayOnly, Category = "Smart Link")
    Guid auxiliaryId;

    // 실행 중 link id다(등록이 정하고 충돌 때 navigation이 바꾼다).
    ROCKS_NATIVE() NavLinkId linkId_;
    // navigation 등록에 성공했는지다(성공한 등록만 해제한다 — Navigation 6.11절 ND46).
    ROCKS_NATIVE() bool registeredLink_ = false;
    // 사용자 이동 중인 경로 추종이다(UE MovingAgents).
    ROCKS_NATIVE() Array<ObjectHandle> movingAgents_;
    ROCKS_NATIVE() NavMoveReachedLinkDelegate onMoveReachedLink_;
    ROCKS_NATIVE() NavLinkBroadcastFilterDelegate onBroadcastFilter_;
    // 다음 알림까지 남은 시간(초)이다(0보다 크면 Tick이 센다 — UE timer).
    ROCKS_NATIVE() double broadcastRemaining_ = 0.0;
};

} // namespace rocks
