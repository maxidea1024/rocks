#include "RigTemplateTables.h"

// FN Quadruped 뼈대다(UE IKRigAutoCharacterizer와 같은 표 — Docs/Design/IkRig 6.5절).
// UE의 표는 꼬리의 끝을 없는 본(C_Tail_A_Tail2_Jnt)으로 적어 꼬리 사슬이 생기지 않는다. 고쳤다.
namespace rocks {
namespace {
namespace fortnite_quadruped_template {

constexpr RigTemplateBone Bones[] = {
    {"root", -1},
    {"QuadSpine_A_Pelvis_C", 0},
    {"QuadSpine_A_Spine1_C", 1},
    {"QuadSpine_A_Spine2_C", 2},
    {"QuadSpine_A_Spine3_C", 3},
    {"QuadSpine_A_Chest_C", 4},
    {"PawedArm_A_Shoulder_L", 5},
    {"PawedArm_A_Elbow_L", 6},
    {"PawedArm_A_Wrist_L", 7},
    {"PawedArm_A_Ball_L", 8},
    {"PawedArm_A_Toe_L", 9},
    {"PawedArm_A_Scapula_L", 6},
    {"BipedHeadNeck_A_NeckBase_C", 5},
    {"BipedHeadNeck_A_NeckMid_C", 12},
    {"BipedHeadNeck_A_Head_C", 13},
    {"PawedArm_A_Shoulder_R", 5},
    {"PawedArm_A_Elbow_R", 15},
    {"PawedArm_A_Wrist_R", 16},
    {"PawedArm_A_Ball_R", 17},
    {"PawedArm_A_Toe_R", 18},
    {"PawedArm_A_Scapula_R", 15},
    {"Leaf_Hips_Leaf_C", 1},
    {"PawedLeg_A_Thigh_L", 21},
    {"PawedLeg_A_Knee_L", 22},
    {"PawedLeg_A_Ankle_L", 23},
    {"PawedLeg_A_Ball_L", 24},
    {"PawedLeg_A_Toe_L", 25},
    {"Tail_A_TailBase_C", 21},
    {"Tail_A_Tail1_C", 27},
    {"Tail_A_Tail2_C", 28},
    {"Tail_A_Tail3_C", 29},
    {"Tail_A_Tail4_C", 30},
    {"Tail_A_Tail5_C", 31},
    {"Tail_A_Tail6_C", 32},
    {"C_Tail_A_Tail7_Jnt", 33},
    {"PawedLeg_A_Thigh_R", 21},
    {"PawedLeg_A_Knee_R", 35},
    {"PawedLeg_A_Ankle_R", 36},
    {"PawedLeg_A_Ball_R", 37},
    {"PawedLeg_A_Toe_R", 38},
};

constexpr RigTemplateChain Chains[] = {
    {"Spine", "QuadSpine_A_Spine1_C", "QuadSpine_A_Spine3_C"},
    {"Neck", "BipedHeadNeck_A_NeckBase_C", "BipedHeadNeck_A_NeckMid_C"},
    {"Head", "BipedHeadNeck_A_Head_C", "BipedHeadNeck_A_Head_C"},
    {"LeftLeg", "PawedLeg_A_Thigh_L", "PawedLeg_A_Toe_L", "LeftFootIK"},
    {"LeftArm", "PawedArm_A_Shoulder_L", "PawedArm_A_Ball_L", "LeftHandIK"},
    {"RightLeg", "PawedLeg_A_Thigh_R", "PawedLeg_A_Toe_R", "RightFootIK"},
    {"RightArm", "PawedArm_A_Shoulder_R", "PawedArm_A_Ball_R", "RightHandIK"},
    {"Tail", "Tail_A_TailBase_C", "Tail_A_Tail2_C"},
};

} // namespace fortnite_quadruped_template
} // namespace

const RigTemplate& FortniteQuadrupedTemplate() noexcept {
    static constexpr RigTemplate table{
        .name = "Fortnite Quadruped",
        .bones = fortnite_quadruped_template::Bones,
        .chains = fortnite_quadruped_template::Chains,
        .pelvisBone = "QuadSpine_A_Pelvis_C",
    };
    return table;
}

} // namespace rocks
