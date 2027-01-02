#include "RigTemplateTables.h"

// HumanIK / Motionbuilder 뼈대다(UE IKRigAutoCharacterizer와 같은 표 — Docs/Design/IkRig 6.5절).
namespace rocks {
namespace {
namespace human_ik_template {

constexpr RigTemplateBone Bones[] = {
    {"Hips", -1},
    {"LeftUpLeg", 0},
    {"LeftLeg", 1},
    {"LeftFoot", 2},
    {"LeftToeBase", 3},
    {"Spine", 0},
    {"Spine1", 5},
    {"Spine2", 6},
    {"Spine3", 7},
    {"Neck", 8},
    {"Head", 9},
    {"LeftShoulder", 8},
    {"LeftArm", 11},
    {"LeftForeArm", 12},
    {"LeftHand", 13},
    {"LeftHandThumb1", 14},
    {"LeftHandThumb2", 15},
    {"LeftHandThumb3", 16},
    {"LeftHandAttach", 14},
    {"LeftFingerBase", 14},
    {"LeftHandMiddle1", 19},
    {"LeftHandMiddle2", 20},
    {"LeftHandMiddle3", 21},
    {"LeftHandIndex1", 19},
    {"LeftHandIndex2", 23},
    {"LeftHandIndex3", 24},
    {"LeftHandRing1", 19},
    {"LeftHandRing2", 26},
    {"LeftHandRing3", 27},
    {"LeftHandPinky1", 19},
    {"LeftHandPinky2", 29},
    {"LeftHandPinky3", 30},
    {"RightShoulder", 8},
    {"RightArm", 32},
    {"RightForeArm", 33},
    {"RightHand", 34},
    {"RightHandThumb1", 35},
    {"RightHandThumb2", 36},
    {"RightHandThumb3", 37},
    {"RightHandAttach", 35},
    {"RightFingerBase", 35},
    {"RightHandMiddle1", 40},
    {"RightHandMiddle2", 41},
    {"RightHandMiddle3", 42},
    {"RightHandIndex1", 40},
    {"RightHandIndex2", 44},
    {"RightHandIndex3", 45},
    {"RightHandRing1", 40},
    {"RightHandRing2", 47},
    {"RightHandRing3", 48},
    {"RightHandPinky1", 40},
    {"RightHandPinky2", 50},
    {"RightHandPinky3", 51},
    {"RightUpLeg", 0},
    {"RightLeg", 53},
    {"RightFoot", 54},
    {"RightToeBase", 55},
};

constexpr RigTemplateChain Chains[] = {
    {"Spine", "Spine", "Spine3"},
    {"Neck", "Neck", "Neck"},
    {"Head", "Head", "Head"},
    {"LeftLeg", "LeftUpLeg", "LeftFoot", "LeftFootIK"},
    {"LeftFoot", "LeftToeBase", "LeftToeBase"},
    {"LeftClavicle", "LeftShoulder", "LeftShoulder"},
    {"LeftArm", "LeftArm", "LeftHand", "LeftHandIK"},
    {"LeftThumb", "LeftHandThumb1", "LeftHandThumb3"},
    {"LeftIndex", "LeftHandIndex1", "LeftHandIndex3"},
    {"LeftMiddle", "LeftHandMiddle1", "LeftHandMiddle3"},
    {"LeftRing", "LeftHandRing1", "LeftHandRing3"},
    {"LeftPinky", "LeftHandPinky1", "LeftHandPinky3"},
    {"RightLeg", "RightUpLeg", "RightFoot", "RightFootIK"},
    {"RightFoot", "RightToeBase", "RightToeBase"},
    {"RightClavicle", "RightShoulder", "RightShoulder"},
    {"RightArm", "RightArm", "RightHand", "RightHandIK"},
    {"RightThumb", "RightHandThumb1", "RightHandThumb3"},
    {"RightIndex", "RightHandIndex1", "RightHandIndex3"},
    {"RightMiddle", "RightHandMiddle1", "RightHandMiddle3"},
    {"RightRing", "RightHandRing1", "RightHandRing3"},
    {"RightPinky", "RightHandPinky1", "RightHandPinky3"},
};

constexpr RigTemplateBoneSetting Settings[] = {
    {.bone = "Hips", .rotationStiffness = 0.95f},
    {.bone = "LeftShoulder", .rotationStiffness = 0.95f},
    {.bone = "RightShoulder", .rotationStiffness = 0.95f},
    {.bone = "LeftFoot", .rotationStiffness = 0.85f},
    {.bone = "RightFoot", .rotationStiffness = 0.85f},
    {.bone = "LeftLeg", .preferredAngles = {0.0f, -90.0f, 0.0f}},
    {.bone = "RightLeg", .preferredAngles = {0.0f, -90.0f, 0.0f}},
    {.bone = "LeftForeArm", .preferredAngles = {0.0f, 90.0f, 0.0f}},
    {.bone = "RightForeArm", .preferredAngles = {0.0f, 90.0f, 0.0f}},
    {.bone = "Spine3", .isExcluded = true},
};

} // namespace human_ik_template
} // namespace

const RigTemplate& HumanIkTemplate() noexcept {
    static constexpr RigTemplate table{
        .name = "HumanIK / Motionbuilder",
        .bones = human_ik_template::Bones,
        .chains = human_ik_template::Chains,
        .settings = human_ik_template::Settings,
        .pelvisBone = "Hips",
    };
    return table;
}

} // namespace rocks
