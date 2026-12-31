#pragma once

#include <Base/Compiler.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Navigation/NavigationOverridePolicy.h>
#include <World/Actor.h>
#include <World/Navigation/WorldNavigationSettings.h>

namespace rocks {

// 이 Actor가 든 레벨이 올라오면 World의 내비게이션 설정을 덮는다(Docs/Design/Navigation 12.7절 — UE
// ANavSystemConfigOverride). 스트리밍하는 하위 레벨이 그 레벨에서만 쓰는 agent를 켤 때 놓는다.
//
// 게임을 시작할 때 있던 것은 navmesh를 짓기 전에, 플레이 중에 올라온 것은 다음 Tick에 적용한다.
// 레벨이 내려가도 되돌리지 않는다. 새로 켠 agent는 저장한 레벨 데이터나 레벨 형상으로 navmesh를
// 얻고, 계속 켜져 있는 agent의 navmesh는 그대로다. 편집 World에서는 덮어쓰기가 켜는 agent를 더
// 보여 줄 뿐이고, 끄는 것은 반영하지 않는다.
//
// 사용 예(큰 괴물이 나오는 구역만 Large agent를 켠다):
//   auto spawned = world.SpawnActorDeferred<NavigationSettingsOverride>(params);
//   (void)world.With<NavigationSettingsOverride>(
//       spawned.Value(), [&](NavigationSettingsOverride& value) noexcept {
//           value.policy = NavigationOverridePolicy::Append;
//           (void)value.settings.supportedAgents.TryPushBack(large);
//       });
//   (void)world.FinishSpawning(spawned.Value());
//
// 게임에서는 올라온 뒤에 바꾼 필드를 적용하지 않는다. 편집 World는 바꾼 값을 잠시 뒤 따라간다.
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Navigation Settings Override", Category = "Navigation")
class ROCKS_NAVIGATION_API NavigationSettingsOverride : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit NavigationSettingsOverride(Allocator& allocator) noexcept;
    ~NavigationSettingsOverride() noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    AssetId RootEditorSprite() const noexcept override;
#endif

    // 덮는 설정이다. navigation을 없애려면 settings.enabled를 끈다. strictlyStatic은 플레이 중에는
    // 켜는 것만 적용한다.
    ROCKS_PROPERTY(Edit, Category = "Navigation",
                   Help = "Navigation settings that apply when the level with this actor is "
                          "loaded.")
    WorldNavigationSettings settings;
    ROCKS_PROPERTY(Edit, Category = "Navigation",
                   Help = "How the settings combine with the navigation settings that are already "
                          "in use.")
    NavigationOverridePolicy policy = NavigationOverridePolicy::Override;
    // 켜도 프로젝트 설정 NavigationSettings::allowClientSideNavigation이 꺼져 있으면 클라이언트에는
    // navigation이 없다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Navigation", DisplayName = "Load On Client",
                   Help = "Applies this override on network clients too.")
    bool loadOnClient = false;

protected:
    void OnFrameworkComponentsRegistered() noexcept override;
    void OnFrameworkComponentsUnregistering() noexcept override;
};

} // namespace rocks
