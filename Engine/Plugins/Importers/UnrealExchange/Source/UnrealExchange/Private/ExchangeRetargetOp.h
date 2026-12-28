#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringBuilder.h>
#include <PoseRetarget/PinRotationMode.generated.h>
#include <PoseRetarget/PinTranslationMode.generated.h>
#include <PoseRetarget/PlantBlendMethod.generated.h>
#include <PoseRetarget/RetargetForwardAxis.generated.h>
#include <PoseRetarget/RetargetRotationMode.generated.h>
#include <PoseRetarget/RetargetScalePivot.generated.h>
#include <PoseRetarget/RetargetSide.generated.h>
#include <PoseRetarget/RetargetTranslationMode.generated.h>
#include <PoseRetarget/RootHeightSource.generated.h>
#include <PoseRetarget/RootMotionSource.generated.h>
#include <PoseRetarget/StrideDirectionSource.generated.h>
#include <UnrealExchange/ExchangePoseRetarget.h>

#include "ExchangeFieldReader.h"

// UE 리타깃 op 하나와 그 칸의 목록이다(Docs/Design/UnrealExchange 26.4절). 목록 하나로 op의 설정을
// 읽고, 프로필이 바꾸는 칸이 Rocks의 어느 칸인지도 찾는다(26.5절). UnrealExchange 모듈 안에서만
// 쓴다.
namespace rocks::exchange_detail {

// 앞의 열여덟은 ExchangeRetargetStepKind와 같다. 뒤의 셋은 step이 아니라 에셋의 값이 된다.
enum class ExchangeRetargetOpKind : uint8 {
    Pelvis,
    Chain,
    Ik,
    StretchChain,
    AlignPole,
    PinBone,
    CopySourcePose,
    FilterBone,
    AdditivePose,
    RootMotion,
    ChainGoal,
    BlendToSourceGoal,
    OffsetGoal,
    ScaleGoal,
    WeaponGoal,
    StrideWarpGoal,
    SpeedPlantGoal,
    FloorGoal,
    SourceScale,
    Curves,
    PoseChoice
};

inline constexpr usize ExchangeRetargetOpKindCount = 21;
static_assert(static_cast<usize>(ExchangeRetargetOpKind::SourceScale) ==
                  ExchangeRetargetStepKindCount &&
              static_cast<usize>(ExchangeRetargetOpKind::ChainGoal) ==
                  static_cast<usize>(ExchangeRetargetStepKind::ChainGoal));

struct ExchangeRetargetOpType {
    // UE 구조의 경로다.
    StringView path;
    StringView settingsPath;
    // Settings에서 줄이 여럿인 목록의 키다. 없으면 비어 있다.
    StringView rows;
    // 만드는 객체의 이름이다. step이 아니면 비어 있다.
    StringView name;
};

// ExchangeRetargetOpKind의 차례다.
inline constexpr ExchangeRetargetOpType ExchangeRetargetOpTypes[] = {
    {"/Script/IKRig.IKRetargetPelvisMotionOp", "/Script/IKRig.IKRetargetPelvisMotionOpSettings", "",
     "Pelvis"},
    {"/Script/IKRig.IKRetargetFKChainsOp", "/Script/IKRig.IKRetargetFKChainsOpSettings",
     "ChainsToRetarget", "Chains"},
    {"/Script/IKRig.IKRetargetRunIKRigOp", "/Script/IKRig.IKRetargetRunIKRigOpSettings", "Chains",
     "Ik"},
    {"/Script/IKRig.IKRetargetStretchChainOp", "/Script/IKRig.IKRetargetStretchChainOpSettings",
     "ChainsToStretch", "StretchChains"},
    {"/Script/IKRig.IKRetargetAlignPoleVectorOp",
     "/Script/IKRig.IKRetargetAlignPoleVectorOpSettings", "ChainsToAlign", "AlignPoles"},
    {"/Script/IKRig.IKRetargetPinBoneOp", "/Script/IKRig.IKRetargetPinBoneOpSettings", "BonesToPin",
     "PinBones"},
    {"/Script/IKRig.IKRetargetCopyBasePoseOp", "/Script/IKRig.IKRetargetCopyBasePoseOpSettings",
     "BonesToExclude", "CopySourcePose"},
    {"/Script/IKRig.IKRetargetFilterBoneOp", "/Script/IKRig.IKRetargetFilterBoneOpSettings",
     "BonesToFilter", "FilterBones"},
    {"/Script/IKRig.IKRetargetAdditivePoseOp", "/Script/IKRig.IKRetargetAdditivePoseOpSettings", "",
     "AdditivePose"},
    {"/Script/IKRig.IKRetargetRootMotionOp", "/Script/IKRig.IKRetargetRootMotionOpSettings", "",
     "RootMotion"},
    {"/Script/IKRig.IKRetargetIKChainsOp", "/Script/IKRig.IKRetargetIKChainsOpSettings",
     "ChainsToRetarget", "ChainGoals"},
    {"/Script/IKRig.IKRetargetBlendToSourceOp", "/Script/IKRig.IKRetargetBlendToSourceOpSettings",
     "Chains", "BlendToSource"},
    {"/Script/IKRig.IKRetargetOffsetGoalsOp", "/Script/IKRig.IKRetargetOffsetGoalsOpSettings",
     "Chains", "OffsetGoals"},
    {"/Script/IKRig.IKRetargetScaleGoalsOp", "/Script/IKRig.IKRetargetScaleGoalsOpSettings",
     "Chains", "ScaleGoals"},
    {"/Script/IKRig.IKRetargetWeaponGoalOp", "/Script/IKRig.IKRetargetWeaponGoalsOpSettings", "",
     "WeaponGoals"},
    {"/Script/IKRig.IKRetargetStrideWarpingOp", "/Script/IKRig.IKRetargetStrideWarpingOpSettings",
     "ChainSettings", "StrideWarp"},
    {"/Script/IKRig.IKRetargetSpeedPlantingOp", "/Script/IKRig.IKRetargetSpeedPlantingOpSettings",
     "ChainsToSpeedPlant", "SpeedPlant"},
    {"/Script/IKRig.IKRetargetFloorConstraintOp",
     "/Script/IKRig.IKRetargetFloorConstraintOpSettings", "ChainsToAffect", "Floor"},
    {"/Script/IKRig.IKRetargetScaleSourceOp", "/Script/IKRig.IKRetargetScaleSourceOpSettings", "",
     ""},
    {"/Script/IKRig.IKRetargetCurveRemapOp", "/Script/IKRig.IKRetargetCurveRemapOpSettings",
     "CurvesToRemap", ""},
    {"/Script/IKRig.IKRetargetPoseOp", "/Script/IKRig.IKRetargetPoseOpSettings", "", ""},
};
static_assert(sizeof(ExchangeRetargetOpTypes) / sizeof(ExchangeRetargetOpTypes[0]) ==
                  ExchangeRetargetOpKindCount,
              "the op types must list every ExchangeRetargetOpKind value in order");

// UE의 칸 둘 이상이 정하는 Rocks 칸의 경로다. ExchangeField::Path에 적는다.
// isEnabled = bEnabled && bCopyBasePose
inline constexpr StringView RetargetEnabledPath = "*enabled";
// IK step의 줄의 isEnabled = bEnableIK && 목표 op의 EnableIK
inline constexpr StringView RetargetIkEnabledPath = "*ik";
// UE는 IK op이 덮지 않고 목표 op(IKChainsOp)도 맡지 않은 사슬을 rig의 목표가 가진 세기로 푼다.
// Rocks는 그 세기를 IK step의 줄에 적는다.
inline constexpr StringView RetargetGoalAlphaPath = "*goalAlpha";
// usesFoot = bUseFoot || bUseToes, toeAlpha = bUseToes ? Toes.Alpha : 0
inline constexpr StringView RetargetFloorUsePath = "*floor";
inline constexpr StringView RetargetToeAlphaPath = "*toeAlpha";

// IK op의 줄이 갖는 UE의 값이다.
struct ExchangeRetargetGoalAlpha {
    bool isOverridden = false;
    float position = 1.0f;
    float rotation = 1.0f;
    // rig의 목표가 가진 세기다.
    float rigPosition = 1.0f;
    float rigRotation = 1.0f;

    bool HasRigAlpha() const noexcept {
        return rigPosition != 1.0f || rigRotation != 1.0f;
    }

    // 덮지 않아 rig의 세기로 풀면 참이다. 이때 position과 rotation은 쓰이지 않는다.
    bool UsesRig() const noexcept {
        return !isOverridden && HasRigAlpha();
    }

    float Position() const noexcept {
        return UsesRig() ? rigPosition : position;
    }

    float Rotation() const noexcept {
        return UsesRig() ? rigRotation : rotation;
    }
};

// 바닥 op의 줄이 갖는 UE의 값이다.
struct ExchangeRetargetFloorUse {
    bool usesFoot = false;
    bool usesToes = false;
    float toeAlpha = 1.0f;
    // floorGoal.toes에서 이 줄의 발가락이다.
    usize firstToe = 0;
    usize toeCount = 0;
};

// IK op의 rig에서 chain의 목표가 가진 세기다.
struct ExchangeRetargetRigGoal {
    Name chain;
    float position = 1.0f;
    float rotation = 1.0f;
};

struct ExchangeRetargetOp {
    explicit ExchangeRetargetOp(Allocator& allocator) noexcept
        : step(allocator), goalsEnabled(allocator), ikEnabled(allocator), goalAlphas(allocator),
          rigGoals(allocator), floorUses(allocator), curveMaps(allocator), chainMap(allocator) {
    }

    ExchangeRetargetOpKind kind = ExchangeRetargetOpKind::Pelvis;
    // 이름과 설정이다. isEnabled처럼 여러 칸이 정하는 값은 Finish가 채운다.
    ExchangeRetargetStep step;
    Name parentName;
    // 뺀 op이다. 프로필도 이 op을 바꾸지 못한다.
    bool isDropped = false;
    // rig가 없어 돌지 못하는 IK op이다. 프로필도 켜지 못한다.
    bool isBlocked = false;
    bool isUeEnabled = true;
    bool copiesBasePose = true;
    // 목표 op의 EnableIK와 IK op의 bEnableIK다. 줄의 차례다.
    Array<bool> goalsEnabled;
    Array<bool> ikEnabled;
    Array<ExchangeRetargetGoalAlpha> goalAlphas;
    // 세기가 1이 아닌 것만 있다.
    Array<ExchangeRetargetRigGoal> rigGoals;
    Array<ExchangeRetargetFloorUse> floorUses;

    RetargetSourceScale sourceScale;
    bool copiesCurves = true;
    bool mapsCurves = true;
    Array<RetargetCurveMap> curveMaps;

    bool overridesSourcePose = false;
    Name sourcePose;
    bool overridesTargetPose = false;
    Name targetPose;

    // 이 op의 사슬의 짝이다. 짝이 없는 사슬은 원본이 빈 이름이다.
    Array<RetargetChainMap> chainMap;

    // 줄마다의 목록이 대상 사슬의 이름을 가졌으면 참이다.
    bool HasChainRows() const noexcept;
    // UE의 rows 목록의 길이다.
    usize RowCount() const noexcept;
    // 기본값인 줄 하나를 더한다.
    Result<void> AddRow() noexcept;
    // row의 대상 사슬이다. 사슬마다의 줄이 아니면 비어 있다.
    Name RowChain(usize row) const noexcept;
    void SetRowChain(usize row, Name chain) noexcept;
    // chain의 줄이다. 없으면 NumericLimits<usize>::Max()다.
    usize FindRow(Name chain) const noexcept;
    // base의 값을 바꾸는 데 쓸 op을 만든다. 줄의 수와 사슬, 여러 칸이 함께 정하는 값이 base와
    // 같고 나머지는 기본값이다. 이 op은 비어 있어야 한다.
    Result<void> CopyLayout(const ExchangeRetargetOp& base) noexcept;
    // base에만 있는 사슬마다 아무 일도 하지 않는 줄을 더한다. UE의 프로필은 줄의 목록을 통째로
    // 바꾸므로 빠진 사슬은 op이 다루지 않는다. 멈추는 칸 말고는 base의 값이다.
    Result<void> AddStoppedRows(const ExchangeRetargetOp& base) noexcept;
    // row가 settings에 있는 자리다. 예: "settings.pins[2].", "settings.bones[0]". 사슬마다의
    // 줄이면 비어 있다(줄은 사슬의 이름으로 찾는다).
    Result<void> AppendRowPath(usize row, StringBuilderBase& out) const noexcept;
    // 여러 칸이 정하는 값을 채운다. IK step의 줄은 목표 op까지 읽은 뒤에 정한다.
    void Finish() noexcept;
};

// pairs에서 대상 사슬 target의 원본 사슬이다. 없으면 빈 이름이다.
Name FindRetargetSourceChain(Span<const RetargetChainMap> pairs, Name target) noexcept;

// UE의 ChainMapping을 op.chainMap 뒤에 더한다. mapping이 없으면 아무 일도 하지 않는다. 오류와
// 경고는 reader의 것이다.
Result<void> ReadRetargetChainMap(JsonValue mapping, ExchangeFieldReader& reader,
                                  ExchangeRetargetOp& op) noexcept;

// op의 Settings를 읽는다. 오류와 경고는 reader의 것이다.
Result<void> ReadRetargetOpSettings(JsonValue settings, ExchangeFieldReader& reader,
                                    ExchangeRetargetOp& op) noexcept;

namespace exchange_retarget_op {

// UE 값 이름이다. Rocks 열거의 차례로 적는다.
inline constexpr StringView RotationNames[] = {
    "Interpolated", "OneToOne", "OneToOneReversed", "MatchChain", "MatchScaledChain",
    "CopyLocal",    "None"};
inline constexpr StringView TranslationNames[] = {"None",
                                                  "GloballyScaled",
                                                  "Absolute",
                                                  "StretchBoneLengthUniformly",
                                                  "StretchBoneLengthNonUniformly",
                                                  "OrientAndScale"};
inline constexpr StringView SideNames[] = {"Source", "Target"};
inline constexpr StringView PinTranslationNames[] = {
    "CopyGlobalPosition", "CopyGlobalPositionAndMaintainOffset", "CopyLocalPosition",
    "CopyLocalPositionRelativeOffset", "CopyLocalPositionRelativeScaled"};
inline constexpr StringView PinRotationNames[] = {"CopyGlobalRotation",
                                                  "MaintainOffsetFromBoneToCopyFrom"};
inline constexpr StringView RootMotionNames[] = {"CopyFromSourceRoot", "GenerateFromTargetPelvis"};
inline constexpr StringView RootHeightNames[] = {"CopyHeightFromSource", "SnapToGround"};
inline constexpr StringView DirectionNames[] = {"Goals", "Chain", "RootBone"};
inline constexpr StringView AxisNames[] = {"X", "Y", "NegX", "NegY"};
// 위와 아래로 걷는 캐릭터는 없다.
inline constexpr StringView UnsupportedAxisNames[] = {"Z", "NegZ"};
inline constexpr StringView PlantBlendNames[] = {"Spring", "MoveTowards"};
inline constexpr StringView ScalePivotNames[] = {"ComponentOrigin", "Bone"};
static_assert(static_cast<usize>(RetargetRotationMode::None) == 6 &&
                  static_cast<usize>(RetargetTranslationMode::OrientAndScale) == 5 &&
                  static_cast<usize>(RetargetSide::Target) == 1 &&
                  static_cast<usize>(PinTranslationMode::PositionWithOffset) == 1 &&
                  static_cast<usize>(PinTranslationMode::BoneVectorScaleLength) == 4 &&
                  static_cast<usize>(PinRotationMode::RotationWithOffset) == 1 &&
                  static_cast<usize>(RootMotionSource::FollowTargetPelvis) == 1 &&
                  static_cast<usize>(RootHeightSource::Ground) == 1 &&
                  static_cast<usize>(StrideDirectionSource::RootBone) == 2 &&
                  static_cast<usize>(RetargetForwardAxis::NegativeY) == 3 &&
                  static_cast<usize>(PlantBlendMethod::MoveTowards) == 1 &&
                  static_cast<usize>(RetargetScalePivot::Bone) == 1,
              "the Unreal value names must follow the order of the Rocks values");

} // namespace exchange_retarget_op

// 모든 op의 설정에 있는 칸으로 use(Span<const ExchangeField>)를 부른다. 편집기의 그림 값과 따로
// 읽는 키도 든다.
template <class Function>
Result<void> VisitRetargetSharedFields(ExchangeRetargetOp& op, Function&& use) noexcept {
    using Field = ExchangeField;
    const StringView rows = ExchangeRetargetOpTypes[static_cast<usize>(op.kind)].rows;
    const Field fields[] = {
        Field("bEnabled", op.isUeEnabled).At(RetargetEnabledPath),
        Field("LODThreshold", op.step.lodLimit, AtLeast(-1.0)).At("lodLimit"),
        // 따로 읽는다.
        Field::Ignored(rows.IsEmpty() ? StringView("bDebugDraw") : rows),
        Field::Ignored("IKRigAsset"),
        // 화면에 그리는 값이다.
        Field::Ignored("bDebugDraw"),
        Field::Ignored("DebugDrawSize"),
        Field::Ignored("DebugDrawThickness"),
        Field::Ignored("bDrawChainLines"),
        Field::Ignored("bDrawSingleBoneChains"),
        Field::Ignored("ChainDrawThickness"),
        Field::Ignored("ChainDrawSize"),
        Field::Ignored("bDrawGoals"),
        Field::Ignored("bDrawGoalBoneLocations"),
        Field::Ignored("bDrawFinalGoals"),
        Field::Ignored("bDrawSourceLocations"),
        Field::Ignored("GoalDrawSize"),
        Field::Ignored("GoalDrawThickness"),
    };
    return use(Span<const Field>(fields));
}

// op의 종류에만 있는 설정의 칸이다. 경로는 settings에서 시작한다.
template <class Function>
Result<void> VisitRetargetSettingsFields(ExchangeRetargetOp& op, Function&& use) noexcept {
    using namespace exchange_retarget_op;
    using Field = ExchangeField;
    using Kind = ExchangeRetargetOpKind;
    const auto run = [&](Span<const Field> fields) noexcept -> Result<void> { return use(fields); };
    switch (op.kind) {
    case Kind::Pelvis: {
        PelvisRetargetSettings& pelvis = op.step.pelvis;
        const Field fields[] = {
            Field::Bone("SourcePelvisBone", pelvis.sourceBone).At("sourceBone"),
            Field::Bone("TargetPelvisBone", pelvis.targetBone).At("targetBone"),
            Field("BlendToAbsoluteOffset", pelvis.blendToAbsolute, AtLeast(0.0))
                .At("blendToAbsolute"),
            Field("FloorConstraintWeight", pelvis.floorConstraintWeight, UnitRange)
                .At("floorConstraintWeight"),
            Field("SourceCrotchOffset", pelvis.sourceCrotchOffset).At("sourceCrotchOffset"),
            Field("TargetCrotchOffset", pelvis.targetCrotchOffset).At("targetCrotchOffset"),
            Field("bUseGroundFalloff", pelvis.usesGroundFalloff).At("usesGroundFalloff"),
            Field("GroundFalloffHeightPercent", pelvis.groundFalloffPercent, Between(0.1, 1.0))
                .At("groundFalloffPercent"),
            Field("RotationAlpha", pelvis.rotationAlpha, UnitRange).At("rotationAlpha"),
            Field::Rotator("RotationOffsetLocal", pelvis.localRotationOffset)
                .At("localRotationOffset"),
            Field::Rotator("RotationOffsetGlobal", pelvis.globalRotationOffset)
                .At("globalRotationOffset"),
            Field("TranslationAlpha", pelvis.translationAlpha, UnitRange).At("translationAlpha"),
            Field("TranslationOffsetLocal", pelvis.localOffset).At("localOffset"),
            Field("TranslationOffsetGlobal", pelvis.globalOffset).At("globalOffset"),
            Field("BlendToSourceTranslation", pelvis.blendToSource, UnitRange).At("blendToSource"),
            Field("BlendToSourceTranslationWeights", pelvis.blendToSourceWeights, UnitRange)
                .At("blendToSourceWeights"),
            Field("ScaleHorizontal", pelvis.scaleHorizontal).At("scaleHorizontal"),
            Field("ScaleVertical", pelvis.scaleVertical).At("scaleVertical"),
            Field("AffectIKHorizontal", pelvis.affectIkHorizontal, UnitRange)
                .At("affectIkHorizontal"),
            Field("AffectIKVertical", pelvis.affectIkVertical, UnitRange).At("affectIkVertical"),
        };
        return run(fields);
    }
    case Kind::Chain: {
        // 사슬의 짝은 따로 읽는다.
        const Field fields[] = {Field::Ignored("ChainMapping")};
        return run(fields);
    }
    case Kind::Ik:
    case Kind::StretchChain:
    case Kind::ChainGoal:
        return run({});
    case Kind::AlignPole: {
        const Field fields[] = {
            Field("Alpha", op.step.alignPole.alpha, UnitRange).At("alpha"),
        };
        return run(fields);
    }
    case Kind::PinBone: {
        PinBoneSettings& pin = op.step.pinBone;
        const Field global[] = {
            Field::Quaternion("Rotation", pin.globalRotationOffset).At("globalRotationOffset"),
            Field("Translation", pin.globalOffset).At("globalOffset"),
            // UE는 이 크기를 자리에도 곱한다. Rocks의 크기는 scaleOffset 하나다.
            Field::UnitScale("Scale3D"),
        };
        const Field local[] = {
            Field::Quaternion("Rotation", pin.localRotationOffset).At("localRotationOffset"),
            Field("Translation", pin.localOffset).At("localOffset"),
            Field("Scale3D", pin.scaleOffset).At("scaleOffset"),
        };
        const Field fields[] = {
            Field("SkeletonToCopyFrom", pin.fromSide, SideNames)
                .At("fromSide", TypeIdOf<RetargetSide>()),
            Field("bCopyTranslation", pin.copiesTranslation).At("copiesTranslation"),
            Field("TranslationMode", pin.translationMode, PinTranslationNames)
                .At("translationMode", TypeIdOf<PinTranslationMode>()),
            Field("bCopyRotation", pin.copiesRotation).At("copiesRotation"),
            Field("RotationMode", pin.rotationMode, PinRotationNames)
                .At("rotationMode", TypeIdOf<PinRotationMode>()),
            Field("bCopyScale", pin.copiesScale).At("copiesScale"),
            Field("bPropagateToChildren", pin.movesChildren).At("movesChildren"),
            Field("GlobalOffset", Span<const Field>(global)),
            Field("LocalOffset", Span<const Field>(local)),
        };
        return run(fields);
    }
    case Kind::CopySourcePose: {
        const Field fields[] = {
            Field("bCopyBasePose", op.copiesBasePose).At(RetargetEnabledPath),
            Field::Bone("CopyFromStart", op.step.copySourcePose.startBone).At("startBone"),
        };
        return run(fields);
    }
    case Kind::FilterBone: {
        FilterBoneSettings& filter = op.step.filterBone;
        const Field cutoff[] = {
            Field("Responsiveness", filter.responsiveness, AtLeast(0.0)).At("responsiveness"),
            Field("CutoffFrequency", filter.cutoffFrequency, AtLeast(0.0)).At("cutoffFrequency"),
            Field("VelocityCutoffFrequency", filter.velocityCutoffFrequency, AtLeast(0.0))
                .At("velocityCutoffFrequency"),
        };
        const Field fields[] = {
            Field("Alpha", filter.alpha, UnitRange).At("alpha"),
            Field("FilterSettings", Span<const Field>(cutoff)),
            // Rocks는 다시 틀면 늘 지운다.
            Field::Ignored("bResetPlayback"),
        };
        return run(fields);
    }
    case Kind::AdditivePose: {
        const Field fields[] = {
            Field("PoseToApply", op.step.additivePose.pose).At("pose"),
            Field("Alpha", op.step.additivePose.alpha, UnitRange).At("alpha"),
        };
        return run(fields);
    }
    case Kind::RootMotion: {
        RootMotionStepSettings& root = op.step.rootMotion;
        const Field global[] = {
            Field::Quaternion("Rotation", root.globalRotationOffset).At("globalRotationOffset"),
            Field("Translation", root.globalOffset).At("globalOffset"),
            Field::UnitScale("Scale3D"),
        };
        const Field fields[] = {
            Field::Bone("SourceRoot", root.sourceRoot).At("sourceRoot"),
            Field::Bone("TargetRoot", root.targetRoot).At("targetRoot"),
            Field("RootMotionSource", root.motion, RootMotionNames)
                .At("motion", TypeIdOf<RootMotionSource>()),
            Field::Bone("TargetPelvis", root.targetPelvis).At("targetPelvis"),
            Field("bRotateWithPelvis", root.turnsWithPelvis).At("turnsWithPelvis"),
            Field("RootHeightSource", root.height, RootHeightNames)
                .At("height", TypeIdOf<RootHeightSource>()),
            Field("GlobalOffset", Span<const Field>(global)),
            Field("bMaintainOffsetFromPelvis", root.keepsPelvisOffset).At("keepsPelvisOffset"),
            Field("bPropagateToNonRetargetedChildren", root.movesOtherChildren)
                .At("movesOtherChildren"),
        };
        return run(fields);
    }
    case Kind::BlendToSourceGoal: {
        const Field fields[] = {
            Field("Alpha", op.step.blendToSourceGoal.alpha, UnitRange).At("alpha"),
        };
        return run(fields);
    }
    case Kind::OffsetGoal: {
        OffsetGoalStepSettings& offset = op.step.offsetGoal;
        const Field fields[] = {
            Field("Alpha", offset.alpha, UnitRange).At("alpha"),
            Field("TranslationAlpha", offset.translationAlpha, UnitRange).At("translationAlpha"),
            Field("RotationAlpha", offset.rotationAlpha, UnitRange).At("rotationAlpha"),
        };
        return run(fields);
    }
    case Kind::ScaleGoal: {
        const Field fields[] = {
            Field("Alpha", op.step.scaleGoal.alpha, UnitRange).At("alpha"),
        };
        return run(fields);
    }
    case Kind::WeaponGoal: {
        WeaponGoalStepSettings& weapon = op.step.weaponGoal;
        const Field fields[] = {
            Field::Bone("LeftWeaponBone", weapon.leftWeaponBone).At("leftWeaponBone"),
            Field::Bone("RightWeaponBone", weapon.rightWeaponBone).At("rightWeaponBone"),
            Field::Bone("LeftHandAttachBone", weapon.leftHandAttachBone).At("leftHandAttachBone"),
            Field::Bone("RightHandAttachBone", weapon.rightHandAttachBone)
                .At("rightHandAttachBone"),
            Field::Bone("LeftHandBone", weapon.leftHandBone).At("leftHandBone"),
            Field::Bone("RightHandBone", weapon.rightHandBone).At("rightHandBone"),
            Field::Bone("IKHandLeftBone", weapon.leftIkHandBone).At("leftIkHandBone"),
            Field::Bone("IKHandRightBone", weapon.rightIkHandBone).At("rightIkHandBone"),
            Field::Bone("IKHandGun", weapon.ikHandGunBone).At("ikHandGunBone"),
            Field("Alpha", weapon.alpha, UnitRange).At("alpha"),
            Field("bEnableWeaponScale", weapon.scalesWeapon).At("scalesWeapon"),
            Field("WeaponScale", weapon.weaponScale, AtLeast(0.01)).At("weaponScale"),
            Field("bSnapIKHandGun", weapon.snapsIkHandGun).At("snapsIkHandGun"),
            Field("LeftRightHandIKAlpha", weapon.gunHandAlpha, UnitRange).At("gunHandAlpha"),
            Field("LeftHandIKAlpha", weapon.leftHandAlpha, UnitRange).At("leftHandAlpha"),
            Field("RightHandIKAlpha", weapon.rightHandAlpha, UnitRange).At("rightHandAlpha"),
            Field::Inverted("bSuppressMissingBoneWarnings", weapon.reportsMissingBones)
                .At("reportsMissingBones"),
        };
        return run(fields);
    }
    case Kind::StrideWarpGoal: {
        StrideWarpGoalStepSettings& stride = op.step.strideWarpGoal;
        const Field fields[] = {
            Field("Alpha", stride.alpha, UnitRange).At("alpha"),
            Field("DirectionSource", stride.directionSource, DirectionNames)
                .At("directionSource", TypeIdOf<StrideDirectionSource>()),
            Field("ForwardDirection", stride.forwardAxis, AxisNames,
                  Span<const StringView>(UnsupportedAxisNames))
                .At("forwardAxis", TypeIdOf<RetargetForwardAxis>()),
            Field("DirectionChain", stride.directionChain).At("directionChain"),
            Field("WarpForwards", stride.warpForwards, AtLeast(0.0)).At("warpForwards"),
            Field("SidewaysOffset", stride.sidewaysOffset).At("sidewaysOffset"),
            Field("WarpSplay", stride.warpSplay, AtLeast(0.0)).At("warpSplay"),
        };
        return run(fields);
    }
    case Kind::SpeedPlantGoal: {
        SpeedPlantGoalStepSettings& plant = op.step.speedPlantGoal;
        constexpr double SecondsToMs = 1000.0;
        const Field fields[] = {
            Field("Alpha", plant.alpha, UnitRange).At("alpha"),
            Field("SpeedThreshold", plant.speedThreshold, AtLeast(0.0)).At("speedThreshold"),
            Field("BlendMethod", plant.blendMethod, PlantBlendNames)
                .At("blendMethod", TypeIdOf<PlantBlendMethod>()),
            Field("MaxBlendSpeed", plant.maxBlendSpeed, AtLeast(0.0)).At("maxBlendSpeed"),
            Field("TimeToMaxSpeed", plant.timeToMaxSpeedMs, AtLeast(0.001))
                .Times(SecondsToMs)
                .At("timeToMaxSpeedMs"),
            Field("ArrivalSpeedGain", plant.arrivalSpeedGain, AtLeast(0.001))
                .At("arrivalSpeedGain"),
            Field("SpringStrength", plant.springStrength, AtLeast(0.1)).At("springStrength"),
            // UE도 쓰지 않는다.
            Field::Ignored("Stiffness"),
        };
        return run(fields);
    }
    case Kind::FloorGoal: {
        FloorGoalStepSettings& floor = op.step.floorGoal;
        const Field fields[] = {
            Field("Alpha", floor.alpha, UnitRange).At("alpha"),
            Field("HeightFalloffOffset", floor.heightFalloffOffset, AtLeast(0.0))
                .At("heightFalloffOffset"),
            Field("HeightFalloffDistance", floor.heightFalloffDistance, AtLeast(0.0))
                .At("heightFalloffDistance"),
        };
        return run(fields);
    }
    case Kind::SourceScale: {
        const Field fields[] = {
            Field("SourceScaleFactor", op.sourceScale.scale, Between(0.01, 10000.0)),
            Field("ScalePivot", op.sourceScale.pivot, ScalePivotNames),
            Field::Bone("ScalePivotBone", op.sourceScale.pivotBone),
            Field("bProjectScalePivotToFloor", op.sourceScale.isPivotOnFloor),
        };
        return run(fields);
    }
    case Kind::Curves: {
        const Field fields[] = {
            Field("bCopyAllSourceCurves", op.copiesCurves),
            Field("bRemapCurves", op.mapsCurves),
        };
        return run(fields);
    }
    case Kind::PoseChoice: {
        const Field fields[] = {
            Field("bOverrideSourcePose", op.overridesSourcePose),
            Field("SourcePoseToUse", op.sourcePose),
            Field("bOverrideTargetPose", op.overridesTargetPose),
            Field("TargetPoseToUse", op.targetPose),
        };
        return run(fields);
    }
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// rows 목록의 줄 하나의 칸이다. 경로는 그 줄에서 시작한다. 줄이 이름 하나면 경로는 "."이다.
template <class Function>
Result<void> VisitRetargetRowFields(ExchangeRetargetOp& op, usize row, Function&& use) noexcept {
    using namespace exchange_retarget_op;
    using Field = ExchangeField;
    using Kind = ExchangeRetargetOpKind;
    constexpr StringView ChainKey = "TargetChainName";
    const auto run = [&](Span<const Field> fields) noexcept -> Result<void> { return use(fields); };
    switch (op.kind) {
    case Kind::Chain: {
        RetargetChainSettings& chain = op.step.chain.chains[row];
        const Field fields[] = {
            Field(ChainKey, chain.chain),
            Field("EnableFK", chain.isEnabled).At("isEnabled"),
            Field("RotationMode", chain.rotationMode, RotationNames)
                .At("rotationMode", TypeIdOf<RetargetRotationMode>()),
            Field("RotationAlpha", chain.rotationAlpha).At("rotationAlpha"),
            Field("TranslationMode", chain.translationMode, TranslationNames)
                .At("translationMode", TypeIdOf<RetargetTranslationMode>()),
            Field("TranslationAlpha", chain.translationAlpha).At("translationAlpha"),
        };
        return run(fields);
    }
    case Kind::Ik: {
        RetargetIkChainSettings& chain = op.step.ik.chains[row];
        ExchangeRetargetGoalAlpha& alpha = op.goalAlphas[row];
        const Field fields[] = {
            Field(ChainKey, chain.chain),
            Field("bEnableIK", op.ikEnabled[row]).At(RetargetIkEnabledPath),
            Field("ChainPositionAlpha", chain.positionAlpha, UnitRange).At("positionAlpha"),
            Field("ChainRotationAlpha", chain.rotationAlpha, UnitRange).At("rotationAlpha"),
            Field("bOverrideGoalAlpha", alpha.isOverridden).At(RetargetGoalAlphaPath),
            Field("FinalPositionAlpha", alpha.position, UnitRange).At("goalPositionAlpha"),
            Field("FinalRotationAlpha", alpha.rotation, UnitRange).At("goalRotationAlpha"),
        };
        return run(fields);
    }
    case Kind::StretchChain: {
        StretchChainSettings& chain = op.step.stretchChain.chains[row];
        const Field fields[] = {
            Field(ChainKey, chain.chain),
            Field("bEnabled", chain.isEnabled).At("isEnabled"),
            Field("MatchSourceLength", chain.matchSourceLength, UnitRange).At("matchSourceLength"),
            Field("ScaleChainLength", chain.lengthScale, AtLeast(0.0)).At("lengthScale"),
        };
        return run(fields);
    }
    case Kind::AlignPole: {
        AlignPoleSettings& chain = op.step.alignPole.chains[row];
        const Field fields[] = {
            Field(ChainKey, chain.chain),
            Field("bEnabled", chain.isEnabled).At("isEnabled"),
            Field("AlignAlpha", chain.alpha, UnitRange).At("alpha"),
            Field("StaticAngularOffset", chain.angleOffset, Between(-180.0, 180.0))
                .At("angleOffset"),
            Field("MaintainOffset", chain.keepsOffset).At("keepsOffset"),
        };
        return run(fields);
    }
    case Kind::PinBone: {
        PinBonePair& pin = op.step.pinBone.pins[row];
        const Field fields[] = {
            Field::Bone("BoneToCopyFrom", pin.from).At("from"),
            Field::Bone("BoneToCopyTo", pin.to).At("to"),
        };
        return run(fields);
    }
    case Kind::CopySourcePose: {
        const Field fields[] = {
            Field("BoneName", op.step.copySourcePose.excludedBones[row]).At("."),
        };
        return run(fields);
    }
    case Kind::FilterBone: {
        const Field fields[] = {
            Field::Bone("TargetBone", op.step.filterBone.bones[row]).At("."),
        };
        return run(fields);
    }
    case Kind::ChainGoal: {
        ChainGoalSettings& chain = op.step.chainGoal.chains[row];
        const Field fields[] = {
            Field(ChainKey, chain.chain),
            Field("EnableIK", op.goalsEnabled[row]).At(RetargetIkEnabledPath),
            Field("BlendToSource", chain.blendToSource, UnitRange).At("blendToSource"),
            Field("BlendToSourceTranslation", chain.blendToSourceTranslation, UnitRange)
                .At("blendToSourceTranslation"),
            Field("BlendToSourceRotation", chain.blendToSourceRotation, UnitRange)
                .At("blendToSourceRotation"),
            Field("BlendToSourceWeights", chain.blendToSourceWeights, UnitRange)
                .At("blendToSourceWeights"),
            Field("ApplyPelvisOffsetToSourceGoals", chain.appliesPelvisOffset)
                .At("appliesPelvisOffset"),
            Field("StaticOffset", chain.offset).At("offset"),
            Field("StaticLocalOffset", chain.localOffset).At("localOffset"),
            Field::Rotator("StaticRotationOffset", chain.rotationOffset).At("rotationOffset"),
            Field("ScaleVertical", chain.scaleVertical, AtLeast(0.0)).At("scaleVertical"),
            Field("Extension", chain.extension, Between(0.0, 5.0)).At("extension"),
        };
        return run(fields);
    }
    case Kind::BlendToSourceGoal: {
        BlendToSourceGoalSettings& chain = op.step.blendToSourceGoal.chains[row];
        const Field fields[] = {
            Field(ChainKey, chain.chain),
            Field("BlendToSource", chain.blendToSource, UnitRange).At("blendToSource"),
            Field("TranslationAlpha", chain.translationAlpha, UnitRange).At("translationAlpha"),
            Field("RotationAlpha", chain.rotationAlpha, UnitRange).At("rotationAlpha"),
            Field("TranslationPerAxisAlpha", chain.translationWeights, UnitRange)
                .At("translationWeights"),
            Field("ApplyPelvisOffset", chain.pelvisOffsetAlpha, UnitRange).At("pelvisOffsetAlpha"),
        };
        return run(fields);
    }
    case Kind::OffsetGoal: {
        OffsetGoalSettings& chain = op.step.offsetGoal.chains[row];
        const Field fields[] = {
            Field(ChainKey, chain.chain),
            Field("Alpha", chain.alpha, UnitRange).At("alpha"),
            Field("GlobalTranslationOffset", chain.globalOffset).At("globalOffset"),
            Field("LocalTranslationOffset", chain.localOffset).At("localOffset"),
            Field::Rotator("GlobalRotationOffset", chain.globalRotationOffset)
                .At("globalRotationOffset"),
            Field::Rotator("LocalRotationOffset", chain.localRotationOffset)
                .At("localRotationOffset"),
        };
        return run(fields);
    }
    case Kind::ScaleGoal: {
        ScaleGoalSettings& chain = op.step.scaleGoal.chains[row];
        const Field fields[] = {
            Field(ChainKey, chain.chain),
            Field("ScaleVertical", chain.scaleVertical, AtLeast(0.0)).At("scaleVertical"),
            Field("ScaleHorizontal", chain.scaleHorizontal, AtLeast(0.0)).At("scaleHorizontal"),
            Field("ScaleAlongChain", chain.scaleAlongChain, AtLeast(0.0)).At("scaleAlongChain"),
        };
        return run(fields);
    }
    case Kind::StrideWarpGoal: {
        StrideWarpGoalSettings& chain = op.step.strideWarpGoal.chains[row];
        const Field fields[] = {
            Field(ChainKey, chain.chain),
            Field("EnableStrideWarping", chain.isEnabled).At("isEnabled"),
            Field("Alpha", chain.alpha, UnitRange).At("alpha"),
        };
        return run(fields);
    }
    case Kind::SpeedPlantGoal: {
        SpeedPlantGoalSettings& chain = op.step.speedPlantGoal.chains[row];
        const Field fields[] = {
            Field(ChainKey, chain.chain),
            Field("Alpha", chain.alpha, UnitRange).At("alpha"),
            Field("SpeedCurveName", chain.speedCurve).At("speedCurve"),
        };
        return run(fields);
    }
    case Kind::FloorGoal: {
        FloorGoalSettings& chain = op.step.floorGoal.chains[row];
        ExchangeRetargetFloorUse& uses = op.floorUses[row];
        const Field foot[] = {
            Field("MedialOffset", chain.foot.medial, AtLeast(0.0)).At("foot.medial"),
            Field("LateralOffset", chain.foot.lateral, AtLeast(0.0)).At("foot.lateral"),
            Field("HeelOffset", chain.foot.heel, AtLeast(0.0)).At("foot.heel"),
            Field("ToeOffset", chain.foot.toe, AtLeast(0.0)).At("foot.toe"),
            Field("VerticalOffset", chain.foot.vertical).At("foot.vertical"),
        };
        const Field toes[] = {
            Field("Alpha", uses.toeAlpha, UnitRange).At(RetargetToeAlphaPath),
            Field("Responsiveness", chain.toeResponsiveness, AtLeast(0.0)).At("toeResponsiveness"),
            Field("CutoffFrequency", chain.toeCutoffFrequency, AtLeast(0.0))
                .At("toeCutoffFrequency"),
            Field("VelocityCutoffFrequency", chain.toeVelocityCutoffFrequency, AtLeast(0.0))
                .At("toeVelocityCutoffFrequency"),
            // 발가락마다의 줄은 따로 읽는다.
            Field::Ignored("AllToes"),
        };
        const Field fields[] = {
            Field(ChainKey, chain.chain),
            Field("EnableFloorConstraint", chain.isEnabled).At("isEnabled"),
            Field("Alpha", chain.alpha, UnitRange).At("alpha"),
            Field("MaintainHeightOffset", chain.maintainHeightOffset, UnitRange)
                .At("maintainHeightOffset"),
            Field("bUseFoot", uses.usesFoot).At(RetargetFloorUsePath),
            Field("bUseToes", uses.usesToes).At(RetargetFloorUsePath),
            Field("Foot", Span<const Field>(foot)),
            Field("Toes", Span<const Field>(toes)),
        };
        return run(fields);
    }
    case Kind::Curves: {
        RetargetCurveMap& map = op.curveMaps[row];
        const Field fields[] = {
            Field("SourceCurve", map.source),
            Field("TargetCurve", map.target),
        };
        return run(fields);
    }
    case Kind::Pelvis:
    case Kind::AdditivePose:
    case Kind::RootMotion:
    case Kind::WeaponGoal:
    case Kind::SourceScale:
    case Kind::PoseChoice:
        break;
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 바닥 op의 발가락 하나의 칸이다. toe는 floorGoal.toes에서의 번호다. 경로는 그 항목에서 시작한다.
template <class Function>
Result<void> VisitRetargetToeFields(ExchangeRetargetOp& op, usize toe, Function&& use) noexcept {
    using Field = ExchangeField;
    FloorToeSettings& settings = op.step.floorGoal.toes[toe];
    const Field fields[] = {
        Field::Bone("ToeBone", settings.bone).At("bone"),
        Field("Length", settings.length, AtLeast(0.0)).At("length"),
        Field("YawOffset", settings.yawOffset, Between(-179.0, 179.0)).At("yawOffset"),
        Field("VerticalOffset", settings.vertical).At("vertical"),
    };
    return use(Span<const Field>(fields));
}

} // namespace rocks::exchange_detail
