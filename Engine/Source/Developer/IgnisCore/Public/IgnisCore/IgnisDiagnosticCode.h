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
    SkyCloudPartlyIgnored = 38,
    BakeRefused = 39,
    PublishFailed = 40,
    StreamingCellsUnavailable = 41,
    VolumeCellSizeIncreased = 42,
    VolumeDoesNotMatchMainLevel = 43,
    TexelMarksNotWritten = 44,
    PreviewStopped = 45,
    AssemblyWithoutLightmap = 46,
    SharedInstanceSurface = 47,
};

// 가장 큰 진단 번호다(4.6절 테이블의 끝).
inline constexpr uint16 IgnisDiagnosticCodeMax = 47;

// 비워 둔 번호다(하늘 capture가 구름을 넣기 전에 쓰던 진단). 다시 쓰지 않는다.
inline constexpr uint16 IgnisRetiredDiagnosticCode = 8;

// value가 정해진 진단 번호(1–IgnisDiagnosticCodeMax, 비워 둔 번호 제외)인지다.
constexpr bool IsKnownIgnisDiagnosticCode(uint16 value) noexcept {
    return value >= 1 && value <= IgnisDiagnosticCodeMax && value != IgnisRetiredDiagnosticCode;
}

} // namespace rocks
