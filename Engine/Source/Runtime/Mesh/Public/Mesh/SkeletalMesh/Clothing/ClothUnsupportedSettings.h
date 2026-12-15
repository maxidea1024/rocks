#pragma once

#include <Base/Types.h>
#include <Mesh/SkeletalMesh/Clothing/ClothConfig.h>
#include <Mesh/SkeletalMesh/Clothing/ClothSharedConfig.h>

// UE skeletal 천 경로가 solver에 넘기지 않는 설정 칸 판정이다(Docs/Design/ClothSimulation 1.3절·
// 7.5절). UE ChaosClothingSimulationConfig.cpp Initialize(34–260)가 읽지 않는 칸이다.
namespace rocks {

// 기본값이 아닌 미사용 칸 하나의 비트다.
enum class ClothUnsupportedSetting : uint32 {
    None = 0,
    // volumeStiffness ≠ 0.
    VolumeStiffness = 1u << 0,
    // shapeTargetStiffness ≠ 0.
    ShapeTargetStiffness = 1u << 1,
    // useTetrahedralConstraints 참.
    TetrahedralConstraints = 1u << 2,
    // useThinShellVolumeConstraints 참.
    ThinShellVolumeConstraints = 1u << 3,
    // useXpbdConstraints 참.
    XpbdConstraints = 1u << 4,
    // useLocalSpaceSimulation 거짓.
    LocalSpaceSimulationOff = 1u << 5
};

// 미사용 칸 비트 수다(ClothUnsupportedSettingName이 받는 값의 수).
inline constexpr uint32 ClothUnsupportedSettingCount = 6;

// config·shared에서 기본값과 다른 미사용 칸의 비트를 모은다(없으면 0). 쿠킹이 천마다 Warning
// ClothFeatureUnsupported를 낼 때 쓴다 — 로드 검증은 이 칸을 막지 않는다(UE 데이터도 열린다).
//
// 사용 예:
//   const uint32 found = FindUnsupportedClothSettings(cloth.config, cloth.sharedConfig);
//   for (uint32 bit = 0; bit < ClothUnsupportedSettingCount; ++bit) {
//       const auto setting = static_cast<ClothUnsupportedSetting>(1u << bit);
//       if ((found & (1u << bit)) != 0) { Warn(ClothUnsupportedSettingName(setting)); }
//   }
//
// 스레드: 읽기만 한다.
ROCKS_MESH_API uint32 FindUnsupportedClothSettings(const ClothConfig& config,
                                                   const ClothSharedConfig& shared) noexcept;

// 비트 하나의 칸 이름이다(예: VolumeStiffness → "volumeStiffness"). 비트 하나가 아니거나 모르는
// 값은 "Unknown"이다. 반환 문자열은 정적 수명이다.
ROCKS_MESH_API const char* ClothUnsupportedSettingName(ClothUnsupportedSetting setting) noexcept;

} // namespace rocks
