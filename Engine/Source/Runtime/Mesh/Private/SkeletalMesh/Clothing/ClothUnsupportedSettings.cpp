#include <Mesh/SkeletalMesh/Clothing/ClothUnsupportedSettings.h>

// UE skeletal 천 경로가 읽지 않는 설정 칸 판정이다(Docs/Design/ClothSimulation 7.5절).
namespace rocks {
namespace {

uint32 ClothSettingBit(ClothUnsupportedSetting setting) noexcept {
    return static_cast<uint32>(setting);
}

} // namespace

uint32 FindUnsupportedClothSettings(const ClothConfig& config,
                                    const ClothSharedConfig& shared) noexcept {
    uint32 found = 0;
    if (config.volumeStiffness != 0.0f) {
        found |= ClothSettingBit(ClothUnsupportedSetting::VolumeStiffness);
    }

    if (config.shapeTargetStiffness != 0.0f) {
        found |= ClothSettingBit(ClothUnsupportedSetting::ShapeTargetStiffness);
    }

    if (config.useTetrahedralConstraints) {
        found |= ClothSettingBit(ClothUnsupportedSetting::TetrahedralConstraints);
    }

    if (config.useThinShellVolumeConstraints) {
        found |= ClothSettingBit(ClothUnsupportedSetting::ThinShellVolumeConstraints);
    }

    if (shared.useXpbdConstraints) {
        found |= ClothSettingBit(ClothUnsupportedSetting::XpbdConstraints);
    }

    if (!shared.useLocalSpaceSimulation) {
        found |= ClothSettingBit(ClothUnsupportedSetting::LocalSpaceSimulationOff);
    }

    return found;
}

const char* ClothUnsupportedSettingName(ClothUnsupportedSetting setting) noexcept {
    switch (setting) {
    case ClothUnsupportedSetting::VolumeStiffness:
        return "volumeStiffness";
    case ClothUnsupportedSetting::ShapeTargetStiffness:
        return "shapeTargetStiffness";
    case ClothUnsupportedSetting::TetrahedralConstraints:
        return "useTetrahedralConstraints";
    case ClothUnsupportedSetting::ThinShellVolumeConstraints:
        return "useThinShellVolumeConstraints";
    case ClothUnsupportedSetting::XpbdConstraints:
        return "useXpbdConstraints";
    case ClothUnsupportedSetting::LocalSpaceSimulationOff:
        return "useLocalSpaceSimulation";
    case ClothUnsupportedSetting::None:
        break;
    }

    return "Unknown";
}

} // namespace rocks
