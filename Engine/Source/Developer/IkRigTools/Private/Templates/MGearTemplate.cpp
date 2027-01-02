#include "RigTemplateTables.h"

// mGear 뼈대다(UE IKRigAutoCharacterizer와 같은 표 — Docs/Design/IkRig 6.5절).
// UE의 표는 루트를 없는 본(Reference)으로 적는다. 첫 본으로 고쳤다.
namespace rocks {
namespace {
namespace mgear_template {

constexpr RigTemplateBone Bones[] = {
    {"root_C0_0_jnt", -1},       {"spine_C0_pelvis_jnt", 0},   {"spine_C0_01_jnt", 1},
    {"spine_C0_02_jnt", 2},      {"spine_C0_03_jnt", 3},       {"spine_C0_04_jnt", 4},
    {"spine_C0_05_jnt", 5},      {"neck_C0_01_jnt", 6},        {"neck_C0_02_jnt", 7},
    {"neck_C0_head_jnt", 8},     {"headBendNose_C0_0_jnt", 9}, {"headBendJaw_C0_0_jnt", 10},
    {"jaw_C0_0_jnt", 11},        {"shoulder_L0_0_jnt", 6},     {"arm_L0_upperarm_jnt", 13},
    {"arm_L0_lowerarm_jnt", 14}, {"arm_L0_hand_jnt", 15},      {"thumb_L0_0_jnt", 16},
    {"thumb_L0_1_jnt", 17},      {"thumb_L0_2_jnt", 18},       {"meta_L0_0_jnt", 16},
    {"finger_L0_0_jnt", 20},     {"finger_L0_1_jnt", 21},      {"finger_L0_2_jnt", 22},
    {"meta_L0_1_jnt", 16},       {"finger_L1_0_jnt", 24},      {"finger_L1_1_jnt", 25},
    {"finger_L1_2_jnt", 26},     {"meta_L0_2_jnt", 16},        {"finger_L2_0_jnt", 28},
    {"finger_L2_1_jnt", 29},     {"finger_L2_2_jnt", 30},      {"meta_L0_3_jnt", 16},
    {"finger_L3_0_jnt", 32},     {"finger_L3_1_jnt", 33},      {"finger_L3_2_jnt", 34},
    {"shoulder_R0_0_jnt", 6},    {"arm_R0_upperarm_jnt", 36},  {"arm_R0_lowerarm_jnt", 37},
    {"arm_R0_hand_jnt", 38},     {"thumb_R0_0_jnt", 39},       {"thumb_R0_1_jnt", 40},
    {"thumb_R0_2_jnt", 41},      {"meta_R0_0_jnt", 39},        {"finger_R0_0_jnt", 43},
    {"finger_R0_1_jnt", 44},     {"finger_R0_2_jnt", 45},      {"meta_R0_1_jnt", 39},
    {"finger_R1_0_jnt", 47},     {"finger_R1_1_jnt", 48},      {"finger_R1_2_jnt", 49},
    {"meta_R0_2_jnt", 39},       {"finger_R2_0_jnt", 51},      {"finger_R2_1_jnt", 52},
    {"finger_R2_2_jnt", 53},     {"meta_R0_3_jnt", 39},        {"finger_R3_0_jnt", 55},
    {"finger_R3_1_jnt", 56},     {"finger_R3_2_jnt", 57},      {"leg_L0_thigh_jnt", 1},
    {"leg_L0_calf_jnt", 59},     {"leg_L0_foot_jnt", 60},      {"foot_L0_ball_jnt", 61},
    {"leg_R0_thigh_jnt", 1},     {"leg_R0_calf_jnt", 63},      {"leg_R0_foot_jnt", 64},
    {"foot_R0_ball_jnt", 65},    {"ik_hand_root_C0_0_jnt", 0}, {"ik_hand_gun_C0_0_jnt", 67},
    {"ik_hand_L0_0_jnt", 68},    {"ik_hand_R0_0_jnt", 68},     {"ik_foot_root_C0_0_jnt", 0},
    {"ik_foot_L0_0_jnt", 71},    {"ik_foot_R0_0_jnt", 71},
};

constexpr RigTemplateChain Chains[] = {
    {"Spine", "spine_C0_01_jnt", "spine_C0_05_jnt"},
    {"Neck", "neck_C0_01_jnt", "neck_C0_02_jnt"},
    {"Head", "neck_C0_head_jnt", "neck_C0_head_jnt"},
    {"LeftLeg", "leg_L0_thigh_jnt", "leg_L0_foot_jnt", "LeftFootIK"},
    {"LeftFoot", "foot_L0_ball_jnt", "foot_L0_ball_jnt"},
    {"LeftClavicle", "shoulder_L0_0_jnt", "shoulder_L0_0_jnt"},
    {"LeftArm", "arm_L0_upperarm_jnt", "arm_L0_hand_jnt", "LeftHandIK"},
    {"LeftThumb", "thumb_L0_0_jnt", "thumb_L0_2_jnt"},
    {"LeftIndex", "finger_L0_0_jnt", "finger_L0_2_jnt"},
    {"LeftMiddle", "finger_L1_0_jnt", "finger_L1_2_jnt"},
    {"LeftRing", "finger_L2_0_jnt", "finger_L2_2_jnt"},
    {"LeftPinky", "finger_L3_0_jnt", "finger_L3_2_jnt"},
    {"LeftIndexMetacarpal", "meta_L0_0_jnt", "meta_L0_0_jnt"},
    {"LeftMiddleMetacarpal", "meta_L0_1_jnt", "meta_L0_1_jnt"},
    {"LeftRingMetacarpal", "meta_L0_2_jnt", "meta_L0_2_jnt"},
    {"LeftPinkyMetacarpal", "meta_L0_3_jnt", "meta_L0_3_jnt"},
    {"RightLeg", "leg_R0_thigh_jnt", "leg_R0_foot_jnt", "RightFootIK"},
    {"RightFoot", "foot_R0_ball_jnt", "foot_R0_ball_jnt"},
    {"RightClavicle", "shoulder_R0_0_jnt", "shoulder_R0_0_jnt"},
    {"RightArm", "arm_R0_upperarm_jnt", "arm_R0_hand_jnt", "RightHandIK"},
    {"RightThumb", "thumb_R0_0_jnt", "thumb_R0_2_jnt"},
    {"RightIndex", "finger_R0_0_jnt", "finger_R0_2_jnt"},
    {"RightMiddle", "finger_R1_0_jnt", "finger_R1_2_jnt"},
    {"RightRing", "finger_R2_0_jnt", "finger_R2_2_jnt"},
    {"RightPinky", "finger_R3_0_jnt", "finger_R3_2_jnt"},
    {"RightIndexMetacarpal", "meta_R0_0_jnt", "meta_R0_0_jnt"},
    {"RightMiddleMetacarpal", "meta_R0_1_jnt", "meta_R0_1_jnt"},
    {"RightRingMetacarpal", "meta_R0_2_jnt", "meta_R0_2_jnt"},
    {"RightPinkyMetacarpal", "meta_R0_3_jnt", "meta_R0_3_jnt"},
};

constexpr RigTemplateBoneSetting Settings[] = {
    {.bone = "spine_C0_pelvis_jnt", .rotationStiffness = 0.95f},
    {.bone = "shoulder_L0_0_jnt", .rotationStiffness = 0.95f},
    {.bone = "shoulder_R0_0_jnt", .rotationStiffness = 0.95f},
    {.bone = "leg_L0_foot_jnt", .rotationStiffness = 0.85f},
    {.bone = "leg_R0_foot_jnt", .rotationStiffness = 0.85f},
    {.bone = "leg_L0_calf_jnt", .preferredAngles = {0.0f, 0.0f, 90.0f}},
    {.bone = "leg_R0_calf_jnt", .preferredAngles = {0.0f, 0.0f, 90.0f}},
    {.bone = "arm_L0_lowerarm_jnt", .preferredAngles = {0.0f, 0.0f, 90.0f}},
    {.bone = "arm_R0_lowerarm_jnt", .preferredAngles = {0.0f, 0.0f, 90.0f}},
    {.bone = "spine_C0_05_jnt", .isExcluded = true},
};

} // namespace mgear_template
} // namespace

const RigTemplate& MGearTemplate() noexcept {
    static constexpr RigTemplate table{
        .name = "mGear",
        .bones = mgear_template::Bones,
        .chains = mgear_template::Chains,
        .settings = mgear_template::Settings,
        .pelvisBone = "spine_C0_pelvis_jnt",
        .rootBone = "root_C0_0_jnt",
    };
    return table;
}

} // namespace rocks
