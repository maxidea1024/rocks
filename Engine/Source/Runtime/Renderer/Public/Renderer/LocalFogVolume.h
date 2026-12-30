#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <ShaderCore/ShaderParameterTypes.h>

// 지역 안개 볼륨의 view 목록·tile 컬링·CPU 참조다(Docs/Design/Renderer 40.5e절 LFV1 — UE
// LocalFogVolumeRendering.cpp·LocalFogVolumeCommon.ush). 셰이더(/Engine/Private/Fog/
// LocalFogVolumeCommon.rsh)와 같은 식이다.
//
// 사용 예(렌더러 — view마다):
//   LocalFogVolumeView fogVolumes(allocator);
//   if (auto built = BuildLocalFogVolumeView(scene.LocalFogVolumes(), settings, view, fogVolumes);
//       !built) { return built; }
//   // fogVolumes.instances를 PackLocalFogVolumeInstance로 올리고 tileData를 tile 목록으로 올린다.
namespace rocks::render {

struct RenderView;
class RenderLocalFogVolumeTable;

// 설정 기본값·범위(UE r.LocalFogVolume.* — LocalFogVolumeRendering.cpp:13–168)다.
inline constexpr float LocalFogVolumeDefaultGlobalStartDistance = 1000.0f;
inline constexpr float LocalFogVolumeMinGlobalStartDistance = 10.0f;
inline constexpr uint32 LocalFogVolumeDefaultTilePixelSize = 128;
inline constexpr uint32 LocalFogVolumeMinTilePixelSize = 8;
inline constexpr uint32 LocalFogVolumeMaxTilePixelSize = 512;
inline constexpr uint32 LocalFogVolumeDefaultTileMaxInstanceCount = 32;
inline constexpr uint32 LocalFogVolumeMaxTileMaxInstanceCount = 256;
// height falloff의 안전 하한과 UI 배율(UE SafeFalloffThreshold 1·FalloffScaleUI 0.01)이다.
inline constexpr double LocalFogVolumeSafeFalloff = 1.0;
inline constexpr double LocalFogVolumeFalloffScale = 0.01;
// 셰이더 인스턴스 값의 float4 수와 머리 float4 수다(PackLocalFogVolumeData).
inline constexpr uint32 LocalFogVolumeInstanceFloat4Count = 7;
inline constexpr uint32 LocalFogVolumeHeaderFloat4Count = 5;
// 볼륨 안개 주입 최대 밀도 기본값(1/cm — UE r.LocalFogVolume.MaxDensityIntoVolumetricFog)과
// froxel 매질 상수(UE MaterialSetupCS — 반경 밀도 보정 지수, froxel 두께 하한 cm)다(40.5f절 LFV2).
inline constexpr float LocalFogVolumeDefaultMaxDensityIntoVolumetricFog = 0.01f;
inline constexpr double LocalFogVolumeFroxelRadialExponent = 0.82;
inline constexpr double LocalFogVolumeFroxelMinThickness = 1.0e-4;
// 하늘 픽셀의 광선 깊이(cm — UE splat의 DeviceZ 하한처럼 모든 볼륨 너머, 셰이더
// HeightFogLocalFogVolumeSkyDistance와 같다)다.
inline constexpr double LocalFogVolumeSkyDistance = 1.0e13;

// 설정(render.local_fog_volume.*)이다.
struct LocalFogVolumeSettings {
    bool enabled = true;
    float globalStartDistance = LocalFogVolumeDefaultGlobalStartDistance;
    uint32 tilePixelSize = LocalFogVolumeDefaultTilePixelSize;
    uint32 tileMaxInstanceCount = LocalFogVolumeDefaultTileMaxInstanceCount;
    // 볼륨 안개가 그려지는 view에서 볼륨을 볼륨 안개에 넣는가와 그 최대 밀도(1/cm, ≥ 0)다(40.5f절
    // LFV2 — UE r.LocalFogVolume.RenderIntoVolumetricFog·MaxDensityIntoVolumetricFog).
    bool renderIntoVolumetricFog = true;
    float maxDensityIntoVolumetricFog = LocalFogVolumeDefaultMaxDensityIntoVolumetricFog;
};

// view 하나의 볼륨 값이다(translated world — 카메라가 원점).
struct LocalFogVolumeInstance {
    // 중심(translated world cm)과 반경(cm)이다.
    Vec3d center;
    double radius = 0.0;
    // 단위 구 공간 축(world 방향)이다: posU = (dot(d, axisX), dot(d, axisY), dot(d, axisZ)) / 반경,
    // d = p − 중심.
    Vec3d axisX;
    Vec3d axisY;
    Vec3d axisZ;
    double startDistance = 0.0;
    double radialExtinction = 0.0;
    double heightExtinction = 0.0;
    // max(UI falloff, 1) × 0.01이다.
    double heightFalloff = 0.0;
    double heightOffset = 0.0;
    double phaseG = 0.0;
    Vec3d albedo;
    Vec3d emissive;
};

// view의 볼륨 목록과 tile 목록이다.
struct LocalFogVolumeView {
    explicit LocalFogVolumeView(Allocator& allocator) noexcept
        : instances(allocator), tileData(allocator) {
    }

    // 뒤 → 앞 합성 순서다(낮은 우선순위, 같으면 먼 것이 먼저).
    Array<LocalFogVolumeInstance> instances;
    // tile 수(가로, 세로)와 tile 크기(px)다.
    IntVec2 tiles;
    uint32 tilePixelSize = 0;
    // tile마다 (수, 번호 × tileMaxInstanceCount) 칸이다(tile = y × 가로 + x, 칸 수 stride).
    Array<uint32> tileData;
    uint32 tileStride = 0;
    float globalStartDistance = LocalFogVolumeDefaultGlobalStartDistance;
    // 볼륨 주입(40.5f절 LFV2): 볼륨이 있고 이 view가 볼륨 안개를 그리며 설정이 켜졌을 때 참이다
    // (렌더러가 view 판정 뒤 채운다 — BuildLocalFogVolumeView는 거짓으로 둔다). 최대 밀도와 볼륨
    // 안개 발광 켬(render.volumetric_fog.emissive — 볼륨 발광도 따른다)은 머리 4칸이다.
    bool intoVolumetricFog = false;
    float maxDensityIntoVolumetricFog = LocalFogVolumeDefaultMaxDensityIntoVolumetricFog;
    bool volumetricFogEmissive = true;
};

// 장면 표에서 view 목록을 만든다: 보이는 항목 중 두 소멸이 모두 0인 것을 빼고, 키 (127 − 우선순위,
// 중심 거리, 행 번호) 내림차순으로 정렬하고, 상한을 넘으면 앞에서 넘친 수만큼 버린 뒤 tile 목록을
// 만든다. 설정이 꺼졌으면 빈 목록이다. 오류: 할당 실패.
ROCKS_RENDERER_API Result<void> BuildLocalFogVolumeView(const RenderLocalFogVolumeTable& table,
                                                        const LocalFogVolumeSettings& settings,
                                                        const RenderView& view,
                                                        LocalFogVolumeView& out) noexcept;

// instances의 tile 목록을 만든다(out.instances·tilePixelSize·tileStride가 채워진 뒤): tile마다
// tile 경계로 보간한 절두체 옆 평면 넷과 근평면에 대해 구가 완전히 밖이 아닌 볼륨을 목록 순서로
// 쓴다(UE LocalFogVolumeTiledCulling.usf — HZB 가림 컬링은 없다). 오류: 할당 실패.
ROCKS_RENDERER_API Result<void> CullLocalFogVolumeTiles(const RenderView& view,
                                                        LocalFogVolumeView& out) noexcept;

// 셰이더 인스턴스 값(float4 일곱 — 40.5e절 순서)이다.
ROCKS_RENDERER_API void
PackLocalFogVolumeInstance(const LocalFogVolumeInstance& instance,
                           Vec4 (&out)[LocalFogVolumeInstanceFloat4Count]) noexcept;

// 단위 구 공간 광학 깊이다(UE LocalFogVolumeEvaluateAnalyticalIntegral): 반경 σ(1 − d²)·¾ 적분과
// 높이 σ·exp(−falloff·(z − offset)) 적분이다(length는 단위 구 길이).
ROCKS_RENDERER_API double LocalFogVolumeRadialOpticalDepth(const Vec3d& startU, const Vec3d& dirU,
                                                           double length,
                                                           double extinction) noexcept;
ROCKS_RENDERER_API double LocalFogVolumeHeightOpticalDepth(const Vec3d& startU, const Vec3d& dirU,
                                                           double length, double extinction,
                                                           double falloff, double offset) noexcept;

// 볼륨 조명이다(view 주 directional 광원 — 색과 광원 쪽 방향, sky는 호출자가 계산한 항: sky 색 ×
// SH 확산(광선 × −g) × sky volumetric 배율, 배율이 0이면 0).
struct LocalFogVolumeLighting {
    Vec3d directionalColor;
    Vec3d directionalDirection;
    Vec3d sky;
};

// 한 광선의 (휘도, 투과율)이다.
struct LocalFogVolumeSample {
    Vec3d luminance;
    double transmittance = 1.0;
};

// 볼륨 하나의 기여다(UE GetLFVInstanceContribution). rayDirection은 카메라(원점)에서 나가는 단위
// 방향, depthDistance는 깊이 버퍼까지 거리(cm)다. excludeDistance(cm)는 볼륨 안개가 덮는 앞
// 구간이다(40.5f절 LFV2 — 볼륨 주입일 때 볼륨 원평면 거리 ÷ cos, 아니면 0). 구간을 시작·깊이로
// 자른 뒤 그 거리로 민다(깊이가 더 가까우면 기여 없음).
ROCKS_RENDERER_API LocalFogVolumeSample EvaluateLocalFogVolume(
    const LocalFogVolumeInstance& instance, const Vec3d& rayDirection, double depthDistance,
    double globalStartDistance, const LocalFogVolumeLighting& lighting,
    double excludeDistance = 0.0) noexcept;

// 안개 pass·볼륨 안개 MaterialSetup의 볼륨 buffer 값이다(Fog/LocalFogVolumeCommon.rsh 머리 +
// 볼륨마다 일곱): 0 (tile px, tile 가로 수, tile 칸 수, 볼륨 수), 1 (directional 색, 전역 시작
// 거리), 2 (directional 방향 — 광원 쪽, 0), 3 (sky 색 × volumetric 배율, 0), 4 (볼륨 주입 1·0,
// 최대 밀도, tile 세로 수, 볼륨 안개 발광 1·0)이다. lighting.sky는 쓰지 않는다(셰이더가 SH로 계산).
// 오류: 할당 실패.
ROCKS_RENDERER_API Result<void> PackLocalFogVolumeData(const LocalFogVolumeView& view,
                                                       const LocalFogVolumeLighting& lighting,
                                                       const Vec3d& skyColor,
                                                       Array<shader::ShaderFloat4>& out) noexcept;

// 볼륨들을 뒤 → 앞 순서로 합성한다(L = L·Tᵢ + Lᵢ, T = T·Tᵢ — UE GetLFVContribution).
ROCKS_RENDERER_API LocalFogVolumeSample EvaluateLocalFogVolumes(
    Span<const LocalFogVolumeInstance> backToFront, const Vec3d& rayDirection, double depthDistance,
    double globalStartDistance, const LocalFogVolumeLighting& lighting,
    double excludeDistance = 0.0) noexcept;

// 볼륨 안개 froxel 하나의 지역 안개 매질 합이다(40.5f절 LFV2 — UE MaterialSetupCS
// USE_LOCAL_FOG_VOLUMES, 셰이더 LocalFogVolumeFroxelMedium과 같은 식). 소멸은 1/cm다.
struct LocalFogVolumeMedium {
    Vec3d scattering;
    double extinction = 0.0;
    Vec3d emissive;
};

// position은 froxel 표본의 translated world 위치(카메라 원점), frontDistance·backDistance는 froxel
// 앞·뒤 면까지 카메라 거리(cm)다. 목록 전체를 본다(셰이더는 tile 목록 — 컬링이 구 밖을 뺄 뿐이라
// 값이 같다). maxDensity는 볼륨마다 소멸 상한(1/cm), emissive가 거짓이면 발광 0이다.
// 예: 구 중심 froxel(fade 1) — 소멸 = min(최대, 0.01·(−ln(A − AB + B))), A = e^(−높이), B =
// e^(−σr).
ROCKS_RENDERER_API LocalFogVolumeMedium EvaluateLocalFogVolumeFroxelMedium(
    Span<const LocalFogVolumeInstance> volumes, const Vec3d& position, double frontDistance,
    double backDistance, double globalStartDistance, double maxDensity, bool emissive) noexcept;

} // namespace rocks::render
