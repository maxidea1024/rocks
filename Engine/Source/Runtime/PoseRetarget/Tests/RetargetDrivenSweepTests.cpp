#include "RetargetProfileScene.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <IkRig/IkRig.generated.h>
#include <PoseRetarget/AdditivePoseSettings.generated.h>
#include <PoseRetarget/AdditivePoseStepDefinition.generated.h>
#include <PoseRetarget/AlignPoleSettings.generated.h>
#include <PoseRetarget/AlignPoleStepDefinition.generated.h>
#include <PoseRetarget/AlignPoleStepSettings.generated.h>
#include <PoseRetarget/BlendToSourceGoalSettings.generated.h>
#include <PoseRetarget/BlendToSourceGoalStepDefinition.generated.h>
#include <PoseRetarget/BlendToSourceGoalStepSettings.generated.h>
#include <PoseRetarget/ChainGoalSettings.generated.h>
#include <PoseRetarget/ChainGoalStepDefinition.generated.h>
#include <PoseRetarget/ChainGoalStepSettings.generated.h>
#include <PoseRetarget/ChainRetargetSettings.generated.h>
#include <PoseRetarget/ChainRetargetStepDefinition.generated.h>
#include <PoseRetarget/CopySourcePoseSettings.generated.h>
#include <PoseRetarget/CopySourcePoseStepDefinition.generated.h>
#include <PoseRetarget/FilterBoneSettings.generated.h>
#include <PoseRetarget/FilterBoneStepDefinition.generated.h>
#include <PoseRetarget/FloorFootSettings.generated.h>
#include <PoseRetarget/FloorGoalSettings.generated.h>
#include <PoseRetarget/FloorGoalStepDefinition.generated.h>
#include <PoseRetarget/FloorGoalStepSettings.generated.h>
#include <PoseRetarget/FloorToeSettings.generated.h>
#include <PoseRetarget/IkRetargetSettings.generated.h>
#include <PoseRetarget/IkRetargetStepDefinition.generated.h>
#include <PoseRetarget/OffsetGoalSettings.generated.h>
#include <PoseRetarget/OffsetGoalStepDefinition.generated.h>
#include <PoseRetarget/OffsetGoalStepSettings.generated.h>
#include <PoseRetarget/PelvisRetargetSettings.generated.h>
#include <PoseRetarget/PelvisRetargetStepDefinition.generated.h>
#include <PoseRetarget/PinBonePair.generated.h>
#include <PoseRetarget/PinBoneSettings.generated.h>
#include <PoseRetarget/PinBoneStepDefinition.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/RetargetBindingSet.h>
#include <PoseRetarget/RetargetChainSettings.generated.h>
#include <PoseRetarget/RetargetDrivenFieldList.h>
#include <PoseRetarget/RetargetGoalStepDefinition.generated.h>
#include <PoseRetarget/RetargetIkChainSettings.generated.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>
#include <PoseRetarget/RootMotionStepDefinition.generated.h>
#include <PoseRetarget/RootMotionStepSettings.generated.h>
#include <PoseRetarget/ScaleGoalSettings.generated.h>
#include <PoseRetarget/ScaleGoalStepDefinition.generated.h>
#include <PoseRetarget/ScaleGoalStepSettings.generated.h>
#include <PoseRetarget/SpeedPlantGoalSettings.generated.h>
#include <PoseRetarget/SpeedPlantGoalStepDefinition.generated.h>
#include <PoseRetarget/SpeedPlantGoalStepSettings.generated.h>
#include <PoseRetarget/StretchChainSettings.generated.h>
#include <PoseRetarget/StretchChainStepDefinition.generated.h>
#include <PoseRetarget/StretchChainStepSettings.generated.h>
#include <PoseRetarget/StrideWarpGoalSettings.generated.h>
#include <PoseRetarget/StrideWarpGoalStepDefinition.generated.h>
#include <PoseRetarget/StrideWarpGoalStepSettings.generated.h>
#include <PoseRetarget/WeaponGoalStepDefinition.generated.h>
#include <PoseRetarget/WeaponGoalStepSettings.generated.h>
#include <TestSupport/Test.h>

// 매 프레임 바꿀 수 있는 칸을 모두 도는 시험이다(Docs/Design/PoseRetarget 5.2·5.6절).
namespace rocks {

namespace retarget_driven_sweep_tests_file {

using namespace retarget_test;
using All = AllRetargetSteps;
using Kind = RetargetGameValueKind;

constexpr usize ValueComponents = RetargetGameValue::MaxComponents;
constexpr usize MaxNeeds = 3;

// 칸의 값이 보이게 하는 다른 칸의 값이다.
struct Need {
    StringView step;
    StringView chain;
    StringView field;
    StringView value;
};

struct SweepCase {
    StringView step;
    StringView chain;
    StringView field;
    Kind kind;
    double before[ValueComponents];
    double after[ValueComponents];
    Need needs[MaxNeeds] = {};
};

// 참·거짓이 아닌 칸이 보통 쓰는 값이다.
#define RETARGET_NO_VECTOR {0, 0, 0}
#define RETARGET_NO_TURN {0, 0, 0, 1}
#define RETARGET_TURN {0, 0.6, 0, 0.8}

constexpr SweepCase SweepCases[] = {
    {"Pelvis", "", "isEnabled", Kind::Bool, {0}, {1}},
    {"Pelvis", "", "settings.blendToAbsolute", Kind::Vector, RETARGET_NO_VECTOR, {0.5, 0.2, 1}},
    {"Pelvis", "", "settings.rotationAlpha", Kind::Number, {0}, {0.4}},
    {"Pelvis", "", "settings.localRotationOffset", Kind::Rotation, RETARGET_NO_TURN, RETARGET_TURN},
    {"Pelvis", "", "settings.globalRotationOffset", Kind::Rotation, RETARGET_NO_TURN,
     RETARGET_TURN},
    {"Pelvis", "", "settings.translationAlpha", Kind::Number, {0}, {0.6}},
    {"Pelvis", "", "settings.localOffset", Kind::Vector, RETARGET_NO_VECTOR, {3, -1, 2}},
    {"Pelvis", "", "settings.globalOffset", Kind::Vector, RETARGET_NO_VECTOR, {3, -1, 2}},
    {"Pelvis", "", "settings.blendToSource", Kind::Number, {0}, {0.5}},
    {"Pelvis",
     "",
     "settings.blendToSourceWeights",
     Kind::Vector,
     RETARGET_NO_VECTOR,
     {1, 0.5, 0.2},
     {{"Pelvis", "", "settings.blendToSource", "0.5"}}},
    {"Pelvis",
     "",
     "settings.floorConstraintWeight",
     Kind::Number,
     {0},
     {0.7},
     {{"Pelvis", "", "settings.sourceCrotchOffset", "9"}}},
    {"Pelvis",
     "",
     "settings.sourceCrotchOffset",
     Kind::Number,
     {0},
     {9},
     {{"Pelvis", "", "settings.floorConstraintWeight", "1"}}},
    {"Pelvis",
     "",
     "settings.targetCrotchOffset",
     Kind::Number,
     {0},
     {9},
     {{"Pelvis", "", "settings.floorConstraintWeight", "1"}}},
    {"Pelvis",
     "",
     "settings.usesGroundFalloff",
     Kind::Bool,
     {0},
     {1},
     {{"Pelvis", "", "settings.floorConstraintWeight", "1"},
      {"Pelvis", "", "settings.sourceCrotchOffset", "9"}}},
    {"Pelvis",
     "",
     "settings.groundFalloffPercent",
     Kind::Number,
     {0.5},
     {1},
     {{"Pelvis", "", "settings.floorConstraintWeight", "1"},
      {"Pelvis", "", "settings.sourceCrotchOffset", "9"},
      {"Pelvis", "", "settings.usesGroundFalloff", "true"}}},
    {"Pelvis",
     "",
     "settings.affectIkHorizontal",
     Kind::Number,
     {0},
     {0.8},
     {{"Pelvis", "", "settings.globalOffset.x", "6"}}},
    {"Pelvis",
     "",
     "settings.affectIkVertical",
     Kind::Number,
     {0},
     {0.8},
     {{"Pelvis", "", "settings.globalOffset.z", "6"}}},

    {"Chains", "", "isEnabled", Kind::Bool, {0}, {1}},
    {"Chains", "spine", "isEnabled", Kind::Bool, {0}, {1}},
    {"Chains", "spine", "rotationAlpha", Kind::Number, {0}, {0.6}},
    {"Chains",
     "spine",
     "translationAlpha",
     Kind::Number,
     {0},
     {0.6},
     {{"Chains", "spine", "translationMode", "Absolute"}}},

    {"Stretch", "", "isEnabled", Kind::Bool, {0}, {1}},
    {"Stretch", "spine", "isEnabled", Kind::Bool, {0}, {1}},
    {"Stretch", "spine", "matchSourceLength", Kind::Number, {0}, {0.5}},
    {"Stretch", "spine", "lengthScale", Kind::Number, {1}, {1.4}},

    {"Pole", "", "isEnabled", Kind::Bool, {0}, {1}},
    {"Pole", "", "settings.alpha", Kind::Number, {0}, {0.7}},
    {"Pole", "arm_l", "isEnabled", Kind::Bool, {0}, {1}},
    {"Pole", "arm_l", "alpha", Kind::Number, {0}, {0.7}},
    {"Pole", "arm_l", "angleOffset", Kind::Number, {0}, {35}},
    {"Pole", "arm_l", "keepsOffset", Kind::Bool, {0}, {1}},

    {"IK", "", "isEnabled", Kind::Bool, {0}, {1}},
    {"IK", "arm_l", "isEnabled", Kind::Bool, {0}, {1}},
    {"IK",
     "arm_l",
     "positionAlpha",
     Kind::Number,
     {0},
     {0.6},
     {{"Goal", "", "isEnabled", "false"}}},
    {"IK",
     "arm_l",
     "rotationAlpha",
     Kind::Number,
     {0},
     {0.6},
     {{"Goal", "", "isEnabled", "false"}}},
    {"IK",
     "arm_l",
     "overridesGoalAlpha",
     Kind::Bool,
     {0},
     {1},
     {{"IK", "arm_l", "goalPositionAlpha", "0.3"}}},
    {"IK",
     "arm_l",
     "goalPositionAlpha",
     Kind::Number,
     {0},
     {0.6},
     {{"IK", "arm_l", "overridesGoalAlpha", "true"}}},
    {"IK",
     "arm_l",
     "goalRotationAlpha",
     Kind::Number,
     {0},
     {0.6},
     {{"IK", "arm_l", "overridesGoalAlpha", "true"}}},

    {"Pin", "", "isEnabled", Kind::Bool, {0}, {1}},
    {"Pin", "", "settings.localOffset", Kind::Vector, RETARGET_NO_VECTOR, {3, -1, 2}},
    {"Pin", "", "settings.localRotationOffset", Kind::Rotation, RETARGET_NO_TURN, RETARGET_TURN},
    {"Pin", "", "settings.globalOffset", Kind::Vector, RETARGET_NO_VECTOR, {3, -1, 2}},
    {"Pin", "", "settings.globalRotationOffset", Kind::Rotation, RETARGET_NO_TURN, RETARGET_TURN},
    {"Pin", "", "settings.scaleOffset", Kind::Vector, {1, 1, 1}, {1.5, 0.5, 2}},
    {"Pin",
     "",
     "settings.movesChildren",
     Kind::Bool,
     {0},
     {1},
     {{"Pin", "", "settings.pins[0].to", "lowerarm_l"}}},

    {"Copy", "", "isEnabled", Kind::Bool, {0}, {1}},

    {"Filter", "", "isEnabled", Kind::Bool, {0}, {1}},
    {"Filter", "", "settings.alpha", Kind::Number, {0}, {0.7}},
    {"Filter", "", "settings.cutoffFrequency", Kind::Number, {2}, {6}},
    {"Filter", "", "settings.responsiveness", Kind::Number, {0}, {0.5}},
    {"Filter",
     "",
     "settings.velocityCutoffFrequency",
     Kind::Number,
     {1},
     {5},
     {{"Filter", "", "settings.responsiveness", "0.5"}}},

    {"Additive", "", "isEnabled", Kind::Bool, {0}, {1}},
    {"Additive", "", "settings.alpha", Kind::Number, {0}, {0.7}},

    {"Root", "", "isEnabled", Kind::Bool, {0}, {1}},
    {"Root",
     "",
     "settings.turnsWithPelvis",
     Kind::Bool,
     {0},
     {1},
     {{"Root", "", "settings.motion", "FollowTargetPelvis"}}},
    {"Root",
     "",
     "settings.keepsPelvisOffset",
     Kind::Bool,
     {0},
     {1},
     {{"Root", "", "settings.motion", "FollowTargetPelvis"}}},
    {"Root", "", "settings.globalOffset", Kind::Vector, RETARGET_NO_VECTOR, {3, -1, 2}},
    {"Root", "", "settings.globalRotationOffset", Kind::Rotation, RETARGET_NO_TURN, RETARGET_TURN},

    {"Goal", "", "isEnabled", Kind::Bool, {0}, {1}},
    {"Goal", "arm_l", "isEnabled", Kind::Bool, {0}, {1}},
    {"Goal", "arm_l", "blendToSource", Kind::Number, {0}, {0.5}},
    {"Goal",
     "arm_l",
     "blendToSourceTranslation",
     Kind::Number,
     {0},
     {0.5},
     {{"Goal", "arm_l", "blendToSource", "0.8"}}},
    {"Goal",
     "arm_l",
     "blendToSourceRotation",
     Kind::Number,
     {0},
     {0.5},
     {{"Goal", "arm_l", "blendToSource", "0.8"}}},
    {"Goal",
     "arm_l",
     "blendToSourceWeights",
     Kind::Vector,
     RETARGET_NO_VECTOR,
     {1, 0.5, 0.2},
     {{"Goal", "arm_l", "blendToSource", "0.8"}}},
    {"Goal",
     "arm_l",
     "appliesPelvisOffset",
     Kind::Bool,
     {0},
     {1},
     {{"Goal", "arm_l", "blendToSource", "0.8"}, {"Pelvis", "", "settings.globalOffset.x", "6"}}},
    {"Goal", "arm_l", "offset", Kind::Vector, RETARGET_NO_VECTOR, {-5, 4, -6}},
    {"Goal", "arm_l", "localOffset", Kind::Vector, RETARGET_NO_VECTOR, {-5, 4, -6}},
    {"Goal", "arm_l", "rotationOffset", Kind::Rotation, RETARGET_NO_TURN, RETARGET_TURN},
    {"Goal", "arm_l", "scaleVertical", Kind::Number, {1}, {0.7}},
    {"Goal", "arm_l", "extension", Kind::Number, {1}, {0.7}},

    {"Blend", "", "isEnabled", Kind::Bool, {0}, {1}, {{"Blend", "arm_l", "blendToSource", "0.8"}}},
    {"Blend",
     "",
     "settings.alpha",
     Kind::Number,
     {0},
     {0.6},
     {{"Blend", "arm_l", "blendToSource", "0.8"}}},
    {"Blend", "arm_l", "blendToSource", Kind::Number, {0}, {0.6}},
    {"Blend",
     "arm_l",
     "translationAlpha",
     Kind::Number,
     {0},
     {0.6},
     {{"Blend", "arm_l", "blendToSource", "0.8"}}},
    {"Blend",
     "arm_l",
     "rotationAlpha",
     Kind::Number,
     {0},
     {0.6},
     {{"Blend", "arm_l", "blendToSource", "0.8"}}},
    {"Blend",
     "arm_l",
     "translationWeights",
     Kind::Vector,
     RETARGET_NO_VECTOR,
     {1, 0.5, 0.2},
     {{"Blend", "arm_l", "blendToSource", "0.8"}}},
    {"Blend",
     "arm_l",
     "pelvisOffsetAlpha",
     Kind::Number,
     {0},
     {0.6},
     {{"Blend", "arm_l", "blendToSource", "0.8"}, {"Pelvis", "", "settings.globalOffset.x", "6"}}},

    {"Offset", "", "isEnabled", Kind::Bool, {0}, {1}},
    {"Offset", "", "settings.alpha", Kind::Number, {0}, {0.6}},
    {"Offset", "", "settings.translationAlpha", Kind::Number, {0}, {0.6}},
    {"Offset",
     "",
     "settings.rotationAlpha",
     Kind::Number,
     {0},
     {0.6},
     {{"Offset", "leg_r", "globalRotationOffset.y", "0.5"}}},
    {"Offset", "leg_r", "alpha", Kind::Number, {0}, {0.6}},
    {"Offset", "leg_r", "globalOffset", Kind::Vector, RETARGET_NO_VECTOR, {3, 4, 6}},
    {"Offset", "leg_r", "localOffset", Kind::Vector, RETARGET_NO_VECTOR, {3, 4, 6}},
    {"Offset", "leg_r", "globalRotationOffset", Kind::Rotation, RETARGET_NO_TURN, RETARGET_TURN},
    {"Offset", "leg_r", "localRotationOffset", Kind::Rotation, RETARGET_NO_TURN, RETARGET_TURN},

    {"Scale", "", "isEnabled", Kind::Bool, {0}, {1}},
    {"Scale", "", "settings.alpha", Kind::Number, {0}, {0.6}},
    {"Scale", "leg_l", "scaleVertical", Kind::Number, {1}, {0.7}},
    {"Scale", "leg_l", "scaleHorizontal", Kind::Number, {1}, {0.4}},
    {"Scale", "leg_l", "scaleAlongChain", Kind::Number, {1}, {0.7}},

    {"Weapon", "", "isEnabled", Kind::Bool, {0}, {1}},
    {"Weapon", "", "settings.alpha", Kind::Number, {0}, {0.6}},
    {"Weapon",
     "",
     "settings.weaponScale",
     Kind::Number,
     {1},
     {1.4},
     {{"Weapon", "", "settings.scalesWeapon", "true"}}},
    {"Weapon", "", "settings.gunHandAlpha", Kind::Number, {0}, {0.6}},
    {"Weapon", "", "settings.leftHandAlpha", Kind::Number, {0}, {0.6}},
    {"Weapon",
     "",
     "settings.rightHandAlpha",
     Kind::Number,
     {0},
     {0.6},
     {{"Copy", "", "isEnabled", "false"}}},

    {"Stride", "", "isEnabled", Kind::Bool, {0}, {1}},
    {"Stride", "", "settings.alpha", Kind::Number, {0}, {0.6}},
    {"Stride", "", "settings.warpForwards", Kind::Number, {1}, {1.5}},
    {"Stride", "", "settings.sidewaysOffset", Kind::Number, {0}, {5}},
    {"Stride", "", "settings.warpSplay", Kind::Number, {1}, {1.5}},
    {"Stride", "arm_l", "isEnabled", Kind::Bool, {0}, {1}},
    {"Stride", "arm_l", "alpha", Kind::Number, {0}, {0.6}},

    {"Plant", "", "isEnabled", Kind::Bool, {0}, {1}},
    {"Plant", "", "settings.alpha", Kind::Number, {0}, {0.6}},
    {"Plant", "", "settings.speedThreshold", Kind::Number, {15}, {200}},
    {"Plant", "", "settings.unplantDistance", Kind::Number, {1}, {200}},
    {"Plant", "", "settings.unplantAngle", Kind::Number, {1}, {180}},
    {"Plant", "", "settings.springStrength", Kind::Number, {10}, {500}},
    {"Plant",
     "",
     "settings.maxBlendSpeed",
     Kind::Number,
     {10},
     {500},
     {{"Plant", "", "settings.blendMethod", "MoveTowards"}}},
    {"Plant",
     "",
     "settings.timeToMaxSpeedMs",
     Kind::Number,
     {0},
     {500},
     {{"Plant", "", "settings.blendMethod", "MoveTowards"}}},
    {"Plant",
     "",
     "settings.arrivalSpeedGain",
     Kind::Number,
     {1},
     {20},
     {{"Plant", "", "settings.blendMethod", "MoveTowards"}}},
    {"Plant", "leg_l", "alpha", Kind::Number, {0}, {0.6}},

    {"Floor", "", "isEnabled", Kind::Bool, {0}, {1}},
    {"Floor", "", "settings.alpha", Kind::Number, {0}, {0.6}},
    {"Floor", "", "settings.heightFalloffOffset", Kind::Number, {0}, {8}},
    {"Floor", "", "settings.heightFalloffDistance", Kind::Number, {5}, {60}},
    {"Floor", "leg_r", "isEnabled", Kind::Bool, {0}, {1}},
    {"Floor", "leg_r", "alpha", Kind::Number, {0}, {0.6}},
    {"Floor", "leg_r", "maintainHeightOffset", Kind::Number, {0}, {0.6}},
    {"Floor", "leg_r", "usesFoot", Kind::Bool, {0}, {1}},
    {"Floor", "leg_r", "toeAlpha", Kind::Number, {0}, {0.6}},
    {"Floor", "leg_r", "toeCutoffFrequency", Kind::Number, {1}, {8}},
    {"Floor", "leg_r", "toeResponsiveness", Kind::Number, {0}, {1}},
    {"Floor",
     "leg_r",
     "toeVelocityCutoffFrequency",
     Kind::Number,
     {1},
     {8},
     {{"Floor", "leg_r", "toeResponsiveness", "1"}}},
};

#undef RETARGET_NO_VECTOR
#undef RETARGET_NO_TURN
#undef RETARGET_TURN

constexpr usize SweepCount = sizeof(SweepCases) / sizeof(SweepCases[0]);

usize ComponentsOf(Kind kind) noexcept {
    switch (kind) {
    case Kind::Vector:
        return 3;
    case Kind::Rotation:
        return ValueComponents;
    default:
        return 1;
    }
}

RetargetGameValue GameValueOf(Name name, Kind kind,
                              const double (&value)[ValueComponents]) noexcept {
    switch (kind) {
    case Kind::Bool:
        return RetargetGameValue::Bool(name, value[0] > 0.0);
    case Kind::Vector:
        return RetargetGameValue::Vector(name, Vec3d(value[0], value[1], value[2]));
    case Kind::Rotation:
        return RetargetGameValue::Rotation(name, Quatd(value[0], value[1], value[2], value[3]));
    case Kind::Number:
        break;
    }

    // 게임은 float로 준 값도 double로 준다.
    return RetargetGameValue::Number(name, value[0]);
}

// 표의 한 줄에 필요한 프로필을 모두 적은 장면이다.
class SweepScene : public RetargetProfileScene {
public:
    // Before와 After는 두 값을 글자로 적는다. Up은 Before의 값에 이어 After의 값을 받고, Down은 그
    // 반대다. Game은 게임 값으로, Curve는 커브로 받는다.
    enum Profile : uint32 {
        Needs,
        Before,
        After,
        UpGame,
        UpCurve,
        DownGame,
        DownCurve,
        // 앞의 것 뒤에 한 성분만 글자로 다시 적는다. 벡터와 회전에만 있다.
        MixedBefore,
        MixedAfter,
        MixedGame,
    };

    explicit SweepScene(const SweepCase& one) noexcept : steps(*this), swept(one) {
        ready = ready && steps.ready;
        if (!ready) {
            return;
        }

        NameSteps(steps);
        // 팔의 축이 원본과 어긋나고, 골반이 루트의 바로 위에 있지 않은 pose다.
        AddPose(RetargetSide::Target, "twisted", "clavicle_l", 0.0f);
        if (!ready) {
            return;
        }

        RetargetPose& twisted = Retarget().targetPoses.Last();
        twisted.pelvisOffset = Vec3(4, 2, 0);
        twisted.rotations[0].rotation = Quatd::FromUnitAxisAngle(Vec3d::UnitY(), 0.4);
        Retarget().targetPose = Intern("twisted");
        // 목표 step이 옮기는 손이라야 그 목표를 바꾼 것이 보인다.
        steps.ik->settings.chains[0].chain = Intern("arm_l");
        steps.stride->settings.chains[0].chain = Intern("arm_l");
        steps.stride->settings.chains[0].isEnabled = true;
        // 리타깃 pose에서 발가락 끝이 바닥 아래라 늘 굽힌다.
        for (FloorToeSettings& toe : steps.floor->settings.toes) {
            toe.vertical = -5.0f;
        }

        for (const StringView name : {"Needs", "Before", "After"}) {
            (void)AddProfile(name, name == "Needs" ? StringView() : StringView("Needs"));
        }

        for (const StringView name : {"UpGame", "UpCurve"}) {
            (void)AddProfile(name, "Before");
        }

        for (const StringView name : {"DownGame", "DownCurve"}) {
            (void)AddProfile(name, "After");
        }

        for (const Need& need : one.needs) {
            if (!need.step.IsEmpty()) {
                Override(Needs, need.step, need.chain, need.field, need.value);
            }
        }

        WriteText(Before, one.before);
        WriteText(After, one.after);
        gameValue = AddGameValue("driven", one.kind);
        for (const uint32 profile : {UpGame, DownGame}) {
            Drive(profile, one.step, one.chain, one.field, "", "driven");
        }

        for (const uint32 profile : {UpCurve, DownCurve}) {
            DriveByCurves(profile);
        }

        if (ComponentsOf(one.kind) > 1) {
            AddMixed("MixedBefore", "Before");
            AddMixed("MixedAfter", "After");
            AddMixed("MixedGame", "UpGame");
        }
    }

    void AddMixed(StringView name, StringView parent) noexcept {
        Override(AddProfile(name, parent), swept.step, swept.chain, FieldOf(0), "0.3");
    }

    // 글자로는 성분마다 적는다.
    void WriteText(uint32 profile, const double (&value)[ValueComponents]) noexcept {
        for (usize index = 0; index < ComponentsOf(swept.kind); ++index) {
            StringBuilder<32> text(env.allocator);
            if (swept.kind == Kind::Bool) {
                text.Append(value[0] > 0.0 ? "true" : "false");
            } else {
                text.AppendFormat("{}", value[index]);
            }

            Override(profile, swept.step, swept.chain, FieldOf(index), text.View());
        }
    }

    // 회전에는 커브를 잇지 못한다.
    void DriveByCurves(uint32 profile) noexcept {
        constexpr StringView Curves[] = {"curve_0", "curve_1", "curve_2"};
        for (usize index = 0; swept.kind != Kind::Rotation && index < ComponentsOf(swept.kind);
             ++index) {
            Drive(profile, swept.step, swept.chain, FieldOf(index), Curves[index], "");
        }
    }

    Array<Transform3f> PlayGame(StringView profile,
                                const double (&value)[ValueComponents]) noexcept {
        const RetargetGameValue given = GameValueOf(gameValue, swept.kind, value);
        return Play(BuildWith({profile}), {}, {&given, 1});
    }

    Array<Transform3f> PlayCurves(StringView profile,
                                  const double (&value)[ValueComponents]) noexcept {
        const RetargetCurve given[] = {
            {Intern("curve_0"), static_cast<float>(value[0])},
            {Intern("curve_1"), static_cast<float>(value[1])},
            {Intern("curve_2"), static_cast<float>(value[2])},
        };
        return Play(BuildWith({profile}), given);
    }

    // 프레임마다 After의 값, Before의 값을 주거나 아무것도 주지 않는다. profile은 Before에 이은
    // 것이다.
    Array<Transform3f> PlayChangingValue(StringView profile) noexcept {
        const RetargetGameValue values[] = {GameValueOf(gameValue, swept.kind, swept.after),
                                            GameValueOf(gameValue, swept.kind, swept.before)};
        Frame frames[ChangeCount];
        const auto bound = BindTo(BuildWith({profile}));
        for (usize index = 0; index < ChangeCount; ++index) {
            frames[index].binding = bound;
            if (index % 3 < 2) {
                frames[index].gameValues = {&values[index % 3], 1};
            }
        }

        return PlayFrames(frames);
    }

    // 같은 차례로 글자로 적은 프로필을 바꾼다.
    Array<Transform3f> PlayChangingProfile(StringView before, StringView after) noexcept {
        RetargetBindingSet bindings(env.allocator);
        Frame frames[ChangeCount];
        for (usize index = 0; index < ChangeCount; ++index) {
            auto bound = bindings.Find(BuildWith({index % 3 == 0 ? after : before}),
                                       {body.source.Input(), body.target.Input()});
            ready = ready && bound.IsOk();
            if (ready) {
                frames[index].binding = Move(bound.Value());
            }
        }

        return PlayFrames(frames);
    }

    All steps;
    const SweepCase& swept;
    Name gameValue;

private:
    static constexpr usize ChangeCount = 8;

    StringView FieldOf(usize component) noexcept {
        constexpr StringView Names[] = {".x", ".y", ".z", ".w"};
        field_.Clear();
        field_.Append(swept.field);
        if (ComponentsOf(swept.kind) > 1) {
            field_.Append(Names[component]);
        }

        return field_.View();
    }

    StringBuilder<64> field_{env.allocator};
};

// 정의가 매 프레임 바꿀 수 있다고 적지 않은 칸 가운데, 바꿀 수 있는 종류의 것이다.
constexpr StringView FixedFields[] = {
    "Pelvis/settings.scaleHorizontal",
    "Pelvis/settings.scaleVertical",
    "Pin/settings.copiesTranslation",
    "Pin/settings.copiesRotation",
    "Pin/settings.copiesScale",
    "Root/settings.movesOtherChildren",
    "Weapon/settings.scalesWeapon",
    "Weapon/settings.snapsIkHandGun",
    "Weapon/settings.reportsMissingBones",
    "Floor/chains.foot.medial",
    "Floor/chains.foot.lateral",
    "Floor/chains.foot.heel",
    "Floor/chains.foot.toe",
    "Floor/chains.foot.vertical",
};

// 설정의 모든 칸을 돌며, 바꿀 수 있는 종류의 칸이 정의의 목록이나 FixedFields에 있는지 본다.
struct FieldWalk {
    StringView step;
    // 줄 안이면 줄에서 시작한다.
    StringView prefix;
    Span<const StringView> listed;
    RetargetDrivenFieldList lists;
    SystemAllocator& allocator;
    // 목록에서 찾은 칸의 수다.
    usize& found;
    bool& isComplete;
    bool isRow = false;

    template <class Value>
    void Field(StringView name, const Value& value) noexcept {
        StringBuilder<128> path(allocator);
        path.Append(prefix);
        path.Append(name);
        if constexpr (IsSameV<Value, bool> || IsSameV<Value, int32> || IsSameV<Value, float> ||
                      IsSameV<Value, Vec3> || IsSameV<Value, Quatd>) {
            Leaf(path.View());
        } else if constexpr (ReflectedDeclarationV<Value>) {
            path.Append(".");
            FieldWalk inside{step, path.View(), listed, lists, allocator, found, isComplete, isRow};
            GeneratedType<Value>::VisitFields(value, inside);
        }
    }

    template <class Row>
    void Field(StringView name, const Array<Row>&) noexcept {
        if constexpr (ReflectedDeclarationV<Row>) {
            // 발가락의 줄은 사슬의 줄이 아니라 이을 수 없다. 핀의 줄에는 이름뿐이다.
            if (name == "chains") {
                const Row row;
                FieldWalk inside{step, "", lists.row, lists, allocator, found, isComplete, true};
                GeneratedType<Row>::VisitFields(row, inside);
            }
        }
    }

    void Leaf(StringView path) noexcept {
        for (const StringView one : listed) {
            if (one == path) {
                ++found;
                return;
            }
        }

        StringBuilder<128> full(allocator);
        full.AppendFormat("{}/{}{}", step, isRow ? "chains." : "", path);
        for (const StringView fixed : FixedFields) {
            if (fixed == full.View()) {
                return;
            }
        }

        isComplete = false;
    }
};

template <class Definition>
bool ListsEveryField(StringView step, const Definition* definition,
                     SystemAllocator& allocator) noexcept {
    const RetargetDrivenFieldList lists = definition->DrivenFields();
    usize found = 0;
    bool isComplete = true;
    FieldWalk walk{step, "settings.", lists.step, lists, allocator, found, isComplete};
    using Settings = RemoveCvRefT<decltype(definition->settings)>;
    GeneratedType<Settings>::VisitFields(definition->settings, walk);
    // 표의 줄도 모두 있어야 한다. isEnabled가 하나 더 있다.
    usize swept = 0;
    bool isSwept = true;
    for (const SweepCase& one : SweepCases) {
        if (one.step != step) {
            continue;
        }

        ++swept;
        bool isListed = one.chain.IsEmpty() && one.field == "isEnabled";
        for (const StringView field : one.chain.IsEmpty() ? lists.step : lists.row) {
            isListed = isListed || field == one.field;
        }

        isSwept = isSwept && isListed;
    }

    const usize listed = lists.step.Size() + lists.row.Size();
    return isComplete && isSwept && found == listed && swept == listed + 1;
}

} // namespace retarget_driven_sweep_tests_file

using namespace retarget_driven_sweep_tests_file;

// 커브와 게임 값으로 준 결과가 같은 값을 글자로 적은 결과와 bit까지 같다. 할 일이 없는 값으로
// 연결한 뒤에 할 일이 있는 값을 주어도, 그 반대여도 같다. 주지 않으면 적힌 값이다.
TEST(RetargetDriven_MatchesTheSameValueAsText) {
    for (const SweepCase& one : SweepCases) {
        SweepScene scene(one);
        REQUIRE(scene.ready);
        CHECK(scene.Issues().IsEmpty());
        const Array<Transform3f> before = scene.Play(scene.BuildWith({"Before"}));
        const Array<Transform3f> after = scene.Play(scene.BuildWith({"After"}));
        const bool isVisible = !before.IsEmpty() && !after.IsEmpty() && !SamePoses(before, after);
        const bool isGiven = SamePoses(after, scene.PlayGame("UpGame", one.after)) &&
                             SamePoses(before, scene.PlayGame("DownGame", one.before));
        const bool isKept = SamePoses(before, scene.Play(scene.BuildWith({"UpGame"}))) &&
                            SamePoses(after, scene.Play(scene.BuildWith({"DownGame"})));
        const bool isCurved = one.kind == Kind::Rotation ||
                              (SamePoses(after, scene.PlayCurves("UpCurve", one.after)) &&
                               SamePoses(before, scene.PlayCurves("DownCurve", one.before)) &&
                               SamePoses(before, scene.Play(scene.BuildWith({"UpCurve"}))) &&
                               SamePoses(after, scene.Play(scene.BuildWith({"DownCurve"}))));
        CHECK(isVisible);
        CHECK(isGiven);
        CHECK(isKept);
        CHECK(isCurved);
        CHECK(scene.ready);
    }
}

// 값이 프레임마다 바뀌어도 앞 프레임의 값이 남지 않는다. 같은 값을 글자로 적은 두 프로필을 오가는
// 것과 bit까지 같다. 한 성분만 다른 줄이 적었어도 같다.
TEST(RetargetDriven_KeepsNothingOfTheLastValue) {
    for (const SweepCase& one : SweepCases) {
        SweepScene scene(one);
        REQUIRE(scene.ready);
        // 세기를 0으로 적은 프로필은 쉬면서 기억을 버리지만, 0을 준 값은 버리지 않는다
        // (RetargetDriven_KeepsTheMemoryAtZeroAlpha).
        const bool keepsMore =
            (one.step == "Filter" && one.field == "settings.alpha") ||
            ((one.step == "Plant" || one.step == "Floor") &&
             (one.field == "settings.alpha" || one.field == "alpha" || one.field == "toeAlpha"));
        CHECK(SamePoses(scene.PlayChangingValue("UpGame"),
                        scene.PlayChangingProfile("Before", "After")) != keepsMore);
        // 회전은 한 값이다. 한 성분만 다시 적어도 회전 전체의 이음이 사라진다.
        const StringView after = one.kind == Kind::Rotation ? "MixedBefore" : "MixedAfter";
        CHECK(ComponentsOf(one.kind) == 1 ||
              SamePoses(scene.PlayChangingValue("MixedGame"),
                        scene.PlayChangingProfile("MixedBefore", after)));
        CHECK(scene.ready);
    }
}

// 새 칸을 더하면 매 프레임 바꿀 수 있는지 정해야 한다. 바꿀 수 있는 칸은 위의 표에 모두 있다.
TEST(RetargetDriven_EveryFieldIsListedOrFixed) {
    RetargetProfileScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    SystemAllocator memory;
    CHECK(ListsEveryField("Pelvis", steps.pelvis, memory));
    CHECK(ListsEveryField("Chains", steps.chains, memory));
    CHECK(ListsEveryField("Stretch", steps.stretch, memory));
    CHECK(ListsEveryField("Pole", steps.pole, memory));
    CHECK(ListsEveryField("IK", steps.ik, memory));
    CHECK(ListsEveryField("Pin", steps.pin, memory));
    CHECK(ListsEveryField("Copy", steps.copy, memory));
    CHECK(ListsEveryField("Filter", steps.filter, memory));
    CHECK(ListsEveryField("Additive", steps.additive, memory));
    CHECK(ListsEveryField("Root", steps.root, memory));
    CHECK(ListsEveryField("Goal", steps.goal, memory));
    CHECK(ListsEveryField("Blend", steps.blend, memory));
    CHECK(ListsEveryField("Offset", steps.offset, memory));
    CHECK(ListsEveryField("Scale", steps.scale, memory));
    CHECK(ListsEveryField("Weapon", steps.weapon, memory));
    CHECK(ListsEveryField("Stride", steps.stride, memory));
    CHECK(ListsEveryField("Plant", steps.plant, memory));
    CHECK(ListsEveryField("Floor", steps.floor, memory));
    CHECK(SweepCount > 0);
}

} // namespace rocks
