#include <Base/Compiler.h>

// 컴포넌트 편집 동작 시험이다(Docs/Design/RocksStrata 47.6.1절 — 화면 없이): 더하기 자리(루트 없음·
// 고른 것·루트·Scene이 아님)와 이름 번호·선택·기록 하나, 중간 실패의 취소, 이름 겹침·빈 이름·상한,
// 지운 뒤 고를 것과 자식, 지울 수 없는 것이 섞인 선택, 부착 판정마다 하나, 놓기와 되돌리기.
#if ROCKS_WITH_EDITOR_DATA

#include "EditorLevelSessionTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/ComponentActions.h>
#include <EditorBackend/WorldEditing/ComponentAttachCheck.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Environment/SphereReflectionCaptureComponent.generated.h>
#include <World/Environment/SphereReflectionCaptureComponent.h>
#include <World/Lights/PointLight.generated.h>
#include <World/Lights/PointLight.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/InspectorFixture.generated.h>
#include <WorldTestFixtures/TransientSceneFixture.generated.h>

using namespace rocks;

namespace component_actions_tests_file {

using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::CheckAttachComponents;
using editor::CommandIssue;
using editor::CommandResult;
using editor::CommandStatus;
using editor::ComponentActions;
using editor::ComponentAttachAction;
using editor::ComponentEditTarget;
using editor::ComponentLabelIssue;
using editor::SelectionMode;
using editor_level_session_test::LevelScene;
using editor_level_session_test::MainLevelId;
using world_fixture::EditorMarkerScene;
using world_fixture::InspectorProbeComponent;

namespace {

// 열린 레벨의 Actor 둘이다: plain(루트 없음)과 light(클래스가 선언한 광원 컴포넌트가 루트).
struct ActionScene {
    explicit ActionScene(AssetEnv& env) noexcept : scene(env), allocator(env.allocator) {
    }

    bool Start(AssetEnv& env) noexcept {
        if (!scene.Start(env) || !scene.levels->Open(FixedId(MainLevelId))) {
            return false;
        }

        plain = scene.Spawn();
        SpawnParams params;
        params.level = scene.levels->Level();
        const CommandResult spawned = scene.levels->StructureCommands().SpawnActor(
            scene.Header(), GeneratedType<PointLight>::Id(), params);
        light = spawned.created;
        lamp = scene.RootOf(light);
        return !plain.IsNull() && spawned.IsSuccess() && !lamp.IsNull();
    }

    ComponentEditTarget Target() noexcept {
        return {.allocator = &allocator,
                .world = &Level(),
                .document = &Document(),
                .commands = &scene.levels->Commands(),
                .structure = &scene.levels->StructureCommands()};
    }

    World& Level() noexcept {
        return *scene.levels->GetWorld();
    }

    editor::WorldDocument& Document() noexcept {
        return *scene.levels->Document();
    }

    usize Records() noexcept {
        return Document().History().UndoCount();
    }

    template <class T>
    ObjectHandle Add(ObjectHandle actor, ObjectHandle parent = {}) noexcept {
        const CommandResult added =
            ComponentActions::Add(Target(), Document().Revision(),
                                  {.actor = actor, .type = ObjectTypeIdOf<T>(), .parent = parent});
        CHECK(added.IsSuccess());
        return added.created;
    }

    bool SelectionIs(std::initializer_list<ObjectHandle> expected) noexcept {
        const Span<const ObjectHandle> actual = Document().Selection().Elements();
        if (actual.Size() != expected.size()) {
            return false;
        }

        usize index = 0;
        for (const ObjectHandle handle : expected) {
            if (actual[index++] != handle) {
                return false;
            }
        }

        return true;
    }

    ObjectHandle ParentOf(ObjectHandle component) noexcept {
        auto parent = Level().With<SceneComponent>(
            component, [](SceneComponent& value) noexcept { return value.Parent(); });
        return parent ? parent.Value() : ObjectHandle{};
    }

    bool LabelIs(ObjectHandle component, StringView expected) noexcept {
        auto same = Level().With<Component>(
            component, [expected](Component& value) noexcept { return value.Label() == expected; });
        return same && same.Value();
    }

    bool MobilityIs(ObjectHandle component, ComponentMobility expected) noexcept {
        auto mobility = Level().With<SceneComponent>(
            component, [](SceneComponent& value) noexcept { return value.Mobility(); });
        return mobility && mobility.Value() == expected;
    }

    void SetMobility(ObjectHandle component, ComponentMobility mobility) noexcept {
        CHECK(Level()
                  .With<SceneComponent>(
                      component,
                      [mobility](SceneComponent& value) noexcept { value.SetMobility(mobility); })
                  .IsOk());
    }

    ComponentAttachAction Verdict(std::initializer_list<ObjectHandle> dragged,
                                  ObjectHandle onto) noexcept {
        Array<ObjectHandle> handles(allocator);
        for (const ObjectHandle handle : dragged) {
            CHECK(handles.TryPushBack(handle).IsOk());
        }

        return CheckAttachComponents(Level(), handles.View(), onto).action;
    }

    LevelScene scene;
    Allocator& allocator;
    ObjectHandle plain{};
    ObjectHandle light{};
    ObjectHandle lamp{};
};

} // namespace

TEST(ComponentActions_AddPlacesNamesAndSelects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ActionScene setup(env);
    REQUIRE(setup.Start(env));

    // 루트가 없는 Actor면 새 SceneComponent가 루트다. 기록 하나이고 되돌리면 모두 돌아간다.
    const usize records = setup.Records();
    const ObjectHandle root = setup.Add<SceneComponent>(setup.plain);
    CHECK(setup.Records() == records + 1);
    CHECK(setup.Document().History().NextUndoTitle() == ComponentActions::AddTitle);
    CHECK(setup.scene.RootOf(setup.plain) == root);
    CHECK(setup.LabelIs(root, "Scene"));
    CHECK(setup.SelectionIs({setup.plain, root}));

    // 부모를 주지 않으면 루트, 주면 그것이다. 이름은 가장 작은 빈 번호다.
    const ObjectHandle first = setup.Add<SceneComponent>(setup.plain);
    CHECK(setup.ParentOf(first) == root);
    CHECK(setup.LabelIs(first, "Scene1"));
    const ObjectHandle second = setup.Add<SceneComponent>(setup.plain, first);
    CHECK(setup.ParentOf(second) == first);
    CHECK(setup.LabelIs(second, "Scene2"));

    // SceneComponent가 아닌 것은 붙이지 않고, 그것을 부모로 주면 루트에 붙는다.
    const ObjectHandle probe = setup.Add<InspectorProbeComponent>(setup.plain, first);
    CHECK(setup.LabelIs(probe, "InspectorProbe"));
    const ObjectHandle third = setup.Add<SceneComponent>(setup.plain, probe);
    CHECK(setup.ParentOf(third) == root);

    // 선언 컴포넌트가 루트인 Actor다.
    const ObjectHandle onLight = setup.Add<SceneComponent>(setup.light);
    CHECK(setup.ParentOf(onLight) == setup.lamp);

    // 되돌리면 앞 선택과 함께 돌아간다.
    REQUIRE(setup.Document().History().Undo());
    CHECK(setup.Level().GetOwningActor(onLight).IsNull() ||
          setup.Level().IsPendingDestroy(onLight));
    CHECK(setup.SelectionIs({setup.plain, third}));
}

// 클래스 기본값이 Static인 것도 부모의 이동성에 맞춰 붙는다(UE 더하기와 같다).
TEST(ComponentActions_AddMatchesParentMobility) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ActionScene setup(env);
    REQUIRE(setup.Start(env));
    const ObjectHandle root = setup.Add<SceneComponent>(setup.plain);
    const ObjectHandle onMovable = setup.Add<SphereReflectionCaptureComponent>(setup.plain);
    CHECK(setup.ParentOf(onMovable) == root);
    CHECK(setup.MobilityIs(onMovable, ComponentMobility::Movable));

    // 되돌렸다가 다시 하면 바꾼 이동성과 부모까지 돌아온다.
    REQUIRE(setup.Document().History().Undo());
    REQUIRE(setup.Document().History().Redo());
    CHECK(setup.ParentOf(onMovable) == root);
    CHECK(setup.MobilityIs(onMovable, ComponentMobility::Movable));

    setup.SetMobility(root, ComponentMobility::Stationary);
    const ObjectHandle onStationary = setup.Add<SphereReflectionCaptureComponent>(setup.plain);
    CHECK(setup.ParentOf(onStationary) == root);
    CHECK(setup.MobilityIs(onStationary, ComponentMobility::Stationary));
    const ObjectHandle movable = setup.Add<SceneComponent>(setup.plain);
    CHECK(setup.MobilityIs(movable, ComponentMobility::Movable));

    // Static 부모 밑에서는 기본값 그대로다.
    setup.SetMobility(root, ComponentMobility::Static);
    const ObjectHandle onStatic = setup.Add<SphereReflectionCaptureComponent>(setup.plain);
    CHECK(setup.ParentOf(onStatic) == root);
    CHECK(setup.MobilityIs(onStatic, ComponentMobility::Static));
}

// 이미 연 범위 안의 더하기는 선택을 두고, 범위를 취소하면 없던 일이 된다.
TEST(ComponentActions_AddWithinLeavesTheScopeOpen) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ActionScene setup(env);
    REQUIRE(setup.Start(env));
    const ObjectHandle root = setup.Add<SceneComponent>(setup.plain);
    const usize records = setup.Records();
    editor::CommandHeader header;
    header.document = setup.Document().Id();
    header.expectedRevision = setup.Document().Revision();
    editor::EditCommands& commands = setup.scene.levels->Commands();
    const CommandResult begun = commands.BeginTransaction(header, "Two Parts");
    REQUIRE(begun.IsSuccess());
    header.transactionId = begun.transactionId;
    header.expectedRevision = begun.revision;
    const editor::ComponentAddRequest request{
        .actor = setup.plain, .type = ObjectTypeIdOf<SceneComponent>(), .name = "Part"};
    const CommandResult first = ComponentActions::AddWithin(setup.Target(), header, request);
    REQUIRE(first.IsSuccess());
    header.expectedRevision = first.revision;
    const CommandResult second = ComponentActions::AddWithin(setup.Target(), header, request);
    REQUIRE(second.IsSuccess());
    CHECK(setup.LabelIs(first.created, "Part"));
    CHECK(setup.LabelIs(second.created, "Part1"));
    CHECK(setup.SelectionIs({setup.plain, root}));
    CHECK(commands.CancelTransaction(header).IsSuccess());
    CHECK(setup.Records() == records);
    CHECK(setup.Level().GetOwningActor(first.created).IsNull() ||
          setup.Level().IsPendingDestroy(first.created));
}

TEST(ComponentActions_AddWithoutSelectingAndRejects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ActionScene setup(env);
    REQUIRE(setup.Start(env));
    const ObjectHandle root = setup.Add<SceneComponent>(setup.plain);

    // 잠긴 탭의 더하기는 편집기 선택을 두고 간다.
    ComponentEditTarget quiet = setup.Target();
    quiet.selects = false;
    const CommandResult added =
        ComponentActions::Add(quiet, setup.Document().Revision(),
                              {.actor = setup.light, .type = ObjectTypeIdOf<SceneComponent>()});
    REQUIRE(added.IsSuccess());
    CHECK(!added.created.IsNull());
    CHECK(setup.SelectionIs({setup.plain, root}));

    // 메시 필드가 없는 타입에 메시를 주면 만들던 것까지 모두 취소된다.
    const usize records = setup.Records();
    auto before = setup.Level().GetComponents(setup.plain, {});
    REQUIRE(before);
    const CommandResult broken = ComponentActions::Add(setup.Target(), setup.Document().Revision(),
                                                       {.actor = setup.plain,
                                                        .type = ObjectTypeIdOf<SceneComponent>(),
                                                        .mesh = FixedId(MainLevelId)});
    CHECK(broken.status == CommandStatus::Rejected);
    CHECK(broken.issue == CommandIssue::UnknownField);
    CHECK(setup.Records() == records);
    CHECK(setup.SelectionIs({setup.plain, root}));
    auto after = setup.Level().GetComponents(setup.plain, {});
    REQUIRE(after);
    CHECK(after.Value() == before.Value());

    // Actor가 아니면 거부다.
    CHECK(ComponentActions::Add(setup.Target(), setup.Document().Revision(),
                                {.actor = root, .type = ObjectTypeIdOf<SceneComponent>()})
              .issue == CommandIssue::InvalidTarget);
    CHECK(ComponentActions::Add({}, 0, {}).issue == CommandIssue::UnknownDocument);
}

TEST(ComponentActions_RenameChecksNames) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ActionScene setup(env);
    REQUIRE(setup.Start(env));
    const ObjectHandle first = setup.Add<SceneComponent>(setup.light);
    const ObjectHandle second = setup.Add<SceneComponent>(setup.light);
    const auto rename = [&](ObjectHandle component, StringView text) noexcept {
        return ComponentActions::Rename(setup.Target(), setup.Document().Revision(), component,
                                        text);
    };
    const auto validate = [&](StringView text) noexcept {
        auto issue = ComponentActions::ValidateLabel(env.allocator, setup.Level(), first, text);
        CHECK(issue.IsOk());
        return issue ? issue.Value() : ComponentLabelIssue::TooLong;
    };

    usize records = setup.Records();
    CHECK(rename(first, "  Handle  ").IsSuccess());
    CHECK(setup.LabelIs(first, "Handle"));
    CHECK(setup.Records() == records + 1);
    CHECK(setup.Document().History().NextUndoTitle() == ComponentActions::RenameTitle);

    // 같은 이름이면 기록이 없다. 자기 이름은 겹침이 아니다.
    records = setup.Records();
    CHECK(rename(first, "Handle").IsSuccess());
    CHECK(setup.Records() == records);

    // 다른 컴포넌트의 이름(대소문자 무시)과 선언 컴포넌트의 필드 이름은 쓸 수 없다.
    CHECK(validate("scene1") == ComponentLabelIssue::Taken);
    CHECK(validate("PointLightComponent") == ComponentLabelIssue::Taken);
    CHECK(validate("Scene2") == ComponentLabelIssue::None);
    CHECK(rename(first, "scene1").issue == CommandIssue::InvalidValue);
    CHECK(setup.LabelIs(first, "Handle"));

    String longName(env.allocator);
    for (usize index = 0; index < Component::MaxLabelBytes; ++index) {
        REQUIRE(longName.TryAppend("a"));
    }

    CHECK(validate(longName.View()) == ComponentLabelIssue::None);
    REQUIRE(longName.TryAppend("a"));
    CHECK(validate(longName.View()) == ComponentLabelIssue::TooLong);

    // 빈 이름은 기본 이름으로 돌아간다.
    CHECK(rename(first, " ").IsSuccess());
    CHECK(setup.LabelIs(first, ""));
    String name(env.allocator);
    REQUIRE(ComponentActions::NameOf(setup.Level(), first, name));
    CHECK(name.View() == StringView("Scene"));

    // 이름이 빈 것 둘은 같은 이름을 보인다. 지금 이름 그대로면 받고, 다른 것은 그 이름을 쓰지
    // 못한다.
    CHECK(rename(second, "").IsSuccess());
    CHECK(validate("Scene") == ComponentLabelIssue::None);
    const ObjectHandle third = setup.Add<SceneComponent>(setup.light);
    REQUIRE(rename(third, "Handle").IsSuccess());
    CHECK(rename(third, "Scene").issue == CommandIssue::InvalidValue);

    // 다른 편집 경로도 상한을 넘으면 문서 규칙이 거부한다(WorldDocument::CheckEdit).
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(setup.Level().Objects(), setup.Level().Access(), third,
                              Component::LabelFieldName, path));
    FieldValue value(env.allocator);
    value.kind = ValueKind::Utf8String;
    REQUIRE(value.string.TryAssign(longName.View()));
    const ObjectHandle targets[] = {third};
    const CommandResult tooLong = setup.Target().commands->SetProperty(
        {.document = setup.Document().Id()}, targets, path.View(), value);
    CHECK(tooLong.issue == CommandIssue::DocumentRule);
    CHECK(setup.LabelIs(third, "Handle"));

    // 클래스가 선언한 컴포넌트는 바꾸지 않는다.
    CHECK(rename(setup.lamp, "Lamp").issue == CommandIssue::InvalidTarget);
    CHECK(rename({}, "Lamp").issue == CommandIssue::StaleTarget);
}

TEST(ComponentActions_DeleteSelectsWhatIsLeft) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ActionScene setup(env);
    REQUIRE(setup.Start(env));
    const ObjectHandle first = setup.Add<SceneComponent>(setup.light);
    const ObjectHandle second = setup.Add<SceneComponent>(setup.light);
    const ObjectHandle under = setup.Add<SceneComponent>(setup.light, second);
    const ObjectHandle probe = setup.Add<InspectorProbeComponent>(setup.light);
    const auto remove = [&](std::initializer_list<ObjectHandle> components) noexcept {
        Array<ObjectHandle> handles(env.allocator);
        for (const ObjectHandle handle : components) {
            CHECK(handles.TryPushBack(handle).IsOk());
        }

        return ComponentActions::Delete(setup.Target(), setup.Document().Revision(),
                                        handles.View());
    };

    // 앞 형제를 고른다. 자식은 부모의 부모에 다시 붙는다. 되돌리면 자리까지 돌아온다.
    const usize records = setup.Records();
    REQUIRE(remove({second}).IsSuccess());
    CHECK(setup.Records() == records + 1);
    CHECK(setup.Document().History().NextUndoTitle() == ComponentActions::DeleteTitle);
    CHECK(setup.SelectionIs({setup.light, first}));
    CHECK(setup.ParentOf(under) == setup.lamp);
    REQUIRE(setup.Document().History().Undo());
    CHECK(setup.ParentOf(under) == second);

    // 함께 지워지는 조상은 고르지 않는다.
    REQUIRE(remove({under, second}).IsSuccess());
    CHECK(setup.Document().History().NextUndoTitle() == ComponentActions::DeleteManyTitle);
    CHECK(setup.SelectionIs({setup.light, first}));

    // 앞 형제가 없으면 부모다. SceneComponent가 아닌 것은 앞의 같은 종류, 없으면 루트다.
    REQUIRE(remove({first}).IsSuccess());
    CHECK(setup.SelectionIs({setup.light, setup.lamp}));
    REQUIRE(remove({probe}).IsSuccess());
    CHECK(setup.SelectionIs({setup.light, setup.lamp}));

    // 지울 수 없는 것이 섞이면 나머지만 지우고 그것이 남는다. 모두 지울 수 없으면 거부다.
    const ObjectHandle extra = setup.Add<SceneComponent>(setup.light);
    const ObjectHandle mixed[] = {setup.lamp, extra};
    CHECK(ComponentActions::CanDelete(setup.Level(), mixed));
    REQUIRE(remove({setup.lamp, extra}).IsSuccess());
    CHECK(setup.SelectionIs({setup.light, setup.lamp}));
    const ObjectHandle declared[] = {setup.lamp};
    CHECK(!ComponentActions::CanDelete(setup.Level(), declared));
    CHECK(remove({setup.lamp}).issue == CommandIssue::NoTargets);
    CHECK(remove({setup.light}).issue == CommandIssue::InvalidTarget);
}

// 고른 것을 모두 복제할 수 있어야 켜진다. 사본은 `[Actor, 사본…]`으로 골라진다.
TEST(ComponentActions_Duplicate) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ActionScene setup(env);
    REQUIRE(setup.Start(env));
    const ObjectHandle first = setup.Add<SceneComponent>(setup.plain);
    const ObjectHandle second = setup.Add<SceneComponent>(setup.plain, first);
    const ObjectHandle passing =
        setup.Add<world_fixture::TransientSceneComponent>(setup.plain, first);
    World& world = setup.Level();
    const ObjectHandle both[] = {second, first};
    const ObjectHandle mixed[] = {second, passing};
    const ObjectHandle twoOwners[] = {second, setup.lamp};
    const ObjectHandle withActor[] = {setup.plain, second};
    const ObjectHandle nothing[] = {ObjectHandle{}};
    CHECK(ComponentActions::CanDuplicate(world, both));
    CHECK(ComponentActions::CanDuplicate(world, Span<const ObjectHandle>(&setup.lamp, 1)));
    CHECK(!ComponentActions::CanDuplicate(world, {}));
    CHECK(!ComponentActions::CanDuplicate(world, mixed));
    CHECK(!ComponentActions::CanDuplicate(world, twoOwners));
    CHECK(!ComponentActions::CanDuplicate(world, withActor));
    CHECK(!ComponentActions::CanDuplicate(world, nothing));

    const usize records = setup.Records();
    Array<ObjectHandle> copies(setup.allocator);
    const CommandResult made =
        ComponentActions::Duplicate(setup.Target(), setup.Document().Revision(), both, copies);
    REQUIRE(made.IsSuccess() && copies.Size() == 2);
    CHECK(made.created == copies[0]);
    CHECK(setup.Records() == records + 1);
    CHECK(setup.SelectionIs({setup.plain, copies[0], copies[1]}));
    // 루트(first)의 사본은 루트에, 그 자식의 사본은 루트의 사본에 붙는다.
    CHECK(setup.ParentOf(copies[1]) == first && setup.ParentOf(copies[0]) == copies[1]);

    // 잠긴 탭은 편집기 선택을 바꾸지 않는다.
    ComponentEditTarget locked = setup.Target();
    locked.selects = false;
    const ObjectHandle one[] = {second};
    REQUIRE(
        ComponentActions::Duplicate(locked, setup.Document().Revision(), one, copies).IsSuccess());
    CHECK(copies.Size() == 1);
    CHECK(!setup.Document().Selection().Contains(copies[0]));

    CHECK(ComponentActions::Duplicate(setup.Target(), setup.Document().Revision() + 5, one, copies)
              .status == CommandStatus::Conflict);
    CHECK(copies.IsEmpty());
    CHECK(ComponentActions::Duplicate({}, 0, one, copies).issue == CommandIssue::UnknownDocument);
}

TEST(ComponentActions_AttachVerdicts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ActionScene setup(env);
    REQUIRE(setup.Start(env));
    const ObjectHandle root = setup.Add<SceneComponent>(setup.plain);
    const ObjectHandle first = setup.Add<SceneComponent>(setup.plain);
    const ObjectHandle under = setup.Add<SceneComponent>(setup.plain, first);
    const ObjectHandle second = setup.Add<SceneComponent>(setup.plain);
    const ObjectHandle probe = setup.Add<InspectorProbeComponent>(setup.plain);
    const ObjectHandle marker = setup.Add<EditorMarkerScene>(setup.plain);
    const ObjectHandle other = setup.Add<SceneComponent>(setup.light);

    CHECK(setup.Verdict({second}, first) == ComponentAttachAction::Attach);
    CHECK(setup.Verdict({second, under}, first) == ComponentAttachAction::Attach);
    CHECK(setup.Verdict({under}, first) == ComponentAttachAction::Detach);
    CHECK(setup.Verdict({under}, setup.plain) == ComponentAttachAction::Attach);
    CHECK(setup.Verdict({probe}, first) == ComponentAttachAction::NotSceneComponent);
    CHECK(setup.Verdict({root}, first) == ComponentAttachAction::ClassComponent);
    CHECK(setup.Verdict({setup.lamp}, other) == ComponentAttachAction::ClassComponent);
    CHECK(setup.Verdict({second, root}, first) == ComponentAttachAction::SomeNotMovable);
    CHECK(setup.Verdict({first}, first) == ComponentAttachAction::Self);
    CHECK(setup.Verdict({first}, under) == ComponentAttachAction::Descendant);
    CHECK(setup.Verdict({first}, probe) == ComponentAttachAction::TargetNotSceneComponent);
    CHECK(setup.Verdict({first}, root) == ComponentAttachAction::AlreadyAttached);
    CHECK(setup.Verdict({first}, setup.plain) == ComponentAttachAction::AlreadyAttached);
    CHECK(setup.Verdict({first}, marker) == ComponentAttachAction::EditorOnlyTarget);
    CHECK(setup.Verdict({marker}, first) == ComponentAttachAction::Attach);
    // 다른 Actor의 것과 빈 목록이다.
    CHECK(setup.Verdict({other}, first) == ComponentAttachAction::Invalid);
    CHECK(setup.Verdict({}, first) == ComponentAttachAction::Invalid);
    // 여럿이면 하나라도 받지 못하는 까닭이 전체의 까닭이다.
    CHECK(setup.Verdict({second, first}, under) == ComponentAttachAction::Descendant);

    setup.SetMobility(second, ComponentMobility::Static);
    CHECK(setup.Verdict({second}, first) == ComponentAttachAction::StaticOnMovable);
    setup.SetMobility(second, ComponentMobility::Stationary);
    CHECK(setup.Verdict({second}, first) == ComponentAttachAction::StationaryOnMovable);
}

TEST(ComponentActions_DropAttachesAndDetaches) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ActionScene setup(env);
    REQUIRE(setup.Start(env));
    const ObjectHandle root = setup.Add<SceneComponent>(setup.plain);
    const ObjectHandle first = setup.Add<SceneComponent>(setup.plain);
    const ObjectHandle second = setup.Add<SceneComponent>(setup.plain);
    const ObjectHandle under = setup.Add<SceneComponent>(setup.plain, second);
    const auto drop = [&](Span<const ObjectHandle> dragged, ObjectHandle onto) noexcept {
        return ComponentActions::Drop(setup.Target(), setup.Document().Revision(), dragged, onto);
    };

    // 조상을 따라가는 것은 그대로다. 기록 하나다.
    const usize records = setup.Records();
    const ObjectHandle both[] = {second, under};
    REQUIRE(drop(both, first).IsSuccess());
    CHECK(setup.ParentOf(second) == first);
    CHECK(setup.ParentOf(under) == second);
    CHECK(setup.Records() == records + 1);
    CHECK(setup.Document().History().NextUndoTitle() == ComponentActions::AttachTitle);
    REQUIRE(setup.Document().History().Undo());
    CHECK(setup.ParentOf(second) == root);

    // 지금 부모에 놓으면 루트 아래로 뗀다.
    const ObjectHandle one[] = {under};
    REQUIRE(drop(one, second).IsSuccess());
    CHECK(setup.ParentOf(under) == root);
    CHECK(setup.Document().History().NextUndoTitle() == ComponentActions::DetachTitle);

    // 거부한 자리는 아무것도 바꾸지 않는다.
    const usize kept = setup.Records();
    const ObjectHandle self[] = {first};
    CHECK(drop(self, first).issue == CommandIssue::InvalidTarget);
    CHECK(setup.Records() == kept);
}

} // namespace component_actions_tests_file

#endif
