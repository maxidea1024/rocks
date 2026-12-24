#pragma once

#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <UiWidget/Controls/ButtonWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWorld/WorldWidgetComponent.generated.h>
#include <UiWorld/WorldWidgetInteractionComponent.generated.h>
#include <UiWorld/WorldWidgetSubsystem.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks::ui {

inline constexpr double InteractionStepSeconds = 1.0 / 60.0;

// 물리와 월드 위젯 Subsystem이 있는 시험용 World다. 위젯은 단추 하나로 채워지고 +X를 본다. 포인터는
// x = 100에서 -X를 본다.
struct InteractionBench {
    struct Panel {
        ObjectHandle component;
        ObjectHandle button;
        int32 clicks = 0;
    };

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

        world = Move(made.Value());
        ready = true;
    }

    ~InteractionBench() noexcept {
        if (world) {
            CHECK(world->Shutdown());
        }
    }

    template <typename T, typename Change>
    bool Edit(ObjectHandle component, Change&& change) noexcept {
        return world->With<T>(component, change).IsOk();
    }

    template <typename T>
    ObjectHandle Add(ObjectHandle& actor) noexcept {
        if (actor.IsNull()) {
            auto spawned = world->SpawnActor<Actor>();
            if (!spawned) {
                return {};
            }

            actor = spawned.Value();
        }

        auto added = world->AddComponent<T>(actor);
        return added ? added.Value() : ObjectHandle{};
    }

    // 원점에서 y만큼 옆에 40 × 20 단추 위젯을 놓는다.
    bool MakePanel(double y, Panel& panel) noexcept {
        ObjectHandle actor;
        panel.component = Add<WorldWidgetComponent>(actor);
        auto& objects = world->Objects();
        const auto access = world->Access();
        ObjectAccessScope scope(access);
        auto owner = objects.NewObject<UserWidget>(access, GeneratedType<UserWidget>::Id());
        if (panel.component.IsNull() || !owner) {
            return false;
        }

        auto user = objects.ResolveForWrite<UserWidget>(access, owner.Value().Handle());
        if (!user || !user.Value().Get().Value()->Initialize(objects)) {
            return false;
        }

        auto tree = objects.ResolveForWrite<WidgetTree>(access, user.Value().Get().Value()->Tree());
        if (!tree) {
            return false;
        }

        auto made = tree.Value().Get().Value()->ConstructWidget(
            objects, GeneratedType<ButtonWidget>::Id(), "Press");
        if (!made || !tree.Value().Get().Value()->SetRoot(objects, made.Value().Handle())) {
            return false;
        }

        panel.button = made.Value().Handle();
        auto button = objects.ResolveForWrite<ButtonWidget>(access, panel.button);
        if (!button || !button.Value().Get().Value()->OnClicked().TryAddLambda(
                           [&panel]() noexcept { ++panel.clicks; })) {
            return false;
        }

        const ObjectHandle content = owner.Value().Handle();
        return Edit<WorldWidgetComponent>(
            panel.component, [&](WorldWidgetComponent& widget) noexcept {
                if (auto sized = widget.SetDrawSize({40, 20}); !sized) {
                    return sized;
                }

                if (auto placed = widget.SetRelativeLocation({0, y, 0}); !placed) {
                    return placed;
                }

                return widget.SetWidget(content);
            });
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

    bool Press(ObjectHandle pointer) noexcept {
        bool handled = false;
        return Edit<WorldWidgetInteractionComponent>(
                   pointer,
                   [&](WorldWidgetInteractionComponent& laser) noexcept {
                       auto pressed = laser.PressPointerKey(input::MouseButton::Left);
                       handled = pressed && pressed.Value();
                       return pressed ? Result<void>::Success()
                                      : Result<void>::Failure(pressed.Error());
                   }) &&
               handled;
    }

    bool Release(ObjectHandle pointer) noexcept {
        bool handled = false;
        return Edit<WorldWidgetInteractionComponent>(
                   pointer,
                   [&](WorldWidgetInteractionComponent& laser) noexcept {
                       auto released = laser.ReleasePointerKey(input::MouseButton::Left);
                       handled = released && released.Value();
                       return released ? Result<void>::Success()
                                       : Result<void>::Failure(released.Error());
                   }) &&
               handled;
    }

    ObjectHandle Hovered(ObjectHandle pointer) noexcept {
        ObjectHandle hovered;
        (void)Edit<WorldWidgetInteractionComponent>(
            pointer, [&](WorldWidgetInteractionComponent& laser) noexcept {
                hovered = laser.HoveredWidget();
                return Result<void>::Success();
            });
        return hovered;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    bool ready = false;
};

} // namespace rocks::ui
