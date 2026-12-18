#pragma once

#include <Base/Types.h>

namespace rocks {

// LightBakeWorldSettings의 필드 번호다(Docs/Design/Ignis 14.8.1절 테이블 순서). 범위 검사
// ValidateLightBakeWorldSettings가 첫 위반 필드를 돌려주고, 굽기 추출이 이 값을 진단 IGN026의
// detail로 낸다. 값은 진단 기록에 남으므로 바꾸지 않고 끝에만 더한다.
enum class LightBakeWorldSettingsField : uint8 {
    None = 0,
    Backend = 1,
    Quality = 2,
    GiSamples = 3,
    StationaryLightShadowSamples = 4,
    VolumeLightmapQualityMultiplier = 5,
    MaxBounces = 6,
    EnvironmentColor = 7,
    EnvironmentIntensity = 8,
    VolumeLightmapDetailCellSize = 9,
    VolumeLightmapMaximumBrickMemoryMiB = 10,
    PackedLightAndShadowMapTextureSize = 11,
    CompressLightmaps = 12,
    Denoise = 13,
    Denoiser = 14,
    Seed = 15,
    MaxRayDistance = 16,
    ShowProgressBars = 17,
    RealtimeWorkloadFactor = 18,
    NonRealtimeWorkloadFactor = 19,
    CpuMemoryBudgetMiB = 20,
    GpuMemoryBudgetMiB = 21,
    GpuDispatchBudgetMs = 22,
};

} // namespace rocks
