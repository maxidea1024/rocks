#include "RigTemplateTables.h"

// Reallusion Character Creator 4 뼈대다(UE IKRigAutoCharacterizer와 같은 표 —
// Docs/Design/IkRig 6.5절).
namespace rocks {
namespace {
namespace character_creator4_template {

constexpr RigTemplateBone Bones[] = {
    {"BoneRoot", -1},      {"Hip", 0},
    {"Pelvis", 1},         {"L_Thigh", 2},
    {"L_Calf", 3},         {"L_Foot", 4},
    {"L_ToeBase", 5},      {"L_PinkyToe1", 6},
    {"L_RingToe1", 6},     {"L_MidToe1", 6},
    {"L_IndexToe1", 6},    {"L_BigToe1", 6},
    {"L_ThighTwist01", 3}, {"L_ThighTwist02", 12},
    {"R_Thigh", 2},        {"R_Calf", 14},
    {"R_Foot", 15},        {"R_ToeBase", 16},
    {"R_BigToe1", 17},     {"R_PinkyToe1", 17},
    {"R_RingToe1", 17},    {"R_IndexToe1", 17},
    {"R_MidToe1", 17},     {"Waist", 1},
    {"Spine01", 23},       {"Spine02", 24},
    {"NeckTwist01", 25},   {"NeckTwist02", 26},
    {"Head", 27},          {"L_Clavicle", 25},
    {"L_Upperarm", 29},    {"L_Forearm", 30},
    {"L_Hand", 31},        {"L_Pinky1", 32},
    {"L_Pinky2", 33},      {"L_Pinky3", 34},
    {"L_Ring1", 32},       {"L_Ring2", 36},
    {"L_Ring3", 37},       {"L_Mid1", 32},
    {"L_Mid2", 39},        {"L_Mid3", 40},
    {"L_Index1", 32},      {"L_Index2", 42},
    {"L_Index3", 43},      {"L_Thumb1", 32},
    {"L_Thumb2", 45},      {"L_Thumb3", 46},
    {"R_Clavicle", 25},    {"R_Upperarm", 48},
    {"R_Forearm", 49},     {"R_Hand", 50},
    {"R_Ring1", 51},       {"R_Ring2", 52},
    {"R_Ring3", 53},       {"R_Mid1", 51},
    {"R_Mid2", 55},        {"R_Mid3", 56},
    {"R_Thumb1", 51},      {"R_Thumb2", 58},
    {"R_Thumb3", 59},      {"R_Index1", 51},
    {"R_Index2", 61},      {"R_Index3", 62},
    {"R_Pinky1", 51},      {"R_Pinky2", 64},
    {"R_Pinky3", 65},
};

constexpr RigTemplateChain Chains[] = {
    {"Spine", "Waist", "Spine02"},
    {"Neck", "NeckTwist01", "NeckTwist02"},
    {"Head", "Head", "Head"},
    {"LeftLeg", "L_Thigh", "L_Foot", "LeftFootIK"},
    {"LeftFoot", "L_ToeBase", "L_ToeBase"},
    {"LeftClavicle", "L_Clavicle", "L_Clavicle"},
    {"LeftArm", "L_Upperarm", "L_Hand", "LeftHandIK"},
    {"LeftThumb", "L_Thumb1", "L_Thumb3"},
    {"LeftIndex", "L_Index1", "L_Index3"},
    {"LeftMiddle", "L_Mid1", "L_Mid3"},
    {"LeftRing", "L_Ring1", "L_Ring3"},
    {"LeftPinky", "L_Pinky1", "L_Pinky3"},
    {"LeftBigToe", "L_BigToe1", "L_BigToe1"},
    {"LeftIndexToe", "L_IndexToe1", "L_IndexToe1"},
    {"LeftMiddleToe", "L_MidToe1", "L_MidToe1"},
    {"LeftRingToe", "L_RingToe1", "L_RingToe1"},
    {"LeftPinkyToe", "L_PinkyToe1", "L_PinkyToe1"},
    {"RightLeg", "R_Thigh", "R_Foot", "RightFootIK"},
    {"RightFoot", "R_ToeBase", "R_ToeBase"},
    {"RightClavicle", "R_Clavicle", "R_Clavicle"},
    {"RightArm", "R_Upperarm", "R_Hand", "RightHandIK"},
    {"RightThumb", "R_Thumb1", "R_Thumb3"},
    {"RightIndex", "R_Index1", "R_Index3"},
    {"RightMiddle", "R_Mid1", "R_Mid3"},
    {"RightRing", "R_Ring1", "R_Ring3"},
    {"RightPinky", "R_Pinky1", "R_Pinky3"},
    {"RightBigToe", "R_BigToe1", "R_BigToe1"},
    {"RightIndexToe", "R_IndexToe1", "R_IndexToe1"},
    {"RightMiddleToe", "R_MidToe1", "R_MidToe1"},
    {"RightRingToe", "R_RingToe1", "R_RingToe1"},
    {"RightPinkyToe", "R_PinkyToe1", "R_PinkyToe1"},
};

constexpr RigTemplateBoneSetting Settings[] = {
    {.bone = "Hip", .rotationStiffness = 0.95f},
    {.bone = "L_Clavicle", .rotationStiffness = 0.95f},
    {.bone = "R_Clavicle", .rotationStiffness = 0.95f},
    {.bone = "L_Foot", .rotationStiffness = 0.85f},
    {.bone = "R_Foot", .rotationStiffness = 0.85f},
    {.bone = "L_Calf", .preferredAngles = {-90.0f, 0.0f, 0.0f}},
    {.bone = "R_Calf", .preferredAngles = {-90.0f, 0.0f, 0.0f}},
    {.bone = "L_Forearm", .preferredAngles = {90.0f, 0.0f, 0.0f}},
    {.bone = "R_Forearm", .preferredAngles = {90.0f, 0.0f, 0.0f}},
    {.bone = "Pelvis", .isExcluded = true},
};

} // namespace character_creator4_template
} // namespace

const RigTemplate& CharacterCreator4Template() noexcept {
    static constexpr RigTemplate table{
        .name = "Reallusion Character Creator 4",
        .bones = character_creator4_template::Bones,
        .chains = character_creator4_template::Chains,
        .settings = character_creator4_template::Settings,
        .pelvisBone = "Hip",
        .rootBone = "BoneRoot",
    };
    return table;
}

} // namespace rocks
