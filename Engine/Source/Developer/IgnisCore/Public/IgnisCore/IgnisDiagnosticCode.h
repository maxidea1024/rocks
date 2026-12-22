#pragma once

#include <Base/Types.h>

namespace rocks {

// 굽기 진단 코드다(Docs/Design/Ignis 4.6절 — 값 = IGN 번호). 추출(Ignis)과 worker가 같은 값을
// 쓴다. 심각도는 상황마다 다를 수 있어(예: IGN012는 Auto면 Info, Gpu면 Error) 진단 기록이 따로
// 담는다(IgnisDiagnosticSeverity).
//
// 예:
//   if (code == IgnisDiagnosticCode::NothingToBake) { /* 굽지 않고 끝낸다 */ }
enum class IgnisDiagnosticCode : uint16 {
    NothingToBake = 1,
    LightmapUvMissing = 2,
    LightmapUvOverlap = 3,
    LightmapResolutionOutOfRange = 4,
    MaterialUnsupportedOperation = 5,
    ImportanceVolumeMissing = 6,
    StationaryChannelOverflow = 7,
    SkyCaptureSourceMissing = 8,
    LodLightmapUvMismatch = 9,
    TargetNotBakedYet = 10,
    LightFunctionIgnored = 11,
    SceneExceedsGpuBudget = 12,
    ManyInvalidTexels = 13,
    DenoiserMissing = 14,
    LightmapResolutionTooSmall = 15,
    GpuBackendUnavailable = 16,
    WorkerFailed = 17,
    ResultChecksumMismatch = 18,
    CpuMemoryBudgetExceeded = 19,
    SamplesDiscarded = 20,
    MaterialApproximated = 21,
    TranslucentLayersExceeded = 22,
    TextureSourceMissing = 23,
    VolumeBricksDropped = 24,
    ResumeNotPossible = 25,
    SettingOutOfRange = 26,
    PrecomputedLightingDisabled = 27,
    VolumeShapeMissing = 28,
    MultipleSkyLights = 29,
    ReferencedTextureMissing = 30,
    LightmapSettingAdjusted = 31,
    MeshSourceUnavailable = 32,
    MaterialTranslationFailed = 33,
    MaterialTextureMissing = 34,
    SkyCaptureEmpty = 35,
    SkyCapturePrimitiveSkipped = 36,
    MultipleSkyMedia = 37,
};

// 가장 큰 진단 번호다(4.6절 테이블의 끝).
inline constexpr uint16 IgnisDiagnosticCodeMax = 37;

// value가 정해진 진단 번호(1–IgnisDiagnosticCodeMax)인지다.
constexpr bool IsKnownIgnisDiagnosticCode(uint16 value) noexcept {
    return value >= 1 && value <= IgnisDiagnosticCodeMax;
}

} // namespace rocks
