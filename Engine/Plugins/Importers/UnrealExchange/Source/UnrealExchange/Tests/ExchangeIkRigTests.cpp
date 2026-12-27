#include "../../../../../../Source/Runtime/IkRig/Tests/IkRigTestSupport.h"
#include "ExchangeImportTestSupport.h"
#include "ExchangeMeshTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <IkRig/BodyMoverIkSolverDefinition.generated.h>
#include <IkRig/FullBodyIkSolverDefinition.generated.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/LimbIkSolverDefinition.generated.h>
#include <IkRig/PoleIkSolverDefinition.generated.h>
#include <IkRig/SetTransformIkSolverDefinition.generated.h>
#include <IkRig/StretchLimbIkSolverDefinition.generated.h>
#include <TestSupport/NFailAllocator.h>
#include <UnrealExchange/ExchangeIkRig.h>
#include <UnrealExchange/UnrealIkRigImporter.h>
#include <stdio.h>

// 교환 IK rig 변환 시험이다(Docs/Design/UnrealExchange 24.7절): 표의 모든 칸, 뺀 솔버와 경고, 거부,
// 에셋에 쓰기와 다시 쓰기, 명령의 새 임포트와 재임포트.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_ik_rig_tests_file {

namespace {

constexpr AssetId MeshId{Guid{0x4b, 1}};
constexpr StringView MeshPath = "/Game/A/Mesh.Mesh";

// 모든 칸이 UE 기본값과 다른 rig다. 경고가 없는 문서다.
constexpr StringView Document = R"({
"settings": {
  "PreviewSkeletalMesh": {"objectPath": "/Game/A/Mesh.Mesh"}, "BoneSize": 3, "DrawGoals": false,
  "GoalSize": 8, "GoalThickness": 1},
"data": {
  "goals": [
    {"GoalName": "Hand", "BoneName": "hand_l", "PositionAlpha": 0.5, "RotationAlpha": 0.5,
      "PreviewMode": "Absolute", "SizeMultiplier": 2, "ThicknessMultiplier": 1,
      "bExposePosition": true, "bExposeRotation": true},
    {"GoalName": "Foot", "BoneName": "foot_l", "PositionAlpha": 1, "RotationAlpha": 1}],
  "solvers": [
    {"type": "/Script/IKRig.IKRigLimbSolver", "properties": {"bIsEnabled": false, "Settings": {
      "StartBone": "upperarm_l", "EndBone": "hand_l", "GoalName": "Hand", "ReachPrecision": 0.5,
      "HingeRotationAxis": "Z", "MaxIterations": 20, "bEnableLimit": true, "MinRotationAngle": 25,
      "bAveragePull": false, "PullDistribution": 0.25, "ReachStepAlpha": 0.75,
      "bEnableTwistCorrection": true, "EndBoneForwardAxis": "X"}}},
    {"type": "/Script/IKRig.IKRigStretchLimbSolver", "properties": {"bIsEnabled": true,
      "Settings": {"StartBone": "thigh_l", "EndBone": "foot_l", "Goal": "Foot",
        "bEnableStretching": false, "MaximumStretchDistance": 12.5, "StretchStartPercent": 0.5,
        "RotationMode": "None", "RotateEndBoneWithGoal": 0.25, "Iterations": 4,
        "SquashMode": "Bulge", "SquashStrength": 30},
      "AllBoneSettings": [{"Bone": "calf_l", "SquashDirection": {"X": 1, "Y": 2, "Z": 3}}]}},
    {"type": "/Script/IKRig.IKRigPoleSolver", "properties": {"bIsEnabled": true, "Settings": {
      "StartBone": "thigh_l", "EndBone": "foot_l", "AimAtGoal": "Foot", "Alpha": 0.5}}},
    {"type": "/Script/IKRig.IKRigBodyMoverSolver", "properties": {"bIsEnabled": true,
      "Settings": {"StartBone": "pelvis", "PositionAlpha": 0.9, "PositionPositiveX": 0.1,
        "PositionNegativeX": 0.2, "PositionPositiveY": 0.3, "PositionNegativeY": 0.4,
        "PositionPositiveZ": 0.5, "PositionNegativeZ": 0.6, "RotationAlpha": 0.8,
        "RotateXAlpha": 0.7, "RotateYAlpha": 0.65, "RotateZAlpha": 0.55},
      "AllGoalSettings": [{"BoneName": "foot_l", "InfluenceMultiplier": 2.5, "Goal": "Foot"}]}},
    {"type": "/Script/IKRig.IKRigSetTransform", "properties": {"bIsEnabled": true, "Settings": {
      "Goal": "Hand", "BoneToAffect": "hand_l", "PositionAlpha": 0.1, "RotationAlpha": 0.2,
      "Alpha": 0.3, "bPropagateToChildren": false}}},
    {"type": "/Script/IKRig.IKRigFullBodyIKSolver", "properties": {"bIsEnabled": true,
      "Settings": {"RootBone": "pelvis", "Iterations": 40, "SubIterations": 3,
        "MassMultiplier": 2, "bAllowStretch": true, "RootBehavior": "PinToInput",
        "PrePullRootSettings": {"RotationAlpha": 0.15, "RotationAlphaX": 0.25,
          "RotationAlphaY": 0.35, "RotationAlphaZ": 0.45, "PositionAlpha": 0.55,
          "PositionAlphaX": 0.65, "PositionAlphaY": 0.75, "PositionAlphaZ": 0.85},
        "GlobalPullChainAlpha": 0.95, "MaxAngle": 20, "OverRelaxation": 1.5},
      "AllGoalSettings": [{"BoneName": "hand_l", "ChainDepth": 3, "StrengthAlpha": 0.6,
        "PullChainAlpha": 0.7, "PinRotation": 0.8, "Goal": "Hand"}],
      "AllBoneSettings": [{"RotationStiffness": 0.1, "PositionStiffness": 0.2, "X": "Limited",
        "MinX": -10, "MaxX": 20, "Y": "Locked", "MinY": -30, "MaxY": 40, "Z": "Limited",
        "MinZ": -50, "MaxZ": 60, "bUsePreferredAngles": true,
        "PreferredAngles": {"X": 5, "Y": 6, "Z": 7}, "Bone": "calf_l"}]}}],
  "excludedBones": ["thigh_twist_01_l", "calf_twist_01_l"],
  "pelvisBone": "pelvis",
  "rootBone": "root",
  "chains": [
    {"ChainName": "LeftArm", "StartBone": {"BoneName": "upperarm_l"},
      "EndBone": {"BoneName": "hand_l"}, "IKGoalName": "Hand"},
    {"ChainName": "Spine", "StartBone": {"BoneName": "spine_01"},
      "EndBone": {"BoneName": "spine_03"}, "IKGoalName": "None"}]}
})";

// Document를 편집해 변환한 결과다.
struct Attempt {
    Attempt(ik_test::RigScene& scene, Allocator& allocator, Span<const JsonEdit> edits,
            StringView text = Document) noexcept
        : source(allocator), document(allocator), asset(allocator), references(allocator),
          rig(allocator) {
        StringBuilder<> edited(allocator);
        String key(allocator);
        ready = scene.ready && source.Parse(text).Succeeded() &&
                ToText(source.Root(), edits, allocator, edited) &&
                document.Parse(edited.View()).Succeeded() && key.TryAssign(MeshPath) &&
                references.Insert(Move(key), MeshId);
        if (!ready) {
            return;
        }

        asset.exchangeClass = ExchangeClass::IKRigDefinition;
        asset.state = ExchangeAssetState::Ready;
        asset.settings = document.Root().Find("settings");
        asset.data = document.Root().Find("data");
        input = {&asset, &references, &scene.registry, scene.access};
        auto built = rig.Build(input, failure);
        error = built ? ErrorCode::None : built.Error();
    }

    bool Built() const noexcept {
        return ready && error == ErrorCode::None;
    }

    bool Clean() const noexcept {
        return Built() && rig.Warnings().IsEmpty();
    }

    bool Warned(StringView key, uint64 detail,
                AssetDiagnosticCode code = AssetDiagnosticCode::UnsupportedSetting) const noexcept {
        return Built() && rig.Warnings().Size() == 1 && rig.Warnings()[0].code == code &&
               rig.Warnings()[0].key == key && rig.Warnings()[0].detail == detail;
    }

    JsonDocument source;
    JsonDocument document;
    ExchangeAsset asset;
    OrderedMap<String, AssetId> references;
    ExchangeIkRigInput input;
    ExchangeIkRig rig;
    ExchangeMeshFailure failure;
    ErrorCode error = ErrorCode::InvalidArgument;
    bool ready = false;
};

uint64 RowOf(ExchangeIkRigRow row) noexcept {
    return static_cast<uint64>(row);
}

// 문서의 여섯 솔버가 모든 칸까지 옮겨졌는지 본다.
void CheckLimb(ik_test::RigScene& scene, const LimbIkSettings& limb) noexcept {
    CHECK(limb.startBone == scene.Intern("upperarm_l") && limb.endBone == scene.Intern("hand_l") &&
          limb.goal == scene.Intern("Hand"));
    const LimbIkOptions& options = limb.options;
    CHECK(options.reachPrecision == 0.5f && options.hingeAxis == IkAxis::Z &&
          options.maxIterations == 20 && options.limitsRotation &&
          options.minRotationAngle == 25.0f && !options.averagesPull &&
          options.pullDistribution == 0.25f && options.reachStepAlpha == 0.75f);
    CHECK(limb.correctsTwist && limb.endForwardAxis == IkAxis::X);
}

void CheckStretchLimb(ik_test::RigScene& scene, const StretchLimbIkSettings& limb) noexcept {
    CHECK(limb.startBone == scene.Intern("thigh_l") && limb.endBone == scene.Intern("foot_l") &&
          limb.goal == scene.Intern("Foot"));
    CHECK(!limb.allowsStretching && limb.maxStretchDistance == 12.5f &&
          limb.stretchStartPercent == 0.5f && !limb.orientsToGoal &&
          limb.endRotationAlpha == 0.25f && limb.iterations == 4 &&
          limb.squashMode == StretchLimbSquashMode::Bulge && limb.squashStrength == 30.0f);
    REQUIRE(limb.bones.Size() == 1);
    CHECK(limb.bones[0].bone == scene.Intern("calf_l") &&
          limb.bones[0].squashDirection == Vec3(1.0f, 2.0f, 3.0f));
}

void CheckPole(ik_test::RigScene& scene, const PoleIkSettings& pole) noexcept {
    CHECK(pole.startBone == scene.Intern("thigh_l") && pole.endBone == scene.Intern("foot_l") &&
          pole.goal == scene.Intern("Foot") && pole.alpha == 0.5f);
}

void CheckBodyMover(ik_test::RigScene& scene, const BodyMoverIkSettings& body) noexcept {
    CHECK(body.bodyBone == scene.Intern("pelvis") && body.positionAlpha == 0.9f &&
          body.rotationAlpha == 0.8f);
    CHECK(body.positionPositive == Vec3(0.1f, 0.3f, 0.5f) &&
          body.positionNegative == Vec3(0.2f, 0.4f, 0.6f) &&
          body.rotationAxisAlpha == Vec3(0.7f, 0.65f, 0.55f));
    REQUIRE(body.goals.Size() == 1);
    CHECK(body.goals[0].goal == scene.Intern("Foot") && body.goals[0].influence == 2.5f);
}

void CheckSetTransform(ik_test::RigScene& scene, const SetTransformIkSettings& set) noexcept {
    CHECK(set.bone == scene.Intern("hand_l") && set.goal == scene.Intern("Hand") &&
          set.positionAlpha == 0.1f && set.rotationAlpha == 0.2f && set.alpha == 0.3f &&
          !set.movesChildren);
}

void CheckFullBody(ik_test::RigScene& scene, const FullBodyIkSettings& full) noexcept {
    CHECK(full.rootBone == scene.Intern("pelvis") && full.iterations == 40 &&
          full.subIterations == 3 && full.massMultiplier == 2.0f && full.allowsStretch &&
          full.rootBehavior == FullBodyIkRootBehavior::PinToInput && full.pullChainAlpha == 0.95f &&
          full.maxAngle == 20.0f && full.overRelaxation == 1.5f);
    CHECK(full.rootPrePull.rotationAlpha == 0.15f &&
          full.rootPrePull.rotationAxisAlpha == Vec3(0.25f, 0.35f, 0.45f) &&
          full.rootPrePull.positionAlpha == 0.55f &&
          full.rootPrePull.positionAxisAlpha == Vec3(0.65f, 0.75f, 0.85f));
    REQUIRE(full.goals.Size() == 1 && full.bones.Size() == 1);
    const FullBodyIkGoal& goal = full.goals[0];
    CHECK(goal.goal == scene.Intern("Hand") && goal.chainDepth == 3 && goal.strengthAlpha == 0.6f &&
          goal.pullChainAlpha == 0.7f && goal.pinRotation == 0.8f);
    const FullBodyIkBone& bone = full.bones[0];
    CHECK(bone.bone == scene.Intern("calf_l") && bone.rotationStiffness == 0.1f &&
          bone.positionStiffness == 0.2f && bone.usesPreferredAngles &&
          bone.preferredAngles == Vec3(5.0f, 6.0f, 7.0f));
    CHECK(bone.limitX.mode == FullBodyIkLimitMode::Limited && bone.limitX.minimum == -10.0f &&
          bone.limitX.maximum == 20.0f);
    CHECK(bone.limitY.mode == FullBodyIkLimitMode::Locked && bone.limitY.minimum == -30.0f &&
          bone.limitY.maximum == 40.0f);
    CHECK(bone.limitZ.mode == FullBodyIkLimitMode::Limited && bone.limitZ.minimum == -50.0f &&
          bone.limitZ.maximum == 60.0f);
}

template <class T>
const T* SolverAt(ik_test::RigScene& scene, usize index) noexcept {
    return asset_test::Pointer<T>(scene.registry, scene.Rig().solvers[index]);
}

bool WriteTo(ik_test::RigScene& scene, Attempt& attempt) noexcept {
    return attempt.Built() &&
           static_cast<bool>(attempt.rig.Write(scene.registry, scene.access, scene.rig));
}

// 명령 시험의 경로다. 미리 보기 메시는 이 묶음에 없는 것이다.
constexpr StringView MiniBundle = "IkRig.rxbundle";
constexpr StringView RigAsset = "/Game/Unreal/Game/A/Rig";

// rig 하나의 묶음을 scene 아래에 쓰고 그 절대 경로를 path에 둔다.
bool WriteRig(Scene& scene, Span<const JsonEdit> edits, StringBuilderBase& path) noexcept {
    JsonDocument source(scene.allocator);
    StringBuilder<> body(scene.allocator);
    if (!source.Parse(Document).Succeeded() ||
        !ToText(source.Root(), edits, scene.allocator, body)) {
        return false;
    }

    // body는 {"settings": ..., "data": ...}다. 여는 괄호 뒤에 나머지 키를 넣는다.
    const usize open = body.View().Find("{");
    StringBuilder<4096> asset(scene.allocator);
    StringBuilder<256> file(scene.allocator);
    StringBuilder<256> manifest(scene.allocator);
    return asset.TryAppendFormat(
               "{{\"objectPath\": \"/Game/A/Rig.Rig\", \"class\": \"IKRigDefinition\", "
               "\"ueClass\": \"/Script/IKRig.IKRigDefinition\", \"dependencies\": "
               "[{{\"objectPath\": \"{}\", \"class\": \"SkeletalMesh\", \"kind\": \"soft\"}}], "
               "\"diagnostics\": [],",
               MeshPath) &&
           asset.TryAppend(body.View().SliceBytes(open + 1, body.View().ByteCount() - open - 1)) &&
           file.TryAppendFormat("{}/assets/Game/A/Rig.json", MiniBundle) &&
           scene.WriteText(file.View(), asset.View()) &&
           manifest.TryAppendFormat("{}/bundle.json", MiniBundle) &&
           scene.WriteText(
               manifest.View(),
               "{\"formatVersion\": 2, \"exporter\": {\"plugin\": \"RocksExport\", "
               "\"pluginVersion\": \"1.0.0\", \"engineVersion\": \"5.8.4\", \"engineCommit\": "
               "\"0\"}, \"projectSettings\": {\"substrate\": false, \"retainJpegFormat\": true}, "
               "\"assets\": [{\"objectPath\": \"/Game/A/Rig.Rig\", \"class\": "
               "\"IKRigDefinition\", \"file\": \"assets/Game/A/Rig.json\"}], \"redirects\": "
               "[]}\n") &&
           path.TryAppendFormat("{}/{}", scene.root.Root(), MiniBundle);
}

bool Ran(const Tool& tool, int32 code, StringView expected) noexcept {
    if (code == 0 && tool.Out(expected)) {
        return true;
    }

    tool.Print("IK rig import");
    return false;
}

} // namespace

// 문서의 모든 칸이 옮겨진다. 꺼진 솔버도 옮긴다.
TEST(UnrealExchangeIkRig_Converts) {
    ik_test::RigScene scene;
    REQUIRE(scene.ready);
    Attempt attempt(scene, scene.env.allocator, {});
    REQUIRE(attempt.Clean());
    const ExchangeIkRig& rig = attempt.rig;
    REQUIRE(rig.Goals().Size() == 2 && rig.Solvers().Size() == 6);
    CHECK(rig.Goals()[0].name == scene.Intern("Hand") &&
          rig.Goals()[0].bone == scene.Intern("hand_l") &&
          rig.Goals()[1].name == scene.Intern("Foot") &&
          rig.Goals()[1].bone == scene.Intern("foot_l"));
    CHECK(rig.PreviewMesh() == MeshId && rig.PelvisBone() == scene.Intern("pelvis") &&
          rig.RootBone() == scene.Intern("root"));
    REQUIRE(rig.ExcludedBones().Size() == 2 && rig.Chains().Size() == 2);
    CHECK(rig.ExcludedBones()[0] == scene.Intern("thigh_twist_01_l") &&
          rig.ExcludedBones()[1] == scene.Intern("calf_twist_01_l"));
    const IkRigChain& arm = rig.Chains()[0];
    CHECK(arm.name == scene.Intern("LeftArm") && arm.startBone == scene.Intern("upperarm_l") &&
          arm.endBone == scene.Intern("hand_l") && arm.goal == scene.Intern("Hand"));
    CHECK(rig.Chains()[1].name == scene.Intern("Spine") && rig.Chains()[1].goal == Name{});

    for (usize index = 0; index < rig.Solvers().Size(); ++index) {
        CHECK(static_cast<usize>(rig.Solvers()[index].kind) == index &&
              rig.Solvers()[index].isEnabled == (index != 0));
    }

    CheckLimb(scene, rig.Solvers()[0].limb);
    CheckStretchLimb(scene, rig.Solvers()[1].stretchLimb);
    CheckPole(scene, rig.Solvers()[2].pole);
    CheckBodyMover(scene, rig.Solvers()[3].bodyMover);
    CheckSetTransform(scene, rig.Solvers()[4].setTransform);
    CheckFullBody(scene, rig.Solvers()[5].fullBody);

    // 한 객체는 한 번만 변환한다. IK rig가 아닌 에셋과 없는 입력은 받지 않는다.
    ExchangeMeshFailure failure;
    CHECK(attempt.rig.Build(attempt.input, failure).Error() == ErrorCode::InvalidArgument);
    attempt.asset.exchangeClass = ExchangeClass::Skeleton;
    ExchangeIkRig wrong(scene.env.allocator);
    CHECK(wrong.Build(attempt.input, failure).Error() == ErrorCode::InvalidArgument &&
          failure.code == AssetDiagnosticCode::InvalidSource);
    ExchangeIkRig empty(scene.env.allocator);
    CHECK(empty.Build(ExchangeIkRigInput{}, failure).Error() == ErrorCode::InvalidArgument);
}

// 빈 솔버는 Rocks의 기본값이고, 그 값은 UE의 기본값과 같다. 이름이 있는 열거 값이 모두 옮겨진다.
TEST(UnrealExchangeIkRig_Defaults) {
    ik_test::RigScene scene;
    REQUIRE(scene.ready);
    Attempt attempt(scene, scene.env.allocator, {}, R"({"settings": {}, "data": {"solvers": [
      {"type": "/Script/IKRig.IKRigLimbSolver", "properties": {"Settings": {}}},
      {"type": "/Script/IKRig.IKRigStretchLimbSolver", "properties": {"Settings": {}}},
      {"type": "/Script/IKRig.IKRigFullBodyIKSolver", "properties": {"Settings": {}}}]}})");
    REQUIRE(attempt.Clean() && attempt.rig.Solvers().Size() == 3);
    CHECK(attempt.rig.PreviewMesh().IsNull() && attempt.rig.Goals().IsEmpty() &&
          attempt.rig.PelvisBone() == Name{});
    CHECK(attempt.rig.Solvers()[0].isEnabled &&
          attempt.rig.Solvers()[0].limb.options.maxIterations == 12);
    CHECK(attempt.rig.Solvers()[1].stretchLimb.orientsToGoal);
    CHECK(attempt.rig.Solvers()[2].fullBody.goals.IsEmpty());

    const struct {
        StringView value;
        IkAxis axis;
    } axes[] = {{R"("None")", IkAxis::None},
                {R"("X")", IkAxis::X},
                {R"("Y")", IkAxis::Y},
                {R"("Z")", IkAxis::Z}};
    for (const auto& item : axes) {
        const JsonEdit edit{"data.solvers.0.properties.Settings.HingeRotationAxis", item.value};
        Attempt changed(scene, scene.env.allocator, Span<const JsonEdit>(&edit, 1));
        CHECK(changed.Clean() && changed.rig.Solvers()[0].limb.options.hingeAxis == item.axis);
    }

    const struct {
        StringView value;
        StretchLimbSquashMode mode;
    } squashes[] = {{R"("None")", StretchLimbSquashMode::None},
                    {R"("Uniform")", StretchLimbSquashMode::Uniform},
                    {R"("Bulge")", StretchLimbSquashMode::Bulge}};
    for (const auto& item : squashes) {
        const JsonEdit edit{"data.solvers.1.properties.Settings.SquashMode", item.value};
        Attempt changed(scene, scene.env.allocator, Span<const JsonEdit>(&edit, 1));
        CHECK(changed.Clean() && changed.rig.Solvers()[1].stretchLimb.squashMode == item.mode);
    }

    const struct {
        StringView value;
        FullBodyIkRootBehavior behavior;
    } roots[] = {{R"("PrePull")", FullBodyIkRootBehavior::PrePull},
                 {R"("PinToInput")", FullBodyIkRootBehavior::PinToInput},
                 {R"("Free")", FullBodyIkRootBehavior::Free}};
    for (const auto& item : roots) {
        const JsonEdit edit{"data.solvers.5.properties.Settings.RootBehavior", item.value};
        Attempt changed(scene, scene.env.allocator, Span<const JsonEdit>(&edit, 1));
        CHECK(changed.Clean() && changed.rig.Solvers()[5].fullBody.rootBehavior == item.behavior);
    }

    const struct {
        StringView value;
        FullBodyIkLimitMode mode;
    } limits[] = {{R"("Free")", FullBodyIkLimitMode::Free},
                  {R"("Limited")", FullBodyIkLimitMode::Limited},
                  {R"("Locked")", FullBodyIkLimitMode::Locked}};
    for (const auto& item : limits) {
        const JsonEdit edit{"data.solvers.5.properties.AllBoneSettings.0.X", item.value};
        Attempt changed(scene, scene.env.allocator, Span<const JsonEdit>(&edit, 1));
        CHECK(changed.Clean() &&
              changed.rig.Solvers()[5].fullBody.bones[0].limitX.mode == item.mode);
    }

    const JsonEdit orient{"data.solvers.1.properties.Settings.RotationMode", R"("OrientToGoal")"};
    Attempt oriented(scene, scene.env.allocator, Span<const JsonEdit>(&orient, 1));
    CHECK(oriented.Clean() && oriented.rig.Solvers()[1].stretchLimb.orientsToGoal);
}

// 옮길 수 없는 것은 하나씩 알리고 나머지를 옮긴다.
TEST(UnrealExchangeIkRig_Warns) {
    ik_test::RigScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    const uint64 solvers = RowOf(ExchangeIkRigRow::Solvers);

    const JsonEdit foreign{"data.solvers.2.type", R"("/Script/Other.LookSolver")"};
    Attempt dropped(scene, allocator, Span<const JsonEdit>(&foreign, 1));
    REQUIRE(dropped.Warned("/Script/Other.LookSolver", solvers));
    REQUIRE(dropped.rig.Solvers().Size() == 5);
    CHECK(dropped.rig.Solvers()[1].kind == ExchangeIkSolverKind::StretchLimb &&
          dropped.rig.Solvers()[2].kind == ExchangeIkSolverKind::BodyMover);

    // UE의 솔버는 목표의 본을 따로 적는다. rig의 본을 쓴다.
    const StringView goalBones[] = {"data.solvers.3.properties.AllGoalSettings.0.BoneName",
                                    "data.solvers.5.properties.AllGoalSettings.0.BoneName"};
    for (const StringView path : goalBones) {
        const JsonEdit edit{path, R"("spine_01")"};
        Attempt other(scene, allocator, Span<const JsonEdit>(&edit, 1));
        CHECK(other.Warned("BoneName", solvers));
    }

    // rig에 없는 목표는 읽을 때 알리지 않는다. 쓴 뒤의 검사가 찾는다.
    const JsonEdit gone{"data.solvers.3.properties.AllGoalSettings.0.Goal", R"("Nobody")"};
    Attempt unknown(scene, allocator, Span<const JsonEdit>(&gone, 1));
    CHECK(unknown.Clean());

    // UE 편집기가 막지 않는 값이다.
    const JsonEdit strong{"data.solvers.3.properties.Settings.PositionPositiveX", "1.5"};
    Attempt clamped(scene, allocator, Span<const JsonEdit>(&strong, 1));
    CHECK(clamped.Warned("PositionPositiveX", solvers) &&
          clamped.rig.Solvers()[3].bodyMover.positionPositive.x == 1.0f);

    const struct {
        JsonEdit edit;
        uint64 detail;
    } unknownKeys[] = {
        {{"settings.NewSetting", "1"}, ExchangeUnknownSettingDetail},
        {{"data.newList", "[]"}, RowOf(ExchangeIkRigRow::Bones)},
        {{"data.goals.0.NewKey", "1"}, RowOf(ExchangeIkRigRow::Goals)},
        {{"data.chains.0.NewKey", "1"}, RowOf(ExchangeIkRigRow::Chains)},
        {{"data.solvers.0.properties.NewKey", "1"}, solvers},
        {{"data.solvers.0.properties.Settings.NewKey", "1"}, solvers},
        // 팔다리 솔버에는 본의 목록이 없다.
        {{"data.solvers.0.properties.AllBoneSettings", "[]"}, solvers},
        {{"data.solvers.1.properties.AllBoneSettings.0.NewKey", "1"}, solvers},
        {{"data.solvers.3.properties.AllGoalSettings.0.NewKey", "1"}, solvers},
        {{"data.solvers.5.properties.Settings.PrePullRootSettings.NewKey", "1"}, solvers},
        {{"data.solvers.5.properties.AllGoalSettings.0.NewKey", "1"}, solvers},
        {{"data.solvers.5.properties.AllBoneSettings.0.NewKey", "1"}, solvers},
    };
    for (const auto& item : unknownKeys) {
        Attempt attempt(scene, allocator, Span<const JsonEdit>(&item.edit, 1));
        REQUIRE(attempt.Built() && attempt.rig.Warnings().Size() == 1);
        CHECK(attempt.rig.Warnings()[0].detail == item.detail);
    }

    const JsonEdit mesh{"settings.PreviewSkeletalMesh", R"({"objectPath": "/Game/A/Gone.Gone"})"};
    Attempt missing(scene, allocator, Span<const JsonEdit>(&mesh, 1));
    CHECK(missing.Warned("/Game/A/Gone.Gone", RowOf(ExchangeIkRigRow::PreviewMesh),
                         AssetDiagnosticCode::MissingUnrealDependency) &&
          missing.rig.PreviewMesh().IsNull());
    const JsonEdit none{"settings.PreviewSkeletalMesh", "null"};
    Attempt unset(scene, allocator, Span<const JsonEdit>(&none, 1));
    CHECK(unset.Clean() && unset.rig.PreviewMesh().IsNull());
}

// 형식이 다른 덤프는 깨진 묶음이다.
TEST(UnrealExchangeIkRig_Rejects) {
    ik_test::RigScene scene;
    REQUIRE(scene.ready);
    const struct {
        JsonEdit edit;
        ExchangeIkRigRow row;
    } cases[] = {
        {{"settings", "[]"}, ExchangeIkRigRow::EditorValues},
        {{"settings.PreviewSkeletalMesh", R"("/Game/A/Mesh.Mesh")"}, ExchangeIkRigRow::PreviewMesh},
        {{"data", "[]"}, ExchangeIkRigRow::Bones},
        {{"data.pelvisBone", "1"}, ExchangeIkRigRow::Bones},
        {{"data.excludedBones", "{}"}, ExchangeIkRigRow::Bones},
        {{"data.excludedBones.0", "1"}, ExchangeIkRigRow::Bones},
        {{"data.goals", "{}"}, ExchangeIkRigRow::Goals},
        {{"data.goals.1", "1"}, ExchangeIkRigRow::Goals},
        {{"data.goals.0.GoalName", "1"}, ExchangeIkRigRow::Goals},
        {{"data.chains", "1"}, ExchangeIkRigRow::Chains},
        {{"data.chains.0.StartBone", R"("upperarm_l")"}, ExchangeIkRigRow::Chains},
        {{"data.solvers", "{}"}, ExchangeIkRigRow::Solvers},
        {{"data.solvers.0", "1"}, ExchangeIkRigRow::Solvers},
        {{"data.solvers.0.type", ""}, ExchangeIkRigRow::Solvers},
        {{"data.solvers.0.properties", ""}, ExchangeIkRigRow::Solvers},
        {{"data.solvers.0.properties.Settings", ""}, ExchangeIkRigRow::Solvers},
        {{"data.solvers.0.properties.bIsEnabled", "1"}, ExchangeIkRigRow::Solvers},
        {{"data.solvers.0.properties.Settings.HingeRotationAxis", R"("W")"},
         ExchangeIkRigRow::Solvers},
        {{"data.solvers.1.properties.AllBoneSettings", "{}"}, ExchangeIkRigRow::Solvers},
        {{"data.solvers.1.properties.AllBoneSettings.0.SquashDirection", "[0, 0, 1]"},
         ExchangeIkRigRow::Solvers},
        {{"data.solvers.2.properties.Settings.Alpha", R"("x")"}, ExchangeIkRigRow::Solvers},
        {{"data.solvers.3.properties.AllGoalSettings.0", "1"}, ExchangeIkRigRow::Solvers},
        {{"data.solvers.4.properties.Settings.Goal", "1"}, ExchangeIkRigRow::Solvers},
        {{"data.solvers.5.properties.Settings.PrePullRootSettings", "1"},
         ExchangeIkRigRow::Solvers},
        {{"data.solvers.5.properties.AllGoalSettings.0.ChainDepth", "0.5"},
         ExchangeIkRigRow::Solvers},
        {{"data.solvers.5.properties.AllBoneSettings.0.Z", R"("Soft")"}, ExchangeIkRigRow::Solvers},
    };
    for (const auto& item : cases) {
        Attempt attempt(scene, scene.env.allocator, Span<const JsonEdit>(&item.edit, 1));
        const bool failed = attempt.ready && attempt.error == ErrorCode::CorruptData &&
                            attempt.failure.code == AssetDiagnosticCode::CorruptBundle &&
                            attempt.failure.detail == RowOf(item.row);
        CHECK(failed);
        if (!failed) {
            printf("    IK rig %.*s: error %d detail %llu\n",
                   static_cast<int>(item.edit.path.ByteCount()), item.edit.path.Data(),
                   static_cast<int>(attempt.error),
                   static_cast<unsigned long long>(attempt.failure.detail));
        }
    }
}

// 에셋에 쓴다. 솔버는 rig의 하위 객체가 되고 종류에 맞는 이름을 받는다.
TEST(UnrealExchangeIkRig_Writes) {
    ik_test::RigScene scene;
    REQUIRE(scene.ready);
    const JsonEdit more{"data.solvers.+",
                        R"({"type": "/Script/IKRig.IKRigPoleSolver", "properties": {"Settings":
                            {"StartBone": "upperarm_l"}}})"};
    Attempt attempt(scene, scene.env.allocator, Span<const JsonEdit>(&more, 1));
    REQUIRE(attempt.Clean() && WriteTo(scene, attempt));
    IkRig& rig = scene.Rig();
    REQUIRE(rig.solvers.Size() == 7 && rig.goals.Size() == 2);
    CHECK(rig.goals[1].bone == scene.Intern("foot_l") && rig.excludedBones.Size() == 2 &&
          rig.chains.Size() == 2 && rig.pelvisBone == scene.Intern("pelvis") &&
          rig.rootBone == scene.Intern("root") && rig.previewMesh.asset == MeshId);
    const LimbIkSolverDefinition* limb = SolverAt<LimbIkSolverDefinition>(scene, 0);
    const auto* stretch = SolverAt<StretchLimbIkSolverDefinition>(scene, 1);
    const PoleIkSolverDefinition* pole = SolverAt<PoleIkSolverDefinition>(scene, 2);
    const BodyMoverIkSolverDefinition* body = SolverAt<BodyMoverIkSolverDefinition>(scene, 3);
    const auto* transform = SolverAt<SetTransformIkSolverDefinition>(scene, 4);
    const FullBodyIkSolverDefinition* full = SolverAt<FullBodyIkSolverDefinition>(scene, 5);
    const PoleIkSolverDefinition* second = SolverAt<PoleIkSolverDefinition>(scene, 6);
    REQUIRE(limb != nullptr && stretch != nullptr && pole != nullptr && body != nullptr &&
            transform != nullptr && full != nullptr && second != nullptr);
    CHECK(!limb->isEnabled && stretch->isEnabled);
    CheckLimb(scene, limb->settings);
    CheckStretchLimb(scene, stretch->settings);
    CheckPole(scene, pole->settings);
    CheckBodyMover(scene, body->settings);
    CheckSetTransform(scene, transform->settings);
    CheckFullBody(scene, full->settings);
    CHECK(second->settings.startBone == scene.Intern("upperarm_l"));

    const StringView names[] = {"Limb",         "StretchLimb", "Pole",  "BodyMover",
                                "SetTransform", "FullBody",    "Pole_1"};
    for (usize index = 0; index < rig.solvers.Size(); ++index) {
        String name(scene.env.allocator);
        CHECK(scene.registry.GetName(scene.access, rig.solvers[index], name) &&
              name.View() == names[index]);
        auto outer = scene.registry.GetOuter(scene.access, rig.solvers[index]);
        CHECK(outer && outer.Value() == scene.rig);
    }

    // 문서의 값에는 rig가 쉬게 할 잘못이 없다. 더한 무릎 솔버는 칸을 비워 두었다.
    const Array<IkRigIssue> issues = scene.Issues();
    for (const IkRigIssue& issue : issues) {
        CHECK(issue.solver == 6);
    }
}

// 다시 쓰면 같은 자리의 같은 종류는 그 객체에 쓰고, 바뀐 종류는 새로 만들고, 남은 것은 지운다.
TEST(UnrealExchangeIkRig_Rewrites) {
    ik_test::RigScene scene;
    REQUIRE(scene.ready);
    Attempt first(scene, scene.env.allocator, {});
    REQUIRE(WriteTo(scene, first));
    Array<ObjectHandle> before(scene.env.allocator);
    REQUIRE(before.TryAppend(scene.Rig().solvers.View()));

    // 그대로면 객체도 그대로다. 사용자가 바꾼 값은 원본의 값으로 돌아간다.
    const_cast<PoleIkSolverDefinition*>(SolverAt<PoleIkSolverDefinition>(scene, 2))
        ->settings.alpha = 0.0f;
    Attempt same(scene, scene.env.allocator, {});
    REQUIRE(WriteTo(scene, same));
    REQUIRE(scene.Rig().solvers.Size() == 6);
    for (usize index = 0; index < before.Size(); ++index) {
        CHECK(scene.Rig().solvers[index] == before[index]);
    }

    CheckPole(scene, SolverAt<PoleIkSolverDefinition>(scene, 2)->settings);

    // 0번을 빼면 뒤의 솔버가 한 칸씩 당겨진다. 전신 솔버만 남기고 앞을 무릎 솔버로 바꾼다.
    const JsonEdit fewer{"data.solvers",
                         R"([{"type": "/Script/IKRig.IKRigPoleSolver", "properties": {"Settings":
                               {"Alpha": 0.25}}},
                             {"type": "/Script/IKRig.IKRigStretchLimbSolver", "properties":
                               {"Settings": {}}},
                             {"type": "/Script/IKRig.IKRigLimbSolver", "properties": {"Settings":
                               {}}}])"};
    Attempt changed(scene, scene.env.allocator, Span<const JsonEdit>(&fewer, 1));
    REQUIRE(WriteTo(scene, changed));
    IkRig& rig = scene.Rig();
    REQUIRE(rig.solvers.Size() == 3);
    CHECK(rig.solvers[1] == before[1] && rig.solvers[0] != before[0] &&
          rig.solvers[2] != before[2]);
    // 뺀 칸은 기본값이다.
    CHECK(SolverAt<StretchLimbIkSolverDefinition>(scene, 1)->settings.bones.IsEmpty());
    REQUIRE(SolverAt<PoleIkSolverDefinition>(scene, 0) != nullptr);
    CHECK(SolverAt<PoleIkSolverDefinition>(scene, 0)->settings.alpha == 0.25f);
    // 지운 객체의 이름을 새 객체가 쓴다.
    String name(scene.env.allocator);
    CHECK(scene.registry.GetName(scene.access, rig.solvers[0], name) && name.View() == "Pole");
    name.Clear();
    CHECK(scene.registry.GetName(scene.access, rig.solvers[2], name) && name.View() == "Limb");
    Array<ObjectHandle> inners(scene.env.allocator);
    CHECK(scene.registry.CollectInners(scene.access, scene.rig, InnerOrder::DepthFirst, inners) &&
          inners.Size() == 3);

    const JsonEdit empty{"data.solvers", "[]"};
    Attempt cleared(scene, scene.env.allocator, Span<const JsonEdit>(&empty, 1));
    REQUIRE(WriteTo(scene, cleared));
    CHECK(scene.Rig().solvers.IsEmpty() && scene.Rig().goals.Size() == 2);

    // rig가 아닌 객체에는 쓰지 않는다.
    Attempt wrong(scene, scene.env.allocator, {});
    REQUIRE(wrong.Built());
    CHECK(!wrong.rig.Write(scene.registry, scene.access, scene.package.Handle()));
}

// 같은 객체를 두 칸에 적은 목록과 빈 칸이 있는 목록도 고친다.
TEST(UnrealExchangeIkRig_RewritesBrokenLists) {
    ik_test::RigScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddSolver<PoleIkSolverDefinition>() != nullptr);
    const ObjectHandle pole = scene.Rig().solvers[0];
    scene.AddSolverHandle(pole);
    scene.AddSolverHandle(ObjectHandle{});
    REQUIRE(scene.ready && scene.Rig().solvers.Size() == 3);
    const JsonEdit poles{"data.solvers",
                         R"([{"type": "/Script/IKRig.IKRigPoleSolver", "properties": {"Settings":
                               {"Alpha": 0.25}}},
                             {"type": "/Script/IKRig.IKRigPoleSolver", "properties": {"Settings":
                               {"Alpha": 0.5}}},
                             {"type": "/Script/IKRig.IKRigPoleSolver", "properties": {"Settings":
                               {"Alpha": 0.75}}}])"};
    Attempt attempt(scene, scene.env.allocator, Span<const JsonEdit>(&poles, 1));
    REQUIRE(WriteTo(scene, attempt));
    REQUIRE(scene.Rig().solvers.Size() == 3);
    CHECK(scene.Rig().solvers[0] == pole && scene.Rig().solvers[1] != pole);
    const float alphas[] = {0.25f, 0.5f, 0.75f};
    for (usize index = 0; index < 3; ++index) {
        const auto* solver = SolverAt<PoleIkSolverDefinition>(scene, index);
        CHECK(solver != nullptr && solver->settings.alpha == alphas[index]);
    }
}

// 읽기의 모든 할당이 실패해도 새지 않고 OutOfMemory를 돌려준다.
TEST(UnrealExchangeIkRig_AllocationFailures) {
    ik_test::RigScene scene;
    REQUIRE(scene.ready);
    test::NFailAllocator failing(scene.env.allocator);
    Attempt source(scene, scene.env.allocator, {});
    REQUIRE(source.Clean());
    const usize live = scene.env.allocator.Stats().liveAllocations;
    bool finished = false;
    for (uint64 attempt = 1; !finished && attempt < 1000; ++attempt) {
        ExchangeIkRig rig(failing);
        ExchangeMeshFailure failure;
        failing.FailOnAttempt(attempt);
        auto built = rig.Build(source.input, failure);
        finished = failing.Attempts() < attempt;
        CHECK(finished ? static_cast<bool>(built)
                       : built.Error() == ErrorCode::OutOfMemory &&
                             failure.code == AssetDiagnosticCode::None);
    }

    failing.DisableFailure();
    CHECK(finished && scene.env.allocator.Stats().liveAllocations == live);
}

// asset-import-unreal: 새로 만들고, 고친 값은 재임포트가 되돌린다.
TEST(UnrealExchangeIkRig_ImportCommand) {
    CHECK(ExchangeServiceImporterName(ExchangeClass::IKRigDefinition) == UnrealIkRigImporterName);
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ik7b-command");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        StringBuilder<512> bundle(allocator);
        REQUIRE(WriteRig(scene, {}, bundle));
        const StringView run[] = {bundle.View(), scene.project.View()};
        CHECK(Ran(tool, tool.Unreal(run),
                  "asset-import-unreal: 1 created, 0 reimported, 0 failed, 0 skipped"));
        CHECK(tool.Error("MissingUnrealDependency"));
        const StringView info[] = {RigAsset, scene.project.View()};
        CHECK(Ran(tool, tool.Info(info), "upperarm_l"));
        CHECK(tool.Out("LeftArm") && tool.Out("pelvisBone=pelvis"));
        String before(allocator);
        REQUIRE(Keep(tool, before));
        const StringView importInfo[] = {RigAsset, "--import", scene.project.View()};
        CHECK(Ran(tool, tool.Info(importInfo), "import.importer=unreal_ik_rig 1 current"));

        const StringView edit[] = {RigAsset, "pelvisBone=spine_01", scene.project.View()};
        CHECK(Ran(tool, tool.Set(edit), ""));
        CHECK(Ran(tool, tool.Unreal(run),
                  "asset-import-unreal: 0 created, 1 reimported, 0 failed, 0 skipped"));
        CHECK(tool.Info(info) == 0);
        CHECK(StringView(tool.captured.out.View()) == before.View());

        // 깨진 문서는 에셋을 바꾸지 않는다.
        bundle.Clear();
        const JsonEdit broken{"data.chains", "1"};
        REQUIRE(WriteRig(scene, Span<const JsonEdit>(&broken, 1), bundle));
        CHECK(tool.Unreal(run) != 0 && tool.Error("CorruptBundle"));
        CHECK(tool.Info(info) == 0);
        CHECK(StringView(tool.captured.out.View()) == before.View());

        // 솔버가 줄어든 rig다.
        bundle.Clear();
        const JsonEdit fewer[] = {{"data.solvers.0", ""}, {"data.solvers.5", ""}};
        REQUIRE(WriteRig(scene, fewer, bundle));
        CHECK(Ran(tool, tool.Unreal(run),
                  "asset-import-unreal: 0 created, 1 reimported, 0 failed, 0 skipped"));
        CHECK(tool.Info(info) == 0);
        CHECK(StringView(tool.captured.out.View()) != before.View());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_ik_rig_tests_file
