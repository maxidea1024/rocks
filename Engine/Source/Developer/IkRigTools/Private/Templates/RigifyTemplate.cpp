#include "RigTemplateTables.h"

// Blender Rigify 뼈대다(UE IKRigAutoCharacterizer와 같은 표 — Docs/Design/IkRig 6.5절).
namespace rocks {
namespace {
namespace rigify_template {

constexpr RigTemplateBone Bones[] = {
    {"metarig", -1},       {"spine", 0},          {"pelvis_L", 1},       {"pelvis_R", 1},
    {"spine_001", 1},      {"spine_002", 4},      {"spine_003", 5},      {"breast_L", 6},
    {"breast_R", 6},       {"shoulder_L", 6},     {"upper_arm_L", 9},    {"forearm_L", 10},
    {"hand_L", 11},        {"palm_01_L", 12},     {"f_index_01_L", 13},  {"f_index_02_L", 14},
    {"f_index_03_L", 15},  {"thumb_01_L", 13},    {"thumb_02_L", 17},    {"thumb_03_L", 18},
    {"palm_02_L", 12},     {"f_middle_01_L", 20}, {"f_middle_02_L", 21}, {"f_middle_03_L", 22},
    {"palm_03_L", 12},     {"f_ring_01_L", 24},   {"f_ring_02_L", 25},   {"f_ring_03_L", 26},
    {"palm_04_L", 12},     {"f_pinky_01_L", 28},  {"f_pinky_02_L", 29},  {"f_pinky_03_L", 30},
    {"shoulder_R", 6},     {"upper_arm_R", 32},   {"forearm_R", 33},     {"hand_R", 34},
    {"palm_01_R", 35},     {"f_index_01_R", 36},  {"f_index_02_R", 37},  {"f_index_03_R", 38},
    {"thumb_01_R", 36},    {"thumb_02_R", 40},    {"thumb_03_R", 41},    {"palm_02_R", 35},
    {"f_middle_01_R", 43}, {"f_middle_02_R", 44}, {"f_middle_03_R", 45}, {"palm_03_R", 35},
    {"f_ring_01_R", 47},   {"f_ring_02_R", 48},   {"f_ring_03_R", 49},   {"palm_04_R", 35},
    {"f_pinky_01_R", 51},  {"f_pinky_02_R", 52},  {"f_pinky_03_R", 53},  {"spine_004", 6},
    {"spine_005", 55},     {"spine_006", 56},     {"face", 57},          {"thigh_L", 1},
    {"shin_L", 59},        {"foot_L", 60},        {"heel_02_L", 61},     {"toe_L", 61},
    {"thigh_R", 1},        {"shin_R", 64},        {"foot_R", 65},        {"heel_02_R", 66},
    {"toe_R", 66},
};

constexpr RigTemplateChain Chains[] = {
    {"Spine", "spine_001", "spine_003"},
    {"Neck", "spine_004", "spine_005"},
    {"Head", "spine_006", "spine_006"},
    {"LeftLeg", "thigh_L", "foot_L", "LeftFootIK"},
    {"LeftFoot", "toe_L", "toe_L"},
    {"LeftClavicle", "shoulder_L", "shoulder_L"},
    {"LeftArm", "upper_arm_L", "hand_L", "LeftHandIK"},
    {"LeftThumb", "thumb_01_L", "thumb_03_L"},
    {"LeftIndex", "f_index_01_L", "f_index_03_L"},
    {"LeftMiddle", "f_middle_01_L", "f_middle_03_L"},
    {"LeftRing", "f_ring_01_L", "f_ring_03_L"},
    {"LeftPinky", "f_pinky_01_L", "f_pinky_03_L"},
    {"LeftIndexMetacarpal", "palm_01_L", "palm_01_L"},
    {"LeftMiddleMetacarpal", "palm_02_L", "palm_02_L"},
    {"LeftRingMetacarpal", "palm_03_L", "palm_03_L"},
    {"LeftPinkyMetacarpal", "palm_04_L", "palm_04_L"},
    {"RightLeg", "thigh_R", "foot_R", "RightFootIK"},
    {"RightFoot", "toe_R", "toe_R"},
    {"RightClavicle", "shoulder_R", "shoulder_R"},
    {"RightArm", "upper_arm_R", "hand_R", "RightHandIK"},
    {"RightThumb", "thumb_01_R", "thumb_03_R"},
    {"RightIndex", "f_index_01_R", "f_index_03_R"},
    {"RightMiddle", "f_middle_01_R", "f_middle_03_R"},
    {"RightRing", "f_ring_01_R", "f_ring_03_R"},
    {"RightPinky", "f_pinky_01_R", "f_pinky_03_R"},
    {"RightIndexMetacarpal", "palm_01_R", "palm_01_R"},
    {"RightMiddleMetacarpal", "palm_02_R", "palm_02_R"},
    {"RightRingMetacarpal", "palm_03_R", "palm_03_R"},
    {"RightPinkyMetacarpal", "palm_04_R", "palm_04_R"},
};

constexpr RigTemplateBoneSetting Settings[] = {
    {.bone = "spine", .rotationStiffness = 0.95f},
    {.bone = "shoulder_L", .rotationStiffness = 0.95f},
    {.bone = "shoulder_R", .rotationStiffness = 0.95f},
    {.bone = "foot_L", .rotationStiffness = 0.85f},
    {.bone = "foot_R", .rotationStiffness = 0.85f},
    {.bone = "shin_L", .preferredAngles = {0.0f, 0.0f, 90.0f}},
    {.bone = "shin_R", .preferredAngles = {0.0f, 0.0f, 90.0f}},
    {.bone = "forearm_L", .preferredAngles = {0.0f, 0.0f, 90.0f}},
    {.bone = "forearm_R", .preferredAngles = {0.0f, 0.0f, 90.0f}},
    {.bone = "spine_003", .isExcluded = true},
};

} // namespace rigify_template
} // namespace

const RigTemplate& RigifyTemplate() noexcept {
    static constexpr RigTemplate table{
        .name = "Blender Rigify",
        .bones = rigify_template::Bones,
        .chains = rigify_template::Chains,
        .settings = rigify_template::Settings,
        .pelvisBone = "spine",
        .rootBone = "metarig",
    };
    return table;
}

} // namespace rocks
