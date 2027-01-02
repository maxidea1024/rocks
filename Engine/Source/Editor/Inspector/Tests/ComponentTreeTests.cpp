#include <Base/Compiler.h>
#include "InspectorTestFixture.h"

#include "../Private/ComponentTree/ComponentTreeModel.h"
#include "../Private/ComponentTree/ComponentTreeRow.h"
#include "../Private/ComponentTree/ComponentTreeView.h"

#include <Input/InputEvent.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Lists/TreeView.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>

// Inspector 컴포넌트 트리 시험이다(Docs/Design/RocksStrata 47.4절 — 창 없이): 행 순서(Actor →
// 루트 → 부착되지 않은 SceneComponent → 나머지)와 부착 구조, 이름, 파괴 대기는 빠짐, 같은 트리
// 비교, 보기의 고르기 알림(컴포넌트·Actor 행이 섞이면 Actor·모두 풀기 무시), 코드가 고르면
// 알리지 않음, 다시 지어도 접힘과 고름이 이어짐.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace component_tree_tests_file {

using editor::ComponentTreeActorItem;
using editor::ComponentTreeModel;
using editor::ComponentTreeNoItem;
using editor::ComponentTreeView;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorTestShaper;
using inspector_test_fixture::ShownText;
using world_fixture::InspectorProbeComponent;

namespace {

// 행을 모두 보이는 화면 크기(논리 픽셀)다.
constexpr Vec2 TreeTestViewSize{300.0f, 400.0f};

// Actor 하나와 컴포넌트들이다: 루트 아래 child, 부착되지 않은 loose, SceneComponent가 아닌 probe.
// 더한 순서는 probe·loose·child·root라서 행 순서와 다르다.
struct TreeActor {
    explicit TreeActor(Fixture& fixture) noexcept {
        World& world = *fixture.world;
        probe = fixture.MakeProbe<InspectorProbeComponent>();
        actor = fixture.lastActor;
        loose = AddScene(world);
        child = AddScene(world);
        root = AddScene(world);
        if (probe.IsNull() || loose.IsNull() || child.IsNull() || root.IsNull()) {
            return;
        }

        const ObjectHandle rootHandle = root;
        auto rooted = world.With<Actor>(actor, [rootHandle](Actor& value) noexcept {
            return value.SetRootComponent(rootHandle);
        });
        auto attached =
            world.With<SceneComponent>(child, [rootHandle](SceneComponent& value) noexcept {
                return value.AttachTo(rootHandle);
            });
        ready = rooted.IsOk() && attached.IsOk();
    }

    ObjectHandle AddScene(World& world) const noexcept {
        auto added = world.AddComponent<SceneComponent>(actor);
        return added ? added.Value() : ObjectHandle{};
    }

    ObjectHandle actor{};
    ObjectHandle probe{};
    ObjectHandle loose{};
    ObjectHandle child{};
    ObjectHandle root{};
    bool ready = false;
};

// 트리 보기와 그 알림 기록이다.
struct TreeScene {
    explicit TreeScene(Fixture& fixture) noexcept : picked(fixture.allocator) {
        auto shaper = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
        if (!shaper) {
            return;
        }

        auto made = SharedPtr<ComponentTreeView>::TryMake(fixture.allocator, fixture.allocator,
                                                          shaper.Value());
        if (!made || !made.Value()->Initialize()) {
            return;
        }

        view = made.Value();
        TreeScene* self = this;
        view->SetOnPicked(ComponentTreeView::PickedHandler::CreateLambda(
            [self](Span<const ObjectHandle> components) noexcept {
                ++self->calls;
                self->picked.Clear();
                CHECK(self->picked.TryAppend(components).IsOk());
            }));
    }

    uint64 KeyOf(ObjectHandle object) const noexcept {
        const uint32 index = view->Model().FindByObject(object);
        return index != ComponentTreeNoItem ? view->Model().Item(index).key : 0;
    }

    // 창 없는 앱에 놓는다(행을 누르려면 배치가 있어야 한다).
    bool Place(ui::Application& app) noexcept {
        app.SetRoot(view);
        return app.UpdatePaintCache(ui::Geometry::Root(TreeTestViewSize, {}), 1).IsOk();
    }

    // object 행을 왼쪽으로 누른다(control이면 Ctrl을 누른 채).
    void ClickRow(ui::Application& app, ObjectHandle object, bool control) noexcept {
        auto index = view->Tree()->FindIndex(KeyOf(object));
        REQUIRE(index);
        const editor::ComponentTreeRow* row = view->RowFor(KeyOf(object));
        REQUIRE(row != nullptr);
        const Vec2 at = row->GetGeometry().render.Apply(row->GetGeometry().size * 0.5f);
        if (control) {
            CHECK(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)).IsOk());
        }

        CHECK(app.RoutePointer({ui::PointerEventType::Down, at}).IsOk());
        CHECK(app.RoutePointer({ui::PointerEventType::Up, at}).IsOk());
        if (control) {
            CHECK(app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)).IsOk());
        }

        CHECK(app.UpdatePaintCache(ui::Geometry::Root(TreeTestViewSize, {}), 1).IsOk());
    }

    bool IsSelected(ObjectHandle object) const noexcept {
        return view->Tree()->IsSelected(KeyOf(object));
    }

    SharedPtr<ComponentTreeView> view;
    Array<ObjectHandle> picked;
    int32 calls = 0;
};

} // namespace

TEST(ComponentTreeModel_OrdersRootLooseAndPlainComponents) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const TreeActor tree(fixture);
    REQUIRE(tree.ready);

    ComponentTreeModel model(fixture.allocator);
    CHECK(model.Actor().IsNull());
    REQUIRE(model.Rebuild(*fixture.world, tree.actor));
    CHECK(model.Actor() == tree.actor);
    REQUIRE(model.ItemCount() == 5u);

    const auto& top = model.Item(ComponentTreeActorItem).children;
    REQUIRE(top.Size() == 3u);
    CHECK(model.Item(top[0]).object == tree.root);
    CHECK(model.Item(top[1]).object == tree.loose);
    CHECK(model.Item(top[2]).object == tree.probe);
    const auto& under = model.Item(top[0]).children;
    REQUIRE(under.Size() == 1u);
    CHECK(model.Item(under[0]).object == tree.child);
    CHECK(model.Item(under[0]).parent == top[0]);

    // 키로도 찾는다. 0은 쓰지 않는다.
    for (uint32 index = 0; index < model.ItemCount(); ++index) {
        CHECK(model.Item(index).key != 0u);
        CHECK(model.FindByKey(model.Item(index).key) == index);
    }

    model.Clear();
    CHECK(model.ItemCount() == 0u);
    CHECK(model.FindByObject(tree.root) == ComponentTreeNoItem);
}

TEST(ComponentTreeModel_NamesActorByLabel) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const TreeActor tree(fixture);
    REQUIRE(tree.ready);
    REQUIRE(fixture.world->With<Actor>(
        tree.actor, [](Actor& value) noexcept { return value.SetLabel("Main Door"); }));

    ComponentTreeModel model(fixture.allocator);
    REQUIRE(model.Rebuild(*fixture.world, tree.actor));
    const String shown = ShownText(model.Item(ComponentTreeActorItem).name,
                                   TextContextSnapshot::Source(), fixture.allocator);
    CHECK(shown.View() == StringView("Main Door"));
    const String note = ShownText(model.Item(ComponentTreeActorItem).note,
                                  TextContextSnapshot::Source(), fixture.allocator);
    CHECK(note.View() == StringView("(Instance)"));

    // 더한 컴포넌트는 기본 이름이다(선언 필드가 없다). 이름이 있으면 그 이름이다.
    const String component = ShownText(model.Item(model.FindByObject(tree.loose)).name,
                                       TextContextSnapshot::Source(), fixture.allocator);
    CHECK(component.View() == StringView("Scene"));
    REQUIRE(fixture.world->With<Component>(
        tree.loose, [](Component& value) noexcept { return value.SetLabel("Handle"); }));
    REQUIRE(model.Rebuild(*fixture.world, tree.actor));
    const String labelled = ShownText(model.Item(model.FindByObject(tree.loose)).name,
                                      TextContextSnapshot::Source(), fixture.allocator);
    CHECK(labelled.View() == StringView("Handle"));
}

TEST(ComponentTreeModel_ComparesTrees) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const TreeActor tree(fixture);
    REQUIRE(tree.ready);
    // 컴포넌트가 없는 Actor의 트리도 비교한다.
    auto bare = fixture.world->SpawnActor<inspector_test_fixture::InspectorActor>();
    REQUIRE(bare);

    ComponentTreeModel first(fixture.allocator);
    ComponentTreeModel second(fixture.allocator);
    CHECK(first.IsSame(second));
    REQUIRE(first.Rebuild(*fixture.world, bare.Value()));
    REQUIRE(second.Rebuild(*fixture.world, bare.Value()));
    CHECK(first.IsSame(second));

    REQUIRE(first.Rebuild(*fixture.world, tree.actor));
    CHECK(!first.IsSame(second));
    REQUIRE(second.Rebuild(*fixture.world, tree.actor));
    CHECK(first.IsSame(second));

    // 부착이 바뀌면 다르다.
    const ObjectHandle under = tree.root;
    REQUIRE(fixture.world->With<SceneComponent>(
        tree.loose, [under](SceneComponent& value) noexcept { return value.AttachTo(under); }));
    REQUIRE(second.Rebuild(*fixture.world, tree.actor));
    CHECK(!first.IsSame(second));

    // 이름이 바뀌어도 다르다.
    REQUIRE(first.Rebuild(*fixture.world, tree.actor));
    REQUIRE(fixture.world->With<Actor>(
        tree.actor, [](Actor& value) noexcept { return value.SetLabel("Renamed"); }));
    REQUIRE(second.Rebuild(*fixture.world, tree.actor));
    CHECK(!first.IsSame(second));
}

TEST(ComponentTreeModel_RejectsWhatIsNotALiveActor) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const TreeActor tree(fixture);
    REQUIRE(tree.ready);

    ComponentTreeModel model(fixture.allocator);
    REQUIRE(model.Rebuild(*fixture.world, tree.actor));
    CHECK(model.Rebuild(*fixture.world, tree.root).Error() == ErrorCode::NotFound);
    CHECK(model.ItemCount() == 0u);
    CHECK(model.Rebuild(*fixture.world, ObjectHandle{}).Error() == ErrorCode::NotFound);
    REQUIRE(fixture.world->DestroyActor(tree.actor));
    CHECK(model.Rebuild(*fixture.world, tree.actor).Error() == ErrorCode::NotFound);
}

TEST(ComponentTreeView_ReportsUserPicks) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const TreeActor tree(fixture);
    REQUIRE(tree.ready);
    TreeScene scene(fixture);
    REQUIRE(scene.view);
    ComponentTreeView& view = *scene.view;
    REQUIRE(view.Show(*fixture.world, &fixture.types, tree.actor));

    // 처음에는 Actor 행이다(알리지 않는다). 모든 부모가 펼쳐 있다.
    CHECK(scene.calls == 0);
    CHECK(scene.IsSelected(tree.actor));
    CHECK(view.Tree()->IsExpanded(scene.KeyOf(tree.actor)));
    CHECK(view.Tree()->IsExpanded(scene.KeyOf(tree.root)));

    // 코드가 고르면 보이기만 한다.
    const ObjectHandle chosen[] = {tree.child};
    view.SetPicked(chosen);
    CHECK(scene.calls == 0);
    CHECK(scene.IsSelected(tree.child));
    CHECK(!scene.IsSelected(tree.actor));

    // 사용자가 Ctrl로 하나 더 고른다.
    ui::Application app(fixture.allocator);
    REQUIRE(scene.Place(app));
    scene.ClickRow(app, tree.loose, true);
    CHECK(scene.calls == 1);
    CHECK(scene.picked.Size() == 2u);

    // Actor 행이 들어오면 Actor만 남고 목록은 빈다.
    scene.ClickRow(app, tree.actor, true);
    CHECK(scene.calls == 2);
    CHECK(scene.picked.IsEmpty());
    CHECK(scene.IsSelected(tree.actor));
    CHECK(view.Tree()->SelectedKeys().Size() == 1u);

    // 마지막 하나를 Ctrl로 풀 수 없다.
    scene.ClickRow(app, tree.actor, true);
    CHECK(scene.calls == 2);
    CHECK(scene.IsSelected(tree.actor));

    // 고른 행의 부모를 접어도 고름을 바꾸었다고 알리지 않는다.
    scene.ClickRow(app, tree.child, false);
    CHECK(scene.calls == 3);
    REQUIRE(view.Tree()->SetExpanded(scene.KeyOf(tree.root), false));
    REQUIRE(scene.Place(app));
    CHECK(scene.calls == 3);
    app.Shutdown();
}

TEST(ComponentTreeView_KeepsStateAcrossRebuilds) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const TreeActor tree(fixture);
    REQUIRE(tree.ready);
    TreeScene scene(fixture);
    REQUIRE(scene.view);
    ComponentTreeView& view = *scene.view;
    REQUIRE(view.Show(*fixture.world, &fixture.types, tree.actor));

    // 사용자가 접은 항목은 다시 지어도 접힌 채고, 고른 것도 그대로다.
    REQUIRE(view.Tree()->SetExpanded(scene.KeyOf(tree.root), false));
    const ObjectHandle chosen[] = {tree.loose};
    view.SetPicked(chosen);
    auto extra = fixture.world->AddComponent<SceneComponent>(tree.actor);
    REQUIRE(extra);
    REQUIRE(view.Show(*fixture.world, &fixture.types, tree.actor));
    CHECK(view.Model().FindByObject(extra.Value()) != ComponentTreeNoItem);
    CHECK(!view.Tree()->IsExpanded(scene.KeyOf(tree.root)));
    CHECK(scene.IsSelected(tree.loose));

    // 접힌 부모 아래의 컴포넌트를 고르면 펼쳐 보인다.
    const ObjectHandle hidden[] = {tree.child};
    view.SetPicked(hidden);
    CHECK(view.Tree()->IsExpanded(scene.KeyOf(tree.root)));
    CHECK(scene.IsSelected(tree.child));

    // 고른 것이 있어도 사용자가 접은 부모는 다시 지을 때 펼치지 않는다. 펼치면 강조가 돌아온다.
    REQUIRE(view.Tree()->SetExpanded(scene.KeyOf(tree.root), false));
    auto more = fixture.world->AddComponent<SceneComponent>(tree.actor);
    REQUIRE(more);
    REQUIRE(view.Show(*fixture.world, &fixture.types, tree.actor));
    CHECK(!view.Tree()->IsExpanded(scene.KeyOf(tree.root)));
    CHECK(view.Tree()->SelectedKeys().IsEmpty());
    REQUIRE(view.Picked().Size() == 1u);
    CHECK(view.Picked()[0] == tree.child);
    REQUIRE(view.Tree()->SetExpanded(scene.KeyOf(tree.root), true));
    CHECK(scene.IsSelected(tree.child));
    CHECK(view.Tree()->SelectedKeys().Size() == 1u);

    // 고른 컴포넌트가 사라지면 Actor 행으로 돌아온다.
    REQUIRE(fixture.world->DestroyComponent(tree.child));
    REQUIRE(view.Show(*fixture.world, &fixture.types, tree.actor));
    CHECK(view.Picked().IsEmpty());
    CHECK(scene.IsSelected(tree.actor));

    // 다른 Actor에는 앞 고름이 남지 않는다.
    (void)fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(view.Show(*fixture.world, &fixture.types, fixture.lastActor));
    CHECK(view.Model().Actor() == fixture.lastActor);
    CHECK(scene.IsSelected(fixture.lastActor));

    view.Clear();
    CHECK(view.Model().ItemCount() == 0u);
    CHECK(view.Actor().IsNull());
    CHECK(view.Tree()->SelectedKeys().IsEmpty());
    CHECK(scene.calls == 0);
}

TEST(ComponentTreeView_RemembersActorWhenRowsCannotBeBuilt) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const TreeActor tree(fixture);
    REQUIRE(tree.ready);
    TreeScene scene(fixture);
    REQUIRE(scene.view);
    ComponentTreeView& view = *scene.view;
    REQUIRE(view.Show(*fixture.world, &fixture.types, tree.actor));

    // 루트 컴포넌트는 Actor가 아니라 짓지 못한다 — 행은 비고, 무엇을 보이려 했는지는 남는다.
    CHECK(view.Show(*fixture.world, &fixture.types, tree.root).Error() == ErrorCode::NotFound);
    CHECK(view.Model().ItemCount() == 0u);
    CHECK(view.Actor() == tree.root);
    CHECK(view.Tree()->SelectedKeys().IsEmpty());

    REQUIRE(view.Show(*fixture.world, &fixture.types, tree.actor));
    CHECK(view.Actor() == tree.actor);
    CHECK(scene.IsSelected(tree.actor));
    CHECK(scene.calls == 0);
}

} // namespace component_tree_tests_file

#endif
