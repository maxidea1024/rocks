#pragma once

#include <TestSupport/Test.h>
#include <UiWidget/Controls/ButtonWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWorld/WorldWidgetComponent.generated.h>
#include <UiWorld/WorldWidgetInteractionComponent.generated.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks::ui {

// World 하나에 단추 위젯을 놓고 포인터로 누르는 시험 도구다. World는 가리키기만 한다(시험용 World는
// InteractionBench, 엔진의 World는 시험이 준다). 위젯은 단추 하나로 채워지고 +X를 본다.
struct InteractionTools {
    struct Panel {
        ObjectHandle component;
        ObjectHandle button;
        int32 clicks = 0;
    };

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

    World* world = nullptr;
};

} // namespace rocks::ui
