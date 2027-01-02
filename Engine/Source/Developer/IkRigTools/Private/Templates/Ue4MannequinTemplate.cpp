#include "RigTemplateTables.h"

// UE4 Mannequin 뼈대다(UE IKRigAutoCharacterizer와 같은 표 — Docs/Design/IkRig 6.5절).
namespace rocks {
namespace {
namespace ue4_mannequin_template {

constexpr RigTemplateBone Bones[] = {
    {"root", -1},        {"pelvis", 0},       {"spine_01", 1},     {"spine_02", 2},
    {"spine_03", 3},     {"clavicle_l", 4},   {"upperarm_l", 5},   {"lowerarm_l", 6},
    {"hand_l", 7},       {"index_01_l", 8},   {"index_02_l", 9},   {"index_03_l", 10},
    {"middle_01_l", 8},  {"middle_02_l", 12}, {"middle_03_l", 13}, {"pinky_01_l", 8},
    {"pinky_02_l", 15},  {"pinky_03_l", 16},  {"ring_01_l", 8},    {"ring_02_l", 18},
    {"ring_03_l", 19},   {"thumb_01_l", 8},   {"thumb_02_l", 21},  {"thumb_03_l", 22},
    {"clavicle_r", 4},   {"upperarm_r", 24},  {"lowerarm_r", 25},  {"hand_r", 26},
    {"index_01_r", 27},  {"index_02_r", 28},  {"index_03_r", 29},  {"middle_01_r", 27},
    {"middle_02_r", 31}, {"middle_03_r", 32}, {"pinky_01_r", 27},  {"pinky_02_r", 34},
    {"pinky_03_r", 35},  {"ring_01_r", 27},   {"ring_02_r", 37},   {"ring_03_r", 38},
    {"thumb_01_r", 27},  {"thumb_02_r", 40},  {"thumb_03_r", 41},  {"neck_01", 4},
    {"head", 43},        {"thigh_l", 1},      {"calf_l", 45},      {"foot_l", 46},
    {"ball_l", 47},      {"thigh_r", 1},      {"calf_r", 49},      {"foot_r", 50},
    {"ball_r", 51},
};

constexpr RigTemplateChain Chains[] = {
    {"Spine", "spine_01", "spine_03"},
    {"Neck", "neck_01", "neck_01"},
    {"Head", "head", "head"},
    {"LeftLeg", "thigh_l", "foot_l", "LeftFootIK"},
    {"LeftFoot", "ball_l", "ball_l"},
    {"LeftClavicle", "clavicle_l", "clavicle_l"},
    {"LeftArm", "upperarm_l", "hand_l", "LeftHandIK"},
    {"LeftThumb", "thumb_01_l", "thumb_03_l"},
    {"LeftIndex", "index_01_l", "index_03_l"},
    {"LeftMiddle", "middle_01_l", "middle_03_l"},
    {"LeftRing", "ring_01_l", "ring_03_l"},
    {"LeftPinky", "pinky_01_l", "pinky_03_l"},
    {"RightLeg", "thigh_r", "foot_r", "RightFootIK"},
    {"RightFoot", "ball_r", "ball_r"},
    {"RightClavicle", "clavicle_r", "clavicle_r"},
    {"RightArm", "upperarm_r", "hand_r", "RightHandIK"},
    {"RightThumb", "thumb_01_r", "thumb_03_r"},
    {"RightIndex", "index_01_r", "index_03_r"},
    {"RightMiddle", "middle_01_r", "middle_03_r"},
    {"RightRing", "ring_01_r", "ring_03_r"},
    {"RightPinky", "pinky_01_r", "pinky_03_r"},
};

constexpr RigTemplateBoneSetting Settings[] = {
    {.bone = "pelvis", .rotationStiffness = 0.95f},
    {.bone = "clavicle_l", .rotationStiffness = 0.95f},
    {.bone = "clavicle_r", .rotationStiffness = 0.95f},
    {.bone = "foot_l", .rotationStiffness = 0.85f},
    {.bone = "foot_r", .rotationStiffness = 0.85f},
    {.bone = "calf_l", .preferredAngles = {0.0f, 0.0f, 90.0f}},
    {.bone = "calf_r", .preferredAngles = {0.0f, 0.0f, 90.0f}},
    {.bone = "lowerarm_l", .preferredAngles = {0.0f, 0.0f, 90.0f}},
    {.bone = "lowerarm_r", .preferredAngles = {0.0f, 0.0f, 90.0f}},
    {.bone = "spine_03", .isExcluded = true},
};

} // namespace ue4_mannequin_template
} // namespace

const RigTemplate& Ue4MannequinTemplate() noexcept {
    static constexpr RigTemplate table{
        .name = "UE4 Mannequin",
        .bones = ue4_mannequin_template::Bones,
        .chains = ue4_mannequin_template::Chains,
        .settings = ue4_mannequin_template::Settings,
        .pelvisBone = "pelvis",
        .rootBone = "root",
    };
    return table;
}

} // namespace rocks
