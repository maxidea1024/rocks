#include "PlacedPrefabEditTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Prefab/PrefabSubsystem.h>
#include <TestSupport/Test.h>
#include <World/SceneComponent.generated.h>

// prefab을 저장한 뒤 열린 레벨의 인스턴스를 맞추는 시험이다(Docs/Design/Prefab/
// 40-Pf10cPropagation.ko.md).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace placed_prefab_rebase_tests_file {

using namespace rocks::placed_prefab_edit_test;
using editor::DestroyActorsRecorded;
using editor::EditorLevelSession;
using editor::FindPlacedPrefab;
using editor::SelectionEvent;
using editor::SelectionListener;
using editor::SelectionMode;
using editor::SelectionSet;
using editor::TransactionScope;
using world_fixture::SubobjectSceneComponent;

namespace {

constexpr int32 EditedSetting = 21;
constexpr int32 RevisedSetting = 34;
constexpr int32 OldSetting = SubobjectActor::DefaultPartSetting;
constexpr uint64 RevisionSalt = 21;
// 고친 prefab에 더하는 루트의 NodeGuid다.
constexpr Guid AddedRootNode{0x47525053ull, 7};

// 배치한 prefab을 고쳐 저장하는 장면이다.
struct RebaseScene : EditScene {
    using EditScene::EditScene;

    bool Begin() noexcept {
        if (!Start()) {
            return false;
        }

        key = FindPlacedPrefab(GetWorld(), expanded.Expanded()).key;
        return key != Guid{};
    }

    EditorLevelSession& Levels() noexcept {
        return *expanded.levels;
    }

    EditorPackageSet& Packages() noexcept {
        return expanded.group.base.session.Packages();
    }

    // prefab의 값을 setting으로 바꿔 저장한다. addRoot면 루트를 하나 더해 모양도 바꾼다(다시
    // 펼쳐야 한다).
    bool SaveRevision(int32 setting, bool addRoot) noexcept {
        UniquePtr<World> author = MakeGroupWorld(env, "RevisionAuthor", RevisionSalt);
        if (author.Get() == nullptr) {
            return false;
        }

        bool saved = false;
        auto level = author->CreateLevel("Author");
        if (level) {
            Array<ObjectHandle> roots(env.allocator);
            SpawnParams params;
            params.level = level.Value();
            params.entityGuid = GroupRootNode;
            auto first = author->SpawnActor<SubobjectActor>(params);
            bool made = first && roots.TryPushBack(first.Value()) &&
                        Write(*author, PartOf(*author, first.Value()), setting);
            if (addRoot) {
                params.entityGuid = AddedRootNode;
                auto second = author->SpawnActor<SubobjectActor>(params);
                made = made && second && roots.TryPushBack(second.Value());
            }

            auto scope = expanded.group.base.session.BeginWrite();
            saved = made && scope &&
                    SavePrefab(env.allocator, Packages(), scope.Value().Lock(), *author,
                               MakePrefabBodySaveInput(roots.View()), FixedId(GroupPrefabId))
                        .IsOk();
        }

        return author->Shutdown().IsOk() && saved;
    }

    static ObjectHandle PartOf(World& world, ObjectHandle actor) noexcept {
        auto part = world.With<SubobjectActor>(
            actor, [](SubobjectActor& value) noexcept { return value.Part(); });
        return part ? part.Value() : ObjectHandle{};
    }

    static bool Write(World& world, ObjectHandle part, int32 setting) noexcept {
        return world
            .With<SubobjectSceneComponent>(
                part, [&](SubobjectSceneComponent& value) noexcept { value.setting = setting; })
            .IsOk();
    }

    // prefab의 원래 루트에서 나온 Actor다.
    ObjectHandle Main() noexcept {
        PrefabWorld& prefabs = *GetWorld().GetSubsystem<PrefabSubsystem>()->Prefabs();
        auto found = FindPrefabNode(prefabs, prefabs.FindInstanceByGuid(key), GroupRootNode);
        return found ? found.Value() : ObjectHandle{};
    }

    int32 Setting() noexcept {
        auto read = GetWorld().With<SubobjectSceneComponent>(
            PartOf(GetWorld(), Main()),
            [](SubobjectSceneComponent& part) noexcept { return part.setting; });
        return read ? read.Value() : -1;
    }

    // 기록하는 값 편집이다.
    bool EditSetting(int32 setting) noexcept {
        World& world = GetWorld();
        const ObjectHandle part = PartOf(world, Main());
        TransactionScope scope(History(), "Setting");
        PropertyPathBuffer path;
        auto lease = world.Objects().AcquireType(world.Access(), part);
        if (!lease || !ParsePropertyPath(lease.Value(), "setting", path)) {
            return false;
        }

        FieldValue value(env.allocator);
        value.kind = ValueKind::Int32;
        value.signedInteger = setting;
        auto edited = EditField(world.Objects(), world.Access(), Span<const ObjectHandle>(&part, 1),
                                path.View(), value, EditChangeKind::Committed, EditOrigin::User);
        return edited && edited.Value().written == 1;
    }

    // prefab을 저장한 쪽처럼 알리고 프레임 하나를 돌린다.
    void Propagate() noexcept {
        Levels().QueuePrefabRebase();
        Levels().UpdateWorldFrame(0.0);
    }

    Guid key;
};

// 선택이 새 객체로 이어질 때 맞추기를 한 번 더 부탁한다.
class RequestOnSelectionChange final : public SelectionListener {
public:
    explicit RequestOnSelectionChange(EditorLevelSession& levels) noexcept : levels_(levels) {
    }

    void OnSelectionChanged(const SelectionSet&, const SelectionEvent&) noexcept override {
        ++calls;
        levels_.QueuePrefabRebase();
    }

    uint32 calls = 0;

private:
    EditorLevelSession& levels_;
};

} // namespace

// 모양이 바뀐 prefab은 다시 펼친다. 인스턴스에서 고친 값, undo 기록, 선택이 새 객체로 이어진다.
TEST(PlacedPrefabRebase_RespawnKeepsUndoAndSelection) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RebaseScene scene(env);
    REQUIRE(scene.Begin());
    const ObjectHandle old = scene.Main();
    REQUIRE(scene.EditSetting(EditedSetting));
    const ObjectHandle picked[] = {old};
    auto& selection = scene.Levels().Document()->Selection();
    REQUIRE(selection.Apply({SelectionMode::Replace, picked}));
    REQUIRE(scene.expanded.SaveSettled());
    REQUIRE(!scene.Levels().IsDirty());

    REQUIRE(scene.SaveRevision(OldSetting, true));
    CHECK(!scene.Levels().HasPendingWorldFrame());
    scene.Levels().QueuePrefabRebase();
    CHECK(scene.Levels().HasPendingWorldFrame());
    scene.Levels().UpdateWorldFrame(0.0);
    const ObjectHandle fresh = scene.Main();
    REQUIRE(!fresh.IsNull() && fresh != old && !scene.IsAlive(old));
    CHECK(scene.ActorsOf(scene.key).Size() == 2);
    CHECK(scene.Setting() == EditedSetting);
    CHECK(selection.Count() == 1 && selection.Contains(fresh));
    CHECK(scene.Levels().IsDirty());
    CHECK(scene.Levels().PrefabRebaseIssues().IsEmpty());

    REQUIRE(scene.History().UndoCount() == 1);
    REQUIRE(scene.History().Undo());
    CHECK(scene.Setting() == OldSetting);
    REQUIRE(scene.History().Redo());
    CHECK(scene.Setting() == EditedSetting);
}

// 값만 바뀐 prefab은 객체를 그대로 두고 값만 쓴다. 그 값은 사용자가 고친 것으로 남지 않는다.
TEST(PlacedPrefabRebase_ValueChangeIsNotAnOverride) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RebaseScene scene(env);
    REQUIRE(scene.Begin());
    const ObjectHandle old = scene.Main();
    REQUIRE(scene.SaveRevision(RevisedSetting, false));
    scene.Propagate();
    CHECK(scene.Main() == old);
    CHECK(scene.Setting() == RevisedSetting);
    CHECK(scene.History().UndoCount() == 0);

    REQUIRE(scene.expanded.SaveSettled());
    REQUIRE(scene.Levels().Close(true));
    REQUIRE(scene.Levels().Open(FixedId(GroupLevelId)));
    PrefabWorld& prefabs = *scene.GetWorld().GetSubsystem<PrefabSubsystem>()->Prefabs();
    const PrefabInstanceRecord* record =
        prefabs.FindInstance(prefabs.FindInstanceByGuid(scene.key));
    REQUIRE(record != nullptr);
    CHECK(record->overrides.values.IsEmpty());
}

// 열린 Transaction과 Tryout이 끝날 때까지 기다린다. 기다리는 동안 셸은 쉴 수 있다.
TEST(PlacedPrefabRebase_WaitsUntilTheWorldIsFree) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RebaseScene scene(env);
    REQUIRE(scene.Begin());
    const ObjectHandle old = scene.Main();
    REQUIRE(scene.SaveRevision(RevisedSetting, true));
    {
        TransactionScope scope(scene.History(), "Busy");
        scene.Propagate();
        CHECK(!scene.Levels().HasPendingWorldFrame());
        CHECK(scene.IsAlive(old));
    }

    scene.Levels().SetPrefabRebasePaused(true);
    scene.Levels().UpdateWorldFrame(0.0);
    CHECK(!scene.Levels().HasPendingWorldFrame());
    CHECK(scene.IsAlive(old));

    scene.Levels().SetPrefabRebasePaused(false);
    CHECK(scene.Levels().HasPendingWorldFrame());
    scene.Levels().UpdateWorldFrame(0.0);
    CHECK(!scene.IsAlive(old));
    CHECK(scene.Setting() == RevisedSetting);
}

// 읽기 전용 레벨의 인스턴스는 맞추지 않고 부탁을 버린다. 셸은 다시 쉴 수 있다.
TEST(PlacedPrefabRebase_ReadOnlyLevelIsLeftAlone) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RebaseScene scene(env);
    REQUIRE(scene.Begin());
    const ObjectHandle old = scene.Main();
    REQUIRE(scene.SaveRevision(RevisedSetting, true));
    REQUIRE(scene.Packages().MarkWriteProtected(FixedId(GroupLevelId)));
    REQUIRE(scene.Levels().IsReadOnly());
    scene.Propagate();
    CHECK(scene.IsAlive(old) && scene.Main() == old);
    CHECK(scene.Setting() == OldSetting);
    CHECK(!scene.Levels().IsDirty());
    CHECK(!scene.Levels().HasPendingWorldFrame());
    CHECK(scene.Levels().PrefabRebaseIssues().IsEmpty());
}

// 맞추는 동안 온 부탁은 잃지 않고 다음 프레임에 한다. 바뀐 것이 없으면 객체를 그대로 둔다.
TEST(PlacedPrefabRebase_RequestWhileRunningWaitsForNextFrame) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RebaseScene scene(env);
    REQUIRE(scene.Begin());
    const ObjectHandle old = scene.Main();
    auto& selection = scene.Levels().Document()->Selection();
    const ObjectHandle picked[] = {old};
    REQUIRE(selection.Apply({SelectionMode::Replace, picked}));
    REQUIRE(scene.SaveRevision(RevisedSetting, true));

    RequestOnSelectionChange request(scene.Levels());
    REQUIRE(selection.AddListener(request));
    scene.Propagate();
    selection.RemoveListener(request);
    CHECK(request.calls == 1);
    const ObjectHandle fresh = scene.Main();
    REQUIRE(!fresh.IsNull() && fresh != old);
    CHECK(scene.Levels().HasPendingWorldFrame());

    scene.Levels().UpdateWorldFrame(0.0);
    CHECK(scene.Main() == fresh);
    CHECK(scene.Setting() == RevisedSetting);
    CHECK(!scene.Levels().HasPendingWorldFrame());
}

// 저장하지 않은 편집이 있는 prefab은 레벨로 퍼지지 않는다. 풀리면 따로 알리지 않아도 맞춘다.
TEST(PlacedPrefabRebase_UnsavedPrefabIsHeld) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RebaseScene scene(env);
    REQUIRE(scene.Begin());
    REQUIRE(scene.SaveRevision(RevisedSetting, false));
    REQUIRE(scene.Packages().SetDirty(FixedId(GroupPrefabId), true));
    scene.Propagate();
    CHECK(scene.Setting() == OldSetting);
    CHECK(!scene.Levels().IsDirty());
    CHECK(!scene.Levels().HasPendingWorldFrame());

    REQUIRE(scene.Packages().SetDirty(FixedId(GroupPrefabId), false));
    CHECK(scene.Levels().HasPendingWorldFrame());
    scene.Levels().UpdateWorldFrame(0.0);
    CHECK(scene.Setting() == RevisedSetting);
}

// 지운 동안 prefab을 저장했으면, undo로 되살린 인스턴스를 다음 프레임에 맞춘다.
TEST(PlacedPrefabRebase_RevivedInstanceFollows) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RebaseScene scene(env);
    REQUIRE(scene.Begin());
    const ObjectHandle old = scene.Main();
    {
        TransactionScope scope(scene.History(), "Delete");
        const ObjectHandle doomed[] = {old};
        REQUIRE(DestroyActorsRecorded(scene.History(), scene.GetWorld(), doomed));
    }

    REQUIRE(scene.SaveRevision(RevisedSetting, true));
    scene.Propagate();
    REQUIRE(scene.History().UndoCount() == 1);
    REQUIRE(scene.History().Undo());
    CHECK(scene.IsAlive(old) && scene.Setting() == OldSetting);
    CHECK(scene.Levels().HasPendingWorldFrame());
    scene.Levels().UpdateWorldFrame(0.0);
    CHECK(scene.ActorsOf(scene.key).Size() == 2);
    CHECK(scene.Setting() == RevisedSetting);

    REQUIRE(scene.History().Redo());
    CHECK(scene.PlacedCount() == 0);
    REQUIRE(scene.History().Undo());
    CHECK(scene.PlacedCount() == 1);
}

} // namespace placed_prefab_rebase_tests_file

#endif
