#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/VolumetricFogGrid.h>
#include <RendererShaders/RendererShaderParameters.h>

// 볼륨 안개 view 값·상수·CPU 참조다(Docs/Design/Renderer 40.5b절 VF2 — UE VolumetricFog.cpp·
// VolumetricFog.usf). 셰이더(/Engine/Private/Fog/VolumetricFog.rsf)와 같은 식이다.
//
// 사용 예(렌더러 — view마다):
//   view.volumetricFog = ComputeVolumetricFogView(fog, settings, renderView);
//   ApplyVolumetricFogConstants(fog, settings, view.volumetricFog, skyIntensity,
//   view.fogConstants);
namespace rocks::render {

struct LocalFogVolumeView;

struct RenderView;

// height fog 밀도를 볼륨 안개 소멸에 맞추는 배율(UE MatchHeightFogFactor)이다.
inline constexpr double VolumetricFogHeightFogMatchFactor = 0.5;

// view의 볼륨 안개다. enabled가 거짓이면 다른 값은 읽지 않는다.
struct VolumetricFogView {
    bool enabled = false;
    IntVec3 grid;
    uint32 pixelSize = 0;
    // Z 분포 (B, O, S)와 근·원평면(cm)이다.
    Vec3d zParams;
    double nearPlane = 0.0;
    double farPlane = 0.0;
};

// 볼륨 안개를 그리는가와 격자다(UE ShouldRenderVolumetricFog — 안개 있음 ∧ 볼륨 켬 ∧ 거리 > 0 ∧
// 설정 켬, 격자는 render 크기 기준). 근평면은 max(view 근평면, 시작 거리)다.
ROCKS_RENDERER_API VolumetricFogView ComputeVolumetricFogView(const RenderHeightFogDesc& fog,
                                                              const VolumetricFogSettings& settings,
                                                              const RenderView& view) noexcept;

// 안개 상수의 볼륨 안개 칸을 채운다(꺼졌으면 적용 표지 0).
ROCKS_RENDERER_API void ApplyVolumetricFogConstants(const RenderHeightFogDesc& fog,
                                                    const VolumetricFogSettings& settings,
                                                    const VolumetricFogView& volume,
                                                    float skyVolumetricScatteringIntensity,
                                                    HeightFogConstants& constants) noexcept;

// 볼륨 라이트맵 칸을 view에 맞춘다(30.7.3절 RS7e5a — ApplyVolumetricFogConstants 뒤에 부른다).
// 켜진 볼륨이 없으면 배율이 0이다. skyDiffuse와 skyCastsShadows는 view의 sky light 값이다. 구운
// 하늘 가림은 그림자를 드리우는 Stationary sky light만 쓴다. Movable 하늘은 실행 중에 바뀌므로 옛
// 가림을 곱하지 않는다.
ROCKS_RENDERER_API void ApplyVolumetricFogVolumeLightmap(bool hasVolumeLightmap,
                                                         RenderSkyLightDiffuse skyDiffuse,
                                                         bool skyCastsShadows,
                                                         HeightFogConstants& constants) noexcept;

// 시간 재투영 상수(40.5c절 VF3)다: jitter frame 순환(UE FrameNumber & 1023), Halton 밑이다. 깊이
// 제약 offset·문턱은 설정(VolumetricFogSettings — 43.5g절 BW6a)이다.
inline constexpr uint32 VolumetricFogJitterFrameMask = 1023;
inline constexpr uint32 VolumetricFogJitterBaseX = 2;
inline constexpr uint32 VolumetricFogJitterBaseY = 3;
inline constexpr uint32 VolumetricFogJitterBaseZ = 5;

// 표본 sampleIndex의 셀 안 위치(0–1)다(UE VolumetricFogTemporalRandom): jitter면
// Halton((frame − sampleIndex) & 1023, 2·3·5), 아니면 (0.5, 0.5, 0.5)다.
// 예: VolumetricFogJitterOffset(1, 0, true) = (0.5, 1/3, 0.2).
ROCKS_RENDERER_API Vec3d VolumetricFogJitterOffset(uint32 frame, uint32 sampleIndex,
                                                   bool jitter) noexcept;

// view 하나의 지난 프레임 볼륨 안개 history 값이다(없으면 present 거짓).
struct VolumetricFogHistoryState {
    bool present = false;
    IntVec3 grid;
    Vec3d zParams;
    float preExposure = 1.0f;
};

// history를 이어 쓰는가다(40.5c절 — UE bTemporalHistoryIsValid): 시간 재투영 켬 ∧ 이번 볼륨 켬 ∧
// view history reset 아님 ∧ history 있음 ∧ 격자·Z 분포가 같음.
ROCKS_RENDERER_API bool
VolumetricFogHistoryUsable(const VolumetricFogSettings& settings, const VolumetricFogView& volume,
                           bool historyReset, const VolumetricFogHistoryState& history) noexcept;

// 안개 상수의 시간 칸을 채운다(볼륨이 켜졌을 때만 부른다): jitter 없는 clip → translated world
// 행렬, (view frameIndex, supersample 수 — 시간 재투영 켬이면 설정 snap 값, 아니면 1, 표지, 적분
// 결과 필터 품질 — 43.5g절 BW6a, capture view면 호출자가 0으로 둔다), (history 가중치 — 쓰지
// 않으면 0, 노출 비, 깊이 제약 offset·문턱 — 설정 값), 화면 덮음 UV 비다. 이전 프레임 clip은
// 셰이더가 View 상수(이전 jitter 없는 행렬·카메라 위치)로 만든다.
ROCKS_RENDERER_API void ApplyVolumetricFogTemporalConstants(
    const VolumetricFogSettings& settings, const VolumetricFogView& volume, const RenderView& view,
    bool historyUsable, float historyPreExposure, bool prevConservativeDepth,
    HeightFogConstants& constants) noexcept;

// 깊이 제약(셰이더 VolumetricFogApplyDepthConstraint와 같은 식 — UE ApplyDepthConstraintsToOffset,
// 43.5g절 BW6a)을 적용한 셀 안 z offset이다. depthSlice는 표본 화면 위치의 장면 깊이 slice다.
// 장면 깊이 slice − gridCenterOffsetFromDepth가 표본(cellZ + offsetZ)보다 앞이고 그 차가
// offsetThresholdToAcceptDepthOffset보다 작으면 그만큼 앞으로 당긴다. offset이 음수면 그대로다.
// 예: 표본 10.5, 장면 깊이 slice 9.8(− 0.5 = 9.3 — 차 1.2)은 문턱 1이면 그대로, 1.5면 −0.7이 된다.
ROCKS_RENDERER_API double VolumetricFogConstrainDepthOffset(const VolumetricFogSettings& settings,
                                                            double cellZ, double offsetZ,
                                                            double depthSlice) noexcept;

// 적분 볼륨 표본의 CPU 참조다(셰이더 SampleVolumetricFogFiltered — UE HeightFogCommon.ush
// SampleVolumetricFogFiltered, 43.5g절 BW6a). values는 x 먼저 격자 값, uvw는 [0, 1] 좌표, uvMax는
// xy 상한(격자가 view 밖으로 넘친 몫)이다. 품질 0은 Load 삼선형(clamp), 1은 xy 3차 B-스플라인
// 4탭(z는 uvw 그대로), 2는 xyz 8탭이다(UE처럼 h0.z = uvw.z).
ROCKS_RENDERER_API Vec4d SampleVolumetricFogFilteredReference(Span<const Vec4d> values,
                                                              const IntVec3& grid, const Vec3d& uvw,
                                                              double uvMaxX, double uvMaxY,
                                                              uint32 quality) noexcept;

// Henyey–Greenstein 위상이다(UE HenyeyGreensteinPhase: (1 − g²)/(4π(1 + g² + 2g·cosθ)^1.5)).
ROCKS_RENDERER_API double VolumetricFogPhase(double g, double cosTheta) noexcept;

// 구운 산란광이 쓰는 SH 계수의 수(두 band)다.
inline constexpr uint32 VolumetricFogBakedCoefficientCount = 4;

// 산란 위상의 SH 두 band 계수다(30.7.3절 RL16 — g의 배율은 UE와 같고 HG를 엄밀히 투영한 값은
// 아니다). SH 기저의 순서와 부호이고 direction은
// 카메라에서 셀 쪽 단위 벡터다. g가 양이면 바라보는 쪽에서 오는 빛이 더 밝다.
ROCKS_RENDERER_API Vec4d VolumetricFogBakedPhase(double g, const Vec3d& direction) noexcept;

// 볼륨 라이트맵의 SH 계수(VolumeLightmapSample::shCoefficients — 앞의 넷만 쓴다)가 눈 쪽으로 보내는
// 빛이다. 산란 계수를 곱하기 전이다(셰이더 EvaluateVolumetricFogBaked). 계수가 넷보다 적으면
// Fatal이다.
// 예: EvaluateVolumetricFogBakedLight(sample.shCoefficients, 0.2, ray, 1.0).
ROCKS_RENDERER_API Vec3d EvaluateVolumetricFogBakedLight(Span<const Vec3> shCoefficients, double g,
                                                         const Vec3d& direction,
                                                         double intensity) noexcept;

// height fog 매질의 소멸 계수(1/cm)다(UE MaterialSetupCS: Σ 밀도ᵢ·2^(−falloffᵢ·(z − 높이ᵢ)) × 0.5 ×
// 소멸 배율).
ROCKS_RENDERER_API double VolumetricFogExtinction(const RenderHeightFogDesc& fog,
                                                  double worldZ) noexcept;

// CPU 참조 한 화면 열 입력이다: 카메라 위치, 열 방향(단위), view 전방과의 cos, directional 광원
// 하나(색 × volumetric 배율, 광원 쪽 단위 벡터 — 그림자 없음), sky 산란광, 발광 포함 여부.
// skyLighting은 셰이더 sky 항 값이다(40.5b절 VF2r — skyLightColor × SH 확산(−g·V) × sky 배율,
// 덮어쓰기면 안개 inscattering 색 ÷ 2√π × 배율). 위상 없이 열 전체에 같고, 없으면 0이다.
// 볼륨 머티리얼 상자다(40.5i절 VF5 CPU 참조 — 상수 Volume 머티리얼의 축 정렬 world 상자, 상자 안
// froxel 중심에 산란 = albedo × 소멸, 소멸, 발광을 더한다).
struct VolumetricFogVolumeBox {
    Vec3d center;
    Vec3d halfExtent;
    Vec3d albedo;
    double extinction = 0.0;
    Vec3d emissive;
};

// Volume 머티리얼을 쓰는 sprite 입자 하나다(53.13d절 FU13d CPU 참조 — world 구, 구 안 froxel 중심에
// 상자와 같은 매질을 더한다).
struct VolumetricFogVolumeSphere {
    Vec3d center;
    double radius = 0.0;
    Vec3d albedo;
    double extinction = 0.0;
    Vec3d emissive;
};

// 셀 하나가 볼륨 라이트맵에서 받는 값이다: EvaluateVolumetricFogBakedLight 결과와 보이는 하늘의
// 비율(sky 산란광에 곱한다), directional의 정적 그림자(광원 색에 곱한다)다.
struct VolumetricFogBakedCell {
    Vec3d light;
    double skyVisibility = 1.0;
    double sunVisibility = 1.0;
};

struct VolumetricFogColumnInputs {
    Vec3d cameraLocation;
    Vec3d rayDirection;
    double cosToForward = 1.0;
    Vec3d lightColor;
    Vec3d toLight;
    Vec3d skyLighting;
    bool emissive = true;
    // 지역 안개 볼륨 주입(40.5f절 LFV2 — 없으면 null)이다. intoVolumetricFog가 참이면 slice마다
    // froxel 매질(EvaluateLocalFogVolumeFroxelMedium — 볼륨 발광은 emissive를 따른다)을 더한다.
    const LocalFogVolumeView* localFogVolumes = nullptr;
    // 볼륨 머티리얼 상자(40.5i절 VF5 — 없으면 빈 목록, 발광은 emissive를 따른다)다.
    Span<const VolumetricFogVolumeBox> volumeBoxes;
    // Volume 머티리얼 입자의 구(53.13d절 — 없으면 빈 목록, 발광은 emissive를 따른다)다.
    Span<const VolumetricFogVolumeSphere> volumeSpheres;
    // 볼륨 라이트맵(30.7.3절 RS7e5a)의 셀 값이다. 첫 slice부터이고 모자란 slice는 기본값이다. 셀
    // 자리는 cameraLocation + rayDirection × VolumetricFogDepthFromZSlice(slice + 0.5, zParams) ÷
    // cosToForward다.
    Span<const VolumetricFogBakedCell> bakedCells;
};

// 한 열의 (내산란 rgb, 투과율)을 원평면까지 적분한다(UE FinalIntegrationCS — froxel 중심 표본, 노출
// 전 배율 없음).
ROCKS_RENDERER_API Vec4d
EvaluateVolumetricFogColumn(const RenderHeightFogDesc& fog, const VolumetricFogView& volume,
                            const VolumetricFogColumnInputs& inputs) noexcept;

// 한 열의 적분 값을 view 깊이 viewDepth(cm — 수신점의 view 전방 성분)에서 읽는다. 적용 셰이더
// (CombineVolumetricFog)처럼 slice 좌표 − 0.5에서 이웃 두 slice 누적 값을 선형 보간하고 양 끝은
// 자른다(원평면 너머는 마지막 slice — EvaluateVolumetricFogColumn과 같다).
// 예: 투명 판(view 깊이 600 cm)이 받는 볼륨 안개 — EvaluateVolumetricFogColumnAtDepth(fog, volume,
// inputs, 600.0).
ROCKS_RENDERER_API Vec4d EvaluateVolumetricFogColumnAtDepth(const RenderHeightFogDesc& fog,
                                                            const VolumetricFogView& volume,
                                                            const VolumetricFogColumnInputs& inputs,
                                                            double viewDepth) noexcept;

} // namespace rocks::render
