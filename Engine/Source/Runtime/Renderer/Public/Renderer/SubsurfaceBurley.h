#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Result.h>
#include <Renderer/SubsurfaceSeparable.h>
#include <Renderer/SubsurfaceTiles.h>

// 화면 공간 산란 Burley AFIS의 CPU 쪽이다(Docs/Design/Renderer 32.9절 RS9b4 — UE
// SubsurfaceBurleyNormalized.ush BurleyNormalizedSS·UpdateQualityVariance·GetHistoryState,
// PostProcessSubsurface.usf SetupIndirectCS의 종류 분류, ComputeGenerateMips.usf). 식은 셰이더
// Deferred/SubsurfaceBurley.rsf와 같고, 표본 위치가 GPU와 같은 texel을 고르도록 float로 계산한다.
// 렌더러가 상수를 정하고, 시험이 GPU 결과의 기준으로 쓴다.
//
// 사용 예(시험 — PassOne 한 픽셀):
//   render::SubsurfaceBurleySettings settings;
//   settings.viewport = render::ComputeSubsurfaceViewport(rectMin, renderSize, extent, false);
//   settings.numSamples = render::SubsurfaceBurleySampleCount(Vec4d(), false, 0);
//   render::SubsurfaceBurleyTrace trace;
//   const Vec4d out = render::SubsurfaceBurleyPixel(inputs, settings, pos, &trace);
namespace rocks::render {

// 픽셀 종류 비트다(엔진 셰이더 Shared/SubsurfaceBurleyLayout.h SubsurfacePixelType*와 같다 — UE
// TYPE_SEPARABLE·TYPE_BURLEY·TYPE_IN_VIEWPORT).
inline constexpr uint32 SubsurfacePixelTypeSeparableBit = 1;
inline constexpr uint32 SubsurfacePixelTypeBurleyBit = 2;
inline constexpr uint32 SubsurfacePixelTypeInViewportBit = 4;
// 무효 profile 번호다(UE SSS_PROFILE_ID_INVALID).
inline constexpr uint32 SubsurfaceInvalidProfileNumber = 255;

// profile 번호(GBuffer D r 반올림, 자르지 않은 값)의 구현이 Burley인가다(UE
// GetSubsurfaceProfileUseBurley — atlas 열 4 a가 0 ± 0.01, atlas 밖 번호는 행 0).
ROCKS_RENDERER_API bool SubsurfaceProfileUsesBurley(const SubsurfaceAtlasView& atlas,
                                                    uint32 profileNumber) noexcept;

// GBuffer D r 인코딩의 profile 번호(UE ExtractSubsurfaceProfileInt — 반올림, 자르지 않음)다.
ROCKS_RENDERER_API uint32 SubsurfaceProfileNumberOf(double encoded) noexcept;

// Burley setup 한 픽셀의 결과다: Setup 값(분리형 setup과 같은 식), 픽셀 종류 비트, profile id
// cache 값(cache를 쓰는 판만 의미가 있다)이다.
struct SubsurfaceBurleySetupResult {
    Vec4d color;
    uint32 type = 0;
    uint32 profileId = SubsurfaceInvalidProfileNumber;
};

// Burley setup 한 픽셀이다(UE SetupIndirectCS의 강제 분리형이 아닌 갈래). 종류: FullRes는 그
// 픽셀의 profile, HalfRes는 유효한 마지막 장면 표본(A·B·C·D 순 lerp 사슬)의 profile이고, viewport
// 안이면 in-viewport 비트를 더한다. passthrough면 Setup 알파를 mask로 바꾼다.
ROCKS_RENDERER_API SubsurfaceBurleySetupResult SubsurfaceBurleySetupPixel(
    const SubsurfaceSceneView& scene, const SubsurfaceAtlasView& atlas,
    const SubsurfaceSeparableSettings& settings, bool passthrough, IntVec2 pos) noexcept;

// AFIS·SEPARABLE 목록을 채운다(GPU SubsurfaceTileTypeListCompute와 같은 순서 — AllNonPassthrough
// 목록 순에서 거른다). typeFlags는 타일마다 픽셀 종류 OR(행 우선)이고, 조건은 (Burley ∧ in
// viewport)·(Separable ∧ in viewport)다. lists는 BuildSubsurfaceTileLists 결과다. 실패: 크기가 타일
// 수와 다름 InvalidArgument.
ROCKS_RENDERER_API Result<void> BuildSubsurfaceTileTypeLists(Span<const uint32> typeFlags,
                                                             IntVec2 tileDimension,
                                                             SubsurfaceTileLists& lists) noexcept;

// Setup 텍스처의 mip 수(UE min(6, 1 + ⌊log2 min(extent)⌋))와 mip level의 크기(max(extent >>
// level, 1))다.
ROCKS_RENDERER_API uint32 SubsurfaceBurleySetupMipCount(IntVec2 extent) noexcept;
ROCKS_RENDERER_API IntVec2 SubsurfaceBurleyMipExtent(IntVec2 extent, uint32 level) noexcept;

// mip 한 texel이다(UE ComputeGenerateMips — 대상 texel 중심 UV의 원본 bilinear, 가중은 정확한
// float 값).
ROCKS_RENDERER_API Vec4d SubsurfaceBurleyMipTexel(const SubsurfaceImage& source,
                                                  IntVec2 destinationExtent,
                                                  IntVec2 destination) noexcept;

// UE R2Sequence(번호)다(float 식 frac(a × 번호), a = (1/φ, 1/φ²)).
ROCKS_RENDERER_API Vec2 SubsurfaceBurleyR2(uint32 index) noexcept;

// UE Rand3DPCG16(p)의 x다(16 bit).
ROCKS_RENDERER_API uint32 SubsurfaceBurleyPcg16(int32 x, int32 y, int32 z) noexcept;

// Burley 표본 반경(mm — UE RadiusRootFindByApproximation 뒤 max(·, 1e-5))과 Pdf(UE GetPdf)다.
// d = DMFP ÷ S(표본 채널)다.
ROCKS_RENDERER_API float SubsurfaceBurleyRadius(float d, float random) noexcept;
ROCKS_RENDERER_API float SubsurfaceBurleyPdf(float radius, float d) noexcept;

// 표본 수다(UE GetNumOfSamplesBasedOnQuality 뒤 override): history = (r, g, b, a) 품질 history,
// HalfRes면 실제 분포 분산 식이다. override > 0이면 그 값이다. 결과는 정수로 자른 값이다.
ROCKS_RENDERER_API uint32 SubsurfaceBurleySampleCount(const Vec4d& history, bool halfRes,
                                                      uint32 numSamplesOverride) noexcept;

// 자르기 전 표본 수(float — [8, 64]로 clamp한 값)다. 시험은 정수에서
// SubsurfaceSceneTexelBoundaryEpsilon 안이면 모호로 본다.
ROCKS_RENDERER_API float SubsurfaceBurleySampleCountValue(const Vec4d& history,
                                                          bool halfRes) noexcept;

// 재투영 입력이다(32.9.5절 RS9b4b — UE GetHistoryState): 직전 품질 history(texels가 비면 UE
// 1×1 검정처럼 0), 장면 device Z(sceneExtent, 행 우선), velocity(sceneExtent — 비면 없음, 카메라
// 이동만), clipToPrevClip의 열 0·1·3(셰이더 상수와 같은 float)이다.
struct SubsurfaceBurleyHistoryInputs {
    SubsurfaceImage history;
    Span<const float> deviceZ;
    Span<const Vec4d> velocity;
    IntVec2 sceneExtent;
    Vec4 prevClipX;
    Vec4 prevClipY;
    Vec4 prevClipW;
};

// 한 픽셀의 재투영 결과다: 읽은 history(OffScreen이면 0), OffScreen, 읽은 history
// texel(OffScreen이면 (−1, −1)), velocity를 썼는가와 모호 판정(|과거 screen|이 1에서, history 좌표
// × 크기가 정수에서 SubsurfaceSceneTexelBoundaryEpsilon 안)이다.
struct SubsurfaceBurleyHistoryState {
    Vec4d history;
    bool offScreen = false;
    IntVec2 historyTexel{-1, -1};
    bool velocityUsed = false;
    bool offScreenBoundary = false;
    bool texelBoundary = false;
    // 장면 깊이·velocity point 조회가 값이 다른 두 texel의 경계(같은 폭 안)였는가다.
    bool sceneTexelBoundary = false;
};

// 산란 픽셀 pos(BufferUV = (pos + 0.5) ÷ extent)의 재투영이다(UE GetHistoryState — REPROJECTION
// 1·ENABLE_VELOCITY 1). 식은 셰이더 BurleyGetHistoryState와 같다.
ROCKS_RENDERER_API SubsurfaceBurleyHistoryState
SubsurfaceBurleyHistoryOf(const SubsurfaceBurleyHistoryInputs& inputs,
                          const SubsurfaceViewport& viewport, IntVec2 pos) noexcept;

// PassOne 입력이다: Setup mip 사슬(mip 0부터), profile id cache(산란 extent — cache를 쓰는 판만),
// 장면 GBuffer·profile atlas다.
struct SubsurfaceBurleyInputs {
    Span<const SubsurfaceImage> setupMips;
    Span<const uint32> profileIds;
    SubsurfaceSceneView scene;
    SubsurfaceAtlasView atlas;
};

// PassOne 한 view의 설정이다.
struct SubsurfaceBurleySettings {
    SubsurfaceViewport viewport;
    bool halfRes = false;
    float sssScaleX = 0.0f;
    // View stateFrameIndex(UE View.FrameNumber 대응 — 32.9.2절)다.
    uint32 frameNumber = 0;
    // 이 픽셀의 표본 수(SubsurfaceBurleySampleCount)다.
    uint32 numSamples = 0;
    // mip을 읽는가(AFIS 타일 수 ≥ 문턱 — UE ShouldGenerateMipmaps)다.
    bool useMips = false;
    bool profileIdCache = true;
    bool bilateralNormal = true;
};

// PassOne 한 픽셀의 표본 이력이다(시험의 모호 판정): 표본 좌표 × mip 크기의 소수부가 정수에서
// SubsurfaceSceneTexelBoundaryEpsilon 안이었는가, ceil 전 mip 단계가 정수에서 그만큼 안이었는가,
// 장면 GBuffer 조회가 texel 경계였는가, 쓴 mip의 최댓값, 표본 수다.
struct SubsurfaceBurleyTrace {
    bool texelBoundary = false;
    bool mipBoundary = false;
    bool sceneTexelBoundary = false;
    uint32 maxMip = 0;
    uint32 samples = 0;
    // 채널별 가중 합과 가장 큰 표본 가중이다(진단 — 가중이 아래 한계 근처인 채널).
    float weighting[3] = {};
    float maxWeight[3] = {};
    // 표본 좌표 × mip 크기의 소수부가 정수에서 가장 가까웠던 거리(texel)다.
    float minBoundaryDistance = 1.0f;
};

// PassOne 한 픽셀(산란 텍스처 pos)이다(UE BurleyNormalizedSS — 텍스처 갈래, point 표본은 Load).
// 중심 Setup 알파 ≤ 0이면 0이다. 알파 = 표본 수다.
ROCKS_RENDERER_API Vec4d SubsurfaceBurleyPixel(const SubsurfaceBurleyInputs& inputs,
                                               const SubsurfaceBurleySettings& settings,
                                               IntVec2 pos, SubsurfaceBurleyTrace* trace) noexcept;

// PassTwo history 갱신 한 픽셀이다(UE UpdateQualityVariance): surface는 SubpassOne(a = 표본 수),
// controlVariable은 jitter를 뺀 UV의 Setup bilinear, history는 읽은 품질 history(없으면 0)다.
// offScreen이면 가중 1이다. 표본 수 ≤ 0이면 0이다.
ROCKS_RENDERER_API Vec4d SubsurfaceBurleyVarianceHistory(const Vec4d& surface,
                                                         const Vec4d& controlVariable,
                                                         const Vec4d& history, bool offScreen,
                                                         bool halfRes) noexcept;

} // namespace rocks::render
