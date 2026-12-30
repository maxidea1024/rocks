#pragma once

#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <UiWorld/WorldWidgetSubsystem.h>

#include "InteractionTools.h"

namespace rocks::ui {

inline constexpr double InteractionStepSeconds = 1.0 / 60.0;

// 물리와 월드 위젯 Subsystem이 있는 시험용 World다. 포인터는 x = 100에서 -X를 본다.
struct InteractionBench : InteractionTools {
    InteractionBench() noexcept : types(allocator), modules(types, allocator) {
        if (!RegisterUiWorldTypes(modules)) {
            return;
        }

        const WorldSubsystemType subsystems[] = {PhysicsWorldSubsystem::Type(),
                                                 WorldWidgetSubsystem::Type()};
        WorldDesc desc;
        desc.name = "WorldWidgetInteractionTests";
        desc.context = {0x574944, 5};
        desc.timeStep = {InteractionStepSeconds, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems);
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!made || !made.Value()->Initialize() || !made.Value()->BeginPlay()) {
            return;
        }

        ownedWorld = Move(made.Value());
        world = ownedWorld.Get();
        ready = true;
    }

    ~InteractionBench() noexcept {
        if (ownedWorld) {
            CHECK(ownedWorld->Shutdown());
        }
    }

    ObjectHandle MakePointer(uint32 user, uint32 index) noexcept {
        ObjectHandle actor;
        const ObjectHandle pointer = Add<WorldWidgetInteractionComponent>(actor);
        const bool placed = Edit<WorldWidgetInteractionComponent>(
            pointer, [&](WorldWidgetInteractionComponent& laser) noexcept {
                laser.SetVirtualUser(user, index);
                if (auto turned =
                        laser.SetRelativeRotation(Rotator<double>(0, 180, 0).ToQuaternion());
                    !turned) {
                    return turned;
                }

                return laser.SetRelativeLocation({100, 0, 0});
            });
        return placed ? pointer : ObjectHandle{};
    }

    bool Aim(ObjectHandle pointer, double y) noexcept {
        return Edit<WorldWidgetInteractionComponent>(
                   pointer,
                   [&](WorldWidgetInteractionComponent& laser) noexcept {
                       return laser.SetRelativeLocation({100, y, 0});
                   }) &&
               Step();
    }

    bool Step() noexcept {
        return world->Tick(InteractionStepSeconds).IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> ownedWorld;
    bool ready = false;
};

} // namespace rocks::ui
