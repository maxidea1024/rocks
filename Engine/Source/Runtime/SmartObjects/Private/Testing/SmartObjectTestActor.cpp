#include "../SmartObjectsLog.h"

#include <Base/Compiler.h>
#include <Platform/Atomics.h>
#include <SmartObjects/Testing/SmartObjectTestActor.h>
#include <SmartObjects/Testing/SmartObjectTestSubsystem.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/World.h>

namespace rocks {

SmartObjectTestActor::SmartObjectTestActor(Allocator& allocator) noexcept
    : Actor(allocator), tests(allocator) {
}

SmartObjectTestActor::~SmartObjectTestActor() noexcept = default;

#if ROCKS_WITH_EDITOR_DATA
AssetId SmartObjectTestActor::RootEditorSprite() const noexcept {
    return editor_sprites::Actor;
}
#endif

void SmartObjectTestActor::OnFrameworkComponentsRegistered() noexcept {
    // Smart Object가 없는 종류의 World(미리보기·비활성)에는 Subsystem이 없는 것이 맞다.
    if (!HasWorld() ||
        (GetWorld().Kind() != WorldKind::Editor && !WorldSubsystemGameOnly(&GetWorld()))) {
        return;
    }

    if (auto* driver = GetWorld().GetSubsystem<SmartObjectTestSubsystem>()) {
        driver->Register(Handle());
        return;
    }

    // Subsystem 없이 레벨을 여는 도구도 있어 처음 한 번만 남긴다.
    static uint32 reported = 0;
    if (platform::AtomicExchange(&reported, 1u) == 0) {
        Log::Warning(LogSmartObjects,
                     "Smart object test actor {Actor} can't run its tests: the world has no "
                     "SmartObjectTestSubsystem",
                     GetWorld().GetEntityId(Handle()));
    }
}

void SmartObjectTestActor::OnFrameworkComponentsUnregistering() noexcept {
    if (!HasWorld()) {
        return;
    }

    if (auto* driver = GetWorld().GetSubsystem<SmartObjectTestSubsystem>()) {
        driver->Unregister(Handle());
    }
}

} // namespace rocks
