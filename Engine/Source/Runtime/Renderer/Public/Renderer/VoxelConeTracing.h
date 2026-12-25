#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderLightDesc.h>

// VoxelConeTracing(SVOTI 형태 동적 GI)의 설정과 sparse brick
// clipmap이다(Docs/Design/Renderer 36.2절 VC1 — CRYENGINE SVOTI의 16³ brick·거리 LOD·프레임당 brick
// 갱신 예산을 카메라 중심 clipmap 단계로 옮긴다). 단계 k의 voxel 크기는 최소 voxel × 2^k, 페이지는
// brick 하나(16³ voxel)이고 단계마다 P³ 페이지가 카메라를 둘러싼다. 장면 물체 경계와 겹친 페이지만
// brick을 받는다(sparse). 카메라가 움직이면 페이지 단위로 scroll해 새로 들어온 페이지만 다시
// voxel화한다.
//
// 사용 예(렌더러 프레임마다):
//   clipmap.Update(cameraLocation, occupiedBounds);      // scroll·점유·dirty
//   clipmap.MarkDirty(changedMin, changedMax);           // 인스턴스 변경 영역
//   clipmap.TakeUpdates(settings.brickUpdatesPerFrame, updates);  // 이번 프레임에 voxel화할 페이지
namespace rocks::render {

// brick 한 변의 voxel 수(CE VOX_BRICK_TEXRES 16)다.
inline constexpr uint32 VoxelBrickSize = 16;
// clipmap 단계 수 상한(ValidateVoxelConeTracingSettings)이다.
inline constexpr uint32 VoxelMaxLevels = 8;

// 설정이다(CVar render.voxel_gi.* — 단위 cm, 기본은 CE 기본을 Rocks 단위로 옮긴 값, 36.2절).
struct VoxelConeTracingSettings {
    // 0 = AO + 하늘 차폐, 1 = 확산 GI, 2 = 확산 + 반사(CE IntegrationMode — 권장 0).
    uint32 integrationMode = 0;
    uint32 bounces = 1;
    float coneMaxLength = 1200.0f;
    // 단계 0 voxel 크기(CE MinNodeSize 8 m ÷ 16)다.
    float minVoxelSize = 50.0f;
    uint32 levels = 4;
    uint32 pagesPerAxis = 8;
    // brick atlas 한 변(texel — 128·256, CE e_svoVoxelPoolResolution)이다.
    uint32 brickPoolResolution = 128;
    uint32 brickUpdatesPerFrame = 8;
    float injectionMultiplier = 1.0f;
    float emissiveMultiplier = 4.0f;
    float skyColorMultiplier = 1.0f;
    float specularAmplifier = 1.0f;
    float diffuseBias = 0.05f;
    float ssaoAmount = 0.7f;
    // 반투명 GI 볼륨(36.4e절 VC7a — 모드 ≥ 1, UE r.Lumen.TranslucencyVolume.Enable)이다.
    bool translucencyVolume = true;
    // 회전 kernel·시간 필터(36.4e절 VC7b — CE e_svoTI_TemporalFilteringBase)다. 끄면 고리 방위를
    // 돌리지 않고 history를 쓰지 않는다.
    bool temporalFilter = true;
    // 시간 분할 재조명의 프레임당 brick 수다(36.6b절 BW5b — 0이면 바뀐 단계 전체를 그 프레임에
    // 다시 주입한다).
    uint32 relightBudget = 0;
    // 위 단계의 6방향 radiance·opacity(36.6d절 BW5d — 축소 영역)를 cone 추적이 쓰는가다.
    bool directional = false;
    // 장면 그림자 directional의 주입 가시성을 voxel 전용 태양 그림자 맵(36.6e절 BW5e — 단계마다
    // 직교 VoxelSun 그림자 view)으로 보는가다. 끄면 voxel 광선이다.
    bool sunShadowMap = false;
};

// 설정이 쓸 수 있는가다(단계 1–8, 페이지 2–32 짝수, pool 128·256, 크기·길이 양수 유한, 모드 0–2,
// bounce 0–3). 오류 문구(영어) 또는 nullptr.
ROCKS_RENDERER_API const char*
ValidateVoxelConeTracingSettings(const VoxelConeTracingSettings& settings) noexcept;

// brick atlas의 brick 수((pool / 16)³)와 단계 voxel·페이지 크기(cm)다.
ROCKS_RENDERER_API uint32 VoxelBrickCapacity(const VoxelConeTracingSettings& settings) noexcept;
// 동적 층의 첫 brick(정적 층 brick 수 — 수 − 수 ÷ VoxelDynamicBrickDivisor, 36.6c절 BW5c)이다.
ROCKS_RENDERER_API uint32 VoxelDynamicFirstBrick(const VoxelConeTracingSettings& settings) noexcept;
ROCKS_RENDERER_API double VoxelSizeOfLevel(const VoxelConeTracingSettings& settings,
                                           uint32 level) noexcept;
ROCKS_RENDERER_API double VoxelPageSizeOfLevel(const VoxelConeTracingSettings& settings,
                                               uint32 level) noexcept;

// world 위치가 든 단계 페이지 좌표(floor(위치 ÷ 페이지 크기))다.
ROCKS_RENDERER_API IntVec3 VoxelPageOf(const VoxelConeTracingSettings& settings, uint32 level,
                                       const Vec3d& position) noexcept;

// 카메라가 position일 때 단계 창(카메라 페이지를 둘러싼 P³ 페이지)의 최소 페이지 좌표(world)다.
ROCKS_RENDERER_API IntVec3 VoxelWindowOriginAt(const VoxelConeTracingSettings& settings,
                                               uint32 level, const Vec3d& position) noexcept;

// 모든 단계의 비트다(MarkDirty의 levels — 단계 k가 비트 k).
inline constexpr uint32 VoxelAllLevels = (1u << VoxelMaxLevels) - 1u;

// 점유 경계(world 축 정렬 상자)다.
struct VoxelBounds {
    Vec3d min;
    Vec3d max;
};

// 경계를 포함한 상자 겹침이다(닿은 삼각형도 그 페이지의 경계 voxel에 든다).
constexpr bool OverlapsVoxelBounds(const VoxelBounds& a, const VoxelBounds& b) noexcept {
    return a.min.x <= b.max.x && b.min.x <= a.max.x && a.min.y <= b.max.y && b.min.y <= a.max.y &&
           a.min.z <= b.max.z && b.min.z <= a.max.z;
}

// 이번 프레임에 voxel화할 페이지다(단계, world 페이지 좌표, atlas brick 번호).
struct VoxelPageUpdate {
    uint32 level = 0;
    IntVec3 page;
    uint32 brick = 0;
};

// 없는 brick 표지다.
inline constexpr uint32 VoxelNoBrick = 0xFFFF'FFFFu;

// 정적·동적 층 페이지 표 칸이다(36.6c절 BW5c — 형식 R32Uint 그대로): VoxelNoBrick이면 두 층 모두
// 없고, 그 밖은 하위 16비트가 정적 brick(0xFFFF는 없음), 상위 16비트가 동적 brick + 1(0은
// 없음)이다. 동적 층이 없는 칸은 정적 brick 값 그대로다. 동적 층은 brick pool의 마지막 1/4을 쓴다.
inline constexpr uint32 VoxelLayerNoBrick = 0xFFFFu;
inline constexpr uint32 VoxelLayerShift = 16;
inline constexpr uint32 VoxelDynamicBrickDivisor = 4;

constexpr uint32 VoxelPageTableEntry(uint32 staticBrick, uint32 dynamicBrick) noexcept {
    if (staticBrick == VoxelNoBrick && dynamicBrick == VoxelNoBrick) {
        return VoxelNoBrick;
    }

    const uint32 low = staticBrick == VoxelNoBrick ? VoxelLayerNoBrick : staticBrick;
    const uint32 high = dynamicBrick == VoxelNoBrick ? 0u : dynamicBrick + 1u;
    return low | (high << VoxelLayerShift);
}

constexpr uint32 VoxelStaticBrickOf(uint32 entry) noexcept {
    const uint32 low = entry & VoxelLayerNoBrick;
    return entry == VoxelNoBrick || low == VoxelLayerNoBrick ? VoxelNoBrick : low;
}

constexpr uint32 VoxelDynamicBrickOf(uint32 entry) noexcept {
    const uint32 high = entry >> VoxelLayerShift;
    return entry == VoxelNoBrick || high == 0u ? VoxelNoBrick : high - 1u;
}

// 삼각형 × 상자 분리축 판정(셰이더 VoxelTriangleOverlapsBox — Akenine-Möller 13축, 닿음은
// 겹침)이다. ambiguous는 어떤 축의 간격이 margin × (1 + 그 축 상자 반지름) 안이라 GPU float와 갈릴
// 수 있다는 표지다.
struct VoxelOverlap {
    bool overlaps = false;
    bool ambiguous = false;
};

ROCKS_RENDERER_API VoxelOverlap VoxelTriangleOverlapsBox(const Vec3d& a, const Vec3d& b,
                                                         const Vec3d& c, const Vec3d& center,
                                                         double half, double margin) noexcept;

// brick 하나의 CPU 참조 voxel화다(셰이더 VoxelizeOpacityCompute와 같은 규칙): triangles는 brick
// voxel 좌표의 꼭짓점 셋씩, opacity·ambiguous는 16³(x 먼저 — index = (z × 16 + y) × 16 + x)이다.
// 겹친 voxel은 opacity 1, 판정이 경계에 걸린 voxel은 ambiguous 1이다. 오류: 크기가 맞지 않으면
// false.
ROCKS_RENDERER_API bool ComputeVoxelizeReference(Span<const Vec3d> triangles, double margin,
                                                 Span<uint8> opacity,
                                                 Span<uint8> ambiguous) noexcept;

// local 위치 → brick voxel 좌표 변환의 세 행이다(voxel_i = dot(rows[i], (p, 1)) — 셰이더
// VoxelizePass.localToVoxel0–2).
struct VoxelLocalToVoxel {
    Vec4d rows[3];
};

// localToWorld로 local 점을 단계 level의 world 페이지 page brick voxel 좌표(페이지 최소 모서리가
// 원점, voxel 크기 단위 — brick 안은 [0, 16)³)로 옮기는 행렬이다(36.5절 VC2b). double로 만들고
// GPU는 float로 반올림한다(페이지 기준이라 큰 world 좌표에서도 값이 작다).
ROCKS_RENDERER_API VoxelLocalToVoxel
ComputeVoxelLocalToVoxel(const VoxelConeTracingSettings& settings, uint32 level,
                         const IntVec3& page, const Mat4d& localToWorld) noexcept;

// brick 번호의 atlas 원점 texel이다(한 변 pool ÷ 16 brick — x 먼저, 그다음 y, z).
ROCKS_RENDERER_API IntVec3 VoxelBrickOrigin(const VoxelConeTracingSettings& settings,
                                            uint32 brick) noexcept;

// atlas·clipmap 배치(최소 voxel·단계·페이지·pool)가 같은가다. 다르면 렌더러가 atlas와 clipmap을
// 다시 만든다(다른 설정 — 예산·배율은 배치가 아니다).
ROCKS_RENDERER_API bool SameVoxelClipmapLayout(const VoxelConeTracingSettings& a,
                                               const VoxelConeTracingSettings& b) noexcept;

// 재질 voxel화의 축 수(X·Y·Z — slice 대상에서 갱신 하나가 축마다 타일 한 행을 쓴다, 36.4b절
// VC4a)다. 축마다 slice는 brick 한 변(VoxelBrickSize)개다.
inline constexpr uint32 VoxelMaterialAxisCount = 3;

// 재질 voxel화 slice의 translated world → clip 행렬(행 벡터 p·M — 36.4b절 VC4a)이다. translated
// world 원점은 translatedOrigin(world — view 0 카메라)이고, 단계 level·world 페이지 page의 brick을
// 축 axis(0 X·1 Y·2 Z) 방향 slice slice(0–15)로 자른다. 면 좌표 (u, v)는 축 X: (y, z), Y: (z, x),
// Z: (x, y)이고 clip x = u / 8 − 1, clip y = 1 − v / 8(타일 픽셀 행 = v), clip z = w − slice(slice
// 두께가 [0, 1])다.
ROCKS_RENDERER_API Mat4d VoxelSliceTranslatedWorldToClip(const VoxelConeTracingSettings& settings,
                                                         uint32 level, const IntVec3& page,
                                                         uint32 axis, uint32 slice,
                                                         const Vec3d& translatedOrigin) noexcept;

// 모드 0 cone 추적 상수다(36.4a절 VC3 — GPU VoxelConeTrace.rsh와 같은 값). cone 여섯: 법선 하나와
// 법선에서 60° 기운 고리 다섯, 모두 aperture 60°(반각 tan 30°)다.
inline constexpr uint32 VoxelConeCount = 6;
inline constexpr double VoxelConeRingTiltDegrees = 60.0;
inline constexpr double VoxelConeHalfAngleTan = 0.57735026918962576;
// 가림 거리 감쇠 1/(1 + λt)의 λ(1/cm — C11)와 불투명으로 보고 멈추는 누적 α, 걸음 상한이다.
inline constexpr double VoxelConeDistanceFalloff = 1.0 / 200.0;
inline constexpr double VoxelConeOpaqueAlpha = 0.99;
inline constexpr uint32 VoxelConeMaxSteps = 64;

// cone 방향과 가중치다(중심 = 법선, 가중치 cos(기울기) — 중심 1, 고리 0.5). 접선 기저는 Duff 2017
// branchless ONB다. normal은 단위 벡터다.
// rotation은 고리 방위에 더하는 각(rad — 36.4e절 VC7b 회전 kernel, 0이면 돌리지 않는다)이다.
ROCKS_RENDERER_API void VoxelConeDirections(const Vec3d& normal,
                                            Vec3d (&directions)[VoxelConeCount],
                                            double (&weights)[VoxelConeCount],
                                            double rotation = 0.0) noexcept;

// 회전 kernel·시간 필터 상수(36.4e절 VC7b)다: golden angle(rad), history 섞기 가중(이번 값 몫 —
// CE 지수 평균), 재투영 device Z 상대 허용이다.
inline constexpr double VoxelTemporalGoldenAngle = 2.39996322972865332;
inline constexpr double VoxelTemporalBlend = 0.1;
inline constexpr double VoxelTemporalDepthTolerance = 0.05;

// history를 이어 쓴 프레임 수 frame의 회전각 frame × golden angle mod 2π다.
ROCKS_RENDERER_API double VoxelTemporalRotation(uint32 frame) noexcept;

// GPU와 같은 voxel 자료다(36.4a절): 페이지 표(VoxelClipmap::FillPageTable 순서), brick atlas
// RGBA8 byte(pool³ × 4, x 먼저 — r = opacity), 단계마다 창 최소 페이지(WindowOrigin)다.
struct VoxelOpacitySource {
    VoxelConeTracingSettings settings;
    Span<const uint32> pageTable;
    Span<const uint8> atlas;
    Span<const IntVec3> windowOrigins;
    // 방향 atlas float(36.6d절 BW5d — BuildVoxelDirectionalReference 배치, 비어 있으면 cone 추적이
    // 무방향 표본만 쓴다)다.
    Span<const float> directional{};
};

// 단계 level의 world 위치 opacity trilinear다(꼭짓점 여덟을 페이지 표 → brick → atlas로 읽는다 —
// brick 없는 페이지는 0). 위치가 반 voxel 줄인 창 밖이면 −1이다.
ROCKS_RENDERER_API double SampleVoxelOpacity(const VoxelOpacitySource& source, uint32 level,
                                             const Vec3d& position) noexcept;

// 6방향 radiance·opacity(36.6d절 BW5d — C11 9절)다. 단계 k(1 ≤ k < 단계 수)마다 단계 k − 1 창이
// 덮는 축소 영역(축마다 8P voxel, 원점 = 단계 k − 1 창 최소 페이지 × 8 — 단계 k voxel 번호)에 면
// 여섯
// (+X, −X, +Y, −Y, +Z, −Z — 그 방향으로 나아가는 cone이 보는 값)의 (rgb 미리 곱한 radiance, a
// opacity)를 둔다. 배치는 GPU VoxelDirectionalAtlas와 같다: 칸 = (((단계 − 1) × 6 + 면) × S + z) ×
// S² + y × S + x(S = 8P), 칸마다 float 넷.
inline constexpr uint32 VoxelDirectionalFaceCount = 6;
inline constexpr uint32 VoxelDirectionalVoxelsPerPage = 8;

// 축소 영역 한 변(voxel — 8P)과 방향 atlas 칸 수(S³ × 6 × (단계 수 − 1))다.
ROCKS_RENDERER_API uint32
VoxelDirectionalRegionSize(const VoxelConeTracingSettings& settings) noexcept;
ROCKS_RENDERER_API usize
VoxelDirectionalTexelCount(const VoxelConeTracingSettings& settings) noexcept;

// 단계 level(≥ 1)의 축소 영역 원점(단계 level voxel 번호 — 단계 level − 1 창 최소 페이지 × 8)이다.
ROCKS_RENDERER_API IntVec3 VoxelDirectionalRegionOrigin(Span<const IntVec3> windowOrigins,
                                                        uint32 level) noexcept;

// 방향 atlas 칸 번호다(위 배치).
ROCKS_RENDERER_API usize VoxelDirectionalIndex(const VoxelConeTracingSettings& settings,
                                               uint32 level, uint32 face,
                                               const IntVec3& voxel) noexcept;

// 방향 atlas의 CPU 참조를 만든다(축소 CS와 같은 식): 면마다 자식 2³을 그 축으로 앞→뒤 합성(c = c앞
// + (1 − a앞)·c뒤, a = a앞 + (1 − a앞)·a뒤)하고 수직 2 × 2 광선 넷을 평균한다. 자식이 아래 단계
// 축소 영역 안이면 그 단계의 같은 면 값, 아니면 무방향 texel(두 층 합 — 36.6c절)이다. 단계 1부터
// 차례다. radiance는 RGBA16Float atlas byte, out은 VoxelDirectionalTexelCount × 4 float다. 오류:
// out 크기가 다르면 false.
ROCKS_RENDERER_API bool BuildVoxelDirectionalReference(const VoxelOpacitySource& source,
                                                       Span<const uint8> radiance,
                                                       Span<float> out) noexcept;

// 단계 level(≥ 1)의 방향 표본이다: 위치가 축소 영역 안(연속 voxel 좌표가 축마다 [0, S − 1])이면
// 진행 방향 direction 부호 쪽 면 셋의 삼선형 값을 |성분| ÷ Σ|성분|로 섞은 opacity를 돌려주고
// color에 radiance를 쓴다. 영역 밖·자료 없음은 −1이다.
ROCKS_RENDERER_API double SampleVoxelDirectionalColor(const VoxelOpacitySource& source,
                                                      uint32 level, const Vec3d& position,
                                                      const Vec3d& direction,
                                                      Vec3d& color) noexcept;

// cone 하나의 가림(0–1, 거리 감쇠 합 — 36.4a절 걸음 규칙)이다. origin은 이미 법선 쪽으로 최소 voxel
// 하나 옮긴 시작점이다.
ROCKS_RENDERER_API double TraceVoxelCone(const VoxelOpacitySource& source, const Vec3d& origin,
                                         const Vec3d& direction) noexcept;

// opacity trilinear와 같은 꼭짓점의 radiance 가중 합(color — radiance는 RGBA16Float atlas byte,
// 비어 있으면 0)이다(36.4b절 VC4c).
ROCKS_RENDERER_API double SampleVoxelOpacityColor(const VoxelOpacitySource& source,
                                                  Span<const uint8> radiance, uint32 level,
                                                  const Vec3d& position, Vec3d& color) noexcept;

// cone 하나의 가림과 radiance 누적(L += (1 − a)·α'·C/α — 36.4b절 VC4c)이다.
ROCKS_RENDERER_API double TraceVoxelConeLight(const VoxelOpacitySource& source,
                                              Span<const uint8> radiance, const Vec3d& origin,
                                              const Vec3d& direction, Vec3d& light) noexcept;

// 반각 tan을 받는 cone(36.4d절 VC6 — 반사)이다. coneAlpha는 누적 α다.
ROCKS_RENDERER_API double TraceVoxelConeApertureLight(const VoxelOpacitySource& source,
                                                      Span<const uint8> radiance,
                                                      const Vec3d& origin, const Vec3d& direction,
                                                      double halfAngleTan, Vec3d& light,
                                                      double& coneAlpha) noexcept;

// 반사 cone 반각 tan(CE lobe 지수 n = 2^(10 × (1 − roughness) + 1)의 반값 각)이다.
ROCKS_RENDERER_API double VoxelSpecularHalfAngleTan(double roughness) noexcept;

// 반사 cone 하나(36.4d절 VC6): 방향 reflect(−V, N)(V는 viewOrigin 쪽), 원점 position + N × 최소
// voxel, light = 누적 × specularAmplifier, 돌려주는 값은 누적 α(premultiplied)다.
ROCKS_RENDERER_API double TraceVoxelSpecular(const VoxelOpacitySource& source,
                                             Span<const uint8> radiance, const Vec3d& position,
                                             const Vec3d& normal, const Vec3d& viewOrigin,
                                             double roughness, Vec3d& light) noexcept;

// voxel 가시도와 확산 irradiance(π × 가중 평균 radiance — 36.4b절 VC4c)다. rotation은 고리 방위
// 회전각(36.4e절 VC7b)이다.
ROCKS_RENDERER_API double TraceVoxelIrradiance(const VoxelOpacitySource& source,
                                               Span<const uint8> radiance, const Vec3d& position,
                                               const Vec3d& normal, Vec3d& irradiance,
                                               double rotation = 0.0) noexcept;

// 표면 위치·단위 법선의 voxel 가시도 V(0 가림 – 1 열림 = 1 − 가중 평균 가림)다.
ROCKS_RENDERER_API double TraceVoxelAmbientOcclusion(const VoxelOpacitySource& source,
                                                     const Vec3d& position,
                                                     const Vec3d& normal) noexcept;

// 반투명 GI 볼륨 froxel 격자다(36.4e절 VC7a — UE r.Lumen.TranslucencyVolume.GridPixelSize 32, 깊이
// 분포 slice(z) = log2(z × 0.01 + 1) × 4, 끝 거리 8000 cm → 슬라이스 26). 볼륨은 슬라이스를 가로로
// 붙인 2D(폭 격자 X × 26, 높이 격자 Y — texel (s × 격자 X + x, y))다.
inline constexpr uint32 VoxelTranslucencyPixelSize = 32;
inline constexpr uint32 VoxelTranslucencySliceCount = 26;
inline constexpr double VoxelTranslucencyDepthScale = 0.01;
inline constexpr double VoxelTranslucencySlicesPerOctave = 4.0;
inline constexpr double VoxelTranslucencyEndDistance = 8000.0;

// view 깊이 z(cm)의 연속 슬라이스 좌표 log2(z × 0.01 + 1) × 4와 그 역(슬라이스 좌표 → view
// 깊이)이다. 셀 s의 중심 깊이는 VoxelTranslucencySliceDepth(s + 0.5)다.
ROCKS_RENDERER_API double VoxelTranslucencySliceOf(double viewDepth) noexcept;
ROCKS_RENDERER_API double VoxelTranslucencySliceDepth(double slice) noexcept;

// render 크기(픽셀)의 격자 X·Y(ceil(크기 / 32))다. 크기가 0 이하면 0이다.
ROCKS_RENDERER_API IntVec2 VoxelTranslucencyGridSize(const IntVec2& renderSize) noexcept;

// 셀 중심 world 위치의 확산 irradiance다: 축 cone 여섯(+X, −X, +Y, −Y, +Z, −Z — 원점 이동 없음)의
// radiance 합 × π / 6(셰이더 VoxelTraceTranslucencyIrradiance와 같은 규칙).
ROCKS_RENDERER_API Vec3d TraceVoxelTranslucencyIrradiance(const VoxelOpacitySource& source,
                                                          Span<const uint8> radiance,
                                                          const Vec3d& position) noexcept;

// 직접광 주입 광원 하나다(36.4b절 VC4b — world, CPU 참조와 GPU 광원 표가 같은 값을 쓴다).
inline constexpr uint32 VoxelInjectKindDirectional = 0;
inline constexpr uint32 VoxelInjectKindPoint = 1;
inline constexpr uint32 VoxelInjectKindSpot = 2;
inline constexpr uint32 VoxelInjectKindRect = 3;
inline constexpr uint32 VoxelInjectUndirectedLambertPercent = 50;

struct VoxelInjectLight {
    uint32 kind = VoxelInjectKindDirectional;
    // world 위치(local)와 광원 쪽 방향(directional — 단위 벡터, spot·rect는 축 — RenderLightDesc
    // direction)이다.
    Vec3d position;
    Vec3d direction{0.0, 0.0, 1.0};
    // 조명 색 × diffuseScale × indirectLightingScale이다.
    Vec3d color;
    double invRadius = 0.0;
    double falloffExponent = 0.0;
    double cosOuterCone = 0.0;
    double invCosConeDifference = 0.0;
    bool operator==(const VoxelInjectLight&) const noexcept = default;
};

// 광원 기술과 그 행의 조명 색(RenderLightTable::LightingColor)으로 주입 광원을 만든다.
ROCKS_RENDERER_API VoxelInjectLight VoxelInjectLightFrom(const RenderLightDesc& desc,
                                                         const Vec3d& lightingColor) noexcept;

// voxel 광선 가시성이다(셰이더 VoxelLightVisibility와 같은 규칙 — 1 voxel부터 voxel 하나씩 opacity
// 누적, 그 단계 창을 벗어나면 더 넓은 단계에서 같은 점부터 그 단계 voxel 크기로 이어 걷는다(36.6a절
// BW5a), distance·가장 넓은 단계의 창 밖·0.99·64 걸음에서 끝). 1 − 누적 α다.
ROCKS_RENDERER_API double VoxelLightVisibility(const VoxelOpacitySource& source, uint32 level,
                                               const Vec3d& position, const Vec3d& direction,
                                               double distance) noexcept;

// 재질 atlas byte다(albedo·법선 RGBA8, emissive RGBA16Float — opacity atlas와 같은 배치). albedo
// a는 표면 깊이(깊이 축 방향 voxel 최소 면부터 0–1), emissive a는 깊이 축(0·1·2,
// VoxelSurfaceAxisNone은 없음 — 36.6e절 BW5e)이다.
struct VoxelMaterialSource {
    Span<const uint8> albedo;
    Span<const uint8> normal;
    Span<const uint8> emissive;
};

// 표면 깊이 축이 없음(방향 없는 voxel·깊이 축 투영의 덮음 없음 — 36.6e절 BW5e)이다.
inline constexpr uint32 VoxelSurfaceAxisNone = 3;
// voxel 전용 태양 그림자(36.6e절 BW5e)의 voxel당 texel 수, 표면 점 격자 한 변(4 × 4), 표면 점의
// 법선 offset(texel)이다.
inline constexpr double VoxelSunTexelsPerVoxel = 2.0;
inline constexpr uint32 VoxelSunSampleSide = 4;
inline constexpr double VoxelSunNormalOffsetTexels = 1.5;

// 태양 그림자 맵 한 단계다(MakeVoxelSunLevel — ShadowSetup.h). 안쪽 영역이 clip ±1이다.
struct VoxelSunLevel {
    // world(또는 translated world) → 안쪽 clip 행렬(행 벡터 clip = p·M — z는 저장 깊이 0–1)이다.
    Mat4d toClip;
    // atlas 안 안쪽 영역 왼쪽 위 texel, 안쪽 해상도(0이면 이 단계 맵 없음), texel 한 변(cm)이다.
    uint32 innerX = 0;
    uint32 innerY = 0;
    uint32 resolution = 0;
    double texelSize = 0.0;
};

// 주입 CPU 참조의 태양 그림자 입력이다(36.6e절 BW5e). depth는 그림자 atlas 깊이(0–1, 행 우선
// atlasSize²), levels는 clipmap 단계마다(world 행렬), lightIndex는 주입 광원 목록에서 태양의
// 번호다.
struct VoxelSunShadowSource {
    Span<const float> depth;
    uint32 atlasSize = 0;
    Span<const VoxelSunLevel> levels;
    uint32 lightIndex = 0;
};

// 태양 그림자 맵 가시성이다(셰이더 VoxelSunVisibility와 같은 식 — 36.6e절 BW5e). center는 voxel
// 중심(levels 행렬과 같은 공간), normal은 단위 법선, axis는 깊이 축(0–2), depth는 표면 깊이(0–1),
// voxelSize는 그 단계 voxel 한 변이다. 깊이 축의 두 수직 축 (u, v) = ((i − 1.5) ÷ 4, (j − 1.5) ÷ 4)
// voxel 점을 평면 식으로 깊이 축에 올리고(voxel 밖은 뺀다) 법선으로 VoxelSunNormalOffsetTexels
// texel 옮겨 clip z ≤ 저장 깊이 비율을 낸다. 맵이 없거나, 한 점이라도 안쪽 밖·깊이 [0, 1] 밖이거나,
// 남은 점이 없으면 −1(voxel 광선으로 돌아간다)이다.
ROCKS_RENDERER_API double VoxelSunVisibilityReference(const VoxelSunShadowSource& sun, uint32 level,
                                                      const Vec3d& center, const Vec3d& normal,
                                                      uint32 axis, double depth,
                                                      double voxelSize) noexcept;

// voxel 하나의 주입 radiance CPU 참조다(셰이더 VoxelInjectLightCompute와 같은 식 — 36.4b절 VC4b).
// level·page·brick의 voxel(0–15)이고 opacity가 0이면 0이다. sun이 있으면 그 태양 광원은 방향
// 법선과 깊이 축이 있는 voxel에서 태양 그림자 맵 가시성을 쓴다(36.6e절 BW5e — −1이면 voxel 광선).
ROCKS_RENDERER_API Vec3d InjectVoxelRadianceReference(
    const VoxelOpacitySource& source, const VoxelMaterialSource& material,
    Span<const VoxelInjectLight> lights, uint32 level, const IntVec3& page, uint32 brick,
    const IntVec3& voxel, const VoxelSunShadowSource* sun = nullptr) noexcept;

// bounce 전파 voxel 하나의 CPU 참조다(36.4c절 VC5 — 셰이더 VoxelBounceCompute와 같은 식): R₀ +
// albedo × E × injectionMultiplier, E는 previous radiance의 cone 모으기(원점 voxel 중심 + 법선 × 그
// 단계 voxel 크기). direct·previous는 radiance atlas byte(RGBA16Float)다. opacity 0이면 0, 법선
// 없으면 R₀다.
ROCKS_RENDERER_API Vec3d BounceVoxelRadianceReference(const VoxelOpacitySource& source,
                                                      const VoxelMaterialSource& material,
                                                      Span<const uint8> direct,
                                                      Span<const uint8> previous, uint32 level,
                                                      const IntVec3& page, uint32 brick,
                                                      const IntVec3& voxel) noexcept;

class ROCKS_RENDERER_API VoxelClipmap {
public:
    explicit VoxelClipmap(Allocator& allocator) noexcept;

    // 설정으로 페이지 표·brick free list를 만든다(모든 페이지 비움 — 다음 Update가 다시 채운다).
    // 오류: 설정이 쓸 수 없으면 InvalidArgument, 할당 실패.
    Result<void> Configure(const VoxelConeTracingSettings& settings) noexcept;
    // brick 구간 [firstBrick, firstBrick + brickCount)만 free list에 두는 설정이다(36.6c절 BW5c —
    // 정적·동적 층이 pool을 나눈다). 오류: 위와 같고, 구간이 pool 밖이면 InvalidArgument.
    Result<void> Configure(const VoxelConeTracingSettings& settings, uint32 firstBrick,
                           uint32 brickCount) noexcept;

    // 카메라로 단계마다 창(카메라 페이지 중심 P³)을 옮기고, 창을 떠난 페이지의 brick을 돌려주고,
    // 점유 경계와 겹치는 페이지를 점유로 표시한다(새로 점유된 페이지는 dirty, 점유가 풀린 페이지는
    // brick을 돌려준다).
    void Update(const Vec3d& camera, Span<const VoxelBounds> occupied) noexcept;
    // 단계마다 다른 점유를 함께 받는다(지형 — 45.2.12절 TNR1d3b). windowPages는 단계마다 창 안
    // 페이지 하나에 한 byte(0이 아니면 점유)이고 자리는 단계 × P³ + (z × P + y) × P + x다. x·y·z는
    // VoxelWindowOriginAt(settings, 단계, camera)에서 센 좌표다. windowCounts도 같은 칸이고 0이
    // 아니면 점유다(메시 — VoxelPageCounts::Counts). 크기가 단계 × P³이 아니면 비운 것으로 본다.
    void Update(const Vec3d& camera, Span<const VoxelBounds> occupied,
                Span<const uint8> windowPages, Span<const uint32> windowCounts = {}) noexcept;

    // 마지막 Update와 그 뒤 TakeUpdates에서 창이 이동하거나 할당된 페이지가 사라진 단계의
    // 비트다(TakeUpdates는 brick을 옮기면 빼앗긴 페이지의 단계를 더한다).
    uint32 ChangedLevels() const noexcept {
        return changedLevels_;
    }

    // 상자와 겹친 창 안 점유 페이지를 dirty로 둔다(인스턴스 추가·삭제·변환 — 옛·새 경계 둘 다).
    void MarkDirty(const Vec3d& min, const Vec3d& max) noexcept;
    // 위와 같되 levels 비트가 선 단계만 dirty로 둔다.
    void MarkDirty(uint32 levels, const Vec3d& min, const Vec3d& max) noexcept;
    // 상자와 겹친 창 안 점유 페이지를 다시 만들 때가 된 페이지로 둔다(45.2.12절 TNR1d3b —
    // 머티리얼 값만 바뀜). 이미 있는 내용을 계속 쓸 수 있으므로 TakeUpdates는 dirty 페이지를 모두
    // 고른 뒤에만, 마지막으로 만든 지 오래된 것부터 고른다. 값이 프레임마다 바뀌어도 새 페이지를
    // 굶기지 않고 모든 페이지가 돌아가며 갱신된다. dirty 페이지는 그대로다.
    void MarkStale(uint32 levels, const Vec3d& min, const Vec3d& max) noexcept;
    // 창 안 페이지마다 VoxelPageCounts::Marks의 bit를 받아 점유 페이지를 dirty나 다시 만들 때가 된
    // 페이지로 둔다. 칸은 Update의 windowPages와 같다. 같은 카메라의 Update 뒤에 부른다.
    void MarkPages(Span<const uint8> marks) noexcept;

    // dirty 점유 페이지를, 남는 예산에는 MarkStale 페이지를 고른다(가까운 단계 먼저, 같은 단계는
    // 카메라 페이지와 가까운 순 — 체비셰프 거리, 같으면 좌표 순). 설정 relightBudget이 0이 아니면
    // 마지막 voxel화 순번이 다른 후보 사이에서 오래된 쪽을 먼저 고른다(36.6b절 BW5b — 계속 바뀌는
    // 페이지가 독점하지 않게). brick이 없으면 free list에서 준다. free list가 비었으면 (단계,
    // 거리)가 가장 뒤인 페이지가 후보보다 뒤일 때만 그 brick을 옮겨 받고, 빼앗긴 페이지는 dirty가
    // 된다(45.2.12절 TNR1d3b). 옮길 brick도 없는 페이지는 건너뛰고 dirty로 남긴다(그런 호출마다
    // BrickOverflow가 1 오른다). 고른 페이지는 dirty가 풀리고 순번이 오른다. out은 비우고 쓴다.
    void TakeUpdates(uint32 budget, Array<VoxelPageUpdate>& out) noexcept;
    // 위의 두 부분이다. 층이 여럿이면 모든 층의 dirty 페이지를 먼저 고른 뒤 남는 예산에 다시 만들
    // 때가 된 페이지를 고른다. out 뒤에 budget개까지 붙인다.
    void AppendDirtyUpdates(uint32 budget, Array<VoxelPageUpdate>& out) noexcept;
    void AppendStaleUpdates(uint32 budget, Array<VoxelPageUpdate>& out) noexcept;

    // 단계의 창 최소 페이지 좌표(world)다.
    IntVec3 WindowOrigin(uint32 level) const noexcept;
    // world 페이지의 brick(없으면 VoxelNoBrick)과 상태다(창 밖이면 없음).
    uint32 BrickOf(uint32 level, const IntVec3& page) const noexcept;
    bool IsOccupied(uint32 level, const IntVec3& page) const noexcept;
    bool IsDirty(uint32 level, const IntVec3& page) const noexcept;
    bool IsStale(uint32 level, const IntVec3& page) const noexcept;
    uint32 FreeBrickCount() const noexcept;
    // 창 안 점유 페이지 하나를 dirty로 둔다(그 프레임에 메시가 준비되지 않아 다시 만들 페이지 —
    // 창 밖·비점유면 아무것도 하지 않는다).
    void MarkPageDirty(uint32 level, const IntVec3& page) noexcept;
    // 위와 같되 다시 만들 때가 된 페이지로 둔다(MarkStale과 같은 순서로 고른다 — opacity는 맞고
    // 재질 voxel만 다시 만들어야 할 때). dirty 페이지는 그대로다.
    void MarkPageStale(uint32 level, const IntVec3& page) noexcept;
    // 페이지 표 칸 수(단계 × P³)다.
    usize PageTableTexelCount() const noexcept;
    // 페이지 표를 채운다(36.5절 VC2b — 칸 = 단계 × P³ + (z × P + y) × P + x, x·y·z는 toroidal
    // 칸, 곧 R32Uint 3D 텍스처 P × P × (P × 단계)의 texel 순서): 점유된 페이지는 그 brick(아직
    // 없으면 VoxelNoBrick), 나머지는 VoxelNoBrick. 오류: out 크기가 PageTableTexelCount가 아니면
    // false.
    bool FillPageTable(Span<uint32> out) const noexcept;
    // brick이 모자라 고르지 못한 페이지가 있던 TakeUpdates 호출의 누적 수다.
    uint64 BrickOverflow() const noexcept {
        return brickOverflow_;
    }

    const VoxelConeTracingSettings& Settings() const noexcept {
        return settings_;
    }

private:
    struct Page {
        IntVec3 page;
        uint32 brick = VoxelNoBrick;
        bool live = false;
        bool occupied = false;
        bool dirty = false;
        // MarkStale이 세웠다(dirty이거나 고르면 풀린다).
        bool stale = false;
        // 마지막 voxel화 순번이다(0은 아직 없음).
        uint64 lastUpdate = 0;
    };

    usize SlotOf(uint32 level, const IntVec3& page) const noexcept;
    bool InWindow(uint32 level, const IntVec3& page) const noexcept;
    void ReleasePage(Page& page) noexcept;
    // 상자와 겹친 창 안 점유 페이지에 mark(Page&)를 부른다(levels 비트가 선 단계만).
    template <class Mark>
    void ForEachOccupied(uint32 levels, const Vec3d& min, const Vec3d& max, Mark mark) noexcept;
    // dirty이거나 stale인 후보에서 budget개까지 골라 out 뒤에 붙인다.
    void AppendUpdates(uint32 budget, bool stale, Array<VoxelPageUpdate>& out) noexcept;
    // slot 페이지의 단계와 카메라 페이지까지의 체비셰프 거리다.
    void PageRank(usize slot, uint32& level, int32& distance) const noexcept;
    // brick을 내줄 페이지다: brick이 있고 이번 호출(firstSerial 뒤)에 고르지 않은 페이지 가운데
    // (단계, 거리)가 가장 뒤인 것(같으면 뒤 slot). 없으면 nullptr이다.
    Page* FindBrickDonor(uint64 firstSerial, uint32& level, int32& distance) noexcept;

    VoxelConeTracingSettings settings_;
    Array<Page> pages_;
    Array<IntVec3> origins_;
    Array<uint32> freeBricks_;
    Array<uint8> occupiedScratch_;
    Vec3d camera_;
    bool configured_ = false;
    uint32 changedLevels_ = 0;
    uint64 brickOverflow_ = 0;
    uint64 updateSerial_ = 0;
};

} // namespace rocks::render
