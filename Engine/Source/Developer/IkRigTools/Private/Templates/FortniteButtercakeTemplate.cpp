#include "RigTemplateTables.h"

// FN Buttercake 뼈대다(UE IKRigAutoCharacterizer와 같은 표 — Docs/Design/IkRig 6.5절).
namespace rocks {
namespace {
namespace fortnite_buttercake_template {

constexpr RigTemplateBone Bones[] = {
    {"C_Root_Main_Root_Jnt", -1},
    {"C_QuadSpine_A_Pelvis_Jnt", 0},
    {"C_QuadSpine_A_Spine1_Jnt", 1},
    {"C_QuadSpine_A_Spine2_Jnt", 2},
    {"C_QuadSpine_A_Spine3_Jnt", 3},
    {"C_QuadSpine_A_Chest_Jnt", 4},
    {"L_PawedArm_A_Shoulder_Jnt", 5},
    {"L_PawedArm_A_Elbow_Jnt", 6},
    {"L_PawedArm_A_Wrist_Jnt", 7},
    {"L_PawedArm_A_Ball_Jnt", 8},
    {"L_PawedArm_A_Toe_Jnt", 9},
    {"L_PawedArm_A_ToeTip_Jnt", 10},
    {"C_BipedHeadNeck_A_NeckBase_Jnt", 5},
    {"C_BipedHeadNeck_A_NeckMid_Jnt", 12},
    {"C_BipedHeadNeck_A_Head_Jnt", 13},
    {"R_PawedArm_A_Shoulder_Jnt", 5},
    {"R_PawedArm_A_Elbow_Jnt", 15},
    {"R_PawedArm_A_Wrist_Jnt", 16},
    {"R_PawedArm_A_Ball_Jnt", 17},
    {"R_PawedArm_A_Toe_Jnt", 18},
    {"L_PawedArm_B_Shoulder_Jnt", 3},
    {"L_PawedArm_B_Elbow_Jnt", 20},
    {"L_PawedArm_B_Wrist_Jnt", 21},
    {"L_PawedArm_B_Ball_Jnt", 22},
    {"L_PawedArm_B_Toe_Jnt", 23},
    {"R_PawedArm_B_Shoulder_Jnt", 3},
    {"R_PawedArm_B_Elbow_Jnt", 25},
    {"R_PawedArm_B_Wrist_Jnt", 26},
    {"R_PawedArm_B_Ball_Jnt", 27},
    {"R_PawedArm_B_Toe_Jnt", 28},
    {"C_Tail_A_TailBase_Jnt", 1},
    {"C_Tail_A_Tail1_Jnt", 30},
    {"C_Tail_A_Tail2_Jnt", 31},
    {"C_Tail_A_Tail3_Jnt", 32},
    {"C_Tail_A_Tail4_Jnt", 33},
    {"C_Tail_A_Tail5_Jnt", 34},
    {"C_Tail_A_Tail6_Jnt", 35},
    {"L_PawedLeg_C_Thigh_Jnt", 1},
    {"L_PawedLeg_C_Knee_Jnt", 37},
    {"L_PawedLeg_C_Ankle_Jnt", 38},
    {"L_PawedLeg_C_Ball_Jnt", 39},
    {"L_PawedLeg_C_Toe_Jnt", 40},
    {"R_PawedLeg_C_Thigh_Jnt", 1},
    {"R_PawedLeg_C_Knee_Jnt", 42},
    {"R_PawedLeg_C_Ankle_Jnt", 43},
    {"R_PawedLeg_C_Ball_Jnt", 44},
    {"R_PawedLeg_C_Toe_Jnt", 45},
};

constexpr RigTemplateChain Chains[] = {
    {"Spine", "C_QuadSpine_A_Spine1_Jnt", "C_QuadSpine_A_Chest_Jnt"},
    {"Neck", "C_BipedHeadNeck_A_NeckBase_Jnt", "C_BipedHeadNeck_A_NeckMid_Jnt"},
    {"Head", "C_BipedHeadNeck_A_Head_Jnt", "C_BipedHeadNeck_A_Head_Jnt"},
    {"LeftLeg", "L_PawedLeg_C_Thigh_Jnt", "L_PawedLeg_C_Ball_Jnt", "LeftFootIK"},
    {"LeftLegA", "L_PawedArm_B_Shoulder_Jnt", "L_PawedArm_B_Ball_Jnt", "LeftFootAIKGoal"},
    {"LeftArm", "L_PawedArm_A_Shoulder_Jnt", "L_PawedArm_A_Wrist_Jnt", "LeftHandIK"},
    {"RightLeg", "R_PawedLeg_C_Thigh_Jnt", "R_PawedLeg_C_Ball_Jnt", "RightFootIK"},
    {"RightLegA", "R_PawedArm_B_Shoulder_Jnt", "R_PawedArm_B_Ball_Jnt", "RightFootAIKGoal"},
    {"RightArm", "R_PawedArm_A_Shoulder_Jnt", "R_PawedArm_A_Wrist_Jnt", "RightHandIK"},
    {"Tail", "C_Tail_A_TailBase_Jnt", "C_Tail_A_Tail6_Jnt"},
};

} // namespace fortnite_buttercake_template
} // namespace

const RigTemplate& FortniteButtercakeTemplate() noexcept {
    static constexpr RigTemplate table{
        .name = "Fortnite Buttercake",
        .bones = fortnite_buttercake_template::Bones,
        .chains = fortnite_buttercake_template::Chains,
        .pelvisBone = "C_QuadSpine_A_Pelvis_Jnt",
        .rootBone = "C_Root_Main_Root_Jnt",
    };
    return table;
}

} // namespace rocks
