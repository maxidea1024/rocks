#include "RigTemplateTables.h"

// Mixamo 뼈대다(UE IKRigAutoCharacterizer와 같은 표 — Docs/Design/IkRig 6.5절).
namespace rocks {
namespace {
namespace mixamo_template {

constexpr RigTemplateBone Bones[] = {
    {"Hips", -1},
    {"Spine", 0},
    {"Spine1", 1},
    {"Spine2", 2},
    {"Neck", 3},
    {"Head", 4},
    {"HeadTop_End", 5},
    {"RightShoulder", 3},
    {"RightArm", 7},
    {"RightForeArm", 8},
    {"RightHand", 9},
    {"RightHandThumb1", 10},
    {"RightHandThumb2", 11},
    {"RightHandThumb3", 12},
    {"RightHandThumb4", 13},
    {"RightHandIndex1", 10},
    {"RightHandIndex2", 15},
    {"RightHandIndex3", 16},
    {"RightHandIndex4", 17},
    {"RightHandMiddle1", 10},
    {"RightHandMiddle2", 19},
    {"RightHandMiddle3", 20},
    {"RightHandMiddle4", 21},
    {"RightHandRing1", 10},
    {"RightHandRing2", 23},
    {"RightHandRing3", 24},
    {"RightHandRing4", 25},
    {"RightHandPinky1", 10},
    {"RightHandPinky2", 27},
    {"RightHandPinky3", 28},
    {"RightHandPinky4", 29},
    {"LeftShoulder", 3},
    {"LeftArm", 31},
    {"LeftForeArm", 32},
    {"LeftHand", 33},
    {"LeftHandThumb1", 34},
    {"LeftHandThumb2", 35},
    {"LeftHandThumb3", 36},
    {"LeftHandThumb4", 37},
    {"LeftHandIndex1", 34},
    {"LeftHandIndex2", 39},
    {"LeftHandIndex3", 40},
    {"LeftHandIndex4", 41},
    {"LeftHandMiddle1", 34},
    {"LeftHandMiddle2", 43},
    {"LeftHandMiddle3", 44},
    {"LeftHandMiddle4", 45},
    {"LeftHandRing1", 34},
    {"LeftHandRing2", 47},
    {"LeftHandRing3", 48},
    {"LeftHandRing4", 49},
    {"LeftHandPinky1", 34},
    {"LeftHandPinky2", 51},
    {"LeftHandPinky3", 52},
    {"LeftHandPinky4", 53},
    {"RightUpLeg", 0},
    {"RightLeg", 55},
    {"RightFoot", 56},
    {"RightToeBase", 57},
    {"RightToe_End", 58},
    {"LeftUpLeg", 0},
    {"LeftLeg", 60},
    {"LeftFoot", 61},
    {"LeftToeBase", 62},
    {"LeftToe_End", 63},
};

constexpr RigTemplateChain Chains[] = {
    {"Spine", "Spine", "Spine2"},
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

} // namespace mixamo_template
} // namespace

const RigTemplate& MixamoTemplate() noexcept {
    static constexpr RigTemplate table{
        .name = "Mixamo",
        .bones = mixamo_template::Bones,
        .chains = mixamo_template::Chains,
        .settings = mixamo_template::Settings,
        .pelvisBone = "Hips",
    };
    return table;
}

} // namespace rocks
