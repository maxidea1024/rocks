#include <Base/Compiler.h>

// Inspector 패널 시험이다(Docs/Design/RocksStrata 47장 STD293 — 창 없이): Actor 하나를 고르면
// 컴포넌트 트리가 보이고(여럿·레벨 없음이면 접힘) 트리에서 고르면 편집기 선택이 `[Actor,
// 컴포넌트…]`·기록 하나(제목 UE "Clicking on Component (tree view)")·속성 대상은 컴포넌트, undo가
// 되돌린다. 이름 줄은 늘 소유 Actor다. 잠긴 패널은 편집기 선택을 건드리지 않고, 컴포넌트가
// 더해지면 트리가 따라간다.
#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorBackend/Tests/PlacedPrefabTestSupport.h"
#include "../Private/PlacedPrefabGate.h"
#include "InspectorPanelTestSupport.h"

#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <Object/ConstructionContext.h>
#include <Object/NativeClass.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/CommandShapeFixture.generated.h>
#include <WorldTestFixtures/CommandShapeFixture.h>

using namespace rocks;

namespace inspector_panel_tests_file {

using editor::ComponentTreeView;
using editor::inspector_panel_test::AssetEnv;
using editor::inspector_panel_test::InspectorPanelScene;

namespace {

constexpr StringView PanelTreePickTitle = "Clicking on Component (tree view)";

// outer 아래의 하위 객체다. 실패하면 null이다.
ObjectHandle PanelTestMakePart(World& world, ObjectHandle outer) noexcept {
    ObjectAccessScope scope(world.Access());
    ConstructionContext construction(world.Objects(), world.Access());
    auto made = construction.Create<Object>(ObjectTypeIdOf<world_fixture::CommandShapeKindPlain>(),
                                            outer, "Part");
    if (!made) {
        return {};
    }

    auto committed = construction.Commit();
    return committed ? committed.Value().Handle() : ObjectHandle{};
}

} // namespace

TEST(InspectorPanel_ShowsTreeForOneActor) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InspectorPanelScene setup(env);
    REQUIRE(setup.Start(env));
    CHECK(!setup.TreeShown());
    REQUIRE(setup.OpenLevel());
    CHECK(!setup.TreeShown());

    const ObjectHandle one[] = {setup.first};
    REQUIRE(setup.Select(one));
    CHECK(setup.TreeShown());
    CHECK(setup.panel->Components()->Model().Actor() == setup.first);
    CHECK(setup.panel->Components()->Model().ItemCount() == 3u);
    CHECK(setup.panel->View()->TargetCount() == 1u);

    const ObjectHandle both[] = {setup.first, setup.second};
    REQUIRE(setup.Select(both));
    CHECK(!setup.TreeShown());
    CHECK(setup.panel->View()->TargetCount() == 2u);

    REQUIRE(setup.Select(one));
    REQUIRE(setup.TreeShown());
    REQUIRE(setup.scene.levels->Close(true));
    CHECK(!setup.TreeShown());
    CHECK(setup.panel->Components()->Model().Actor().IsNull());
}

// 레벨에 놓은 prefab 인스턴스는 읽기 전용이고 까닭이 있다(Docs/Design/Prefab 16.45.16절). 보통
// Actor와 함께 고르면 같은 행이 함께 잠긴다.
TEST(InspectorPanel_PlacedPrefabIsReadOnly) {
    constexpr StringView EnabledField = "SaveActor/Activation/enabled";
    AssetEnv env;
    REQUIRE(env.Ready());
    InspectorPanelScene setup(env);
    REQUIRE(setup.Start(env));
    REQUIRE(setup.OpenLevel());
    placed_prefab_test::PlacedPrefabMark mark(setup.Level());
    REQUIRE(mark.Place(setup.second));
    const auto editable = [&](Span<const ObjectHandle> objects) noexcept {
        const bool selected = setup.Select(objects);
        const auto field = setup.panel->View()->FindField(EnabledField);
        CHECK(selected && field.IsValid());
        return field.IsEditable();
    };
    const ObjectHandle plain[] = {setup.first};
    const ObjectHandle placed[] = {setup.second};
    const ObjectHandle both[] = {setup.first, setup.second};
    CHECK(editable(plain));
    CHECK(!editable(placed));
    CHECK(!editable(both));
    CHECK(editable(plain));

    editor::PlacedPrefabGate gate(*setup.scene.levels);
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(setup.Level().Objects(), setup.Level().Access(), setup.second,
                              "enabled", path)
                .IsOk());
    const editor::InspectorEditState refused = gate.EditState(setup.second, path.View());
    CHECK(refused.readOnly && !refused.note.IsEmpty());
    const editor::InspectorEditState allowed = gate.EditState(setup.first, path.View());
    CHECK(!allowed.readOnly && allowed.note.IsEmpty());
}

TEST(InspectorPanel_TreePickSelectsComponents) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InspectorPanelScene setup(env);
    REQUIRE(setup.Start(env));
    REQUIRE(setup.OpenLevel());
    REQUIRE(setup.Level().With<Actor>(
        setup.first, [](Actor& value) noexcept { return value.SetLabel("Main Door"); }));
    const ObjectHandle one[] = {setup.first};
    REQUIRE(setup.Select(one));
    CHECK(setup.ShownName() == StringView("Main Door"));
    editor::TransactionHistory& history = setup.Document().History();
    const usize records = history.UndoCount();

    setup.PickRow(setup.child);
    const ObjectHandle withChild[] = {setup.first, setup.child};
    CHECK(setup.SelectionIs(withChild));
    CHECK(history.UndoCount() == records + 1);
    CHECK(history.NextUndoTitle() == PanelTreePickTitle);
    CHECK(setup.panel->View()->TargetCount() == 1u);
    CHECK(setup.panel->View()
              ->FindField("SceneComponent/Transform/relativeTransform.translation")
              .IsValid());
    // 이름 줄은 소유 Actor 그대로다.
    CHECK(setup.ShownName() == StringView("Main Door"));

    // Actor 행을 고르면 컴포넌트가 풀린다.
    setup.PickRow(setup.first);
    CHECK(setup.SelectionIs(one));

    REQUIRE(history.Undo());
    CHECK(setup.SelectionIs(withChild));
    REQUIRE(history.Undo());
    CHECK(setup.SelectionIs(one));
}

TEST(InspectorPanel_LockedTreeKeepsEditorSelection) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InspectorPanelScene setup(env);
    REQUIRE(setup.Start(env));
    REQUIRE(setup.OpenLevel());
    const ObjectHandle one[] = {setup.first};
    const ObjectHandle other[] = {setup.second};
    REQUIRE(setup.Select(one));
    REQUIRE(setup.panel->View()->SetLocked(true));
    REQUIRE(setup.Select(other));
    CHECK(setup.panel->Components()->Model().Actor() == setup.first);

    setup.PickRow(setup.child);
    CHECK(setup.SelectionIs(other));
    CHECK(setup.panel->View()->IsLocked());
    CHECK(setup.panel->View()->TargetCount() == 1u);
    CHECK(setup.panel->View()
              ->FindField("SceneComponent/Transform/relativeTransform.translation")
              .IsValid());

    // 풀면 지금 선택을 따른다.
    REQUIRE(setup.panel->View()->SetLocked(false));
    CHECK(setup.panel->Components()->Model().Actor() == setup.second);
}

// 편집 모드가 보여 달라고 한 객체를 다음 선택 변경까지 보인다(51.7절). 레벨 선택은 그대로다.
TEST(InspectorPanel_InspectRequest) {
    constexpr StringView ChildField = "SceneComponent/Transform/relativeTransform.translation";
    constexpr StringView ActorField = "SaveActor/Activation/enabled";
    AssetEnv env;
    REQUIRE(env.Ready());
    InspectorPanelScene setup(env);
    REQUIRE(setup.Start(env));
    const ObjectHandle nothing[] = {ObjectHandle{}};
    // 열린 레벨이 없으면 아무 일도 없다.
    setup.scene.levels->RequestInspect(nothing);
    REQUIRE(setup.OpenLevel());
    const ObjectHandle other[] = {setup.second};
    REQUIRE(setup.Select(other));

    const ObjectHandle asked[] = {setup.child};
    setup.scene.levels->RequestInspect(asked);
    CHECK(setup.SelectionIs(other));
    CHECK(setup.panel->View()->TargetCount() == 1u);
    CHECK(setup.panel->View()->FindField(ChildField).IsValid());
    CHECK(setup.TreeShown());
    CHECK(setup.panel->Components()->Model().Actor() == setup.first);
    REQUIRE(setup.panel->Components()->Picked().Size() == 1);
    CHECK(setup.panel->Components()->Picked()[0] == setup.child);

    // 빈 목록과 이 World의 객체가 아닌 것은 레벨 선택으로 돌아간다.
    setup.scene.levels->RequestInspect({});
    CHECK(setup.panel->Components()->Model().Actor() == setup.second);
    setup.scene.levels->RequestInspect(asked);
    setup.scene.levels->RequestInspect(nothing);
    CHECK(setup.panel->Components()->Model().Actor() == setup.second);

    // 소유 Actor가 여럿이면 트리를 접는다.
    const ObjectHandle secondRoot = setup.scene.GiveRoot(setup.second);
    REQUIRE(!secondRoot.IsNull());
    const ObjectHandle mixed[] = {setup.child, secondRoot};
    setup.scene.levels->RequestInspect(mixed);
    CHECK(!setup.TreeShown());
    CHECK(setup.panel->View()->TargetCount() == 2u);

    // 레벨 선택이 바뀌면 그 선택을 보인다.
    const ObjectHandle one[] = {setup.first};
    REQUIRE(setup.Select(one));
    CHECK(setup.panel->Components()->Model().Actor() == setup.first);
    CHECK(setup.panel->Components()->Picked().IsEmpty());

    // 레벨 선택과 같은 줄을 트리에서 골라도 그 객체로 돌아간다. 기록은 없다.
    REQUIRE(setup.panel->View()->FindField(ActorField).IsValid());
    setup.scene.levels->RequestInspect(asked);
    CHECK(!setup.panel->View()->FindField(ActorField).IsValid());
    const usize records = setup.Document().History().UndoCount();
    setup.PickRow(setup.first);
    CHECK(setup.SelectionIs(one));
    CHECK(setup.Document().History().UndoCount() == records);
    CHECK(setup.panel->Components()->Picked().IsEmpty());
    CHECK(setup.panel->View()->FindField(ActorField).IsValid());

    // 잠긴 Inspector는 그대로다.
    REQUIRE(setup.panel->View()->SetLocked(true));
    const ObjectHandle otherRoot[] = {secondRoot};
    setup.scene.levels->RequestInspect(otherRoot);
    CHECK(setup.panel->Components()->Model().Actor() == setup.first);
    CHECK(setup.panel->Components()->Picked().IsEmpty());
}

// Actor도 컴포넌트도 아닌 레벨의 객체를 트리 없이 보인다. 섞여 있으면 Actor와 컴포넌트만이다.
TEST(InspectorPanel_InspectsOtherObjects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InspectorPanelScene setup(env);
    REQUIRE(setup.Start(env));
    REQUIRE(setup.OpenLevel());
    const ObjectHandle one[] = {setup.first};
    REQUIRE(setup.Select(one));

    const ObjectHandle part = PanelTestMakePart(setup.Level(), setup.second);
    REQUIRE(!part.IsNull());
    const ObjectHandle asked[] = {part};
    setup.scene.levels->RequestInspect(asked);
    CHECK(setup.SelectionIs(one));
    CHECK(!setup.TreeShown());
    CHECK(setup.panel->View()->TargetCount() == 1u);
    CHECK(!setup.panel->View()->FindField("SaveActor/Activation/enabled").IsValid());

    const ObjectHandle mixed[] = {part, setup.second};
    setup.scene.levels->RequestInspect(mixed);
    CHECK(setup.panel->Components()->Model().Actor() == setup.second);
    CHECK(setup.panel->View()->TargetCount() == 1u);

    // 레벨에 없는 것은 뺀다.
    const ObjectHandle some[] = {ObjectHandle{}, part};
    setup.scene.levels->RequestInspect(some);
    CHECK(!setup.TreeShown());
    CHECK(setup.panel->View()->TargetCount() == 1u);

    setup.scene.levels->RequestInspect({});
    CHECK(setup.TreeShown());
    CHECK(setup.panel->Components()->Model().Actor() == setup.first);
}

TEST(InspectorPanel_LockSurvivesRemovedComponent) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InspectorPanelScene setup(env);
    REQUIRE(setup.Start(env));
    REQUIRE(setup.OpenLevel());
    const editor::CommandResult added = setup.scene.levels->StructureCommands().AddComponent(
        setup.scene.Header(), setup.first, ObjectTypeIdOf<SceneComponent>());
    REQUIRE(added.IsSuccess());
    const ObjectHandle one[] = {setup.first};
    REQUIRE(setup.Select(one));
    REQUIRE(setup.panel->View()->SetLocked(true));
    setup.PickRow(added.created);
    REQUIRE(setup.panel->Components()->Picked().Size() == 1u);

    // 잠긴 탭이 보던 컴포넌트가 없어져도 Actor가 살아 있으면 잠긴 채 Actor를 보인다.
    REQUIRE(setup.Document().History().Undo()); // 선택 기록
    REQUIRE(setup.Document().History().Undo()); // 컴포넌트 더하기
    CHECK(setup.panel->View()->IsLocked());
    CHECK(setup.panel->Components()->Actor() == setup.first);
    CHECK(setup.panel->Components()->Picked().IsEmpty());
    CHECK(setup.panel->View()->TargetCount() == 1u);
    CHECK(setup.TreeShown());
}

TEST(InspectorPanel_TreeFollowsAddedComponents) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InspectorPanelScene setup(env);
    REQUIRE(setup.Start(env));
    REQUIRE(setup.OpenLevel());
    const ObjectHandle one[] = {setup.first};
    REQUIRE(setup.Select(one));
    const ComponentTreeView& tree = *setup.panel->Components();
    REQUIRE(tree.Model().ItemCount() == 3u);

    const editor::CommandResult added = setup.scene.levels->StructureCommands().AddComponent(
        setup.scene.Header(), setup.first, ObjectTypeIdOf<SceneComponent>());
    REQUIRE(added.IsSuccess());
    CHECK(tree.Model().ItemCount() == 4u);
    CHECK(tree.Model().FindByObject(added.created) != editor::ComponentTreeNoItem);
    REQUIRE(setup.Document().History().Undo());
    CHECK(tree.Model().ItemCount() == 3u);
}

} // namespace inspector_panel_tests_file

#endif
