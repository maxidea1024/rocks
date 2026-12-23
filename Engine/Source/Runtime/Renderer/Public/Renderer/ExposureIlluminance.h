#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <RenderData/PostSettings.h>

// illuminance 노출의 선택·사각형·CPU 참조다(Docs/Design/Renderer 51.4.6절 PP1f4 — UE
// r.AutoExposure.IgnoreMaterials, PostProcessEyeAdaptation.cpp·.usf CalculateExposureIlluminance).
// 켜면 histogram이 장면 색 휘도 대신 "모든 표면이 완전 확산 흰 머티리얼일 때의 휘도"를 센다. 그
// 값은 장면 색에서 emissive를 빼고 표면의 방향 albedo로 나누거나(재구성), 반투명 조명 볼륨을
// 표본해 얻는다. GPU pass는 Renderer/ExposureIlluminanceGpu.h다.
//
// 사용 예:
//   if (render::UsesExposureIlluminance(view.eyeAdaptation.illuminance,
//                                       view.post.exposureMethod)) {
//       const render::ExposureIlluminanceRect rect = render::ExposureIlluminanceViewRect(
//           view.viewRectMin, view.renderSize, view.eyeAdaptation.illuminance.downscaleFactor);
//   }
namespace rocks::render {

inline constexpr float DefaultExposureIlluminancePositionBias = 10.0f;
inline constexpr float DefaultExposureIlluminanceLuminanceScale = 0.18f;
inline constexpr float DefaultExposureIlluminanceMinBaseColorLuminance = 0.01f;
inline constexpr int32 DefaultExposureIlluminanceDownscaleFactor = 2;
inline constexpr int32 MinExposureIlluminanceDownscaleFactor = 1;
inline constexpr int32 MaxExposureIlluminanceDownscaleFactor = 16;

// illuminance 노출 선택이다(UE r.AutoExposure.IgnoreMaterials와 그 아래 CVar 일곱).
struct ExposureIlluminanceOptions {
    // illuminance로 노출을 정하는가다. histogram 노출 view만 따른다.
    bool ignoreMaterials = false;
    // 장면 색 ÷ 방향 albedo로 illuminance를 되돌리는가다. 거짓이면 반투명 조명 볼륨을 표본한다.
    bool reconstructFromSceneColor = true;
    // 볼륨 표본 위치를 법선 쪽으로 옮기는 거리(cm)다.
    float evaluationPositionBias = DefaultExposureIlluminancePositionBias;
    // illuminance에 곱하는 휘도 배율(가상 흰 머티리얼의 반사율)이다.
    float luminanceScale = DefaultExposureIlluminanceLuminanceScale;
    // 재구성에 쓰는 확산 albedo 휘도의 하한이다. 이보다 어두운 픽셀은 볼륨을 표본한다.
    float minBaseColorLuminance = DefaultExposureIlluminanceMinBaseColorLuminance;
    // illuminance 텍스처를 미리 만드는가다. 거짓이면 histogram이 전체 해상도 장면 색을 센다(UE).
    bool usePrecalculatedIlluminance = true;
    // 장면 색 대비 축소 배율(1–16)이다.
    int32 downscaleFactor = DefaultExposureIlluminanceDownscaleFactor;
    // histogram CS가 센 휘도를 진단 텍스처에 쓰는가다.
    bool debugOutput = false;
};

// 이 view의 노출이 illuminance를 쓰는가다(UE IsAutoExposureUsingIlluminanceEnabled — histogram
// 노출만). method는 결정된 방식(ResolveAutoExposureMethod)이다.
ROCKS_RENDERER_API bool UsesExposureIlluminance(const ExposureIlluminanceOptions& options,
                                                AutoExposureMethod method) noexcept;

struct ExposureIlluminanceRect {
    IntVec2 min;
    IntVec2 size;
};

// illuminance 텍스처 크기다(UE GetDownscaledExtent — 올림). factor는 [1, 16]으로 자른다.
ROCKS_RENDERER_API IntVec2 ExposureIlluminanceExtent(IntVec2 sceneExtent, int32 factor) noexcept;

// view 사각형의 축소 사각형이다(UE GetDownscaledRect — min 내림, max 올림).
//   ExposureIlluminanceViewRect({3, 0}, {6, 5}, 2) == {{1, 0}, {4, 3}}
ROCKS_RENDERER_API ExposureIlluminanceRect ExposureIlluminanceViewRect(IntVec2 viewRectMin,
                                                                       IntVec2 viewSize,
                                                                       int32 factor) noexcept;

// illuminance 사각형 안 texel(사각형 min 기준)이 읽는 장면 텍스처의 texel이다(UE
// IlluminanceRectToColorRect — texel 중심을 view 사각형으로 옮겨 자른다).
ROCKS_RENDERER_API IntVec2 ExposureIlluminanceSceneTexel(IntVec2 texel, IntVec2 rectSize,
                                                         IntVec2 viewRectMin,
                                                         IntVec2 viewSize) noexcept;

// 확산 albedo 휘도가 재구성에 충분한가다(UE bHasValidDirectionalAlbedo).
ROCKS_RENDERER_API bool ExposureIlluminanceReconstructs(const ExposureIlluminanceOptions& options,
                                                        double diffuseLuminance) noexcept;

// 장면 색에서 되돌린 illuminance다(UE — max(0, L − emissive) ÷ max(albedo, 하한)). 세 값은 모두
// 노출 가중 휘도이고 L·emissive는 preExposure로 나눈 값이다.
ROCKS_RENDERER_API double ReconstructExposureIlluminance(const ExposureIlluminanceOptions& options,
                                                         double sceneLuminance,
                                                         double emissiveLuminance,
                                                         double albedoLuminance) noexcept;

// illuminance를 histogram이 세는 휘도로 바꾼다(UE — × lerp(배율, 1, albedo 하한)).
ROCKS_RENDERER_API double ExposureIlluminanceToLuminance(const ExposureIlluminanceOptions& options,
                                                         double illuminance) noexcept;

} // namespace rocks::render
