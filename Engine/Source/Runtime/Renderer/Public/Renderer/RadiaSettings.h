#pragma once

#include <Base/Types.h>
#include <Renderer/RadiaOcclusionSettings.h>
#include <Renderer/RadiaProbeSettings.h>
#include <Renderer/RadiaRayTracingSettings.h>
#include <Renderer/RadiaReflectionSettings.h>
#include <Renderer/RadiaTranslucencySettings.h>
#include <Renderer/RadiaWorldProbeSettings.h>

namespace rocks::render {

// 카드 배치 시각화가 그릴 카드다(CVar render.radia.visualize.*).
struct RadiaPlacementSettings {
    // 인스턴스의 경계까지 이 거리(cm) 안의 카드만 그린다(r.Lumen.Visualize.CardPlacementDistance).
    float maxDistance = 5000.0f;
    // 메시의 카드 목록에서 이 번호만 그린다(음수면 모두 — …CardPlacementIndex).
    int32 card = -1;
    // 이 방향(−X, +X, −Y, +Y, −Z, +Z)을 보는 카드만 그린다(음수면 모두).
    int32 direction = -1;

    bool operator==(const RadiaPlacementSettings&) const noexcept = default;
};

// surface cache 시각화의 추적이다(Docs/Design/Renderer 37.5j절 5 — CVar render.radia.visualize.*).
struct RadiaVisualizeSettings {
    // 카메라에서 이 거리(cm)까지는 메시마다의 거리장을, 그 뒤는 전역 거리장을 추적한다. 0이면 전역
    // 거리장만이다(r.Lumen.Visualize.MaxMeshSDFTraceDistance).
    float meshTraceDistance = 180.0f;
    // 자리를 가진 가장 고운 페이지부터 읽는다. 끄면 늘 있는 가장 거친 페이지만 읽는다
    // (r.Lumen.Visualize.HiResSurface).
    bool finestPages = true;

    bool operator==(const RadiaVisualizeSettings&) const noexcept = default;
};

// 표면이 없는 texel을 이웃으로 채우는 카드다(…SurfaceCache.DilationMode — UE와 같은 값).
enum class RadiaDilation : uint8 {
    None = 0,
    // 거의 양면인 메시(잎처럼 얇은 것)만이다.
    MostlyTwoSided = 1,
    All = 2,
};

// surface cache 조명의 설정이다(Docs/Design/Renderer 37.5h절 5).
struct RadiaLightingSettings {
    // 직접광을 넣는다(r.LumenScene.DirectLighting). 끄면 자체 발광만 남는다.
    bool direct = true;
    // 한 프레임에 atlas 넓이를 이 값으로 나눈 만큼 다시 비춘다(…DirectLighting.UpdateFactor).
    float directUpdateFactor = 32.0f;
    // 그림자 광선을 표면에서 띄우는 거리다(전역 거리장 voxel 반 개의 배수 —
    // …DirectLighting.GlobalSDF.ShadowRayBias).
    float shadowBias = 1.0f;
    // directional 광원의 그림자를 메시마다의 거리장으로 추적한다(37.5i절 —
    // …DirectLighting.OffscreenShadowing.TraceMeshSDFs). 끄면 전역 거리장만 쓴다.
    bool meshDistanceFields = true;
    // 그 광선을 표면에서 띄우는 거리(cm — …DirectLighting.MeshSDF.ShadowRayBias)다.
    float meshShadowBias = 2.0f;
    // 지형에서 시작한 그림자 광선이 그 지형을 다시 맞지 않게 하는 거리다(카드 texel의 배수 —
    // …DirectLighting.Heightfield.ShadowRayBias, UE의 단위는 반 texel).
    float terrainShadowBias = 1.0f;
    // 광원에서 본 평면을 나누는 타일의 목표 크기(cm — r.DFShadowCullTileWorldSize)와, 타일마다
    // 담는 객체 수의 평균 상한(r.DFShadowAverageObjectsPerCullTile)이다. 넘친 타일은 전역 거리장을
    // 추적한다.
    float shadowTileSize = 200.0f;
    uint32 objectsPerShadowTile = 128;
    // 화면 절두체에서 이만큼(cm) 안의 페이지를 먼저 비춘다. 음수면 보지 않는다
    // (r.LumenScene.Lighting.MaxDistanceFromFrustumToPrioritize에 대응).
    float frustumDistance = 500.0f;
    // 프레임마다 모든 페이지를 비춘다(r.LumenScene.Lighting.ForceLightingUpdate).
    bool updateAll = false;

    bool operator==(const RadiaLightingSettings&) const noexcept = default;
};

// surface cache 되먹임의 설정이다(Docs/Design/Renderer 37.5l절 5 —
// r.LumenScene.SurfaceCache.Feedback.*).
struct RadiaFeedbackSettings {
    // 화면이 읽은 카드의 고해상도 페이지를 요청한다(Feedback). 끄면 늘 있는 거친 페이지만 남는다.
    bool enabled = true;
    // 화면 타일 한 변의 픽셀 수다(TileSize — 2의 거듭제곱으로 올린다). 타일마다 프레임마다 한 번
    // 적는다.
    uint32 tileSize = 16;
    // 원하는 단계에 더한다(ResLevelBias). 크면 더 고운 페이지를 부른다.
    float levelBias = -0.5f;
    // 이보다 많은 타일이 원한 페이지만 요청한다(MinPageHits).
    uint32 minPageHits = 16;

    bool operator==(const RadiaFeedbackSettings&) const noexcept = default;
};

// surface cache 간접광의 설정이다(Docs/Design/Renderer 37.5k절 5, 괄호는 r.LumenScene.Radiosity.*).
struct RadiaRadiositySettings {
    // 표면이 서로 비추는 빛을 더한다(r.LumenScene.Radiosity). 끄면 직접광과 자체 발광만 남는다.
    bool enabled = true;
    // 한 프레임에 atlas 넓이를 이 값으로 나눈 만큼 다시 비춘다(UpdateFactor).
    float updateFactor = 64.0f;
    // 카드 texel 몇 개마다 probe를 두는가다. 2의 거듭제곱(8까지)으로 올린다(ProbeSpacing).
    uint32 probeSpacing = 4;
    // probe마다 반구를 이 수의 제곱으로 나눠 광선을 하나씩 쏜다(HemisphereProbeResolution).
    uint32 probeResolution = 4;
    // 이웃 probe와 섞는다: 0 끔, 1 네 이웃, 2 열세 칸(SpatialFilterProbes와 그 KernelSize).
    uint32 filterKernel = 1;
    // 다른 면에 있는 probe를 섞지 않는다(ProbePlaneWeighting). 배율이 클수록 엄하게 거른다
    // (ProbePlaneWeightingDepthScale의 부호를 바꾼 값).
    bool planeWeighting = true;
    float planeWeightingScale = 100.0f;
    // 한 광선이 가져오는 밝기의 상한이다. 화면의 노출을 곱한 값으로 견준다(MaxRayIntensity).
    float maxRayIntensity = 40.0f;
    // 광선의 시작을 표면에서 띄우는 거리와, 그 자리부터 맞기 시작하는 거리(cm)다
    // (DistanceFieldSurfaceSlopeBias·DistanceFieldSurfaceBias).
    float surfaceBias = 5.0f;
    float minTraceDistance = 10.0f;
    // 지난 값과 섞는다(Temporal). maxFrames는 세는 프레임 수의 상한(1–64)이고, probe와 광선을
    // 흔드는 순서의 길이이기도 하다(Temporal.MaxFramesAccumulated).
    bool temporal = true;
    uint32 maxFrames = 4;
    // 음수가 아니면 그 순서로 고정한다(진단 — Temporal.FixedJitterIndex).
    int32 fixedJitter = -1;

    bool operator==(const RadiaRadiositySettings&) const noexcept = default;
};

// Radia 장면과 surface cache의 렌더러 설정이다(Docs/Design/Renderer 37.5f절 3.5 — CVar
// render.radia.*, 괄호는 UE 이름). 기본값은 품질 묶음의 기본 등급(Epic — 37.5q절)과 같다.
struct RadiaSettings {
    // 끄면 Radia를 고른 view에 동적 간접광이 없다(r.Lumen.DiffuseIndirect.Allow).
    bool enabled = true;
    // 쓰는 view가 없어도 장면을 유지한다.
    bool keepScene = false;
    // 빠른 카메라에 맞춰 해상도를 낮추고 한 프레임에 더 찍는다(r.LumenScene.FastCameraMode).
    bool fastCamera = false;
    // 앞면의 한 변이 이보다(cm) 작은 메시와 카드는 넣지 않는다(…SurfaceCache.MeshCardsMinSize).
    float minCardSize = 10.0f;
    // atlas 한 변의 texel 수다(…SurfaceCache.AtlasSize).
    uint32 atlasSize = 4096;
    // 한 프레임에 찍는 페이지 수다(…SurfaceCache.CardCapturesPerFrame).
    uint32 capturesPerFrame = 300;
    // atlas 넓이 ÷ 임시 캡처 atlas 넓이다(…SurfaceCache.CardCaptureFactor).
    float captureFactor = 64.0f;
    // 전역 거리장보다 이만큼(cm) 먼 카드까지 둔다(…SurfaceCache.CardCaptureMargin).
    float captureMargin = 0.0f;
    // 지형 카드의 상자를 이만큼(cm) 넓힌다(…SurfaceCache.HeightfieldCaptureMargin). 바꾸면 카드를
    // 모두 다시 놓는다.
    float terrainMargin = 10.0f;
    // 한 프레임에 카드를 빼는 인스턴스 수다(…SurfaceCache.RemovesPerFrame).
    uint32 removesPerFrame = 512;
    // 임시 캡처 atlas와 찍는 수 가운데 오래된 페이지를 다시 찍는 데 쓰는 비율이다
    // (…SurfaceCache.CardCaptureRefreshFraction).
    float refreshFraction = 0.125f;
    // 머티리얼이 바뀐 인스턴스를 바로 다시 찍는다(…SurfaceCache.CardCaptureEnableInvalidation).
    bool invalidation = true;
    // 카드 해상도 = 이 값 × 카드 크기 ÷ 거리다(…SurfaceCache.CardTexelDensityScale).
    float texelDensityScale = 100.0f;
    // 카드 크기 1 cm마다의 texel 수 상한이다(…SurfaceCache.CardMaxTexelDensity).
    float maxTexelDensity = 0.2f;
    // 이보다 낮은 해상도의 카드는 숨긴다(…SurfaceCache.CardMinResolution). 직교 view가 있으면
    // orthographicMinResolution을 쓰고, 그 값이 0이면 바꾸지 않는다
    // (r.Lumen.Ortho.LumenSceneMinCardResolution).
    uint32 minResolution = 2;
    uint32 orthographicMinResolution = 1;
    // 카드 해상도의 상한이다(…SurfaceCache.CardMaxResolution).
    uint32 maxResolution = 512;
    // 0이 아니면 거리와 상관없이 이 해상도를 쓴다(…SurfaceCache.CardFixedDebugResolution).
    uint32 fixedResolution = 0;
    // 고해상도 페이지를 이만큼의 프레임 동안 쓰지 않으면 버린다
    // (…SurfaceCache.NumFramesToKeepUnusedPages).
    uint32 keepUnusedFrames = 256;
    // 프레임마다 모두 버리고 다시 찍는다(…SurfaceCache.RecaptureEveryFrame).
    bool recaptureEveryFrame = false;
    // 카드를 놓고 빼고 찍는 일을 멈춘다(…SurfaceCache.Freeze).
    bool freeze = false;
    RadiaDilation dilation = RadiaDilation::None;
    // atlas의 자체 발광과 조명에 곱하는 고정된 노출(EV)이다
    // (r.EyeAdaptation.CachedLightingPreExposure).
    float cachedExposure = 4.0f;
    // 광선이 가는 가장 먼 거리(PostRadiaSettings::maxTraceDistance)에 곱한다
    // (r.Lumen.TraceDistanceScale).
    float traceDistanceScale = 1.0f;
    // 지형 카드의 깊이를 추적하는 걸음 수(1–256 — r.LumenScene.Heightfield.MaxTracingSteps)와,
    // 지형에서 시작한 광선이 그 지형을 다시 맞지 않게 하는 거리(카드 texel의 배수)다(37.5s절 5).
    uint32 terrainTraceSteps = 32;
    float terrainTraceBias = 1.0f;
    // 다층 저장 view에서 간접광과 반사를 따로 구하는 closure의 최대 수(1–8)다. 1이면 화소마다 한
    // 번만 구한다(LayeredSurface 14.1절).
    uint32 layeredClosures = 8;
    RadiaPlacementSettings placement{};
    RadiaVisualizeSettings visualize{};
    RadiaLightingSettings lighting{};
    RadiaRadiositySettings radiosity{};
    RadiaFeedbackSettings feedback{};
    RadiaProbeSettings probe{};
    RadiaWorldProbeSettings worldProbe{};
    RadiaOcclusionSettings occlusion{};
    RadiaReflectionSettings reflection{};
    RadiaTranslucencySettings translucency{};
    RadiaRayTracingSettings rayTracing{};

    bool operator==(const RadiaSettings&) const noexcept = default;
};

// atlas 한 변의 물리 페이지 수(1–64)와, 임시 캡처 atlas 한 변의 물리 페이지 수다. 캡처 atlas는 가장
// 큰 카드 하나가 들어가고 atlas보다 크지 않다. resolution은 surface cache 해상도 배율이다.
ROCKS_RENDERER_API uint32 RadiaAtlasPagesOf(const RadiaSettings& settings,
                                            float resolution) noexcept;
ROCKS_RENDERER_API uint32 RadiaCapturePagesOf(const RadiaSettings& settings,
                                              float resolution) noexcept;

// 배율과 빠른 카메라를 적용한 카드 해상도의 상한이다.
ROCKS_RENDERER_API uint32 RadiaMaxCardResolutionOf(const RadiaSettings& settings,
                                                   float resolution) noexcept;

// atlas에 넣는 빛에 곱하는 배율이다(2^−cachedExposure).
ROCKS_RENDERER_API float RadiaCachedPreExposureOf(const RadiaSettings& settings) noexcept;

} // namespace rocks::render
