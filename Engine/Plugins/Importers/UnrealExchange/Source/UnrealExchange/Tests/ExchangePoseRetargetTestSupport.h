#pragma once

#include "../../../../../../Source/Runtime/PoseRetarget/Tests/RetargetAssetScene.h"
#include "ExchangeImportTestSupport.h"
#include "ExchangeMeshTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <IkRig/IkRig.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <UnrealExchange/ExchangePoseRetarget.h>

// 리타기터 변환의 시험이 함께 쓰는 문서와 환경이다(Docs/Design/UnrealExchange 26.7절).
namespace rocks::exchange_retarget_test {

using namespace rocks::exchange_test;
using retarget_test::RetargetAssetScene;

inline constexpr AssetId SourceRigId{Guid{0x72, 1}};
inline constexpr AssetId TargetRigId{Guid{0x72, 2}};
inline constexpr AssetId OtherRigId{Guid{0x72, 3}};
inline constexpr AssetId SourceMeshId{Guid{0x72, 4}};
inline constexpr AssetId TargetMeshId{Guid{0x72, 5}};
inline constexpr StringView SourceRigPath = "/Game/A/Source.Source";
inline constexpr StringView TargetRigPath = "/Game/A/Target.Target";
inline constexpr StringView OtherRigPath = "/Game/A/Other.Other";

// Document의 op 번호다. 이름은 OpNames에 있다.
enum Op : uint32 {
    Pelvis,
    Chains,
    Goals,
    Ik,
    Blend,
    Offset,
    Scale,
    Weapon,
    Stride,
    Plant,
    Floor,
    Stretch,
    Pole,
    Pin,
    Copy,
    Filter,
    Additive,
    Root,
    SourceScale,
    Curves,
    PoseChoice,
    OpCount
};

inline constexpr StringView OpNames[] = {
    "Pelvis", "FK",     "Goals", "IK",    "Blend",        "Offset", "Scale",
    "Weapon", "Stride", "Plant", "Floor", "Stretch",      "Poles",  "Pin",
    "Copy",   "Filter", "Add",   "Root",  "Source Scale", "Curves", "Poses"};
static_assert(sizeof(OpNames) / sizeof(OpNames[0]) == OpCount);

// UE의 op 스물하나가 모두 있는 리타기터다. 값은 거의 기본값이고 경고가 없다. 목표 op Goals는 자신의
// IK op보다 앞에 있다.
inline constexpr StringView Document = R"json({
"settings": {
  "SourceIKRigAsset": {"objectPath": "/Game/A/Source.Source"},
  "TargetIKRigAsset": {"objectPath": "/Game/A/Target.Target"},
  "SourcePreviewMesh": {"objectPath": "/Game/A/SourceMesh.SourceMesh"},
  "TargetPreviewMesh": {"objectPath": "/Game/A/TargetMesh.TargetMesh"},
  "TargetMeshOffset": {"X": 100, "Y": 0, "Z": 0}, "TargetMeshScale": 2, "BoneDrawSize": 2,
  "SourceMeshOffset": {"X": 0, "Y": -50, "Z": 0}, "bShowSourceMesh": false,
  "bShowTargetSkeleton": false, "bOverrideTargetSkeletonColor": true,
  "TargetOverideColor": {"R": 0.25, "G": 0.5, "B": 0.75, "A": 1},
  "bIgnoreRootLockInPreview": false, "bDebugDraw": true},
"data": {
  "sourcePoses": [
    {"name": "Default Pose", "RootTranslationOffset": {"X": 0, "Y": 0, "Z": 0}, "bones": []},
    {"name": "Bent", "RootTranslationOffset": {"X": 1, "Y": 2, "Z": 3}, "bones": [
      {"name": "upperarm_l", "rotation": {"X": 0.6, "Y": 0, "Z": 0, "W": 0.8}},
      {"name": "upperarm_r", "rotation": {"X": 0, "Y": 0.6, "Z": 0, "W": 0.8}}]}],
  "targetPoses": [
    {"name": "Default Pose", "RootTranslationOffset": {"X": 0, "Y": 0, "Z": 0}, "bones": []},
    {"name": "Lean", "RootTranslationOffset": {"X": 0, "Y": 0, "Z": -4}, "bones": [
      {"name": "spine_1", "rotation": {"X": 0, "Y": 0, "Z": 0.6, "W": 0.8}}]}],
  "sourcePose": "Bent",
  "targetPose": "Default Pose",
  "ops": [
    {"type": "/Script/IKRig.IKRetargetPelvisMotionOp", "properties": {"Name": "Pelvis",
      "ParentOpName": "None", "Settings": {"bEnabled": true, "LODThreshold": -1,
        "bDebugDraw": true, "DebugDrawSize": 1}}},
    {"type": "/Script/IKRig.IKRetargetFKChainsOp", "properties": {"Name": "FK", "Settings": {
      "IKRigAsset": {"objectPath": "/Game/A/Target.Target"},
      "ChainMapping": {"SourceIKRig": {"objectPath": "/Game/A/Source.Source"},
        "TargetIKRig": {"objectPath": "/Game/A/Target.Target"}, "ChainMap": [
          {"TargetChainName": "spine", "SourceChainName": "spine"},
          {"TargetChainName": "head", "SourceChainName": "head"},
          {"TargetChainName": "arm_l", "SourceChainName": "arm_l"},
          {"TargetChainName": "arm_r", "SourceChainName": "None"},
          {"TargetChainName": "leg_l", "SourceChainName": "leg_l"},
          {"TargetChainName": "leg_r", "SourceChainName": "leg_l"}]},
      "ChainsToRetarget": [{"TargetChainName": "spine"}, {"TargetChainName": "leg_l"}]}}},
    {"type": "/Script/IKRig.IKRetargetIKChainsOp", "properties": {"Name": "Goals",
      "ParentOpName": "IK", "Settings": {"ChainsToRetarget": [
        {"TargetChainName": "arm_l"}, {"TargetChainName": "leg_l"}]}}},
    {"type": "/Script/IKRig.IKRetargetRunIKRigOp", "properties": {"Name": "IK", "Settings": {
        "IKRigAsset": {"objectPath": "/Game/A/Target.Target"},
        "Chains": [{"TargetChainName": "arm_l"}, {"TargetChainName": "leg_l"}]}},
      "goals": [{"chain": "arm_l", "PositionAlpha": 1, "RotationAlpha": 1},
        {"chain": "leg_l", "PositionAlpha": 1, "RotationAlpha": 1}]},
    {"type": "/Script/IKRig.IKRetargetBlendToSourceOp", "properties": {"Name": "Blend",
      "ParentOpName": "IK", "Settings": {"Chains": [
        {"TargetChainName": "arm_l"}, {"TargetChainName": "leg_l"}]}}},
    {"type": "/Script/IKRig.IKRetargetOffsetGoalsOp", "properties": {"Name": "Offset",
      "ParentOpName": "IK", "Settings": {"Chains": [
        {"TargetChainName": "arm_l"}, {"TargetChainName": "leg_l"}]}}},
    {"type": "/Script/IKRig.IKRetargetScaleGoalsOp", "properties": {"Name": "Scale",
      "ParentOpName": "IK", "Settings": {"Chains": [
        {"TargetChainName": "arm_l"}, {"TargetChainName": "leg_l"}]}}},
    {"type": "/Script/IKRig.IKRetargetWeaponGoalOp", "properties": {"Name": "Weapon",
      "ParentOpName": "IK", "Settings": {"LeftHandBone": {"BoneName": "hand_l"},
        "RightHandBone": {"BoneName": "hand_r"}}}},
    {"type": "/Script/IKRig.IKRetargetStrideWarpingOp", "properties": {"Name": "Stride",
      "ParentOpName": "IK", "Settings": {"DirectionChain": "spine", "ChainSettings": [
        {"TargetChainName": "leg_r"}, {"TargetChainName": "leg_l"}]}}},
    {"type": "/Script/IKRig.IKRetargetSpeedPlantingOp", "properties": {"Name": "Plant",
      "ParentOpName": "IK", "Settings": {"Stiffness": 250, "ChainsToSpeedPlant": [
        {"TargetChainName": "leg_r"}, {"TargetChainName": "leg_l"}]}}},
    {"type": "/Script/IKRig.IKRetargetFloorConstraintOp", "properties": {"Name": "Floor",
      "ParentOpName": "IK", "Settings": {"ChainsToAffect": [
        {"TargetChainName": "leg_r", "EnableFloorConstraint": true, "bUseFoot": true,
          "Toes": {"AllToes": [{"ToeBone": {"BoneName": "toe_r"}}]}},
        {"TargetChainName": "leg_l", "EnableFloorConstraint": true, "bUseToes": true, "Foot": {},
          "Toes": {"AllToes": [{"ToeBone": {"BoneName": "foot_l"}},
            {"ToeBone": {"BoneName": "toe_l"}}]}}]}}},
    {"type": "/Script/IKRig.IKRetargetStretchChainOp", "properties": {"Name": "Stretch",
      "Settings": {"ChainsToStretch": [
        {"TargetChainName": "spine"}, {"TargetChainName": "leg_l"}]}}},
    {"type": "/Script/IKRig.IKRetargetAlignPoleVectorOp", "properties": {"Name": "Poles",
      "Settings": {"ChainsToAlign": [
        {"TargetChainName": "arm_l"}, {"TargetChainName": "leg_l"}]}}},
    {"type": "/Script/IKRig.IKRetargetPinBoneOp", "properties": {"Name": "Pin", "Settings": {
      "BonesToPin": [
        {"BoneToCopyFrom": {"BoneName": "hand_l"}, "BoneToCopyTo": {"BoneName": "finger_l"}},
        {"BoneToCopyFrom": {"BoneName": "hand_r"}, "BoneToCopyTo": {"BoneName": "finger_r"}}],
      "GlobalOffset": {}, "LocalOffset": {}}}},
    {"type": "/Script/IKRig.IKRetargetCopyBasePoseOp", "properties": {"Name": "Copy",
      "Settings": {"CopyFromStart": {"BoneName": "pelvis"}, "BonesToExclude": [
        {"BoneName": "head"}, {"BoneName": "hand_l"}]}}},
    {"type": "/Script/IKRig.IKRetargetFilterBoneOp", "properties": {"Name": "Filter",
      "Settings": {"bResetPlayback": true, "FilterSettings": {}, "BonesToFilter": [
        {"TargetBone": {"BoneName": "head"}}, {"TargetBone": {"BoneName": "hand_l"}}]}}},
    {"type": "/Script/IKRig.IKRetargetAdditivePoseOp", "properties": {"Name": "Add",
      "Settings": {"PoseToApply": "Default Pose"}}},
    {"type": "/Script/IKRig.IKRetargetRootMotionOp", "properties": {"Name": "Root",
      "Settings": {"GlobalOffset": {}}}},
    {"type": "/Script/IKRig.IKRetargetScaleSourceOp", "properties": {"Name": "Source Scale",
      "Settings": {}}},
    {"type": "/Script/IKRig.IKRetargetCurveRemapOp", "properties": {"Name": "Curves",
      "Settings": {"CurvesToRemap": [{"SourceCurve": "Smile", "TargetCurve": "Grin"},
        {"SourceCurve": "Blink", "TargetCurve": "Shut"}]}}},
    {"type": "/Script/IKRig.IKRetargetPoseOp", "properties": {"Name": "Poses", "Settings": {}}}],
  "profiles": [],
  "currentProfile": "None",
  "overrideSets": [],
  "variables": []}
})json";

// Document를 편집해 변환한 결과다.
struct Attempt {
    Attempt(RetargetAssetScene& scene, Allocator& allocator,
            Span<const JsonEdit> edits = {}) noexcept
        : source(allocator), document(allocator), asset(allocator), references(allocator),
          retarget(allocator) {
        StringBuilder<> edited(allocator);
        ready = scene.ready && source.Parse(Document).Succeeded() &&
                ToText(source.Root(), edits, allocator, edited) &&
                document.Parse(edited.View()).Succeeded() &&
                Refer(SourceRigPath, SourceRigId, allocator) &&
                Refer(TargetRigPath, TargetRigId, allocator) &&
                Refer(OtherRigPath, OtherRigId, allocator) &&
                Refer("/Game/A/SourceMesh.SourceMesh", SourceMeshId, allocator) &&
                Refer("/Game/A/TargetMesh.TargetMesh", TargetMeshId, allocator);
        if (!ready) {
            return;
        }

        asset.exchangeClass = ExchangeClass::IKRetargeter;
        asset.state = ExchangeAssetState::Ready;
        asset.settings = document.Root().Find("settings");
        asset.data = document.Root().Find("data");
        input = {&asset, &references, &scene.registry, scene.access};
        auto built = retarget.Build(input, failure);
        error = built ? ErrorCode::None : built.Error();
    }

    Attempt(RetargetAssetScene& scene, Allocator& allocator, const JsonEdit& edit) noexcept
        : Attempt(scene, allocator, Span<const JsonEdit>(&edit, 1)) {
    }

    bool Refer(StringView path, AssetId id, Allocator& allocator) noexcept {
        String key(allocator);
        return key.TryAssign(path) && references.Insert(Move(key), id);
    }

    bool Built() const noexcept {
        return ready && error == ErrorCode::None;
    }

    bool Clean() const noexcept {
        return Built() && retarget.Warnings().IsEmpty();
    }

    // 경고가 하나뿐이고 그것이면 참이다.
    bool Warned(StringView key, ExchangePoseRetargetRow row,
                AssetDiagnosticCode code = AssetDiagnosticCode::UnsupportedSetting) const noexcept {
        const bool isIt = Built() && retarget.Warnings().Size() == 1 &&
                          retarget.Warnings()[0].code == code &&
                          retarget.Warnings()[0].key == key &&
                          retarget.Warnings()[0].detail == static_cast<uint64>(row);
        if (!isIt) {
            Print(key);
        }

        return isIt;
    }

    void Print(StringView title) const noexcept;

    // scene의 rig에 이어 scene의 리타깃 에셋에 쓴다. 한 번만 부른다.
    bool WriteTo(RetargetAssetScene& scene) noexcept;

    JsonDocument source;
    JsonDocument document;
    ExchangeAsset asset;
    OrderedMap<String, AssetId> references;
    ExchangePoseRetargetInput input;
    ExchangePoseRetarget retarget;
    ExchangeMeshFailure failure;
    ErrorCode error = ErrorCode::InvalidArgument;
    bool ready = false;
};

// 이름이 name인 step이나 목표 step이다. 없으면 빈 handle이다. name이 비었으면 리타깃 에셋이다.
ObjectHandle FindStep(RetargetAssetScene& scene, StringView name) noexcept;

// object의 칸 field의 글자다. 읽지 못하면 비어 있다.
String FieldText(RetargetAssetScene& scene, ObjectHandle object, StringView field) noexcept;

// step에서 chain의 줄(settings.chains의 항목)의 경로를 field 앞에 붙인다. chain이 비었으면 field다.
String RowPath(RetargetAssetScene& scene, ObjectHandle step, StringView chain,
               StringView field) noexcept;

// 둘 다 숫자면 1e-5까지, 아니면 그대로 견준다.
bool SameText(StringView actual, StringView expected) noexcept;

// Issues()를 출력하고 그 수를 돌려준다.
usize PrintIssues(RetargetAssetScene& scene) noexcept;

} // namespace rocks::exchange_retarget_test
