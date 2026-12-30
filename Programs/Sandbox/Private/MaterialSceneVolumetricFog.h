#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/RenderView.h>
#include <Renderer/SkyLight.h>
#include <Renderer/VolumetricFog.h>

// 장면 Y(볼륨 안개 — Docs/Design/Renderer 40.5b절 VF2)다. 카메라(x 100)가 +X를 보고, 균일 안개
// (falloff 0, 밀도 2e-4 — 볼륨 원평면 3000 cm까지 광학 깊이 0.3)와 바로 위에서 비추는 그림자
// directional 하나가 있다. 긴 상자(x 600–2400, |y| ≤ 100, z 300–500)가 화면 가운데 열 아래로
// 그림자를 드리운다. 왼쪽 아래 투명 판(M_Translucent — Unlit 상수, opacity 0.35)은 view 깊이
// 1200 cm다. 하늘·광원 말고 다른 빛은 없다(하늘 장면 색 0).
namespace sandbox {

// 상자 중심·배율(100 cm cube 메시)과 투명 판 중심(카메라를 향한 100 cm plane)이다.
inline const rocks::Vec3d VolumetricFogSceneBoxCenter(1500.0, 0.0, 400.0);
inline const rocks::Vec3d VolumetricFogSceneBoxScale(18.0, 2.0, 2.0);
inline const rocks::Vec3d VolumetricFogScenePlateCenter(1300.0, -400.0, -200.0);

// 장면 안개다(volumetric이 거짓이면 볼륨 안개를 끈 같은 안개).
rocks::render::RenderHeightFogDesc VolumetricFogSceneFog(bool volumetric) noexcept;
// 그림자 directional이다(광원 쪽 (0, 0, 1), 색 5, 볼륨 그림자 켬).
rocks::render::RenderLightDesc VolumetricFogSceneLight() noexcept;
// sky run의 sky light다(40.5b절 VF2r — CapturedScene, real-time 아님, 색 (0.8, 1.0, 1.2),
// volumetric 배율 1.5, 아래 반구 회색 0.5). capture 위치는 원점이고 호출자가 카메라 위치로 바꾼다.
rocks::render::RenderSkyLightDesc VolumetricFogSceneSkyLight() noexcept;
// 덮어쓰기 run의 안개 방향성 inscattering 색이다(40.5b절 VF2r).
inline const rocks::Vec3d VolumetricFogSceneDirectionalInscattering(0.5, 0.4, 0.3);

// view 수(Forward+·Deferred)다.
inline constexpr rocks::uint32 VolumetricFogSceneViewCount = 2;
// run 종류다(40.5c절 VF3): 볼륨 켬(2 프레임 — 첫 프레임 supersample, 둘째 history), 끔, cut(3
// 프레임 뒤 넷째가 cut이고 frameIndex를 첫 프레임과 같게), 보수 깊이 끔(켬과 같은 2 프레임).
enum class VolumetricFogSceneMode : rocks::uint8 {
    On,
    Off,
    Cut,
    NoConservativeDepth,
    // directional에 상수 광원 함수(40.5d절 VF4 — 켬과 같은 2 프레임)다.
    LightFunction,
    // 적분 결과 필터 품질 1·2(43.5g절 BW6a — 켬과 같은 2 프레임)다.
    Bicubic,
    Tricubic,
    // sky light(40.5b절 VF2r — 켬과 같은 2 프레임, 시간 재투영 끔)와 그 위에 안개 색 덮어쓰기
    // (overrideLightColorsWithFogInscatteringColors·방향성 inscattering 색)를 켠 run이다.
    Sky,
    SkyOverride,
    // 구름 그림자(Renderer 44.5d절 VC4b4 — 켬과 같은 2 프레임): 바로 위 해가 대기 광원 0(구름
    // 그림자, 표면 강도 0.5)이고 화면에 그리지 않는(renderInMainPass 거짓) 균일 구름 층(장면 CL 층
    // — M_VolumeConstant)이 맵을 만드는 run과, 같은 장면에서 해의 볼륨 그림자를 끈 run이다.
    CloudShadow,
    CloudShadowNoVolumetric
};
// 구름 그림자 run 해의 표면 강도(UE CloudShadowOnSurfaceStrength — 볼륨 안개도 이 값을 쓴다)다.
inline constexpr float VolumetricFogSceneCloudSurfaceStrength = 0.5f;
// run 프레임 수 상한(cut run)이다.
inline constexpr rocks::uint32 VolumetricFogSceneMaxFrames = 4;

// run readback이다: 두 경로 장면 색(RGBA16Float), 그 프레임 view·안개 상수·볼륨 안개 view, 투명 판
// 머티리얼 상수(emissive 선형·opacity — 원본 값).
struct VolumetricFogSceneReadback {
    explicit VolumetricFogSceneReadback(rocks::Allocator& allocator) noexcept
        : colors{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)},
          firstColors{rocks::Array<rocks::uint8>(allocator),
                      rocks::Array<rocks::uint8>(allocator)} {
    }

    bool present = false;
    VolumetricFogSceneMode mode = VolumetricFogSceneMode::On;
    rocks::IntVec2 size;
    // 마지막 프레임 장면 색과 켬 run의 첫 프레임 장면 색(cut 대조 기준)이다.
    rocks::Array<rocks::uint8> colors[VolumetricFogSceneViewCount];
    rocks::Array<rocks::uint8> firstColors[VolumetricFogSceneViewCount];
    // 프레임마다 볼륨 안개 history를 이어 쓴 view
    // 수(RendererGpu::LastFrameVolumetricFogHistoryViews)와 프레임 수다.
    rocks::uint32 historyViews[VolumetricFogSceneMaxFrames] = {};
    rocks::uint32 frames = 0;
    rocks::render::RenderView views[VolumetricFogSceneViewCount];
    rocks::render::HeightFogConstants fogConstants[VolumetricFogSceneViewCount];
    rocks::render::VolumetricFogView volumes[VolumetricFogSceneViewCount];
    rocks::Vec3d plateEmissive;
    double plateOpacity = 0.0;
    // directional 광원 함수 값(CPU 참조의 광원 색 배율 — 광원 함수 run만 1이 아니다)이다.
    double lightFunctionScale = 1.0;
    // 구름 그림자 run(44.5d절 VC4b4)이다: 두 view 모두 대기 광원 0의 맵이 있는가, CPU 참조의 광원
    // 색 배율 lerp(1, T, 표면 강도)(볼륨 그림자를 끈 run은 1).
    bool cloudShadowMap = false;
    double cloudShadowScale = 1.0;
    // sky run(40.5b절 VF2r)이다: 마지막 조도 SH(LatestSkyLight 읽기)를 읽었는가, 덮어쓰기 run인가,
    // 조도 SH, 셰이딩 sky 색(desc 색 × colorScale), sky volumetric 배율.
    bool sky = false;
    bool overrideColors = false;
    rocks::Vec4d skyIrradiance[rocks::render::SkyIrradianceElementCount];
    rocks::Vec3d skyColor;
    double skyIntensity = 0.0;
};

using VolumetricFogSceneCheck = void (*)(bool, const char*) noexcept;

// 두 run(볼륨 안개 켬·끔)을 경로마다 CPU 참조와 대조한다(40.5b절 장면 Y):
// (1) 그림자 밖 하늘 픽셀 = 볼륨 열(EvaluateVolumetricFogColumnAtDepth) + 열 투과율 × 볼륨 뒤 해석
//     안개(상대 5%).
// (2) 상자 그림자 아래 가운데 하늘 픽셀은 같은 방향 그림자 없는 참조보다 어둡다(0.15–0.75배).
// (3) 끈 run은 격자가 없고 하늘 픽셀이 해석 안개(EvaluateHeightFog — 지금 안개 결과)와 같다.
// (4) 투명 판 픽셀 = opacity × (C·F.a + F.rgb) + (1 − opacity) × 뒤 하늘 참조이고, 켠 run의 F는 판
//     깊이의 볼륨 열을 얹는다(끈 run은 해석 안개만).
void CheckVolumetricFogScene(const VolumetricFogSceneReadback& on,
                             const VolumetricFogSceneReadback& off,
                             VolumetricFogSceneCheck check) noexcept;

// 적분 결과 필터(43.5g절 BW6a)를 본다: 품질 1·2 run의 그림자 밖 하늘·투명 판 픽셀이 CPU 열 참조와
// 허용 안이고(필터는 매끄러운 영역을 보존한다), 켬 run(삼선형 — 같은 프레임·jitter)과 다른 픽셀이
// 있다(그림자 경계). 필터 가중의 칸별 대조는 단위 시험 VolumetricFog_FilteredSampleReference다.
void CheckVolumetricFogFiltering(const VolumetricFogSceneReadback& on,
                                 const VolumetricFogSceneReadback& bicubic,
                                 const VolumetricFogSceneReadback& tricubic,
                                 VolumetricFogSceneCheck check) noexcept;

// 시간 재투영·보수 깊이(40.5c절 VF3)를 대조한다: history 사용 view 수(켬 0·2, cut 0·2·2·0), cut
// 프레임 장면 색 = 켬 run 첫 프레임(byte — history를 버림), 보수 깊이 끈 run의 첫 프레임 장면 색 =
// 켬 run 첫 프레임(허용 오차 — 보이는 froxel을 잘못 버리지 않음). history가 섞인 둘째 프레임은 UE
// FixupHistoryUV가 보수 깊이 켬에서만 history UV를 고쳐 다를 수 있어 차를 출력만 한다.
void CheckVolumetricFogTemporal(const VolumetricFogSceneReadback& on,
                                const VolumetricFogSceneReadback& cut,
                                const VolumetricFogSceneReadback& noConservative,
                                VolumetricFogSceneCheck check) noexcept;

// 광원 함수(40.5d절 VF4)를 대조한다: 그림자 밖 하늘 = CPU 열(광원 색 × 광원 함수 값) + 해석 안개
// 꼬리(5%)이고 켬 run보다 어둡다.
void CheckVolumetricFogLightFunction(const VolumetricFogSceneReadback& on,
                                     const VolumetricFogSceneReadback& lightFunction,
                                     VolumetricFogSceneCheck check) noexcept;

// sky 항과 덮어쓰기 색(40.5b절 VF2r)을 대조한다: sky run의 그림자 밖 하늘 = CPU 열(skyLighting =
// sky 색 × SkyShDiffuse(읽은 SH, −g·광선) × 배율) + 해석 안개(5%)이고 켬 run보다 밝다. 덮어쓰기
// run은 주 directional = 방향성 inscattering 색 × Luminance(광원 색), sky = 안개 색 ÷ 2√π × 배율인
// CPU 열과 같다(장면 Y는 대기가 없어 하늘 ambient 0 — 단언한다).
// 구름 그림자(44.5d절 VC4b4)를 대조한다: 두 run 모두 대기 광원 0의 맵이 있고, 구름 run의 그림자 밖
// 하늘 = CPU 열(광원 색 × lerp(1, T, 0.5) — T는 균일 층 해석 투과율) + 해석 안개 꼬리(5%)이며 켬
// run과 볼륨 그림자 끈 run보다 어둡다. 볼륨 그림자 끈 run은 배율 1의 CPU 열과 맞다.
void CheckVolumetricFogCloudShadow(const VolumetricFogSceneReadback& on,
                                   const VolumetricFogSceneReadback& cloud,
                                   const VolumetricFogSceneReadback& noVolumetric,
                                   VolumetricFogSceneCheck check) noexcept;

void CheckVolumetricFogSky(const VolumetricFogSceneReadback& on,
                           const VolumetricFogSceneReadback& sky,
                           const VolumetricFogSceneReadback& skyOverride,
                           VolumetricFogSceneCheck check) noexcept;

} // namespace sandbox
