#include "RigTemplateTables.h"

// Advanced Skeleton 뼈대다(UE IKRigAutoCharacterizer와 같은 표 — Docs/Design/IkRig 6.5절).
namespace rocks {
namespace {
namespace advanced_skeleton_template {

constexpr RigTemplateBone Bones[] = {
    {"Root_M", -1},          {"Hip_R", 0},
    {"HipPart1_R", 1},       {"HipPart2_R", 2},
    {"Knee_R", 3},           {"Ankle_R", 4},
    {"Toes_R", 5},           {"RootPart1_M", 0},
    {"RootPart2_M", 7},      {"Spine1_M", 8},
    {"Spine1Part1_M", 9},    {"Spine1Part2_M", 10},
    {"Chest_M", 11},         {"Neck_M", 12},
    {"NeckPart1_M", 13},     {"NeckPart2_M", 14},
    {"Head_M", 15},          {"Scapula_R", 12},
    {"Shoulder_R", 17},      {"ShoulderPart1_R", 18},
    {"ShoulderPart2_R", 19}, {"Elbow_R", 20},
    {"ElbowPart1_R", 21},    {"ElbowPart2_R", 22},
    {"Wrist_R", 23},         {"MiddleFinger1_R", 24},
    {"MiddleFinger2_R", 25}, {"MiddleFinger3_R", 26},
    {"MiddleFinger4_R", 27}, {"ThumbFinger1_R", 24},
    {"ThumbFinger2_R", 29},  {"ThumbFinger3_R", 30},
    {"ThumbFinger4_R", 31},  {"IndexFinger1_R", 24},
    {"IndexFinger2_R", 33},  {"IndexFinger3_R", 34},
    {"IndexFinger4_R", 35},  {"Cup_R", 24},
    {"PinkyFinger1_R", 37},  {"PinkyFinger2_R", 38},
    {"PinkyFinger3_R", 39},  {"PinkyFinger4_R", 40},
    {"RingFinger1_R", 37},   {"RingFinger2_R", 42},
    {"RingFinger3_R", 43},   {"RingFinger4_R", 44},
    {"Scapula_L", 12},       {"Shoulder_L", 46},
    {"ShoulderPart1_L", 47}, {"ShoulderPart2_L", 48},
    {"Elbow_L", 49},         {"ElbowPart1_L", 50},
    {"ElbowPart2_L", 51},    {"Wrist_L", 52},
    {"MiddleFinger1_L", 53}, {"MiddleFinger2_L", 54},
    {"MiddleFinger3_L", 55}, {"MiddleFinger4_L", 56},
    {"ThumbFinger1_L", 53},  {"ThumbFinger2_L", 58},
    {"ThumbFinger3_L", 59},  {"ThumbFinger4_L", 60},
    {"IndexFinger1_L", 53},  {"IndexFinger2_L", 62},
    {"IndexFinger3_L", 63},  {"IndexFinger4_L", 64},
    {"Cup_L", 53},           {"PinkyFinger1_L", 66},
    {"PinkyFinger2_L", 67},  {"PinkyFinger3_L", 68},
    {"PinkyFinger4_L", 69},  {"RingFinger1_L", 66},
    {"RingFinger2_L", 71},   {"RingFinger3_L", 72},
    {"RingFinger4_L", 73},   {"Hip_L", 0},
    {"HipPart1_L", 75},      {"HipPart2_L", 76},
    {"Knee_L", 77},          {"Ankle_L", 78},
    {"Toes_L", 79},
};

constexpr RigTemplateChain Chains[] = {
    {"Spine", "RootPart1_M", "Chest_M"},
    {"Neck", "Neck_M", "NeckPart2_M"},
    {"Head", "Head_M", "Head_M"},
    {"LeftLeg", "Hip_L", "Ankle_L", "LeftFootIK"},
    {"LeftFoot", "Toes_L", "Toes_L"},
    {"LeftClavicle", "Scapula_L", "Scapula_L"},
    {"LeftArm", "Shoulder_L", "Wrist_L", "LeftHandIK"},
    {"LeftThumb", "ThumbFinger2_L", "ThumbFinger4_L"},
    {"LeftIndex", "IndexFinger1_L", "IndexFinger3_L"},
    {"LeftMiddle", "MiddleFinger1_L", "MiddleFinger3_L"},
    {"LeftRing", "RingFinger1_L", "RingFinger3_L"},
    {"LeftPinky", "PinkyFinger1_L", "PinkyFinger3_L"},
    {"LeftPinkyMetacarpal", "Cup_L", "Cup_L"},
    {"RightLeg", "Hip_R", "Ankle_R", "RightFootIK"},
    {"RightFoot", "Toes_R", "Toes_R"},
    {"RightClavicle", "Scapula_R", "Scapula_R"},
    {"RightArm", "Shoulder_R", "Wrist_R", "RightHandIK"},
    {"RightThumb", "ThumbFinger2_R", "ThumbFinger4_R"},
    {"RightIndex", "IndexFinger1_R", "IndexFinger3_R"},
    {"RightMiddle", "MiddleFinger1_R", "MiddleFinger3_R"},
    {"RightRing", "RingFinger1_R", "RingFinger3_R"},
    {"RightPinky", "PinkyFinger1_R", "PinkyFinger3_R"},
    {"RightPinkyMetacarpal", "Cup_R", "Cup_R"},
};

constexpr RigTemplateBoneSetting Settings[] = {
    {.bone = "Root_M", .rotationStiffness = 0.95f},
    {.bone = "Scapula_L", .rotationStiffness = 0.95f},
    {.bone = "Scapula_R", .rotationStiffness = 0.95f},
    {.bone = "Ankle_L", .rotationStiffness = 0.85f},
    {.bone = "Ankle_R", .rotationStiffness = 0.85f},
    {.bone = "Knee_L", .preferredAngles = {0.0f, 0.0f, 90.0f}},
    {.bone = "Knee_R", .preferredAngles = {0.0f, 0.0f, 90.0f}},
    {.bone = "Elbow_L", .preferredAngles = {0.0f, 0.0f, -90.0f}},
    {.bone = "Elbow_R", .preferredAngles = {0.0f, 0.0f, -90.0f}},
    {.bone = "ShoulderPart1_L", .isExcluded = true},
    {.bone = "ShoulderPart2_L", .isExcluded = true},
    {.bone = "ElbowPart1_L", .isExcluded = true},
    {.bone = "ElbowPart2_L", .isExcluded = true},
    {.bone = "HipPart1_L", .isExcluded = true},
    {.bone = "HipPart2_L", .isExcluded = true},
    {.bone = "ShoulderPart1_R", .isExcluded = true},
    {.bone = "ShoulderPart2_R", .isExcluded = true},
    {.bone = "ElbowPart1_R", .isExcluded = true},
    {.bone = "ElbowPart2_R", .isExcluded = true},
    {.bone = "HipPart1_R", .isExcluded = true},
    {.bone = "HipPart2_R", .isExcluded = true},
};

} // namespace advanced_skeleton_template
} // namespace

const RigTemplate& AdvancedSkeletonTemplate() noexcept {
    static constexpr RigTemplate table{
        .name = "Advanced Skeleton",
        .bones = advanced_skeleton_template::Bones,
        .chains = advanced_skeleton_template::Chains,
        .settings = advanced_skeleton_template::Settings,
        .pelvisBone = "Root_M",
    };
    return table;
}

} // namespace rocks
