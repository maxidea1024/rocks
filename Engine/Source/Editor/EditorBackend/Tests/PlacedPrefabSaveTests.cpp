#include "ExpandedLevelTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <Prefab/PrefabSpawn.h>
#include <Prefab/PrefabSubsystem.h>
#include <TestSupport/Test.h>

// 편집 레벨 세션이 놓은 prefab 인스턴스를 저장에 옮기는 시험이다(Docs/Design/Prefab/
// 38-Pf10Stages.ko.md 16.45.17절 "서비스의 수명", "명시 표지(E9)"의 채우기).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace placed_prefab_save_tests_file {

using namespace rocks::expanded_level_test;
using world_fixture::SubobjectSceneComponent;

namespace {

constexpr int32 EditedSetting = 21;

// 배치 하나가 펼쳐진 레벨을 열고 닫으며 인스턴스의 값을 본다.
struct SaveScene {
    explicit SaveScene(AssetEnv& env) noexcept : expanded(env) {
    }

    bool Start(AssetEnv& env) noexcept {
        return expanded.Start(env) && Open();
    }

    bool Open() noexcept {
        return expanded.levels->Open(FixedId(GroupLevelId)).IsOk() && !expanded.Expanded().IsNull();
    }

    bool SaveAndReopen() noexcept {
        return expanded.SaveSettled() && expanded.levels->Close(true).IsOk() && Open();
    }

    World& GetWorld() noexcept {
        return *expanded.levels->GetWorld();
    }

    ObjectHandle Part() noexcept {
        auto part = GetWorld().With<SubobjectActor>(
            expanded.Expanded(), [](SubobjectActor& actor) noexcept { return actor.Part(); });
        return part ? part.Value() : ObjectHandle{};
    }

    // 편집 명령은 아직 인스턴스를 거부하므로 값을 바로 쓴다.
    bool SetSetting(int32 value) noexcept {
        return GetWorld()
            .With<SubobjectSceneComponent>(Part(),
                                           [&](SubobjectSceneComponent& part) noexcept {
                                               part.setting = value;
                                               return true;
                                           })
            .IsOk();
    }

    int32 Setting() noexcept {
        auto read = GetWorld().With<SubobjectSceneComponent>(
            Part(), [](SubobjectSceneComponent& part) noexcept { return part.setting; });
        return read ? read.Value() : 0;
    }

    // 레벨 파일에서 읽은 값 override 수다.
    usize StoredValues() noexcept {
        PrefabWorld& prefabs = *GetWorld().GetSubsystem<PrefabSubsystem>()->Prefabs();
        const PrefabInstanceRecord* record =
            prefabs.FindInstance(prefabs.InstanceOf(expanded.Expanded()));
        CHECK(record != nullptr);
        return record != nullptr ? record->overrides.values.Size() : 0;
    }

    ExpandedScene expanded;
};

} // namespace

TEST(PlacedPrefabSave_ChangedValueSurvivesReopen) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SaveScene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Setting() == SubobjectActor::DefaultPartSetting);
    REQUIRE(scene.StoredValues() == 0);
    REQUIRE(scene.SetSetting(EditedSetting));
    REQUIRE(scene.SaveAndReopen());
    CHECK(scene.Setting() == EditedSetting);
    CHECK(scene.StoredValues() == 1);
}

// 저장돼 있던 override의 값이 원형과 같아져도 override로 남는다. 두 번째 저장은 그 사이 아무것도
// 고치지 않았으므로, 파일에서 읽은 override만으로 남겨야 한다.
TEST(PlacedPrefabSave_KeepsOverrideEqualToPrefab) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SaveScene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.SetSetting(EditedSetting));
    REQUIRE(scene.SaveAndReopen());
    REQUIRE(scene.StoredValues() == 1);

    REQUIRE(scene.SetSetting(SubobjectActor::DefaultPartSetting));
    REQUIRE(scene.SaveAndReopen());
    CHECK(scene.Setting() == SubobjectActor::DefaultPartSetting);
    CHECK(scene.StoredValues() == 1);

    REQUIRE(scene.SaveAndReopen());
    CHECK(scene.Setting() == SubobjectActor::DefaultPartSetting);
    CHECK(scene.StoredValues() == 1);
}

} // namespace placed_prefab_save_tests_file

#endif
