#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// 후처리 설정의 방식 enum이다(Docs/Design/EngineRuntime 27.5절 — UE Scene.h).
namespace rocks {

// 흰색 균형 방식이다(UE ETemperatureMethod).
ROCKS_ENUM()
enum class TemperatureMethod : uint8 {
    WhiteBalance,
    ColorTemperature
};

// 톤 매핑 방식이다(UE ETonemappingMethod).
ROCKS_ENUM()
enum class TonemappingMethod : uint8 {
    Filmic,
    StandardAces ROCKS_ENUMERATOR(DisplayName = "Standard ACES",
                                  Help = "Film settings do not apply to this method.")
};

// bloom 방식이다(UE EBloomMethod — BM_SOG "Standard"·BM_FFT "Convolution").
ROCKS_ENUM()
enum class BloomMethod : uint8 {
    Standard,
    Convolution
};

// 자동 노출 방식이다(UE EAutoExposureMethod).
ROCKS_ENUM()
enum class AutoExposureMethod : uint8 {
    Histogram ROCKS_ENUMERATOR(DisplayName = "Auto Exposure Histogram"),
    Basic ROCKS_ENUMERATOR(DisplayName = "Auto Exposure Basic"),
    Manual
};

// 지역 노출 방식이다(UE ELocalExposureMethod).
ROCKS_ENUM()
enum class LocalExposureMethod : uint8 {
    Bilateral,
    Fusion
};

// vignette 모양이다(UE EVignetteType).
ROCKS_ENUM()
enum class VignetteType : uint8 {
    CosineFourthLaw ROCKS_ENUMERATOR(DisplayName = "Cosine Fourth Law (Default)"),
    Texture,
    Oval
};

// 동적 간접광 방식이다(UE EDynamicGlobalIlluminationMethod — Docs/Design/Renderer 35.2절). 쓸 수
// 없는 방식이면 렌더러가 대신할 방식을 정한다.
ROCKS_ENUM()
enum class DynamicGlobalIlluminationMethod : uint8 {
    None,
    VoxelConeTracing ROCKS_ENUMERATOR(DisplayName = "Voxel Cone Tracing"),
    Radia,
    RayTraced ROCKS_ENUMERATOR(DisplayName = "Ray Traced")
};

// Radia의 하드웨어 광선이 맞은 자리의 조명 방식이다(UE ELumenRayLightingModeOverride —
// Docs/Design/RayScene 8.4.8절). 순서는 렌더러의 RadiaRayLightingMode와 같다.
ROCKS_ENUM()
enum class RadiaRayLightingMode : uint8 {
    Default ROCKS_ENUMERATOR(DisplayName = "Project Default"),
    SurfaceCache ROCKS_ENUMERATOR(DisplayName = "Surface Cache",
                                  Help = "Fastest. Surfaces look as detailed as their surface "
                                         "cache."),
    HitLightingForReflections
    ROCKS_ENUMERATOR(DisplayName = "Hit Lighting for Reflections",
                     Help = "Evaluate materials and lights where reflection rays hit."),
    HitLighting ROCKS_ENUMERATOR(DisplayName = "Hit Lighting",
                                 Help = "Evaluate materials and lights where the rays of the "
                                        "global illumination and the reflections hit. Slowest.")
};

// 반사 방식이다(UE EReflectionMethod). None이면 반사 캡처와 하늘만 쓴다.
ROCKS_ENUM()
enum class ReflectionMethod : uint8 {
    None,
    ScreenSpace ROCKS_ENUMERATOR(DisplayName = "Screen Space"),
    Radia,
    RayTraced ROCKS_ENUMERATOR(DisplayName = "Ray Traced")
};

} // namespace rocks
