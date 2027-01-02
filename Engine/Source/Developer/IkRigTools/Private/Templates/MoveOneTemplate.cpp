#include "RigTemplateTables.h"

// Move One 뼈대다(UE IKRigAutoCharacterizer와 같은 표 — Docs/Design/IkRig 6.5절).
// UE의 표에는 없는 본(Spine3)을 빼라는 줄이 있다. 듣지 않던 줄이라 옮기지 않았다.
namespace rocks {
namespace {
namespace move_one_template {

constexpr RigTemplateBone Bones[] = {
    {"Root", -1},
    {"Hips", 0},
    {"Spine", 1},
    {"Spine1", 2},
    {"RightShoulder", 3},
    {"RightArm", 4},
    {"RightForeArm", 5},
    {"RightHand", 6},
    {"palm_01_R", 7},
    {"RightHandIndex1", 8},
    {"RightHandIndex2", 9},
    {"RightHandIndex3", 10},
    {"RightHandThumb1", 8},
    {"RightHandThumb2", 12},
    {"RightHandThumb3", 13},
    {"palm_02_R", 7},
    {"RightHandMiddle1", 15},
    {"RightHandMiddle2", 16},
    {"RightHandMiddle3", 17},
    {"palm_03_R", 7},
    {"RightHandRing1", 19},
    {"RightHandRing2", 20},
    {"RightHandRing3", 21},
    {"palm_04_R", 7},
    {"RightHandPinky1", 23},
    {"RightHandPinky2", 24},
    {"RightHandPinky3", 25},
    {"LeftShoulder", 3},
    {"LeftArm", 27},
    {"LeftForeArm", 28},
    {"LeftHand", 29},
    {"palm_02_L", 30},
    {"LeftHandMiddle1", 31},
    {"LeftHandMiddle2", 32},
    {"LeftHandMiddle3", 33},
    {"palm_03_L", 30},
    {"LeftHandRing1", 35},
    {"LeftHandRing2", 36},
    {"LeftHandRing3", 37},
    {"palm_04_L", 30},
    {"LeftHandPinky1", 39},
    {"LeftHandPinky2", 40},
    {"LeftHandPinky3", 41},
    {"palm_01_L", 30},
    {"LeftHandThumb1", 43},
    {"LeftHandThumb2", 44},
    {"LeftHandThumb3", 45},
    {"LeftHandIndex1", 43},
    {"LeftHandIndex2", 47},
    {"LeftHandIndex3", 48},
    {"Neck", 3},
    {"Head", 50},
    {"Head_end", 51},
    {"LeftUpLeg", 1},
    {"LeftLeg", 53},
    {"LeftFoot", 54},
    {"LeftToeBase", 55},
    {"heel_02_L", 55},
    {"RightUpLeg", 1},
    {"RightLeg", 58},
    {"RightFoot", 59},
    {"RightToeBase", 60},
    {"heel_02_R", 60},
};

constexpr RigTemplateChain Chains[] = {
    {"Spine", "Spine", "Spine1"},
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
    {"LeftIndexMetacarpal", "palm_01_L", "palm_01_L"},
    {"LeftMiddleMetacarpal", "palm_02_L", "palm_02_L"},
    {"LeftRingMetacarpal", "palm_03_L", "palm_03_L"},
    {"LeftPinkyMetacarpal", "palm_04_L", "palm_04_L"},
    {"RightLeg", "RightUpLeg", "RightFoot", "RightFootIK"},
    {"RightFoot", "RightToeBase", "RightToeBase"},
    {"RightClavicle", "RightShoulder", "RightShoulder"},
    {"RightArm", "RightArm", "RightHand", "RightHandIK"},
    {"RightThumb", "RightHandThumb1", "RightHandThumb3"},
    {"RightIndex", "RightHandIndex1", "RightHandIndex3"},
    {"RightMiddle", "RightHandMiddle1", "RightHandMiddle3"},
    {"RightRing", "RightHandRing1", "RightHandRing3"},
    {"RightPinky", "RightHandPinky1", "RightHandPinky3"},
    {"RightIndexMetacarpal", "palm_01_R", "palm_01_R"},
    {"RightMiddleMetacarpal", "palm_02_R", "palm_02_R"},
    {"RightRingMetacarpal", "palm_03_R", "palm_03_R"},
    {"RightPinkyMetacarpal", "palm_04_R", "palm_04_R"},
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
};

} // namespace move_one_template
} // namespace

const RigTemplate& MoveOneTemplate() noexcept {
    static constexpr RigTemplate table{
        .name = "Move One",
        .bones = move_one_template::Bones,
        .chains = move_one_template::Chains,
        .settings = move_one_template::Settings,
        .pelvisBone = "Hips",
    };
    return table;
}

} // namespace rocks
