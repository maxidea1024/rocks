#include "RigTemplateTables.h"

// OptiTrack / Motive 뼈대다(UE IKRigAutoCharacterizer와 같은 표 — Docs/Design/IkRig 6.5절).
namespace rocks {
namespace {
namespace opti_track_template {

constexpr RigTemplateBone Bones[] = {
    {"root", -1},      {"pelvis", 0},      {"spine_01", 1},    {"spine_02", 2},   {"neck_01", 3},
    {"head", 4},       {"clavicle_l", 3},  {"upperarm_l", 6},  {"lowerarm_l", 7}, {"hand_l", 8},
    {"clavicle_r", 3}, {"upperarm_r", 10}, {"lowerarm_r", 11}, {"hand_r", 12},    {"thigh_l", 1},
    {"calf_l", 14},    {"foot_l", 15},     {"ball_l", 16},     {"thigh_r", 1},    {"calf_r", 18},
    {"foot_r", 19},    {"ball_r", 20},
};

constexpr RigTemplateChain Chains[] = {
    {"Spine", "spine_01", "spine_02"},
    {"Neck", "neck_01", "neck_01"},
    {"Head", "head", "head"},
    {"LeftLeg", "thigh_l", "foot_l", "LeftFootIK"},
    {"LeftFoot", "ball_l", "ball_l"},
    {"LeftClavicle", "clavicle_l", "clavicle_l"},
    {"LeftArm", "upperarm_l", "hand_l", "LeftHandIK"},
    {"RightLeg", "thigh_r", "foot_r", "RightFootIK"},
    {"RightFoot", "ball_r", "ball_r"},
    {"RightClavicle", "clavicle_r", "clavicle_r"},
    {"RightArm", "upperarm_r", "hand_r", "RightHandIK"},
};

constexpr RigTemplateBoneSetting Settings[] = {
    {.bone = "pelvis", .rotationStiffness = 0.95f},
    {.bone = "clavicle_l", .rotationStiffness = 0.95f},
    {.bone = "clavicle_r", .rotationStiffness = 0.95f},
    {.bone = "foot_l", .rotationStiffness = 0.85f},
    {.bone = "foot_r", .rotationStiffness = 0.85f},
    {.bone = "calf_l", .preferredAngles = {0.0f, -90.0f, 0.0f}},
    {.bone = "calf_r", .preferredAngles = {0.0f, -90.0f, 0.0f}},
    {.bone = "lowerarm_l", .preferredAngles = {0.0f, 0.0f, 90.0f}},
    {.bone = "lowerarm_r", .preferredAngles = {0.0f, 0.0f, -90.0f}},
};

} // namespace opti_track_template
} // namespace

const RigTemplate& OptiTrackTemplate() noexcept {
    static constexpr RigTemplate table{
        .name = "OptiTrack / Motive",
        .bones = opti_track_template::Bones,
        .chains = opti_track_template::Chains,
        .settings = opti_track_template::Settings,
        .pelvisBone = "pelvis",
        .rootBone = "root",
    };
    return table;
}

} // namespace rocks
