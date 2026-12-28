#include "ExchangePoseRetargetTestSupport.h"

#include <TestSupport/Test.h>
#include <stdio.h>

// UE op의 모든 칸이 어느 step의 어느 칸이 되는지 본다(Docs/Design/UnrealExchange 26.7절). 표 하나를
// op의 설정과 오버라이드 묶음에 차례로 넣는다. 두 결과가 같은 칸의 같은 값이어야 한다.
using namespace rocks;
using namespace rocks::exchange_retarget_test;
namespace exchange_pose_retarget_field_tests_file {

namespace {

constexpr usize PathBytes = 160;
constexpr usize ChangeBytes = 1024;
constexpr usize PartCount = 4;

// UE의 칸 하나를 바꾼 값과, 그 값이 들어갈 Rocks의 자리다.
struct FieldCase {
    Op op;
    // Settings에서 시작하는 경로다. 줄의 번호도 .으로 잇는다.
    StringView path;
    // UE 덤프의 값이다.
    StringView json;
    // 값이 들어가는 step의 사슬의 줄이다. 줄의 칸이 아니면 비어 있다.
    StringView chain;
    StringView field;
    // 빈칸으로 나눈 값이다. 셋이면 .x .y .z, 넷이면 .w까지다.
    StringView expected;
    // 값이 들어가는 step이 op과 다를 때의 이름이다.
    StringView step = {};
};

constexpr FieldCase Cases[] = {
    // 모든 op에 있는 칸이다.
    {Pelvis, "bEnabled", "false", "", "isEnabled", "false"},
    {Pelvis, "LODThreshold", "2", "", "lodLimit", "2"},
    {Floor, "bEnabled", "false", "", "isEnabled", "false"},
    {Copy, "bCopyBasePose", "false", "", "isEnabled", "false"},

    {Pelvis, "SourcePelvisBone", R"({"BoneName": "spine_0"})", "", "settings.sourceBone",
     "spine_0"},
    {Pelvis, "TargetPelvisBone", R"({"BoneName": "spine_1"})", "", "settings.targetBone",
     "spine_1"},
    {Pelvis, "BlendToAbsoluteOffset", R"({"X": 0.5, "Y": 2, "Z": 3})", "",
     "settings.blendToAbsolute", "0.5 2 3"},
    {Pelvis, "FloorConstraintWeight", "0.25", "", "settings.floorConstraintWeight", "0.25"},
    {Pelvis, "SourceCrotchOffset", "3", "", "settings.sourceCrotchOffset", "3"},
    {Pelvis, "TargetCrotchOffset", "-4", "", "settings.targetCrotchOffset", "-4"},
    {Pelvis, "bUseGroundFalloff", "true", "", "settings.usesGroundFalloff", "true"},
    {Pelvis, "GroundFalloffHeightPercent", "0.5", "", "settings.groundFalloffPercent", "0.5"},
    {Pelvis, "RotationAlpha", "0.75", "", "settings.rotationAlpha", "0.75"},
    {Pelvis, "RotationOffsetLocal", R"({"Pitch": 0, "Yaw": 90, "Roll": 0})", "",
     "settings.localRotationOffset", "0 0 0.7071067812 0.7071067812"},
    {Pelvis, "RotationOffsetGlobal", R"({"Pitch": 0, "Yaw": -90, "Roll": 0})", "",
     "settings.globalRotationOffset", "0 0 -0.7071067812 0.7071067812"},
    {Pelvis, "TranslationAlpha", "0.6", "", "settings.translationAlpha", "0.6"},
    {Pelvis, "TranslationOffsetLocal", R"({"X": 1, "Y": 2, "Z": 3})", "", "settings.localOffset",
     "1 2 3"},
    {Pelvis, "TranslationOffsetGlobal", R"({"X": 4, "Y": 5, "Z": 6})", "", "settings.globalOffset",
     "4 5 6"},
    {Pelvis, "BlendToSourceTranslation", "0.4", "", "settings.blendToSource", "0.4"},
    {Pelvis, "BlendToSourceTranslationWeights", R"({"X": 0.1, "Y": 0.2, "Z": 0.3})", "",
     "settings.blendToSourceWeights", "0.1 0.2 0.3"},
    {Pelvis, "ScaleHorizontal", "1.5", "", "settings.scaleHorizontal", "1.5"},
    {Pelvis, "ScaleVertical", "0.9", "", "settings.scaleVertical", "0.9"},
    {Pelvis, "AffectIKHorizontal", "0.3", "", "settings.affectIkHorizontal", "0.3"},
    {Pelvis, "AffectIKVertical", "0.7", "", "settings.affectIkVertical", "0.7"},

    {Chains, "ChainsToRetarget.1.EnableFK", "false", "leg_l", "isEnabled", "false"},
    {Chains, "ChainsToRetarget.1.RotationMode", R"("OneToOne")", "leg_l", "rotationMode",
     "OneToOne"},
    {Chains, "ChainsToRetarget.1.RotationMode", R"("OneToOneReversed")", "leg_l", "rotationMode",
     "OneToOneReversed"},
    {Chains, "ChainsToRetarget.1.RotationMode", R"("MatchChain")", "leg_l", "rotationMode",
     "MatchChain"},
    {Chains, "ChainsToRetarget.1.RotationMode", R"("MatchScaledChain")", "leg_l", "rotationMode",
     "MatchScaledChain"},
    {Chains, "ChainsToRetarget.1.RotationMode", R"("CopyLocal")", "leg_l", "rotationMode",
     "CopyLocal"},
    {Chains, "ChainsToRetarget.1.RotationMode", R"("None")", "leg_l", "rotationMode", "None"},
    {Chains, "ChainsToRetarget.1.RotationMode", R"("Interpolated")", "leg_l", "rotationMode",
     "Interpolated"},
    {Chains, "ChainsToRetarget.1.RotationAlpha", "0.5", "leg_l", "rotationAlpha", "0.5"},
    {Chains, "ChainsToRetarget.1.TranslationMode", R"("GloballyScaled")", "leg_l",
     "translationMode", "GloballyScaled"},
    {Chains, "ChainsToRetarget.1.TranslationMode", R"("Absolute")", "leg_l", "translationMode",
     "Absolute"},
    {Chains, "ChainsToRetarget.1.TranslationMode", R"("StretchBoneLengthUniformly")", "leg_l",
     "translationMode", "StretchUniformly"},
    {Chains, "ChainsToRetarget.1.TranslationMode", R"("StretchBoneLengthNonUniformly")", "leg_l",
     "translationMode", "StretchNonUniformly"},
    {Chains, "ChainsToRetarget.1.TranslationMode", R"("OrientAndScale")", "leg_l",
     "translationMode", "OrientAndScale"},
    {Chains, "ChainsToRetarget.1.TranslationMode", R"("None")", "leg_l", "translationMode", "None"},
    {Chains, "ChainsToRetarget.0.TranslationAlpha", "0.4", "spine", "translationAlpha", "0.4"},

    {Ik, "Chains.1.bEnableIK", "false", "leg_l", "isEnabled", "false"},
    {Ik, "Chains.1.ChainPositionAlpha", "0.1", "leg_l", "positionAlpha", "0.1"},
    {Ik, "Chains.1.ChainRotationAlpha", "0.2", "leg_l", "rotationAlpha", "0.2"},
    {Ik, "Chains.1.bOverrideGoalAlpha", "true", "leg_l", "overridesGoalAlpha", "true"},
    {Ik, "Chains.1.FinalPositionAlpha", "0.3", "leg_l", "goalPositionAlpha", "0.3"},
    {Ik, "Chains.1.FinalRotationAlpha", "0.4", "leg_l", "goalRotationAlpha", "0.4"},

    {Goals, "ChainsToRetarget.1.EnableIK", "false", "leg_l", "isEnabled", "false", "IK"},
    {Goals, "ChainsToRetarget.1.BlendToSource", "0.5", "leg_l", "blendToSource", "0.5"},
    {Goals, "ChainsToRetarget.1.BlendToSourceTranslation", "0.6", "leg_l",
     "blendToSourceTranslation", "0.6"},
    {Goals, "ChainsToRetarget.1.BlendToSourceRotation", "0.7", "leg_l", "blendToSourceRotation",
     "0.7"},
    {Goals, "ChainsToRetarget.1.BlendToSourceWeights", R"({"X": 0.1, "Y": 0.2, "Z": 0.3})", "leg_l",
     "blendToSourceWeights", "0.1 0.2 0.3"},
    {Goals, "ChainsToRetarget.1.ApplyPelvisOffsetToSourceGoals", "true", "leg_l",
     "appliesPelvisOffset", "true"},
    {Goals, "ChainsToRetarget.1.StaticOffset", R"({"X": 1, "Y": 2, "Z": 3})", "leg_l", "offset",
     "1 2 3"},
    {Goals, "ChainsToRetarget.1.StaticLocalOffset", R"({"X": 4, "Y": 5, "Z": 6})", "leg_l",
     "localOffset", "4 5 6"},
    {Goals, "ChainsToRetarget.1.StaticRotationOffset", R"({"Pitch": 0, "Yaw": 90, "Roll": 0})",
     "leg_l", "rotationOffset", "0 0 0.7071067812 0.7071067812"},
    {Goals, "ChainsToRetarget.1.ScaleVertical", "1.25", "leg_l", "scaleVertical", "1.25"},
    {Goals, "ChainsToRetarget.1.Extension", "0.8", "leg_l", "extension", "0.8"},

    {Blend, "Alpha", "0.5", "", "settings.alpha", "0.5"},
    {Blend, "Chains.1.BlendToSource", "0.5", "leg_l", "blendToSource", "0.5"},
    {Blend, "Chains.1.TranslationAlpha", "0.6", "leg_l", "translationAlpha", "0.6"},
    {Blend, "Chains.1.RotationAlpha", "0.7", "leg_l", "rotationAlpha", "0.7"},
    {Blend, "Chains.1.TranslationPerAxisAlpha", R"({"X": 0.1, "Y": 0.2, "Z": 0.3})", "leg_l",
     "translationWeights", "0.1 0.2 0.3"},
    {Blend, "Chains.1.ApplyPelvisOffset", "0.8", "leg_l", "pelvisOffsetAlpha", "0.8"},

    {Offset, "Alpha", "0.1", "", "settings.alpha", "0.1"},
    {Offset, "TranslationAlpha", "0.2", "", "settings.translationAlpha", "0.2"},
    {Offset, "RotationAlpha", "0.3", "", "settings.rotationAlpha", "0.3"},
    {Offset, "Chains.1.Alpha", "0.4", "leg_l", "alpha", "0.4"},
    {Offset, "Chains.1.GlobalTranslationOffset", R"({"X": 1, "Y": 2, "Z": 3})", "leg_l",
     "globalOffset", "1 2 3"},
    {Offset, "Chains.1.LocalTranslationOffset", R"({"X": 4, "Y": 5, "Z": 6})", "leg_l",
     "localOffset", "4 5 6"},
    {Offset, "Chains.1.GlobalRotationOffset", R"({"Pitch": 0, "Yaw": 90, "Roll": 0})", "leg_l",
     "globalRotationOffset", "0 0 0.7071067812 0.7071067812"},
    {Offset, "Chains.1.LocalRotationOffset", R"({"Pitch": 0, "Yaw": -90, "Roll": 0})", "leg_l",
     "localRotationOffset", "0 0 -0.7071067812 0.7071067812"},

    {Scale, "Alpha", "0.5", "", "settings.alpha", "0.5"},
    {Scale, "Chains.1.ScaleVertical", "1.1", "leg_l", "scaleVertical", "1.1"},
    {Scale, "Chains.1.ScaleHorizontal", "1.2", "leg_l", "scaleHorizontal", "1.2"},
    {Scale, "Chains.1.ScaleAlongChain", "1.3", "leg_l", "scaleAlongChain", "1.3"},

    {Weapon, "LeftWeaponBone", R"({"BoneName": "head"})", "", "settings.leftWeaponBone", "head"},
    {Weapon, "RightWeaponBone", R"({"BoneName": "head"})", "", "settings.rightWeaponBone", "head"},
    {Weapon, "LeftHandAttachBone", R"({"BoneName": "head"})", "", "settings.leftHandAttachBone",
     "head"},
    {Weapon, "RightHandAttachBone", R"({"BoneName": "head"})", "", "settings.rightHandAttachBone",
     "head"},
    {Weapon, "LeftHandBone", R"({"BoneName": "head"})", "", "settings.leftHandBone", "head"},
    {Weapon, "RightHandBone", R"({"BoneName": "head"})", "", "settings.rightHandBone", "head"},
    {Weapon, "IKHandLeftBone", R"({"BoneName": "head"})", "", "settings.leftIkHandBone", "head"},
    {Weapon, "IKHandRightBone", R"({"BoneName": "head"})", "", "settings.rightIkHandBone", "head"},
    {Weapon, "IKHandGun", R"({"BoneName": "head"})", "", "settings.ikHandGunBone", "head"},
    {Weapon, "Alpha", "0.1", "", "settings.alpha", "0.1"},
    {Weapon, "bEnableWeaponScale", "false", "", "settings.scalesWeapon", "false"},
    {Weapon, "WeaponScale", "1.5", "", "settings.weaponScale", "1.5"},
    {Weapon, "bSnapIKHandGun", "false", "", "settings.snapsIkHandGun", "false"},
    {Weapon, "LeftRightHandIKAlpha", "0.2", "", "settings.gunHandAlpha", "0.2"},
    {Weapon, "LeftHandIKAlpha", "0.3", "", "settings.leftHandAlpha", "0.3"},
    {Weapon, "RightHandIKAlpha", "0.4", "", "settings.rightHandAlpha", "0.4"},
    {Weapon, "bSuppressMissingBoneWarnings", "true", "", "settings.reportsMissingBones", "false"},

    {Stride, "Alpha", "0.5", "", "settings.alpha", "0.5"},
    {Stride, "DirectionSource", R"("Chain")", "", "settings.directionSource", "Chain"},
    {Stride, "DirectionSource", R"("RootBone")", "", "settings.directionSource", "RootBone"},
    {Stride, "DirectionSource", R"("Goals")", "", "settings.directionSource", "Goals"},
    {Stride, "ForwardDirection", R"("X")", "", "settings.forwardAxis", "PositiveX"},
    {Stride, "ForwardDirection", R"("Y")", "", "settings.forwardAxis", "PositiveY"},
    {Stride, "ForwardDirection", R"("NegX")", "", "settings.forwardAxis", "NegativeX"},
    {Stride, "ForwardDirection", R"("NegY")", "", "settings.forwardAxis", "NegativeY"},
    {Stride, "DirectionChain", R"("head")", "", "settings.directionChain", "head"},
    {Stride, "WarpForwards", "1.1", "", "settings.warpForwards", "1.1"},
    {Stride, "SidewaysOffset", "-3", "", "settings.sidewaysOffset", "-3"},
    {Stride, "WarpSplay", "1.2", "", "settings.warpSplay", "1.2"},
    {Stride, "ChainSettings.1.EnableStrideWarping", "false", "leg_l", "isEnabled", "false"},
    {Stride, "ChainSettings.1.Alpha", "0.6", "leg_l", "alpha", "0.6"},

    {Plant, "Alpha", "0.5", "", "settings.alpha", "0.5"},
    {Plant, "SpeedThreshold", "20", "", "settings.speedThreshold", "20"},
    {Plant, "BlendMethod", R"("MoveTowards")", "", "settings.blendMethod", "MoveTowards"},
    {Plant, "BlendMethod", R"("Spring")", "", "settings.blendMethod", "Spring"},
    {Plant, "MaxBlendSpeed", "800", "", "settings.maxBlendSpeed", "800"},
    {Plant, "TimeToMaxSpeed", "0.25", "", "settings.timeToMaxSpeedMs", "250"},
    {Plant, "ArrivalSpeedGain", "9", "", "settings.arrivalSpeedGain", "9"},
    {Plant, "SpringStrength", "4", "", "settings.springStrength", "4"},
    {Plant, "ChainsToSpeedPlant.1.Alpha", "0.6", "leg_l", "alpha", "0.6"},
    {Plant, "ChainsToSpeedPlant.1.SpeedCurveName", R"("FootSpeed")", "leg_l", "speedCurve",
     "FootSpeed"},

    {Floor, "Alpha", "0.5", "", "settings.alpha", "0.5"},
    {Floor, "HeightFalloffOffset", "9", "", "settings.heightFalloffOffset", "9"},
    {Floor, "HeightFalloffDistance", "21", "", "settings.heightFalloffDistance", "21"},
    {Floor, "ChainsToAffect.1.EnableFloorConstraint", "false", "leg_l", "isEnabled", "false"},
    {Floor, "ChainsToAffect.1.Alpha", "0.6", "leg_l", "alpha", "0.6"},
    {Floor, "ChainsToAffect.1.MaintainHeightOffset", "0.7", "leg_l", "maintainHeightOffset", "0.7"},
    {Floor, "ChainsToAffect.1.bUseFoot", "true", "leg_l", "usesFoot", "true"},
    {Floor, "ChainsToAffect.0.bUseFoot", "false", "leg_r", "usesFoot", "false"},
    {Floor, "ChainsToAffect.1.bUseToes", "false", "leg_l", "usesFoot", "false"},
    {Floor, "ChainsToAffect.1.bUseToes", "false", "leg_l", "toeAlpha", "0"},
    {Floor, "ChainsToAffect.0.bUseToes", "true", "leg_r", "toeAlpha", "1"},
    {Floor, "ChainsToAffect.1.Foot.MedialOffset", "1", "leg_l", "foot.medial", "1"},
    {Floor, "ChainsToAffect.1.Foot.LateralOffset", "2", "leg_l", "foot.lateral", "2"},
    {Floor, "ChainsToAffect.1.Foot.HeelOffset", "3", "leg_l", "foot.heel", "3"},
    {Floor, "ChainsToAffect.1.Foot.ToeOffset", "4", "leg_l", "foot.toe", "4"},
    {Floor, "ChainsToAffect.1.Foot.VerticalOffset", "-5", "leg_l", "foot.vertical", "-5"},
    {Floor, "ChainsToAffect.1.Toes.Alpha", "0.5", "leg_l", "toeAlpha", "0.5"},
    {Floor, "ChainsToAffect.1.Toes.Responsiveness", "0.1", "leg_l", "toeResponsiveness", "0.1"},
    {Floor, "ChainsToAffect.1.Toes.CutoffFrequency", "7", "leg_l", "toeCutoffFrequency", "7"},
    {Floor, "ChainsToAffect.1.Toes.VelocityCutoffFrequency", "2", "leg_l",
     "toeVelocityCutoffFrequency", "2"},
    {Floor, "ChainsToAffect.1.Toes.AllToes.1.ToeBone", R"({"BoneName": "calf_l"})", "",
     "settings.toes[2].bone", "calf_l"},
    {Floor, "ChainsToAffect.1.Toes.AllToes.0.Length", "5", "", "settings.toes[1].length", "5"},
    {Floor, "ChainsToAffect.1.Toes.AllToes.1.YawOffset", "-20", "", "settings.toes[2].yawOffset",
     "-20"},
    {Floor, "ChainsToAffect.0.Toes.AllToes.0.VerticalOffset", "1.5", "",
     "settings.toes[0].vertical", "1.5"},

    {Stretch, "ChainsToStretch.1.bEnabled", "true", "leg_l", "isEnabled", "true"},
    {Stretch, "ChainsToStretch.1.MatchSourceLength", "0.5", "leg_l", "matchSourceLength", "0.5"},
    {Stretch, "ChainsToStretch.1.ScaleChainLength", "1.5", "leg_l", "lengthScale", "1.5"},

    {Pole, "Alpha", "0.5", "", "settings.alpha", "0.5"},
    {Pole, "ChainsToAlign.1.bEnabled", "true", "leg_l", "isEnabled", "true"},
    {Pole, "ChainsToAlign.1.AlignAlpha", "0.6", "leg_l", "alpha", "0.6"},
    {Pole, "ChainsToAlign.1.StaticAngularOffset", "-45", "leg_l", "angleOffset", "-45"},
    {Pole, "ChainsToAlign.1.MaintainOffset", "true", "leg_l", "keepsOffset", "true"},

    {Pin, "SkeletonToCopyFrom", R"("Source")", "", "settings.fromSide", "Source"},
    {Pin, "SkeletonToCopyFrom", R"("Target")", "", "settings.fromSide", "Target"},
    {Pin, "bCopyTranslation", "false", "", "settings.copiesTranslation", "false"},
    {Pin, "TranslationMode", R"("CopyGlobalPosition")", "", "settings.translationMode", "Position"},
    {Pin, "TranslationMode", R"("CopyGlobalPositionAndMaintainOffset")", "",
     "settings.translationMode", "PositionWithOffset"},
    {Pin, "TranslationMode", R"("CopyLocalPosition")", "", "settings.translationMode",
     "BoneVector"},
    {Pin, "TranslationMode", R"("CopyLocalPositionRelativeOffset")", "", "settings.translationMode",
     "BoneVectorAddLength"},
    {Pin, "TranslationMode", R"("CopyLocalPositionRelativeScaled")", "", "settings.translationMode",
     "BoneVectorScaleLength"},
    {Pin, "bCopyRotation", "false", "", "settings.copiesRotation", "false"},
    {Pin, "RotationMode", R"("MaintainOffsetFromBoneToCopyFrom")", "", "settings.rotationMode",
     "RotationWithOffset"},
    {Pin, "RotationMode", R"("CopyGlobalRotation")", "", "settings.rotationMode", "Rotation"},
    {Pin, "bCopyScale", "false", "", "settings.copiesScale", "false"},
    {Pin, "bPropagateToChildren", "true", "", "settings.movesChildren", "true"},
    {Pin, "BonesToPin.1.BoneToCopyFrom", R"({"BoneName": "foot_l"})", "", "settings.pins[1].from",
     "foot_l"},
    {Pin, "BonesToPin.1.BoneToCopyTo", R"({"BoneName": "foot_r"})", "", "settings.pins[1].to",
     "foot_r"},

    {Copy, "CopyFromStart", R"({"BoneName": "spine_0"})", "", "settings.startBone", "spine_0"},
    {Copy, "BonesToExclude.1.BoneName", R"("hand_r")", "", "settings.excludedBones[1]", "hand_r"},

    {Filter, "Alpha", "0.5", "", "settings.alpha", "0.5"},
    {Filter, "FilterSettings.Responsiveness", "0.6", "", "settings.responsiveness", "0.6"},
    {Filter, "FilterSettings.CutoffFrequency", "2", "", "settings.cutoffFrequency", "2"},
    {Filter, "FilterSettings.VelocityCutoffFrequency", "21", "", "settings.velocityCutoffFrequency",
     "21"},
    {Filter, "BonesToFilter.1.TargetBone", R"({"BoneName": "hand_r"})", "", "settings.bones[1]",
     "hand_r"},

    {Additive, "PoseToApply", R"("Lean")", "", "settings.pose", "Lean"},
    {Additive, "Alpha", "0.5", "", "settings.alpha", "0.5"},

    {Root, "SourceRoot", R"({"BoneName": "pelvis"})", "", "settings.sourceRoot", "pelvis"},
    {Root, "TargetRoot", R"({"BoneName": "pelvis"})", "", "settings.targetRoot", "pelvis"},
    {Root, "TargetPelvis", R"({"BoneName": "spine_0"})", "", "settings.targetPelvis", "spine_0"},
    {Root, "RootMotionSource", R"("GenerateFromTargetPelvis")", "", "settings.motion",
     "FollowTargetPelvis"},
    {Root, "RootMotionSource", R"("CopyFromSourceRoot")", "", "settings.motion", "CopySourceRoot"},
    {Root, "RootHeightSource", R"("SnapToGround")", "", "settings.height", "Ground"},
    {Root, "RootHeightSource", R"("CopyHeightFromSource")", "", "settings.height", "CopySource"},
    {Root, "bRotateWithPelvis", "true", "", "settings.turnsWithPelvis", "true"},
    {Root, "bMaintainOffsetFromPelvis", "false", "", "settings.keepsPelvisOffset", "false"},
    {Root, "bPropagateToNonRetargetedChildren", "false", "", "settings.movesOtherChildren",
     "false"},
};

// UE의 오버라이드는 FTransform 전체를 값 하나로 둔다. 설정과 오버라이드의 자리가 같지 않아 따로
// 적는다.
struct TransformCase {
    Op op;
    StringView path;
    StringView rotation;
    StringView translation;
    StringView scale;
};

constexpr TransformCase Transforms[] = {
    {Pin, "GlobalOffset", "settings.globalRotationOffset", "settings.globalOffset", ""},
    {Pin, "LocalOffset", "settings.localRotationOffset", "settings.localOffset",
     "settings.scaleOffset"},
    {Root, "GlobalOffset", "settings.globalRotationOffset", "settings.globalOffset", ""},
};
constexpr StringView TransformJson =
    R"({"Rotation": {"X": 0, "Y": 0.6, "Z": 0, "W": 0.8}, "Translation": {"X": 1, "Y": 2, "Z": 3},
        "Scale3D": {"X": 1, "Y": 1, "Z": 1}})";
constexpr StringView ScaledJson =
    R"({"Rotation": {"X": 0, "Y": 0.6, "Z": 0, "W": 0.8}, "Translation": {"X": 1, "Y": 2, "Z": 3},
        "Scale3D": {"X": 4, "Y": 5, "Z": 6}})";

bool IsDigits(StringView text) noexcept {
    for (const char character : text) {
        if (character < '0' || character > '9') {
            return false;
        }
    }

    return !text.IsEmpty();
}

// path를 오버라이드의 마디로 적는다: [{"name": "Chains", "index": 1}, {"name": "Alpha"}].
void AppendPath(StringView path, StringBuilderBase& out) noexcept {
    out.Append("[");
    bool isFirst = true;
    bool isOpen = false;
    while (!path.IsEmpty()) {
        const usize dot = path.Find(".");
        const usize count = dot == StringView::NotFound ? path.ByteCount() : dot;
        const StringView part = path.SliceBytes(0, count);
        path = dot == StringView::NotFound
                   ? StringView()
                   : path.SliceBytes(count + 1, path.ByteCount() - count - 1);
        if (IsDigits(part)) {
            out.AppendFormat(", \"index\": {}", part);
            continue;
        }

        out.Append(isOpen ? "}" : "");
        out.AppendFormat("{}{{\"name\": \"{}\"", isFirst ? StringView("") : StringView(", "), part);
        isFirst = false;
        isOpen = true;
    }

    out.Append(isOpen ? "}]" : "]");
}

// op의 칸 path를 json으로 바꾸는 오버라이드 묶음이다.
void AppendSet(Op op, StringView path, StringView json, StringBuilderBase& out) noexcept {
    out.AppendFormat("[{{\"Name\": \"Set\", \"ops\": [{{\"op\": \"{}\", \"changes\": [{{\"path\": ",
                     OpNames[op]);
    AppendPath(path, out);
    out.AppendFormat(", \"value\": {}}}]}}]}}]", json);
}

struct Part {
    StringView suffix;
    StringView text;
};

// "1 2 3" → {".x", "1"}, {".y", "2"}, {".z", "3"}. 하나면 suffix가 비어 있다.
usize Split(StringView expected, Part (&parts)[PartCount]) noexcept {
    constexpr StringView Suffixes[] = {".x", ".y", ".z", ".w"};
    usize count = 0;
    while (!expected.IsEmpty() && count < PartCount) {
        const usize space = expected.Find(" ");
        const usize size = space == StringView::NotFound ? expected.ByteCount() : space;
        parts[count] = {Suffixes[count], expected.SliceBytes(0, size)};
        ++count;
        expected = space == StringView::NotFound
                       ? StringView()
                       : expected.SliceBytes(size + 1, expected.ByteCount() - size - 1);
    }

    if (count == 1) {
        parts[0].suffix = StringView();
    }

    return count;
}

void PrintCase(Op op, StringView path, StringView json, StringView reason) noexcept {
    printf("    %.*s.%.*s = %.*s: %.*s\n", static_cast<int>(OpNames[op].ByteCount()),
           OpNames[op].Data(), static_cast<int>(path.ByteCount()), path.Data(),
           static_cast<int>(json.ByteCount()), json.Data(), static_cast<int>(reason.ByteCount()),
           reason.Data());
}

// step의 칸 field가 expected다.
bool HasValue(RetargetAssetScene& scene, StringView step, StringView chain, StringView field,
              StringView expected) noexcept {
    const ObjectHandle object = FindStep(scene, step);
    Part parts[PartCount];
    const usize count = Split(expected, parts);
    bool isSame = object != ObjectHandle{};
    for (usize index = 0; isSame && index < count; ++index) {
        String path = RowPath(scene, object, chain, field);
        isSame = path.TryAppend(parts[index].suffix) &&
                 SameText(FieldText(scene, object, path.View()).View(), parts[index].text);
    }

    return isSame;
}

// 프로필에 step의 칸 field를 expected로 바꾸는 줄이 있다. 줄이 count개다.
bool HasOverride(RetargetAssetScene& scene, const RetargetProfile& profile, StringView step,
                 StringView chain, StringView field, StringView expected, usize& count) noexcept {
    Part parts[PartCount];
    count = Split(expected, parts);
    const Name stepName = scene.Intern(step);
    const Name chainName = chain.IsEmpty() ? Name{} : scene.Intern(chain);
    for (usize index = 0; index < count; ++index) {
        String path(scene.env.allocator);
        if (!path.TryAssign(field) || !path.TryAppend(parts[index].suffix)) {
            return false;
        }

        bool found = false;
        for (const RetargetOverride& change : profile.overrides) {
            found = found || (change.step == stepName && change.chain == chainName &&
                              change.field.View() == path.View() &&
                              SameText(change.value.View(), parts[index].text) &&
                              change.curve == Name{} && change.gameValue == Name{});
        }

        if (!found) {
            return false;
        }
    }

    return true;
}

void PrintOverrides(RetargetAssetScene& scene, const RetargetProfile& profile) noexcept {
    for (const RetargetOverride& change : profile.overrides) {
        auto step = scene.body.names.Acquire(change.step);
        auto chain = scene.body.names.Acquire(change.chain);
        if (step && chain) {
            printf("      %s/%s %s = %s\n", step.Value().View().Data(), chain.Value().View().Data(),
                   change.field.CStr(), change.value.CStr());
        }
    }
}

} // namespace

// op의 설정이 에셋의 step에 들어가고, 쓴 에셋에 잘못이 없다.
TEST(UnrealExchangePoseRetargetFields_Settings) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    for (const FieldCase& item : Cases) {
        StringBuilder<PathBytes> path(scene.env.allocator);
        path.AppendFormat("data.ops.{}.properties.Settings.{}", static_cast<uint32>(item.op),
                          item.path);
        Attempt attempt(scene, scene.env.allocator, JsonEdit{path.View(), item.json});
        const StringView step = item.step.IsEmpty() ? OpNames[item.op] : item.step;
        const bool isRight = attempt.Clean() && attempt.WriteTo(scene) &&
                             HasValue(scene, step, item.chain, item.field, item.expected);
        CHECK(isRight);
        if (!isRight) {
            attempt.Print(item.path);
            PrintCase(item.op, item.path, item.json, "the setting is not in the step");
        }

        CHECK(PrintIssues(scene) == 0);
    }

    for (const TransformCase& item : Transforms) {
        StringBuilder<PathBytes> path(scene.env.allocator);
        path.AppendFormat("data.ops.{}.properties.Settings.{}", static_cast<uint32>(item.op),
                          item.path);
        Attempt attempt(scene, scene.env.allocator, JsonEdit{path.View(), TransformJson});
        REQUIRE(attempt.Clean() && attempt.WriteTo(scene));
        CHECK(HasValue(scene, OpNames[item.op], "", item.rotation, "0 0.6 0 0.8"));
        CHECK(HasValue(scene, OpNames[item.op], "", item.translation, "1 2 3"));

        // 크기를 둘 곳이 없는 변환은 1만 받는다.
        Attempt scaled(scene, scene.env.allocator, JsonEdit{path.View(), ScaledJson});
        if (item.scale.IsEmpty()) {
            CHECK(scaled.Warned("Scale3D", ExchangePoseRetargetRow::Ops));
        } else {
            REQUIRE(scaled.Clean() && scaled.WriteTo(scene));
            CHECK(HasValue(scene, OpNames[item.op], "", item.scale, "4 5 6"));
        }
    }
}

// 같은 칸을 오버라이드로 바꾸면 그 칸의 줄이 되고, 리타깃이 그 줄을 모두 쓸 수 있다.
TEST(UnrealExchangePoseRetargetFields_Overrides) {
    RetargetAssetScene scene;
    REQUIRE(scene.ready);
    for (const FieldCase& item : Cases) {
        StringBuilder<ChangeBytes> set(scene.env.allocator);
        AppendSet(item.op, item.path, item.json, set);
        Attempt attempt(scene, scene.env.allocator, JsonEdit{"data.overrideSets", set.View()});
        const StringView step = item.step.IsEmpty() ? OpNames[item.op] : item.step;
        usize lines = 0;
        bool isRight = attempt.Clean() && attempt.retarget.Profiles().Size() == 1 &&
                       HasOverride(scene, attempt.retarget.Profiles()[0], step, item.chain,
                                   item.field, item.expected, lines);
        // 발가락을 켜고 끄면 발판과 발가락의 세기가 함께 바뀐다.
        const usize extra = item.path.EndsWith(".bUseToes") ? 1 : 0;
        isRight = isRight && attempt.retarget.Profiles()[0].overrides.Size() == lines + extra;
        CHECK(isRight);
        if (!isRight) {
            attempt.Print(item.path);
            PrintCase(item.op, item.path, item.json, "the override is wrong");
            if (attempt.retarget.Profiles().Size() == 1) {
                PrintOverrides(scene, attempt.retarget.Profiles()[0]);
            }
        }

        REQUIRE(attempt.WriteTo(scene));
        CHECK(PrintIssues(scene) == 0);
    }

    // UE는 본을 고르는 칸의 안쪽(BoneName)을 바꾼다. 위의 표는 구조 전체를 준다.
    for (const FieldCase& item : Cases) {
        constexpr StringView Prefix = R"({"BoneName": )";
        if (!item.json.StartsWith(Prefix)) {
            continue;
        }

        StringBuilder<PathBytes> path(scene.env.allocator);
        path.AppendFormat("{}.BoneName", item.path);
        StringBuilder<ChangeBytes> set(scene.env.allocator);
        AppendSet(item.op, path.View(),
                  item.json.SliceBytes(Prefix.ByteCount(),
                                       item.json.ByteCount() - Prefix.ByteCount() - 1),
                  set);
        Attempt attempt(scene, scene.env.allocator, JsonEdit{"data.overrideSets", set.View()});
        usize lines = 0;
        CHECK(attempt.Clean() && attempt.retarget.Profiles().Size() == 1 &&
              HasOverride(scene, attempt.retarget.Profiles()[0], OpNames[item.op], item.chain,
                          item.field, item.expected, lines) &&
              attempt.retarget.Profiles()[0].overrides.Size() == lines);
    }

    for (const TransformCase& item : Transforms) {
        StringBuilder<ChangeBytes> set(scene.env.allocator);
        AppendSet(item.op, item.path, TransformJson, set);
        Attempt attempt(scene, scene.env.allocator, JsonEdit{"data.overrideSets", set.View()});
        REQUIRE(attempt.Clean() && attempt.retarget.Profiles().Size() == 1);
        const RetargetProfile& profile = attempt.retarget.Profiles()[0];
        usize lines = 0;
        CHECK(
            HasOverride(scene, profile, OpNames[item.op], "", item.rotation, "0 0.6 0 0.8", lines));
        CHECK(HasOverride(scene, profile, OpNames[item.op], "", item.translation, "1 2 3", lines));
        const bool hasScale = !item.scale.IsEmpty();
        CHECK(profile.overrides.Size() == (hasScale ? 10 : 7) &&
              (!hasScale ||
               HasOverride(scene, profile, OpNames[item.op], "", item.scale, "1 1 1", lines)));
        REQUIRE(attempt.WriteTo(scene));
        CHECK(PrintIssues(scene) == 0);
    }
}

} // namespace exchange_pose_retarget_field_tests_file
