#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "InputContextScene.h"

#include <InputActions/Haptics/HapticEffectAsset.generated.h>
#include <InputActions/Haptics/HapticEffectAsset.h>
#include <TestSupport/Test.h>

// 입력 컨텍스트의 매핑 편집 시험이다(Docs/Design/InputActions 9.4절 — IA6c4a).
using namespace rocks;
using namespace rocks::input_context_test;
using editor::InputDropSide;

namespace input_context_editing_tests_file {

// 매핑을 더하면 액션도 actions에 붙고, 빈 액션은 붙지 않는다. 하나가 undo 하나다.
TEST(InputContextEditing_AddsMappingAndHoldsItsAction) {
    AssetEnv env;
    EditingScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(editor::AddInputMapping(scene.target, BaseInputMappings, scene.aim));
    CHECK(scene.BindingsAre({scene.jump, scene.fire, scene.aim}));
    CHECK(scene.ActionsAre({scene.jump, scene.fire, scene.aim}));
    CHECK(scene.Bindings()[2].key.IsEmpty());

    REQUIRE(editor::AddInputMapping(scene.target, BaseInputMappings, {}));
    CHECK(scene.BindingsAre({scene.jump, scene.fire, scene.aim, Guid{}}));
    CHECK(scene.ActionsAre({scene.jump, scene.fire, scene.aim}));

    REQUIRE(scene.Undo() && scene.Undo());
    CHECK(scene.BindingsAre({scene.jump, scene.fire}));
    CHECK(scene.ActionsAre({scene.jump, scene.fire}));
    REQUIRE(scene.Redo());
    CHECK(scene.BindingsAre({scene.jump, scene.fire, scene.aim}));
    CHECK(scene.ActionsAre({scene.jump, scene.fire, scene.aim}));
}

// 매핑이 남은 액션은 붙잡고, 마지막 매핑이 지워진 액션은 놓는다.
TEST(InputContextEditing_ReleasesActionWithItsLastMapping) {
    AssetEnv env;
    EditingScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(editor::AddInputMapping(scene.target, BaseInputMappings, scene.jump));
    REQUIRE(editor::RemoveInputMapping(scene.target, BaseInputMappings, 0));
    CHECK(scene.BindingsAre({scene.fire, scene.jump}));
    CHECK(scene.ActionsAre({scene.jump, scene.fire}));

    REQUIRE(editor::RemoveInputMapping(scene.target, BaseInputMappings, 1));
    CHECK(scene.BindingsAre({scene.fire}) && scene.ActionsAre({scene.fire}));
    REQUIRE(scene.Undo());
    CHECK(scene.BindingsAre({scene.fire, scene.jump}));
    CHECK(scene.ActionsAre({scene.jump, scene.fire}));
}

// 묶음 지우기는 떨어져 있는 매핑도 모두 지우고, 모두 지우기는 액션까지 비운다.
TEST(InputContextEditing_RemovesGroupAndClears) {
    AssetEnv env;
    EditingScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(editor::AddInputMapping(scene.target, BaseInputMappings, scene.jump));
    REQUIRE(editor::RemoveInputMappingGroup(scene.target, BaseInputMappings, scene.jump));
    CHECK(scene.BindingsAre({scene.fire}) && scene.ActionsAre({scene.fire}));

    REQUIRE(editor::ClearInputMappings(scene.target, BaseInputMappings));
    CHECK(scene.Bindings().IsEmpty() && scene.Context()->actions.IsEmpty());
    REQUIRE(scene.Undo());
    CHECK(scene.BindingsAre({scene.fire}) && scene.ActionsAre({scene.fire}));
}

// 액션을 바꾸면 묶음의 매핑이 모두 바뀐다. 이미 있던 액션이면 합쳐졌다고 알린다.
TEST(InputContextEditing_ChangesActionAndReportsCombining) {
    AssetEnv env;
    EditingScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(editor::AddInputMapping(scene.target, BaseInputMappings, scene.jump));
    const auto changed = editor::SetInputMappingAction(scene.target, BaseInputMappings, scene.jump,
                                                       AssetId{scene.aim});
    REQUIRE(changed);
    CHECK(!changed.Value());
    CHECK(scene.BindingsAre({scene.aim, scene.fire, scene.aim}));
    CHECK(scene.ActionsAre({scene.fire, scene.aim}));

    const auto combined = editor::SetInputMappingAction(scene.target, BaseInputMappings, scene.aim,
                                                        AssetId{scene.fire});
    REQUIRE(combined);
    CHECK(combined.Value());
    CHECK(scene.BindingsAre({scene.fire, scene.fire, scene.fire}));
    CHECK(scene.ActionsAre({scene.fire}));

    // 비우면 액션 없는 묶음이 된다.
    const auto cleared =
        editor::SetInputMappingAction(scene.target, BaseInputMappings, scene.fire, {});
    REQUIRE(cleared);
    CHECK(!cleared.Value());
    CHECK(scene.BindingsAre({Guid{}, Guid{}, Guid{}}) && scene.Context()->actions.IsEmpty());
}

// 입력 액션이 아니거나 없는 에셋은 오류이고 매핑은 그대로다.
TEST(InputContextEditing_RejectsWrongAction) {
    AssetEnv env;
    EditingScene scene(env);
    REQUIRE(scene.ready);
    const AssetId hit = scene.Create<input::HapticEffectAsset>("/Game/Hit");
    REQUIRE(!hit.IsNull());
    const auto wrong =
        editor::SetInputMappingAction(scene.target, BaseInputMappings, scene.jump, hit);
    CHECK(!wrong && wrong.Error() == ErrorCode::TypeMismatch);
    CHECK(!editor::SetInputMappingAction(scene.target, BaseInputMappings, scene.jump,
                                         AssetId{{0x45494134, 1}}));
    const auto added = editor::AddInputMapping(scene.target, BaseInputMappings, hit.value);
    CHECK(!added && added.Error() == ErrorCode::TypeMismatch);
    CHECK(scene.BindingsAre({scene.jump, scene.fire}) &&
          scene.ActionsAre({scene.jump, scene.fire}));
    CHECK(!scene.Undo());
}

// 매핑은 묶음 안에서, 묶음은 묶음끼리 옮긴다.
TEST(InputContextEditing_MovesMappingAndGroup) {
    AssetEnv env;
    EditingScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(editor::MoveInputMappingGroup(scene.target, BaseInputMappings, scene.jump, scene.fire,
                                          InputDropSide::Below));
    CHECK(scene.BindingsAre({scene.fire, scene.jump}));
    REQUIRE(scene.Undo());
    CHECK(scene.BindingsAre({scene.jump, scene.fire}));

    // 다른 액션의 매핑 위로는 옮기지 않는다.
    const auto across =
        editor::MoveInputMapping(scene.target, BaseInputMappings, 0, 1, InputDropSide::Below);
    CHECK(!across && across.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.BindingsAre({scene.jump, scene.fire}));
}

// 키를 바꾸고, 같은 키면 undo를 남기지 않는다.
TEST(InputContextEditing_ChangesKey) {
    AssetEnv env;
    EditingScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(editor::SetInputMappingKey(scene.target, BaseInputMappings, 1, "SpaceBar"));
    CHECK(scene.Bindings()[1].key.View() == "SpaceBar" && scene.Bindings()[0].key.IsEmpty());
    REQUIRE(editor::SetInputMappingKey(scene.target, BaseInputMappings, 1, "SpaceBar"));
    REQUIRE(scene.Undo());
    CHECK(scene.Bindings()[1].key.IsEmpty());
    CHECK(!scene.Undo());
    const auto range = editor::SetInputMappingKey(scene.target, BaseInputMappings, 2, "SpaceBar");
    CHECK(!range && range.Error() == ErrorCode::InvalidArgument);
}

// 프로필의 매핑만 쓰는 액션도 붙잡고, 프로필을 지우면 놓는다.
TEST(InputContextEditing_ProfileMappingsHoldActions) {
    AssetEnv env;
    EditingScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(editor::AddInputMappingProfile(scene.target));
    REQUIRE(scene.Context()->data.profileOverrides.Size() == 1u);
    CHECK(scene.Context()->data.profileOverrides[0].profile.IsEmpty());
    REQUIRE(editor::AddInputMapping(scene.target, 0, scene.aim));
    CHECK(scene.Context()->data.profileOverrides[0].bindings.Size() == 1u);
    CHECK(scene.BindingsAre({scene.jump, scene.fire}));
    CHECK(scene.ActionsAre({scene.jump, scene.fire, scene.aim}));

    const auto range = editor::RemoveInputMappingProfile(scene.target, 1);
    CHECK(!range && range.Error() == ErrorCode::InvalidArgument);
    REQUIRE(editor::RemoveInputMappingProfile(scene.target, 0));
    CHECK(scene.ActionsAre({scene.jump, scene.fire}));
    REQUIRE(scene.Undo());
    CHECK(scene.ActionsAre({scene.jump, scene.fire, scene.aim}));
    REQUIRE(editor::ClearInputMappingProfiles(scene.target));
    CHECK(scene.Context()->data.profileOverrides.IsEmpty());
    CHECK(scene.ActionsAre({scene.jump, scene.fire}));
}

// 바뀔 것이 없으면 성공하고 undo를 남기지 않는다. 없는 목록·번호와 빈 재료는 오류다.
TEST(InputContextEditing_SkipsNoOpsAndRejectsBadTargets) {
    AssetEnv env;
    EditingScene scene(env);
    REQUIRE(scene.ready);
    CHECK(editor::RemoveInputMappingGroup(scene.target, BaseInputMappings, scene.aim));
    const auto same = editor::SetInputMappingAction(scene.target, BaseInputMappings, scene.jump,
                                                    AssetId{scene.jump});
    CHECK(same && !same.Value());
    CHECK(!scene.Undo());

    const auto range = editor::RemoveInputMapping(scene.target, BaseInputMappings, 2);
    CHECK(!range && range.Error() == ErrorCode::InvalidArgument);
    const auto profile = editor::AddInputMapping(scene.target, 0, scene.jump);
    CHECK(!profile && profile.Error() == ErrorCode::InvalidArgument);
    const auto empty = editor::ClearInputMappings({}, BaseInputMappings);
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.BindingsAre({scene.jump, scene.fire}));
}

} // namespace input_context_editing_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
