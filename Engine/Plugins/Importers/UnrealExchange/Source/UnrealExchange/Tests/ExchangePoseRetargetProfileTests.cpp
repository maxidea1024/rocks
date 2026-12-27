#include "ExchangePoseRetargetTestSupport.h"

#include <TestSupport/Test.h>
#include <stdio.h>

// UE의 프로필과 오버라이드 묶음이 RetargetProfile이 되는 시험이다(Docs/Design/UnrealExchange
// 26.7절). 칸마다의 줄은 ExchangePoseRetargetFieldTests.cpp가 본다.
using namespace rocks;
using namespace rocks::exchange_retarget_test;
namespace exchange_pose_retarget_profile_tests_file {

namespace {

using Row = ExchangePoseRetargetRow;

// 모든 종류의 변수다.
constexpr StringView Variables = R"([
  {"name": "Armed", "type": "Bool", "struct": "", "value": true},
  {"name": "Level", "type": "Int32", "struct": "", "value": 3},
  {"name": "Weight", "type": "Float", "struct": "", "value": 0.25},
  {"name": "Amount", "type": "Double", "struct": "", "value": 0.75},
  {"name": "Shift", "type": "Struct", "struct": "/Script/CoreUObject.Vector",
    "value": {"X": 1, "Y": 2, "Z": 3}},
  {"name": "Turn", "type": "Struct", "struct": "/Script/CoreUObject.Rotator",
    "value": {"Pitch": 0, "Yaw": 90, "Roll": 0}},
  {"name": "Spin", "type": "Struct", "struct": "/Script/CoreUObject.Quat",
    "value": {"X": 0, "Y": 0.6, "Z": 0, "W": 0.8}}])";

struct Line {
    StringView step;
    StringView chain;
    StringView field;
    StringView value;
    StringView curve = {};
    StringView gameValue = {};
};

bool IsName(RetargetAssetScene& scene, Name actual, StringView expected) noexcept {
    return actual == (expected.IsEmpty() ? Name{} : scene.Intern(expected));
}

// profile의 줄이 차례까지 lines와 같다.
bool HasLines(RetargetAssetScene& scene, const RetargetProfile& profile,
              Span<const Line> lines) noexcept {
    bool isSame = profile.overrides.Size() == lines.Size();
    for (usize index = 0; isSame && index < lines.Size(); ++index) {
        const RetargetOverride& change = profile.overrides[index];
        const Line& line = lines[index];
        isSame = IsName(scene, change.step, line.step) && IsName(scene, change.chain, line.chain) &&
                 change.field.View() == line.field && SameText(change.value.View(), line.value) &&
                 IsName(scene, change.curve, line.curve) &&
                 IsName(scene, change.gameValue, line.gameValue);
    }

    for (usize index = 0; !isSame && index < profile.overrides.Size(); ++index) {
        const RetargetOverride& change = profile.overrides[index];
        printf("      %s = %s\n", change.field.CStr(), change.value.CStr());
    }

    return isSame;
}

template <usize Count>
bool HasLines(RetargetAssetScene& scene, const RetargetProfile& profile,
              const Line (&lines)[Count]) noexcept {
    return HasLines(scene, profile, Span<const Line>(lines));
}

} // namespace

// 프로필은 op의 설정 전체를 가진다. 에셋과 다른 칸만 줄이 된다.
TEST(UnrealExchangePoseRetargetProfiles_Differences) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    const JsonEdit edits[] = {{"data.ops.0.properties.Settings.RotationAlpha", "0.5"},
                              {"data.ops.0.properties.Settings.ScaleVertical", "2"},
                              {"data.currentProfile", R"("Second")"},
                              {"data.profiles", R"([
          {"name": "First", "bApplySourceRetargetPose": true, "SourceRetargetPoseName": "None",
            "bApplyTargetRetargetPose": true, "TargetRetargetPoseName": "Lean",
            "bForceAllIKOff": true, "ops": [
              {"op": "Pelvis", "type": "/Script/IKRig.IKRetargetPelvisMotionOpSettings",
                "settings": {"bEnabled": true, "RotationAlpha": 0.5, "ScaleVertical": 1,
                  "TranslationOffsetGlobal": {"X": 0, "Y": 0, "Z": 5}, "bDebugDraw": false}},
              {"op": "FK", "type": "/Script/IKRig.IKRetargetFKChainsOpSettings", "settings": {
                "ChainsToRetarget": [
                  {"TargetChainName": "leg_l", "EnableFK": true, "RotationMode": "OneToOne",
                    "RotationAlpha": 1},
                  {"TargetChainName": "spine", "TranslationMode": "Absolute"}]}}]},
          {"name": "Second", "ops": []}])"}};
    Attempt attempt(scene, allocator, edits);
    REQUIRE(attempt.Clean() && attempt.retarget.Profiles().Size() == 2);
    const RetargetProfile& first = attempt.retarget.Profiles()[0];
    CHECK(first.name == scene.Intern("First") && !first.isActiveByDefault &&
          first.parent == Name{});
    // 이름이 빈 pose는 고르지 않은 것이다.
    CHECK(!first.changesSourcePose && first.sourcePose == Name{} && first.changesTargetPose &&
          first.targetPose == scene.Intern("Lean"));
    const Line lines[] = {{"Pelvis", "", "settings.globalOffset.x", "0"},
                          {"Pelvis", "", "settings.globalOffset.y", "0"},
                          {"Pelvis", "", "settings.globalOffset.z", "5"},
                          {"Pelvis", "", "settings.scaleVertical", "1"},
                          {"FK", "leg_l", "rotationMode", "OneToOne"},
                          {"FK", "spine", "translationMode", "Absolute"}};
    CHECK(HasLines(scene, first, lines));
    const RetargetProfile& second = attempt.retarget.Profiles()[1];
    CHECK(second.isActiveByDefault && second.overrides.IsEmpty() && !second.changesSourcePose);
    REQUIRE(attempt.WriteTo(scene));
    CHECK(PrintIssues(scene) == 0);
}

// 이름이 없는 항목은 같은 종류의 op 모두를 바꾼다. 끄기와, IK의 줄과, 발가락도 견준다.
TEST(UnrealExchangePoseRetargetProfiles_EveryOp) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    const JsonEdit edits[] = {
        {"data.ops.+", R"({"type": "/Script/IKRig.IKRetargetPelvisMotionOp", "properties":
                           {"Name": "Hips", "Settings": {}}})"},
        {"data.profiles", R"([
          {"name": "All", "ops": [
            {"op": "None", "type": "/Script/IKRig.IKRetargetPelvisMotionOpSettings",
              "settings": {"bEnabled": false}},
            {"op": "IK", "type": "/Script/IKRig.IKRetargetRunIKRigOpSettings", "settings": {
              "Chains": [{"TargetChainName": "leg_l", "bEnableIK": false},
                {"TargetChainName": "arm_l"}]}},
            {"op": "Floor", "type": "/Script/IKRig.IKRetargetFloorConstraintOpSettings",
              "settings": {"ChainsToAffect": [
                {"TargetChainName": "leg_r", "EnableFloorConstraint": true, "bUseFoot": true,
                  "Toes": {"AllToes": [{"ToeBone": {"BoneName": "toe_r"}}]}},
                {"TargetChainName": "leg_l", "EnableFloorConstraint": true, "bUseToes": true,
                  "Toes": {"AllToes": [{"ToeBone": {"BoneName": "foot_l"}},
                    {"ToeBone": {"BoneName": "toe_l"}, "Length": 7}]}}]}},
            {"op": "Copy", "type": "/Script/IKRig.IKRetargetCopyBasePoseOpSettings",
              "settings": {"bCopyBasePose": false, "CopyFromStart": {"BoneName": "pelvis"},
                "BonesToExclude": [{"BoneName": "head"}, {"BoneName": "hand_r"}]}}]}])"}};
    Attempt attempt(scene, allocator, edits);
    REQUIRE(attempt.Clean() && attempt.retarget.Profiles().Size() == 1);
    const Line lines[] = {{"Pelvis", "", "isEnabled", "false"},
                          {"IK", "leg_l", "isEnabled", "false"},
                          {"Floor", "", "settings.toes[2].length", "7"},
                          {"Copy", "", "isEnabled", "false"},
                          {"Copy", "", "settings.excludedBones[1]", "hand_r"},
                          {"Hips", "", "isEnabled", "false"}};
    CHECK(HasLines(scene, attempt.retarget.Profiles()[0], lines));
    REQUIRE(attempt.WriteTo(scene));
    CHECK(PrintIssues(scene) == 0);
}

// 항목은 설정 전체를 바꾸므로 op마다 하나만 남는다. UE는 이름이 같으면 뒤의 것을, 이름이 없는 것은
// 마지막 하나를 맨 뒤에 쓴다.
TEST(UnrealExchangePoseRetargetProfiles_LastEntry) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    constexpr StringView Pelvis = "/Script/IKRig.IKRetargetPelvisMotionOpSettings";
    constexpr StringView Chains = "/Script/IKRig.IKRetargetFKChainsOpSettings";
    struct Entry {
        StringView op;
        StringView type;
        StringView alpha;
    };

    const struct {
        Entry entries[3];
        // 남는 값이다. 비면 아무것도 바뀌지 않는다.
        StringView alpha;
        usize warnings;
    } cases[] = {
        {{{"Pelvis", Pelvis, "0.25"}, {"Pelvis", Pelvis, "0.5"}}, "0.5", 1},
        // 뒤의 것이 바꾸지 않는 칸은 앞의 값이 아니라 에셋의 값이다.
        {{{"Pelvis", Pelvis, "0.25"}, {"Pelvis", Pelvis, "1"}}, "", 1},
        {{{"None", Pelvis, "0.25"}, {"Pelvis", Pelvis, "0.5"}}, "0.25", 1},
        {{{"None", Pelvis, "0.25"}, {"None", Pelvis, "0.75"}, {"Pelvis", Pelvis, "0.5"}},
         "0.75",
         2},
        // 종류가 다른 뒤의 항목도 앞의 것을 없앤다.
        {{{"Pelvis", Pelvis, "0.25"}, {"Pelvis", Chains, "1"}}, "", 2},
        {{{"None", Pelvis, "0.25"}, {"None", "/Script/Other.Look", "1"}}, "", 2},
        {{{"Pelvis", Pelvis, "0.25"}, {"None", "/Script/Other.Look", "1"}}, "0.25", 1},
    };
    for (const auto& item : cases) {
        StringBuilder<1024> profiles(scene.env.allocator);
        profiles.Append("[{\"name\": \"A\", \"ops\": [");
        for (const Entry& entry : item.entries) {
            if (!entry.op.IsEmpty()) {
                profiles.AppendFormat("{}{{\"op\": \"{}\", \"type\": \"{}\", \"settings\": "
                                      "{{\"RotationAlpha\": {}}}}}",
                                      &entry == item.entries ? "" : ", ", entry.op, entry.type,
                                      entry.alpha);
            }
        }

        profiles.Append("]}]");
        Attempt attempt(scene, scene.env.allocator, JsonEdit{"data.profiles", profiles.View()});
        REQUIRE(attempt.Built() && attempt.retarget.Profiles().Size() == 1);
        const RetargetProfile& profile = attempt.retarget.Profiles()[0];
        CHECK(attempt.retarget.Warnings().Size() == item.warnings);
        const Line line[] = {{"Pelvis", "", "settings.rotationAlpha", item.alpha}};
        CHECK(item.alpha.IsEmpty() ? profile.overrides.IsEmpty() : HasLines(scene, profile, line));
    }
}

// UE의 프로필은 줄의 목록도 통째로 바꾼다. 빠진 사슬은 op이 다루지 않는다.
TEST(UnrealExchangePoseRetargetProfiles_MissingRows) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    const JsonEdit edits[] = {
        // 켜진 것만 끌 수 있다.
        {"data.ops.11.properties.Settings.ChainsToStretch.0.bEnabled", "true"},
        {"data.ops.12.properties.Settings.ChainsToAlign.0.bEnabled", "true"},
        {"data.ops.4.properties.Settings.Chains.0.BlendToSource", "0.5"},
        {"data.ops.6.properties.Settings.Chains.0.ScaleVertical", "2"},
        // 목표 op이 끈 사슬이다. 줄이 빠지면 끄지도 못한다.
        {"data.ops.2.properties.Settings.ChainsToRetarget.1.EnableIK", "false"},
        {"data.profiles", R"([{"name": "Bare", "ops": [
          {"op": "FK", "type": "/Script/IKRig.IKRetargetFKChainsOpSettings", "settings": {}},
          {"op": "Goals", "type": "/Script/IKRig.IKRetargetIKChainsOpSettings", "settings": {}},
          {"op": "IK", "type": "/Script/IKRig.IKRetargetRunIKRigOpSettings", "settings": {}},
          {"op": "Blend", "type": "/Script/IKRig.IKRetargetBlendToSourceOpSettings",
            "settings": {}},
          {"op": "Offset", "type": "/Script/IKRig.IKRetargetOffsetGoalsOpSettings",
            "settings": {}},
          {"op": "Scale", "type": "/Script/IKRig.IKRetargetScaleGoalsOpSettings", "settings": {}},
          {"op": "Stride", "type": "/Script/IKRig.IKRetargetStrideWarpingOpSettings",
            "settings": {}},
          {"op": "Plant", "type": "/Script/IKRig.IKRetargetSpeedPlantingOpSettings",
            "settings": {}},
          {"op": "Floor", "type": "/Script/IKRig.IKRetargetFloorConstraintOpSettings",
            "settings": {}},
          {"op": "Stretch", "type": "/Script/IKRig.IKRetargetStretchChainOpSettings",
            "settings": {}},
          {"op": "Poles", "type": "/Script/IKRig.IKRetargetAlignPoleVectorOpSettings",
            "settings": {}}]}])"}};
    Attempt attempt(scene, scene.env.allocator, edits);
    REQUIRE(attempt.Clean() && attempt.retarget.Profiles().Size() == 1);
    const Line lines[] = {{"FK", "spine", "isEnabled", "false"},
                          {"FK", "leg_l", "isEnabled", "false"},
                          {"Goals", "arm_l", "isEnabled", "false"},
                          {"Goals", "leg_l", "isEnabled", "false"},
                          // UE의 IK op은 줄이 없는 목표도 푼다. 대상 본의 자리에 둘 뿐이다.
                          {"IK", "arm_l", "positionAlpha", "0"},
                          {"IK", "arm_l", "rotationAlpha", "0"},
                          {"IK", "leg_l", "positionAlpha", "0"},
                          {"IK", "leg_l", "rotationAlpha", "0"},
                          {"IK", "leg_l", "isEnabled", "true"},
                          {"Blend", "arm_l", "blendToSource", "0"},
                          {"Offset", "arm_l", "alpha", "0"},
                          {"Offset", "leg_l", "alpha", "0"},
                          {"Scale", "arm_l", "scaleVertical", "1"},
                          {"Stride", "leg_r", "isEnabled", "false"},
                          {"Stride", "leg_l", "isEnabled", "false"},
                          {"Plant", "leg_r", "alpha", "0"},
                          {"Plant", "leg_l", "alpha", "0"},
                          {"Floor", "leg_r", "isEnabled", "false"},
                          {"Floor", "leg_l", "isEnabled", "false"},
                          {"Stretch", "spine", "isEnabled", "false"},
                          {"Poles", "arm_l", "isEnabled", "false"}};
    CHECK(HasLines(scene, attempt.retarget.Profiles()[0], lines));
    REQUIRE(attempt.WriteTo(scene));
    CHECK(PrintIssues(scene) == 0);
}

// UE의 프로필은 FK의 짝과 IK의 rig도 바꾼다. 비우면 그 op이 멈춘다. 다른 것으로 바꾸는 것은 옮길 수
// 없다(Warns).
TEST(UnrealExchangePoseRetargetProfiles_StoppedOps) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    const JsonEdit edits[] = {
        {"data.ops.1.properties.Settings.ChainsToRetarget.+", R"({"TargetChainName": "arm_r"})"},
        {"data.profiles", R"([
          {"name": "Part", "ops": [
            {"op": "FK", "type": "/Script/IKRig.IKRetargetFKChainsOpSettings", "settings": {
              "ChainMapping": {"ChainMap": [
                {"TargetChainName": "leg_l", "SourceChainName": "leg_l"},
                {"TargetChainName": "spine", "SourceChainName": "None"}]},
              "ChainsToRetarget": [{"TargetChainName": "spine"}, {"TargetChainName": "leg_l"},
                {"TargetChainName": "arm_r"}]}},
            {"op": "IK", "type": "/Script/IKRig.IKRetargetRunIKRigOpSettings", "settings": {
              "IKRigAsset": null,
              "Chains": [{"TargetChainName": "arm_l"}, {"TargetChainName": "leg_l"}]}}]},
          {"name": "Same", "ops": [
            {"op": "IK", "type": "/Script/IKRig.IKRetargetRunIKRigOpSettings", "settings": {
              "IKRigAsset": {"objectPath": "/Game/A/Target.Target"},
              "Chains": [{"TargetChainName": "arm_l"}, {"TargetChainName": "leg_l"}]}}]}])"}};
    Attempt attempt(scene, scene.env.allocator, edits);
    REQUIRE(attempt.Clean() && attempt.retarget.Profiles().Size() == 2);
    // arm_r은 에셋에서도 짝이 없다.
    const Line lines[] = {{"FK", "spine", "isEnabled", "false"}, {"IK", "", "isEnabled", "false"}};
    CHECK(HasLines(scene, attempt.retarget.Profiles()[0], lines));
    CHECK(attempt.retarget.Profiles()[1].overrides.IsEmpty());
}

// 프로필의 pose를 pose op이 다시 덮는다. pose op의 설정도 프로필이 바꾼다.
TEST(UnrealExchangePoseRetargetProfiles_Poses) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    constexpr StringView Asset = "data.ops.20.properties.Settings";
    constexpr StringView Bent = R"({"bOverrideSourcePose": true, "SourcePoseToUse": "Bent"})";
    constexpr StringView Named =
        R"("bApplySourceRetargetPose": true, "SourceRetargetPoseName": "Default Pose")";
    const struct {
        StringView assetOp;
        StringView profile;
        // 프로필의 pose op이다. 비면 항목이 없다.
        StringView profileOp;
        // 비면 바꾸지 않는다.
        StringView source;
    } cases[] = {
        // 에셋은 Bent를 골랐다.
        {"{}", Named, "", "Default Pose"},
        {"{}", R"("bApplySourceRetargetPose": true, "SourceRetargetPoseName": "None")", "", ""},
        {"{}", R"("bApplySourceRetargetPose": false, "SourceRetargetPoseName": "Default Pose")", "",
         ""},
        // 고른 것이 에셋과 같아도, 다른 프로필 위에 켤 수 있으므로 적는다.
        {"{}", R"("bApplySourceRetargetPose": true, "SourceRetargetPoseName": "Bent")", "", "Bent"},
        // pose op이 이긴다. 항목이 없으면 에셋의 것이다.
        {Bent, Named, "", ""},
        {Bent, Named, Bent, ""},
        {Bent, Named, R"({"bOverrideSourcePose": false})", "Default Pose"},
        {"{}", Named, Bent, ""},
        {"{}", R"("bForceAllIKOff": false)",
         R"({"bOverrideSourcePose": true, "SourcePoseToUse": "Default Pose"})", "Default Pose"},
        {"{}", Named, R"({"bOverrideSourcePose": true, "SourcePoseToUse": "None"})",
         "Default Pose"},
    };
    for (const auto& item : cases) {
        StringBuilder<1024> profiles(scene.env.allocator);
        profiles.AppendFormat("[{{\"name\": \"A\", {}, \"ops\": [", item.profile);
        if (!item.profileOp.IsEmpty()) {
            profiles.AppendFormat("{{\"op\": \"Poses\", \"type\": "
                                  "\"/Script/IKRig.IKRetargetPoseOpSettings\", \"settings\": {}}}",
                                  item.profileOp);
        }

        profiles.Append("]}]");
        const JsonEdit edits[] = {{Asset, item.assetOp}, {"data.profiles", profiles.View()}};
        Attempt attempt(scene, scene.env.allocator, edits);
        REQUIRE(attempt.Clean() && attempt.retarget.Profiles().Size() == 1);
        const RetargetProfile& profile = attempt.retarget.Profiles()[0];
        CHECK(profile.changesSourcePose == !item.source.IsEmpty() &&
              IsName(scene, profile.sourcePose, item.source));
        CHECK(!profile.changesTargetPose && profile.overrides.IsEmpty());
    }
}

// 사슬의 IK를 켜는지는 IK op과 목표 op이 함께 정한다. 프로필에서는 모두 바꾼 뒤의 값이다.
TEST(UnrealExchangePoseRetargetProfiles_IkSwitches) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    constexpr StringView Row = R"([{"TargetChainName": "arm_l"}, {"TargetChainName": "leg_l", )";
    const struct {
        bool assetGoalsOn;
        StringView goals;
        StringView ik;
        // leg_l의 새 값이다. 비면 그대로다.
        StringView value;
    } cases[] = {
        // 에셋의 leg_l은 목표 op이 켜져 있을 때만 꺼진다.
        {true, R"("EnableIK": true)", R"("bEnableIK": true)", "true"},
        {true, R"("EnableIK": true)", R"("bEnableIK": false)", ""},
        {true, R"("EnableIK": false)", R"("bEnableIK": false)", ""},
        {false, R"("EnableIK": false)", R"("bEnableIK": true)", "false"},
        {false, R"("EnableIK": true)", R"("bEnableIK": false)", "false"},
        {false, R"("EnableIK": true)", R"("bEnableIK": true)", ""},
    };
    for (const auto& item : cases) {
        StringBuilder<1024> profiles(scene.env.allocator);
        profiles.AppendFormat(
            R"([{{"name": "A", "ops": [
              {{"op": "Goals", "type": "/Script/IKRig.IKRetargetIKChainsOpSettings",
                "settings": {{"bEnabled": true, "ChainsToRetarget": {}{}}}]}}}},
              {{"op": "IK", "type": "/Script/IKRig.IKRetargetRunIKRigOpSettings",
                "settings": {{"Chains": {}{}}}]}}}}]}}])",
            Row, item.goals, Row, item.ik);
        const JsonEdit edits[] = {
            {"data.ops.2.properties.Settings.ChainsToRetarget.1.EnableIK", "false"},
            {"data.ops.2.properties.Settings.bEnabled", item.assetGoalsOn ? "true" : "false"},
            {"data.profiles", profiles.View()}};
        Attempt attempt(scene, scene.env.allocator, edits);
        REQUIRE(attempt.Clean() && attempt.retarget.Profiles().Size() == 1);
        const Array<RetargetOverride>& changes = attempt.retarget.Profiles()[0].overrides;
        usize found = 0;
        for (const RetargetOverride& change : changes) {
            if (change.step == scene.Intern("IK")) {
                ++found;
                CHECK(change.chain == scene.Intern("leg_l") && change.field.View() == "isEnabled" &&
                      change.value.View() == item.value);
            }
        }

        CHECK(found == (item.value.IsEmpty() ? 0u : 1u));
        CHECK(changes.Size() == found + (item.assetGoalsOn ? 0u : 1u));
    }
}

// 프로필의 값 가운데 Rocks에 둘 곳이 없는 것이다.
TEST(UnrealExchangePoseRetargetProfiles_Warns) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    const struct {
        StringView op;
        StringView key;
    } cases[] = {
        // 이름이 다르거나, 종류가 다르거나, 없는 종류다.
        {R"({"op": "Nobody", "type": "/Script/IKRig.IKRetargetFKChainsOpSettings",
             "settings": {}})",
         "/Script/IKRig.IKRetargetFKChainsOpSettings"},
        {R"({"op": "Pelvis", "type": "/Script/IKRig.IKRetargetFKChainsOpSettings",
             "settings": {}})",
         "/Script/IKRig.IKRetargetFKChainsOpSettings"},
        {R"({"op": "None", "type": "/Script/Other.LookSettings", "settings": {}})",
         "/Script/Other.LookSettings"},
        // op에 없는 줄이다.
        {R"({"op": "FK", "type": "/Script/IKRig.IKRetargetFKChainsOpSettings", "settings":
             {"ChainsToRetarget": [{"TargetChainName": "spine"}, {"TargetChainName": "leg_l"},
               {"TargetChainName": "head", "EnableFK": false}]}})",
         "ChainsToRetarget"},
        {R"({"op": "Pin", "type": "/Script/IKRig.IKRetargetPinBoneOpSettings", "settings":
             {"BonesToPin": []}})",
         "BonesToPin"},
        {R"({"op": "Floor", "type": "/Script/IKRig.IKRetargetFloorConstraintOpSettings",
             "settings": {"ChainsToAffect": [{"TargetChainName": "leg_r", "bUseFoot": true,
               "EnableFloorConstraint": true, "Toes": {"AllToes": []}},
               {"TargetChainName": "leg_l", "bUseToes": true, "EnableFloorConstraint": true,
                "Toes": {"AllToes": [{"ToeBone": {"BoneName": "foot_l"}},
                  {"ToeBone": {"BoneName": "toe_l"}}]}}]}})",
         "AllToes"},
        // step이 아니라 에셋의 값인 op이다.
        {R"({"op": "Source Scale", "type": "/Script/IKRig.IKRetargetScaleSourceOpSettings",
             "settings": {"SourceScaleFactor": 2}})",
         "SourceScaleFactor"},
        {R"({"op": "Source Scale", "type": "/Script/IKRig.IKRetargetScaleSourceOpSettings",
             "settings": {"bEnabled": false}})",
         "bEnabled"},
        {R"({"op": "Curves", "type": "/Script/IKRig.IKRetargetCurveRemapOpSettings", "settings":
             {"bEnabled": false, "CurvesToRemap": [
               {"SourceCurve": "Smile", "TargetCurve": "Grin"},
               {"SourceCurve": "Blink", "TargetCurve": "Shut"}]}})",
         "bEnabled"},
        // 다른 짝과 다른 rig다.
        {R"({"op": "FK", "type": "/Script/IKRig.IKRetargetFKChainsOpSettings", "settings":
             {"ChainsToRetarget": [{"TargetChainName": "spine"}, {"TargetChainName": "leg_l"}],
              "ChainMapping": {"ChainMap": [
                {"TargetChainName": "spine", "SourceChainName": "head"},
                {"TargetChainName": "leg_l", "SourceChainName": "leg_l"}]}}})",
         "ChainMapping"},
        {R"({"op": "IK", "type": "/Script/IKRig.IKRetargetRunIKRigOpSettings", "settings":
             {"IKRigAsset": {"objectPath": "/Game/A/Other.Other"},
              "Chains": [{"TargetChainName": "arm_l"}, {"TargetChainName": "leg_l"}]}})",
         "IKRigAsset"},
        {R"({"op": "Curves", "type": "/Script/IKRig.IKRetargetCurveRemapOpSettings", "settings":
             {"bCopyAllSourceCurves": false, "CurvesToRemap": [
               {"SourceCurve": "Smile", "TargetCurve": "Grin"},
               {"SourceCurve": "Blink", "TargetCurve": "Shut"}]}})",
         "bCopyAllSourceCurves"},
        // 읽을 수 없는 값은 앞의 값을 둔다. 바뀐 것으로 보이지 않는다.
        {R"({"op": "Stride", "type": "/Script/IKRig.IKRetargetStrideWarpingOpSettings",
             "settings": {"ForwardDirection": "Z", "DirectionChain": "spine", "ChainSettings": [
               {"TargetChainName": "leg_r"}, {"TargetChainName": "leg_l"}]}})",
         "ForwardDirection"},
    };
    for (const auto& item : cases) {
        StringBuilder<1024> profiles(scene.env.allocator);
        profiles.AppendFormat("[{{\"name\": \"A\", \"ops\": [{}]}}]", item.op);
        Attempt attempt(scene, scene.env.allocator, JsonEdit{"data.profiles", profiles.View()});
        CHECK(attempt.Warned(item.key, Row::Profiles));
        CHECK(attempt.retarget.Profiles().Size() == 1 &&
              attempt.retarget.Profiles()[0].overrides.IsEmpty());
    }

    // UE는 에셋의 값이 되는 op의 LOD를 보지 않는다.
    const JsonEdit lod{"data.profiles", R"([{"name": "A", "ops": [
        {"op": "Source Scale", "type": "/Script/IKRig.IKRetargetScaleSourceOpSettings",
          "settings": {"LODThreshold": 2}}]}])"};
    CHECK(Attempt(scene, scene.env.allocator, lod).Clean());
}

// 오버라이드 묶음의 이름, parent, 켜짐과, 여러 op의 바꿈이 차례대로 옮겨진다.
TEST(UnrealExchangePoseRetargetProfiles_OverrideSets) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    const JsonEdit edits[] = {{"data.profiles", R"([{"name": "Old", "ops": []}])"},
                              {"data.overrideSets", R"([
          {"Name": "Base", "ParentName": "None", "bActiveByDefault": true, "ops": [
            {"op": "FK", "changes": [
              {"path": [{"name": "ChainsToRetarget", "index": 1}, {"name": "RotationAlpha"}],
                "value": 0.5}]},
            {"op": "Pelvis", "changes": [{"path": [{"name": "bEnabled"}], "value": false}]}]},
          {"Name": "Child", "ParentName": "Base", "bActiveByDefault": false, "ops": [
            {"op": "Poses", "changes": [
              {"path": [{"name": "bOverrideTargetPose"}], "value": true},
              {"path": [{"name": "TargetPoseToUse"}], "value": "Lean"}]}]}])"}};
    Attempt attempt(scene, scene.env.allocator, edits);
    REQUIRE(attempt.Clean() && attempt.retarget.Profiles().Size() == 3);
    const RetargetProfile& base = attempt.retarget.Profiles()[1];
    CHECK(base.name == scene.Intern("Base") && base.parent == Name{} && base.isActiveByDefault);
    const Line lines[] = {{"FK", "leg_l", "rotationAlpha", "0.5"},
                          {"Pelvis", "", "isEnabled", "false"}};
    CHECK(HasLines(scene, base, lines));
    const RetargetProfile& child = attempt.retarget.Profiles()[2];
    CHECK(child.parent == scene.Intern("Base") && !child.isActiveByDefault &&
          child.overrides.IsEmpty() && !child.changesSourcePose && child.changesTargetPose &&
          child.targetPose == scene.Intern("Lean"));
    REQUIRE(attempt.WriteTo(scene));
    CHECK(PrintIssues(scene) == 0);
}

// 칸 여럿이 함께 정하는 값은 한 op의 바꿈을 모은 뒤의 값이다.
TEST(UnrealExchangePoseRetargetProfiles_SharedSwitches) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    const JsonEdit edits[] = {
        {"data.ops.2.properties.Settings.ChainsToRetarget.1.EnableIK", "false"},
        {"data.overrideSets", R"([{"Name": "Set", "ops": [
          {"op": "Copy", "changes": [
            {"path": [{"name": "bEnabled"}], "value": false},
            {"path": [{"name": "bCopyBasePose"}], "value": true}]},
          {"op": "IK", "changes": [
            {"path": [{"name": "Chains", "index": 1}, {"name": "bEnableIK"}], "value": true}]},
          {"op": "Goals", "changes": [
            {"path": [{"name": "ChainsToRetarget", "index": 1}, {"name": "EnableIK"}],
              "value": true}]},
          {"op": "Floor", "changes": [
            {"path": [{"name": "ChainsToAffect", "index": 0}, {"name": "Toes"},
              {"name": "Alpha"}], "value": 0.5},
            {"path": [{"name": "ChainsToAffect", "index": 0}, {"name": "bUseToes"}],
              "value": true}]}]}])"}};
    Attempt attempt(scene, scene.env.allocator, edits);
    REQUIRE(attempt.Clean() && attempt.retarget.Profiles().Size() == 1);
    const Line lines[] = {{"Copy", "", "isEnabled", "false"},
                          {"Copy", "", "isEnabled", "false"},
                          // 목표 op이 아직 끄고 있다.
                          {"IK", "leg_l", "isEnabled", "false"},
                          {"IK", "leg_l", "isEnabled", "true"},
                          // 발가락을 켜기 전에는 세기가 0이다.
                          {"Floor", "leg_r", "toeAlpha", "0"},
                          {"Floor", "leg_r", "usesFoot", "true"},
                          {"Floor", "leg_r", "toeAlpha", "0.5"}};
    CHECK(HasLines(scene, attempt.retarget.Profiles()[0], lines));
}

// 여러 칸이 정하는 값은 parent가 바꾼 뒤의 값에서 시작한다. parent가 목록의 뒤에 있어도 같다.
TEST(UnrealExchangePoseRetargetProfiles_ParentState) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    const JsonEdit edits[] = {{"data.overrideSets", R"([
        {"Name": "Leaf", "ParentName": "Middle", "ops": [
          {"op": "Floor", "changes": [
            {"path": [{"name": "ChainsToAffect", "index": 0}, {"name": "Toes"},
              {"name": "Alpha"}], "value": 0.5}]},
          {"op": "Copy", "changes": [{"path": [{"name": "bEnabled"}], "value": true}]},
          {"op": "IK", "changes": [
            {"path": [{"name": "Chains", "index": 1}, {"name": "bEnableIK"}], "value": true}]},
          {"op": "Poses", "changes": [
            {"path": [{"name": "bOverrideTargetPose"}], "value": false}]}]},
        {"Name": "Middle", "ParentName": "Top", "ops": []},
        {"Name": "Top", "ParentName": "None", "ops": [
          {"op": "Floor", "changes": [
            {"path": [{"name": "ChainsToAffect", "index": 0}, {"name": "bUseToes"}],
              "value": true}]},
          {"op": "Copy", "changes": [{"path": [{"name": "bCopyBasePose"}], "value": false}]},
          {"op": "Goals", "changes": [
            {"path": [{"name": "ChainsToRetarget", "index": 1}, {"name": "EnableIK"}],
              "value": false}]},
          {"op": "Poses", "changes": [
            {"path": [{"name": "bOverrideTargetPose"}], "value": true},
            {"path": [{"name": "TargetPoseToUse"}], "value": "Lean"}]}]}])"}};
    Attempt attempt(scene, scene.env.allocator, edits);
    REQUIRE(attempt.Clean() && attempt.retarget.Profiles().Size() == 3);
    const RetargetProfile& leaf = attempt.retarget.Profiles()[0];
    const Line lines[] = {{"Floor", "leg_r", "toeAlpha", "0.5"},
                          {"Copy", "", "isEnabled", "false"},
                          {"IK", "leg_l", "isEnabled", "false"}};
    CHECK(leaf.name == scene.Intern("Leaf") && HasLines(scene, leaf, lines));
    // parent가 바꾼 pose를 에셋의 것으로 되돌린다.
    CHECK(leaf.changesTargetPose && leaf.targetPose == scene.Intern("Default Pose"));
    CHECK(attempt.retarget.Profiles()[1].overrides.IsEmpty() &&
          !attempt.retarget.Profiles()[1].changesTargetPose);
    CHECK(attempt.retarget.Profiles()[2].overrides.Size() == 4 &&
          attempt.retarget.Profiles()[2].targetPose == scene.Intern("Lean"));

    // 돌고 도는 parent도 끝난다. 자신을 가리켜도 같다.
    const JsonEdit loop{"data.overrideSets", R"([
        {"Name": "A", "ParentName": "B", "ops": []}, {"Name": "B", "ParentName": "A", "ops": []},
        {"Name": "C", "ParentName": "C", "ops": []}, {"Name": "D", "ParentName": "Gone",
         "ops": []}])"};
    Attempt looped(scene, scene.env.allocator, loop);
    CHECK(looped.Clean() && looped.retarget.Profiles().Size() == 4);
}

// 목표 op을 켜고 끄면 그 op이 끄던 사슬의 IK도 바뀐다. 끈 목표 op의 EnableIK는 아무 일도 하지
// 않는다.
TEST(UnrealExchangePoseRetargetProfiles_GoalOpSwitch) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    const JsonEdit edits[] = {
        {"data.ops.2.properties.Settings.ChainsToRetarget.1.EnableIK", "false"},
        {"data.overrideSets", R"([{"Name": "Set", "ops": [{"op": "Goals", "changes": [
          {"path": [{"name": "bEnabled"}], "value": false},
          {"path": [{"name": "ChainsToRetarget", "index": 0}, {"name": "EnableIK"}],
            "value": false},
          {"path": [{"name": "bEnabled"}], "value": true}]}]}])"}};
    Attempt attempt(scene, scene.env.allocator, edits);
    REQUIRE(attempt.Clean() && attempt.retarget.Profiles().Size() == 1);
    const Line lines[] = {
        {"Goals", "", "isEnabled", "false"},   {"IK", "leg_l", "isEnabled", "true"},
        {"Goals", "", "isEnabled", "true"},    {"IK", "arm_l", "isEnabled", "false"},
        {"IK", "leg_l", "isEnabled", "false"},
    };
    CHECK(HasLines(scene, attempt.retarget.Profiles()[0], lines));
}

// rig의 목표가 세기를 가지면, op이 덮지 않는 동안 그 세기가 남는다. 프로필은 설정 전체를 담지만
// rig의 세기는 담지 않는다.
TEST(UnrealExchangePoseRetargetProfiles_RigGoalAlpha) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    const JsonEdit edits[] = {{"data.ops.3.goals.0.PositionAlpha", "0.5"},
                              // 목표 op이 켜져 있으면 UE는 세기를 1로 쓴다.
                              {"data.ops.2.properties.Settings.bEnabled", "false"},
                              {"data.profiles", R"([
          {"name": "Same", "ops": [{"op": "IK", "type": "/Script/IKRig.IKRetargetRunIKRigOpSettings",
            "settings": {"Chains": [{"TargetChainName": "arm_l", "bEnableIK": true,
              "bOverrideGoalAlpha": false, "FinalPositionAlpha": 1, "FinalRotationAlpha": 1},
              {"TargetChainName": "leg_l"}]}}]},
          {"name": "Own", "ops": [{"op": "IK", "type": "/Script/IKRig.IKRetargetRunIKRigOpSettings",
            "settings": {"Chains": [{"TargetChainName": "arm_l",
              "bOverrideGoalAlpha": true, "FinalPositionAlpha": 1},
              {"TargetChainName": "leg_l"}]}}]}])"},
                              {"data.overrideSets", R"([{"Name": "Set", "ops": [
          {"op": "IK", "changes": [
            {"path": [{"name": "Chains", "index": 0}, {"name": "FinalPositionAlpha"}],
              "value": 0.25},
            {"path": [{"name": "Chains", "index": 0}, {"name": "bOverrideGoalAlpha"}],
              "value": true},
            {"path": [{"name": "Chains", "index": 0}, {"name": "FinalRotationAlpha"}],
              "value": 0.75},
            {"path": [{"name": "Chains", "index": 1}, {"name": "bOverrideGoalAlpha"}],
              "value": true}]}]}])"}};
    Attempt attempt(scene, scene.env.allocator, edits);
    REQUIRE(attempt.Clean() && attempt.retarget.Profiles().Size() == 3);
    CHECK(attempt.retarget.Profiles()[0].overrides.IsEmpty());
    const Line own[] = {{"IK", "arm_l", "overridesGoalAlpha", "true"},
                        {"IK", "arm_l", "goalPositionAlpha", "1"},
                        {"IK", "arm_l", "goalRotationAlpha", "1"}};
    CHECK(HasLines(scene, attempt.retarget.Profiles()[1], own));
    const Line set[] = {// 덮기 전의 세기는 쓰이지 않는다. 덮을 때 함께 적는다.
                        {"IK", "arm_l", "overridesGoalAlpha", "true"},
                        {"IK", "arm_l", "goalPositionAlpha", "0.25"},
                        {"IK", "arm_l", "goalRotationAlpha", "1"},
                        {"IK", "arm_l", "goalRotationAlpha", "0.75"},
                        // rig에 세기가 없는 목표다.
                        {"IK", "leg_l", "overridesGoalAlpha", "true"}};
    CHECK(HasLines(scene, attempt.retarget.Profiles()[2], set));
}

// 커브와 변수에 이은 칸이다. 변수의 종류가 맞으면 저장한 값은 변수의 기본값이다.
TEST(UnrealExchangePoseRetargetProfiles_Bindings) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    const JsonEdit edits[] = {{"data.variables", Variables},
                              {"data.overrideSets", R"([{"Name": "Set", "ops": [
          {"op": "Pelvis", "changes": [
            {"path": [{"name": "bEnabled"}], "value": true, "variable": "Armed"},
            {"path": [{"name": "RotationAlpha"}], "value": 1, "variable": "Weight"},
            {"path": [{"name": "TranslationAlpha"}], "value": 1, "variable": "Amount"},
            {"path": [{"name": "TranslationOffsetLocal"}], "value": {"X": 0, "Y": 0, "Z": 0},
              "variable": "Shift"},
            {"path": [{"name": "RotationOffsetLocal"}], "value": {"Pitch": 0, "Yaw": 0, "Roll": 0},
              "variable": "Turn"},
            {"path": [{"name": "AffectIKVertical"}], "value": 0.125, "curve": "Dip",
              "variable": "Weight"},
            {"path": [{"name": "BlendToSourceTranslation"}], "value": 0.5, "variable": "Nobody"}]},
          {"op": "FK", "changes": [
            {"path": [{"name": "ChainsToRetarget", "index": 1}, {"name": "EnableFK"}],
              "value": true, "curve": "Walk"},
            {"path": [{"name": "ChainsToRetarget", "index": 1}, {"name": "RotationAlpha"}],
              "value": 1, "variable": "Weight"}]},
          {"op": "Goals", "changes": [
            {"path": [{"name": "ChainsToRetarget", "index": 0}, {"name": "EnableIK"}],
              "value": true, "variable": "Armed"}]},
          {"op": "Floor", "changes": [
            {"path": [{"name": "ChainsToAffect", "index": 1}, {"name": "Toes"},
              {"name": "Alpha"}], "value": 1, "curve": "Lift"},
            {"path": [{"name": "ChainsToAffect", "index": 0}, {"name": "bUseFoot"}],
              "value": true, "curve": "Land"}]}]}])"}};
    Attempt attempt(scene, scene.env.allocator, edits);
    REQUIRE(attempt.Clean() && attempt.retarget.Profiles().Size() == 1);
    REQUIRE(attempt.retarget.GameValues().Size() == 7);
    const RetargetGameValueKind kinds[] = {
        RetargetGameValueKind::Bool,    RetargetGameValueKind::Number,
        RetargetGameValueKind::Number,  RetargetGameValueKind::Number,
        RetargetGameValueKind::Vector,  RetargetGameValueKind::Rotation,
        RetargetGameValueKind::Rotation};
    for (usize index = 0; index < 7; ++index) {
        CHECK(attempt.retarget.GameValues()[index].kind == kinds[index]);
    }

    CHECK(attempt.retarget.GameValues()[5].name == scene.Intern("Turn"));
    const Line lines[] = {{"Pelvis", "", "isEnabled", "true", "", "Armed"},
                          {"Pelvis", "", "settings.rotationAlpha", "0.25", "", "Weight"},
                          {"Pelvis", "", "settings.translationAlpha", "0.75", "", "Amount"},
                          {"Pelvis", "", "settings.localOffset.x", "1"},
                          {"Pelvis", "", "settings.localOffset.y", "2"},
                          {"Pelvis", "", "settings.localOffset.z", "3"},
                          {"Pelvis", "", "settings.localOffset", "", "", "Shift"},
                          {"Pelvis", "", "settings.localRotationOffset.x", "0"},
                          {"Pelvis", "", "settings.localRotationOffset.y", "0"},
                          {"Pelvis", "", "settings.localRotationOffset.z", "0.7071067812"},
                          {"Pelvis", "", "settings.localRotationOffset.w", "0.7071067812"},
                          {"Pelvis", "", "settings.localRotationOffset", "", "", "Turn"},
                          // UE처럼 커브가 이긴다. 없는 변수는 값만 남긴다.
                          {"Pelvis", "", "settings.affectIkVertical", "0.125", "Dip"},
                          {"Pelvis", "", "settings.blendToSource", "0.5"},
                          {"FK", "leg_l", "isEnabled", "true", "Walk"},
                          {"FK", "leg_l", "rotationAlpha", "0.25", "", "Weight"},
                          {"IK", "arm_l", "isEnabled", "true", "", "Armed"},
                          {"Floor", "leg_l", "toeAlpha", "1", "Lift"},
                          {"Floor", "leg_r", "usesFoot", "true", "Land"}};
    CHECK(HasLines(scene, attempt.retarget.Profiles()[0], lines));
    REQUIRE(attempt.WriteTo(scene));
    CHECK(PrintIssues(scene) == 0);
}

// 이을 수 없는 칸은 알린다. UE는 잇는 칸을 Rocks가 잇지 못하면 값만 남기고, UE도 쓰지 못하는 종류면
// 아무것도 남기지 않는다.
TEST(UnrealExchangePoseRetargetProfiles_LostBindings) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    const struct {
        StringView op;
        StringView change;
        StringView key;
        usize lines;
    } cases[] = {
        // Rocks가 매 프레임 바꾸지 않는 칸이다.
        {"Pelvis", R"({"path": [{"name": "ScaleVertical"}], "value": 2, "curve": "C"})",
         "ScaleVertical", 1},
        {"Pelvis",
         R"({"path": [{"name": "SourcePelvisBone"}], "value": {"BoneName": "spine_0"},
             "curve": "C"})",
         "SourcePelvisBone", 0},
        // 종류가 다른 변수다.
        {"Pelvis", R"({"path": [{"name": "RotationAlpha"}], "value": 0.5, "variable": "Shift"})",
         "RotationAlpha", 0},
        {"Pelvis",
         R"({"path": [{"name": "RotationOffsetLocal"}], "value": {"Pitch": 0, "Yaw": 90, "Roll": 0},
             "variable": "Spin"})",
         "RotationOffsetLocal", 0},
        {"Pelvis", R"({"path": [{"name": "bEnabled"}], "value": false, "variable": "Weight"})",
         "bEnabled", 0},
        // 초를 ms로 바꾸는 칸이다.
        {"Plant", R"({"path": [{"name": "TimeToMaxSpeed"}], "value": 0.5, "variable": "Weight"})",
         "TimeToMaxSpeed", 1},
        // 변환 전체다.
        {"Pin",
         R"({"path": [{"name": "GlobalOffset"}], "value": {"Rotation": {"X": 0, "Y": 0, "Z": 0,
             "W": 1}, "Translation": {"X": 1, "Y": 0, "Z": 0}}, "variable": "Shift"})",
         "GlobalOffset", 0},
        // 발가락을 켜는 칸은 두 칸을 바꾼다.
        {"Floor",
         R"({"path": [{"name": "ChainsToAffect", "index": 1}, {"name": "bUseToes"}], "value": true,
             "curve": "C"})",
         "bUseToes", 2},
        // 값이 깨졌다.
        {"Pelvis", R"({"path": [{"name": "RotationAlpha"}]})", "RotationAlpha", 0},
        {"Pelvis", R"({"path": [{"name": "bEnabled"}]})", "bEnabled", 0},
    };
    for (const auto& item : cases) {
        StringBuilder<1024> sets(scene.env.allocator);
        sets.AppendFormat("[{{\"Name\": \"A\", \"ops\": [{{\"op\": \"{}\", \"changes\": [{}]}}]}}]",
                          item.op, item.change);
        const JsonEdit edits[] = {{"data.variables", Variables},
                                  {"data.overrideSets", sets.View()}};
        Attempt attempt(scene, scene.env.allocator, edits);
        REQUIRE(attempt.Built() && attempt.retarget.Profiles().Size() == 1);
        const RetargetProfile& profile = attempt.retarget.Profiles()[0];
        CHECK(!attempt.retarget.Warnings().IsEmpty() &&
              attempt.retarget.Warnings()[0].key == item.key &&
              attempt.retarget.Warnings()[0].detail == static_cast<uint64>(Row::OverrideSets));
        CHECK(profile.overrides.Size() == item.lines);
        for (const RetargetOverride& change : profile.overrides) {
            CHECK(change.curve == Name{} && change.gameValue == Name{});
            // 변수에 이은 칸의 값은 변수의 기본값이다. 0.25초다.
            CHECK(item.key != "TimeToMaxSpeed" || SameText(change.value.View(), "250"));
        }
    }

    // 깨진 값이어도 이을 수 있으면 잇는다. 앞의 값에서 시작한다.
    const JsonEdit broken{"data.overrideSets", R"([{"Name": "A", "ops": [{"op": "Pelvis", "changes":
        [{"path": [{"name": "RotationAlpha"}], "curve": "C"}]}]}])"};
    Attempt attempt(scene, scene.env.allocator, broken);
    REQUIRE(attempt.Warned("RotationAlpha", Row::OverrideSets));
    const Line lines[] = {{"Pelvis", "", "settings.rotationAlpha", "", "C"}};
    CHECK(HasLines(scene, attempt.retarget.Profiles()[0], lines));
}

// 찾을 수 없는 op과 칸이다.
TEST(UnrealExchangePoseRetargetProfiles_UnknownPlaces) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    const struct {
        StringView op;
        StringView path;
        StringView key;
    } cases[] = {
        {"Nobody", R"([{"name": "bEnabled"}])", "Nobody"},
        {"FK", "[]", "path"},
        {"FK", R"([{"name": "NewKey"}])", "NewKey"},
        {"FK", R"([{"name": "NewKey"}, {"name": "Alpha"}])", "Alpha"},
        // 목록 전체, 없는 줄, 줄의 없는 칸이다.
        {"FK", R"([{"name": "ChainsToRetarget"}])", "ChainsToRetarget"},
        {"FK", R"([{"name": "ChainsToRetarget", "index": 9}, {"name": "RotationAlpha"}])",
         "RotationAlpha"},
        {"FK", R"([{"name": "ChainsToRetarget", "index": 1}])", "ChainsToRetarget"},
        {"FK", R"([{"name": "ChainsToRetarget", "index": 1}, {"name": "Bend"}])", "Bend"},
        // 목록이 아닌 칸의 번호와, 값 안의 칸이다.
        {"Pelvis", R"([{"name": "RotationAlpha", "index": 0}])", "RotationAlpha"},
        {"Pelvis", R"([{"name": "TranslationOffsetLocal"}, {"name": "X"}])", "X"},
        {"Floor",
         R"([{"name": "ChainsToAffect", "index": 1}, {"name": "Toes"},
             {"name": "AllToes", "index": 2}, {"name": "Length"}])",
         "Length"},
    };
    for (const auto& item : cases) {
        StringBuilder<1024> sets(scene.env.allocator);
        sets.AppendFormat("[{{\"Name\": \"A\", \"ops\": [{{\"op\": \"{}\", \"changes\": "
                          "[{{\"path\": {}, \"value\": 1}}]}}]}}]",
                          item.op, item.path);
        Attempt attempt(scene, scene.env.allocator, JsonEdit{"data.overrideSets", sets.View()});
        CHECK(attempt.Warned(item.key, Row::OverrideSets));
        CHECK(attempt.retarget.Profiles().Size() == 1 &&
              attempt.retarget.Profiles()[0].overrides.IsEmpty());
    }

    // 화면에만 쓰는 값은 조용히 넘어간다.
    const JsonEdit drawn{"data.overrideSets", R"([{"Name": "A", "ops": [{"op": "Pelvis", "changes":
        [{"path": [{"name": "bDebugDraw"}], "value": true}]}]}])"};
    Attempt quiet(scene, scene.env.allocator, drawn);
    CHECK(quiet.Clean() && quiet.retarget.Profiles()[0].overrides.IsEmpty());
}

// UE는 프로필과 오버라이드 묶음의 이름을 따로 센다. 겹치면 프로필의 이름을 바꾼다.
TEST(UnrealExchangePoseRetargetProfiles_NameClash) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    const JsonEdit edits[] = {
        {"data.currentProfile", R"("Walk")"},
        {"data.profiles", R"([{"name": "Walk", "ops": []}, {"name": "Walk Settings", "ops": []},
                              {"name": "Run", "ops": []}])"},
        {"data.overrideSets", R"([{"Name": "Walk", "ops": []},
                                  {"Name": "Child", "ParentName": "Walk", "ops": []}])"}};
    Attempt attempt(scene, scene.env.allocator, edits);
    REQUIRE(attempt.Warned("profiles", Row::Profiles));
    const StringView names[] = {"Walk Settings 1", "Walk Settings", "Run", "Walk", "Child"};
    REQUIRE(attempt.retarget.Profiles().Size() == 5);
    for (usize index = 0; index < 5; ++index) {
        CHECK(attempt.retarget.Profiles()[index].name == scene.Intern(names[index]));
    }

    CHECK(attempt.retarget.Profiles()[0].isActiveByDefault &&
          attempt.retarget.Profiles()[4].parent == scene.Intern("Walk"));
    REQUIRE(attempt.WriteTo(scene));
    CHECK(PrintIssues(scene) == 0);
}

} // namespace exchange_pose_retarget_profile_tests_file
