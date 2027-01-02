#include "RigTemplateTables.h"

// Sony Mocopi 뼈대다(UE IKRigAutoCharacterizer와 같은 표 — Docs/Design/IkRig 6.5절).
namespace rocks {
namespace {
namespace mocopi_template {

constexpr RigTemplateBone Bones[] = {
    {"root", -1},   {"torso_1", 0},     {"torso_2", 1},    {"torso_3", 2},    {"torso_4", 3},
    {"torso_5", 4}, {"torso_6", 5},     {"torso_7", 6},    {"neck_1", 7},     {"neck_2", 8},
    {"head", 9},    {"head_End", 10},   {"l_shoulder", 7}, {"l_up_arm", 12},  {"l_low_arm", 13},
    {"l_hand", 14}, {"l_hand_End", 15}, {"r_shoulder", 7}, {"r_up_arm", 17},  {"r_low_arm", 18},
    {"r_hand", 19}, {"r_hand_End", 20}, {"l_up_leg", 0},   {"l_low_leg", 22}, {"l_foot", 23},
    {"l_toes", 24}, {"l_toes_End", 25}, {"r_up_leg", 0},   {"r_low_leg", 27}, {"r_foot", 28},
    {"r_toes", 29}, {"r_toes_End", 30},
};

constexpr RigTemplateChain Chains[] = {
    {"Spine", "torso_1", "torso_7"},
    {"Neck", "neck_1", "neck_2"},
    {"Head", "head", "head"},
    {"LeftLeg", "l_up_leg", "l_foot", "LeftFootIK"},
    {"LeftFoot", "l_toes", "l_toes"},
    {"LeftClavicle", "l_shoulder", "l_shoulder"},
    {"LeftArm", "l_up_arm", "l_hand", "LeftHandIK"},
    {"RightLeg", "r_up_leg", "r_foot", "RightFootIK"},
    {"RightFoot", "r_toes", "r_toes"},
    {"RightClavicle", "r_shoulder", "r_shoulder"},
    {"RightArm", "r_up_arm", "r_hand", "RightHandIK"},
};

constexpr RigTemplateBoneSetting Settings[] = {
    {.bone = "root", .rotationStiffness = 0.95f},
    {.bone = "l_shoulder", .rotationStiffness = 0.95f},
    {.bone = "r_shoulder", .rotationStiffness = 0.95f},
    {.bone = "l_foot", .rotationStiffness = 0.85f},
    {.bone = "r_foot", .rotationStiffness = 0.85f},
    {.bone = "l_low_leg", .preferredAngles = {0.0f, 0.0f, 90.0f}},
    {.bone = "r_low_leg", .preferredAngles = {0.0f, 0.0f, -90.0f}},
    {.bone = "l_low_arm", .preferredAngles = {0.0f, 0.0f, -90.0f}},
    {.bone = "r_low_arm", .preferredAngles = {0.0f, 0.0f, 90.0f}},
    {.bone = "torso_6", .isExcluded = true},
    {.bone = "torso_7", .isExcluded = true},
};

} // namespace mocopi_template
} // namespace

const RigTemplate& MocopiTemplate() noexcept {
    static constexpr RigTemplate table{
        .name = "Sony Mocopi",
        .bones = mocopi_template::Bones,
        .chains = mocopi_template::Chains,
        .settings = mocopi_template::Settings,
        .pelvisBone = "root",
    };
    return table;
}

} // namespace rocks
