#include "PlacedPrefabEditTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/ActorDuplicate.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Prefab/PrefabSpawn.h>
#include <Prefab/PrefabSubsystem.h>
#include <TestSupport/Test.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>

// 편집이 남기는 명시 override 표지의 시험이다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.17절
// "명시 표지(E9)"). 원형과 같은 값으로 돌려놓은 편집은 표지가 있을 때만 저장에 남으므로, 저장하고
// 다시 연 레벨의 override 수로 표지를 본다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace placed_prefab_mark_tests_file {

using namespace rocks::placed_prefab_edit_test;
using editor::DuplicateActorsRecorded;
using editor::TransactionScope;
using world_fixture::SubobjectSceneComponent;

namespace {

constexpr int32 EditedSetting = 21;
constexpr int32 PrefabSetting = SubobjectActor::DefaultPartSetting;

struct MarkScene : EditScene {
    using EditScene::EditScene;

    // expanded.Start는 한 번만 부른다.
    bool Open() noexcept {
        if (!started_) {
            started_ = expanded.Start(env);
        }

        return started_ && expanded.levels->Open(FixedId(GroupLevelId)).IsOk() &&
               !expanded.Expanded().IsNull();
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

    bool Edit(StringView name, const FieldValue& value) noexcept {
        World& world = GetWorld();
        const ObjectHandle part = Part();
        PropertyPathBuffer path;
        auto lease = world.Objects().AcquireType(world.Access(), part);
        if (!lease || !ParsePropertyPath(lease.Value(), name, path)) {
            return false;
        }

        auto edited = EditField(world.Objects(), world.Access(), Span<const ObjectHandle>(&part, 1),
                                path.View(), value, EditChangeKind::Committed, EditOrigin::User);
        return edited && edited.Value().written == 1;
    }

    bool SetSetting(int32 number) noexcept {
        FieldValue value(env.allocator);
        value.kind = ValueKind::Int32;
        value.signedInteger = number;
        return Edit("setting", value);
    }

    // Transaction 하나로 고치고 그 번호를 돌려준다.
    uint64 Change(int32 number) noexcept {
        TransactionScope scope(History(), "Setting");
        return SetSetting(number) ? History().OpenId() : 0;
    }

    uint64 Hide() noexcept {
        TransactionScope scope(History(), "Hide");
        FieldValue value(env.allocator);
        value.kind = ValueKind::Bool;
        return Edit("visible", value) ? History().OpenId() : 0;
    }

    // 저장하고 다시 열어 레벨 파일에 남은 값 override를 센다.
    usize SavedOverrides() noexcept {
        if (!expanded.SaveSettled() || !expanded.levels->Close(true) || !Open()) {
            CHECK(false);
            return 0;
        }

        PrefabWorld& prefabs = *GetWorld().GetSubsystem<PrefabSubsystem>()->Prefabs();
        const PrefabInstanceRecord* record =
            prefabs.FindInstance(prefabs.InstanceOf(expanded.Expanded()));
        CHECK(record != nullptr);
        return record != nullptr ? record->overrides.values.Size() : 0;
    }

private:
    bool started_ = false;
};

// 끌기가 쓰는 값이다.
struct SettingDrag {
    World* world = nullptr;
    int32 setting = 0;
};

EditWrite WriteSetting(void* user, ObjectHandle object, uint32 index) noexcept {
    (void)index;
    auto& drag = *static_cast<SettingDrag*>(user);
    auto written = drag.world->With<SubobjectSceneComponent>(
        object, [&](SubobjectSceneComponent& part) noexcept {
            const bool changed = part.setting != drag.setting;
            part.setting = drag.setting;
            return changed;
        });
    return written ? EditWrite{EditWriteState::Written, written.Value()}
                   : EditWrite{EditWriteState::NotWritten, false, written.Error()};
}

} // namespace

// 원형과 같은 값으로 돌려놓은 편집도 override로 남는다.
TEST(PlacedPrefabMark_EditedValueStaysOverride) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MarkScene scene(env);
    REQUIRE(scene.Open());
    REQUIRE(scene.Setting() == PrefabSetting);
    REQUIRE(scene.Change(EditedSetting) != 0 && scene.Change(PrefabSetting) != 0);
    CHECK(scene.SavedOverrides() == 1);
    CHECK(scene.Setting() == PrefabSetting);
}

// 복제한 인스턴스도 원형과 같은 값의 override를 갖고, undo와 redo 뒤에도 잃지 않는다.
TEST(PlacedPrefabMark_CopyKeepsMarks) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MarkScene scene(env);
    REQUIRE(scene.Open());
    REQUIRE(scene.Change(EditedSetting) != 0 && scene.Change(PrefabSetting) != 0);
    const ObjectHandle sources[] = {scene.expanded.Expanded()};
    ObjectHandle copies[1];
    {
        TransactionScope scope(scene.History(), "Duplicate");
        REQUIRE(DuplicateActorsRecorded(scene.History(), scene.GetWorld(), sources, {}, copies));
    }

    REQUIRE(scene.History().Undo() && scene.History().Redo());
    REQUIRE(scene.expanded.SaveSettled() && scene.expanded.levels->Close(true) &&
            scene.expanded.levels->Open(FixedId(GroupLevelId)));
    PrefabWorld& prefabs = *scene.GetWorld().GetSubsystem<PrefabSubsystem>()->Prefabs();
    Array<PrefabInstanceId> placed(env.allocator);
    REQUIRE(prefabs.CollectInstances(scene.Level(), placed));
    REQUIRE(placed.Size() == 2);
    for (const PrefabInstanceId id : placed) {
        const PrefabInstanceRecord* record = prefabs.FindInstance(id);
        REQUIRE(record != nullptr);
        CHECK(record->overrides.values.Size() == 1);
    }
}

// 표지도 값과 함께 되돌아간다.
TEST(PlacedPrefabMark_UndoTakesMarksBack) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MarkScene scene(env);
    REQUIRE(scene.Open());
    TransactionHistory& history = scene.History();
    REQUIRE(scene.Change(EditedSetting) != 0 && scene.Change(PrefabSetting) != 0);
    // 표지 단계 때문에 Transaction이 늘지 않는다.
    CHECK(history.UndoCount() == 2);
    REQUIRE(history.Undo());
    REQUIRE(history.Undo());
    REQUIRE(history.Redo());
    REQUIRE(history.Redo());
    REQUIRE(history.Undo());
    REQUIRE(history.Undo());
    CHECK(scene.Setting() == PrefabSetting);
    CHECK(scene.SavedOverrides() == 0);
}

TEST(PlacedPrefabMark_RedoBringsMarksBack) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MarkScene scene(env);
    REQUIRE(scene.Open());
    TransactionHistory& history = scene.History();
    REQUIRE(scene.Change(EditedSetting) != 0 && scene.Change(PrefabSetting) != 0);
    REQUIRE(history.Undo());
    REQUIRE(history.Undo());
    REQUIRE(history.Redo());
    REQUIRE(history.Redo());
    CHECK(scene.SavedOverrides() == 1);
}

// 취소한 Transaction은 표지를 남기지 않는다.
TEST(PlacedPrefabMark_CancelledTransactionLeavesNoMark) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MarkScene scene(env);
    REQUIRE(scene.Open());
    TransactionHistory& history = scene.History();
    {
        TransactionScope scope(history, "Setting");
        REQUIRE(scene.SetSetting(EditedSetting) && scene.SetSetting(PrefabSetting));
        REQUIRE(history.Cancel(history.OpenId()));
    }

    CHECK(history.UndoCount() == 0);
    CHECK(scene.Setting() == PrefabSetting);
    CHECK(scene.SavedOverrides() == 0);
}

// 끌기는 취소했거나 시작한 값으로 돌아와 끝났으면 표지가 없다.
TEST(PlacedPrefabMark_DragMarksOnlyCommittedChange) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MarkScene scene(env);
    REQUIRE(scene.Open());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    const ObjectHandle part = scene.Part();
    PropertyPathBuffer path;
    {
        auto lease = world.Objects().AcquireType(world.Access(), part);
        REQUIRE(lease && ParsePropertyPath(lease.Value(), "setting", path));
    }

    const EditItem items[] = {{path.View(), EditChangeKind::Committed}};
    const EditRequest request{Span<const ObjectHandle>(&part, 1), items, EditOrigin::User};
    SettingDrag drag{&world, EditedSetting};
    {
        TransactionScope scope(history, "Drag");
        auto edit = InteractiveEdit::Begin(world.Objects(), world.Access(), request);
        REQUIRE(edit);
        REQUIRE(edit.Value().Update(&WriteSetting, &drag));
        REQUIRE(edit.Value().Cancel());
    }

    CHECK(scene.Setting() == PrefabSetting);
    {
        TransactionScope scope(history, "Drag");
        auto edit = InteractiveEdit::Begin(world.Objects(), world.Access(), request);
        REQUIRE(edit);
        REQUIRE(edit.Value().Update(&WriteSetting, &drag));
        drag.setting = PrefabSetting;
        REQUIRE(edit.Value().Commit(&WriteSetting, &drag));
    }

    CHECK(scene.SavedOverrides() == 0);
}

// 같은 객체의 다른 필드를 뒤에 고쳤어도, 고른 편집의 값과 표지가 함께 되돌아간다.
TEST(PlacedPrefabMark_ReversesOneField) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MarkScene scene(env);
    REQUIRE(scene.Open());
    TransactionHistory& history = scene.History();
    const uint64 chosen[] = {scene.Change(EditedSetting)};
    REQUIRE(chosen[0] != 0 && scene.Hide() != 0);
    auto reversed = history.Reverse(chosen, {}, "Reverse");
    REQUIRE(reversed);
    CHECK(reversed.Value().kept == 0);
    CHECK(scene.Setting() == PrefabSetting);
    // 남은 것은 visible 하나다.
    CHECK(scene.SavedOverrides() == 1);
}

} // namespace placed_prefab_mark_tests_file

#endif
