#include "LateEventBindings.h"

#include <EditorBackend/EditorBackendLog.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>

namespace rocks::editor::detail {

bool LateEventBindings::KeepsField(const GraphDeferredEvent& event) const noexcept {
    for (const GraphDeferredEvent& kept : events_) {
        if (kept.publisher == event.publisher && kept.field == event.field) {
            return true;
        }
    }

    return false;
}

void LateEventBindings::BindOrKeep(World& world, Span<const GraphDeferredEvent> events) noexcept {
    for (const GraphDeferredEvent& event : events) {
        const bool alive = world.Objects().AcquireType(world.Access(), event.target).IsOk();
        if (alive && !KeepsField(event)) {
            (void)BindDeferredEvents(world.Objects(), world.Access(),
                                     Span<const GraphDeferredEvent>(&event, 1), true);
            continue;
        }

        if (!events_.TryPushBack(event)) {
            Log::Warning(LogEditorBackend,
                         "An event binding of object #{Slot} could not be kept and is lost",
                         event.publisher.slot);
        }
    }
}

void LateEventBindings::BindKept(World& world) noexcept {
    (void)BindDeferredEvents(world.Objects(), world.Access(), events_.View(), true);
    events_.Clear();
}

} // namespace rocks::editor::detail
