#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/VolumetricCloud.h>
#include <Renderer/VolumetricCloudMedium.h>

// 볼륨 구름 그림자 맵의 CPU 몫이다(Docs/Design/Renderer 44.5d절 VC4 — UE
// VolumetricCloudRendering.cpp:1779–1895·2030–2221, VolumetricCloud.usf MainPS·MainShadowFilterCS·
// MainShadowTemporalProcessCS, VolumetricCloudCommon.ush GetCloudVolumetricShadow). 대기 태양 광원
// 하나의 광원 쪽 직교 맵 공간(행렬·기준점·표본 수)을 double로 정하고, 셰이더와 같은 식의 texel
// 참조·2×2 축소·1/2 추적 복제·표본 함수를 둔다.
//
// 사용 예(렌더러 — 프레임의 첫 조명 view 카메라로 한 번):
//   if (VolumetricCloudShadowMapWanted(light, settings)) {
//       const VolumetricCloudShadowMap map =
//           VolumetricCloudShadowMapOf(layer, *light, settings, cameraCm, frameIndex);
//       const Mat4d toClip = VolumetricCloudShadowTranslatedToClip(map, viewCameraCm);
//   }
namespace rocks::render {

// 맵 기준 해상도·추적 표본 수 기준·하한(UE :429·1891–1892), 지평 배수 분자(UE :1894 — 0.2 ÷
// |cos|), pixel 격자 snap 배율(UE :1865 — 해상도 × 0.5 × 0.5), up 벡터를 바꾸는 |d · Z| 문턱(UE
// :1815), 대기 광원 수(UE NUM_ATMOSPHERE_LIGHTS)다.
inline constexpr uint32 VolumetricCloudShadowBaseResolution = 512;
inline constexpr double VolumetricCloudShadowBaseSampleCount = 16.0;
inline constexpr double VolumetricCloudShadowMinSampleCount = 4.0;
inline constexpr double VolumetricCloudShadowHorizonNumerator = 0.2;
inline constexpr double VolumetricCloudShadowPixelGridFactor = 0.25;
inline constexpr double VolumetricCloudShadowUpThreshold = 0.99;
inline constexpr uint32 VolumetricCloudShadowMaxLights = 2;
// 구름 맵 칸이다(44.5e절 VC5b): 대기 광원 0·1의 그림자 맵 뒤에 sky AO 맵 하나다. 추적 상수 블록
// 번호(view × 칸 수 + 칸)와 export 기록(RendererGpu::LatestVolumetricCloudShadow의 light 인자)이
// 쓴다.
inline constexpr uint32 VolumetricCloudSkyAoSlot = VolumetricCloudShadowMaxLights;
inline constexpr uint32 VolumetricCloudMapSlots = VolumetricCloudShadowMaxLights + 1;
// 정점 경로 마커(44.5d절 VC4b3b — 상수 cloudShadowLights.w의 비트, 셰이더
// Fog/VolumetricCloudShadowSample.rsh의 CloudShadowVertex…Bit와 같은 값)다.
inline constexpr uint32 CloudShadowVertexTranslucent = 1u;
inline constexpr uint32 CloudShadowVertexWater = 2u;
// 1/2 추적의 배율과 오프셋 주기(UE :1797–1803 — frame mod 4)다.
inline constexpr uint32 VolumetricCloudShadowHalfTracingScale = 2;
inline constexpr uint32 VolumetricCloudShadowFrameCycle = 4;
// capture view(ViewState 없음)의 맵 frame 번호다(UE Status 0 — 오프셋 (0, 0), 44.5f절 VC6c2 리뷰
// 반영).
inline constexpr uint64 VolumetricCloudCaptureShadowFrameIndex = 0;

// 광원 하나의 맵 공간이다. 위치는 world cm, 방향은 광원이 나아가는 단위 방향(UE GetDirection —
// RenderLightDesc::direction의 반대)이다. 행렬은 world → 광원 clip(UE ReversedZOrtho — near z 1·
// far z 0)과 그 역이다.
struct VolumetricCloudShadowMap {
    uint32 resolution = 0;
    uint32 tracingResolution = 0;
    // 추적 픽셀 → 맵 uv 배율·오프셋(UE CloudShadowmapTracingPixelScaleOffset)이다.
    uint32 tracingScale = 1;
    IntVec2 tracingOffset;
    Vec3d traceDirection;
    Vec3d lightPositionCm;
    Vec3d anchorCm;
    double farDepthKm = 1.0;
    double sampleCount = 0.0;
    // 맵 값에 곱하는 세기(UE CloudShadowStrength)와 앞 깊이 bias(km)다.
    double strength = 0.0;
    double depthBias = 0.0;
    Mat4d worldToLightClip;
    Mat4d lightClipToWorld;
};

// 맵 texel 하나다(UE R11G11B10 (앞 깊이 km, 평균 소멸 1/m, 최대 광학 깊이)).
struct VolumetricCloudShadowTexel {
    double frontDepthKm = 0.0;
    double meanExtinction = 0.0;
    double maxOpticalDepth = 0.0;
};

// world 위치(cm)의 회색 소멸(1/m)이다. CPU 참조가 매질 모양을 받는 함수다(시험 머티리얼의 식).
using VolumetricCloudShadowExtinction = double (*)(const Vec3d& worldCm,
                                                   const void* context) noexcept;

// 광원이 맵을 갖는가다(UE ShouldRenderCloudShadowmap :343–346 — 설정 켬, 대기 태양 광원 번호
// 0·1, castCloudShadows, 세기 > 0). light가 null이면 거짓이다.
ROCKS_RENDERER_API bool
VolumetricCloudShadowMapWanted(const RenderLightDesc* light,
                               const VolumetricCloudSettings& settings) noexcept;

// 맵 해상도 = min(int(512 × 배율)(버림), 최대 해상도)다(UE :425–432).
ROCKS_RENDERER_API uint32 VolumetricCloudShadowMapResolution(
    const RenderLightDesc& light, const VolumetricCloudSettings& settings) noexcept;

// 맵 공간이다(UE :1779–1895). cameraCm은 기준 카메라(프레임의 첫 조명 view) world 위치,
// frameIndex는 1/2 추적 오프셋(frame mod 4)을 정한다. 층은 VolumetricCloudLayerOf 결과다(world km
// 중심).
ROCKS_RENDERER_API VolumetricCloudShadowMap VolumetricCloudShadowMapOf(
    const VolumetricCloudLayer& layer, const RenderLightDesc& light,
    const VolumetricCloudSettings& settings, const Vec3d& cameraCm, uint64 frameIndex) noexcept;

// translated world(world − viewCameraCm) → 광원 clip과 그 역이다(셰이더 행렬 — UE :1881).
ROCKS_RENDERER_API Mat4d VolumetricCloudShadowTranslatedToClip(const VolumetricCloudShadowMap& map,
                                                               const Vec3d& viewCameraCm) noexcept;
ROCKS_RENDERER_API Mat4d VolumetricCloudShadowClipToTranslated(const VolumetricCloudShadowMap& map,
                                                               const Vec3d& viewCameraCm) noexcept;

// 추적 pass 상수다(셰이더 VolumetricCloudShadowConstants — 행렬·층 중심은 viewCameraCm 기준
// translated, 층 기하는 구름 상수와 같은 값).
ROCKS_RENDERER_API VolumetricCloudShadowConstants ComputeVolumetricCloudShadowConstants(
    const VolumetricCloudLayer& layer, const VolumetricCloudShadowMap& map,
    const Vec3d& viewCameraCm) noexcept;

// 맵을 읽는 쪽 상수다(공유 slot CloudShadowSampling — 44.5d절 VC4b). maps[i]가 null이면 그 광원은
// 단위 행렬·(1, 0, 0, 0)(맵 없음 — UE :3186–3193)이고, 있으면 viewCameraCm 기준 translated → 광원
// clip 행렬과 (far km, lights[i] 표면 강도, 대기 강도, 1)이다. 맵 값에 이미 cloudShadowStrength가
// 곱해져 있으므로 그 강도는 싣지 않는다. 표면 광원 칸(44.5d절 VC4b3 — UE
// SetupLightCloudTransmittanceParameters)의 x·y는 맵이 있고 lights[i] 표면 강도 > 0이고
// directional[i] ≥ 0(view directional 목록 위치 —
// RenderViewResult::volumetricCloudShadowDirectional)이면 그 위치, 아니면 −1이다. 정점 경로(44.5d절
// VC4b3b — UE SelectedForwardDirectionalLightProxy) z는 view directional 목록 첫 광원(번호 0)이 x면
// 0, 아니고 y면 1, 둘 다 아니면 −1이고, w는 vertexPasses(CloudShadowVertexTranslucent·
// CloudShadowVertexWater 비트 합 — CloudShadowVertexPasses)다. 대기의 불투명 그림자 칸(53.6절 —
// skyOpaqueShadow0·1·MapOffset)은 0(끔)이고 view 그림자를 만든 렌더러가 채운다.
ROCKS_RENDERER_API CloudShadowSamplingConstants ComputeCloudShadowSamplingConstants(
    const VolumetricCloudShadowMap* const (&maps)[VolumetricCloudShadowMaxLights],
    const RenderLightDesc (&lights)[VolumetricCloudShadowMaxLights],
    const int32 (&directional)[VolumetricCloudShadowMaxLights], uint32 vertexPasses,
    const Vec3d& viewCameraCm) noexcept;

// sky AO 맵을 읽는 쪽 상수다(공유 slot CloudSkyAoSampling — 44.5e절 VC5b). map이 null이면 단위
// 행렬·(1, 0, 0, 0)(맵 없음)이고, 있으면 viewCameraCm 기준 translated → sky AO clip 행렬과 (far km,
// 1, 0, 0)이다(세기는 맵 값에 있다).
// 예: ComputeCloudSkyAoSamplingConstants(&skyAoSpace, view.cameraLocation).
ROCKS_RENDERER_API CloudSkyAoSamplingConstants ComputeCloudSkyAoSamplingConstants(
    const VolumetricCloudShadowMap* map, const Vec3d& viewCameraCm) noexcept;

// 설정의 정점 경로 표지다(44.5d절 VC4b3b — 반투명 CloudShadowVertexTranslucent, 물
// CloudShadowVertexWater).
ROCKS_RENDERER_API uint32 CloudShadowVertexPasses(const VolumetricCloudSettings& settings) noexcept;

// 상수 값을 float4 buffer로 올리는 배치다(44.5d절 VC4b4·44.5e절 VC5b — 볼륨 안개
// LightScattering·대기 LUT CS·sky light capture CS는 GLES compute uniform 상한 때문에 상수 slot
// 대신 이 buffer를 읽는다). 칸: 행렬 0의 행 넷(0–3), 행렬 1의 행 넷(4–7), sampling0·1(8·9),
// lights(10), sky AO 행렬의 행 넷(11–14), sky AO 표본(15), 대기 광원 0·1의 불투명 그림자(16·17 —
// 53.6절), 그 그림자가 가상 그림자일 때의 투영 차이(18). 셰이더 VolumetricCloudShadowSample.rsh의
// buffer 칸 번호와 같다.
inline constexpr uint32 CloudShadowSamplingBufferMatrixRows = 4u;
inline constexpr uint32 CloudShadowSamplingBufferSampling = 8u;
inline constexpr uint32 CloudShadowSamplingBufferLights = 10u;
inline constexpr uint32 CloudShadowSamplingBufferSkyAoMatrix = 11u;
inline constexpr uint32 CloudShadowSamplingBufferSkyAoSampling = 15u;
inline constexpr uint32 CloudShadowSamplingBufferSkyOpaque = 16u;
inline constexpr uint32 CloudShadowSamplingBufferSkyOpaqueMapOffset = 18u;
inline constexpr uint32 CloudShadowSamplingBufferFloat4Count = 19u;
// constants·skyAo를 위 배치로 out에 옮긴다. 예: PackCloudShadowSamplingBuffer(
// ComputeCloudShadowSamplingConstants(...), ComputeCloudSkyAoSamplingConstants(...), values) 뒤
// values를 buffer로 올린다(sky AO를 읽지 않는 pass는 ComputeCloudSkyAoSamplingConstants(nullptr,
// …)).
ROCKS_RENDERER_API void PackCloudShadowSamplingBuffer(
    const CloudShadowSamplingConstants& constants, const CloudSkyAoSamplingConstants& skyAo,
    shader::ShaderFloat4 (&out)[CloudShadowSamplingBufferFloat4Count]) noexcept;

// 추적 texel 하나의 값이다(UE MainPS :2100–2215 그대로 — 구 교차는 double, 층 안 판정 없음).
// extinction은 표본 world 위치의 회색 소멸이다(null이면 매질 없음).
ROCKS_RENDERER_API VolumetricCloudShadowTexel EvaluateVolumetricCloudShadowTexel(
    const VolumetricCloudLayer& layer, const VolumetricCloudShadowMap& map,
    const IntVec2& tracingTexel, VolumetricCloudShadowExtinction extinction,
    const void* context) noexcept;

// 추적 맵의 가로줄 하나를 매질로 만든다(위 함수와 같은 식, 소멸은 RGB의 평균). out의 길이가 줄의
// 너비이고 out[x]가 texel (x, row)다. 매질은 texel을 가리지 않고 점을 모아 읽는다. 구름 그림자 맵과
// sky AO 맵이 함께 쓴다. 매질이 실패하면 그 오류이고 out은 쓰지 않은 texel이 남는다.
//
// 예(하늘 굽기 — 줄마다): TraceVolumetricCloudShadowRow(layer, map, y, medium,
//                             Span<VolumetricCloudShadowTexel>(texels + y * width, width));
ROCKS_RENDERER_API Result<void> TraceVolumetricCloudShadowRow(
    const VolumetricCloudLayer& layer, const VolumetricCloudShadowMap& map, int32 row,
    VolumetricCloudMedium& medium, Span<VolumetricCloudShadowTexel> out) noexcept;

// 공간 필터 한 단계의 출력 크기(floor(입력 ÷ 2) — UE :2033)다.
ROCKS_RENDERER_API IntVec2 VolumetricCloudShadowFilteredSize(const IntVec2& size) noexcept;

// 2×2 축소다(UE MainShadowFilterCS :2330–2345 — texel 순서 (0,0)·(1,0)·(1,1)·(0,1), 앞 깊이는 UE
// 식 S − 평균|dᵢ − S|, 나머지는 평균).
ROCKS_RENDERER_API VolumetricCloudShadowTexel
FilterVolumetricCloudShadowQuad(const VolumetricCloudShadowTexel (&quad)[4]) noexcept;

// 1/2 추적 복제에서 전체 해상도 픽셀이 읽는 추적 texel이다(UE MainShadowTemporalProcessCS — history
// 무효 갈래, 픽셀 ÷ 배율).
ROCKS_RENDERER_API IntVec2 VolumetricCloudShadowTracingSource(const IntVec2& pixel,
                                                              uint32 tracingScale) noexcept;

// 맵 표본이다(UE GetCloudVolumetricShadow — bilinear·clamp, texel 중심 (i + 0.5) ÷ 크기). texels는
// 행 우선 size.x × size.y다. 투과율을 돌려주고 광학 깊이를 opticalDepth에 쓴다(null 허용).
// worldToLightClip은 world → clip 행렬이다(translated면 위치도 translated).
ROCKS_RENDERER_API double SampleVolumetricCloudShadow(Span<const VolumetricCloudShadowTexel> texels,
                                                      const IntVec2& size,
                                                      const Mat4d& worldToLightClip,
                                                      double farDepthKm, const Vec3d& position,
                                                      double* opticalDepth) noexcept;

// 구름 sky AO 맵(44.5e절 VC5 — UE VolumetricCloudRendering.cpp:470–512·1914–1964·2059–2081,
// VolumetricCloud.usf MainShadowFilterCS PERMUTATION_SKYAO :2264–2322)이다. 맵은 그림자 맵과 같은
// 구조·texel(앞 깊이 km, 세기 × 평균 소멸, 세기 × 최대 광학 깊이)이고 위에서 행성 중심 쪽으로
// 추적한다. 필터는 texel마다 위쪽 원뿔 16방향의 투과율을 모은다.
//
// 사용 예(렌더러 — 맵 공간 주인 view 카메라로):
//   if (VolumetricCloudSkyAoWanted(sky, settings)) {
//       const VolumetricCloudShadowMap map = VolumetricCloudSkyAoMapOf(layer, sky, settings,
//       cameraCm);
//       // 추적은 ComputeVolumetricCloudShadowConstants(layer, map, viewCameraCm) 상수로 그림자
//       PS를
//       // 쓴다.
//   }
//
// 필터 격자 한 변(UE U·V 각 4 — 방향 16개)과 투과율 합이 0일 때의 광학 깊이(UE 100), 방향 cos 하한
// (UE 0.0000001)이다.
inline constexpr uint32 VolumetricCloudSkyAoFilterGrid = 4;
inline constexpr uint32 VolumetricCloudSkyAoFilterSampleCount =
    VolumetricCloudSkyAoFilterGrid * VolumetricCloudSkyAoFilterGrid;
inline constexpr double VolumetricCloudSkyAoOpaqueOpticalDepth = 100.0;
inline constexpr double VolumetricCloudSkyAoMinCosine = 0.0000001;

// sky AO 맵을 만드는가다(UE ShouldRenderCloudSkyAO — sky light 있음·cloudAmbientOcclusion·설정 켬).
// 구름·머티리얼·view 조건은 렌더러가 본다.
ROCKS_RENDERER_API bool
VolumetricCloudSkyAoWanted(const RenderSkyLightDesc& sky,
                           const VolumetricCloudSettings& settings) noexcept;

// 맵 해상도 = min(int(512 × 해상도 배율)(float 곱 버림), 최대 해상도)다(UE :484–491).
ROCKS_RENDERER_API uint32 VolumetricCloudSkyAoResolution(
    const RenderSkyLightDesc& sky, const VolumetricCloudSettings& settings) noexcept;

// 맵 공간이다(UE :1914–1964): 기준점은 cameraCm 아래 행성 표면 점의 snap, 추적 방향은 층 중심 쪽,
// 광원 위치는 기준점 위 (층 꼭대기 고도 + snap), far는 그 두 배, 직교 폭은 2 × 반지름, pixel 격자
// snap 없음, 전체 해상도 추적, 표본 수는 설정, 세기는 AO 세기, bias 0이다.
ROCKS_RENDERER_API VolumetricCloudShadowMap
VolumetricCloudSkyAoMapOf(const VolumetricCloudLayer& layer, const RenderSkyLightDesc& sky,
                          const VolumetricCloudSettings& settings, const Vec3d& cameraCm) noexcept;

// 필터 방향 index(0–15 — U 번호 × 4 + V 번호)의 단위 방향(맵 축, z가 위)이다(UE
// UniformSampleHemisphere(U ÷ 4, (1 − a) + a × V ÷ 4), U·V = 0.125 + 번호). index가 범위 밖이면
// (0, 0, 1)이다.
ROCKS_RENDERER_API Vec3d VolumetricCloudSkyAoFilterDirection(uint32 index,
                                                             double apertureScale) noexcept;

// 필터 texel 하나다(UE MainShadowFilterCS PERMUTATION_SKYAO): 맵 texel 중심에서 16방향 uv 오프셋
// (방향.xy × 층 바닥 고도 ÷ max(cos 하한, 방향.z) ÷ (반지름 ÷ 해상도) ÷ 해상도)을 bilinear·clamp로
// 읽어 앞 깊이·평균 소멸은 평균, 최대 광학 깊이는 −log(평균 투과율)(합 0이면 100)이다. texels는 행
// 우선 size.x × size.y(정사각 — 해상도는 size.x)다. 크기가 틀리면 빈 texel이다.
ROCKS_RENDERER_API VolumetricCloudShadowTexel FilterVolumetricCloudSkyAoTexel(
    Span<const VolumetricCloudShadowTexel> texels, const IntVec2& size, const IntVec2& texel,
    const VolumetricCloudLayer& layer, const RenderSkyLightDesc& sky) noexcept;

// sky AO 필터 CS 상수다(44.5e절 VC5b — VolumetricCloudSkyAoFilterCompute): (해상도, 1 ÷ (texel 세계
// 크기 cm × 해상도), 층 바닥 고도 cm, aperture 배율)다. FilterVolumetricCloudSkyAoTexel과 같은
// 값이다. 해상도 0(맵 없음)이면 모두 0이고 필터 pass(AddVolumetricCloudSkyAoFilterPass)는 크기 0을
// Error로 거부한다.
ROCKS_RENDERER_API VolumetricCloudSkyAoFilterConstants ComputeVolumetricCloudSkyAoFilterConstants(
    const VolumetricCloudLayer& layer, const RenderSkyLightDesc& sky, uint32 resolution) noexcept;

// GPU 하드웨어 bilinear의 정밀도다(44.5d절 VC4b5): subtexel 가중 정밀도(texel — D3D 하한 8비트)다.
// 그리고 RGBA16Float 맵을 보간한 결과는 fp16으로 돌아온다(D3D12 NVIDIA에서 확인 — 앞 깊이가 약
// 300 km면 0.25 km 간격이라 층 안 표본의 광학 깊이가 0.25까지 흔들린다).
inline constexpr double VolumetricCloudShadowFilterSubtexel = 1.0 / 256.0;

// 하드웨어 정밀도 범위의 어느 끝인가다: Lower는 가장 작은 투과율, Upper는 가장 큰 투과율이다.
enum class VolumetricCloudShadowBound : uint8 {
    Lower,
    Upper
};

// 맵 표본 투과율의 하드웨어 정밀도 범위 한 끝이다(44.5d절 VC4b5 — CPU 참조를 GPU 결과와 견줄 때
// 쓴다). 표본 위치 그대로와 texel 좌표로 (±VolumetricCloudShadowFilterSubtexel, ±같은 값) 흔든 넷,
// 모두 다섯 곳에서 보간한 세 칸을 fp16 이웃으로 반올림한다. Lower는 투과율이 낮아지는 쪽(앞 깊이
// 내림, 평균 소멸·최대 광학 깊이 올림), Upper는 그 반대쪽으로 반올림하고 다섯 가운데 가장 작은
// (Lower)·큰(Upper) 투과율을 돌려준다. 같은 인자의 SampleVolumetricCloudShadow 값은 두 끝 사이다.
// 맵 크기가 틀리면 1이다. 예: lower = SampleVolumetricCloudShadowBound(texels, size, toClip, far,
// position, VolumetricCloudShadowBound::Lower).
ROCKS_RENDERER_API double
SampleVolumetricCloudShadowBound(Span<const VolumetricCloudShadowTexel> texels, const IntVec2& size,
                                 const Mat4d& worldToLightClip, double farDepthKm,
                                 const Vec3d& position, VolumetricCloudShadowBound bound) noexcept;

} // namespace rocks::render
