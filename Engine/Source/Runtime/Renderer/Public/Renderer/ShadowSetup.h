#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/IdleMovableShadows.h>
#include <Renderer/LightShadowRule.h>
#include <Renderer/RenderView.h>
#include <Renderer/ShadowCasterRules.h>
#include <Renderer/VoxelConeTracing.h>
#include <ShaderCore/ShaderParameterTypes.h>

// CPU 그림자 설정이다(Docs/Design/Renderer 26.3–26.5절 RS3a — UE DirectionalLightComponent.cpp
// GetSplitDistance·GetShadowSplitBounds·GetShadowSplitBoundsDepthRange, ShadowSetup.cpp
// SetupWholeSceneProjection·CalculateShadowFadeAlpha·ClampShadowResolution, ShadowRendering.cpp
// UpdateShaderDepthBias, Local·SpotLightSceneProxy GetEffectiveScreenRadius). 장치 없이 계산만 하고
// 렌더러가 프레임마다 그림자 view 목록·atlas 배치·caster 판정을 만든다.
//
// 그림자 투영 규약(26.6절): 광원 기저(axisX, axisY, axisZ — axisZ는 빛이 나아가는 방향)와 원점에서
// directional은 직교 clip = (dot(p − o, X)/R, dot(p − o, Y)/R, 선형 깊이, 1), spot·point는 원근
// clip = (x·c, y·c, (z − n)·f/(f − n), z)다(보통 Z — 가까움 0, LessEqual, clear 1). 저장 깊이는 둘
// 다 선형 (directional: clip z, local: (z − n)/(f − n))이다. 타일 안쪽 해상도에 맞추고 둘레
// border는 같은 투영의 바깥을 담는다(PCF가 이웃 타일을 읽지 않는다 — point 면의 guard band도 된다).
//
// 사용 예(렌더러가 view마다 CSM, 장면에 local):
//   render::CsmCascade cascades[render::MaxShadowCascades];
//   const uint32 count = render::ComputeCsmCascades(view, light, settings, cascades);
//   render::ShadowViewSetup setup = render::MakeCascadeShadow(view, light, cascades[0], settings);
namespace rocks::render {

// 타일 둘레 texel 수(UE SHADOW_BORDER — ShadowSetup.cpp:877)다.
inline constexpr uint32 ShadowBorder = 4;
// directional subject 깊이 범위의 최소 반폭(cm — UE DepthRangeClamp 5000)이다.
inline constexpr double ShadowMinDepthRange = 5000.0;
// 그림자 view 데이터 칸 6 z(역수 깊이 범위)의 분모 하한(cm — near = far인 local의 0 나눗셈
// 방지)이다.
inline constexpr double ShadowMinDepthSpan = 1.0e-3;
// CSM 중심 snap 단위 texel 수(UE MaxDownsampleFactor 4 — ShadowSetup.cpp:1084–1095)다.
inline constexpr double ShadowSnapTexels = 4.0;
// RS3의 단 수 상한(26.3절 — render.shadow.csm.max_cascades 상한)이다.
inline constexpr uint32 MaxShadowCascades = 4;
// spot 근평면 최솟값(cm — UE MinLightW 0.1)과 point 근평면(cm — UE 1)이다.
inline constexpr double ShadowSpotMinNear = 0.1;
inline constexpr double ShadowPointNear = 1.0;
// point 면 수와 면 순서(UE CubeDirections — −X, +X, −Y, +Y, −Z, +Z)다.
inline constexpr uint32 ShadowPointFaceCount = 6;

// 그림자 투영의 기저다. z는 빛이 나아가는 방향, y는 맵의 위쪽, x = y × z다.
struct ShadowBasis {
    Vec3d x{1.0, 0.0, 0.0};
    Vec3d y{0.0, 1.0, 0.0};
    Vec3d z{0.0, 0.0, 1.0};
};

// directional과 spot의 기저다(광원의 방향과 접선에서 만든다).
ROCKS_RENDERER_API ShadowBasis LightShadowBasis(const RenderLightDesc& light) noexcept;

// point와 rect의 면 하나의 기저다(ShadowPointFaceCount 순서). 범위를 벗어난 번호는 0번 면이다.
ROCKS_RENDERER_API ShadowBasis PointShadowFaceBasis(uint32 face) noexcept;

// spot의 바깥 원뿔을 담는 원근 투영의 cot(반화각)이다. 투영 하나가 담을 수 있는 89°로 자르므로 늘
// 0보다 크다.
ROCKS_RENDERER_API double SpotShadowCotHalfFov(const RenderLightDesc& light) noexcept;

// 해상도 fade alpha가 이보다 작으면 그림자를 만들지 않는다(UE 1/256 — ShadowSetup.cpp:4353)다.
inline constexpr float ShadowMinFadeAlpha = 1.0f / 256.0f;
// atlas 최소 크기다(26.4절).
inline constexpr uint32 ShadowAtlasMinSize = 1024;

// 그림자 설정이다(render.shadow.* — 기본값은 UE CVar 기본값, 26.3절 테이블).
// whole-scene 그림자 캐시 설정이다(43.5c절 BW3a — UE r.Shadow.CacheWholeSceneShadows 1·
// r.Shadow.WholeSceneShadowCacheMb 150). 게임 lane이 ShadowCacheSettingsFromCVars로 만들어 장면
// 프레임 설정에 싣고, 렌더 lane이 Renderer::SetSystemSettings로
// 넘긴다(RendererSystemSettings::shadows.cache).
struct ShadowCacheSettings {
    // local 광원(spot·point 면)의 정적 깊이를 캐시하는가다.
    bool cacheWholeScene = true;
    // 캐시 텍스처 전체의 상한(MiB — local과 CSM 단이 나눠 쓴다)이다. 넘는 view는 캐시 없이 그린다.
    uint32 wholeSceneCacheMb = 150;
    // CSM 단의 정적 깊이를 캐시하는가다(43.5d절 BW3b — UE r.Shadow.CSMCaching 기본 0). scrolling이
    // 없어 단 투영이 완전히 같은 동안(카메라가 멈춘 동안)만 재사용한다.
    bool csmCaching = false;
};

struct ShadowSettings {
    // 필터 품질(UE r.ShadowQuality — Renderer 53.3절)이다: 0 동적 그림자 없음, 1 가까운 texel, 2
    // bilinear, 3 3×3, 4·5 5×5.
    uint32 quality = 5;
    uint32 csmMaxCascades = MaxShadowCascades;
    // UE
    // r.Shadow.MaxCSMResolution·r.Shadow.MaxResolution·r.Shadow.MinResolution·r.Shadow.FadeResolution.
    uint32 csmResolution = 2048;
    uint32 maxResolution = 2048;
    uint32 minResolution = 32;
    uint32 fadeResolution = 64;
    // UE r.Shadow.FadeExponent.
    float fadeExponent = 0.25f;
    // 이보다 작게 보이는 물체는 그림자를 드리우지 않는다(UE r.Shadow.RadiusThreshold). 경계 구
    // 반지름 ÷ 카메라까지의 거리다. 0이면 크기로 빼지 않는다.
    float casterRadiusThreshold = 0.01f;
    // UE r.Shadow.DistanceScale·r.Shadow.CSM.TransitionScale(둘 다 [0, 2]로 자른다).
    float distanceScale = 1.0f;
    float csmTransitionScale = 1.0f;
    // UE r.Shadow.TexelsPerPixelPointlight·TexelsPerPixelSpotlight.
    float texelsPerPixelPoint = 1.27324f;
    float texelsPerPixelSpot = 2.0f * 1.27324f;
    // 물체별 그림자의 texel 비율(UE r.Shadow.TexelsPerPixel — Renderer 52.12절 TLV6c1 반투명
    // 그림자)이다.
    float texelsPerPixel = 1.27324f;
    // UE
    // r.Shadow.CSMDepthBias·CSMSlopeScaleDepthBias·SpotLightDepthBias·SpotLightSlopeScaleDepthBias·
    // ShadowMaxSlopeScaleDepthBias.
    float csmDepthBias = 10.0f;
    float csmSlopeScaleDepthBias = 3.0f;
    float spotDepthBias = 3.0f;
    float spotSlopeScaleDepthBias = 3.0f;
    float maxSlopeScaleDepthBias = 1.0f;
    // UE r.Shadow.PointLightDepthBias·PointLightSlopeScaleDepthBias(point 면 — 장치 깊이 단위, 투영
    // 때 수신 쪽에 건다, Renderer 32.7.6절)다.
    float pointDepthBias = 0.02f;
    float pointSlopeScaleDepthBias = 3.0f;
    // Deferred 수신자 bias(UE r.Shadow.CSMReceiverBias·SpotLightReceiverBias — [0, 1], point는
    // 그림자 view의 slope bias, 26.7절)다.
    float csmReceiverBias = 0.9f;
    float spotReceiverBias = 0.5f;
    // 전이 배율(UE r.Shadow.TransitionScale·SpotLightTransitionScale — local 그림자 전이 크기
    // 1/배율 × 2 × userBias, 26.7절)이다.
    float transitionScale = 60.0f;
    // directional 물체별 그림자(inset·자기 전용 — 53.3절)다: 만드는가(UE r.Shadow.PerObject), bias
    // (UE r.Shadow.PerObjectDirectionalDepthBias·PerObjectDirectionalSlopeDepthBias), 전이 배율(UE
    // r.Shadow.TransitionScale), 받는 거리(cm — max(반지름 × 배율, 하한), UE
    // r.Shadow.PerObjectCastDistanceRadiusScale·PerObjectCastDistanceMin), 묶음마다 물체 수
    // 상한이다.
    bool perObject = true;
    float objectDepthBias = 10.0f;
    float objectSlopeScaleDepthBias = 3.0f;
    float objectTransitionScale = 60.0f;
    float objectCastDistanceScale = 8.0f;
    float objectCastDistanceMin = 32768.0f;
    uint32 maxObjects = 64;
    // 구운 그림자를 쓰는 directional의 물체별 그림자(30.6.6절 RS7e2c)다: CSM 거리(cm)가 이 값
    // 이상이면 만들지 않고(UE r.MaxCSMRadiusToAllowPerObjectShadows), 물체가 받는 정적 그림자의
    // 해상도 배율이다(UE r.Shadow.PreShadowResolutionFactor). 배율을 곱한 해상도가 fade 값부터
    // 옅어지고 하한에서 없어진다(UE r.Shadow.PreShadowFadeResolution·MinPreShadowResolution).
    float objectMaxStationaryDistance = 8000.0f;
    float objectPreshadowResolutionFactor = 1.0f;
    uint32 objectPreshadowFadeResolution = 16;
    uint32 objectPreshadowMinResolution = 8;
    // 그림자 local 광원 상한과 atlas 한 변 상한(26.2·26.4절).
    uint32 maxLocalLights = 64;
    uint32 atlasMaxSize = 8192;
    // 물체별 반투명 그림자 atlas 한 변(52.12절 TLV6c1 — UE 그림자 깊이 해상도 2048 ÷
    // GetTranslucentShadowDownsampleFactor)이다. 장면 atlas는 TranslucentShadowMaxAtlases장까지다.
    uint32 translucentAtlasSize = 1024;
    // Polyte 그림자가 고르는 cluster의 허용 오차를 2^값배로 키운다(Docs/Design/Polyte 5.8.2절, UE
    // r.Shadow.NaniteLODBias).
    float polyteLodBias = 1.0f;
    // 움직이지 않는 Movable 진단(render.shadow.idle_movable_* — 43.5h절)이다.
    IdleMovableShadowSettings idleMovables;
    // whole-scene 그림자 캐시(43.5c절 BW3a)다.
    ShadowCacheSettings cache;
    // 굽지 않은 정적 광원의 미리 보기 그림자(30.6.6절 RS7e2)다.
    UnbuiltShadowSettings unbuilt;
    // 대기 광원 그림자 표본(UE r.SkyAtmosphere.SampleLightShadowmap 기본 1 — Renderer 44.5d절
    // VC4b2)이다. 켜져 있고 광원이 castShadowsOnClouds나 castShadowsOnAtmosphere(53.6절)이면 마지막
    // CSM 단의 경계 구를 첫 단 near부터 잡고, castShadowsOnAtmosphere면 대기가 그 단을 읽는다.
    // 호스트는 SkyAtmosphereSampleLightShadowmapSetting으로 채운다.
    bool atmosphereSampleLightShadowmap = true;
};

// CSM 단 하나의 분할이다(view 깊이 cm — 26.3절).
struct CsmCascade {
    double splitNear = 0.0;
    double splitFar = 0.0;
    // 마지막 단이면 fadePlane부터 splitFar까지 그림자가 1로 사라진다(아니면 fadePlane = splitFar).
    double fadePlane = 0.0;
    double fadeLength = 0.0;
    // world 공간 단 경계 구다.
    Vec3d center;
    double radius = 1.0;
    // 이 단이 덮는 카메라 절두체 구간의 world 꼭짓점이다. 앞 넷이 가까운 면, 뒤 넷이 먼 면이고
    // 면마다 오른쪽 위, 오른쪽 아래, 왼쪽 위, 왼쪽 아래 순서다.
    Vec3d corners[8];
};

// 카메라 절두체를 광원 쪽으로 늘린 볼록 영역의 평면 수 상한이다(광원을 등진 면과 윤곽선 면).
inline constexpr uint32 MaxShadowReceiverPlanes = 12;

enum class ShadowViewKind : uint8 {
    Cascade,
    Spot,
    PointFace,
    // voxel 전용 태양 그림자(Renderer 36.6e절 BW5e — clipmap 단계 창마다 직교 투영, 화면 조명은
    // 읽지 않는다)다.
    VoxelSun,
    // directional 광원의 물체 하나 그림자(Renderer 53.3절 — inset·자기 전용, UE per-object
    // projected shadow)다.
    Object
};

// 문맥 물체가 없는 그림자 view의 casterRow 값이다.
inline constexpr uint32 NoShadowCasterRow = 0xFFFF'FFFFu;

// 직교 투영(directional — cascade·VoxelSun·Object)인가다. 투영·caster 판정·깊이 pass의 광원 쪽
// clamp가 같은 식을 쓴다.
inline bool IsOrthographicShadow(ShadowViewKind kind) noexcept {
    return kind == ShadowViewKind::Cascade || kind == ShadowViewKind::VoxelSun ||
           kind == ShadowViewKind::Object;
}

// 그림자 view 하나의 투영·해상도·bias다(atlas 자리는 PackShadowAtlas가 채운다).
struct ShadowViewSetup {
    ShadowViewKind kind = ShadowViewKind::Spot;
    // 장면 광원 테이블 행이다.
    uint32 lightRow = 0;
    // cascade면 그 view 번호와 단 번호, point면 면 번호, VoxelSun이면 view 번호와 clipmap 단계,
    // Object면 묶음 안 물체 번호다.
    uint32 viewIndex = 0;
    uint32 index = 0;
    // 그림자 묶음 번호(ShadowFrame::groups — 53.3절, 0 = 화면 view들)와 머티리얼 문맥·지형 LOD를
    // 주는 view 번호(cascade·VoxelSun은 그 view, 나머지는 묶음의 첫 view)다.
    uint32 group = 0;
    uint32 contextView = 0;
    // Object의 시전 인스턴스 행과 자기 전용(그 물체만 받는다) 여부다.
    uint32 casterRow = NoShadowCasterRow;
    bool selfShadowOnly = false;
    // 이 view에 그리는 물체다(30.6.6절 RS7e2c). Object에서 Baked면 그 물체가 받는 정적
    // 그림자(preshadow)라 그 물체가 아니라 구운 물체들을 그린다.
    ShadowCasterSet casters = ShadowCasterSet::All;
    // 그린 물체도 이 그림자를 받는가다. 받지 않으면 자기 그림자 얼룩이 없어 물체별 그림자(Object)의
    // 깊이 bias와 전이 폭이 0이다.
    bool castersReceive = true;
    UnbuiltCasterRule unbuiltCasters = UnbuiltCasterRule::Draw;
    // 구운 그림자 mask를 읽는 view만 쓰는가다. Cascade면 그 view가 mask를 읽는가다.
    bool forMaskedViews = false;
    // world 공간 투영 원점과 광원 기저(axisZ = 빛이 나아가는 방향)다.
    Vec3d origin;
    Vec3d axisX{1.0, 0.0, 0.0};
    Vec3d axisY{0.0, 1.0, 0.0};
    Vec3d axisZ{0.0, 0.0, 1.0};
    // directional: 반폭 R과 깊이 범위 [−depthRange, depthRange](원점 기준 axisZ). local:
    // cot(반화각), near·far(cm).
    double halfWidth = 1.0;
    double depthRange = ShadowMinDepthRange;
    double cotHalfFov = 1.0;
    double nearZ = 1.0;
    double farZ = 1.0;
    // 안쪽 해상도(투영이 덮는 texel)와 타일 한 변(+ 2·border)이다.
    uint32 innerResolution = 0;
    uint32 tileResolution = 0;
    // 깊이 bias(정규화 깊이), slope bias, slope 상한, 해상도 fade alpha(26.3절)다.
    float depthBias = 0.0f;
    float slopeBias = 0.0f;
    float maxSlopeBias = 1.0f;
    float fadeAlpha = 1.0f;
    // cascade 분할(view 깊이)이다. VoxelSun은 center·radius만 쓴다(창 외접구 — snap 전 중심).
    CsmCascade cascade;
    // 그림자를 받는 곳을 광원 쪽으로 늘린 볼록 영역이다(normal은 안쪽, world). 이 밖의 물체는
    // 타일 안에 있어도 화면에 그림자를 드리우지 못한다. 0개면 타일 전체가 받는다
    // (SetCascadeReceiverPlanes).
    Plane<double> receiverPlanes[MaxShadowReceiverPlanes];
    uint32 receiverPlaneCount = 0;
    // atlas 타일 왼쪽 위(texel)와 배치 여부다.
    uint32 atlasX = 0;
    uint32 atlasY = 0;
    bool placed = false;
};

// 정적 그림자 시전 물체 하나다(43.5c절 BW3a). 메시는 행과 그 행의 RenderScene::ShapeFrame·
// MaterialRevision, 지형은 TerrainShadowCasterRowBit을 켠 행과 TerrainShadowShapeFrame·그리는
// 머티리얼의 shadowRevision이다. 그림자 캐시가 만들 때의 목록을 저장하고 다음 프레임 목록과 정확히
// 비교한다. 카메라가 LOD를 고르는 인스턴스 묶음은 고른 결과의 해시(InstanceGroupLods::hash,
// 55.6절)도 갖는다. Polyte로 그린 물체는 그 메시의 page
// 번호(PolytePageStreaming::RevisionOf)도 가지며, 보통 메시와 지형은 0이다(Docs/Design/Polyte
// 5.8.2절).
struct ShadowStaticCaster {
    uint32 row = 0;
    uint64 shapeFrame = 0;
    uint64 materialRevision = 0;
    uint64 polyteRevision = 0;
    uint64 instanceLodHash = 0;
    bool operator==(const ShadowStaticCaster&) const noexcept = default;
};

// 그림자 view 하나의 캐시 방식이다(43.5c절 BW3a — UE EShadowDepthCacheMode).
enum class ShadowCacheMode : uint8 {
    // 캐시 없이 범위 전체를 atlas에 그린다(캐시 끔, 예산 초과, CSM 단 투영 비호환 — UE
    // SDCM_Uncached).
    Uncached,
    // 정적 몫을 캐시 텍스처에 새로 그리고 atlas 타일로 복사한 뒤 움직임 몫을 그린다(UE
    // SDCM_StaticPrimitivesOnly 다음 SDCM_MovablePrimitivesOnly).
    Refresh,
    // 캐시를 atlas 타일로 복사하고 움직임 몫만 그린다(UE SDCM_MovablePrimitivesOnly).
    Reuse
};

// 캐시 방식 판정 입력이다(ChooseShadowCacheMode).
struct ShadowCacheQuery {
    // 그 종류의 캐시 설정(local은 cacheWholeScene, cascade는 csmCaching)이 켜졌는가다.
    bool enabled = false;
    // 이 키(종류, 광원 행, view, 단·면)의 항목이 있는가, 그 투영이 이번 투영과 호환인가
    // (ShadowCacheProjectionCompatible)·완전히 같은가, 정적 시전 서명이 같은가, 캐시 텍스처가
    // Ready인가다.
    bool entryExists = false;
    bool projectionCompatible = false;
    bool projectionSame = false;
    bool castersSame = false;
    bool textureReady = false;
    // 항목의 정적 pass가 서명의 caster를 모두 그렸는가다(45.2.10절 TNR1b3b2 —
    // ShadowCacheEntry::complete, 지형 heightmap Pending 등으로 덜 그렸으면 거짓). 거짓이면
    // 재사용하지 않는다.
    bool entryComplete = false;
    // 이 view의 캐시 텍스처를 (새로) 두어도 예산 안인가다.
    bool withinBudget = false;
};

// 캐시 방식을 정한다(UE
// ComputeWholeSceneShadowCacheModes·ComputeViewDependentWholeSceneShadowCacheModes). 끔이면
// Uncached, 항목이 있는데 투영이 호환이 아니면 Uncached(호출자가 항목을 무효화해 다음 프레임에
// Refresh), 항목이 있고 서명 둘이 같고 텍스처가 Ready이고 항목이 완전하면 Reuse, 아니면 예산 안이면
// Refresh(항목을 만들거나 다시 그림), 넘으면 Uncached다.
ROCKS_RENDERER_API ShadowCacheMode ChooseShadowCacheMode(const ShadowCacheQuery& query) noexcept;

// 두 그림자 view가 같은 캐시 항목을 쓰는가다(종류, 광원 행, view, 단·면, 그리는 물체).
ROCKS_RENDERER_API bool SameShadowCacheKey(const ShadowViewSetup& a,
                                           const ShadowViewSetup& b) noexcept;

// 두 그림자 view의 캐시 투영 서명이 같은가다(키·origin·축 셋·cotHalfFov·near·far·반폭·깊이
// 범위·안쪽·타일 해상도·깊이 bias 셋 — 저장 깊이를 정하는 값). 광원 이동·회전·반경, 해상도 변경,
// CSM 단의 카메라 이동은 다르다.
ROCKS_RENDERER_API bool SameShadowCacheProjection(const ShadowViewSetup& a,
                                                  const ShadowViewSetup& b) noexcept;

// 캐시 항목의 투영(cached)이 이번 투영(current)과 호환인가다(43.5d절 BW3b). CSM 단은 키·축 셋·
// 반폭이 같아야 한다(UE WorldToLight·WAxis·SubjectBounds.SphereRadius — 광원 방향·단 반경 변경은
// 비호환). local view는 언제나 호환이다(투영이 바뀌면 같은 프레임에 Refresh — 43.5c절).
ROCKS_RENDERER_API bool ShadowCacheProjectionCompatible(const ShadowViewSetup& cached,
                                                        const ShadowViewSetup& current) noexcept;

// 이 시간(초 — view 0 realTime) 동안 쓰지 않은 캐시 항목을 버린다(UE CSMSceneExtension 2초 LRU).
inline constexpr double ShadowCacheUnusedSeconds = 2.0;

// CSM 분할 거리다(UE GetSplitDistance — 누적 등비 가중): near + A(index)·(distance − near).
ROCKS_RENDERER_API double CsmSplitDistance(double nearPlane, double distance, double exponent,
                                           uint32 cascadeCount, uint32 index) noexcept;

// view·directional 광원의 CSM 단을 out에 채우고 수를 돌려준다(원근 view만 — 직교면 0). 단 수 =
// min(light.dynamicShadowCascades, settings.csmMaxCascades, MaxShadowCascades), 거리 =
// dynamicShadowDistance × clamp(distanceScale, 0, 2), 마지막 단이 아니면 far를 전환 폭만큼 늘리고
// 마지막 단은 fadePlane을 당긴다(UE GetShadowSplitBounds). 구는 UE
// GetShadowSplitBoundsDepthRange다. 광원이 castShadowsOnClouds나 castShadowsOnAtmosphere이고
// settings.atmosphereSampleLightShadowmap이면 마지막 단의 구는 첫 단 near(view near)부터 잡는다
// (UE DirectionalLightComponent.cpp:996–1008 — 44.5d절 VC4b2, split·fade 값은 그대로).
ROCKS_RENDERER_API uint32 ComputeCsmCascades(const RenderView& view, const RenderLightDesc& light,
                                             const ShadowSettings& settings,
                                             CsmCascade (&out)[MaxShadowCascades]) noexcept;

// directional 그림자 거리 fade의 MAD 값이다(UE GetDirectionalLightDistanceFadeParameters —
// 44.5d절 VC4b2): fade = saturate(view 깊이 × scale + offset)이다.
struct ShadowDistanceFade {
    double scale = 0.0;
    double offset = 0.0;
};

// farDistance에서 다 사라지고 그 앞 farDistance × fadeoutFraction부터 옅어지는 fade다.
ROCKS_RENDERER_API ShadowDistanceFade MakeShadowDistanceFade(double farDistance,
                                                             double fadeoutFraction) noexcept;

// far = dynamicShadowDistance × clamp(distanceScale, 0, 2)(settings.csmMaxCascades가 0이면 0 —
// UE GetCSMMaxDistance, Rocks에는 far cascade가 없다), near = far − far ×
// shadowDistanceFadeoutFraction, scale = 1 ÷ max(far − near, 1e-4), offset = −near × scale이다.
ROCKS_RENDERER_API ShadowDistanceFade
ComputeShadowDistanceFade(const RenderLightDesc& light, const ShadowSettings& settings) noexcept;

// CSM 단의 그림자 view다(해상도 csmResolution − 2·border, subject 깊이 ±max(R, 5000), 4 texel snap,
// bias UE 식). light.direction은 광원 쪽(빛이 나아가는 방향의 반대)이다.
ROCKS_RENDERER_API ShadowViewSetup MakeCascadeShadow(const RenderLightDesc& light, uint32 lightRow,
                                                     uint32 viewIndex, uint32 cascadeIndex,
                                                     const CsmCascade& cascade,
                                                     const ShadowSettings& settings) noexcept;

// cascade의 receiverPlanes를 cascade.corners와 광원 축으로 채운다(UE ComputeShadowCullingVolume).
// 단의 타일은 경계 구를 덮는 정사각형이라 카메라가 보지 않는 곳이 넓다. 거기에만 그림자를 드리우는
// 물체를 그리지 않게 한다. ComputeCsmCascades가 준 단으로 만든 view에 부른다.
ROCKS_RENDERER_API void SetCascadeReceiverPlanes(ShadowViewSetup& setup) noexcept;

// voxel 전용 태양 그림자 view다(Renderer 36.6e절 BW5e — VoxelSun). camera의 clipmap 단계 level 창
// (VoxelPageOf(camera) − P/2 페이지부터 P 페이지)의 외접구를 덮는 직교 투영이다: 반폭 R = 창 한 변
// × √3 ÷ 2, 깊이 ±max(R, ShadowMinDepthRange)(광원 쪽 caster는 cascade처럼 깊이 0으로 눌린다),
// 타일 = 2R ÷ voxel × VoxelSunTexelsPerVoxel + 2·border를 2의 거듭제곱으로 올린 값(안쪽 = 타일 −
// 2·border), 광원 공간 x·y는 texel 한 변으로 snap, 저장 깊이 bias 0이다. 창은 카메라 위치로만
// 정해져 view 방향과 무관하다.
ROCKS_RENDERER_API ShadowViewSetup MakeVoxelSunShadow(const RenderLightDesc& light, uint32 lightRow,
                                                      uint32 viewIndex, uint32 level,
                                                      const VoxelConeTracingSettings& voxels,
                                                      const Vec3d& camera) noexcept;

// 배치된 VoxelSun view의 주입 자료다(36.6e절 BW5e): cameraLocation 기준 translated world → 안쪽
// clip 행렬(타일 clip x·y를 tile ÷ inner 배), 안쪽 영역 왼쪽 위 texel, 안쪽 해상도, texel 한 변.
// 배치되지 않았으면 resolution 0이다. CPU 참조는 cameraLocation 0(world)으로 부른다.
ROCKS_RENDERER_API VoxelSunLevel MakeVoxelSunLevel(const ShadowViewSetup& setup,
                                                   const Vec3d& cameraLocation) noexcept;

// 해상도에 따라 정해지는 값(bias·slope bias, CSM은 4 texel snap 원점, VoxelSun은 1 texel snap
// 원점)을 innerResolution으로 다시 계산한다. Make*가 부르고, atlas 강등 뒤에 렌더러가 다시
// 부른다(26.4절).
ROCKS_RENDERER_API void ApplyShadowResolution(const RenderLightDesc& light,
                                              const ShadowSettings& settings,
                                              ShadowViewSetup& setup) noexcept;

// 구의 화면 반지름(픽셀)을 구할 때 (반지름 ÷ 카메라까지의 거리)에 곱하는 값이다(UE ScreenScale).
// 직교 화면은 폭을 보지 않고 시야각 90°인 화면처럼 잰다. 그림자의 해상도와 fade를 정할 때만 쓴다.
ROCKS_RENDERER_API double ShadowScreenScale(const RenderView& view) noexcept;

// local 광원의 view 화면 반지름(픽셀)이다(UE GetEffectiveScreenRadius — spot은 원뿔 끝 내접 구,
// point는 반경 구).
ROCKS_RENDERER_API double LocalLightScreenRadius(const RenderView& view,
                                                 const RenderLightDesc& light) noexcept;

// 미보정 해상도(화면 반지름 × texel 비율)에서 안쪽 해상도와 fade alpha를 낸다(UE
// ClampShadowResolution·CalculateShadowFadeAlpha, 2의 거듭제곱으로 내린 뒤 − 2·border). fade
// alpha가 ShadowMinFadeAlpha보다 작으면 안쪽 해상도 0(그림자 없음)이다.
struct LocalShadowResolution {
    uint32 innerResolution = 0;
    float fadeAlpha = 0.0f;
};

ROCKS_RENDERER_API LocalShadowResolution ComputeLocalShadowResolution(
    double unclampedResolution, float resolutionScale, const ShadowSettings& settings) noexcept;

// directional 물체별 그림자의 해상도와 fade alpha다(53.3절 — UE CreatePerObjectProjectedShadow).
// screenRadius는 view들 가운데 가장 큰 화면 반지름(픽셀)이다. 원하는 해상도 d(배율·상한·하한)에서
// 안쪽 = min(2^(⌈log2 d⌉ − 1), 상한)이다. fade alpha가 ShadowMinFadeAlpha보다 작으면 안쪽 0이다.
ROCKS_RENDERER_API LocalShadowResolution ComputeObjectShadowResolution(
    double screenRadius, float resolutionScale, const ShadowSettings& settings) noexcept;

// 물체가 받는 정적 그림자(preshadow — 30.6.6절 RS7e2c)의 해상도와 fade alpha다. d에
// objectPreshadowResolutionFactor를 곱하고, 사라지는 기준은 objectPreshadowFadeResolution과
// objectPreshadowMinResolution이다. 그래서 자기 그림자가 사라진 작은 물체도 정적 그림자를 받는다.
ROCKS_RENDERER_API LocalShadowResolution ComputePreshadowResolution(
    double screenRadius, float resolutionScale, const ShadowSettings& settings) noexcept;

// 물체가 view에서 CSM이 다 그리는 거리 밖에 있어 정적 그림자를 따로 받아야 하는가다(30.6.6절
// RS7e2c — UE ShadowSetup.cpp의 preshadow 조건). fade는 그 view의 ComputeShadowDistanceFade이고,
// 그 view에 cascade가 없으면 기본값(거리 0)이라 늘 참이다.
ROCKS_RENDERER_API bool NeedsPreshadow(const RenderView& view, const ShadowDistanceFade& fade,
                                       const Vec3d& center, double radius) noexcept;

// directional 물체별 그림자 view다(53.3절). 물체의 world bounds 구(center, radius)를 덮는 정사각
// 직교 투영이고 깊이는 [−radius, radius]다(radius는 1 cm 이상으로 올린다). index는 묶음 안 물체
// 번호, casterRow는 장면 인스턴스 행이다.
ROCKS_RENDERER_API ShadowViewSetup MakeObjectShadow(const RenderLightDesc& light, uint32 lightRow,
                                                    uint32 index, uint32 casterRow,
                                                    const Vec3d& center, double radius,
                                                    const LocalShadowResolution& resolution,
                                                    bool selfShadowOnly,
                                                    const ShadowSettings& settings) noexcept;

// 구운 물체들이 이동 물체 하나(receiverRow)에 드리우는 그림자 view다(30.6.6절). 투영은
// MakeObjectShadow와 같다. castersReceive는 구운 물체의 화소도 이 그림자를 받는가다. 거짓이면 깊이
// bias와 전이 폭이 없고(UE UpdateShaderDepthBias·ComputeTransitionSize의 preshadow 갈래), 참이면
// 얼룩을 막으려고 자기 그림자와 같은 값을 쓴다.
ROCKS_RENDERER_API ShadowViewSetup MakePreshadow(const RenderLightDesc& light, uint32 lightRow,
                                                 uint32 index, uint32 receiverRow,
                                                 const Vec3d& center, double radius,
                                                 const LocalShadowResolution& resolution,
                                                 bool castersReceive,
                                                 const ShadowSettings& settings) noexcept;

// 물체별 그림자의 받는 쪽 거리 fade다(UE PerObjectShadowFadeStart·InvPerObjectShadowFadeLength):
// 가시도 = lerp(그림자, 1, saturate((d − start) × inverseLength)), d는 정규화 깊이(1 = 물체 뒤끝,
// 넘을 수 있다)다.
struct ObjectShadowFade {
    double start = 0.0;
    double inverseLength = 0.0;
};

// 물체별 그림자를 받는 거리다(cm — 물체의 앞끝에서 잰다, UE GetMaxDistanceToCastInLightW).
ROCKS_RENDERER_API double ObjectShadowCastDistance(double radius,
                                                   const ShadowSettings& settings) noexcept;

ROCKS_RENDERER_API ObjectShadowFade
ComputeObjectShadowFade(double radius, const ShadowSettings& settings) noexcept;

// PCF 필터 번호(0 가까운 texel, 1 bilinear, 2 3×3, 3 5×5)다(53.3절 — UE ManualPCF 품질). Object는
// 안쪽 해상도가 512보다 작을 때마다 한 등급 내린다(하한 3×3, 품질 2 이하는 그대로).
ROCKS_RENDERER_API uint32 ShadowFilterOf(const ShadowViewSetup& setup,
                                         const ShadowSettings& settings) noexcept;

// spot 광원의 그림자 view다(원뿔 경계 구로 near·far — UE SpotLightSceneProxy).
ROCKS_RENDERER_API ShadowViewSetup MakeSpotShadow(const RenderLightDesc& light, uint32 lightRow,
                                                  uint32 innerResolution, float fadeAlpha,
                                                  const ShadowSettings& settings) noexcept;

// point 광원 면 face(0–5)의 그림자 view다(90°, near 1·far 반경).
ROCKS_RENDERER_API ShadowViewSetup MakePointFaceShadow(const RenderLightDesc& light,
                                                       uint32 lightRow, uint32 face,
                                                       uint32 innerResolution, float fadeAlpha,
                                                       const ShadowSettings& settings) noexcept;

// world 점 p를 그림자 clip으로 보낸다(규약은 헤더 주석, 행 벡터 — translated 계산은 원점 차이만
// 뺀다). 시험·CPU 참조용이고 셰이더는 같은 식의 행렬을 쓴다.
ROCKS_RENDERER_API Vector4<double> ShadowClipOf(const ShadowViewSetup& setup,
                                                const Vec3d& worldPoint) noexcept;

// 그림자 view의 world → clip 행렬을 camera 원점 기준 translated world로 낸다(행 벡터 clip = p·M).
ROCKS_RENDERER_API Mat4d TranslatedWorldToShadowClip(const ShadowViewSetup& setup,
                                                     const Vec3d& cameraLocation) noexcept;

// 저장할 선형 깊이다(directional clip z, local (w − n)/(f − n)).
ROCKS_RENDERER_API double ShadowLinearDepth(const ShadowViewSetup& setup,
                                            const Vector4<double>& clip) noexcept;

// world bounds 구(center, radius)가 그림자 view의 caster 볼륨과 겹치는가(보수 판정 — 26.5절):
// cascade는 광원 쪽으로 무한히 늘린 각기둥(receiverPlanes가 있으면 그 안만), spot·point 면은
// border까지 넓힌 frustum.
ROCKS_RENDERER_API bool ShadowCasterOverlaps(const ShadowViewSetup& setup, const Vec3d& center,
                                             double radius) noexcept;

// 그림자 view 데이터의 view당 float4 수다(26.7절): 0–3 translated world → 타일 clip 행렬 행, 4
// atlas uv 사상 (u 배율, u offset, v 배율, v offset — uv = clip.xy/w·배율 + offset), 5 표본 uv
// clamp 사각형 (안쪽 영역 — u min, v min, u max, v max), 6 (directional 1 + d·local −d — d = 3 −
// 필터 번호(ShadowFilterOf), near, 1/(far −
// near), 전이 배율 1/TransitionSize — 배치되지 않으면 0), 7 단 분할 (splitNear, splitFar,
// fadePlane, fadeLength — cascade만, 배치되지 않아도 채운다 — 배치된 local view는 (1/안쪽 해상도 —
// point 투과 표본 반경, Renderer 32.7절, point 면이면 수신 쪽 depth bias·slope bias(장치 깊이
// 단위)· point 표지 1, spot은 0 셋 — 32.7.6절), 배치된 Object는 (fade 시작, 1/fade 길이, 자기 전용
// 1·preshadow 2·아니면 0, fade alpha — 53.3·30.6.6절)), 8 (atlas 한 변, 역수, Deferred 수신자 bias
// lerp 하한 z, 저장 깊이 bias w — point 면은 저장 깊이에 bias가 없어 SSS 수신 깊이에만 쓴다).
inline constexpr uint32 ShadowViewFloat4Count = 9;

// Deferred 수신자 bias의 lerp 하한(UE GetShaderReceiverDepthBias — 1 − clamp(bias, 0,
// 1), 26.7절)이다. directional은 csmReceiverBias, spot은 spotReceiverBias, point 면은 그 그림자
// view의 slope bias다.
ROCKS_RENDERER_API float ShadowReceiverDepthBias(const ShadowViewSetup& setup,
                                                 const ShadowSettings& settings) noexcept;

// UE ComputeTransitionSize의 역수(26.7절 — PCF 부드러운 전이 배율)다. CSM은 CSMDepthBias/(2·깊이
// 범위) × world texel × userBias, local은 (1/transitionScale) × 2 × userBias이고 최소 1e-5다.
ROCKS_RENDERER_API double ShadowTransitionScale(const ShadowViewSetup& setup,
                                                const RenderLightDesc& light,
                                                const ShadowSettings& settings) noexcept;

// 그림자 view 하나의 GPU 데이터(ShadowViewFloat4Count개)를 view 카메라 기준으로 묶는다. atlasSize는
// atlas 한 변이다(placed가 아니면 단 분할 칸만 채우고 나머지는 0 — 전이 배율 0은 가시도 1).
ROCKS_RENDERER_API void PackShadowViewData(const ShadowViewSetup& setup,
                                           const RenderLightDesc& light,
                                           const ShadowSettings& settings,
                                           const Vec3d& cameraLocation, uint32 atlasSize,
                                           shader::ShaderFloat4* out) noexcept;

// atlas 배치 결과다(26.4절).
struct ShadowAtlasStats {
    uint32 size = 0;
    uint32 demoted = 0;
    uint32 dropped = 0;
};

// views를 우선순위 순(목록 순서)으로 atlas에 놓는다: 줄 단위 선반, 큰 타일부터(같으면 목록 순서),
// atlas 한 변 = 요청 넓이를 담는 2의 거듭제곱(최소 ShadowAtlasMinSize, 상한 maxSize). 자리가 없으면
// 뒤(낮은 우선) 그림자부터 해상도를 반씩 내리고(최소 minResolution), 그래도 없으면 placed =
// false다. point 면은 같은 lightRow·PointFace끼리 함께 강등·생략한다. 결과는 결정적이다.
// 통계 demoted는 내린 그림자 수(생략된 것 제외), dropped는 생략 수(point 면 묶음은 하나)다. 내린
// 그림자의 bias·snap은 호출자가 ApplyShadowResolution으로 다시 계산한다.
ROCKS_RENDERER_API Result<ShadowAtlasStats> PackShadowAtlas(Allocator& allocator,
                                                            Span<ShadowViewSetup> views,
                                                            uint32 maxSize,
                                                            uint32 minResolution) noexcept;

} // namespace rocks::render
