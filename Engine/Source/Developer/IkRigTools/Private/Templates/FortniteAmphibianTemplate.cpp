#include "RigTemplateTables.h"

// FN Amphibian 뼈대다(UE IKRigAutoCharacterizer와 같은 표 — Docs/Design/IkRig 6.5절).
// UE의 표에는 없는 본(…Carpal_L)으로 적은 손등 사슬이 여섯 있다. 듣지 않던 줄이라 옮기지 않았다.
namespace rocks {
namespace {
namespace fortnite_amphibian_template {

constexpr RigTemplateBone Bones[] = {
    {"root", -1},
    {"QuadSpine_A_Pelvis_C", 0},
    {"QuadSpine_A_Spine1_C", 1},
    {"QuadSpine_A_Spine2_C", 2},
    {"QuadSpine_A_Spine3_C", 3},
    {"QuadSpine_A_Spine4_C", 4},
    {"QuadSpine_A_Spine5_C", 5},
    {"QuadSpine_A_Chest_C", 6},
    {"BipedHeadNeck_A_NeckBase_C", 7},
    {"BipedHeadNeck_A_NeckMid_C", 8},
    {"BipedHeadNeck_A_Head_C", 9},
    {"Leaf_TongueScaleA_Leaf_C", 9},
    {"Tail_Tongue_TailBase_C", 11},
    {"Tail_Tongue_Tail1_C", 12},
    {"Tail_Tongue_Tail2_C", 13},
    {"Tail_Tongue_Tail3_C", 14},
    {"Tail_Tongue_Tail4_C", 15},
    {"Tail_Tongue_Tail5_C", 16},
    {"vocalSac_01", 7},
    {"vocalSac_02", 18},
    {"BipedArm_A_Clavicle_L", 7},
    {"BipedArm_A_Shoulder_L", 20},
    {"BipedArm_A_Elbow_L", 21},
    {"BipedArm_A_Wrist_L", 22},
    {"BipedHand_A_IndexBase_L", 23},
    {"BipedHand_A_IndexMid_L", 24},
    {"BipedHand_A_IndexTip_L", 25},
    {"BipedHand_A_MidBase_L", 23},
    {"BipedHand_A_MidMid_L", 27},
    {"BipedHand_A_MidTip_L", 28},
    {"BipedHand_A_RingBase_L", 23},
    {"BipedHand_A_RingMid_L", 30},
    {"BipedHand_A_RingTip_L", 31},
    {"BipedArm_A_Clavicle_R", 7},
    {"BipedArm_A_Shoulder_R", 33},
    {"BipedArm_A_Elbow_R", 34},
    {"BipedArm_A_Wrist_R", 35},
    {"BipedHand_A_IndexBase_R", 36},
    {"BipedHand_A_IndexMid_R", 37},
    {"BipedHand_A_IndexTip_R", 38},
    {"BipedHand_A_MidBase_R", 36},
    {"BipedHand_A_MidMid_R", 40},
    {"BipedHand_A_MidTip_R", 41},
    {"BipedHand_A_RingBase_R", 36},
    {"BipedHand_A_RingMid_R", 43},
    {"BipedHand_A_RingTip_R", 44},
    {"BipedLeg_A_Thigh_L", 1},
    {"BipedLeg_A_Knee_L", 46},
    {"BipedLeg_A_Ankle_L", 47},
    {"BipedLeg_A_Ball_L", 48},
    {"Leaf_Toe_Leaf_L", 49},
    {"BipedLeg_A_Thigh_R", 1},
    {"BipedLeg_A_Knee_R", 51},
    {"BipedLeg_A_Ankle_R", 52},
    {"BipedLeg_A_Ball_R", 53},
    {"Leaf_Toe_Leaf_R", 54},
    {"IK_Foot_Front_Root", 0},
    {"IK_Foot_Front_L", 56},
    {"IK_Foot_Front_R", 56},
    {"IK_Foot_Rear_Root", 0},
    {"IK_Foot_Rear_L", 59},
    {"IK_Foot_Rear_R", 59},
};

constexpr RigTemplateChain Chains[] = {
    {"Spine", "QuadSpine_A_Spine1_C", "QuadSpine_A_Spine3_C"},
    {"Neck", "BipedHeadNeck_A_NeckBase_C", "BipedHeadNeck_A_NeckMid_C"},
    {"Head", "BipedHeadNeck_A_Head_C", "BipedHeadNeck_A_Head_C"},
    {"LeftClavicle", "BipedArm_A_Clavicle_L", "BipedArm_A_Clavicle_L"},
    {"LeftArm", "BipedArm_A_Shoulder_L", "BipedArm_A_Wrist_L", "LeftHandIK"},
    {"LeftLeg", "BipedLeg_A_Thigh_L", "BipedLeg_A_Ball_L", "LeftFootIK"},
    {"LeftIndex", "BipedHand_A_IndexBase_L", "BipedHand_A_IndexTip_L"},
    {"LeftMiddle", "BipedHand_A_MidBase_L", "BipedHand_A_MidTip_L"},
    {"LeftRing", "BipedHand_A_RingBase_L", "BipedHand_A_RingTip_L"},
    {"RightClavicle", "BipedArm_A_Clavicle_R", "BipedArm_A_Clavicle_R"},
    {"RightArm", "BipedArm_A_Shoulder_R", "BipedArm_A_Wrist_R", "RightHandIK"},
    {"RightLeg", "BipedLeg_A_Thigh_R", "BipedLeg_A_Ball_R", "RightFootIK"},
    {"RightIndex", "BipedHand_A_IndexBase_R", "BipedHand_A_IndexTip_R"},
    {"RightMiddle", "BipedHand_A_MidBase_R", "BipedHand_A_MidTip_R"},
    {"RightRing", "BipedHand_A_RingBase_R", "BipedHand_A_RingTip_R"},
};

} // namespace fortnite_amphibian_template
} // namespace

const RigTemplate& FortniteAmphibianTemplate() noexcept {
    static constexpr RigTemplate table{
        .name = "Fortnite Amphibian",
        .bones = fortnite_amphibian_template::Bones,
        .chains = fortnite_amphibian_template::Chains,
        .pelvisBone = "QuadSpine_A_Pelvis_C",
        .rootBone = "root",
    };
    return table;
}

} // namespace rocks
