#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiCore/Rendering/UiDrawBuffer.h>
#include <UiWidget/Controls/ButtonWidget.generated.h>
#include <UiWidget/Controls/ImageWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <World/Actor.generated.h>
#include <UiWorld/WorldWidgetComponent.generated.h>
#include <UiWorld/WorldWidgetPresenter.h>
#include <World/Tests/ComponentEditTestSupport.h>
#include <World/World.h>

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
        // 누른 포인터가 아닌 다른 사용자의 놓음은 누름을 끝내지 않는다.
        const auto route = [&](uint32 user, PointerEventType type) noexcept {
            return widget.RoutePointerRay({6, 0, 0}, {-1, 0, 0}, {type, {}, 7, user});
        };
        auto down = route(2, PointerEventType::Down);
        REQUIRE(down && down.Value());
        auto stray = route(3, PointerEventType::Up);
        REQUIRE(stray);
        CHECK(clicked == 0);
        auto released = route(2, PointerEventType::Up);
        REQUIRE(released && released.Value());
        CHECK(clicked == 1);
        widget.SetScreenSpace(true, 2);
        REQUIRE(widget.SetRelativeLocation({0, 0, 0.5}));
        auto layer = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
        REQUIRE(layer);
        WorldWidgetPlayerView view;
        view.rectSize = {100, 80};
        auto wrong = widget.ProjectToPlayer(3, view, 1, false, layer.Value());
        REQUIRE(wrong);
        CHECK(!wrong.Value());
        auto placed = widget.ProjectToPlayer(2, view, 1, false, layer.Value());
        REQUIRE(placed && placed.Value());
        REQUIRE(layer.Value()->Arrange(Geometry::Root({100, 80}, {})));
        CHECK(widget.WindowRoot()->GetGeometry().render.tx == 40);
        CHECK(widget.WindowRoot()->GetGeometry().render.ty == 30);
        widget.SetVisibility(false);
        auto culled = widget.ProjectToPlayer(2, view, 1, false, layer.Value());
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
            return presenter.Prepare(widget, frame, {}, buffer);
        };
        auto first = prepare(0);
        REQUIRE(first);
        CHECK(first.Value());
        auto idle = prepare(1);
        REQUIRE(idle);
        CHECK(!idle.Value());
        renderer.NoteDroppedTargets(1);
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

// 위젯이 그대로여도 그리는 텍스처나 머티리얼이 읽는 텍스처의 내용이 바뀌면 한 번 다시 그린다.
// 그리지 않는 텍스처와, UI가 스스로 올린 것으로 친 변경에는 그리지 않는다.
TEST(UiWorld_WidgetPresenterFollowsTextureContent) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterUiWorldTypes(modules));
    NullUiRenderer renderer(allocator);
    auto drawn = renderer.CreateRenderTarget(4, 4, UiTextureSampling::Image);
    auto read = renderer.CreateRenderTarget(4, 4, UiTextureSampling::Image);
    auto other = renderer.CreateRenderTarget(4, 4, UiTextureSampling::Image);
    REQUIRE(drawn && read && other);
    const UiTextureId slots[] = {read.Value()};
    UiMaterialDesc materialDesc;
    materialDesc.referencedTextureCount = 1;
    materialDesc.textures = Span<const UiTextureId>(slots, 1);
    auto material = renderer.CreateMaterial(materialDesc);
    REQUIRE(material);
    for (const bool usesMaterial : {false, true}) {
        WorldDesc desc;
        desc.name = "WorldWidgetContentTests";
        desc.context = {0x574944, usesMaterial ? 4u : 3u};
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
            auto tree =
                objects.ResolveForWrite<WidgetTree>(access, user.Value().Get().Value()->Tree());
            REQUIRE(tree);
            auto child = tree.Value().Get().Value()->ConstructWidget(
                objects, GeneratedType<ImageWidget>::Id(), "Image");
            REQUIRE(child);
            REQUIRE(tree.Value().Get().Value()->SetRoot(objects, child.Value().Handle()));
            auto image = objects.ResolveForWrite<ImageWidget>(access, child.Value().Handle());
            REQUIRE(image);
            Brush brush;
            brush.imageSize = {16, 16};
            if (usesMaterial) {
                brush.material = material.Value();
            } else {
                brush.resource = drawn.Value();
            }

            REQUIRE(image.Value().Get().Value()->SetBrush(brush));
            REQUIRE(widget.SetWidget(owner.Value().Handle()));

            WorldWidgetPresenter presenter(allocator, renderer);
            UiDrawBuffer buffer(allocator);
            uint64 frame = 0;
            const auto isDrawn = [&]() noexcept {
                buffer.Clear();
                auto prepared = presenter.Prepare(widget, frame++, {}, buffer);
                CHECK(prepared);
                return prepared && prepared.Value();
            };
            CHECK(isDrawn());
            CHECK(!isDrawn());
            const UiTextureId followed = usesMaterial ? read.Value() : drawn.Value();
            const UiTextureId ignored = usesMaterial ? drawn.Value() : read.Value();
            renderer.NoteTextureContentChanged(other.Value());
            renderer.NoteTextureContentChanged(ignored);
            CHECK(!isDrawn());
            renderer.NoteTextureContentChanged(followed);
            CHECK(isDrawn());
            CHECK(!isDrawn());

            const uint64 before = renderer.TextureContentRevision();
            renderer.NoteTextureContentChanged(followed);
            presenter.AdvanceTextureContentSeen(before);
            CHECK(!isDrawn());
            REQUIRE(widget.SetWidget({}));
        }

        REQUIRE(world.Shutdown());
    }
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
                WorldWidgetPlayerView view;
                view.rectSize = {100, 80};
                auto placed = value.ProjectToPlayer(0, view, 1, false, layer.Value());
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

        // 크기와 모양을 편집하고 되돌리면 지금 그리는 크기와 상자도 따라간다.
        const auto isDrawn = [&](Vec2 size) noexcept {
            return target.Of<WorldWidgetComponent>([&](const WorldWidgetComponent& value) noexcept {
                BodyGeometry geometry(allocator);
                return value.CurrentDrawSize() == size && value.BuildBodyGeometry(geometry) &&
                       geometry.Size() == 1 && geometry.View()[0].halfExtent.z == size.y * 0.5;
            });
        };
        REQUIRE(target.Edit("drawSize.y", 30.0f));
        world.FlushDeferredEditEffects();
        CHECK(isDrawn({40, 30}));
        REQUIRE(recorder.Undo());
        world.FlushDeferredEditEffects();
        CHECK(isDrawn({40, 1}));
        REQUIRE(target.Edit("cylinderArcAngle", 400.0f));
        CHECK(target.Of<WorldWidgetComponent>([](const WorldWidgetComponent& value) noexcept {
            return value.CylinderArcAngle() == 180.0f;
        }));
    }

    REQUIRE(world.Shutdown());
}
#endif
} // namespace rocks::ui
