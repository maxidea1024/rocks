#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <Object/ObjectHandle.h>
#include <World/Component.h>

namespace rocks {

class NavigationWorldSubsystem;
struct NavGeometry;
struct NavModifierCollectContext;

// navmesh에 area modifier를 내는 컴포넌트의 기반이다(UE UNavRelevantComponent — Docs/Design/
// EngineRuntime 42.4.1절, Navigation 2.7절). 기반 자신은 아무것도 내지 않는다(UE와 같다). 파생이
// AppendNavigationModifiers로 modifier를 낸다(NavModifierComponent·SplineNavModifierComponent).
//
// 사용 예:
//   auto modifier = world.AddComponent<NavModifierComponent>(door);
//   (void)world.With<NavModifierComponent>(modifier.Value(), [](NavModifierComponent& value)
//       noexcept { value.SetNavigationRelevancy(false); });   // 칠하기를 멈춘다
//
// 수명: World에 등록된 동안(OnRegister ~ OnUnregister) navigation에 등록된다 — 활성(enabled)과
// 무관하다(UE도 등록 수명, ERD142). navigation이 없는 World에서는 아무것도 하지 않는다(UE와 같다).
// 바뀐 값은 다음 navigation Tick 처음에 모은다(Navigation ND57).
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Nav Relevant", HiddenInPicker)
class ROCKS_NAVIGATION_API NavRelevantComponent : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit NavRelevantComponent(Allocator& allocator) noexcept;

    // 관여를 바꾼다(UE SetNavigationRelevancy). 바뀌면 RefreshNavigationModifiers다. 거짓이면 낸
    // modifier가 다음 navigation Tick에 지워진다.
    void SetNavigationRelevancy(bool relevant) noexcept;

    // 다시 모으기를 요청한다(UE RefreshNavigationModifiers → UpdateComponentData). navigation에
    // 등록된 동안이면 변환 구독을 지금 TransformSource에 맞추고 다음 navigation Tick 처음에
    // 모은다(같은 프레임의 여러 요청은 한 번). 등록 전·해제 뒤는 아무것도 하지 않는다(UE와 같다).
    // 필드를 직접 고친 뒤 부른다.
    void RefreshNavigationModifiers() noexcept;

    // navmesh에 낼 area modifier를 out 뒤에 더한다(UE GetNavigationData). 기본은 없음이다.
    // navigation 수집이 navigationRelevant인 등록 컴포넌트에만 부른다.
    //
    // 오류: NotFound(area 이름이 표에 없음)·InvalidArgument(모양·바꾸기 거부) — 수집이 낸 것을
    // 되돌리고 이 컴포넌트를 빼며 Warning을 남긴다. OutOfMemory — 수집 실패(다시 짓기 재시도).
    // context는 부른 동안만 빌린다.
    virtual Result<void> AppendNavigationModifiers(const NavModifierCollectContext& context,
                                                   NavGeometry& out) const noexcept;

    // source(주인 Primitive 통지의 Primitive 또는 변환 사건 원천)의 바뀜을 따를지다(Navigation
    // ND58). 상태를 바꾸지 않는 판정만 한다 — 참이면 navigation이 다시 모으기를 대기에 넣는다.
    // 기본은 참이다.
    virtual bool FollowsChangeOf(ObjectHandle source) const noexcept;

    // 변환 사건(SceneComponent::transformUpdated)을 구독할 SceneComponent다(기본 없음).
    // navigation 등록·RefreshNavigationModifiers·navigation Tick 처음 대기 처리 때 맞춘다.
    virtual ObjectHandle TransformSource() const noexcept;

    // navmesh에 modifier를 내는지다(UE bNavigationRelevant).
    ROCKS_PROPERTY(Edit, Category = "Navigation",
                   Help = "Whether this component's navigation modifiers affect the navmesh.")
    bool navigationRelevant = true;

protected:
    // navigation에 등록한다(UE OnRegister → FNavigationSystem::OnComponentRegistered).
    Result<void> OnRegister() noexcept override;

    // 구독을 풀고 navigation 등록을 푼다(UE OnUnregister).
    void OnUnregister() noexcept override;

    // 변환 구독 원천이 재생성되면 새 원천에 다시 건다(Docs/Design/EngineRuntime 41.6절).
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

private:
    friend class NavigationWorldSubsystem;

    // 이 World의 navigation이다(없으면 null).
    NavigationWorldSubsystem* Navigation() const noexcept;

    // 변환 구독을 TransformSource()에 맞춘다(바뀌었으면 옛 구독을 푼다 — 실패는 Warning 한 번).
    void SyncTransformSubscription() noexcept;

    // 변환 구독을 푼다.
    void UnsubscribeTransform() noexcept;

    // navigation에 등록되어 있다(OnRegister의 RegisterNavRelevant 성공 ~ OnUnregister).
    ROCKS_NATIVE() bool navigationRegistered_ = false;
    // 변환 구독 실패 Warning을 남겼다(다시 성공하면 다시 알린다).
    ROCKS_NATIVE() bool subscriptionWarned_ = false;
    // 변환 구독 원천과 구독이다.
    ROCKS_NATIVE() ObjectHandle transformSubscribed_;
    ROCKS_NATIVE() DelegateHandle transformSubscription_;
};

} // namespace rocks
