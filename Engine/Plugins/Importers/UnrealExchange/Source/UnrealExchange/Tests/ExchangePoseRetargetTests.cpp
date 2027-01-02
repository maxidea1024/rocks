#include "ExchangePoseRetargetTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <PoseRetarget/IkRetargetStepDefinition.generated.h>
#include <PoseRetarget/RetargetGoalStepDefinition.generated.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>
#include <PoseRetarget/ScaleGoalStepDefinition.generated.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UnrealExchange/UnrealIkRetargeterImporter.h>
#include <stdio.h>

// 교환 리타기터 변환 시험이다(Docs/Design/UnrealExchange 26.7절): 에셋의 구조, 뺀 op과 경고, 거부,
// 에셋에 쓰기와 다시 쓰기, 명령의 새 임포트와 재임포트. 칸은 ExchangePoseRetargetFieldTests.cpp,
// 프로필은 ExchangePoseRetargetProfileTests.cpp가 본다.
using namespace rocks;
using namespace rocks::exchange_retarget_test;
namespace exchange_pose_retarget_tests_file {

namespace {

using Row = ExchangePoseRetargetRow;
using Step = ExchangeRetargetStep;
using StepKind = ExchangeRetargetStepKind;

const Step* StepNamed(RetargetAssetScene& scene, const Attempt& attempt, StringView name) noexcept {
    const Name wanted = scene.Intern(name);
    for (const Step& step : attempt.retarget.Steps()) {
        if (step.name == wanted) {
            return &step;
        }
    }

    return nullptr;
}

const RetargetIkChainSettings* IkRow(RetargetAssetScene& scene, const Attempt& attempt,
                                     StringView chain) noexcept {
    const Step* ik = StepNamed(scene, attempt, "IK");
    const Name wanted = scene.Intern(chain);
    for (usize row = 0; ik != nullptr && row < ik->ik.chains.Size(); ++row) {
        if (ik->ik.chains[row].chain == wanted) {
            return &ik->ik.chains[row];
        }
    }

    return nullptr;
}

String NameText(RetargetAssetScene& scene, ObjectHandle object) noexcept {
    String name(scene.env.allocator);
    (void)scene.registry.GetName(scene.access, object, name);
    return name;
}

usize InnerCount(RetargetAssetScene& scene) noexcept {
    Array<ObjectHandle> inners(scene.env.allocator);
    const bool collected = static_cast<bool>(scene.registry.CollectInners(
        scene.access, scene.assets[RetargetAssetScene::RetargetPackage], InnerOrder::DepthFirst,
        inners));
    return collected ? inners.Size() : 0;
}

// 명령 시험의 경로다. rig 둘도 이 묶음에 있다.
constexpr StringView MiniBundle = "Retarget.rxbundle";
constexpr StringView RetargetAsset = "/Game/Unreal/Game/A/Retarget";
constexpr StringView RetargetFile = "Content/Unreal/Game/A/Retarget.rasset";

bool WriteAsset(Scene& scene, StringView name, StringView type, StringView dependencies,
                StringView body) noexcept {
    // body는 {"settings": ..., "data": ...}다. 여는 괄호 뒤에 나머지 키를 넣는다.
    const usize open = body.Find("{");
    StringBuilder<4096> asset(scene.allocator);
    StringBuilder<256> file(scene.allocator);
    return asset.TryAppendFormat("{{\"objectPath\": \"/Game/A/{}.{}\", \"class\": \"{}\", "
                                 "\"ueClass\": \"/Script/IKRig.{}\", \"dependencies\": [{}], "
                                 "\"diagnostics\": [],",
                                 name, name, type, type, dependencies) &&
           asset.TryAppend(body.SliceBytes(open + 1, body.ByteCount() - open - 1)) &&
           file.TryAppendFormat("{}/assets/Game/A/{}.json", MiniBundle, name) &&
           scene.WriteText(file.View(), asset.View());
}

// 리타기터와 그 rig 둘의 묶음을 scene 아래에 쓰고 그 절대 경로를 path에 둔다.
bool WriteRetargeter(Scene& scene, Span<const JsonEdit> edits, StringBuilderBase& path) noexcept {
    constexpr StringView Dependencies =
        R"({"objectPath": "/Game/A/Source.Source", "class": "IKRigDefinition", "kind": "hard"},
           {"objectPath": "/Game/A/SourceMesh.SourceMesh", "class": "SkeletalMesh", "kind": "soft"},
           {"objectPath": "/Game/A/Target.Target", "class": "IKRigDefinition", "kind": "hard"},
           {"objectPath": "/Game/A/TargetMesh.TargetMesh", "class": "SkeletalMesh",
            "kind": "soft"})";
    constexpr StringView Rig =
        R"({"settings": {}, "data": {"goals": [], "solvers": [], "excludedBones": [],
            "pelvisBone": "pelvis", "rootBone": "root", "chains": [
              {"ChainName": "leg_l", "StartBone": {"BoneName": "thigh_l"},
               "EndBone": {"BoneName": "toe_l"}, "IKGoalName": "None"}]}})";
    JsonDocument source(scene.allocator);
    StringBuilder<> body(scene.allocator);
    StringBuilder<256> manifest(scene.allocator);
    return source.Parse(Document).Succeeded() &&
           ToText(source.Root(), edits, scene.allocator, body) &&
           WriteAsset(scene, "Retarget", "IKRetargeter", Dependencies, body.View()) &&
           WriteAsset(scene, "Source", "IKRigDefinition", "", Rig) &&
           WriteAsset(scene, "Target", "IKRigDefinition", "", Rig) &&
           manifest.TryAppendFormat("{}/bundle.json", MiniBundle) &&
           scene.WriteText(
               manifest.View(),
               "{\"formatVersion\": 2, \"exporter\": {\"plugin\": \"RocksExport\", "
               "\"pluginVersion\": \"1.0.0\", \"engineVersion\": \"5.8.4\", \"engineCommit\": "
               "\"0\"}, \"projectSettings\": {\"substrate\": false, \"retainJpegFormat\": true}, "
               "\"assets\": ["
               "{\"objectPath\": \"/Game/A/Retarget.Retarget\", \"class\": \"IKRetargeter\", "
               "\"file\": \"assets/Game/A/Retarget.json\"}, "
               "{\"objectPath\": \"/Game/A/Source.Source\", \"class\": \"IKRigDefinition\", "
               "\"file\": \"assets/Game/A/Source.json\"}, "
               "{\"objectPath\": \"/Game/A/Target.Target\", \"class\": \"IKRigDefinition\", "
               "\"file\": \"assets/Game/A/Target.json\"}], \"redirects\": []}\n") &&
           path.TryAppendFormat("{}/{}", scene.root.Root(), MiniBundle);
}

bool Ran(const Tool& tool, StringView expected, int32 code) noexcept {
    if (code == 0 && tool.Out(expected)) {
        return true;
    }

    tool.Print("retargeter import");
    return false;
}

} // namespace

// op 밖의 값과, op의 차례와, 목표 op의 부모가 옮겨진다.
TEST(UnrealExchangePoseRetarget_Converts) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    Attempt attempt(scene, scene.env.allocator);
    REQUIRE(attempt.Clean());
    const ExchangePoseRetarget& retarget = attempt.retarget;
    CHECK(retarget.SourceRig() == SourceRigId && retarget.TargetRig() == TargetRigId);
    CHECK(retarget.SourcePreviewMesh() == SourceMeshId &&
          retarget.TargetPreviewMesh() == TargetMeshId);
    const PoseRetargetPreview& preview = retarget.Preview();
    CHECK(preview.sourceOffset == Vec3(0.0f, -50.0f, 0.0f) &&
          preview.targetOffset == Vec3(100.0f, 0.0f, 0.0f) && preview.targetScale == 2.0f);
    CHECK(!preview.showsSourceMesh && preview.showsTargetMesh);
    CHECK(preview.showsSourceSkeleton && !preview.showsTargetSkeleton);
    CHECK(!preview.overridesSourceColor && preview.sourceColor == LinearColor::Blue());
    CHECK(preview.overridesTargetColor &&
          preview.targetColor == LinearColor(0.25f, 0.5f, 0.75f, 1.0f));
    CHECK(!preview.ignoresRootLock && preview.showsDebug && !preview.timesSteps);

    REQUIRE(retarget.SourcePoses().Size() == 2 && retarget.TargetPoses().Size() == 2);
    const RetargetPose& bent = retarget.SourcePoses()[1];
    CHECK(bent.name == scene.Intern("Bent") && bent.pelvisOffset == Vec3(1.0f, 2.0f, 3.0f));
    REQUIRE(bent.rotations.Size() == 2);
    CHECK(bent.rotations[1].bone == scene.Intern("upperarm_r") &&
          math::Abs(bent.rotations[1].rotation.y - 0.6) < 1e-6 &&
          math::Abs(bent.rotations[1].rotation.w - 0.8) < 1e-6);
    CHECK(retarget.TargetPoses()[1].pelvisOffset == Vec3(0.0f, 0.0f, -4.0f));
    CHECK(retarget.SourcePose() == scene.Intern("Bent") &&
          retarget.TargetPose() == scene.Intern("Default Pose"));

    // 짝이 없는 사슬은 적지 않는다.
    REQUIRE(retarget.ChainMap().Size() == 5);
    CHECK(retarget.ChainMap()[4].targetChain == scene.Intern("leg_r") &&
          retarget.ChainMap()[4].sourceChain == scene.Intern("leg_l"));

    // 뒤의 셋(크기, 커브, pose)은 step이 아니다.
    REQUIRE(retarget.Steps().Size() == ExchangeRetargetStepKindCount);
    for (usize index = 0; index < retarget.Steps().Size(); ++index) {
        const Step& step = retarget.Steps()[index];
        CHECK(step.name == scene.Intern(OpNames[index]) && step.isEnabled && step.lodLimit == -1);
        CHECK(step.parent == (IsExchangeRetargetGoalStep(step.kind) ? usize{Ik} : Step::NoParent));
        CHECK(step.rig.IsNull());
    }

    CHECK(retarget.Steps()[Goals].kind == StepKind::ChainGoal &&
          retarget.Steps()[Ik].kind == StepKind::Ik &&
          retarget.Steps()[Root].kind == StepKind::RootMotion);
    CHECK(retarget.SourceScale().scale == 1.0f && retarget.Curves().copiesSource &&
          retarget.Curves().maps.Size() == 2);
    CHECK(retarget.Profiles().IsEmpty() && retarget.GameValues().IsEmpty());

    // 한 객체는 한 번만 변환한다. 리타기터가 아닌 에셋과 없는 입력은 받지 않는다.
    ExchangeMeshFailure failure;
    CHECK(attempt.retarget.Build(attempt.input, failure).Error() == ErrorCode::InvalidArgument);
    attempt.asset.exchangeClass = ExchangeClass::IKRigDefinition;
    ExchangePoseRetarget wrong(scene.env.allocator);
    CHECK(wrong.Build(attempt.input, failure).Error() == ErrorCode::InvalidArgument &&
          failure.code == AssetDiagnosticCode::InvalidSource);
    ExchangePoseRetarget empty(scene.env.allocator);
    CHECK(empty.Build(ExchangePoseRetargetInput{}, failure).Error() == ErrorCode::InvalidArgument);
}

// 값이 없는 문서도 읽는다. 에셋은 비고 rig는 없다.
TEST(UnrealExchangePoseRetarget_Empty) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    const JsonEdit edits[] = {{"settings", "{}"}, {"data", "{}"}};
    Attempt attempt(scene, scene.env.allocator, edits);
    REQUIRE(attempt.Clean() && attempt.WriteTo(scene));
    const PoseRetarget& retarget = scene.Retarget();
    CHECK(retarget.sourceRig.Handle() == ObjectHandle{} &&
          retarget.targetRig.Handle() == ObjectHandle{});
    CHECK(retarget.steps.IsEmpty() && retarget.sourcePoses.IsEmpty() &&
          retarget.chainMap.IsEmpty() && retarget.profiles.IsEmpty());
}

// step이 아니라 에셋의 값이 되는 op들이다.
TEST(UnrealExchangePoseRetarget_AssetOps) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    const JsonEdit scale{"data.ops.18.properties.Settings",
                         R"({"SourceScaleFactor": 1.5, "ScalePivot": "Bone",
                             "ScalePivotBone": {"BoneName": "pelvis"},
                             "bProjectScalePivotToFloor": true})"};
    Attempt scaled(scene, allocator, scale);
    REQUIRE(scaled.Clean());
    CHECK(scaled.retarget.SourceScale().scale == 1.5f &&
          scaled.retarget.SourceScale().pivot == RetargetScalePivot::Bone &&
          scaled.retarget.SourceScale().pivotBone == scene.Intern("pelvis") &&
          scaled.retarget.SourceScale().isPivotOnFloor);

    // 끈 op은 아무것도 하지 않는다.
    const JsonEdit off[] = {
        {"data.ops.18.properties.Settings", R"({"bEnabled": false, "SourceScaleFactor": 1.5})"},
        {"data.ops.19.properties.Settings.bEnabled", "false"}};
    Attempt disabled(scene, allocator, off);
    REQUIRE(disabled.Clean());
    CHECK(disabled.retarget.SourceScale().scale == 1.0f &&
          !disabled.retarget.Curves().copiesSource && disabled.retarget.Curves().maps.IsEmpty());

    const JsonEdit copyOnly{"data.ops.19.properties.Settings.bRemapCurves", "false"};
    Attempt copied(scene, allocator, copyOnly);
    CHECK(copied.Clean() && copied.retarget.Curves().copiesSource &&
          copied.retarget.Curves().maps.IsEmpty());
    const JsonEdit mapOnly{"data.ops.19.properties.Settings.bCopyAllSourceCurves", "false"};
    Attempt mapped(scene, allocator, mapOnly);
    REQUIRE(mapped.Clean() && mapped.retarget.Curves().maps.Size() == 2);
    CHECK(!mapped.retarget.Curves().copiesSource &&
          mapped.retarget.Curves().maps[1].source == scene.Intern("Blink") &&
          mapped.retarget.Curves().maps[1].target == scene.Intern("Shut"));

    // pose op은 에셋이 고른 pose를 덮는다. UE는 이 op의 bEnabled를 보지 않는다.
    const JsonEdit pose{"data.ops.20.properties.Settings",
                        R"({"bEnabled": false, "bOverrideSourcePose": true,
                            "SourcePoseToUse": "Default Pose", "bOverrideTargetPose": false,
                            "TargetPoseToUse": "Lean"})"};
    Attempt posed(scene, allocator, pose);
    CHECK(posed.Clean() && posed.retarget.SourcePose() == scene.Intern("Default Pose") &&
          posed.retarget.TargetPose() == scene.Intern("Default Pose"));
    const JsonEdit target{"data.ops.20.properties.Settings",
                          R"({"bOverrideSourcePose": true, "SourcePoseToUse": "None",
                              "bOverrideTargetPose": true, "TargetPoseToUse": "Lean"})"};
    Attempt both(scene, allocator, target);
    CHECK(both.Clean() && both.retarget.SourcePose() == scene.Intern("Bent") &&
          both.retarget.TargetPose() == scene.Intern("Lean"));

    // 커브 op은 여럿을 합친다. 나머지는 앞의 것만 쓴다.
    const JsonEdit moreCurves{"data.ops.+",
                              R"({"type": "/Script/IKRig.IKRetargetCurveRemapOp", "properties":
                                  {"Name": "More", "Settings": {"CurvesToRemap": [
                                    {"SourceCurve": "Frown", "TargetCurve": "Scowl"}]}}})"};
    Attempt merged(scene, allocator, moreCurves);
    CHECK(merged.Clean() && merged.retarget.Curves().maps.Size() == 3);
    const JsonEdit moreScale{"data.ops.+",
                             R"({"type": "/Script/IKRig.IKRetargetScaleSourceOp", "properties":
                                 {"Name": "Again", "Settings": {"SourceScaleFactor": 3}}})"};
    Attempt again(scene, allocator, moreScale);
    CHECK(again.Warned("Settings", Row::Ops) && again.retarget.SourceScale().scale == 1.0f);
    const JsonEdit morePose{"data.ops.+",
                            R"({"type": "/Script/IKRig.IKRetargetPoseOp", "properties":
                                {"Name": "Again", "Settings": {"bOverrideTargetPose": true,
                                  "TargetPoseToUse": "Lean"}}})"};
    Attempt second(scene, allocator, morePose);
    CHECK(second.Warned("Settings", Row::Ops) &&
          second.retarget.TargetPose() == scene.Intern("Default Pose"));
    // 뺀 op은 프로필의 pose도 정하지 않는다.
    const JsonEdit unused[] = {morePose, {"data.profiles", R"([{"name": "A", "ops": [
        {"op": "Again", "type": "/Script/IKRig.IKRetargetPoseOpSettings", "settings": {
          "bOverrideTargetPose": true, "TargetPoseToUse": "Lean"}}]}])"}};
    Attempt third(scene, allocator, unused);
    REQUIRE(third.Built() && third.retarget.Profiles().Size() == 1);
    CHECK(third.retarget.Warnings().Size() == 2 && !third.retarget.Profiles()[0].changesTargetPose);
}

// IK step의 줄은 UE의 세 곳에서 온다: IK op의 줄, 목표 op의 EnableIK, rig의 목표가 가진 세기. rig의
// 세기는 목표 op이 맡지 않은 사슬에만 남는다.
TEST(UnrealExchangePoseRetarget_IkRows) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    const JsonEdit weak[] = {
        {"data.ops.3.goals.0.PositionAlpha", "0.5"},
        {"data.ops.3.goals.+", R"({"chain": "arm_r", "PositionAlpha": 1, "RotationAlpha": 0.25})"},
        {"data.ops.3.properties.Settings.Chains.1",
         R"({"TargetChainName": "leg_l", "bOverrideGoalAlpha": true, "FinalPositionAlpha": 0.75,
             "FinalRotationAlpha": 0.8})"},
        {"data.ops.3.goals.1.PositionAlpha", "0.1"},
        {"data.ops.2.properties.Settings.bEnabled", "false"}};
    Attempt attempt(scene, allocator, weak);
    REQUIRE(attempt.Clean());
    const RetargetIkChainSettings* arm = IkRow(scene, attempt, "arm_l");
    const RetargetIkChainSettings* leg = IkRow(scene, attempt, "leg_l");
    const RetargetIkChainSettings* added = IkRow(scene, attempt, "arm_r");
    REQUIRE(arm != nullptr && leg != nullptr && added != nullptr);
    CHECK(arm->overridesGoalAlpha && arm->goalPositionAlpha == 0.5f &&
          arm->goalRotationAlpha == 1.0f);
    // op이 덮은 세기가 이긴다.
    CHECK(leg->goalPositionAlpha == 0.75f && leg->goalRotationAlpha == 0.8f);
    // 줄이 없던 사슬이다.
    CHECK(added->overridesGoalAlpha && added->goalRotationAlpha == 0.25f && added->isEnabled);

    // UE의 목표 op은 세기를 1로 쓴다. 그 op에 줄이 없는 arm_r만 rig의 세기로 푼다.
    Attempt covered(scene, allocator, Span<const JsonEdit>(weak, 4));
    REQUIRE(covered.Clean() && IkRow(scene, covered, "arm_r") != nullptr);
    CHECK(!IkRow(scene, covered, "arm_l")->overridesGoalAlpha &&
          IkRow(scene, covered, "arm_l")->goalPositionAlpha == 1.0f);
    CHECK(IkRow(scene, covered, "leg_l")->goalPositionAlpha == 0.75f);
    CHECK(IkRow(scene, covered, "arm_r")->goalRotationAlpha == 0.25f);

    // 다른 IK op의 목표 op은 이 op의 목표를 정하지 않는다.
    const JsonEdit elsewhere[] = {
        {"data.ops.3.goals.0.PositionAlpha", "0.5"},
        {"data.ops.2.properties.ParentOpName", R"("Other")"},
        {"data.ops.+", R"({"type": "/Script/IKRig.IKRetargetRunIKRigOp", "properties": {
            "Name": "Other", "Settings": {"IKRigAsset": {"objectPath": "/Game/A/Target.Target"},
              "Chains": [{"TargetChainName": "arm_l"}]}}})"}};
    Attempt other(scene, allocator, elsewhere);
    REQUIRE(other.Clean());
    CHECK(IkRow(scene, other, "arm_l")->overridesGoalAlpha &&
          IkRow(scene, other, "arm_l")->goalPositionAlpha == 0.5f);

    const JsonEdit goalsOff[] = {
        {"data.ops.2.properties.Settings.ChainsToRetarget.0.EnableIK", "false"},
        {"data.ops.2.properties.Settings.ChainsToRetarget.+",
         R"({"TargetChainName": "leg_r", "EnableIK": false})"}};
    Attempt off(scene, allocator, goalsOff);
    REQUIRE(off.Clean() && IkRow(scene, off, "leg_r") != nullptr);
    CHECK(!IkRow(scene, off, "arm_l")->isEnabled && IkRow(scene, off, "leg_l")->isEnabled &&
          !IkRow(scene, off, "leg_r")->isEnabled);

    // 끈 목표 op은 사슬을 끄지 못한다.
    const JsonEdit disabled[] = {
        {"data.ops.2.properties.Settings.ChainsToRetarget.0.EnableIK", "false"},
        {"data.ops.2.properties.Settings.bEnabled", "false"}};
    Attempt ignored(scene, allocator, disabled);
    REQUIRE(ignored.Clean());
    CHECK(IkRow(scene, ignored, "arm_l")->isEnabled);
}

// op의 rig다. 대상 rig와 다른 IK op만 자기 rig를 갖는다.
TEST(UnrealExchangePoseRetarget_OpRigs) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    const StringView other = R"({"objectPath": "/Game/A/Other.Other"})";
    Attempt own(scene, allocator, JsonEdit{"data.ops.3.properties.Settings.IKRigAsset", other});
    REQUIRE(own.Clean() && StepNamed(scene, own, "IK") != nullptr);
    CHECK(StepNamed(scene, own, "IK")->rig == OtherRigId);
    Array<ExchangeRetargetRig> rigs(allocator);
    REQUIRE(own.retarget.CollectRigs(rigs));
    CHECK(rigs.Size() == 3 && rigs[2].id == OtherRigId && rigs[2].object == ObjectHandle{});
    REQUIRE(own.WriteTo(scene));
    const auto* ik =
        asset_test::Pointer<IkRetargetStepDefinition>(scene.registry, FindStep(scene, "IK"));
    REQUIRE(ik != nullptr);
    CHECK(ik->rig.Handle() == scene.assets[RetargetAssetScene::TargetPackage]);

    // 다른 op은 대상 rig의 사슬을 쓴다.
    Attempt chains(scene, allocator, JsonEdit{"data.ops.1.properties.Settings.IKRigAsset", other});
    CHECK(chains.Warned("IKRigAsset", Row::Ops));

    // UE의 IK op은 rig가 없으면 돌지 않는다. 프로필도 켜지 못한다.
    const JsonEdit noRig{"data.ops.3.properties.Settings.IKRigAsset", "null"};
    Attempt none(scene, allocator, noRig);
    CHECK(none.Warned("IKRigAsset", Row::Ops) && !StepNamed(scene, none, "IK")->isEnabled);
    const JsonEdit forced[] = {noRig, {"data.overrideSets", R"([{"Name": "On", "ops": [
        {"op": "IK", "changes": [{"path": [{"name": "bEnabled"}], "value": true}]}]}])"}};
    Attempt still(scene, allocator, forced);
    CHECK(still.Built() && still.retarget.Warnings().Size() == 2 &&
          still.retarget.Profiles()[0].overrides.IsEmpty());

    // 다른 op은 대상 rig의 사슬로 돈다.
    Attempt fallback(scene, allocator,
                     JsonEdit{"data.ops.1.properties.Settings.IKRigAsset", "null"});
    CHECK(fallback.Clean() && StepNamed(scene, fallback, "FK")->isEnabled);

    Attempt gone(scene, allocator,
                 JsonEdit{"data.ops.3.properties.Settings.IKRigAsset",
                          R"({"objectPath": "/Game/A/Gone.Gone"})"});
    CHECK(
        gone.Warned("/Game/A/Gone.Gone", Row::Ops, AssetDiagnosticCode::MissingUnrealDependency) &&
        !StepNamed(scene, gone, "IK")->isEnabled);
}

// 사슬의 짝은 FK op의 것이다. FK op이 없으면 앞의 op의 것이다.
TEST(UnrealExchangePoseRetarget_ChainMaps) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    constexpr StringView Other =
        R"({"ChainMap": [{"TargetChainName": "head", "SourceChainName": "spine"}]})";
    // 다른 op의 짝이 같으면 조용하다. 차례와 빈 짝은 견주지 않는다.
    const JsonEdit same{"data.ops.3.properties.ChainMapping", R"({"ChainMap": [
        {"TargetChainName": "leg_r", "SourceChainName": "leg_l"},
        {"TargetChainName": "leg_l", "SourceChainName": "leg_l"},
        {"TargetChainName": "arm_l", "SourceChainName": "arm_l"},
        {"TargetChainName": "head", "SourceChainName": "head"},
        {"TargetChainName": "spine", "SourceChainName": "spine"}]})"};
    CHECK(Attempt(scene, allocator, same).Clean());

    Attempt differs(scene, allocator, JsonEdit{"data.ops.3.properties.ChainMapping", Other});
    CHECK(differs.Warned("ChainMapping", Row::ChainMap) && differs.retarget.ChainMap().Size() == 5);

    const JsonEdit noFk[] = {{"data.ops.1.properties.Settings.ChainMapping", ""},
                             {"data.ops.12.properties.ChainMapping", Other}};
    Attempt fallback(scene, allocator, noFk);
    REQUIRE(fallback.Clean() && fallback.retarget.ChainMap().Size() == 1);
    CHECK(fallback.retarget.ChainMap()[0].targetChain == scene.Intern("head") &&
          fallback.retarget.ChainMap()[0].sourceChain == scene.Intern("spine"));
}

// 옮길 수 없는 것은 하나씩 알리고 나머지를 옮긴다.
TEST(UnrealExchangePoseRetarget_Warns) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    Attempt foreign(scene, allocator,
                    JsonEdit{"data.ops.1.type", R"("/Script/Other.LookRetargetOp")"});
    REQUIRE(foreign.Warned("/Script/Other.LookRetargetOp", Row::Ops));
    REQUIRE(foreign.retarget.Steps().Size() == ExchangeRetargetStepKindCount - 1);
    // 앞의 op을 빼도 목표 step은 자신의 IK step을 가리킨다.
    for (const Step& step : foreign.retarget.Steps()) {
        CHECK(!IsExchangeRetargetGoalStep(step.kind) ||
              foreign.retarget.Steps()[step.parent].kind == StepKind::Ik);
    }

    // IK op을 찾지 못한 목표 op은 UE에서도 돌지 않는다.
    for (const StringView parent :
         {StringView(R"("None")"), StringView(R"("FK")"), StringView(R"("Nobody")")}) {
        Attempt orphan(scene, allocator, JsonEdit{"data.ops.6.properties.ParentOpName", parent});
        CHECK(orphan.Warned("ParentOpName", Row::Ops) &&
              StepNamed(scene, orphan, "Scale") == nullptr &&
              StepNamed(scene, orphan, "Offset") != nullptr);
    }

    const struct {
        JsonEdit edit;
        StringView key;
        uint64 detail;
    } cases[] = {
        {{"settings.NewSetting", "1"}, "NewSetting", ExchangeUnknownSettingDetail},
        {{"data.newList", "[]"}, "newList", static_cast<uint64>(Row::Choices)},
        {{"data.sourcePoses.1.NewKey", "1"}, "NewKey", static_cast<uint64>(Row::Poses)},
        {{"data.targetPoses.1.bones.0.NewKey", "1"}, "NewKey", static_cast<uint64>(Row::Poses)},
        {{"data.ops.0.NewKey", "1"}, "NewKey", static_cast<uint64>(Row::Ops)},
        {{"data.ops.0.properties.NewKey", "1"}, "NewKey", static_cast<uint64>(Row::Ops)},
        {{"data.ops.0.properties.Settings.NewKey", "1"}, "NewKey", static_cast<uint64>(Row::Ops)},
        {{"data.ops.1.properties.Settings.ChainsToRetarget.0.NewKey", "1"},
         "NewKey",
         static_cast<uint64>(Row::Ops)},
        {{"data.ops.1.properties.Settings.ChainMapping.NewKey", "1"},
         "NewKey",
         static_cast<uint64>(Row::ChainMap)},
        {{"data.ops.10.properties.Settings.ChainsToAffect.1.Toes.AllToes.0.NewKey", "1"},
         "NewKey",
         static_cast<uint64>(Row::Ops)},
        {{"data.ops.3.goals.0.NewKey", "1"}, "NewKey", static_cast<uint64>(Row::Ops)},
        // 범위 밖은 자른다. Rocks에 없는 앞쪽 축은 앞의 값을 둔다.
        {{"data.ops.0.properties.Settings.RotationAlpha", "1.5"},
         "RotationAlpha",
         static_cast<uint64>(Row::Ops)},
        {{"data.ops.8.properties.Settings.ForwardDirection", R"("NegZ")"},
         "ForwardDirection",
         static_cast<uint64>(Row::Ops)},
        // Rocks에 없는 종류의 변수다.
        {{"data.variables", R"([{"name": "Mode", "type": "Enum", "struct": "", "value": 1}])"},
         "Mode",
         static_cast<uint64>(Row::Variables)},
        {{"data.variables", R"([{"name": "Box", "type": "Struct",
            "struct": "/Script/CoreUObject.Box", "value": {}}])"},
         "Box",
         static_cast<uint64>(Row::Variables)},
    };
    for (const auto& item : cases) {
        Attempt attempt(scene, allocator, item.edit);
        const bool isRight =
            attempt.Built() && attempt.retarget.Warnings().Size() == 1 &&
            attempt.retarget.Warnings()[0].key == item.key &&
            attempt.retarget.Warnings()[0].detail == item.detail &&
            attempt.retarget.Warnings()[0].code == AssetDiagnosticCode::UnsupportedSetting;
        CHECK(isRight);
        if (!isRight) {
            attempt.Print(item.edit.path);
        }
    }

    // references에 없는 참조는 비운다. 비어 있던 것은 조용하다.
    const struct {
        StringView path;
        Row row;
    } references[] = {{"settings.SourceIKRigAsset", Row::Rigs},
                      {"settings.TargetPreviewMesh", Row::PreviewMeshes}};
    for (const auto& item : references) {
        Attempt missing(scene, allocator,
                        JsonEdit{item.path, R"({"objectPath": "/Game/A/Gone.Gone"})"});
        CHECK(missing.Warned("/Game/A/Gone.Gone", item.row,
                             AssetDiagnosticCode::MissingUnrealDependency));
        CHECK(Attempt(scene, allocator, JsonEdit{item.path, "null"}).Clean());
    }
}

// 형식이 다른 덤프는 깨진 묶음이다.
TEST(UnrealExchangePoseRetarget_Rejects) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    const struct {
        JsonEdit edit;
        Row row;
    } cases[] = {
        {{"settings", "[]"}, Row::EditorValues},
        {{"settings.SourceIKRigAsset", R"("/Game/A/Source.Source")"}, Row::Rigs},
        {{"settings.SourcePreviewMesh", "1"}, Row::PreviewMeshes},
        {{"data", "[]"}, Row::Choices},
        {{"data.sourcePose", "1"}, Row::Choices},
        {{"data.currentProfile", "1"}, Row::Choices},
        {{"data.sourcePoses", "{}"}, Row::Poses},
        {{"data.targetPoses.1", "1"}, Row::Poses},
        {{"data.targetPoses.1.bones", "{}"}, Row::Poses},
        {{"data.targetPoses.1.bones.0.rotation", "1"}, Row::Poses},
        {{"data.ops", "{}"}, Row::Ops},
        {{"data.ops.0", "1"}, Row::Ops},
        {{"data.ops.0.type", ""}, Row::Ops},
        {{"data.ops.0.properties", ""}, Row::Ops},
        {{"data.ops.0.properties.Name", "1"}, Row::Ops},
        {{"data.ops.0.properties.Settings", ""}, Row::Ops},
        {{"data.ops.0.properties.Settings.bEnabled", "1"}, Row::Ops},
        {{"data.ops.0.properties.Settings.ScaleVertical", R"("x")"}, Row::Ops},
        {{"data.ops.1.properties.Settings.ChainsToRetarget", "{}"}, Row::Ops},
        {{"data.ops.1.properties.Settings.ChainsToRetarget.0", "1"}, Row::Ops},
        {{"data.ops.1.properties.Settings.ChainsToRetarget.0.RotationMode", R"("Sideways")"},
         Row::Ops},
        {{"data.ops.1.properties.Settings.ChainMapping", "1"}, Row::ChainMap},
        {{"data.ops.1.properties.Settings.ChainMapping.ChainMap", "{}"}, Row::ChainMap},
        {{"data.ops.3.goals", "{}"}, Row::Ops},
        {{"data.ops.3.goals.0.PositionAlpha", "true"}, Row::Ops},
        {{"data.ops.3.properties.Settings.IKRigAsset", "1"}, Row::Ops},
        {{"data.ops.10.properties.Settings.ChainsToAffect.0.Toes.AllToes", "{}"}, Row::Ops},
        {{"data.variables", "{}"}, Row::Variables},
        {{"data.variables", R"([{"name": "Speed"}])"}, Row::Variables},
        {{"data.profiles", "{}"}, Row::Profiles},
        {{"data.profiles", R"([{"name": "A", "ops": {}}])"}, Row::Profiles},
        {{"data.profiles", R"([{"name": "A", "ops": [{"op": "FK", "settings": {}}]}])"},
         Row::Profiles},
        {{"data.overrideSets", "{}"}, Row::OverrideSets},
        {{"data.overrideSets", R"([{"Name": "A", "ops": [{"op": "FK", "changes": {}}]}])"},
         Row::OverrideSets},
        {{"data.overrideSets",
          R"([{"Name": "A", "ops": [{"op": "FK", "changes": [{"path": {}}]}]}])"},
         Row::OverrideSets},
        {{"data.overrideSets",
          R"([{"Name": "A", "ops": [{"op": "FK", "changes": [{"path": [{"index": 1}]}]}]}])"},
         Row::OverrideSets},
        {{"data.overrideSets", R"([{"Name": "A", "ops": [{"op": "FK", "changes": [
            {"path": [{"name": "bEnabled"}], "value": 3}]}]}])"},
         Row::OverrideSets},
    };
    for (const auto& item : cases) {
        Attempt attempt(scene, scene.env.allocator, item.edit);
        const bool failed = attempt.ready && attempt.error == ErrorCode::CorruptData &&
                            attempt.failure.code == AssetDiagnosticCode::CorruptBundle &&
                            attempt.failure.detail == static_cast<uint64>(item.row);
        CHECK(failed);
        if (!failed) {
            attempt.Print(item.edit.path);
        }
    }
}

// 에셋에 쓴다. step은 리타깃의, 목표 step은 IK step의 하위 객체가 되고 종류에 맞는 이름을 받는다.
TEST(UnrealExchangePoseRetarget_Writes) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    const JsonEdit more{"data.ops.+",
                        R"({"type": "/Script/IKRig.IKRetargetPelvisMotionOp", "properties":
                            {"Name": "Pelvis 2", "Settings": {"RotationAlpha": 0.5}}})"};
    Attempt attempt(scene, scene.env.allocator, more);
    REQUIRE(attempt.Clean() && attempt.WriteTo(scene));
    const PoseRetarget& retarget = scene.Retarget();
    const ObjectHandle asset = scene.assets[RetargetAssetScene::RetargetPackage];
    CHECK(retarget.sourceRig.Handle() == scene.assets[RetargetAssetScene::SourcePackage] &&
          retarget.targetRig.Handle() == scene.assets[RetargetAssetScene::TargetPackage]);
    CHECK(retarget.sourcePreviewMesh.asset == SourceMeshId &&
          retarget.targetPreviewMesh.asset == TargetMeshId);
    CHECK(retarget.preview.targetScale == 2.0f && !retarget.preview.showsSourceMesh);
    CHECK(retarget.sourcePoses.Size() == 2 && retarget.targetPoses.Size() == 2 &&
          retarget.sourcePose == scene.Intern("Bent") && retarget.chainMap.Size() == 5 &&
          retarget.curves.maps.Size() == 2);

    const StringView steps[] = {
        "Pelvis",         "Chains",      "Ik",           "StretchChains", "AlignPoles", "PinBones",
        "CopySourcePose", "FilterBones", "AdditivePose", "RootMotion",    "Pelvis_1"};
    REQUIRE(retarget.steps.Size() == 11);
    for (usize index = 0; index < retarget.steps.Size(); ++index) {
        const ObjectHandle step = retarget.steps.View()[index];
        CHECK(NameText(scene, step).View() == steps[index]);
        auto outer = scene.registry.GetOuter(scene.access, step);
        CHECK(outer && outer.Value() == asset);
    }

    const auto* ik =
        asset_test::Pointer<IkRetargetStepDefinition>(scene.registry, retarget.steps.View()[2]);
    REQUIRE(ik != nullptr && ik->goalSteps.Size() == 8);
    CHECK(ik->rig.Handle() == ObjectHandle{});
    const StringView goals[] = {"ChainGoals",  "BlendToSource", "OffsetGoals", "ScaleGoals",
                                "WeaponGoals", "StrideWarp",    "SpeedPlant",  "Floor"};
    for (usize index = 0; index < ik->goalSteps.Size(); ++index) {
        const ObjectHandle goal = ik->goalSteps.View()[index];
        CHECK(NameText(scene, goal).View() == goals[index]);
        auto outer = scene.registry.GetOuter(scene.access, goal);
        CHECK(outer && outer.Value() == retarget.steps.View()[2]);
    }

    CHECK(FieldText(scene, retarget.steps.View()[10], "settings.rotationAlpha").View() == "0.5");
    CHECK(PrintIssues(scene) == 0);
    // 그대로 실행 사본이 된다.
    CHECK(scene.Build().Get() != nullptr);
}

// 다시 쓰면 같은 자리의 같은 종류는 그 객체에 쓰고, 바뀐 종류는 새로 만들고, 남은 것은 지운다.
TEST(UnrealExchangePoseRetarget_Rewrites) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    Attempt first(scene, allocator);
    REQUIRE(first.WriteTo(scene));
    const usize innerCount = InnerCount(scene);
    CHECK(innerCount == ExchangeRetargetStepKindCount);
    const ObjectHandle pelvis = FindStep(scene, "Pelvis");
    const ObjectHandle ik = FindStep(scene, "IK");
    const ObjectHandle scale = FindStep(scene, "Scale");
    const ObjectHandle offset = FindStep(scene, "Offset");

    // 그대로면 객체도 그대로다. 사용자가 바꾼 값은 원본의 값으로 돌아간다.
    asset_test::Pointer<ScaleGoalStepDefinition>(scene.registry, scale)->settings.alpha = 0.0f;
    Attempt same(scene, allocator);
    REQUIRE(same.WriteTo(scene));
    CHECK(FindStep(scene, "Pelvis") == pelvis && FindStep(scene, "IK") == ik &&
          FindStep(scene, "Scale") == scale && InnerCount(scene) == innerCount);
    CHECK(FieldText(scene, scale, "settings.alpha").View() == "1");

    // 목표 step 하나가 다른 종류로 바뀌고, 뒤의 step들이 없어진다.
    const JsonEdit fewer[] = {{"data.ops.5.type", R"("/Script/IKRig.IKRetargetScaleGoalsOp")"},
                              {"data.ops.5.properties.Settings", "{}"},
                              {"data.ops.11", ""},
                              {"data.ops.17", ""}};
    Attempt changed(scene, allocator, fewer);
    REQUIRE(changed.Clean() && changed.WriteTo(scene));
    CHECK(FindStep(scene, "Pelvis") == pelvis && FindStep(scene, "IK") == ik &&
          FindStep(scene, "Scale") == scale && FindStep(scene, "Offset") != offset);
    CHECK(FindStep(scene, "Stretch") == ObjectHandle{} &&
          FindStep(scene, "Root") == ObjectHandle{} && InnerCount(scene) == innerCount - 2);

    // IK step이 없어지면 그 목표 step도 없어진다. 목표 op은 부모를 잃어 경고한다.
    Attempt withoutIk(scene, allocator, JsonEdit{"data.ops.3", ""});
    REQUIRE(withoutIk.Built() && withoutIk.WriteTo(scene));
    CHECK(withoutIk.retarget.Warnings().Size() == 8 && scene.Retarget().steps.Size() == 9 &&
          InnerCount(scene) == 9);

    // 리타깃이 아닌 객체에는 쓰지 않는다.
    Attempt wrong(scene, allocator);
    REQUIRE(wrong.Built());
    CHECK(!wrong.retarget.Write(scene.registry, scene.access,
                                scene.assets[RetargetAssetScene::SourcePackage], {}));
}

// 읽기의 모든 할당이 실패해도 새지 않고 OutOfMemory를 돌려준다.
TEST(UnrealExchangePoseRetarget_AllocationFailures) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    const JsonEdit edits[] = {
        {"data.variables", R"([{"name": "Speed", "type": "Float", "value": 0.5},
                               {"name": "Turn", "type": "Struct",
                                "struct": "/Script/CoreUObject.Rotator",
                                "value": {"Pitch": 0, "Yaw": 90, "Roll": 0}}])"},
        {"data.profiles", R"([{"name": "A", "ops": [{"op": "None",
            "type": "/Script/IKRig.IKRetargetFKChainsOpSettings", "settings":
              {"ChainsToRetarget": [{"TargetChainName": "leg_l", "RotationAlpha": 0.5}]}}]}])"},
        {"data.overrideSets", R"([{"Name": "A", "ops": [{"op": "Pelvis", "changes": [
            {"path": [{"name": "RotationAlpha"}], "value": 1, "variable": "Speed"},
            {"path": [{"name": "RotationOffsetLocal"}], "value": {"Pitch": 0, "Yaw": 0, "Roll": 0},
             "variable": "Turn"}]}]}])"}};
    Attempt source(scene, scene.env.allocator, edits);
    REQUIRE(source.Built() && source.retarget.Warnings().Size() == 1);
    test::NFailAllocator failing(scene.env.allocator);
    const usize live = scene.env.allocator.Stats().liveAllocations;
    bool finished = false;
    for (uint64 attempt = 1; !finished && attempt < 5000; ++attempt) {
        ExchangePoseRetarget retarget(failing);
        ExchangeMeshFailure failure;
        failing.FailOnAttempt(attempt);
        auto built = retarget.Build(source.input, failure);
        finished = failing.Attempts() < attempt;
        CHECK(finished ? static_cast<bool>(built)
                       : built.Error() == ErrorCode::OutOfMemory &&
                             failure.code == AssetDiagnosticCode::None);
    }

    failing.DisableFailure();
    CHECK(finished && scene.env.allocator.Stats().liveAllocations == live);
}

// 쓰기의 할당이 실패해도 새지 않는다. 실패한 에셋에 다시 쓰면 온전해진다.
TEST(UnrealExchangePoseRetarget_WriteAllocationFailures) {
    SystemAllocator allocator;
    {
        // 에셋이 배열을 넘겨받으므로 장면보다 오래 산다.
        test::NFailAllocator failing(allocator);
        RetargetAssetScene scene;
        REQUIRE(scene.ready);
        Attempt source(scene, scene.env.allocator);
        REQUIRE(source.Clean());
        const ExchangeRetargetRig rigs[] = {
            {SourceRigId, scene.assets[RetargetAssetScene::SourcePackage]},
            {TargetRigId, scene.assets[RetargetAssetScene::TargetPackage]}};
        bool finished = false;
        uint64 failures = 0;
        for (uint64 attempt = 1; !finished && attempt < 1000; ++attempt) {
            failing.DisableFailure();
            ExchangePoseRetarget retarget(failing);
            ExchangeMeshFailure failure;
            REQUIRE(retarget.Build(source.input, failure));
            failing.FailOnAttempt(attempt);
            auto written = retarget.Write(scene.registry, scene.access,
                                          scene.assets[RetargetAssetScene::RetargetPackage], rigs);
            finished = failing.Attempts() < attempt;
            failures += finished ? 0 : 1;
            CHECK(finished ? static_cast<bool>(written)
                           : written.Error() == ErrorCode::OutOfMemory);
        }

        failing.DisableFailure();
        CHECK(finished && failures != 0);
        CHECK(InnerCount(scene) == ExchangeRetargetStepKindCount && PrintIssues(scene) == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// asset-import-unreal: rig 뒤에 들어와 rig를 잇고, 고친 값은 재임포트가 되돌린다.
TEST(UnrealExchangePoseRetarget_ImportCommand) {
    CHECK(ExchangeServiceImporterName(ExchangeClass::IKRetargeter) ==
          UnrealIkRetargeterImporterName);
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "rtg9-command");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        StringBuilder<512> bundle(allocator);
        REQUIRE(WriteRetargeter(scene, {}, bundle));
        const StringView run[] = {bundle.View(), scene.project.View()};
        CHECK(Ran(tool, "asset-import-unreal: 3 created, 0 reimported, 0 failed, 0 skipped",
                  tool.Unreal(run)));
        const StringView info[] = {RetargetAsset, scene.project.View()};
        CHECK(Ran(tool, "sourceRig=/Game/Unreal/Game/A/Source", tool.Info(info)));
        CHECK(tool.Out("targetRig=/Game/Unreal/Game/A/Target") && tool.Out("sourcePose=Bent"));
        String before(allocator);
        REQUIRE(Keep(tool, before));
        Array<char> file(allocator);
        Array<char> again(allocator);
        REQUIRE(scene.ReadBytes(RetargetFile, file));
        const auto isSameFile = [&]() noexcept {
            return scene.ReadBytes(RetargetFile, again) &&
                   StringView(again.Data(), again.Size()) == StringView(file.Data(), file.Size());
        };
        const StringView importInfo[] = {RetargetAsset, "--import", scene.project.View()};
        CHECK(Ran(tool, "import.importer=unreal_ik_retargeter 1 current", tool.Info(importInfo)));

        const StringView edit[] = {RetargetAsset, "sourcePose=None", scene.project.View()};
        CHECK(Ran(tool, "", tool.Set(edit)));
        CHECK(Ran(tool, "asset-import-unreal: 0 created, 3 reimported, 0 failed, 0 skipped",
                  tool.Unreal(run)));
        CHECK(tool.Info(info) == 0);
        CHECK(StringView(tool.captured.out.View()) == before.View());
        CHECK(isSameFile());

        // 깨진 문서는 에셋을 바꾸지 않는다.
        bundle.Clear();
        const JsonEdit broken{"data.ops", "1"};
        REQUIRE(WriteRetargeter(scene, Span<const JsonEdit>(&broken, 1), bundle));
        CHECK(tool.Unreal(run) != 0 && tool.Error("CorruptBundle"));
        CHECK(isSameFile());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_pose_retarget_tests_file
