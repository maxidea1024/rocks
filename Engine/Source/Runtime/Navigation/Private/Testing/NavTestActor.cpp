#include "../NavigationLog.h"

#include <Base/Compiler.h>
#include <Navigation/NavAgentSettings.h>
#include <Navigation/Testing/NavTestActor.h>
#include <Navigation/Testing/NavTestSubsystem.h>
#include <Platform/Atomics.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/World.h>

namespace rocks {

NavTestActor::NavTestActor(Allocator& allocator) noexcept : Actor(allocator), filter(allocator) {
    agent.radius = DefaultNavAgentRadius;
    agent.height = DefaultNavAgentHeight;
}

NavTestActor::~NavTestActor() noexcept = default;

#if ROCKS_WITH_EDITOR_DATA
AssetId NavTestActor::RootEditorSprite() const noexcept {
    return editor_sprites::Actor;
}
#endif

void NavTestActor::OnFrameworkComponentsRegistered() noexcept {
    // 내비게이션이 없는 종류의 World(미리보기·비활성)에는 Subsystem이 없는 것이 맞다.
    if (!HasWorld() ||
        (GetWorld().Kind() != WorldKind::Editor && !WorldSubsystemGameOnly(&GetWorld()))) {
        return;
    }

    if (auto* tests = GetWorld().GetSubsystem<NavTestSubsystem>()) {
        tests->Register(Handle());
        return;
    }

    // Subsystem 없이 레벨을 여는 도구도 있어 처음 한 번만 남긴다.
    static uint32 reported = 0;
    if (platform::AtomicExchange(&reported, 1u) == 0) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation test actor {Actor} can't run its queries: the world has no "
                     "NavTestSubsystem",
                     GetWorld().GetEntityId(Handle()));
    }
}

void NavTestActor::OnFrameworkComponentsUnregistering() noexcept {
    if (!HasWorld()) {
        return;
    }

    if (auto* tests = GetWorld().GetSubsystem<NavTestSubsystem>()) {
        tests->Unregister(Handle());
    }
}

} // namespace rocks
