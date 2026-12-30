#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderReflectionCaptureDesc.h>
#include <Renderer/ReflectionCaptureSlot.h>
#include <Renderer/ReflectionMixing.h>

// 반사 capture CPU 참조다(Docs/Design/Renderer 30.3절 RS7b — UE ReflectionEnvironmentComposite.ush·
// ReflectionEnvironmentShared.ush·ReflectionEnvironmentCapture.cpp·BRDF.ush). 셰이더와 같은 식을
// double로 계산한다. 단위 시험과 self-test가 GPU 결과를 대조한다.
namespace rocks::render {

// 장면 capture 수 상한 기본(UE GetMaxNumReflectionCaptures SM5)이다.
inline constexpr uint32 DefaultMaxReflectionCaptures = 341;
// capture cube 크기 기본(UE r.ReflectionCaptureResolution)이다.
inline constexpr uint32 DefaultReflectionCaptureResolution = 128;
// grid 셀당 capture 목록 기본 용량(30.3절)이다.
inline constexpr uint32 DefaultMaxReflectionCapturesPerCell = 8;
// 첫 적재가 끝난 뒤 프레임마다 찍는 capture 수 기본(30.3절 — face view 6개)이다.
inline constexpr uint32 DefaultReflectionCapturesPerFrame = 1;
// 첫 적재 뒤에 찍힌 capture의 fade-in과 부드러운 다시 찍기의 시간 기본(초 — UE
// r.ReflectionCapture.Runtime.FadeInTime·SmoothBlendTime)이다.
inline constexpr float DefaultReflectionCaptureFadeInTime = 0.5f;
inline constexpr float DefaultReflectionCaptureSmoothBlendTime = 0.5f;
// 첫 적재 뒤 capture를 갱신하는 설정이다(53.9절 — render.reflection_capture.*).
struct ReflectionCaptureUpdateSettings {
    // runtimeCapture를 켠 capture를 계속 다시 찍는가다(runtime_mode 0 — UE Runtime.Mode).
    bool continuous = false;
    // 나중에 찍힌 capture가 올라오는 시간과 부드러운 다시 찍기가 섞는 시간(초, 0이면 바로)이다.
    float fadeInTime = DefaultReflectionCaptureFadeInTime;
    float smoothBlendTime = DefaultReflectionCaptureSmoothBlendTime;
};

// capture view near(cm — UE GReflectionCaptureNearPlane)다.
inline constexpr double ReflectionCaptureNearPlane = 5.0;
// cube face 수다.
inline constexpr uint32 ReflectionCaptureFaceCount = 6;
// fully-rough의 diffuse 배율(UE EnvBRDFApproxFullyRough — EnvBRDFApprox(F0, 1, 1) ≈ 0.4524 F0)이다.
inline constexpr double ReflectionCaptureFullyRoughDiffuseScale = 0.45;
// 하늘 거리 fade 시작 비율(UE smoothstep(0.8 D, D, 거리))이다.
inline constexpr double ReflectionCaptureSkyFadeStart = 0.8;
// 합성 반복을 끝내는 남은 알파(UE 0.001)다.
inline constexpr double ReflectionCaptureMinAlpha = 0.001;
// sphere fade 식(UE x = saturate(2.5 d − 1.5))의 계수다.
inline constexpr double ReflectionCaptureSphereFadeScale = 2.5;
inline constexpr double ReflectionCaptureSphereFadeBias = 1.5;
// box fade 폭 비율(UE smoothstep(0, 0.7 t, 거리))과 상자를 줄이는 비율(UE 0.5 t)이다.
inline constexpr double ReflectionCaptureBoxFadeScale = 0.7;
inline constexpr double ReflectionCaptureBoxShrinkScale = 0.5;
// 셰이더 capture 데이터 float4 수(30.3절)다.
inline constexpr uint32 ReflectionCaptureFloat4Count = 7;

// face의 world → view 기저 행렬(행 벡터 v · M = (v·right, v·up, v·dir))이다(UE
// CalcCubeFaceViewRotationMatrix — face 0–5 = +X·−X·+Y·−Y·+Z·−Z, up은 +Y, ±Y면은 ∓Z, right = up ×
// dir). face ≥ 6이면 단위 행렬이다.
ROCKS_RENDERER_API Mat4d ReflectionCaptureFaceRotation(uint32 face) noexcept;

// 반사 capture가 하늘을 빼고 sky light에 맡기는가다(UE CaptureSceneToScratchCubemap의
// SkyLightCaptureParameters.x == 1). 확산까지 모두 구운 sky light(Static)는 실행 중에 바뀌지
// 않으므로 capture가 하늘을 직접 찍는다(x == 2 — sky light가 없을 때와 같다).
ROCKS_RENDERER_API bool ReflectionCaptureExcludesSky(const RenderSkyLightDesc& sky) noexcept;

// capture cube에 쓰는 알파다(UE CopySceneColorToCubeFaceColorPS 갈래 x = 1·2): sky light가 있으면
// 1 − smoothstep(0.8 D, D, distance)(distance가 무한이면 0), 없으면 1.
ROCKS_RENDERER_API double ReflectionCaptureSkyAlpha(double distance, double skyDistanceThreshold,
                                                    bool skyLightPresent) noexcept;

// capture view 표면 변환이다(UE EnvBRDFApproxFullyRough): diffuse += 0.45 F0, F0 = 0.
ROCKS_RENDERER_API void ReflectionCaptureFullyRough(Vec3d& diffuseColor,
                                                    Vec3d& specularColor) noexcept;

// 셰이딩 쪽 capture 값이다(위치는 수신점과 같은 공간 — 셰이더는 translated world).
struct ReflectionCaptureShading {
    RenderReflectionCaptureShape shape = RenderReflectionCaptureShape::Sphere;
    Vec3d position;
    double radius = 0.0;
    double brightness = 1.0;
    // cube array의 capture slot(배열 층 = slot × 6 + face)이다.
    uint32 arraySlot = 0;
    // fade와 섞는 옛 slot·새 내용 비율(ReflectionCaptureSlotUse)이다.
    double fade = 1.0;
    uint32 blendSlot = ReflectionCaptureNoSlot;
    double blend = 1.0;
    Mat4d worldToBox = Mat4d::Identity();
    Vec3d boxScales{1.0, 1.0, 1.0};
    double boxTransitionDistance = 0.0;
    Vec3d captureOffset;
};

// desc를 셰이딩 값으로 옮긴다(위치 = desc.position − origin — 셰이더 translated world와 같다).
ROCKS_RENDERER_API ReflectionCaptureShading
MakeReflectionCaptureShading(const RenderReflectionCaptureDesc& desc,
                             const ReflectionCaptureSlotUse& use, const Vec3d& origin) noexcept;

// UE ComputeDistanceFromBoxToPoint(맨해튼 거리 — UE 주석대로 "정확한 거리가 아니다", 그대로
// 따른다)다.
ROCKS_RENDERER_API double ReflectionCaptureBoxDistance(const Vec3d& mins, const Vec3d& maxs,
                                                       const Vec3d& point) noexcept;

// UE GetLookupVectorForSphereCapture다: 먼 교점 − offset(교점 없으면 ray 그대로·alpha 0). alpha는
// 1 − x²(3 − 2x), x = saturate(2.5 normalizedDistance − 1.5).
ROCKS_RENDERER_API Vec3d ReflectionCaptureSphereLookup(const Vec3d& ray, const Vec3d& position,
                                                       const ReflectionCaptureShading& capture,
                                                       double normalizedDistance,
                                                       double& alpha) noexcept;

// UE GetLookupVectorForBoxCapture다(NormalAdjust 0): 상자 공간 slab 먼 교점 → world 교점 − (C +
// offset), alpha = 1 − smoothstep(0, 0.7 t, ½t만큼 줄인 상자와 수신점의 거리). t = 0이면 상자 안
// 1·밖 0이다.
ROCKS_RENDERER_API Vec3d ReflectionCaptureBoxLookup(const Vec3d& ray, const Vec3d& position,
                                                    const ReflectionCaptureShading& capture,
                                                    double& alpha) noexcept;

// capture 하나의 합성 표본 요청이다(Composite가 sample에 넘긴다).
struct ReflectionCaptureSampleRequest {
    Vec3d direction;
    uint32 arraySlot = 0;
};

// 구운 조명이 있는 view의 섞기 입력이다(30.6.8절 RS7e3).
struct ReflectionCaptureMixInputs {
    ReflectionMixing mixing;
    // 수신점의 정적 간접 조도 휘도와 표면 roughness다.
    double indirectIrradiance = 0.0;
    double roughness = 0.0;
    // capture slot마다의 평균 밝기다. 음수면 내용이 없는 slot이다.
    Span<const float> slotBrightness;
    // capture 합에 곱하는 간접 반사광 배율(precomputedIndirectSpecularColorScale)이다.
    Vec3d indirectSpecularScale{1.0, 1.0, 1.0};
    double indirectSpecularScaleLuminance = 1.0;
    // sky light의 확산을 구울 수 있는가(Dynamic이 아님)와 그 평균 밝기(× 하늘 색 휘도)다. 참이면
    // 하늘 반사도 배율을 받고, 거짓이면 배율 뒤에 더한다.
    bool bakedSky = false;
    double skyBrightness = 0.0;
};

// 옛 slot과 새 slot의 평균 밝기를 cube와 같은 비율로 섞는다. 한쪽이 비었으면 다른 쪽 값이고, 둘 다
// 비었으면 음수다(셰이더 ReflectionCaptureBlendedBrightness).
ROCKS_RENDERER_API double
ReflectionCaptureBlendedBrightness(const ReflectionCaptureShading& capture,
                                   Span<const float> slotBrightness) noexcept;

// UE CompositeReflectionCapturesAndSkylightTWS다. captures는 셀 순서(정렬 순서 — 먼저가 위)이고
// sample(request)는 cube array 표본 RGBA(mip은 호출자가 정한다)를 돌려준다. mix가 null이면(구운
// 조명이 없는 view) 결과 = Σ capture 기여 + 남은 알파 × skyReflection이고, 있으면 capture 합과
// 구울 수 있는 하늘 반사에 간접 조도로 정한 배율을 곱한다.
template <typename SampleFunction>
Vec3d CompositeReflectionCaptures(Span<const ReflectionCaptureShading> captures,
                                  const Vec3d& position, const Vec3d& ray, double startAlpha,
                                  const Vec3d& skyReflection, SampleFunction&& sample,
                                  const ReflectionCaptureMixInputs* mix = nullptr) noexcept {
    double brightness = 0.0;
    double brightnessLeft = 1.0;
    Vec3d result;
    double alpha = startAlpha;
    for (const ReflectionCaptureShading& capture : captures) {
        if (alpha < ReflectionCaptureMinAlpha) {
            break;
        }

        const Vec3d offset = position - capture.position;
        const double distance = offset.Length();
        if (!(distance < capture.radius)) {
            continue;
        }

        double distanceAlpha = 0.0;
        const double normalized = distance / capture.radius > 1.0 ? 1.0 : distance / capture.radius;
        const Vec3d direction =
            capture.shape == RenderReflectionCaptureShape::Box
                ? ReflectionCaptureBoxLookup(ray, position, capture, distanceAlpha)
                : ReflectionCaptureSphereLookup(ray, position, capture, normalized, distanceAlpha);
        distanceAlpha *= capture.fade;
        Vector4<double> value =
            sample(ReflectionCaptureSampleRequest{direction, capture.arraySlot});
        if (capture.blendSlot != ReflectionCaptureNoSlot) {
            // 부드러운 다시 찍기(53.9절): 옛 내용에서 새 내용으로 선형이다.
            const Vector4<double> old =
                sample(ReflectionCaptureSampleRequest{direction, capture.blendSlot});
            value = old * (1.0 - capture.blend) + value * capture.blend;
        }

        const double scale = distanceAlpha * capture.brightness * alpha;
        result += Vec3d(value.x, value.y, value.z) * scale;
        alpha *= 1.0 - value.w * distanceAlpha;
        const double average =
            mix != nullptr ? ReflectionCaptureBlendedBrightness(capture, mix->slotBrightness)
                           : -1.0;
        if (average >= 0.0) {
            brightness += average * distanceAlpha * brightnessLeft;
            brightnessLeft *= 1.0 - distanceAlpha;
        }
    }

    if (mix != nullptr) {
        result =
            Vec3d(result.x * mix->indirectSpecularScale.x, result.y * mix->indirectSpecularScale.y,
                  result.z * mix->indirectSpecularScale.z);
        brightness *= mix->indirectSpecularScaleLuminance;
        if (mix->bakedSky) {
            result += skyReflection * alpha;
            brightness += mix->skyBrightness * brightnessLeft;
            alpha = 0.0;
        }

        result = result * static_cast<double>(ReflectionMixingWeight(
                              mix->mixing, static_cast<float>(mix->indirectIrradiance),
                              static_cast<float>(brightness), static_cast<float>(mix->roughness)));
    }

    return result + skyReflection * alpha;
}

} // namespace rocks::render
