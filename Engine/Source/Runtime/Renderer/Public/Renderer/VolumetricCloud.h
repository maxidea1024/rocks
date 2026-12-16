#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <RenderData/RenderLightDesc.h>
#include <RendererShaders/RendererShaderParameters.h>

// 볼륨 구름의 설정·층 기하·추적 구간·위상·octave와 CPU 참조다(Docs/Design/Renderer 44.5a절 VC1 —
// UE VolumetricCloudRendering.cpp·VolumetricCloud.usf). 추적 셰이더(VC2)와 같은 식이다.
//
// 사용 예(렌더러 — view마다):
//   const VolumetricCloudLayer layer = VolumetricCloudLayerOf(lights.VolumetricCloud(),
//                                                             lights.SkyAtmosphere());
//   const VolumetricCloudTraceRange range = ComputeVolumetricCloudTraceRange(
//       layer, cameraKm, direction, true, depthCm);
//   if (range.trace) {
//       const VolumetricCloudSampleCounts samples = VolumetricCloudSampleCount(
//           range.tMaxCm - range.tMinCm, settings,
//           VolumetricCloudSampleCountMax(settings, lights.VolumetricCloud(), false));
//   }
namespace rocks::render {

// 설정 기본값(UE r.VolumetricCloud.* — VolumetricCloudRendering.cpp:40–80)이다. 거리는 km다.
inline constexpr float VolumetricCloudDefaultDistanceToSampleMaxCount = 15.0f;
inline constexpr uint32 VolumetricCloudDefaultSampleMinCount = 2;
// clamp 수 기본은 int32 최대다(UE 2147483647 — CVar가 int32다).
inline constexpr uint32 VolumetricCloudDefaultSampleClampCount =
    static_cast<uint32>(NumericLimits<int32>::Max());
inline constexpr float VolumetricCloudDefaultViewRaySampleMaxCount = 768.0f;
inline constexpr float VolumetricCloudDefaultReflectionRaySampleMaxCount = 80.0f;
inline constexpr uint32 VolumetricCloudDefaultStepSizeOnZeroConservativeDensity = 1;
// 그림자 표본 수 최대 기본(UE r.VolumetricCloud.Shadow.ViewRaySampleMaxCount)과 그림자 표본 수
// 기준(UE UVolumetricCloudComponent::BaseShadowRaySampleCount), 그림자 추적 거리 아래 끝(km — UE
// FMath::Max(0.1f, …))이다.
inline constexpr float VolumetricCloudDefaultShadowViewRaySampleMaxCount = 80.0f;
inline constexpr float VolumetricCloudBaseShadowRaySampleCount = 10.0f;
inline constexpr double VolumetricCloudMinShadowTracingDistanceKm = 0.1;
// view 표본 수 기준(UE UVolumetricCloudComponent::BaseViewRaySampleCount)과 표본 수 최대의 아래
// 끝(UE FMath::Max(2.0f, …))이다.
inline constexpr float VolumetricCloudBaseViewRaySampleCount = 96.0f;
inline constexpr float VolumetricCloudMinSampleCountMax = 2.0f;
// 표본 수 거리의 아래 끝(cm — UE FMath::Max(1.0f, km × 1e5))이다.
inline constexpr double VolumetricCloudMinDistanceToSampleMaxCountCm = 1.0;
inline constexpr double VolumetricCloudKilometersToCentimeters = 100000.0;
inline constexpr double VolumetricCloudCentimetersToMeters = 0.01;
// 위상 g 자르기(UE SamplePhaseFunction)다.
inline constexpr double VolumetricCloudMaxPhaseG = 0.999;
// 다중 산란 항 수 상한(UE MSCOUNT = 1 + 최대 octave 둘)이다.
inline constexpr uint32 VolumetricCloudMaxOctaveCount = 3;
// 안전 소멸 계수(1/m — UE SafeExtinctionThreshold)다.
inline constexpr double VolumetricCloudSafeExtinction = 0.000001;
// 머티리얼 소멸·발광 상한(UE SampleExtinctionCoefficients·SampleEmissive — [0, 65000]로
// 자른다)이다.
inline constexpr double VolumetricCloudMaxCoefficient = 65000.0;
// 구름 없음 깊이(km — UE MaxHalfFloat, 추적 RT1과 CPU 참조의 "층 없음" 값)다.
inline constexpr double VolumetricCloudNoDepthKm = 65504.0;

// 설정(render.volumetric_cloud.*)이다.
struct VolumetricCloudSettings {
    bool enabled = true;
    // 표본 수가 최대에 이르는 추적 거리(km)다.
    float distanceToSampleMaxCount = VolumetricCloudDefaultDistanceToSampleMaxCount;
    uint32 sampleMinCount = VolumetricCloudDefaultSampleMinCount;
    uint32 sampleClampCount = VolumetricCloudDefaultSampleClampCount;
    float viewRaySampleMaxCount = VolumetricCloudDefaultViewRaySampleMaxCount;
    float reflectionRaySampleMaxCount = VolumetricCloudDefaultReflectionRaySampleMaxCount;
    // 보수 밀도가 0인 표본을 만나면 건너뛰는 표본 수다(VC2 추적이 쓴다).
    uint32 stepSizeOnZeroConservativeDensity =
        VolumetricCloudDefaultStepSizeOnZeroConservativeDensity;
    // 그림자 ray march 표본 수 최대(VC2 — UE Shadow.ViewRaySampleMaxCount)다.
    float shadowViewRaySampleMaxCount = VolumetricCloudDefaultShadowViewRaySampleMaxCount;
    // 먼 sky light·대기 광원을 구름 조명에 쓰는가다(UE EnableDistantSkyLightSampling·
    // EnableAtmosphericLightsSampling — 기본 켬).
    bool distantSkyLightSampling = true;
    bool atmosphericLightsSampling = true;
};

// 층 기하와 추적 거리다(UE FVolumetricCloudCommonShaderParameters 몫 — VolumetricCloudRendering.cpp
// :1747–1768). 반지름은 km, 거리는 cm다.
struct VolumetricCloudLayer {
    Vec3d centerKm;
    double planetRadiusKm = 0.0;
    double bottomRadiusKm = 0.0;
    double topRadiusKm = 0.0;
    double tracingStartMaxDistanceCm = 0.0;
    double tracingStartDistanceFromCameraCm = 0.0;
    double tracingMaxDistanceCm = 0.0;
    RenderVolumetricCloudTracingMaxDistanceMode tracingMaxDistanceMode =
        RenderVolumetricCloudTracingMaxDistanceMode::DistanceFromCloudLayerEntryPoint;
};

// 층 기하다. 대기가 있으면(present) 행성 중심·반지름은 대기 것이고 구름 planetRadiusKm은 쓰지
// 않는다(UE와 같다). 없으면 중심 (0, 0, −행성 반지름) km다(world 원점이 지면).
ROCKS_RENDERER_API VolumetricCloudLayer VolumetricCloudLayerOf(
    const RenderVolumetricCloudDesc& cloud, const RenderSkyAtmosphereDesc& atmosphere) noexcept;

// 광선 하나의 추적 구간이다. trace가 거짓이면 그리지 않는다(UE 셰이더 이른 return).
struct VolumetricCloudTraceRange {
    bool trace = false;
    double tMinCm = 0.0;
    double tMaxCm = 0.0;
};

// 추적 구간이다(UE VolumetricCloud.usf:529–705). rayOriginKm은 world km(층 중심과 같은 공간),
// rayDirection은 단위 벡터다. depthTest가 참이면(UE OpaqueIntersectionMode ≥ 2) 깊이 버퍼 거리
// depthDistanceCm이 층 진입보다 앞이면 그리지 않고 뒤면 그 거리에서 자른다.
ROCKS_RENDERER_API VolumetricCloudTraceRange ComputeVolumetricCloudTraceRange(
    const VolumetricCloudLayer& layer, const Vec3d& rayOriginKm, const Vec3d& rayDirection,
    bool depthTest, double depthDistanceCm) noexcept;

// 표본 수 최대다: max(2, min(96 × view 배율, view 최대)). reflection이면 반사 배율·반사 최대다(UE
// VolumetricCloudRendering.cpp:1773·2356–2358).
ROCKS_RENDERER_API double VolumetricCloudSampleCountMax(const VolumetricCloudSettings& settings,
                                                        const RenderVolumetricCloudDesc& cloud,
                                                        bool reflection) noexcept;

// 구간 하나의 표본 수다: evaluated는 step(= 구간 ÷ evaluated)을 정하고, traced는 루프가 멈추는
// 수(clamp 뒤 — 걸리면 구간 앞부분만 추적한다)다(UE VolumetricCloud.usf:709–716).
struct VolumetricCloudSampleCounts {
    uint32 evaluated = 0;
    uint32 traced = 0;
};

// 구간 rangeCm의 표본 수다: evaluated = max(최소, 최대 × saturate(구간 ÷ max(1, 거리 km × 1e5)))를
// 내린 값, traced = min(evaluated, clamp 수)다.
ROCKS_RENDERER_API VolumetricCloudSampleCounts VolumetricCloudSampleCount(
    double rangeCm, const VolumetricCloudSettings& settings, double sampleCountMax) noexcept;

// 이중 Henyey–Greenstein 위상이다(UE SamplePhaseFunction): g·g2를 [−0.999, 0.999]로, blend를
// [0, 1]로 자르고 HG(g, −cosθ)와 HG(g2, −cosθ)를 blend로 섞는다. cosTheta는 광원 쪽 방향과 광선
// 방향의 내적이다.
ROCKS_RENDERER_API double VolumetricCloudPhase(double cosTheta, double g, double g2,
                                               double blend) noexcept;

// 다중 산란 항 하나다(산란·소멸 계수 1/m, 위상).
struct VolumetricCloudOctave {
    Vec3d scattering;
    Vec3d extinction;
    double phase = 0.0;
};

// 다중 산란 항들이다(count는 1 + octave 수).
struct VolumetricCloudOctaves {
    uint32 count = 1;
    VolumetricCloudOctave octaves[VolumetricCloudMaxOctaveCount];
};

// 다중 산란 항이다(UE SetupParticipatingMediaContext·SetupParticipatingMediaPhaseContext): 항 0은
// albedo × 소멸·소멸·기본 위상이고, 항 i는 앞 항의 산란·소멸에 배율을 곱하며(배율은 항마다 제곱),
// 위상은 lerp(등방, 기본 위상, 위상 배율)이다(위상 배율도 항마다 제곱). octaveCount는 덧붙는 항
// 수(0–2 — 넘으면 2)다.
ROCKS_RENDERER_API VolumetricCloudOctaves ComputeVolumetricCloudOctaves(
    const Vec3d& albedo, const Vec3d& extinction, double multiScatteringScattering,
    double multiScatteringExtinction, double multiScatteringPhase, uint32 octaveCount,
    double basePhase) noexcept;

// 그림자 표본 수다: max(2, min(10 × 그림자 배율, 그림자 view 최대))다(UE
// VolumetricCloudRendering.cpp:1774).
ROCKS_RENDERER_API double
VolumetricCloudShadowSampleCount(const VolumetricCloudSettings& settings,
                                 const RenderVolumetricCloudDesc& cloud) noexcept;

// 구름 조명 광원 하나(대기 광원 번호 0·1)다: 광원 쪽 단위 벡터, 지면 투과율 뒤 조도 × 구름 산란
// 배율(대기 광원 표본을 끄면 0), 있음이다.
struct VolumetricCloudLight {
    Vec3d toLight;
    Vec3d illuminance;
    bool enabled = false;
};

// view 하나의 구름 상수 입력이다.
struct VolumetricCloudViewInputs {
    // 카메라 위치(world cm)다.
    Vec3d cameraLocationCm;
    VolumetricCloudLight lights[RenderAtmosphereLightCount];
    // 추적 텍스처 크기(view의 1/2 올림)다.
    IntVec2 traceSize;
    // 반사 view인가다(표본 수 최대가 반사 값).
    bool reflection = false;
};

// 추적 텍스처 크기(Mode 1 — ceil(view / 2))다.
ROCKS_RENDERER_API IntVec2 VolumetricCloudTraceSize(const IntVec2& viewSize) noexcept;

// `VolumetricCloud` 상수 블록이다(44.5b절 — 층 중심은 카메라 기준 km, 먼 sky light는 셰이더가 대기
// LUT·sky SH로 정하고 상수는 켬만 싣는다).
ROCKS_RENDERER_API VolumetricCloudConstants ComputeVolumetricCloudConstants(
    const RenderVolumetricCloudDesc& cloud, const RenderSkyAtmosphereDesc& atmosphere,
    const VolumetricCloudSettings& settings, const VolumetricCloudViewInputs& view) noexcept;

// 구 층 CPU 참조 입력이다(44.5b절 — 추적 PS와 같은 식, 층 안 상수 매질).
struct VolumetricCloudLayerReferenceInput {
    VolumetricCloudLayer layer;
    // 카메라 위치(world km — 층 중심과 같은 공간)와 단위 광선 방향이다.
    Vec3d cameraKm;
    Vec3d direction;
    // 깊이 버퍼 거리(cm — 깊이 시험은 늘 켬, 하늘은 큰 값)다.
    double depthCm = 0.0;
    VolumetricCloudSettings settings;
    double sampleCountMax = 0.0;
    double shadowSampleCount = 0.0;
    double shadowTracingDistanceCm = 0.0;
    double stopTracingTransmittanceThreshold = 0.0;
    // 매질(1/m·albedo·발광 휘도/m·위상·다중 산란)이다.
    Vec3d extinction;
    Vec3d albedo;
    Vec3d emissive;
    double phaseG = 0.0;
    double phaseG2 = 0.0;
    double phaseBlend = 0.0;
    bool advanced = false;
    double multiScatteringScattering = 1.0;
    double multiScatteringExtinction = 1.0;
    double multiScatteringPhase = 1.0;
    uint32 octaveCount = 0;
    VolumetricCloudLight lights[RenderAtmosphereLightCount];
    // 먼 sky light 휘도와 sky light 바닥 가시성(1 − 가림)이다.
    Vec3d distantSkyLuminance;
    double skyLightBottomVisibility = 1.0;
};

// 추적 PS 출력(노출 전 배율 1)이다: color = (휘도, 회색 투과율), depthKm = (앞 깊이, 깊이 버퍼
// 거리).
struct VolumetricCloudLayerReferenceResult {
    Vec4d color{0.0, 0.0, 0.0, 1.0};
    Vec2d depthKm;
};

// 추적 PS 한 픽셀의 CPU 참조다(VolumetricCloudTrace.rsf와 같은 식 — 그림자 x² ray march, 표본 t =
// TMin + (i + 0.5)·step).
ROCKS_RENDERER_API VolumetricCloudLayerReferenceResult
EvaluateVolumetricCloudLayerReference(const VolumetricCloudLayerReferenceInput& input) noexcept;

// CPU 참조 입력이다: 수평 무한 상수 밀도 층(곡률 없음 — 시험 기하) 하나와 광선·광원 하나.
struct VolumetricCloudSlabInput {
    // 층 바닥·꼭대기 높이(world z cm)다. 층 밖은 매질이 없다.
    double bottomCm = 0.0;
    double topCm = 0.0;
    // 매질(UE 머티리얼 출력 — albedo, 소멸 1/m, 발광 휘도/m, 위상 g·g2·blend, 다중 산란 배율·octave
    // 수)이다.
    Vec3d albedo;
    Vec3d extinction;
    Vec3d emissive;
    double phaseG = 0.0;
    double phaseG2 = 0.0;
    double phaseBlend = 0.0;
    double multiScatteringScattering = 1.0;
    double multiScatteringExtinction = 1.0;
    double multiScatteringPhase = 1.0;
    uint32 octaveCount = 0;
    // 광선(world cm·단위 방향)과 추적 구간(cm)·표본 수(step을 정하는 수 — 평가 수), 루프가 멈추는
    // 수(추적 수 — 0이면 표본 수), 투과율 멈춤 문턱이다.
    Vec3d originCm;
    Vec3d direction;
    double tMinCm = 0.0;
    double tMaxCm = 0.0;
    uint32 sampleCount = 1;
    uint32 tracedSampleCount = 0;
    double stopTracingTransmittanceThreshold = 0.0;
    // 광원 쪽 단위 벡터와 조도다.
    Vec3d toLight;
    Vec3d lightIlluminance;
};

// CPU 참조 결과다(휘도, 광선 투과율).
struct VolumetricCloudSlabResult {
    Vec3d luminance;
    Vec3d transmittance{1.0, 1.0, 1.0};
};

// 층 하나를 지나는 광선의 휘도·투과율이다(UE 추적 루프 — 표본 t = TMin + (i + 0.5)·StepT, 에너지
// 보존 적분 (S − S·T)/max(σt, 1e-6), 발광은 모든 항에 더한다). 주의: UE 주 view는 blue noise
// jitter이고 0.5는 반사 추적 값이다(Renderer 44.5a절). 광원 쪽 투과율은 표본에서 층 꼭대기까지의
// 해석 해(exp(−σt,i·거리))이고, 광원이 수평 아래면 0이다. 층 밖 표본은 건너뛴다(UE 보수 밀도 0 —
// 건너뛰기 1).
ROCKS_RENDERER_API VolumetricCloudSlabResult
EvaluateVolumetricCloudSlab(const VolumetricCloudSlabInput& input) noexcept;

} // namespace rocks::render
