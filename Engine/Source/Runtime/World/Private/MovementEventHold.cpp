#include <Core/Diagnostics/Log.h>
#include <World/MovementEventHold.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>

namespace rocks {

MovementEventHold::MovementEventHold(World& world) noexcept
    : world_(world), moved_(world.allocator_) {
    if (world_.movementEventHold_ == nullptr) {
        world_.movementEventHold_ = this;
        isHolding_ = true;
    }
}

MovementEventHold::~MovementEventHold() {
    Release();
    for (const ObjectHandle component : moved_) {
        // 앞선 알림이 없앴을 수 있다.
        (void)world_.With<SceneComponent>(
            component, [](SceneComponent& scene) noexcept { scene.UpdateOverlaps(); });
    }
}

void MovementEventHold::Release() noexcept {
    if (isHolding_) {
        world_.movementEventHold_ = nullptr;
        isHolding_ = false;
    }
}

void MovementEventHold::Note(ObjectHandle component) noexcept {
    for (const ObjectHandle known : moved_) {
        if (known == component) {
            return;
        }
    }

    if (!moved_.TryPushBack(component)) {
        Log::Warning(LogWorld,
                     "Out of memory: the overlaps of component #{Slot} stay as they were until it "
                     "moves again",
                     component.slot);
    }
}

} // namespace rocks
