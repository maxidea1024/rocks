#include "RigTemplateTables.h"

// Daz 3D 뼈대다(UE IKRigAutoCharacterizer와 같은 표 — Docs/Design/IkRig 6.5절).
namespace rocks {
namespace {
namespace daz3d_template {

constexpr RigTemplateBone Bones[] = {
    {"hip", -1},           {"pelvis", 0},         {"lThighBend", 1},    {"lThighTwist", 2},
    {"lShin", 3},          {"lFoot", 4},          {"lMetatarsals", 5},  {"lToe", 6},
    {"lSmallToe4", 6},     {"lSmallToe4_2", 8},   {"lSmallToe3", 6},    {"lSmallToe3_2", 10},
    {"lSmallToe2", 6},     {"lSmallToe2_2", 12},  {"lSmallToe1", 6},    {"lSmallToe1_2", 14},
    {"lBigToe", 6},        {"lBigToe_2", 16},     {"lHeel", 5},         {"rThighBend", 1},
    {"rThighTwist", 19},   {"rShin", 20},         {"rFoot", 21},        {"rMetatarsals", 22},
    {"rToe", 23},          {"rSmallToe4", 23},    {"rSmallToe4_2", 25}, {"rSmallToe3", 23},
    {"rSmallToe3_2", 27},  {"rSmallToe2", 23},    {"rSmallToe2_2", 29}, {"rSmallToe1", 23},
    {"rSmallToe1_2", 31},  {"rBigToe", 23},       {"rBigToe_2", 33},    {"rHeel", 22},
    {"abdomenLower", 0},   {"abdomenUpper", 36},  {"chestLower", 37},   {"chestUpper", 38},
    {"lCollar", 39},       {"lShldrBend", 40},    {"lShldrTwist", 41},  {"lForearmBend", 42},
    {"lForearmTwist", 43}, {"lHand", 44},         {"lThumb1", 45},      {"lThumb2", 46},
    {"lThumb3", 47},       {"lCarpal1", 45},      {"lIndex1", 49},      {"lIndex2", 50},
    {"lIndex3", 51},       {"lCarpal2", 45},      {"lMid1", 53},        {"lMid2", 54},
    {"lMid3", 55},         {"lCarpal3", 45},      {"lRing1", 57},       {"lRing2", 58},
    {"lRing3", 59},        {"lCarpal4", 45},      {"lPinky1", 61},      {"lPinky2", 62},
    {"lPinky3", 63},       {"rCollar", 39},       {"rShldrBend", 65},   {"rShldrTwist", 66},
    {"rForearmBend", 67},  {"rForearmTwist", 68}, {"rHand", 69},        {"rThumb1", 70},
    {"rThumb2", 71},       {"rThumb3", 72},       {"rCarpal1", 70},     {"rIndex1", 74},
    {"rIndex2", 75},       {"rIndex3", 76},       {"rCarpal2", 70},     {"rMid1", 78},
    {"rMid2", 79},         {"rMid3", 80},         {"rCarpal3", 70},     {"rRing1", 82},
    {"rRing2", 83},        {"rRing3", 84},        {"rCarpal4", 70},     {"rPinky1", 86},
    {"rPinky2", 87},       {"rPinky3", 88},       {"neckLower", 39},    {"neckUpper", 90},
    {"head", 91},
};

constexpr RigTemplateChain Chains[] = {
    {"Spine", "abdomenLower", "chestUpper"},
    {"Neck", "neckLower", "neckUpper"},
    {"Head", "head", "head"},
    {"LeftLeg", "lThighBend", "lFoot", "LeftFootIK"},
    {"LeftFoot", "lToe", "lToe"},
    {"LeftClavicle", "lCollar", "lCollar"},
    {"LeftArm", "lShldrBend", "lHand", "LeftHandIK"},
    {"LeftIndexMetacarpal", "lCarpal1", "lCarpal1"},
    {"LeftMiddleMetacarpal", "lCarpal2", "lCarpal2"},
    {"LeftRingMetacarpal", "lCarpal3", "lCarpal3"},
    {"LeftPinkyMetacarpal", "lCarpal4", "lCarpal4"},
    {"LeftThumb", "lThumb1", "lThumb3"},
    {"LeftIndex", "lIndex1", "lIndex3"},
    {"LeftMiddle", "lMid1", "lMid3"},
    {"LeftRing", "lRing1", "lRing3"},
    {"LeftPinky", "lPinky1", "lPinky3"},
    {"LeftBigToe", "lBigToe", "lBigToe_2"},
    {"LeftIndexToe", "lSmallToe1", "lSmallToe1_2"},
    {"LeftMiddleToe", "lSmallToe2", "lSmallToe2_2"},
    {"LeftRingToe", "lSmallToe3", "lSmallToe3_2"},
    {"LeftPinkyToe", "lSmallToe4", "lSmallToe4_2"},
    {"RightLeg", "rThighBend", "rFoot", "RightFootIK"},
    {"RightFoot", "rToe", "rToe"},
    {"RightClavicle", "rCollar", "rCollar"},
    {"RightArm", "rShldrBend", "rHand", "RightHandIK"},
    {"RightIndexMetacarpal", "rCarpal1", "rCarpal1"},
    {"RightMiddleMetacarpal", "rCarpal2", "rCarpal2"},
    {"RightRingMetacarpal", "rCarpal3", "rCarpal3"},
    {"RightPinkyMetacarpal", "rCarpal4", "rCarpal4"},
    {"RightThumb", "rThumb1", "rThumb3"},
    {"RightIndex", "rIndex1", "rIndex3"},
    {"RightMiddle", "rMid1", "rMid3"},
    {"RightRing", "rRing1", "rRing3"},
    {"RightPinky", "rPinky1", "rPinky3"},
    {"RightBigToe", "rBigToe", "rBigToe_2"},
    {"RightIndexToe", "rSmallToe1", "rSmallToe1_2"},
    {"RightMiddleToe", "rSmallToe2", "rSmallToe2_2"},
    {"RightRingToe", "rSmallToe3", "rSmallToe3_2"},
    {"RightPinkyToe", "rSmallToe4", "rSmallToe4_2"},
};

constexpr RigTemplateBoneSetting Settings[] = {
    {.bone = "hip", .rotationStiffness = 0.95f},
    {.bone = "lCollar", .rotationStiffness = 0.95f},
    {.bone = "rCollar", .rotationStiffness = 0.95f},
    {.bone = "lFoot", .rotationStiffness = 0.85f},
    {.bone = "rFoot", .rotationStiffness = 0.85f},
    {.bone = "lShin", .preferredAngles = {90.0f, 0.0f, 0.0f}},
    {.bone = "rShin", .preferredAngles = {90.0f, 0.0f, 0.0f}},
    {.bone = "lForearmBend", .preferredAngles = {0.0f, 90.0f, 0.0f}},
    {.bone = "rForearmBend", .preferredAngles = {0.0f, -90.0f, 0.0f}},
    {.bone = "chestUpper", .isExcluded = true},
    {.bone = "lShldrTwist", .isExcluded = true},
    {.bone = "rShldrTwist", .isExcluded = true},
    {.bone = "lForearmTwist", .isExcluded = true},
    {.bone = "rForearmTwist", .isExcluded = true},
    {.bone = "lThighTwist", .isExcluded = true},
    {.bone = "rThighTwist", .isExcluded = true},
    {.bone = "lMetatarsals", .isExcluded = true},
    {.bone = "rMetatarsals", .isExcluded = true},
    {.bone = "pelvis", .isExcluded = true},
};

} // namespace daz3d_template
} // namespace

const RigTemplate& Daz3dTemplate() noexcept {
    static constexpr RigTemplate table{
        .name = "Daz 3D",
        .bones = daz3d_template::Bones,
        .chains = daz3d_template::Chains,
        .settings = daz3d_template::Settings,
        .pelvisBone = "hip",
    };
    return table;
}

} // namespace rocks
