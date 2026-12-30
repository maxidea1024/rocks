#include "DebuggerObjects.h"

#include <Core/Text/StringBuilder.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <World/ObjectName.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

constexpr usize NameBytes = 256;

} // namespace

ObjectHandle ControllerOf(World& world, ObjectHandle pawn) noexcept {
    const auto controller =
        world.With<Pawn>(pawn, [](Pawn& value) noexcept { return value.ControllerHandle(); });
    return controller ? controller.Value() : ObjectHandle();
}

ObjectHandle AiControllerOf(World& world, ObjectHandle pawn) noexcept {
    const ObjectHandle controller = ControllerOf(world, pawn);
    return world.With<AiController>(controller, [](AiController&) noexcept {}) ? controller
                                                                               : ObjectHandle();
}

void AddObjectName(World& world, ObjectHandle object, GameplayDebuggerLine& line) noexcept {
    char buffer[NameBytes];
    FixedStringBuilder text(buffer);
    AppendObjectName(world, object, text);
    line.Value(text.View());
}

void AddName(World& world, Name name, GameplayDebuggerLine& line) noexcept {
    char buffer[NameBytes];
    FixedStringBuilder text(buffer);
    AppendNameText(world, name, text);
    line.Value(text.View());
}

} // namespace rocks::detail
