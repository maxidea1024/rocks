#include "PlacedPrefabEditTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Prefab/PrefabSpawn.h>
#include <Prefab/PrefabSubsystem.h>
#include <TestSupport/Test.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>

// 놓은 prefab 인스턴스의 값을 원형 값으로 되돌리기와, 레벨이 저장하지 못하는 값 편집의 거부
// 시험이다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.17절). 세션이 연 그대로의 문서를 쓴다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace placed_prefab_value_tests_file {

using namespace rocks::placed_prefab_edit_test;
using editor::CommandIssue;
using editor::EditDocument;
using editor::PlacePrefabsRecorded;
using editor::TransactionScope;
using editor::WorldDocument;
using world_fixture::SubobjectSceneComponent;

namespace {

constexpr int32 EditedSetting = 21;
constexpr int32 PrefabSetting = SubobjectActor::DefaultPartSetting;

struct RefusalCounter final : editor::DocumentListener {
    void OnRevisionChanged(const EditDocument&, uint64) noexcept override {
    }

    void OnEditRefused(const EditDocument&, CommandIssue issue) noexcept override {
        ++count;
        last = issue;
    }

    uint32 count = 0;
    CommandIssue last = CommandIssue::None;
};

struct ValueScene : EditScene {
    using EditScene::EditScene;

    WorldDocument& Document() noexcept {
        return *expanded.levels->Document();
    }

    ObjectHandle Root() noexcept {
        auto root = GetWorld().With<SubobjectActor>(
            expanded.Expanded(), [](SubobjectActor& actor) noexcept { return actor.Root(); });
        return root ? root.Value() : ObjectHandle{};
    }

    ObjectHandle Part() noexcept {
        auto part = GetWorld().With<SubobjectActor>(
            expanded.Expanded(), [](SubobjectActor& actor) noexcept { return actor.Part(); });
        return part ? part.Value() : ObjectHandle{};
    }

    int32 Setting() noexcept {
        auto read = GetWorld().With<SubobjectSceneComponent>(
            Part(), [](SubobjectSceneComponent& part) noexcept { return part.setting; });
        return read ? read.Value() : 0;
    }

    bool PathOf(ObjectHandle object, StringView name, PropertyPathBuffer& path) noexcept {
        auto lease = GetWorld().Objects().AcquireType(GetWorld().Access(), object);
        return lease && ParsePropertyPath(lease.Value(), name, path).IsOk();
    }

    Result<EditOutcome> Edit(ObjectHandle object, StringView name, const FieldValue& value,
                             EditOrigin origin = EditOrigin::User) noexcept {
        PropertyPathBuffer path;
        if (!PathOf(object, name, path)) {
            return Result<EditOutcome>::Failure(ErrorCode::NotFound);
        }

        return EditField(GetWorld().Objects(), GetWorld().Access(),
                         Span<const ObjectHandle>(&object, 1), path.View(), value,
                         EditChangeKind::Committed, origin);
    }

    bool SetSetting(int32 number) noexcept {
        TransactionScope scope(History(), "Setting");
        FieldValue value(env.allocator);
        value.kind = ValueKind::Int32;
        value.signedInteger = number;
        auto edited = Edit(Part(), "setting", value);
        return edited && edited.Value().written == 1;
    }

    Result<EditOutcome> Reference(ObjectHandle probe, StringView name, ValueKind kind,
                                  ObjectHandle target,
                                  EditOrigin origin = EditOrigin::User) noexcept {
        FieldValue value(env.allocator);
        value.kind = kind;
        value.reference = target;
        return Edit(probe, name, value, origin);
    }

    bool Differs(ObjectHandle object, StringView name) noexcept {
        PropertyPathBuffer path;
        if (!PathOf(object, name, path)) {
            CHECK(false);
            return false;
        }

        const PropertyPath paths[] = {path.View()};
        bool differs[1] = {};
        auto answered = Document().FindDefaultDifferences(object, paths, differs);
        CHECK(answered && answered.Value());
        return differs[0];
    }

    Result<EditOutcome> Revert(Span<const ObjectHandle> objects, StringView name) noexcept {
        PropertyPathBuffer path;
        if (!PathOf(objects[0], name, path)) {
            return Result<EditOutcome>::Failure(ErrorCode::NotFound);
        }

        TransactionScope scope(History(), "Reset to Default");
        return Document().RevertToDefault(objects, path.View(), env.allocator, EditOrigin::User);
    }

    CommandIssue FieldIssue(ObjectHandle object, StringView name, EditChangeKind kind) noexcept {
        PropertyPathBuffer path;
        if (!PathOf(object, name, path)) {
            return CommandIssue::UnknownField;
        }

        return Document().FieldIssue(
            object, EditQuery{path.View().steps[0].fieldId, path.View(), EditOrigin::User, kind});
    }

    // 저장하고 다시 열어 레벨 파일에 남은 값 override를 센다.
    usize SavedOverrides() noexcept {
        if (!expanded.SaveSettled() || !expanded.levels->Close(true) ||
            !expanded.levels->Open(FixedId(GroupLevelId))) {
            CHECK(false);
            return 0;
        }

        PrefabWorld& prefabs = *GetWorld().GetSubsystem<PrefabSubsystem>()->Prefabs();
        const PrefabInstanceRecord* record =
            prefabs.FindInstance(prefabs.InstanceOf(expanded.Expanded()));
        CHECK(record != nullptr);
        return record != nullptr ? record->overrides.values.Size() : 0;
    }

    // 서로를 가리키는 Actor 둘의 prefab을 놓고 그 probe 둘을 찾는다.
    bool PlacePair(ObjectHandle& left, ObjectHandle& right) noexcept {
        Guid key;
        const PrefabPlace place[] = {PlaceAt(PairPrefabId, 0.0)};
        if (!AuthorPair() ||
            !PlacePrefabsRecorded(History(), GetWorld(), Level(), place, Span<Guid>(&key, 1))) {
            return false;
        }

        const Array<ObjectHandle> roots = ActorsOf(key);
        if (roots.Size() != 2) {
            return false;
        }

        left = ProbeOf(roots[0]);
        right = ProbeOf(roots[1]);
        return !left.IsNull() && !right.IsNull();
    }

    ObjectHandle ProbeOf(ObjectHandle actor) noexcept {
        ObjectHandle found;
        World& world = GetWorld();
        (void)world.With<Actor>(actor, [&](Actor& value) noexcept {
            for (const ObjectHandle component : value.Components()) {
                if (world.With<ReferenceProbeComponent>(component,
                                                        [](ReferenceProbeComponent&) noexcept {})) {
                    found = component;
                }
            }
        });
        return found;
    }
};

} // namespace

// 기본값은 클래스가 아니라 원형의 값이고, 되돌리면 값과 표지가 함께 사라진다.
TEST(PlacedPrefabValue_RevertsToPrefab) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ValueScene scene(env);
    REQUIRE(scene.Start());
    CHECK(!scene.Differs(scene.Part(), "setting"));
    REQUIRE(scene.SetSetting(EditedSetting));
    CHECK(scene.Differs(scene.Part(), "setting"));
    const ObjectHandle targets[] = {scene.Part()};
    auto reverted = scene.Revert(targets, "setting");
    REQUIRE(reverted);
    CHECK(reverted.Value().written == 1);
    CHECK(scene.Setting() == PrefabSetting);
    CHECK(!scene.Differs(scene.Part(), "setting"));

    // 되돌리기를 undo하면 고친 값과 표지가 돌아온다.
    REQUIRE(scene.History().Undo());
    CHECK(scene.Setting() == EditedSetting && scene.Differs(scene.Part(), "setting"));
    REQUIRE(scene.History().Redo());
    CHECK(scene.Setting() == PrefabSetting);
    CHECK(scene.SavedOverrides() == 0);
}

// 원형과 같은 값으로 고정한 override도 다른 것으로 보이고, 되돌리면 표지만 빠진다.
TEST(PlacedPrefabValue_RevertsSameValueOverride) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ValueScene scene(env);
    REQUIRE(scene.Start());
    REQUIRE(scene.SetSetting(EditedSetting) && scene.SetSetting(PrefabSetting));
    REQUIRE(scene.Differs(scene.Part(), "setting"));
    REQUIRE(scene.SavedOverrides() == 1);
    REQUIRE(scene.Differs(scene.Part(), "setting"));

    const ObjectHandle targets[] = {scene.Part()};
    auto reverted = scene.Revert(targets, "setting");
    REQUIRE(reverted);
    CHECK(reverted.Value().written == 0 && reverted.Value().unchanged == 1);
    CHECK(!scene.Differs(scene.Part(), "setting"));
    REQUIRE(scene.History().Undo());
    CHECK(scene.Differs(scene.Part(), "setting"));
    REQUIRE(scene.History().Redo());
    CHECK(scene.SavedOverrides() == 0);
}

// 인스턴스의 노드와 보통 Actor의 것을 함께 되돌린다. 보통 것의 기준은 클래스다.
TEST(PlacedPrefabValue_RevertsMixedTargets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ValueScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    SpawnParams params;
    params.level = scene.Level();
    auto plain = world.SpawnActor<SubobjectActor>(params);
    REQUIRE(plain);
    auto part = world.With<SubobjectActor>(
        plain.Value(), [](SubobjectActor& actor) noexcept { return actor.Part(); });
    REQUIRE(part);
    REQUIRE(scene.SetSetting(EditedSetting));
    FieldValue value(env.allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = EditedSetting;
    REQUIRE(scene.Edit(part.Value(), "setting", value));

    const ObjectHandle targets[] = {scene.Part(), part.Value()};
    auto reverted = scene.Revert(targets, "setting");
    REQUIRE(reverted);
    CHECK(reverted.Value().written == 2);
    CHECK(scene.Setting() == PrefabSetting);
}

// 인스턴스 안을 가리키는 참조는 받고, 밖을 가리키는 참조는 어느 길로 써도 값이 그대로다.
TEST(PlacedPrefabValue_RefusesOutsideReference) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ValueScene scene(env);
    REQUIRE(scene.Start());
    ObjectHandle left;
    ObjectHandle right;
    REQUIRE(scene.PlacePair(left, right));
    // 배치가 둘이라 Expanded()는 쓰지 못한다. 인스턴스 밖의 객체로 보통 Actor를 둔다.
    SpawnParams params;
    params.level = scene.Level();
    auto outside = scene.GetWorld().SpawnActor<SubobjectActor>(params);
    REQUIRE(outside);
    RefusalCounter refusals;
    REQUIRE(scene.Document().AddListener(refusals));
    const ObjectHandle before = scene.Pointed(left);
    const usize recorded = scene.History().UndoCount();

    for (const EditOrigin origin : {EditOrigin::User, EditOrigin::Tool}) {
        auto refused =
            scene.Reference(left, "strong", ValueKind::ObjectReference, outside.Value(), origin);
        REQUIRE(refused);
        CHECK(refused.Value().written == 0 && refused.Value().failed == 1);
        CHECK(refused.Value().firstError == ErrorCode::Unsupported);
    }

    auto weak = scene.Reference(left, "weak", ValueKind::WeakObjectReference, outside.Value());
    CHECK(weak && weak.Value().failed == 1);
    CHECK(scene.Pointed(left) == before);
    CHECK(scene.History().UndoCount() == recorded);
    CHECK(refusals.count == 3 && refusals.last == CommandIssue::PlacedPrefabReference);

    auto inside = scene.Reference(left, "strong", ValueKind::ObjectReference, right);
    CHECK(inside && inside.Value().written == 1);
    CHECK(scene.Pointed(left) == right);
    auto cleared = scene.Reference(left, "strong", ValueKind::ObjectReference, {});
    CHECK(cleared && cleared.Value().written == 1);
    CHECK(refusals.count == 3);

    // 고를 때 미리 묻는 답도 같다.
    FieldValue value(env.allocator);
    value.kind = ValueKind::ObjectReference;
    value.reference = outside.Value();
    CHECK(scene.Document().ValueIssue(left, value) == CommandIssue::PlacedPrefabReference);
    value.reference = right;
    CHECK(scene.Document().ValueIssue(left, value) == CommandIssue::None);
    scene.Document().RemoveListener(refusals);
}

// 최상위 루트의 자리와 Actor의 이름·폴더는 배치가 갖는다. 자리는 되돌리기만 된다.
TEST(PlacedPrefabValue_RefusesPlacementFields) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ValueScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle actor = scene.expanded.Expanded();
    const EditChangeKind committed = EditChangeKind::Committed;
    const EditChangeKind reset = EditChangeKind::ResetToDefault;
    CHECK(scene.FieldIssue(scene.Root(), "relativeTransform", committed) ==
          CommandIssue::PlacedPrefabTransform);
    CHECK(scene.FieldIssue(scene.Root(), "relativeTransform", reset) == CommandIssue::None);
    CHECK(scene.FieldIssue(scene.Part(), "relativeTransform", committed) == CommandIssue::None);
    CHECK(scene.FieldIssue(actor, Actor::LabelFieldName, committed) ==
          CommandIssue::PlacedPrefabIdentity);
    CHECK(scene.FieldIssue(actor, Actor::FolderIdFieldName, committed) ==
          CommandIssue::PlacedPrefabIdentity);
    CHECK(scene.FieldIssue(scene.Part(), "setting", committed) == CommandIssue::None);

    CHECK(scene.Document().TargetIssue(actor) == CommandIssue::None);

    // 물어볼 곳이 없으면 모두 막는다.
    scene.Document().SetPlacedPrefabValues(nullptr);
    CHECK(scene.Document().TargetIssue(actor) == CommandIssue::PlacedPrefab);
    CHECK(scene.FieldIssue(scene.Part(), "setting", committed) == CommandIssue::PlacedPrefab);
}

} // namespace placed_prefab_value_tests_file

#endif
