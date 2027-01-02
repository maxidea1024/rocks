#include "RigTemplateTables.h"

// Xsens 뼈대다(UE IKRigAutoCharacterizer와 같은 표 — Docs/Design/IkRig 6.5절).
namespace rocks {
namespace {
namespace xsens_template {

constexpr RigTemplateBone Bones[] = {
    {"Reference", -1},
    {"Hips", 0},
    {"RightUpLeg", 1},
    {"RightLeg", 2},
    {"RightFoot", 3},
    {"RightToeBase", 4},
    {"LeftUpLeg", 1},
    {"LeftLeg", 6},
    {"LeftFoot", 7},
    {"LeftToeBase", 8},
    {"Spine", 1},
    {"Spine1", 10},
    {"Spine2", 11},
    {"Spine3", 12},
    {"LeftShoulder", 13},
    {"LeftArm", 14},
    {"LeftForeArm", 15},
    {"LeftHand", 16},
    {"LeftHandThumb1", 17},
    {"LeftHandThumb2", 18},
    {"LeftHandThumb3", 19},
    {"LeftHandIndex1", 17},
    {"LeftHandIndex2", 21},
    {"LeftHandIndex3", 22},
    {"LeftHandMiddle1", 17},
    {"LeftHandMiddle2", 24},
    {"LeftHandMiddle3", 25},
    {"LeftHandRing1", 17},
    {"LeftHandRing2", 27},
    {"LeftHandRing3", 28},
    {"LeftHandPinky1", 17},
    {"LeftHandPinky2", 30},
    {"LeftHandPinky3", 31},
    {"RightShoulder", 13},
    {"RightArm", 33},
    {"RightForeArm", 34},
    {"RightHand", 35},
    {"RightHandThumb1", 36},
    {"RightHandThumb2", 37},
    {"RightHandThumb3", 38},
    {"RightHandIndex1", 36},
    {"RightHandIndex2", 40},
    {"RightHandIndex3", 41},
    {"RightHandMiddle1", 36},
    {"RightHandMiddle2", 43},
    {"RightHandMiddle3", 44},
    {"RightHandRing1", 36},
    {"RightHandRing2", 46},
    {"RightHandRing3", 47},
    {"RightHandPinky1", 36},
    {"RightHandPinky2", 49},
    {"RightHandPinky3", 50},
    {"Neck", 13},
    {"Head", 52},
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
    {.bone = "LeftLeg", .preferredAngles = {90.0f, 0.0f, 0.0f}},
    {.bone = "RightLeg", .preferredAngles = {90.0f, 0.0f, 0.0f}},
    {.bone = "LeftForeArm", .preferredAngles = {0.0f, 90.0f, 0.0f}},
    {.bone = "RightForeArm", .preferredAngles = {0.0f, -90.0f, 0.0f}},
};

} // namespace xsens_template
} // namespace

const RigTemplate& XsensTemplate() noexcept {
    static constexpr RigTemplate table{
        .name = "Xsens",
        .bones = xsens_template::Bones,
        .chains = xsens_template::Chains,
        .settings = xsens_template::Settings,
        .pelvisBone = "Hips",
        .rootBone = "Reference",
    };
    return table;
}

} // namespace rocks
