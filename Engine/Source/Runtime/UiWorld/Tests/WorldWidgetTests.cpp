#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiCore/Rendering/UiDrawBuffer.h>
#include <UiWidget/Controls/ButtonWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <World/Actor.generated.h>
#include <UiWorld/WorldWidgetComponent.generated.h>
#include <UiWorld/WorldWidgetInteraction.h>
#include <UiWorld/WorldWidgetPresenter.h>
#include <World/Tests/ComponentEditTestSupport.h>

namespace rocks::ui {

TEST(UiWorld_WidgetRayUsesPivotPlayerCaptureAndProjectedPlayerLayer) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterUiWorldTypes(modules));
    WorldDesc desc;
    desc.name = "WorldWidgetTests";
    desc.context = {0x574944, 1};
    World world(allocator, types, desc);
    REQUIRE(world.Initialize());
    {
        auto& objects = world.Objects();
        const auto access = world.Access();
        ObjectAccessScope scope(access);
        auto actor = world.SpawnActor<Actor>();
        REQUIRE(actor);
        auto added = world.AddComponent<WorldWidgetComponent>(actor.Value());
        REQUIRE(added);
        auto component = objects.ResolveForWrite<WorldWidgetComponent>(access, added.Value());
        REQUIRE(component);
        auto& widget = *component.Value().Get().Value();
        REQUIRE(widget.SetDrawSize({40, 20}));
        REQUIRE(widget.SetPivot({0.25f, 0.5f}));
        REQUIRE(widget.SetRelativeLocation({3, 0, 0}));
        REQUIRE(widget.SetRelativeScale({1, 2, 1}));
        auto hit = widget.RayToLocal({7, 4, 1}, {-2, 0, 0});
        REQUIRE(hit);
        CHECK(hit.Value() == Vec2(8, 9));
        CHECK(!widget.RayToLocal({7, 4, 1}, {0, 1, 0}));
        CHECK(!widget.RayToLocal({7, 4, 1}, {2, 0, 0}));
        auto owner = objects.NewObject<UserWidget>(access, GeneratedType<UserWidget>::Id());
        REQUIRE(owner);
        auto user = objects.ResolveForWrite<UserWidget>(access, owner.Value().Handle());
        REQUIRE(user);
        REQUIRE(user.Value().Get().Value()->Initialize(objects));
        auto tree = objects.ResolveForWrite<WidgetTree>(access, user.Value().Get().Value()->Tree());
        REQUIRE(tree);
        auto child = tree.Value().Get().Value()->ConstructWidget(
            objects, GeneratedType<ButtonWidget>::Id(), "Button");
        REQUIRE(child);
        REQUIRE(tree.Value().Get().Value()->SetRoot(objects, child.Value().Handle()));
        auto button = objects.ResolveForWrite<ButtonWidget>(access, child.Value().Handle());
        REQUIRE(button);
        uint32 clicked = 0;
        REQUIRE(
            button.Value().Get().Value()->OnClicked().TryAddLambda([&]() noexcept { ++clicked; }));
        REQUIRE(widget.SetWidget(owner.Value().Handle()));
        const ObjectHandle hits[] = {added.Value()};
        WorldWidgetInteraction pointer(2, 7), other(3, 7);
        auto down = pointer.Route(world, hits, {6, 0, 0}, {-1, 0, 0}, PointerEventType::Down);
        REQUIRE(down && down.Value());
        auto stray = other.Route(world, hits, {6, 0, 0}, {-1, 0, 0}, PointerEventType::Up);
        REQUIRE(stray);
        CHECK(clicked == 0);
        auto released = pointer.Route(world, {}, {6, 0, 0}, {-1, 0, 0}, PointerEventType::Up);
        REQUIRE(released && released.Value());
        CHECK(clicked == 1);
        widget.SetScreenSpace(true, 2);
        REQUIRE(widget.SetRelativeLocation({0, 0, 0.5}));
        auto layer = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
        REQUIRE(layer);
        auto wrong = widget.ProjectToPlayer(3, Mat4d::Identity(), {100, 80}, layer.Value());
        REQUIRE(wrong);
        CHECK(!wrong.Value());
        auto placed = widget.ProjectToPlayer(2, Mat4d::Identity(), {100, 80}, layer.Value());
        REQUIRE(placed && placed.Value());
        REQUIRE(layer.Value()->Arrange(Geometry::Root({100, 80}, {})));
        CHECK(widget.WindowRoot()->GetGeometry().render.tx == 40);
        CHECK(widget.WindowRoot()->GetGeometry().render.ty == 30);
        REQUIRE(widget.SetRelativeLocation({0, 0, -1}));
        auto culled = widget.ProjectToPlayer(2, Mat4d::Identity(), {100, 80}, layer.Value());
        REQUIRE(culled);
        CHECK(!culled.Value() && layer.Value()->ChildCount() == 0);
        // 위젯을 바꾸면 옛 위젯의 Element를 명시 ReleaseElements로 푼다(UE
        // UWidgetComponent::ReleaseResources — UiToolkit 21.4절). 미룬 해체 경고가 없다.
        CHECK(user.Value().Get().Value()->CachedElement());
        REQUIRE(widget.SetWidget({}));
        CHECK(!user.Value().Get().Value()->CachedElement());
        CHECK(!widget.WindowRoot());
        CHECK(widget.WindowApplication().PendingTeardownCount() == 0);
    }

    REQUIRE(world.Shutdown());
}

// 표면이 없는 위젯도 렌더 lane이 대상을 버리면 자기 보관 타깃을 한 번 다시 그린다.
TEST(UiWorld_WidgetPresenterRedrawsADroppedTarget) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterUiWorldTypes(modules));
    WorldDesc desc;
    desc.name = "WorldWidgetPresenterTests";
    desc.context = {0x574944, 2};
    World world(allocator, types, desc);
    REQUIRE(world.Initialize());
    {
        auto& objects = world.Objects();
        const auto access = world.Access();
        ObjectAccessScope scope(access);
        auto actor = world.SpawnActor<Actor>();
        REQUIRE(actor);
        auto added = world.AddComponent<WorldWidgetComponent>(actor.Value());
        REQUIRE(added);
        auto component = objects.ResolveForWrite<WorldWidgetComponent>(access, added.Value());
        REQUIRE(component);
        auto& widget = *component.Value().Get().Value();
        REQUIRE(widget.SetDrawSize({40, 20}));
        auto owner = objects.NewObject<UserWidget>(access, GeneratedType<UserWidget>::Id());
        REQUIRE(owner);
        auto user = objects.ResolveForWrite<UserWidget>(access, owner.Value().Handle());
        REQUIRE(user);
        REQUIRE(user.Value().Get().Value()->Initialize(objects));
        REQUIRE(widget.SetWidget(owner.Value().Handle()));

        NullUiRenderer renderer(allocator);
        WorldWidgetPresenter presenter(allocator, renderer);
        UiDrawBuffer buffer(allocator);
        const auto prepare = [&](uint64 frame) noexcept {
            buffer.Clear();
            return presenter.Prepare(widget, frame, buffer);
        };
        auto first = prepare(0);
        REQUIRE(first);
        CHECK(first.Value());
        auto idle = prepare(1);
        REQUIRE(idle);
        CHECK(!idle.Value());
        renderer.NoteDroppedTarget();
        auto redrawn = prepare(2);
        REQUIRE(redrawn);
        CHECK(redrawn.Value() && buffer.PendingPassCount() == 1);
        auto settled = prepare(3);
        REQUIRE(settled);
        CHECK(!settled.Value() && buffer.PendingPassCount() == 0);
        REQUIRE(widget.SetWidget({}));
    }

    REQUIRE(world.Shutdown());
}

#if ROCKS_WITH_EDITOR_DATA
TEST(UiWorld_WidgetFieldsAcceptEdits) {
    using component_edit_test_support::ComponentEditTarget;
    using component_edit_test_support::EditRecorder;
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterUiWorldTypes(modules));
    WorldDesc desc;
    desc.name = "WorldWidgetEditTests";
    desc.context = {0x574944, 2};
    World world(allocator, types, desc);
    REQUIRE(world.Initialize());
    {
        auto actor = world.SpawnActor<Actor>();
        REQUIRE(actor);
        auto added = world.AddComponent<WorldWidgetComponent>(actor.Value());
        REQUIRE(added);
        ComponentEditTarget target{&world, &types, &allocator, added.Value(),
                                   GeneratedType<WorldWidgetComponent>::Id()};
        REQUIRE(target.Edit("drawSize.x", 40.7f) && target.Edit("drawSize.y", -3.0f));
        REQUIRE(target.Edit("pivot.x", 2.0f));

        auto& objects = world.Objects();
        const auto access = world.Access();
        ObjectAccessScope scope(access);
        auto owner = objects.NewObject<UserWidget>(access, GeneratedType<UserWidget>::Id());
        REQUIRE(owner);
        auto user = objects.ResolveForWrite<UserWidget>(access, owner.Value().Handle());
        REQUIRE(user && user.Value().Get().Value()->Initialize(objects));
        auto tree = objects.ResolveForWrite<WidgetTree>(access, user.Value().Get().Value()->Tree());
        REQUIRE(tree);
        auto button = tree.Value().Get().Value()->ConstructWidget(
            objects, GeneratedType<ButtonWidget>::Id(), "Button");
        REQUIRE(button &&
                tree.Value().Get().Value()->SetRoot(objects, button.Value().Handle()).IsOk());
        const auto inWindow = [&]() noexcept {
            return target.Of<WorldWidgetComponent>([](WorldWidgetComponent& value) noexcept {
                return static_cast<bool>(value.WindowApplication().GetRoot());
            });
        };
        REQUIRE(target.Of<WorldWidgetComponent>([&](WorldWidgetComponent& value) noexcept {
            return value.SetWidget(owner.Value().Handle()).IsOk() && value.PrepareWindow().IsOk();
        }));
        CHECK(inWindow());
        auto layer = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
        REQUIRE(layer);
        const auto project = [&]() noexcept {
            return target.Of<WorldWidgetComponent>([&](WorldWidgetComponent& value) noexcept {
                auto placed =
                    value.ProjectToPlayer(0, Mat4d::Identity(), Vec2(100.0f, 80.0f), layer.Value());
                return placed && placed.Value();
            });
        };

        EditRecorder recorder(target);
        REQUIRE(target.EditEnum("space", WidgetSpace::Screen));
        CHECK(inWindow());
        world.FlushDeferredEditEffects();
        CHECK(!inWindow());
        CHECK(project() && layer.Value()->ChildCount() == 1);
        CHECK(target.Of<WorldWidgetComponent>([](const WorldWidgetComponent& value) noexcept {
            return value.DrawSize() == Vec2(40.0f, 1.0f) && value.Pivot().x == 1.0f &&
                   value.IsScreenSpace();
        }));
        REQUIRE(recorder.ready && recorder.Undo());
        CHECK(layer.Value()->ChildCount() == 1);
        world.FlushDeferredEditEffects();
        CHECK(layer.Value()->ChildCount() == 0 && inWindow());
        CHECK(target.Of<WorldWidgetComponent>(
            [](const WorldWidgetComponent& value) noexcept { return !value.IsScreenSpace(); }));
    }

    REQUIRE(world.Shutdown());
}
#endif
} // namespace rocks::ui
