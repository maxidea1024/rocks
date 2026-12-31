// 레벨에 놓는 내비게이션 설정 덮어쓰기다(Docs/Design/Navigation 12.7.2절 NV12b2).
#include <Navigation/NavigationSettingsOverride.h>

#include <Base/Compiler.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/World.h>

namespace rocks {

NavigationSettingsOverride::NavigationSettingsOverride(Allocator& allocator) noexcept
    : Actor(allocator), settings(allocator) {
    // 맵 설정이므로 가까이 가야 올라오면 안 된다.
    SetDefaultSpatiallyLoaded(false);
}

NavigationSettingsOverride::~NavigationSettingsOverride() noexcept = default;

#if ROCKS_WITH_EDITOR_DATA
AssetId NavigationSettingsOverride::RootEditorSprite() const noexcept {
    return editor_sprites::Actor;
}
#endif

void NavigationSettingsOverride::OnFrameworkComponentsRegistered() noexcept {
    // 내비게이션이 없는 종류의 World에는 Subsystem이 없다.
    if (!HasWorld()) {
        return;
    }

    if (auto* navigation = GetWorld().GetSubsystem<NavigationWorldSubsystem>()) {
        navigation->RegisterSettingsOverride(*this);
    }
}

void NavigationSettingsOverride::OnFrameworkComponentsUnregistering() noexcept {
    if (!HasWorld()) {
        return;
    }

    if (auto* navigation = GetWorld().GetSubsystem<NavigationWorldSubsystem>()) {
        navigation->UnregisterSettingsOverride(Handle());
    }
}

} // namespace rocks
