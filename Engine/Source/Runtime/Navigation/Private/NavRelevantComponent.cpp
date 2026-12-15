// nav 관여 컴포넌트 기반(UE UNavRelevantComponent — Docs/Design/EngineRuntime 42.4.1절).
#include "NavigationLog.h"

#include <Navigation/NavRelevantComponent.generated.h>
#include <Navigation/NavRelevantComponent.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks {

NavRelevantComponent::NavRelevantComponent(Allocator& allocator) noexcept : Component(allocator) {
}

void NavRelevantComponent::SetNavigationRelevancy(bool relevant) noexcept {
    if (navigationRelevant != relevant) {
        navigationRelevant = relevant;
        RefreshNavigationModifiers();
    }
}

void NavRelevantComponent::RefreshNavigationModifiers() noexcept {
    if (!navigationRegistered_) {
        return;
    }

    NavigationWorldSubsystem* navigation = Navigation();
    if (navigation == nullptr) {
        return;
    }

    SyncTransformSubscription();
    navigation->UpdateNavRelevant(*this);
}

Result<void> NavRelevantComponent::AppendNavigationModifiers(const NavModifierCollectContext&,
                                                             NavGeometry&) const noexcept {
    return Result<void>::Success();
}

bool NavRelevantComponent::FollowsChangeOf(ObjectHandle) const noexcept {
    return true;
}

ObjectHandle NavRelevantComponent::TransformSource() const noexcept {
    return ObjectHandle{};
}

Result<void> NavRelevantComponent::OnRegister() noexcept {
    NavigationWorldSubsystem* navigation = Navigation();
    if (navigation == nullptr) {
        // navigation이 없는 World(Preview·Inactive·navigation 없는 게임)는 조용하다(UE와 같다).
        return Result<void>::Success();
    }

    // 등록 실패(할당)는 subsystem이 Warning을 남긴다 — 컴포넌트 등록은 막지 않는다.
    navigationRegistered_ = navigation->RegisterNavRelevant(*this).IsOk();
    if (navigationRegistered_) {
        SyncTransformSubscription();
    }

    return Result<void>::Success();
}

void NavRelevantComponent::OnUnregister() noexcept {
    UnsubscribeTransform();
    if (!navigationRegistered_) {
        return;
    }

    navigationRegistered_ = false;
    if (NavigationWorldSubsystem* navigation = Navigation()) {
        navigation->UnregisterNavRelevant(*this);
    }
}

uint32 NavRelevantComponent::RemapRegenerationHandles(ActorRegenerationRemap remap,
                                                      void* user) noexcept {
    // 구독은 옛 원천과 함께 사라졌다. 바꾸는 중에는 주인 root가 아직 옛 값일 수 있으므로 표지만
    // 비우고 다시 모으기를 대기에 넣는다 — Tick 처음 대기 처리가 새 원천에 다시 건다(41.6절).
    uint32 changed = 0;
    ObjectHandle source = transformSubscribed_;
    if (RemapRegenerationHandle(source, remap, user) != 0) {
        transformSubscribed_ = ObjectHandle{};
        transformSubscription_ = DelegateHandle();
        if (navigationRegistered_) {
            if (NavigationWorldSubsystem* navigation = Navigation()) {
                navigation->UpdateNavRelevant(*this);
            }
        }

        ++changed;
    }

    return changed + Component::RemapRegenerationHandles(remap, user);
}

NavigationWorldSubsystem* NavRelevantComponent::Navigation() const noexcept {
    return HasWorld() ? GetWorld().GetSubsystem<NavigationWorldSubsystem>() : nullptr;
}

void NavRelevantComponent::SyncTransformSubscription() noexcept {
    if (!HasWorld()) {
        return;
    }

    const ObjectHandle wanted = TransformSource();
    if (wanted == transformSubscribed_ && (wanted.IsNull() || transformSubscription_.IsValid())) {
        return;
    }

    UnsubscribeTransform();
    if (wanted.IsNull()) {
        return;
    }

    // 사건은 변환 전파 도중이다 — 판정과 대기 넣기만 한다(Navigation 2.7.3절 구독자 계약).
    World* const world = &GetWorld();
    const ObjectHandle self = Handle();
    auto subscribed = world->With<SceneComponent>(wanted, [&](SceneComponent& source) noexcept {
        return source.transformUpdated.TryAddLambda([world, self, wanted](
                                                        WeakObjectRef<SceneComponent>) noexcept {
            auto handled = world->With<NavRelevantComponent>(
                self, [&](NavRelevantComponent& component) noexcept {
                    if (!component.navigationRegistered_ || !component.FollowsChangeOf(wanted)) {
                        return;
                    }

                    if (NavigationWorldSubsystem* navigation = component.Navigation()) {
                        navigation->UpdateNavRelevant(component);
                    }
                });
            (void)handled;
        });
    });
    if (!subscribed) {
        const ErrorCode error = subscribed.Error();
        if (!subscriptionWarned_) {
            subscriptionWarned_ = true;
            Log::Warning(navigation::LogNavigation,
                         "Nav relevant component #{Slot} could not follow the transform of "
                         "component #{Source}: {Error}; call RefreshNavigationModifiers after it "
                         "moves",
                         Handle().slot, wanted.slot, ErrorCodeName(error));
        }

        return;
    }

    subscriptionWarned_ = false;
    transformSubscribed_ = wanted;
    transformSubscription_ = subscribed.Value();
}

void NavRelevantComponent::UnsubscribeTransform() noexcept {
    if (transformSubscription_.IsValid() && HasWorld()) {
        const DelegateHandle subscription = transformSubscription_;
        auto removed = GetWorld().With<SceneComponent>(
            transformSubscribed_, [subscription](SceneComponent& source) noexcept {
                (void)source.transformUpdated.Remove(subscription);
            });
        (void)removed;
    }

    transformSubscribed_ = ObjectHandle{};
    transformSubscription_ = DelegateHandle();
}

} // namespace rocks
