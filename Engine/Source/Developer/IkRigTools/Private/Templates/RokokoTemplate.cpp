#include "RigTemplateTables.h"

// Rokoko 뼈대다(UE IKRigAutoCharacterizer와 같은 표 — Docs/Design/IkRig 6.5절).
// UE의 표는 발의 뻣뻣한 정도를 손에 적는다. 발로 고쳤다. 무릎의 선호 각도는 없는 본에 적혀 있어
// 옮기지 않았다. 부호가 맞는지 확인할 뼈대가 없다.
namespace rocks {
namespace {
namespace rokoko_template {

constexpr RigTemplateBone Bones[] = {
    {"Root", -1},
    {"Hips", 0},
    {"Spine1", 1},
    {"Spine2", 2},
    {"Spine3", 3},
    {"Spine4", 4},
    {"Neck", 5},
    {"Head", 6},
    {"RightShoulder", 5},
    {"RightArm", 8},
    {"RightForeArm", 9},
    {"RightHand", 10},
    {"RightFinger1Metacarpal", 11},
    {"RightFinger1Proximal", 12},
    {"RightFinger1Distal", 13},
    {"RightFinger5Metacarpal", 11},
    {"RightFinger5Proximal", 15},
    {"RightFinger5Medial", 16},
    {"RightFinger5Distal", 17},
    {"RightFinger4Metacarpal", 11},
    {"RightFinger4Proximal", 19},
    {"RightFinger4Medial", 20},
    {"RightFinger4Distal", 21},
    {"RightFinger3Metacarpal", 11},
    {"RightFinger3Proximal", 23},
    {"RightFinger3Medial", 24},
    {"RightFinger3Distal", 25},
    {"RightFinger2Metacarpal", 11},
    {"RightFinger2Proximal", 27},
    {"RightFinger2Medial", 28},
    {"RightFinger2Distal", 29},
    {"LeftShoulder", 5},
    {"LeftArm", 31},
    {"LeftForeArm", 32},
    {"LeftHand", 33},
    {"LeftFinger5Metacarpal", 34},
    {"LeftFinger5Proximal", 35},
    {"LeftFinger5Medial", 36},
    {"LeftFinger5Distal", 37},
    {"LeftFinger4Metacarpal", 34},
    {"LeftFinger4Proximal", 39},
    {"LeftFinger4Medial", 40},
    {"LeftFinger4Distal", 41},
    {"LeftFinger3Metacarpal", 34},
    {"LeftFinger3Proximal", 43},
    {"LeftFinger3Medial", 44},
    {"LeftFinger3Distal", 45},
    {"LeftFinger2Metacarpal", 34},
    {"LeftFinger2Proximal", 47},
    {"LeftFinger2Medial", 48},
    {"LeftFinger2Distal", 49},
    {"LeftFinger1Metacarpal", 34},
    {"LeftFinger1Proximal", 51},
    {"LeftFinger1Distal", 52},
    {"RightThigh", 1},
    {"RightShin", 54},
    {"RightFoot", 55},
    {"RightToe", 56},
    {"LeftThigh", 1},
    {"LeftShin", 58},
    {"LeftFoot", 59},
    {"LeftToe", 60},
};

constexpr RigTemplateChain Chains[] = {
    {"Spine", "Spine1", "Spine4"},
    {"Neck", "Neck", "Neck"},
    {"Head", "Head", "Head"},
    {"LeftLeg", "LeftThigh", "LeftFoot", "LeftFootIK"},
    {"LeftFoot", "LeftToe", "LeftToe"},
    {"LeftClavicle", "LeftShoulder", "LeftShoulder"},
    {"LeftArm", "LeftArm", "LeftHand", "LeftHandIK"},
    {"LeftThumb", "LeftFinger1Metacarpal", "LeftFinger1Distal"},
    {"LeftIndex", "LeftFinger2Proximal", "LeftFinger2Distal"},
    {"LeftMiddle", "LeftFinger3Proximal", "LeftFinger3Distal"},
    {"LeftRing", "LeftFinger4Proximal", "LeftFinger4Distal"},
    {"LeftPinky", "LeftFinger5Proximal", "LeftFinger5Distal"},
    {"LeftIndexMetacarpal", "LeftFinger2Metacarpal", "LeftFinger2Metacarpal"},
    {"LeftMiddleMetacarpal", "LeftFinger3Metacarpal", "LeftFinger3Metacarpal"},
    {"LeftRingMetacarpal", "LeftFinger4Metacarpal", "LeftFinger4Metacarpal"},
    {"LeftPinkyMetacarpal", "LeftFinger5Metacarpal", "LeftFinger5Metacarpal"},
    {"RightLeg", "RightThigh", "RightFoot", "RightFootIK"},
    {"RightFoot", "RightToe", "RightToe"},
    {"RightClavicle", "RightShoulder", "RightShoulder"},
    {"RightArm", "RightArm", "RightHand", "RightHandIK"},
    {"RightThumb", "RightFinger1Metacarpal", "RightFinger1Distal"},
    {"RightIndex", "RightFinger2Proximal", "RightFinger2Distal"},
    {"RightMiddle", "RightFinger3Proximal", "RightFinger3Distal"},
    {"RightRing", "RightFinger4Proximal", "RightFinger4Distal"},
    {"RightPinky", "RightFinger5Proximal", "RightFinger5Distal"},
    {"RightIndexMetacarpal", "RightFinger2Metacarpal", "RightFinger2Metacarpal"},
    {"RightMiddleMetacarpal", "RightFinger3Metacarpal", "RightFinger3Metacarpal"},
    {"RightRingMetacarpal", "RightFinger4Metacarpal", "RightFinger4Metacarpal"},
    {"RightPinkyMetacarpal", "RightFinger5Metacarpal", "RightFinger5Metacarpal"},
};

constexpr RigTemplateBoneSetting Settings[] = {
    {.bone = "Hips", .rotationStiffness = 0.95f},
    {.bone = "LeftShoulder", .rotationStiffness = 0.95f},
    {.bone = "RightShoulder", .rotationStiffness = 0.95f},
    {.bone = "LeftFoot", .rotationStiffness = 0.85f},
    {.bone = "RightFoot", .rotationStiffness = 0.85f},
    {.bone = "LeftForeArm", .preferredAngles = {0.0f, 0.0f, 90.0f}},
    {.bone = "RightForeArm", .preferredAngles = {0.0f, 0.0f, -90.0f}},
};

} // namespace rokoko_template
} // namespace

const RigTemplate& RokokoTemplate() noexcept {
    static constexpr RigTemplate table{
        .name = "Rokoko",
        .bones = rokoko_template::Bones,
        .chains = rokoko_template::Chains,
        .settings = rokoko_template::Settings,
        .pelvisBone = "Hips",
        .rootBone = "Root",
    };
    return table;
}

} // namespace rocks
