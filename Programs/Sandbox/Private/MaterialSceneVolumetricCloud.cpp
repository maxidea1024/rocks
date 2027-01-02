#include "../../../Engine/Shaders/Shared/VolumetricCloudNoiseDefinitions.h"
#include "../../../Engine/Shaders/Shared/VolumetricCloudReconstructDefinitions.h"
#include "MaterialSceneVolumetricCloud.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <RenderBase/NoiseTextures.h>
#include <Renderer/SkyAtmosphere.h>
#include <Renderer/VolumetricCloud.h>
#include <stdio.h>
#include <string.h>

// 장면 CL(볼륨 구름 — Docs/Design/Renderer 44.5b절 VC2) 값·CPU 참조다.
namespace sandbox {

namespace {

// 해(광원 쪽 — 위를 보는 run은 바로 위, 기운 run은 비스듬히)와 밝기다.
const rocks::Vec3d SceneClToLight(0.0, 0.0, 1.0);
const rocks::Vec3d SceneClTiltedToLight = rocks::Vec3d(0.6, -0.3, 0.74).TryNormalize().Value();
// 표본마다 대기 투과율 run(44.5f절 VC6f 개정 515)의 낮은 해(고도 약 9°)다. 지면과 구름 높이의 대기
// 투과율이 분명히 달라 지면 조도 참조와 갈린다(기운 해 48°는 차가 허용 안이었다).
const rocks::Vec3d SceneClPerSampleToLight = rocks::Vec3d(0.95, -0.2, 0.15).TryNormalize().Value();
// 카메라 회전(도 — pitch, yaw)이다.
constexpr double SceneClUpPitch = 90.0;
// 표면 run(44.5d절 VC4b3)의 카메라 pitch(곧장 아래)와 표면 강도 0.5 run의 강도다.
constexpr double SceneClDownPitch = -90.0;
constexpr float SceneClHalfSurfaceStrength = 0.5f;
// 표면·정점 run의 구름 그림자 맵 반지름(km — UE ClampMin 1)이다. 기본 150 km면 512 맵 texel이
// 약 586 m라 화면 안 바닥(약 1 km)의 반공간 경계가 흐려진다. 2 km면 texel 약 7.8 m다.
constexpr float SceneClSurfaceShadowExtentKm = 2.0f;
constexpr double SceneClTiltedPitch = 60.0;
constexpr double SceneClTiltedYaw = 30.0;
// 공중 원근 run(44.5f절 VC6a)의 카메라 pitch·yaw(도 — 지평 가까이 본다)다.
constexpr double SceneClAerialPitch = 8.0;
constexpr double SceneClAerialYaw = 30.0;
// 안개 run의 height fog(1/cm — 구름 층 몇 km에서 투과율이 0.3–0.9가 되는 값)와 색이다.
constexpr float SceneClFogDensity = 2.0e-6f;
constexpr float SceneClFogHeightFalloff = 2.0e-6f;
const rocks::Vec3d SceneClFogColor = rocks::Vec3d(0.3, 0.4, 0.5);
// 볼륨 안개 run의 원평면(cm)과 소멸 배율이다: 추적 안 run은 구름 앞(view 깊이 약 0.7–2.7 km)이
// 원평면 앞뒤로 걸리고, 늦은 run은 구름 층(1 km) 앞에서 끝나 해석 안개가 뒤를 잇는다. 배율은 볼륨
// 안개 투과율을 눈에 띄게(약 0.5) 만들어 지역 안개와의 합성 순서가 갈리게 한다.
constexpr float SceneClVolumetricFogTraceDistance = 150000.0f;
constexpr float SceneClVolumetricFogLateDistance = 60000.0f;
constexpr float SceneClVolumetricFogExtinctionScale = 8.0f;
// 지역 안개 볼륨(늦은 run의 카메라와 구름 층 사이 — 볼륨 안개 원평면이 가운데를 지난다)이다.
// 반경·높이 소멸은 coverage 곱으로 합쳐지므로(UE — 둘 다 있어야 보인다) 둘 다 0보다 크게, 높이
// falloff는 UI 하한(1 — 단위 구 안에서 거의 고르다)으로 둔다. 소멸 0.1이면 중심을 지나는 투과율이
// 약 0.005라, 주입 run이 볼륨 안개 원평면 앞 절반을 빼도 남은 뒤 절반으로 합성 순서가 갈린다.
const rocks::Vec3d SceneClLocalFogCenter(30000.0, 0.0, 60000.0);
constexpr double SceneClLocalFogRadius = 30000.0;
constexpr float SceneClLocalFogExtinction = 0.1f;
constexpr float SceneClLocalFogHeightFalloff = 1.0f;
const rocks::Vec3 SceneClLocalFogAlbedo(0.5f, 0.5f, 0.5f);
const rocks::Vec3 SceneClLocalFogEmissive(0.5f, 0.2f, 0.0f);
// 공중 원근 분리 run의 Mie fade·Rayleigh 시작·fade 거리(km — 서로 다른 0 아닌 값으로 fade 칸을
// 본다)다.
constexpr float SceneClAerialMieFadeKm = 3.0f;
constexpr float SceneClAerialRayleighStartKm = 1.0f;
constexpr float SceneClAerialRayleighFadeKm = 1.0f;
constexpr double SceneClDegreesToRadians = 3.14159265358979323846 / 180.0;
constexpr double SceneClLightLevel = 3.0;
// 장면 CS 적용 run의 cloudShadowStrength다(44.5d절 VC4b — 맵 값이 절반이라 자기 그림자도 약해진다).
constexpr float SceneClAppliedShadowStrength = 0.5f;
// 장면 CS 대기 run(44.5d절 VC4b5): 대기 안 카메라 pitch·yaw(도 — 기준 축 Forward가 world +Y라
// local과 world가 다르다), 대기 안·밖 카메라(cm — 장면 E 대기 지면 world z −1 km의 위 0.5 km·70
// km), 대기 광원 1 run의 대기 강도다.
constexpr double SceneClSkyPitch = 20.0;
constexpr double SceneClSkyYaw = 90.0;
const rocks::Vec3d SceneClSkyCamera(0.0, 0.0, -50000.0);
// sky light capture run(44.5d절 VC4b5b)의 프레임 수(구름 없는 첫 프레임 + 구름 프레임)와 cube
// 크기다.
constexpr rocks::uint32 SceneClSkyCaptureFrames = 2;
constexpr rocks::uint32 SceneClSkyCaptureResolution = 32;
const rocks::Vec3d SceneClSpaceCamera(0.0, 0.0, 6900000.0);
constexpr float SceneClSkyLight1AtmosphereStrength = 0.5f;
// sky AO run(44.5e절 VC5b)의 맵 해상도 배율(512 × 0.25 = 128)이다.
constexpr float SceneClSkyAoMapResolutionScale = 0.25f;
// 구름 층(km)이다.
constexpr float SceneClBottomKm = 1.0f;
constexpr float SceneClHeightKm = 1.0f;
// 원본 M_VolumeConstant의 상수(albedo·소멸 1/m·발광)다.
const rocks::Vec3d SceneClAlbedo(0.8, 0.6, 0.4);
constexpr double SceneClExtinction = 0.002;
const rocks::Vec3d SceneClEmissive(0.002, 0.0, 0.0);
// reversed-Z 근평면 장치 깊이와 하늘 깊이(cm — 셰이더처럼 65504 km에서 잘린다)다.
constexpr double SceneClNearDeviceDepth = 1.0;
constexpr double SceneClSkyDepthCm = 1.0e13;
// 대조할 추적 텍셀(상자에서 먼 곳)이다.
constexpr rocks::int32 SceneClTexels[][2] = {{16, 16},   {40, 100}, {100, 40},
                                             {110, 110}, {64, 20},  {20, 64}};
// 상자 가운데 픽셀과 상자 반 폭 안쪽(px)이다.
constexpr rocks::int32 SceneClBoxPixel = 128;
constexpr rocks::int32 SceneClBoxInner = 8;
// 상자에서 먼 하늘 픽셀로 볼 거리(px — 상자 투영 반 폭 약 16 + 추적 텍셀 둘)다.
constexpr rocks::int32 SceneClSkyDistance = 24;
// 하늘 텍셀로 볼 깊이(km — 구름 없음 깊이 65504 근처)다.
constexpr double SceneClSkyTexelDepthKm = 65000.0;
// 기운 run의 격자 텍셀 시작·간격과 최소 대조 수다.
constexpr rocks::int32 SceneClGridStart = 8;
constexpr rocks::int32 SceneClGridStep = 16;
constexpr rocks::uint32 SceneClGridMinCompared = 20;
// 파란 잡음 jitter CPU 복제(Math/ScreenNoise.rsh BlueNoiseScalar, View stateFrameIndex)다.
constexpr rocks::uint32 SceneClBlueNoiseLog2 = 7;
// 시간 run: 재구성 픽셀 홀짝(x + 2y)마다 마지막으로 추적한 프레임(오프셋 순서 (0, 1)·(1, 1)·(1,
// 0)·(0, 0)· (0, 1) — 프레임 0–4)과 격자 간격·최소 대조 수다.
constexpr rocks::uint32 SceneClTemporalLastFrame[4] = {3, 2, 4, 1};
constexpr rocks::int32 SceneClTemporalGridStep = 8;
// 프레임 0–4가 추적한 홀짝(위 오프셋 순서)이다.
constexpr rocks::uint32 SceneClTemporalParity[VolumetricCloudSceneTemporalFrames] = {2, 3, 1, 0, 2};
// history 옮기기의 CPU 참조가 상자에 가려진 추적 텍셀을 건너뛰는 거리(추적 텍셀)다: 네 프레임 동안
// 이웃 하나씩 건너온 값과 첫 프레임의 bilinear 이웃까지다.
constexpr rocks::int32 SceneClHistoryReach = 5;
// 이 깊이(km)를 넘으면 구름 없음이다(셰이더 VolumetricCloudReconstructMaxDepthKm).
constexpr double SceneClHistoryMaxDepthKm = 60000.0;
// 추적 bilinear의 안전 UV 여백(texel — 셰이더 VolumetricCloudReconstructValidTexels)이다.
constexpr double SceneClHistoryValidTexels = 0.51;
constexpr rocks::uint32 SceneClTemporalMinCompared = 200;
constexpr rocks::uint32 SceneClTemporalFrameId = 1;
// 가까운 구름의 history 자르기(44.5g절 VC8c 10)의 CPU 복제다: 마지막 프레임(4)이 추적한 하위 자리,
// 그 직전 프레임이 추적한 홀짝, 이웃 거리 감쇠·깊이 상대 차(셰이더 NearFalloff·NearRelativeDelta),
// 허용 오차(셰이더 float·RGBA16Float 반올림)와 history가 폭 밖이라 잘려야 하는 텍셀 비율 하한이다.
constexpr rocks::int32 SceneClNearLastOffset[2] = {0, 1};
constexpr rocks::uint32 SceneClNearPreviousParity = 0;
constexpr double SceneClNearFalloff = 1.5;
// 이번에 추적한 자리가 새 표본을 섞는 몫이다(셰이더 VolumetricCloudReconstructNearSampleWeight).
constexpr double SceneClNearSampleWeight = 0.3;
constexpr double SceneClNearRelativeDelta = 0.1;
constexpr double SceneClNearRelativeTolerance = 2.0e-3;
constexpr double SceneClNearAbsoluteTolerance = 1.0e-4;
constexpr double SceneClNearMinClampedRatio = 0.1;
// history는 bilinear로 읽는다: 정지 카메라라 텍셀 중심이지만 하드웨어의 표본 자리는 텍셀의 1/256
// 단위라 축마다 그만큼 이웃 값이 섞일 수 있다. 두 run은 이웃의 history가 다르다(한쪽만 자른다).
constexpr double SceneClHistorySubtexel = 2.0 / 256.0;
// 층 경계 표본의 jitter 여유(step 비율 — GPU float 고도 오차 약 0.4 m를 덮는다)와 층 경계 자리
// 상한(대조한 수의 비율)이다. 가까운 칸은 여러 자리에서 읽으므로 자리 수를 곱해
// 쓴다(SceneClEdgeJitter).
constexpr double SceneClBoundaryJitter = 0.01;
constexpr double SceneClMaxBoundaryRatio = 0.02;
// 상자 안 텍셀의 구름 없음 값 허용 오차와 깊이 버퍼 거리 상대 오차(장면 픽셀 넷 가운데
// checkerboard가 고른 하나의 거리 — 가운데 광선과 1% 안팎)다.
constexpr double SceneClBoxColorTolerance = 1.0e-3;
constexpr double SceneClBoxDepthRelativeTolerance = 0.02;
// 대조 허용 오차(RGBA16Float — 상대 2%, 절대 2e-3), 깊이(km — RG16Float), 같음 허용 오차,
// 합성(bilinear 업샘플 — 상대 5%)이다.
constexpr double SceneClRelativeTolerance = 0.02;
// 표본마다 run 판별(44.5f절 개정 516): 구름 텍셀 수 하한과 B/R 비 평균 상대 오차의 맞음·갈림
// 문턱이다.
constexpr rocks::uint32 SceneClPerSampleMinCloudy = 8;
constexpr double SceneClPerSampleRatioMatch = 0.1;
constexpr double SceneClPerSampleRatioDiffer = 0.25;
constexpr double SceneClAbsoluteTolerance = 2.0e-3;
constexpr double SceneClDepthToleranceKm = 0.01;
constexpr double SceneClSameTolerance = 1.0e-3;
constexpr double SceneClComposeRelativeTolerance = 0.05;
constexpr double SceneClKmToCm = 100000.0;
// 불투명 그림자 run(44.5d절 VC4b2): 그림자 거리(cm — 층 꼭대기 2 km를 덮는다)·단 수, 격자 시작·
// 간격, 해석 상자 여유(cm — 그림자 atlas texel 약 4 m의 여섯 배), 그림자가 분명한 텍셀의 밝기
// 비율(그림자 없는 참조 대비 — 시험 머티리얼의 빨강 방출이 없는 초록 채널로 잰다)이다.
constexpr double SceneClOpaqueShadowDistanceCm = 300000.0;
constexpr rocks::uint32 SceneClOpaqueShadowCascades = 2;
constexpr rocks::int32 SceneClOpaqueGridStart = 4;
constexpr rocks::int32 SceneClOpaqueGridStep = 8;
constexpr double SceneClOpaqueMarginCm = 2500.0;
constexpr double SceneClOpaqueShadowedRatio = 0.95;

double SceneClHalfAt(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

rocks::Vec4d SceneClRgba(const rocks::Array<rocks::uint8>& bytes, rocks::int32 width,
                         rocks::int32 x, rocks::int32 y) noexcept {
    const rocks::usize pixel = static_cast<rocks::usize>(y) * width + x;
    return rocks::Vec4d(SceneClHalfAt(bytes, pixel * 4), SceneClHalfAt(bytes, pixel * 4 + 1),
                        SceneClHalfAt(bytes, pixel * 4 + 2), SceneClHalfAt(bytes, pixel * 4 + 3));
}

rocks::Vec2d SceneClRg(const rocks::Array<rocks::uint8>& bytes, rocks::int32 width, rocks::int32 x,
                       rocks::int32 y) noexcept {
    const rocks::usize pixel = static_cast<rocks::usize>(y) * width + x;
    return rocks::Vec2d(SceneClHalfAt(bytes, pixel * 2), SceneClHalfAt(bytes, pixel * 2 + 1));
}

bool SceneClSameBytes(const rocks::Array<rocks::uint8>& left,
                      const rocks::Array<rocks::uint8>& right) noexcept {
    return left.Size() == right.Size() &&
           (left.Size() == 0 || memcmp(left.Data(), right.Data(), left.Size()) == 0);
}

// 장면 픽셀 위치(픽셀 중심이 아닐 수 있다)의 광선이다(셰이더와 같다 — 근평면 점).
rocks::Vec3d SceneClRay(const rocks::render::RenderView& view, double pixelX,
                        double pixelY) noexcept {
    const double ndcX = pixelX / view.renderSize.x * 2.0 - 1.0;
    const double ndcY = 1.0 - pixelY / view.renderSize.y * 2.0;
    const rocks::Vec4d nearPoint = view.clipToTranslatedWorld.TransformVector4(
        rocks::Vec4d(ndcX, ndcY, SceneClNearDeviceDepth, 1.0));
    return rocks::Vec3d(nearPoint.x / nearPoint.w, nearPoint.y / nearPoint.w,
                        nearPoint.z / nearPoint.w)
        .TryNormalize()
        .Value();
}

// 추적 픽셀 (x, y)의 파란 잡음 jitter다(셰이더와 같다): 추적 텍셀로 읽은 테이블 값 (byte + 0.5) /
// 256을 첫 프레임 + frameIndex번의 폭만큼 옮겨 [0, 1)로 되돌린다(44.5g절 VC8c 18).
double SceneClJitter(const VolumetricCloudSceneReadback& run, rocks::int32 x, rocks::int32 y,
                     rocks::uint32 frameIndex) noexcept {
    const rocks::uint32 frame = static_cast<rocks::uint32>(run.firstFrame + frameIndex);
    const rocks::uint32 mask = (1u << SceneClBlueNoiseLog2) - 1u;
    const rocks::uint32 texelX = static_cast<rocks::uint32>(x) & mask;
    const rocks::uint32 texelY = static_cast<rocks::uint32>(y) & mask;
    const rocks::uint8 byte =
        rocks::render::BlueNoise2DTexels()[texelY * rocks::render::BlueNoise2DExtent + texelX];
    const double shift = ((frame * VOLUMETRIC_CLOUD_TRACE_NOISE_STEP) >> 16) / 65536.0;
    const double moved = (byte + 0.5) / 256.0 + shift;
    return moved < 1.0 ? moved : moved - 1.0;
}

// 장면 픽셀 위치의 광선을 clip 행렬 없이 만든다: 회전 기저(UE FRotationMatrix 축 — roll 0)와
// tan(FOV/2)다. 추적 좌표의 반 픽셀·Y 뒤집힘을 잡는다.
rocks::Vec3d SceneClBasisRay(const VolumetricCloudSceneReadback& run, double pixelX,
                             double pixelY) noexcept {
    const rocks::Rotator<double> rotation = VolumetricCloudSceneRotation(run.mode);
    const double pitch = rotation.pitch * SceneClDegreesToRadians;
    const double yaw = rotation.yaw * SceneClDegreesToRadians;
    const double cp = rocks::math::Cos(pitch);
    const double sp = rocks::math::Sin(pitch);
    const double cy = rocks::math::Cos(yaw);
    const double sy = rocks::math::Sin(yaw);
    const rocks::Vec3d forward(cp * cy, cp * sy, sp);
    const rocks::Vec3d right(-sy, cy, 0.0);
    const rocks::Vec3d up(-sp * cy, -sp * sy, cp);
    const double ndcX = pixelX / run.view.renderSize.x * 2.0 - 1.0;
    const double ndcY = 1.0 - pixelY / run.view.renderSize.y * 2.0;
    return (forward + right * (ndcX * run.view.tanHalfFov[0]) +
            up * (ndcY * run.view.tanHalfFov[1]))
        .TryNormalize()
        .Value();
}

// origin에서 direction으로 나간 반직선이 축 정렬 상자(center, 반 크기 half)에 닿는 거리(cm —
// 닿지 않으면 음수)다(slab 시험).
double SceneClBoxAlongCm(const rocks::Vec3d& origin, const rocks::Vec3d& direction,
                         const rocks::Vec3d& center, double half) noexcept {
    const double from[3] = {origin.x, origin.y, origin.z};
    const double dir[3] = {direction.x, direction.y, direction.z};
    const double middle[3] = {center.x, center.y, center.z};
    double tNear = 0.0;
    double tFar = 1.0e30;
    for (int axis = 0; axis < 3; ++axis) {
        const double low = middle[axis] - half;
        const double high = middle[axis] + half;
        if (rocks::math::Abs(dir[axis]) < 1.0e-12) {
            if (from[axis] < low || from[axis] > high) {
                return -1.0;
            }

            continue;
        }

        const double t0 = (low - from[axis]) / dir[axis];
        const double t1 = (high - from[axis]) / dir[axis];
        tNear = rocks::math::Max(tNear, rocks::math::Min(t0, t1));
        tFar = rocks::math::Min(tFar, rocks::math::Max(t0, t1));
    }

    return tNear <= tFar ? tNear : -1.0;
}

// 카메라(원점)에서 나간 광선이 가림 상자(축 정렬)에 닿는 거리(cm — 닿지 않으면 음수)다(slab 시험).
double SceneClBoxDistanceCm(const rocks::Vec3d& direction) noexcept;

// 카메라(원점)에서 나간 광선이 가림 상자(축 정렬)에 닿는가다(slab 시험).
bool SceneClHitsBox(const rocks::Vec3d& direction) noexcept {
    return SceneClBoxDistanceCm(direction) >= 0.0;
}

double SceneClBoxDistanceCm(const rocks::Vec3d& direction) noexcept {
    return SceneClBoxAlongCm(rocks::Vec3d(0.0, 0.0, 0.0), direction, VolumetricCloudSceneBoxCenter,
                             VolumetricCloudSceneBoxHalf);
}

// 그림자 상자 해석 가시도의 문맥이다(44.5d절 VC4b2): 광원 쪽 단위 방향과 상자 반 크기(cm — 여유를
// 빼거나 더한 값)다.
struct SceneClOpaqueCaster {
    rocks::Vec3d toLight;
    double half = 0.0;
};

// 표본에서 해 쪽으로 나간 반직선이 그림자 상자에 닿으면 0, 아니면 1이다(카메라가 원점이라
// translated 위치가 world 위치다).
double SceneClOpaqueVisibility(const rocks::Vec3d& translatedCm, const void* context) noexcept {
    const SceneClOpaqueCaster& caster = *static_cast<const SceneClOpaqueCaster*>(context);
    return SceneClBoxAlongCm(translatedCm, caster.toLight, VolumetricCloudSceneCasterCenter,
                             caster.half) >= 0.0
               ? 0.0
               : 1.0;
}

// 추적 대조의 광원 투과율 방식과 ShadowMap 콜백·문맥, 불투명 그림자 콜백·문맥이다(44.5d절 VC4b·
// VC4b2 — 기본은 ray march, 불투명 그림자 없음).
struct SceneClTransmittance {
    rocks::render::VolumetricCloudLightTransmittance mode =
        rocks::render::VolumetricCloudLightTransmittance::RayMarch;
    rocks::render::VolumetricCloudShadowOpticalDepthFunction opticalDepth = nullptr;
    const void* context = nullptr;
    rocks::render::VolumetricCloudOpaqueShadowFunction opaqueShadow = nullptr;
    const void* opaqueContext = nullptr;
    // 대기 몫(44.5f절 VC6f): 층의 대기(없으면 대기 없는 층), 표본마다 대기 투과율 콜백·문맥, 해
    // 조도 배율(지면 조도 참조 — 지면 투과율)이다.
    const rocks::render::RenderSkyAtmosphereDesc* atmosphere = nullptr;
    rocks::render::VolumetricCloudAtmosphereTransmittanceFunction atmosphereTransmittance = nullptr;
    const void* atmosphereContext = nullptr;
    rocks::Vec3d lightScale{1.0, 1.0, 1.0};
};

// 표본마다 대기 투과율 문맥이다(44.5f절 VC6f): run 대기, 그 CPU 투과율 LUT, 해 방향이다.
struct SceneClAtmosphereContext {
    const rocks::render::RenderSkyAtmosphereDesc* atmosphere = nullptr;
    rocks::Span<const float> lut;
    rocks::Vec3d toLight;
};

rocks::Vec3d SceneClAtmosphereTransmittance(rocks::uint32 light,
                                            const rocks::Vec3d& planetPositionKm,
                                            const void* context) noexcept {
    (void)light;
    const SceneClAtmosphereContext& atmosphere =
        *static_cast<const SceneClAtmosphereContext*>(context);
    return rocks::render::ComputeSkyAtmosphereTransmittance(*atmosphere.atmosphere, atmosphere.lut,
                                                            planetPositionKm, atmosphere.toLight);
}

// 광선의 CPU 층 참조에 넣는 값이다: 카메라 cameraCm, reflection이면 반사 표본 수(44.5f절 VC6c2 —
// capture view)다. orthographic이면 cameraCm은 픽셀 근평면 점이고 먼 평면이 orthoFarPlaneCm이다
// (VC6e).
rocks::render::VolumetricCloudLayerReferenceInput
SceneClReferenceInput(VolumetricCloudSceneMode mode, const rocks::Vec3d& cameraCm, bool reflection,
                      const rocks::Vec3d& direction, double jitter,
                      const SceneClTransmittance& transmittance, bool orthographic = false,
                      double orthoFarPlaneCm = 0.0) noexcept {
    rocks::render::RenderVolumetricCloudDesc cloud = VolumetricCloudSceneCloud();
    rocks::render::VolumetricCloudSettings settings;
    settings.nearSampleSpacing = VolumetricCloudSceneNearSampleSpacing(mode);
    rocks::render::VolumetricCloudLayerReferenceInput input;
    input.layer = rocks::render::VolumetricCloudLayerOf(
        cloud, transmittance.atmosphere != nullptr ? *transmittance.atmosphere
                                                   : rocks::render::RenderSkyAtmosphereDesc{});
    input.cameraKm = cameraCm * (1.0 / SceneClKmToCm);
    input.direction = direction;
    input.jitter = jitter;
    input.depthCm = SceneClSkyDepthCm;
    input.orthographic = orthographic;
    input.orthoFarPlaneCm = orthoFarPlaneCm;
    input.settings = settings;
    input.sampleCountMax =
        rocks::render::VolumetricCloudSampleCountMax(settings, cloud, reflection);
    input.nearSampleSpacingCm =
        rocks::render::VolumetricCloudNearSampleSpacingCm(settings, reflection);
    input.shadowSampleCount =
        rocks::render::VolumetricCloudShadowSampleCount(settings, cloud, reflection);
    input.shadowTracingDistanceCm =
        static_cast<double>(cloud.shadowTracingDistanceKm) * SceneClKmToCm;
    input.stopTracingTransmittanceThreshold = cloud.stopTracingTransmittanceThreshold;
    input.extinction = rocks::Vec3d(SceneClExtinction, SceneClExtinction, SceneClExtinction);
    input.albedo = SceneClAlbedo;
    input.emissive = SceneClEmissive;
    input.lights[0].enabled = true;
    input.lights[0].toLight = VolumetricCloudSceneSun(mode).direction;
    input.lights[0].illuminance =
        rocks::Vec3d(SceneClLightLevel, SceneClLightLevel, SceneClLightLevel) *
        transmittance.lightScale;
    input.lights[0].rawIlluminance = input.lights[0].illuminance;
    // 대기 몫(44.5f절 VC6f): 표본마다 대기 투과율과 지면 run의 지면 기여다.
    input.atmosphereTransmittance = transmittance.atmosphereTransmittance;
    input.atmosphereTransmittanceContext = transmittance.atmosphereContext;
    input.groundContribution = mode == VolumetricCloudSceneMode::CloudGround;
    input.groundAlbedo = cloud.groundAlbedo;
    input.skyLightBottomVisibility = 1.0 - static_cast<double>(cloud.skyLightCloudBottomOcclusion);
    input.lightTransmittance = transmittance.mode;
    input.shadowOpticalDepth = transmittance.opticalDepth;
    input.shadowContext = transmittance.context;
    input.opaqueShadow = transmittance.opaqueShadow;
    input.opaqueShadowContext = transmittance.opaqueContext;
    return input;
}

// SceneClReferenceInput의 CPU 층 참조다.
rocks::render::VolumetricCloudLayerReferenceResult
SceneClExpectedFrom(VolumetricCloudSceneMode mode, const rocks::Vec3d& cameraCm, bool reflection,
                    const rocks::Vec3d& direction, double jitter,
                    const SceneClTransmittance& transmittance, bool orthographic = false,
                    double orthoFarPlaneCm = 0.0) noexcept {
    return rocks::render::EvaluateVolumetricCloudLayerReference(
        SceneClReferenceInput(mode, cameraCm, reflection, direction, jitter, transmittance,
                              orthographic, orthoFarPlaneCm));
}

// 층 경계에 걸린 표본을 가르려고 jitter를 옮기는 폭이다. 추적은 가까운 칸을 여러 자리로 나눠 읽고
// (VolumetricCloudNearPartCount — 이 장면에서는 여덟), jitter를 옮긴 만큼은 칸이 아니라 자리의
// 길이에 곱해진다. 자리 수를 곱해야 나누지 않을 때와 같은 거리(약 1.6 m)를 옮겨 GPU float의 고도
// 오차(약 0.4 m)를 덮는다. 곱하지 않으면 약 0.2 m라 GPU와 CPU가 경계의 자리 하나를 다르게 본 텍셀을
// 틀린 값으로 센다. 자리 수는 카메라에 가까울수록 많으므로 첫 표본의 것을 쓴다.
double SceneClEdgeJitter(const rocks::render::VolumetricCloudLayerReferenceInput& input) noexcept {
    const rocks::render::VolumetricCloudTraceRange range =
        rocks::render::ComputeVolumetricCloudTraceRange(input.layer, input.cameraKm,
                                                        input.direction, true, input.depthCm,
                                                        input.orthographic, input.orthoFarPlaneCm);
    if (!range.trace) {
        return SceneClBoundaryJitter;
    }

    const double lengthCm = range.tMaxCm - range.tMinCm;
    const rocks::render::VolumetricCloudSampleCounts counts =
        rocks::render::VolumetricCloudSampleCount(lengthCm, input.settings, input.sampleCountMax);
    const double stepCm = lengthCm / static_cast<double>(counts.evaluated);
    return SceneClBoundaryJitter *
           rocks::render::VolumetricCloudNearPartCount(range.tMinCm + input.jitter * stepCm, stepCm,
                                                       input.nearSampleSpacingCm);
}

// 추적 텍셀의 CPU 참조다(주 view 카메라, 광선은 주어진 것).
rocks::render::VolumetricCloudLayerReferenceResult
SceneClExpectedAlong(const VolumetricCloudSceneReadback& run, const rocks::Vec3d& direction,
                     double jitter, const SceneClTransmittance& transmittance) noexcept {
    return SceneClExpectedFrom(run.mode, run.view.cameraLocation, false, direction, jitter,
                               transmittance);
}

// 추적 텍셀의 층 경계 jitter 폭이다(SceneClEdgeJitter).
double SceneClEdgeAlong(const VolumetricCloudSceneReadback& run, const rocks::Vec3d& direction,
                        double jitter, const SceneClTransmittance& transmittance) noexcept {
    return SceneClEdgeJitter(SceneClReferenceInput(run.mode, run.view.cameraLocation, false,
                                                   direction, jitter, transmittance));
}

bool SceneClNear(double actual, double expected, double relative, double absolute) noexcept {
    return rocks::math::Abs(actual - expected) <= absolute + relative * rocks::math::Abs(expected);
}

// 색이 두 참조 사이인가다(rgb는 아래 참조 − 허용 이상·위 참조 + 허용 이하, 투과율은 위 참조와 같음
// — 44.5d절 VC4b2).
bool SceneClBetweenColor(const rocks::Vec4d& actual, const rocks::Vec4d& lower,
                         const rocks::Vec4d& upper, double relative, double absolute) noexcept;

bool SceneClNearColor(const rocks::Vec4d& actual, const rocks::Vec4d& expected, double relative,
                      double absolute) noexcept {
    return SceneClNear(actual.x, expected.x, relative, absolute) &&
           SceneClNear(actual.y, expected.y, relative, absolute) &&
           SceneClNear(actual.z, expected.z, relative, absolute) &&
           SceneClNear(actual.w, expected.w, relative, absolute);
}

bool SceneClBetweenColor(const rocks::Vec4d& actual, const rocks::Vec4d& lower,
                         const rocks::Vec4d& upper, double relative, double absolute) noexcept {
    const double values[3] = {actual.x, actual.y, actual.z};
    const double lows[3] = {lower.x, lower.y, lower.z};
    const double highs[3] = {upper.x, upper.y, upper.z};
    bool inside = SceneClNear(actual.w, upper.w, relative, absolute);
    for (int channel = 0; channel < 3; ++channel) {
        inside = inside &&
                 values[channel] >=
                     lows[channel] - absolute - relative * rocks::math::Abs(lows[channel]) &&
                 values[channel] <=
                     highs[channel] + absolute + relative * rocks::math::Abs(highs[channel]);
    }

    return inside;
}

// 장면 픽셀 2 × 2 블록(왼쪽 위 2x, 2y — 1/2 깊이 texel 하나)의 광선이 모두 상자에 닿으면 가운데
// 광선의 상자 거리(km), 아니면 음수다.
double SceneClBlockBoxKm(const VolumetricCloudSceneReadback& run, rocks::int32 x,
                         rocks::int32 y) noexcept {
    for (rocks::int32 corner = 0; corner < 4; ++corner) {
        if (!SceneClHitsBox(
                SceneClBasisRay(run, x * 2.0 + (corner % 2) + 0.5, y * 2.0 + (corner / 2) + 0.5))) {
            return -1.0;
        }
    }

    return SceneClBoxDistanceCm(SceneClBasisRay(run, x * 2.0 + 1.0, y * 2.0 + 1.0)) / SceneClKmToCm;
}

// 상자 안 텍셀(블록 광선이 모두 상자)이 구름 없음 (0, 0, 0, 1)이고 깊이 버퍼 거리가 상자 거리인지
// 센다(추적 좌표가 한두 픽셀 어긋나면 가장자리 텍셀이 하늘이 된다 — 44.5c절 개정 424). 크기 size의
// 텍스처 전부를 본다. closest면(min/max 갈래 — 44.5g절 VC8c) color는 closest 색이고 depth는 깊이
// 넷(RGBA16Float)이라 closest 깊이(z — 1/4 블록에서 가장 가까운 상자 점)를 본다.
bool SceneClBoxTexelsMatch(const VolumetricCloudSceneReadback& run,
                           const rocks::Array<rocks::uint8>& color,
                           const rocks::Array<rocks::uint8>& depth, const rocks::IntVec2& size,
                           rocks::uint32& inside, bool closest = false) noexcept {
    bool matches = true;
    for (rocks::int32 y = 0; y < size.y; ++y) {
        for (rocks::int32 x = 0; x < size.x; ++x) {
            const double boxKm = SceneClBlockBoxKm(run, x, y);
            if (boxKm < 0.0) {
                continue;
            }

            ++inside;
            const rocks::Vec4d actual = SceneClRgba(color, size.x, x, y);
            const double depthKm =
                closest ? SceneClRgba(depth, size.x, x, y).z : SceneClRg(depth, size.x, x, y).y;
            const bool ok = SceneClNearColor(actual, rocks::Vec4d(0.0, 0.0, 0.0, 1.0), 0.0,
                                             SceneClBoxColorTolerance) &&
                            SceneClNear(depthKm, boxKm, SceneClBoxDepthRelativeTolerance, 0.0);
            if (!ok && matches) {
                printf("    scene CL box texel (%d, %d): (%.5f, %.5f, %.5f, %.5f) depth %.4f km, "
                       "box %.4f km\n",
                       x, y, actual.x, actual.y, actual.z, actual.w, depthKm, boxKm);
            }

            matches = matches && ok;
        }
    }

    return matches;
}

// 추적 결과 하나의 대조 결과다: 맞음, 층 경계(표본 하나가 층 경계에 걸려 GPU float과 CPU double의
// 층 안팎 판정이 갈리는 자리 — 대조하지 않고 센다), 틀림.
enum class SceneClOutcome : rocks::uint8 {
    Match,
    Boundary,
    Mismatch
};

// actual을 expected 쪽으로 slack만큼 당긴 값이다. 차이가 slack 안이면 expected다.
double SceneClWithin(double actual, double expected, double slack) noexcept {
    const double gap = actual - expected;
    return actual - rocks::math::Clamp(gap, -slack, slack);
}

// 추적 결과 하나를 CPU 참조와 대조한다. jitter에서 맞지 않으면 jitter ± SceneClEdgeAlong(경계
// 표본이 층 밖으로 나가는 쪽)에서도 보고, 그래도 맞지 않는데 세 참조의 투과율이 서로 다르면(표본
// 하나가 경계에서 step의 1% 안) 층 경계다. expected는 jitter 그대로의 참조다. moved는 추적 뒤에
// 재구성이 옮긴 양이다(44.5g절 VC8c 15 — 참조에 더해 대조한다). slack은 층 경계에 걸린 이웃 때문에
// 옮긴 양이 달라질 수 있는 폭이다(SceneClHistoryTexel::movedSlack).
SceneClOutcome
SceneClCompareAlong(const VolumetricCloudSceneReadback& run, const rocks::Vec3d& direction,
                    double jitter, const rocks::Vec4d& actual, const rocks::Vec2d& actualDepth,
                    double depthRelative, const SceneClTransmittance& transmittance,
                    rocks::render::VolumetricCloudLayerReferenceResult& expected,
                    const rocks::Vec4d& moved = rocks::Vec4d(0.0, 0.0, 0.0, 0.0),
                    const rocks::Vec4d& slack = rocks::Vec4d(0.0, 0.0, 0.0, 0.0)) noexcept {
    const double edge = SceneClEdgeAlong(run, direction, jitter, transmittance);
    const double offsets[] = {0.0, -edge, edge};
    expected = SceneClExpectedAlong(run, direction, jitter, transmittance);
    bool boundary = false;
    for (const double offset : offsets) {
        // 0 아래·1 위로 옮기면 경계 표본이 층 밖으로 나간다(GPU float 판정과 같은 경우).
        const rocks::render::VolumetricCloudLayerReferenceResult candidate =
            SceneClExpectedAlong(run, direction, jitter + offset, transmittance);
        const rocks::Vec4d reference = candidate.color + moved;
        const rocks::Vec4d close(SceneClWithin(actual.x, reference.x, slack.x),
                                 SceneClWithin(actual.y, reference.y, slack.y),
                                 SceneClWithin(actual.z, reference.z, slack.z),
                                 SceneClWithin(actual.w, reference.w, slack.w));
        if (SceneClNearColor(close, reference, SceneClRelativeTolerance,
                             SceneClAbsoluteTolerance) &&
            SceneClNear(actualDepth.x, candidate.depthKm.x, depthRelative,
                        SceneClDepthToleranceKm)) {
            return SceneClOutcome::Match;
        }

        boundary = boundary || !SceneClNear(candidate.color.w, expected.color.w,
                                            SceneClRelativeTolerance, SceneClAbsoluteTolerance);
    }

    return boundary ? SceneClOutcome::Boundary : SceneClOutcome::Mismatch;
}

// 이웃 추적 텍셀의 거리 가중 평균 ± 표준편차다(셰이더 VolumetricCloudReconstructGatherNear의 색).
struct SceneClNearRange {
    double low[4] = {};
    double high[4] = {};
};

SceneClNearRange SceneClGatherNear(const VolumetricCloudSceneReadback& run, rocks::int32 x,
                                   rocks::int32 y) noexcept {
    const rocks::int32 traceX = x / 2;
    const rocks::int32 traceY = y / 2;
    const rocks::Vec4d center = SceneClRgba(run.cloudDepthMinMax, run.traceSize.x, traceX, traceY);
    const double fromX = (x - traceX * 2 - SceneClNearLastOffset[0]) / 2.0;
    const double fromY = (y - traceY * 2 - SceneClNearLastOffset[1]) / 2.0;
    double total = 0.0;
    double sum[4] = {};
    double squares[4] = {};
    for (rocks::int32 stepY = -1; stepY <= 1; ++stepY) {
        for (rocks::int32 stepX = -1; stepX <= 1; ++stepX) {
            const rocks::int32 nx = rocks::math::Clamp(traceX + stepX, 0, run.traceSize.x - 1);
            const rocks::int32 ny = rocks::math::Clamp(traceY + stepY, 0, run.traceSize.y - 1);
            const rocks::Vec4d depth = SceneClRgba(run.cloudDepthMinMax, run.traceSize.x, nx, ny);
            if (rocks::math::Abs(depth.z - center.z) > center.z * SceneClNearRelativeDelta ||
                rocks::math::Abs(depth.w - center.w) > center.w * SceneClNearRelativeDelta) {
                continue;
            }

            const double toX = fromX - stepX;
            const double toY = fromY - stepY;
            const double weight =
                rocks::platform::PlatformMath::Exp(-SceneClNearFalloff * (toX * toX + toY * toY));
            const rocks::Vec4d color = SceneClRgba(run.cloudColor, run.traceSize.x, nx, ny);
            const double values[4] = {color.x, color.y, color.z, color.w};
            for (int channel = 0; channel < 4; ++channel) {
                sum[channel] += values[channel] * weight;
                squares[channel] += values[channel] * values[channel] * weight;
            }

            total += weight;
        }
    }

    SceneClNearRange range;
    for (int channel = 0; channel < 4; ++channel) {
        const double mean = sum[channel] / total;
        const double deviation = rocks::platform::PlatformMath::Sqrt(
            rocks::math::Max(squares[channel] / total - mean * mean, 0.0));
        range.low[channel] = mean - deviation;
        range.high[channel] = mean + deviation;
    }

    return range;
}

// 시간 run의 재구성 텍셀 하나의 CPU 참조다: 그 자리를 마지막으로 추적한 값(traced)과, 그 뒤
// 프레임이 이웃의 밝기 변화만큼 옮긴 값(color — 44.5g절 VC8c 15), 앞 깊이다.
// 층의 끝에 걸린 표본은 GPU(float)와 CPU(double)가 층 안팎을 다르게 볼 수 있다. 표본이 열 개
// 안팎이라 하나가 빠지면 투과율이 크게 달라지고, history를 옮길 때 그 차이가 이웃으로 번진다.
// tracedSlack과 movedSlack은 traced와 옮긴 양이 그 때문에 달라질 수 있는 폭이다.
struct SceneClHistoryTexel {
    rocks::Vec4d traced;
    rocks::Vec4d color;
    // 해가 밝아지지 않았다면(VolumetricCloudSceneReadback::brightens) 추적했을 값이다.
    rocks::Vec4d steady;
    rocks::Vec4d tracedSlack;
    rocks::Vec4d movedSlack;
    double frontKm = 0.0;
};

// 프레임 하나의 추적 텍셀 CPU 참조다.
struct SceneClTraceTexel {
    rocks::Vec4d color;
    rocks::Vec4d steady;
    rocks::Vec4d slack;
    double frontKm = 0.0;
};

rocks::Vec4d SceneClAbs(const rocks::Vec4d& value) noexcept {
    return rocks::Vec4d(rocks::math::Abs(value.x), rocks::math::Abs(value.y),
                        rocks::math::Abs(value.z), rocks::math::Abs(value.w));
}

// 시간 run의 프레임 frame이 쓴 해의 밝기(마지막 프레임 대비)다.
double SceneClFrameLight(const VolumetricCloudSceneReadback& run, rocks::uint32 frame) noexcept {
    return run.brightens && frame + 1 < VolumetricCloudSceneTemporalFrames
               ? VolumetricCloudSceneDimLight
               : 1.0;
}

SceneClTransmittance SceneClFrameTransmittance(const VolumetricCloudSceneReadback& run,
                                               rocks::uint32 frame) noexcept {
    const double light = SceneClFrameLight(run, frame);
    SceneClTransmittance transmittance;
    transmittance.lightScale = rocks::Vec3d(light, light, light);
    return transmittance;
}

// 프레임 frame이 추적한 텍셀 하나의 참조다.
SceneClTraceTexel SceneClTraceReference(const VolumetricCloudSceneReadback& run,
                                        const rocks::Vec3d& direction, double jitter,
                                        rocks::uint32 frame) noexcept {
    const SceneClTransmittance transmittance = SceneClFrameTransmittance(run, frame);
    const rocks::render::VolumetricCloudLayerReferenceResult expected =
        SceneClExpectedAlong(run, direction, jitter, transmittance);
    SceneClTraceTexel texel;
    texel.color = expected.color;
    texel.frontKm = expected.depthKm.x;
    texel.steady = SceneClFrameLight(run, frame) == 1.0
                       ? expected.color
                       : SceneClExpectedAlong(run, direction, jitter, SceneClTransmittance{}).color;
    const double edge = SceneClEdgeAlong(run, direction, jitter, transmittance);
    const double offsets[] = {-edge, edge};
    for (const double offset : offsets) {
        const rocks::Vec4d other =
            SceneClExpectedAlong(run, direction, jitter + offset, transmittance).color;
        if (!SceneClNear(other.w, expected.color.w, SceneClRelativeTolerance,
                         SceneClAbsoluteTolerance)) {
            const rocks::Vec4d gap = SceneClAbs(other - expected.color);
            texel.slack = rocks::Vec4d(
                rocks::math::Max(texel.slack.x, gap.x), rocks::math::Max(texel.slack.y, gap.y),
                rocks::math::Max(texel.slack.z, gap.z), rocks::math::Max(texel.slack.w, gap.w));
        }
    }

    return texel;
}

// 첫 프레임(history 없음)의 재구성 텍셀이다: 추적 텍셀 넷의 bilinear다.
SceneClHistoryTexel SceneClFirstHistory(const rocks::Array<SceneClTraceTexel>& trace,
                                        const rocks::IntVec2& traceSize, rocks::int32 x,
                                        rocks::int32 y) noexcept {
    const double u = rocks::math::Clamp((x + 0.5) * 0.5, SceneClHistoryValidTexels,
                                        traceSize.x - SceneClHistoryValidTexels) -
                     0.5;
    const double v = rocks::math::Clamp((y + 0.5) * 0.5, SceneClHistoryValidTexels,
                                        traceSize.y - SceneClHistoryValidTexels) -
                     0.5;
    const rocks::int32 left = static_cast<rocks::int32>(u);
    const rocks::int32 top = static_cast<rocks::int32>(v);
    SceneClHistoryTexel texel;
    for (rocks::int32 corner = 0; corner < 4; ++corner) {
        const rocks::int32 stepX = corner % 2;
        const rocks::int32 stepY = corner / 2;
        const double weight =
            (stepX == 1 ? u - left : 1.0 - (u - left)) * (stepY == 1 ? v - top : 1.0 - (v - top));
        const rocks::int32 tx = rocks::math::Min(left + stepX, traceSize.x - 1);
        const rocks::int32 ty = rocks::math::Min(top + stepY, traceSize.y - 1);
        const SceneClTraceTexel& sample = trace[static_cast<rocks::usize>(ty) * traceSize.x + tx];
        texel.color = texel.color + sample.color * weight;
        texel.steady = texel.steady + sample.steady * weight;
        texel.tracedSlack = texel.tracedSlack + sample.slack * weight;
        texel.frontKm += sample.frontKm * weight;
    }

    texel.traced = texel.color;
    return texel;
}

// 추적하지 않은 자리 (x, y)의 history를 이웃 아홉의 밝기 변화만큼 옮긴 값이다(셰이더
// VolumetricCloudReconstructGatherShift·ApplyShift — 정지 카메라라 history는 텍셀 중심에서 읽는다).
// 상자가 없는 하늘만 다루므로 이웃을 깊이로 거르지 않는다. slack에는 옮긴 양이 달라질 수 있는 폭을
// 더한다.
rocks::Vec4d SceneClShiftedHistory(const rocks::Array<SceneClTraceTexel>& trace,
                                   const rocks::IntVec2& traceSize,
                                   const rocks::Array<SceneClHistoryTexel>& history,
                                   const rocks::IntVec2& size, rocks::uint32 tracedParity,
                                   rocks::int32 x, rocks::int32 y, rocks::Vec4d& slack) noexcept {
    const rocks::int32 offsetX = static_cast<rocks::int32>(tracedParity % 2);
    const rocks::int32 offsetY = static_cast<rocks::int32>(tracedParity / 2);
    const double fromX = (x % 2 - offsetX) * 0.5;
    const double fromY = (y % 2 - offsetY) * 0.5;
    rocks::Vec4d sum(0.0, 0.0, 0.0, 0.0);
    rocks::Vec4d sumSlack(0.0, 0.0, 0.0, 0.0);
    double total = 0.0;
    for (rocks::int32 stepY = -1; stepY <= 1; ++stepY) {
        for (rocks::int32 stepX = -1; stepX <= 1; ++stepX) {
            const rocks::int32 tx = rocks::math::Clamp(x / 2 + stepX, 0, traceSize.x - 1);
            const rocks::int32 ty = rocks::math::Clamp(y / 2 + stepY, 0, traceSize.y - 1);
            const rocks::int32 hx =
                rocks::math::Clamp((x / 2 + stepX) * 2 + offsetX, 0, size.x - 1);
            const rocks::int32 hy =
                rocks::math::Clamp((y / 2 + stepY) * 2 + offsetY, 0, size.y - 1);
            const double toX = stepX - fromX;
            const double toY = stepY - fromY;
            const double weight = rocks::platform::PlatformMath::Exp(
                -VOLUMETRIC_CLOUD_RECONSTRUCT_SHIFT_FALLOFF * (toX * toX + toY * toY));
            const SceneClTraceTexel& sample =
                trace[static_cast<rocks::usize>(ty) * traceSize.x + tx];
            const SceneClHistoryTexel& old = history[static_cast<rocks::usize>(hy) * size.x + hx];
            sum = sum + (sample.color - old.color) * weight;
            sumSlack = sumSlack + (sample.slack + old.tracedSlack + old.movedSlack) * weight;
            total += weight;
        }
    }

    const double share = VOLUMETRIC_CLOUD_RECONSTRUCT_SHIFT_SHARE / total;
    const rocks::Vec4d moved =
        history[static_cast<rocks::usize>(y) * size.x + x].color + sum * share;
    slack = slack + sumSlack * share;
    return rocks::Vec4d(rocks::math::Max(moved.x, 0.0), rocks::math::Max(moved.y, 0.0),
                        rocks::math::Max(moved.z, 0.0), rocks::math::Clamp(moved.w, 0.0, 1.0));
}

// 끄는 거리 0인 시간 run(Mode 0, min/max 갈래)의 다섯 프레임을 CPU로 재구성한다. 상자는 없다고 본다
// — 상자에서 SceneClHistoryReach 안의 텍셀은 대조하지 않는다. 메모리가 없으면 거짓이다.
bool SceneClSimulateHistory(const VolumetricCloudSceneReadback& run, rocks::Allocator& allocator,
                            rocks::Array<SceneClHistoryTexel>& history) noexcept {
    const rocks::IntVec2 traceSize = run.traceSize;
    const rocks::IntVec2 size = run.reconstructSize;
    const rocks::usize texels =
        static_cast<rocks::usize>(size.x) * static_cast<rocks::usize>(size.y);
    rocks::Array<SceneClTraceTexel> trace(allocator);
    rocks::Array<SceneClHistoryTexel> previous(allocator);
    if (!trace.TryResize(static_cast<rocks::usize>(traceSize.x) *
                         static_cast<rocks::usize>(traceSize.y)) ||
        !previous.TryResize(texels) || !history.TryResize(texels)) {
        return false;
    }

    for (rocks::uint32 frame = 0; frame < VolumetricCloudSceneTemporalFrames; ++frame) {
        const rocks::uint32 parity = SceneClTemporalParity[frame];
        for (rocks::int32 y = 0; y < traceSize.y; ++y) {
            for (rocks::int32 x = 0; x < traceSize.x; ++x) {
                const double pixelX = (x * 2 + static_cast<rocks::int32>(parity % 2)) * 2.0 + 1.0;
                const double pixelY = (y * 2 + static_cast<rocks::int32>(parity / 2)) * 2.0 + 1.0;
                trace[static_cast<rocks::usize>(y) * traceSize.x + x] =
                    SceneClTraceReference(run, SceneClBasisRay(run, pixelX, pixelY),
                                          SceneClJitter(run, x, y, frame), frame);
            }
        }

        for (rocks::usize index = 0; index < texels; ++index) {
            previous[index] = history[index];
        }

        for (rocks::int32 y = 0; y < size.y; ++y) {
            for (rocks::int32 x = 0; x < size.x; ++x) {
                SceneClHistoryTexel& texel = history[static_cast<rocks::usize>(y) * size.x + x];
                const SceneClTraceTexel& sample =
                    trace[static_cast<rocks::usize>(y / 2) * traceSize.x + x / 2];
                if (frame == 0) {
                    texel = SceneClFirstHistory(trace, traceSize, x, y);
                } else if (static_cast<rocks::uint32>(x % 2 + 2 * (y % 2)) == parity) {
                    texel.traced = sample.color;
                    texel.color = sample.color;
                    texel.steady = sample.steady;
                    texel.tracedSlack = sample.slack;
                    texel.movedSlack = rocks::Vec4d(0.0, 0.0, 0.0, 0.0);
                    texel.frontKm = sample.frontKm;
                } else if (rocks::math::Min(sample.frontKm, texel.frontKm) <
                           SceneClHistoryMaxDepthKm) {
                    texel.color = SceneClShiftedHistory(trace, traceSize, previous, size, parity, x,
                                                        y, texel.movedSlack);
                }
            }
        }
    }

    return true;
}

// 추적 텍셀 (x, y)에서 SceneClHistoryReach 안의 장면 픽셀이 상자에 닿는가다.
bool SceneClHistoryNearBox(const VolumetricCloudSceneReadback& run, rocks::int32 x,
                           rocks::int32 y) noexcept {
    for (rocks::int32 pixelY = (y - SceneClHistoryReach) * 4;
         pixelY < (y + SceneClHistoryReach + 1) * 4; pixelY += 2) {
        for (rocks::int32 pixelX = (x - SceneClHistoryReach) * 4;
             pixelX < (x + SceneClHistoryReach + 1) * 4; pixelX += 2) {
            if (SceneClHitsBox(SceneClBasisRay(run, pixelX + 0.5, pixelY + 0.5))) {
                return true;
            }
        }
    }

    return false;
}

// (x, y) 둘레 아홉 텍셀에서 재구성 색과 마지막 추적 값(latest)의 channel이 벌어진 폭이다.
double SceneClHistorySpread(const VolumetricCloudSceneReadback& near,
                            const rocks::Array<SceneClHistoryTexel>& latest, rocks::int32 x,
                            rocks::int32 y, int channel) noexcept {
    double low = 0.0;
    double high = 0.0;
    bool first = true;
    for (rocks::int32 step = 0; step < 9; ++step) {
        const rocks::int32 nx = rocks::math::Clamp(x + step % 3 - 1, 0, near.reconstructSize.x - 1);
        const rocks::int32 ny = rocks::math::Clamp(y + step / 3 - 1, 0, near.reconstructSize.y - 1);
        const rocks::Vec4d colors[2] = {
            SceneClRgba(near.reconstructColor, near.reconstructSize.x, nx, ny),
            latest[static_cast<rocks::usize>(ny) * near.reconstructSize.x + nx].steady};
        for (const rocks::Vec4d& color : colors) {
            const double values[4] = {color.x, color.y, color.z, color.w};
            low = first ? values[channel] : rocks::math::Min(low, values[channel]);
            high = first ? values[channel] : rocks::math::Max(high, values[channel]);
            first = false;
        }
    }

    return high - low;
}

// 기본 시간 run(near — 구름이 끄는 거리 5 km 안)을 자리마다 마지막으로 추적한 값(latest)과
// 대조한다: 마지막 프레임이 추적한 자리는 폭 안의 history에 추적 값을 SceneClNearSampleWeight만큼
// 섞은 값, 나머지 자리는 폭 안이다. clamped는 직전 프레임이 추적한 자리 가운데 추적 값이 폭 밖인
// 수다(규칙이 실제로 바꾼 자리). 앞 물체가 걸친 텍셀(새 표본 갈래)은 뺀다.
bool SceneClNearHistoryMatches(const VolumetricCloudSceneReadback& near,
                               const rocks::Array<SceneClHistoryTexel>& latest,
                               rocks::uint32& compared, rocks::uint32& clamped) noexcept {
    const rocks::uint32 tracedParity =
        static_cast<rocks::uint32>(SceneClNearLastOffset[0] + 2 * SceneClNearLastOffset[1]);
    bool matches = true;
    for (rocks::int32 y = 0; y < near.reconstructSize.y; ++y) {
        for (rocks::int32 x = 0; x < near.reconstructSize.x; ++x) {
            const rocks::Vec4d traceDepth =
                SceneClRgba(near.cloudDepthMinMax, near.traceSize.x, x / 2, y / 2);
            const rocks::Vec4d historyDepth =
                SceneClRgba(near.reconstructDepthMinMax, near.reconstructSize.x, x, y);
            if (traceDepth.z < SceneClSkyTexelDepthKm || historyDepth.z < SceneClSkyTexelDepthKm) {
                continue;
            }

            const rocks::uint32 parity = static_cast<rocks::uint32>((x % 2) + 2 * (y % 2));
            const rocks::Vec4d nearColor =
                SceneClRgba(near.reconstructColor, near.reconstructSize.x, x, y);
            const rocks::Vec4d latestColor =
                latest[static_cast<rocks::usize>(y) * near.reconstructSize.x + x].steady;
            const rocks::Vec4d traceColor =
                SceneClRgba(near.cloudColor, near.traceSize.x, x / 2, y / 2);
            const double actual[4] = {nearColor.x, nearColor.y, nearColor.z, nearColor.w};
            const double source[4] = {latestColor.x, latestColor.y, latestColor.z, latestColor.w};
            const double traced[4] = {traceColor.x, traceColor.y, traceColor.z, traceColor.w};
            const SceneClNearRange range = SceneClGatherNear(near, x, y);
            bool outside = false;
            for (int channel = 0; channel < 4; ++channel) {
                double low = range.low[channel];
                double high = range.high[channel];
                if (parity == tracedParity) {
                    const double sample = traced[channel] * SceneClNearSampleWeight;
                    low = low * (1.0 - SceneClNearSampleWeight) + sample;
                    high = high * (1.0 - SceneClNearSampleWeight) + sample;
                } else if (parity == SceneClNearPreviousParity) {
                    const double expected = rocks::math::Clamp(source[channel], low, high);
                    outside =
                        outside || !SceneClNear(source[channel], expected, SceneClRelativeTolerance,
                                                SceneClAbsoluteTolerance);
                }

                const double leak =
                    SceneClHistorySubtexel * SceneClHistorySpread(near, latest, x, y, channel);
                const double tolerance = SceneClNearAbsoluteTolerance +
                                         SceneClNearRelativeTolerance * rocks::math::Abs(high) +
                                         leak;
                const bool inside =
                    actual[channel] >= low - tolerance && actual[channel] <= high + tolerance;
                if (!inside && matches) {
                    printf("    scene CL near history texel (%d, %d) channel %d: %.5f expected "
                           "%.5f..%.5f (unclamped %.5f, tolerance %.5f)\n",
                           x, y, channel, actual[channel], low, high, source[channel], tolerance);
                }

                matches = matches && inside;
            }

            clamped += outside ? 1u : 0u;
            compared += parity == SceneClNearPreviousParity ? 1u : 0u;
        }
    }

    return matches;
}

// 기운 카메라·해로 추적 안 안개를 보는 run(Mode 1)이다.
bool SceneClFogTilted(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudFogTrace ||
           mode == VolumetricCloudSceneMode::CloudFogAllPixel ||
           mode == VolumetricCloudSceneMode::CloudVolumetricFogTrace ||
           mode == VolumetricCloudSceneMode::CloudLocalFogTrace;
}

// 시간 재구성(Mode 0)으로 여러 프레임 그리는 run이다.
bool SceneClReconstructed(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudTemporal ||
           mode == VolumetricCloudSceneMode::CloudTemporalNoDisable ||
           mode == VolumetricCloudSceneMode::CloudTemporalGone ||
           mode == VolumetricCloudSceneMode::CloudTemporalNearSamples ||
           mode == VolumetricCloudSceneMode::CloudFogLate ||
           mode == VolumetricCloudSceneMode::CloudFogLateNoDisable ||
           mode == VolumetricCloudSceneMode::CloudFogLateWater ||
           mode == VolumetricCloudSceneMode::CloudFogLatePlate ||
           mode == VolumetricCloudSceneMode::CloudOnTranslucentFogLate ||
           mode == VolumetricCloudSceneMode::CloudFogInTrace ||
           mode == VolumetricCloudSceneMode::CloudVolumetricFogLate ||
           mode == VolumetricCloudSceneMode::CloudLocalFogInto ||
           mode == VolumetricCloudSceneMode::CloudLocalFogNotInto;
}

// 시간 run의 마지막 재구성 텍셀을 CPU 참조와 견준 결과다.
struct SceneClTemporalResult {
    bool matches = true;
    rocks::uint32 compared = 0;
    rocks::uint32 boundary = 0;
    // 이웃의 밝기 변화만큼 옮기지 않았다면 틀렸을 텍셀 수와, 가장 크게 옮긴 양이다.
    rocks::uint32 moved = 0;
    double largestMove = 0.0;
};

// 끄는 거리 0인 시간 run의 마지막 재구성 결과를, 그 자리를 마지막으로 추적한 프레임의 CPU 참조와
// 격자마다 견준다. history는 SceneClSimulateHistory가 채운 값이다(min/max 갈래가 아니면 읽지
// 않는다). 2 × 2 자리 넷이 하나라도 빠지면 틀린 것으로 본다. label은 첫 틀림 출력의 머리말이다.
SceneClTemporalResult SceneClCompareTemporal(const VolumetricCloudSceneReadback& run,
                                             const rocks::Array<SceneClHistoryTexel>& history,
                                             const char* label) noexcept {
    SceneClTemporalResult result;
    bool parities[4] = {};
    for (rocks::int32 gridY = 0; gridY + 1 < run.reconstructSize.y;
         gridY += SceneClTemporalGridStep) {
        for (rocks::int32 gridX = 0; gridX + 1 < run.reconstructSize.x;
             gridX += SceneClTemporalGridStep) {
            if (run.minMax && SceneClHistoryNearBox(run, gridX / 2, gridY / 2)) {
                continue;
            }

            for (rocks::int32 sub = 0; sub < 4; ++sub) {
                const rocks::int32 x = gridX + (sub % 2);
                const rocks::int32 y = gridY + (sub / 2);
                bool box = false;
                for (rocks::int32 corner = 0; corner < 4; ++corner) {
                    box = box || SceneClHitsBox(SceneClBasisRay(run, x * 2.0 + (corner % 2) + 0.5,
                                                                y * 2.0 + (corner / 2) + 0.5));
                }

                if (box) {
                    continue;
                }

                const rocks::uint32 parity = static_cast<rocks::uint32>((x % 2) + 2 * (y % 2));
                const rocks::uint32 frameIndex = SceneClTemporalLastFrame[parity];
                const double jitter = SceneClJitter(run, x / 2, y / 2, frameIndex);
                const rocks::Vec4d actual =
                    SceneClRgba(run.reconstructColor, run.reconstructSize.x, x, y);
                const rocks::Vec2d actualDepth =
                    SceneClRg(run.reconstructDepth, run.reconstructSize.x, x, y);
                rocks::Vec4d moved(0.0, 0.0, 0.0, 0.0);
                rocks::Vec4d slack(0.0, 0.0, 0.0, 0.0);
                if (run.minMax) {
                    const SceneClHistoryTexel& texel =
                        history[static_cast<rocks::usize>(y) * run.reconstructSize.x + x];
                    moved = texel.color - texel.traced;
                    slack = texel.movedSlack;
                }

                rocks::render::VolumetricCloudLayerReferenceResult expected;
                const SceneClOutcome outcome = SceneClCompareAlong(
                    run, SceneClBasisRay(run, x * 2.0 + 1.0, y * 2.0 + 1.0), jitter, actual,
                    actualDepth, SceneClRelativeTolerance,
                    SceneClFrameTransmittance(run, frameIndex), expected, moved, slack);
                expected.color = expected.color + moved;
                // 층 경계 때문에 달라질 수 있는 폭을 빼고도, 옮기지 않았다면 틀렸을 텍셀이다.
                const double certain = rocks::math::Abs(moved.y) - slack.y;
                result.moved +=
                    certain > SceneClAbsoluteTolerance + SceneClRelativeTolerance * expected.color.y
                        ? 1u
                        : 0u;
                result.largestMove =
                    rocks::math::Max(result.largestMove, rocks::math::Abs(moved.y));
                result.boundary += outcome == SceneClOutcome::Boundary ? 1u : 0u;
                const bool matches = outcome != SceneClOutcome::Mismatch;
                if (!matches && result.matches) {
                    printf("    %s texel (%d, %d) frame %u: (%.5f, %.5f, %.5f, "
                           "%.5f) front %.4f km expected (%.5f, %.5f, %.5f, %.5f) front %.4f km\n",
                           label, x, y, frameIndex, actual.x, actual.y, actual.z, actual.w,
                           actualDepth.x, expected.color.x, expected.color.y, expected.color.z,
                           expected.color.w, expected.depthKm.x);
                }

                result.matches = result.matches && matches;
                parities[parity] = true;
                ++result.compared;
            }
        }
    }

    result.matches =
        result.matches && result.compared >= SceneClTemporalMinCompared && parities[0] &&
        parities[1] && parities[2] && parities[3] &&
        result.boundary <= rocks::math::Max(1.0, result.compared * SceneClMaxBoundaryRatio);
    printf("    %s history: %u texels, %u on a layer edge, %u moved, up to %.5f\n", label,
           result.compared, result.boundary, result.moved, result.largestMove);
    return result;
}

} // namespace

bool VolumetricCloudSceneRayHitsBox(const rocks::Vec3d& direction) noexcept {
    return SceneClHitsBox(direction);
}

rocks::render::RenderLightDesc VolumetricCloudSceneSun(VolumetricCloudSceneMode mode) noexcept {
    rocks::render::RenderLightDesc light;
    light.kind = rocks::render::RenderLightKind::Directional;
    const bool opaque = VolumetricCloudSceneOpaqueCaster(mode);
    const bool surface = VolumetricCloudSceneSurface(mode);
    const bool sky = VolumetricCloudSceneSky(mode);
    const bool tilted = mode == VolumetricCloudSceneMode::CloudTilted ||
                        mode == VolumetricCloudSceneMode::CloudShadow ||
                        mode == VolumetricCloudSceneMode::CloudShadowBoundary ||
                        mode == VolumetricCloudSceneMode::CloudShadowApplied ||
                        mode == VolumetricCloudSceneMode::CloudShadowNone || opaque || surface ||
                        sky || VolumetricCloudSceneAerial(mode) ||
                        mode == VolumetricCloudSceneMode::CloudTiltedAerialOff ||
                        SceneClFogTilted(mode);
    light.direction = tilted ? SceneClTiltedToLight : SceneClToLight;
    // 장면 CS run만 castCloudShadows를 켠다(44.5d절 VC4a — 맵 없음 run 제외). 강도 0 run은 맵을
    // 만들지 않고, 적용 run은 강도 0.5다.
    light.castCloudShadows =
        mode == VolumetricCloudSceneMode::CloudShadow ||
        mode == VolumetricCloudSceneMode::CloudShadowHalf ||
        mode == VolumetricCloudSceneMode::CloudShadowBoundary ||
        mode == VolumetricCloudSceneMode::CloudShadowNoStrength ||
        mode == VolumetricCloudSceneMode::CloudShadowDisabled ||
        mode == VolumetricCloudSceneMode::CloudShadowApplied || surface ||
        mode == VolumetricCloudSceneMode::CloudCaptureShadowSpace ||
        (sky && (!VolumetricCloudSceneSkyAo(mode) || VolumetricCloudSceneSkyAoSpace(mode)));
    light.cloudShadowStrength = 1.0f;
    if (mode == VolumetricCloudSceneMode::CloudShadowNoStrength) {
        light.cloudShadowStrength = 0.0f;
    } else if (mode == VolumetricCloudSceneMode::CloudShadowApplied) {
        light.cloudShadowStrength = SceneClAppliedShadowStrength;
    }

    if (surface) {
        light.cloudShadowExtent = SceneClSurfaceShadowExtentKm;
    }

    if (mode == VolumetricCloudSceneMode::CloudPerSample) {
        light.direction = SceneClPerSampleToLight;
    }

    light.tangent =
        tilted ? rocks::Cross(light.direction, rocks::Vec3d(0.0, 0.0, 1.0)).TryNormalize().Value()
               : rocks::Vec3d(1.0, 0.0, 0.0);
    // 표면 run(44.5d절 VC4b3)의 표면 강도: 강도 0.5 run은 0.5, 강도 0 run 둘은 0, 나머지는 1(UE
    // 기본)이다. 해를 끈 run은 조도 0이다(바닥 발광만 남는다).
    if (mode == VolumetricCloudSceneMode::CloudSurfaceHalf) {
        light.cloudShadowOnSurfaceStrength = SceneClHalfSurfaceStrength;
    } else if (mode == VolumetricCloudSceneMode::CloudSurfaceNone ||
               mode == VolumetricCloudSceneMode::CloudCaptureSurfaceNone ||
               mode == VolumetricCloudSceneMode::CloudSurfaceForwardNone ||
               mode == VolumetricCloudSceneMode::CloudTranslucentNone ||
               mode == VolumetricCloudSceneMode::CloudWaterNone) {
        light.cloudShadowOnSurfaceStrength = 0.0f;
    }

    const double level =
        mode == VolumetricCloudSceneMode::CloudSurfaceDark ? 0.0 : SceneClLightLevel;
    light.color = rocks::Vec3d(level, level, level);
    // 불투명 그림자 run은 CSM 그림자를 만들고 구름에 드리운다(44.5d절 VC4b2 — 그림자 거리가 층
    // 꼭대기를 덮는다).
    light.castShadows = opaque;
    light.castShadowsOnClouds = opaque;
    if (opaque) {
        light.dynamicShadowDistance = SceneClOpaqueShadowDistanceCm;
        light.dynamicShadowCascades = SceneClOpaqueShadowCascades;
    }

    // 대기 광원 1 run(44.5d절 VC4b5)은 대기 강도 0.5다(UE 기본 1).
    if (mode == VolumetricCloudSceneMode::CloudSkyLight1) {
        light.cloudShadowOnAtmosphereStrength = SceneClSkyLight1AtmosphereStrength;
    }

    // 공중 원근 분리 run(44.5f절 VC6a2)은 대기 강도 0이다: 분리 AP 볼륨 readback을 구름 그림자
    // 표본기 없는 CPU 분리 볼륨과 그대로 견준다(sky light가 없어 구름 조명은 이 강도를 읽지
    // 않는다).
    if (mode == VolumetricCloudSceneMode::CloudAerialSeparated) {
        light.cloudShadowOnAtmosphereStrength = 0.0f;
    }

    light.atmosphereSunLightIndex = static_cast<rocks::int32>(VolumetricCloudSceneSunIndex(mode));
    return light;
}

bool VolumetricCloudSceneSky(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudSky ||
           mode == VolumetricCloudSceneMode::CloudSkyLight1 ||
           mode == VolumetricCloudSceneMode::CloudSkySpace || VolumetricCloudSceneSkyAo(mode);
}

bool VolumetricCloudSceneSkyAo(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudSkyAo ||
           mode == VolumetricCloudSceneMode::CloudSkyAoNoStrength ||
           mode == VolumetricCloudSceneMode::CloudSkyAoOff ||
           mode == VolumetricCloudSceneMode::CloudSkyAoDisabled ||
           VolumetricCloudSceneSkyAoSpace(mode);
}

bool VolumetricCloudSceneFog(VolumetricCloudSceneMode mode) noexcept {
    return SceneClFogTilted(mode) ||
           (SceneClReconstructed(mode) && mode != VolumetricCloudSceneMode::CloudTemporal &&
            mode != VolumetricCloudSceneMode::CloudTemporalNoDisable &&
            mode != VolumetricCloudSceneMode::CloudTemporalGone &&
            mode != VolumetricCloudSceneMode::CloudTemporalNearSamples) ||
           (VolumetricCloudSceneWithoutCloud(mode) && mode != VolumetricCloudSceneMode::NoCloud &&
            mode != VolumetricCloudSceneMode::NoCloudSkyLightCapture &&
            mode != VolumetricCloudSceneMode::NoCloudSkyRealTime &&
            mode != VolumetricCloudSceneMode::NoCloudAboveWater) ||
           mode == VolumetricCloudSceneMode::CloudCaptureFogHidden ||
           mode == VolumetricCloudSceneMode::CloudTranslucentFog ||
           mode == VolumetricCloudSceneMode::CloudTranslucentFogHidden ||
           mode == VolumetricCloudSceneMode::CloudHighQualityFog;
}

bool VolumetricCloudSceneWithoutCloud(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::NoCloud ||
           mode == VolumetricCloudSceneMode::NoCloudAboveWater ||
           mode == VolumetricCloudSceneMode::NoCloudFog ||
           mode == VolumetricCloudSceneMode::NoCloudFogWater ||
           mode == VolumetricCloudSceneMode::NoCloudFogPlate ||
           mode == VolumetricCloudSceneMode::NoCloudVolumetricFog ||
           mode == VolumetricCloudSceneMode::NoCloudLocalFogInto ||
           mode == VolumetricCloudSceneMode::NoCloudLocalFogNotInto ||
           mode == VolumetricCloudSceneMode::NoCloudSkyLightCapture ||
           mode == VolumetricCloudSceneMode::NoCloudSkyRealTime;
}

bool VolumetricCloudSceneLocalFog(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudLocalFogTrace ||
           mode == VolumetricCloudSceneMode::CloudLocalFogNotInto ||
           mode == VolumetricCloudSceneMode::NoCloudLocalFogNotInto ||
           VolumetricCloudSceneLocalFogInto(mode);
}

bool VolumetricCloudSceneLocalFogInto(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudLocalFogInto ||
           mode == VolumetricCloudSceneMode::NoCloudLocalFogInto;
}

rocks::render::RenderLocalFogVolumeDesc VolumetricCloudSceneLocalFogDesc() noexcept {
    rocks::render::RenderLocalFogVolumeDesc volume;
    volume.location = SceneClLocalFogCenter;
    volume.radius = SceneClLocalFogRadius;
    volume.radialFogExtinction = SceneClLocalFogExtinction;
    volume.heightFogExtinction = SceneClLocalFogExtinction;
    volume.heightFogFalloff = SceneClLocalFogHeightFalloff;
    volume.fogAlbedo = SceneClLocalFogAlbedo;
    volume.fogEmissive = SceneClLocalFogEmissive;
    return volume;
}

rocks::render::RenderHeightFogDesc
VolumetricCloudSceneFogDesc(VolumetricCloudSceneMode mode) noexcept {
    rocks::render::RenderHeightFogDesc fog;
    fog.present = true;
    fog.density[0] = SceneClFogDensity;
    fog.heightFalloff[0] = SceneClFogHeightFalloff;
    fog.height[0] = 0.0;
    fog.inscatteringColor = SceneClFogColor;
    fog.directionalInscatteringColor = rocks::Vec3d();
    fog.startDistance = 0.0f;
    fog.maxOpacity = 1.0f;
    // capture 안개 run(44.5f절 VC6c2)은 안개를 주 pass에 그리지 않는다(capture view는 그린다).
    // 반투명 안개 숨김 run(개정 451)도 같다.
    fog.renderInMainPass = mode != VolumetricCloudSceneMode::CloudCaptureFogHidden &&
                           mode != VolumetricCloudSceneMode::CloudTranslucentFogHidden;
    fog.volumetricFog = VolumetricCloudSceneLocalFog(mode) ||
                        mode == VolumetricCloudSceneMode::CloudVolumetricFogTrace ||
                        mode == VolumetricCloudSceneMode::CloudVolumetricFogLate ||
                        mode == VolumetricCloudSceneMode::NoCloudVolumetricFog;
    fog.volumetricFogDistance = SceneClFogTilted(mode) ? SceneClVolumetricFogTraceDistance
                                                       : SceneClVolumetricFogLateDistance;
    fog.volumetricFogExtinctionScale = SceneClVolumetricFogExtinctionScale;
    return fog;
}

void ApplyVolumetricCloudAerialSeparated(rocks::render::RenderVolumetricCloudDesc& cloud) noexcept {
    cloud.aerialPerspectiveMieScatteringStartDistanceKm = VolumetricCloudAerialMieStartKm;
    cloud.aerialPerspectiveMieScatteringFadeDistanceKm = SceneClAerialMieFadeKm;
    cloud.aerialPerspectiveRayleighScatteringStartDistanceKm = SceneClAerialRayleighStartKm;
    cloud.aerialPerspectiveRayleighScatteringFadeDistanceKm = SceneClAerialRayleighFadeKm;
}

bool VolumetricCloudSceneAerial(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudAerial ||
           mode == VolumetricCloudSceneMode::CloudAerialOff ||
           mode == VolumetricCloudSceneMode::CloudAerialStart ||
           mode == VolumetricCloudSceneMode::CloudAerialSeparated ||
           mode == VolumetricCloudSceneMode::CloudAerialHidden ||
           mode == VolumetricCloudSceneMode::CloudPerSample ||
           VolumetricCloudSceneHighQuality(mode);
}

bool VolumetricCloudSceneHighQuality(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudHighQualityAerial ||
           mode == VolumetricCloudSceneMode::CloudHighQualityFog;
}

bool VolumetricCloudSceneOnTranslucent(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudOnTranslucent ||
           mode == VolumetricCloudSceneMode::CloudOnTranslucentSoft;
}

bool VolumetricCloudSceneAerialDisabled(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudAerialOff ||
           mode == VolumetricCloudSceneMode::CloudPerSample ||
           mode == VolumetricCloudSceneMode::CloudSkyRealTimeAtmosphereAerialOff ||
           mode == VolumetricCloudSceneMode::CloudTiltedAerialOff;
}

bool VolumetricCloudSceneSkyAoSpace(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudSkyAoSpace ||
           mode == VolumetricCloudSceneMode::CloudSkyAoSpaceOff;
}

bool VolumetricCloudSceneSkyCapture(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudSky || VolumetricCloudSceneSkyAo(mode);
}

rocks::render::RenderSkyLightDesc
VolumetricCloudSceneSkyLight(VolumetricCloudSceneMode mode) noexcept {
    rocks::render::RenderSkyLightDesc sky;
    sky.present = true;
    sky.realTimeCapture = true;
    sky.capturePosition = SceneClSkyCamera;
    sky.cubemapResolution = SceneClSkyCaptureResolution;
    sky.lowerHemisphereIsBlack = false;
    // 비실시간 sky light capture run(44.5f절 VC6c2)은 원점에서 장면을 찍는다. cube는 capture face
    // 대조 격자(16 × 16)가 드는 128이다(개정 515 — 32면 격자가 16 텍셀이라 최소 대조 수에 못
    // 미친다).
    if (VolumetricCloudSceneCapturedSky(mode)) {
        sky.realTimeCapture = false;
        sky.capturePosition = rocks::Vec3d();
        sky.cubemapResolution = VolumetricCloudCaptureResolution;
    }

    // 실시간 capture run(44.5f절 VC6d1)은 원점에서 128 cube로 찍는다(구름 face 64).
    if (VolumetricCloudSceneRealTimeCapture(mode)) {
        sky.capturePosition = rocks::Vec3d();
        sky.cubemapResolution = VolumetricCloudCaptureResolution;
        if (mode == VolumetricCloudSceneMode::CloudSkyRealTimeLowerHemisphere) {
            sky.lowerHemisphereIsBlack = true;
            sky.lowerHemisphereColor = VolumetricCloudRealTimeLowerHemisphere;
            sky.lowerHemisphereCoverage = VolumetricCloudRealTimeLowerHemisphereCoverage;
        }
    }

    if (VolumetricCloudSceneSkyAo(mode)) {
        sky.cloudAmbientOcclusion = mode != VolumetricCloudSceneMode::CloudSkyAoOff &&
                                    mode != VolumetricCloudSceneMode::CloudSkyAoSpaceOff;
        sky.cloudAmbientOcclusionMapResolutionScale = SceneClSkyAoMapResolutionScale;
        sky.cloudAmbientOcclusionStrength =
            mode == VolumetricCloudSceneMode::CloudSkyAoNoStrength ? 0.0f : 1.0f;
    }

    return sky;
}

rocks::uint32 VolumetricCloudSceneSunIndex(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudSkyLight1 ? 1u : 0u;
}

bool VolumetricCloudSceneOpaqueCaster(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudOpaqueShadow ||
           mode == VolumetricCloudSceneMode::CloudOpaqueShadowDisabled ||
           mode == VolumetricCloudSceneMode::CloudOpaqueShadowRealTime ||
           mode == VolumetricCloudSceneMode::CloudOpaqueShadowRealTimeOff;
}

rocks::Rotator<double> VolumetricCloudSceneRotation(VolumetricCloudSceneMode mode) noexcept {
    if (VolumetricCloudSceneSurface(mode) || mode == VolumetricCloudSceneMode::CloudSkySpace ||
        VolumetricCloudSceneSkyAoSpace(mode)) {
        return rocks::Rotator<double>(SceneClDownPitch, 0.0, 0.0);
    }

    if (VolumetricCloudSceneSky(mode)) {
        return rocks::Rotator<double>(SceneClSkyPitch, SceneClSkyYaw, 0.0);
    }

    if (VolumetricCloudSceneAerial(mode)) {
        return rocks::Rotator<double>(SceneClAerialPitch, SceneClAerialYaw, 0.0);
    }

    if (VolumetricCloudSceneOrtho(mode)) {
        return rocks::Rotator<double>(VolumetricCloudOrthoPitch, 0.0, 0.0);
    }

    return mode == VolumetricCloudSceneMode::CloudTilted ||
                   mode == VolumetricCloudSceneMode::CloudTiltedAerialOff || SceneClFogTilted(mode)
               ? rocks::Rotator<double>(SceneClTiltedPitch, SceneClTiltedYaw, 0.0)
               : rocks::Rotator<double>(SceneClUpPitch, 0.0, 0.0);
}

bool VolumetricCloudSceneSurface(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudSurface ||
           mode == VolumetricCloudSceneMode::CloudCaptureSurface ||
           mode == VolumetricCloudSceneMode::CloudCaptureSurfaceNone ||
           mode == VolumetricCloudSceneMode::CloudSurfaceHalf ||
           mode == VolumetricCloudSceneMode::CloudSurfaceNone ||
           mode == VolumetricCloudSceneMode::CloudSurfaceDark ||
           mode == VolumetricCloudSceneMode::CloudSurfaceForward ||
           mode == VolumetricCloudSceneMode::CloudSurfaceForwardNone ||
           VolumetricCloudSceneVertex(mode);
}

bool VolumetricCloudSceneVertex(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudTranslucent ||
           mode == VolumetricCloudSceneMode::CloudTranslucentOff ||
           mode == VolumetricCloudSceneMode::CloudTranslucentNone ||
           mode == VolumetricCloudSceneMode::CloudTranslucentFog ||
           mode == VolumetricCloudSceneMode::CloudTranslucentFogHidden ||
           VolumetricCloudSceneVertexWater(mode);
}

bool VolumetricCloudSceneVertexWater(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudWater ||
           mode == VolumetricCloudSceneMode::CloudWaterOff ||
           mode == VolumetricCloudSceneMode::CloudWaterNone;
}

bool VolumetricCloudSceneTranslucentFlag(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudTranslucent ||
           mode == VolumetricCloudSceneMode::CloudTranslucentNone ||
           mode == VolumetricCloudSceneMode::CloudTranslucentFog ||
           mode == VolumetricCloudSceneMode::CloudTranslucentFogHidden ||
           mode == VolumetricCloudSceneMode::CloudWaterOff;
}

bool VolumetricCloudSceneWaterFlag(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudWater ||
           mode == VolumetricCloudSceneMode::CloudWaterNone ||
           mode == VolumetricCloudSceneMode::CloudTranslucentOff;
}

bool VolumetricCloudSceneDeferred(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudSurface ||
           mode == VolumetricCloudSceneMode::CloudSurfaceHalf ||
           mode == VolumetricCloudSceneMode::CloudSurfaceNone ||
           mode == VolumetricCloudSceneMode::CloudSurfaceDark ||
           VolumetricCloudSceneFogWater(mode) || VolumetricCloudSceneFogPlate(mode);
}

rocks::Vec3d VolumetricCloudSceneCamera(VolumetricCloudSceneMode mode) noexcept {
    if (mode == VolumetricCloudSceneMode::CloudSkySpace || VolumetricCloudSceneSkyAoSpace(mode)) {
        return SceneClSpaceCamera;
    }

    if (VolumetricCloudSceneSky(mode) || VolumetricCloudSceneAerial(mode)) {
        return SceneClSkyCamera;
    }

    if (mode == VolumetricCloudSceneMode::CloudCaptureShadowSpace) {
        return VolumetricCloudCaptureShadowCamera;
    }

    if (VolumetricCloudSceneOrtho(mode)) {
        return VolumetricCloudOrthoCamera;
    }

    return VolumetricCloudSceneSurface(mode) ? VolumetricCloudSceneSurfaceCamera
                                             : rocks::Vec3d(0.0, 0.0, 0.0);
}

bool VolumetricCloudSceneOrtho(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudOrtho ||
           mode == VolumetricCloudSceneMode::CloudOrthoMsaa ||
           mode == VolumetricCloudSceneMode::CloudOrthoPixelShader;
}

rocks::uint32 VolumetricCloudSceneSampleCount(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudMsaa ||
                   mode == VolumetricCloudSceneMode::CloudOrthoMsaa
               ? VolumetricCloudSceneMsaaSamples
               : 1u;
}

rocks::Vec3d VolumetricCloudScenePixelRay(const VolumetricCloudSceneReadback& run, double pixelX,
                                          double pixelY) noexcept {
    return SceneClBasisRay(run, pixelX, pixelY);
}

rocks::uint32 VolumetricCloudSceneRenderTargetMode(VolumetricCloudSceneMode mode) noexcept {
    // 볼륨 렌더 타깃 run(44.5g절 VC8e1·VC8e2)은 Mode 3·2다.
    if (mode == VolumetricCloudSceneMode::CloudFullTrace ||
        mode == VolumetricCloudSceneMode::CloudFullTraceHoldout) {
        return 3u;
    }

    if (mode == VolumetricCloudSceneMode::CloudTemporalFull) {
        return 2u;
    }

    return SceneClReconstructed(mode) ? 0u : 1u;
}

rocks::uint32 VolumetricCloudSceneFrames(VolumetricCloudSceneMode mode) noexcept {
    if (mode == VolumetricCloudSceneMode::CloudShadowHalf) {
        return VolumetricCloudShadowSceneHalfFrames;
    }

    if (VolumetricCloudSceneSkyCapture(mode)) {
        return SceneClSkyCaptureFrames;
    }

    if (mode == VolumetricCloudSceneMode::CloudSkyRealTimeSliced) {
        return VolumetricCloudRealTimeSlicedFrames;
    }

    if (mode == VolumetricCloudSceneMode::CloudTemporalFull) {
        return VolumetricCloudSceneFullTemporalFrames;
    }

    return SceneClReconstructed(mode) ? VolumetricCloudSceneTemporalFrames : 1u;
}

float VolumetricCloudSceneShadowWeight(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudShadowHalf ? 0.5f : 1.0f;
}

bool VolumetricCloudSceneRayMarchShadow(VolumetricCloudSceneMode mode) noexcept {
    return mode != VolumetricCloudSceneMode::CloudShadow &&
           mode != VolumetricCloudSceneMode::CloudShadowHalf &&
           mode != VolumetricCloudSceneMode::CloudShadowBoundary &&
           mode != VolumetricCloudSceneMode::CloudShadowApplied &&
           mode != VolumetricCloudSceneMode::CloudShadowNone &&
           !VolumetricCloudSceneSurface(mode) && !VolumetricCloudSceneSky(mode);
}

rocks::render::RenderVolumetricCloudDesc VolumetricCloudSceneCloud() noexcept {
    rocks::render::RenderVolumetricCloudDesc cloud;
    cloud.present = true;
    cloud.layerBottomAltitudeKm = SceneClBottomKm;
    cloud.layerHeightKm = SceneClHeightKm;
    cloud.groundAlbedo = rocks::Vec3d(0.4, 0.4, 0.4);
    // 반사 view 표본 수 배율(44.5f절 VC6c2 — capture face 시야 48·그림자 5)이다. 주 view는 읽지
    // 않는다.
    cloud.reflectionViewSampleCountScale = 0.5f;
    cloud.shadowReflectionViewSampleCountScale = 0.5f;
    return cloud;
}

bool VolumetricCloudSceneCapture(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudCapture ||
           mode == VolumetricCloudSceneMode::CloudCaptureHidden ||
           mode == VolumetricCloudSceneMode::CloudCaptureFogHidden ||
           mode == VolumetricCloudSceneMode::CloudCaptureShadowSpace ||
           mode == VolumetricCloudSceneMode::CloudCaptureSurface ||
           mode == VolumetricCloudSceneMode::CloudCaptureSurfaceNone;
}

bool VolumetricCloudSceneRealTimeCapture(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudSkyRealTime ||
           mode == VolumetricCloudSceneMode::CloudSkyRealTimeHidden ||
           mode == VolumetricCloudSceneMode::NoCloudSkyRealTime ||
           mode == VolumetricCloudSceneMode::CloudSkyRealTimeLowerHemisphere ||
           mode == VolumetricCloudSceneMode::CloudSkyRealTimeSliced ||
           VolumetricCloudSceneRealTimeAtmosphere(mode) ||
           mode == VolumetricCloudSceneMode::CloudOpaqueShadowRealTime ||
           mode == VolumetricCloudSceneMode::CloudOpaqueShadowRealTimeOff;
}

bool VolumetricCloudSceneRealTimeAtmosphere(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudSkyRealTimeAtmosphere ||
           mode == VolumetricCloudSceneMode::CloudSkyRealTimeAtmosphereAerialOff;
}

bool VolumetricCloudSceneCapturedSky(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudSkyLightCapture ||
           mode == VolumetricCloudSceneMode::NoCloudSkyLightCapture;
}

rocks::render::VolumetricCloudLayerReferenceResult
VolumetricCloudSceneCaptureReference(VolumetricCloudSceneMode mode, const rocks::Vec3d& cameraCm,
                                     const rocks::Vec3d& direction, double jitter) noexcept {
    return SceneClExpectedFrom(mode, cameraCm, true, direction, jitter, SceneClTransmittance{});
}

rocks::render::VolumetricCloudLayerReferenceResult
VolumetricCloudSceneOrthoReference(VolumetricCloudSceneMode mode, const rocks::Vec3d& originCm,
                                   const rocks::Vec3d& direction, double jitter,
                                   double orthoFarPlaneCm) noexcept {
    return SceneClExpectedFrom(mode, originCm, false, direction, jitter, SceneClTransmittance{},
                               true, orthoFarPlaneCm);
}

double VolumetricCloudSceneOrthoEdgeJitter(VolumetricCloudSceneMode mode,
                                           const rocks::Vec3d& originCm,
                                           const rocks::Vec3d& direction, double jitter,
                                           double orthoFarPlaneCm) noexcept {
    return SceneClEdgeJitter(SceneClReferenceInput(mode, originCm, false, direction, jitter,
                                                   SceneClTransmittance{}, true, orthoFarPlaneCm));
}

float VolumetricCloudSceneNearSampleSpacing(VolumetricCloudSceneMode mode) noexcept {
    const bool perStep =
        SceneClReconstructed(mode) && mode != VolumetricCloudSceneMode::CloudTemporalNearSamples;
    return perStep ? 0.0f : rocks::render::VolumetricCloudDefaultNearSampleSpacing;
}

double VolumetricCloudSceneBlueNoiseJitter(const VolumetricCloudSceneReadback& run, rocks::int32 x,
                                           rocks::int32 y) noexcept {
    return SceneClJitter(run, x, y, 0);
}

namespace {

// 격자 추적 텍셀을 고른 광원 투과율·대기 몫의 CPU 층 참조와
// 대조한다(CompareVolumetricCloudSceneGrid 본체 — 44.5f절 VC6f가 대기 몫을 더했다). 추적 픽셀 →
// 장면 픽셀 배율은 장면 크기 ÷ 추적 크기(Mode 1은 2, Mode 3은 1 — 44.5g절 VC8e1)다.
VolumetricCloudSceneGridResult SceneClCompareGrid(const VolumetricCloudSceneReadback& run,
                                                  const SceneClTransmittance& chosen,
                                                  const char* label) noexcept {
    VolumetricCloudSceneGridResult result;
    const rocks::usize texels =
        static_cast<rocks::usize>(run.traceSize.x) * static_cast<rocks::usize>(run.traceSize.y);
    const rocks::int32 scale = texels != 0 ? run.size.x / run.traceSize.x : 0;
    if (!run.present || texels == 0 || scale < 1 || run.traceSize.y * scale != run.size.y ||
        run.cloudColor.Size() != texels * 8 || run.cloudDepth.Size() != texels * 4) {
        result.matches = false;
        return result;
    }

    const double traceScale = static_cast<double>(scale);
    for (rocks::int32 y = SceneClGridStart; y < run.traceSize.y; y += SceneClGridStep) {
        for (rocks::int32 x = SceneClGridStart; x < run.traceSize.x; x += SceneClGridStep) {
            bool box = false;
            for (rocks::int32 sub = 0; sub < scale * scale; ++sub) {
                const double pixelX = x * traceScale + (sub % scale) + 0.5;
                const double pixelY = y * traceScale + (sub / scale) + 0.5;
                box = box || SceneClHitsBox(SceneClBasisRay(run, pixelX, pixelY));
            }

            if (box) {
                continue;
            }

            const rocks::Vec4d actual = SceneClRgba(run.cloudColor, run.traceSize.x, x, y);
            const rocks::Vec2d actualDepth = SceneClRg(run.cloudDepth, run.traceSize.x, x, y);
            rocks::render::VolumetricCloudLayerReferenceResult expected;
            const SceneClOutcome outcome = SceneClCompareAlong(
                run, SceneClBasisRay(run, (x + 0.5) * traceScale, (y + 0.5) * traceScale),
                SceneClJitter(run, x, y, 0), actual, actualDepth, SceneClRelativeTolerance, chosen,
                expected);
            result.boundary += outcome == SceneClOutcome::Boundary ? 1u : 0u;
            const bool matches = outcome != SceneClOutcome::Mismatch;
            if (!matches && result.matches) {
                printf("    %s texel (%d, %d): (%.5f, %.5f, %.5f, %.5f) front %.4f km expected "
                       "(%.5f, %.5f, %.5f, %.5f) front %.4f km\n",
                       label, x, y, actual.x, actual.y, actual.z, actual.w, actualDepth.x,
                       expected.color.x, expected.color.y, expected.color.z, expected.color.w,
                       expected.depthKm.x);
            }

            if (actual.w < 0.9 && expected.color.x > 0.0 && expected.color.z > 0.0 &&
                actual.x > 0.0) {
                const double expectedRatio = expected.color.z / expected.color.x;
                ++result.cloudy;
                result.blueRatioError +=
                    rocks::math::Abs(actual.z / actual.x - expectedRatio) / expectedRatio;
            }

            if (!result.sampled && actual.w < 0.9) {
                result.sampled = true;
                result.sample = rocks::IntVec2(x, y);
                result.sampleActual = actual;
                result.sampleExpected = rocks::Vec4d(expected.color.x, expected.color.y,
                                                     expected.color.z, expected.color.w);
            }

            result.matches = result.matches && matches;
            ++result.compared;
            result.lowest = rocks::math::Min(result.lowest, actual.x);
            result.highest = rocks::math::Max(result.highest, actual.x);
        }
    }

    return result;
}

} // namespace

VolumetricCloudSceneGridResult CompareVolumetricCloudSceneGrid(
    const VolumetricCloudSceneReadback& run,
    rocks::render::VolumetricCloudLightTransmittance transmittance,
    rocks::render::VolumetricCloudShadowOpticalDepthFunction opticalDepth, const void* context,
    const char* label) noexcept {
    SceneClTransmittance chosen;
    chosen.mode = transmittance;
    chosen.opticalDepth = opticalDepth;
    chosen.context = context;
    return SceneClCompareGrid(run, chosen, label);
}

bool VolumetricCloudSceneGridPasses(const VolumetricCloudSceneGridResult& result) noexcept {
    return result.compared >= SceneClGridMinCompared && result.matches &&
           result.boundary <= rocks::math::Max(1.0, result.compared * SceneClMaxBoundaryRatio);
}

void CheckVolumetricCloudGroundScene(const VolumetricCloudSceneReadback& ground,
                                     const VolumetricCloudSceneReadback& cloud,
                                     VolumetricCloudSceneCheck check) noexcept {
    const VolumetricCloudSceneGridResult result =
        SceneClCompareGrid(ground, SceneClTransmittance{}, "scene CL ground");
    printf("    scene CL ground: %u compared, %u boundary, luminance %.5f-%.5f\n", result.compared,
           result.boundary, result.lowest, result.highest);
    check(VolumetricCloudSceneGridPasses(result),
          "scene CL ground contribution clouds match the CPU layer reference with the ground "
          "bounce");

    const rocks::usize texels =
        static_cast<rocks::usize>(cloud.traceSize.x) * static_cast<rocks::usize>(cloud.traceSize.y);
    bool brighter = ground.traceSize == cloud.traceSize && cloud.cloudColor.Size() == texels * 8 &&
                    ground.cloudColor.Size() == texels * 8;
    for (const auto& texel : SceneClTexels) {
        if (!brighter) {
            break;
        }

        const rocks::Vec4d lit =
            SceneClRgba(ground.cloudColor, ground.traceSize.x, texel[0], texel[1]);
        const rocks::Vec4d plain =
            SceneClRgba(cloud.cloudColor, cloud.traceSize.x, texel[0], texel[1]);
        brighter = lit.y > plain.y * (1.0 + SceneClRelativeTolerance) &&
                   SceneClNear(lit.w, plain.w, SceneClRelativeTolerance, SceneClAbsoluteTolerance);
        if (!brighter) {
            printf("    scene CL ground texel (%d, %d): green %.5f, cloud run %.5f\n", texel[0],
                   texel[1], lit.y, plain.y);
        }
    }

    check(brighter, "scene CL ground contribution brightens the clouds over the plain cloud run");
}

void CheckVolumetricCloudPerSampleScene(const VolumetricCloudSceneReadback& run,
                                        rocks::Allocator& allocator,
                                        VolumetricCloudSceneCheck check) noexcept {
    rocks::Array<float> lut(allocator);
    const bool built = run.present && run.skyAtmosphere.present &&
                       rocks::render::BuildSkyTransmittanceLut(run.skyAtmosphere, lut).IsOk();
    check(built, "scene CL per-sample run reads back with its atmosphere transmittance LUT");
    if (!built) {
        return;
    }

    const rocks::render::RenderLightDesc sun = VolumetricCloudSceneSun(run.mode);
    SceneClAtmosphereContext context;
    context.atmosphere = &run.skyAtmosphere;
    context.lut = lut.View();
    context.toLight = sun.direction;
    SceneClTransmittance perSample;
    perSample.atmosphere = &run.skyAtmosphere;
    perSample.atmosphereTransmittance = &SceneClAtmosphereTransmittance;
    perSample.atmosphereContext = &context;
    const VolumetricCloudSceneGridResult result =
        SceneClCompareGrid(run, perSample, "scene CL per-sample");
    printf("    scene CL per-sample: %u compared, %u boundary, luminance %.5f-%.5f\n",
           result.compared, result.boundary, result.lowest, result.highest);
    check(VolumetricCloudSceneGridPasses(result),
          "scene CL per-sample atmosphere transmittance clouds match the outer space CPU layer "
          "reference");

    // 지면 조도 참조(표본마다 끔 — 해 조도 × 지면 투과율, 표본 투과율 1)와는 맞지 않아야 한다.
    SceneClTransmittance onGround;
    onGround.atmosphere = &run.skyAtmosphere;
    onGround.lightScale =
        rocks::render::ComputeSkyTransmittanceAtGround(run.skyAtmosphere, sun.direction);
    const VolumetricCloudSceneGridResult groundResult =
        SceneClCompareGrid(run, onGround, "scene CL per-sample (ground transmittance reference)");
    printf("    scene CL per-sample ground transmittance reference: %u compared, %s\n",
           groundResult.compared, groundResult.matches ? "all match" : "differs");
    if (result.sampled && groundResult.sampled) {
        printf("    scene CL per-sample cloud texel (%d, %d): (%.5f, %.5f, %.5f, %.5f) per-sample "
               "(%.5f, %.5f, %.5f, %.5f) ground (%.5f, %.5f, %.5f, %.5f), ground light (%.5f, "
               "%.5f, %.5f)\n",
               result.sample.x, result.sample.y, result.sampleActual.x, result.sampleActual.y,
               result.sampleActual.z, result.sampleActual.w, result.sampleExpected.x,
               result.sampleExpected.y, result.sampleExpected.z, result.sampleExpected.w,
               groundResult.sampleExpected.x, groundResult.sampleExpected.y,
               groundResult.sampleExpected.z, groundResult.sampleExpected.w, onGround.lightScale.x,
               onGround.lightScale.y, onGround.lightScale.z);
    } else {
        printf("    scene CL per-sample: no cloud texel among the compared texels\n");
    }

    // 판별은 구름 텍셀의 B/R 비다(44.5f절 개정 516 — G·B는 10⁻³이라 층 허용에 묻힌다).
    const double perSampleRatio =
        result.cloudy > 0 ? result.blueRatioError / result.cloudy : 1.0e30;
    const double groundRatio =
        groundResult.cloudy > 0 ? groundResult.blueRatioError / groundResult.cloudy : 0.0;
    printf("    scene CL per-sample B/R ratio error: per-sample %.4f (%u texels), ground %.4f (%u "
           "texels)\n",
           perSampleRatio, result.cloudy, groundRatio, groundResult.cloudy);
    check(result.cloudy >= SceneClPerSampleMinCloudy &&
              groundResult.cloudy >= SceneClPerSampleMinCloudy &&
              perSampleRatio <= SceneClPerSampleRatioMatch &&
              groundRatio >= SceneClPerSampleRatioDiffer,
          "scene CL per-sample clouds differ from the ground transmittance reference");
}

VolumetricCloudSceneOpaqueResult
CompareVolumetricCloudSceneOpaqueGrid(const VolumetricCloudSceneReadback& run, bool shadowed,
                                      const char* label) noexcept {
    VolumetricCloudSceneOpaqueResult result;
    const rocks::usize texels =
        static_cast<rocks::usize>(run.traceSize.x) * static_cast<rocks::usize>(run.traceSize.y);
    if (!run.present || texels == 0 || run.cloudColor.Size() != texels * 8 ||
        run.cloudDepth.Size() != texels * 4) {
        result.matches = false;
        return result;
    }

    // 상자를 줄이면 그림자가 줄어 밝은 참조(위), 늘이면 어두운 참조(아래)다.
    const rocks::Vec3d toLight = VolumetricCloudSceneSun(run.mode).direction;
    const SceneClOpaqueCaster shrunk{toLight,
                                     VolumetricCloudSceneCasterHalf - SceneClOpaqueMarginCm};
    const SceneClOpaqueCaster grown{toLight,
                                    VolumetricCloudSceneCasterHalf + SceneClOpaqueMarginCm};
    const SceneClTransmittance plain;
    SceneClTransmittance bright;
    bright.opaqueShadow = &SceneClOpaqueVisibility;
    bright.opaqueContext = &shrunk;
    SceneClTransmittance dark = bright;
    dark.opaqueContext = &grown;
    for (rocks::int32 y = SceneClOpaqueGridStart; y < run.traceSize.y; y += SceneClOpaqueGridStep) {
        for (rocks::int32 x = SceneClOpaqueGridStart; x < run.traceSize.x;
             x += SceneClOpaqueGridStep) {
            bool blocked = false;
            for (rocks::int32 sub = 0; sub < 4; ++sub) {
                const rocks::Vec3d ray =
                    SceneClBasisRay(run, x * 2.0 + (sub % 2) + 0.5, y * 2.0 + (sub / 2) + 0.5);
                blocked = blocked || SceneClHitsBox(ray) ||
                          SceneClBoxAlongCm(rocks::Vec3d(0.0, 0.0, 0.0), ray,
                                            VolumetricCloudSceneCasterCenter,
                                            VolumetricCloudSceneCasterHalf) >= 0.0;
            }

            if (blocked) {
                continue;
            }

            const rocks::Vec4d actual = SceneClRgba(run.cloudColor, run.traceSize.x, x, y);
            const rocks::Vec2d actualDepth = SceneClRg(run.cloudDepth, run.traceSize.x, x, y);
            const rocks::Vec3d direction = SceneClBasisRay(run, (x + 0.5) * 2.0, (y + 0.5) * 2.0);
            const double jitter = SceneClJitter(run, x, y, 0);
            const rocks::render::VolumetricCloudLayerReferenceResult none =
                SceneClExpectedAlong(run, direction, jitter, plain);
            const double edge = SceneClEdgeAlong(run, direction, jitter, plain);
            const double offsets[] = {0.0, -edge, edge};
            bool matched = false;
            bool boundary = false;
            rocks::render::VolumetricCloudLayerReferenceResult upper = none;
            rocks::render::VolumetricCloudLayerReferenceResult lower = none;
            for (const double offset : offsets) {
                upper = SceneClExpectedAlong(run, direction, jitter + offset,
                                             shadowed ? bright : plain);
                lower =
                    shadowed ? SceneClExpectedAlong(run, direction, jitter + offset, dark) : upper;
                if (SceneClBetweenColor(actual, lower.color, upper.color, SceneClRelativeTolerance,
                                        SceneClAbsoluteTolerance) &&
                    SceneClNear(actualDepth.x, upper.depthKm.x, 0.0, SceneClDepthToleranceKm)) {
                    matched = true;
                    break;
                }

                boundary =
                    boundary || !SceneClNear(upper.color.w, none.color.w, SceneClRelativeTolerance,
                                             SceneClAbsoluteTolerance);
            }

            ++result.compared;
            if (!matched && boundary) {
                ++result.boundary;
                continue;
            }

            if (!matched) {
                if (result.matches) {
                    printf("    %s texel (%d, %d): (%.5f, %.5f, %.5f, %.5f) front %.4f km expected "
                           "between (%.5f, %.5f, %.5f) and (%.5f, %.5f, %.5f), T %.5f, front "
                           "%.4f km\n",
                           label, x, y, actual.x, actual.y, actual.z, actual.w, actualDepth.x,
                           lower.color.x, lower.color.y, lower.color.z, upper.color.x,
                           upper.color.y, upper.color.z, upper.color.w, upper.depthKm.x);
                }

                result.matches = false;
                continue;
            }

            if (shadowed) {
                const rocks::render::VolumetricCloudLayerReferenceResult brightest =
                    SceneClExpectedAlong(run, direction, jitter, bright);
                const double ratio = none.color.y > 0.0 ? brightest.color.y / none.color.y : 1.0;
                result.darkestRatio = ratio < result.darkestRatio ? ratio : result.darkestRatio;
                result.shadowed += ratio < SceneClOpaqueShadowedRatio ? 1u : 0u;
            }
        }
    }

    return result;
}

void CheckVolumetricCloudScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudSceneRunCount],
    rocks::Allocator& allocator, VolumetricCloudSceneCheck check) noexcept {
    const VolumetricCloudSceneReadback& noCloud = runs[0];
    const VolumetricCloudSceneReadback& cloud = runs[1];
    const VolumetricCloudSceneReadback& tilted = runs[2];
    const VolumetricCloudSceneReadback& temporal = runs[3];
    const VolumetricCloudSceneReadback& exact = runs[4];
    const VolumetricCloudSceneReadback& gone = runs[5];
    const VolumetricCloudSceneReadback& nearSamples = runs[6];
    const rocks::usize traceTexels =
        static_cast<rocks::usize>(cloud.traceSize.x) * static_cast<rocks::usize>(cloud.traceSize.y);
    const auto traced = [traceTexels](const VolumetricCloudSceneReadback& run) noexcept {
        return run.present && run.cloudColor.Size() == traceTexels * 8 &&
               run.cloudDepth.Size() == traceTexels * 4;
    };
    const bool readable =
        noCloud.present && traced(cloud) && traced(tilted) && tilted.traceSize == cloud.traceSize;
    check(readable, "scene CL runs read back with the volumetric cloud tracing textures");
    if (!readable) {
        return;
    }

    // (1) 추적 텍셀이 CPU 층 참조와 같다.
    bool traceMatches = true;
    rocks::uint32 traceBoundary = 0;
    double centerLuminance = 0.0;
    double centerTransmittance = 0.0;
    for (const auto& texel : SceneClTexels) {
        const rocks::Vec4d actual =
            SceneClRgba(cloud.cloudColor, cloud.traceSize.x, texel[0], texel[1]);
        const rocks::Vec2d actualDepth =
            SceneClRg(cloud.cloudDepth, cloud.traceSize.x, texel[0], texel[1]);
        rocks::render::VolumetricCloudLayerReferenceResult expected;
        const SceneClOutcome outcome = SceneClCompareAlong(
            cloud, SceneClRay(cloud.view, (texel[0] + 0.5) * 2.0, (texel[1] + 0.5) * 2.0),
            SceneClJitter(cloud, texel[0], texel[1], 0), actual, actualDepth, 0.0,
            SceneClTransmittance{}, expected);
        traceBoundary += outcome == SceneClOutcome::Boundary ? 1u : 0u;
        const bool matches = outcome != SceneClOutcome::Mismatch;
        if (outcome == SceneClOutcome::Mismatch) {
            printf("    scene CL texel (%d, %d): (%.5f, %.5f, %.5f, %.5f) front %.4f km expected "
                   "(%.5f, %.5f, %.5f, %.5f) front %.4f km\n",
                   texel[0], texel[1], actual.x, actual.y, actual.z, actual.w, actualDepth.x,
                   expected.color.x, expected.color.y, expected.color.z, expected.color.w,
                   expected.depthKm.x);
        }

        traceMatches = traceMatches && matches;
        centerLuminance = actual.x;
        centerTransmittance = actual.w;
    }

    rocks::uint32 traceBoxTexels = 0;
    const bool traceBoxMatches = SceneClBoxTexelsMatch(cloud, cloud.cloudColor, cloud.cloudDepth,
                                                       cloud.traceSize, traceBoxTexels);
    check(traceBoxTexels > 0 && traceBoxMatches,
          "scene CL traced texels inside the box are cloudless at the box depth");
    check(traceMatches && traceBoundary <= 1 && centerLuminance > SceneClAbsoluteTolerance &&
              centerTransmittance < 1.0,
          "scene CL traced cloud luminance, transmittance and front depth match the CPU layer "
          "reference");

    // (2)·(3)·(4) 합성: 하늘 픽셀은 추적 휘도(배경 0), 상자 안쪽은 구름 없는 run과 같다.
    bool composeMatches = true;
    bool boxSame = true;
    bool noCloudSkyBlack = true;
    rocks::uint32 skyPixels = 0;
    for (rocks::int32 y = 1; y + 1 < cloud.size.y; y += 2) {
        for (rocks::int32 x = 1; x + 1 < cloud.size.x; x += 2) {
            const rocks::Vec4d scene = SceneClRgba(cloud.color, cloud.size.x, x, y);
            const rocks::Vec4d reference = SceneClRgba(noCloud.color, noCloud.size.x, x, y);
            const rocks::int32 dx = rocks::math::Abs(x - SceneClBoxPixel);
            const rocks::int32 dy = rocks::math::Abs(y - SceneClBoxPixel);
            if (dx < SceneClBoxInner && dy < SceneClBoxInner) {
                boxSame = boxSame && SceneClNear(scene.x, reference.x, 0.0, SceneClSameTolerance) &&
                          SceneClNear(scene.y, reference.y, 0.0, SceneClSameTolerance);
                continue;
            }

            if (dx < SceneClSkyDistance && dy < SceneClSkyDistance) {
                continue;
            }

            ++skyPixels;
            noCloudSkyBlack = noCloudSkyBlack && reference.x == 0.0 && reference.y == 0.0;
            // 홀수 픽셀은 추적 텍셀 (x / 2, y / 2)의 bilinear 몫이 3/4이다 — 넓은 영역이라 텍셀
            // 값과 같다.
            const rocks::Vec4d traced =
                SceneClRgba(cloud.cloudColor, cloud.traceSize.x, x / 2, y / 2);
            composeMatches =
                composeMatches && SceneClNear(scene.x, traced.x, SceneClComposeRelativeTolerance,
                                              SceneClAbsoluteTolerance);
        }
    }

    check(skyPixels > 0 && composeMatches,
          "scene CL composes the traced cloud luminance over the black sky");
    check(boxSame, "scene CL keeps the box in front of the cloud layer unchanged");
    check(noCloudSkyBlack, "scene CL sky without a cloud stays black");

    // (5) 상자 경계 띠(안쪽과 하늘 거리 사이): 상자 픽셀은 그대로, 하늘 픽셀은 합성 이웃 텍셀 넷
    // 가운데 하늘 텍셀(깊이 65504)의 휘도 평균이다(깊이 가중이 상자 텍셀을 사실상 0으로 둔다 —
    // bilinear였다면 상자 쪽 0이 섞인다).
    bool bandBoxSame = true;
    bool bandSkyMatches = true;
    rocks::uint32 bandBoxPixels = 0;
    rocks::uint32 bandSkyPixels = 0;
    for (rocks::int32 y = SceneClBoxPixel - SceneClSkyDistance;
         y < SceneClBoxPixel + SceneClSkyDistance; ++y) {
        for (rocks::int32 x = SceneClBoxPixel - SceneClSkyDistance;
             x < SceneClBoxPixel + SceneClSkyDistance; ++x) {
            const rocks::int32 dx = rocks::math::Abs(x - SceneClBoxPixel);
            const rocks::int32 dy = rocks::math::Abs(y - SceneClBoxPixel);
            if (dx < SceneClBoxInner && dy < SceneClBoxInner) {
                continue;
            }

            const rocks::Vec4d scene = SceneClRgba(cloud.color, cloud.size.x, x, y);
            const rocks::Vec4d reference = SceneClRgba(noCloud.color, noCloud.size.x, x, y);
            if (reference.x > 0.0 || reference.y > 0.0 || reference.z > 0.0) {
                ++bandBoxPixels;
                bandBoxSame = bandBoxSame &&
                              SceneClNear(scene.x, reference.x, 0.0, SceneClSameTolerance) &&
                              SceneClNear(scene.y, reference.y, 0.0, SceneClSameTolerance) &&
                              SceneClNear(scene.z, reference.z, 0.0, SceneClSameTolerance);
                continue;
            }

            const rocks::int32 texelX = x / 2;
            const rocks::int32 texelY = y / 2;
            const rocks::int32 offsetX = (x % 2) == 0 ? -1 : 1;
            const rocks::int32 offsetY = (y % 2) == 0 ? -1 : 1;
            const rocks::int32 neighbors[4][2] = {{texelX, texelY},
                                                  {texelX + offsetX, texelY},
                                                  {texelX + offsetX, texelY + offsetY},
                                                  {texelX, texelY + offsetY}};
            double skySum = 0.0;
            rocks::uint32 skyCount = 0;
            for (const auto& neighbor : neighbors) {
                const rocks::int32 nx = rocks::math::Clamp(neighbor[0], 0, cloud.traceSize.x - 1);
                const rocks::int32 ny = rocks::math::Clamp(neighbor[1], 0, cloud.traceSize.y - 1);
                if (SceneClRg(cloud.cloudDepth, cloud.traceSize.x, nx, ny).y >=
                    SceneClSkyTexelDepthKm) {
                    skySum += SceneClRgba(cloud.cloudColor, cloud.traceSize.x, nx, ny).x;
                    ++skyCount;
                }
            }

            if (skyCount == 0) {
                continue;
            }

            ++bandSkyPixels;
            const double expected = skySum / skyCount;
            const bool matches = SceneClNear(scene.x, expected, SceneClComposeRelativeTolerance,
                                             SceneClAbsoluteTolerance);
            if (!matches && bandSkyMatches) {
                printf("    scene CL band pixel (%d, %d): %.5f expected %.5f (%u sky texels)\n", x,
                       y, scene.x, expected, skyCount);
            }

            bandSkyMatches = bandSkyMatches && matches;
        }
    }

    check(bandBoxPixels > 0 && bandBoxSame,
          "scene CL keeps box pixels on the box edge unchanged (depth weighted upsampling)");
    check(bandSkyPixels > 0 && bandSkyMatches,
          "scene CL composes sky pixels on the box edge from the sky texels only");

    // (6) 기운 run: 격자 텍셀(상자에 닿는 장면 픽셀 넷을 가진 텍셀은 뺀다)이 회전 기저 광선의 CPU
    // 참조와 같다.
    const VolumetricCloudSceneGridResult tiltedGrid = CompareVolumetricCloudSceneGrid(
        tilted, rocks::render::VolumetricCloudLightTransmittance::RayMarch, nullptr, nullptr,
        "scene CL tilted");
    check(VolumetricCloudSceneGridPasses(tiltedGrid),
          "scene CL tilted camera and sun traced texels match the CPU reference along rays from "
          "the camera basis");
    // (7) 끄는 거리 0인 시간 run(Mode 0): 마지막 재구성 결과의 텍셀이 그 홀짝 자리를 마지막으로
    // 추적한 프레임의 광선(재구성 픽셀 중심 — 장면 위치 2p + 1)과 jitter(추적 픽셀 p / 2, S 4)로
    // 계산한 CPU 참조와 같다. history로 이어 온 자리는 정지 카메라라 texel 중심 bilinear로 값이
    // 그대로다. min/max 갈래는 그 뒤 프레임이 이웃의 밝기 변화만큼 history를 옮기므로(44.5g절 VC8c
    // 15) 옮긴 양을 CPU로 재구성해 더한다.
    const rocks::usize halfTexels =
        static_cast<rocks::usize>(cloud.traceSize.x) * static_cast<rocks::usize>(cloud.traceSize.y);
    const auto reconstructed = [&cloud,
                                halfTexels](const VolumetricCloudSceneReadback& run) noexcept {
        return run.present && run.reconstructSize == cloud.traceSize &&
               run.reconstructColor.Size() == halfTexels * 8 &&
               run.reconstructDepth.Size() == halfTexels * 4;
    };
    // 두 run은 끄는 거리만 다르므로 추적 결과는 byte까지 같다.
    const bool temporalReadable = reconstructed(temporal) && reconstructed(exact) &&
                                  exact.minMax == temporal.minMax &&
                                  exact.reconstructFrameId == temporal.reconstructFrameId &&
                                  exact.traceSize == temporal.traceSize &&
                                  SceneClSameBytes(exact.cloudColor, temporal.cloudColor) &&
                                  SceneClSameBytes(exact.cloudDepth, temporal.cloudDepth);
    check(temporalReadable,
          "scene CL temporal runs read back the reconstructed cloud of the same traces");
    if (!temporalReadable) {
        return;
    }

    // min/max 갈래(44.5g절 VC8c)는 CS 추적 backend(typed UAV load 형식 — D3D12)의 Mode 0이고,
    // closest 색·깊이 넷이 history에 있다.
    const rocks::usize minMaxBytes = temporal.minMax ? halfTexels * 8 : 0;
    check(temporal.minMax == temporal.minMaxExpected &&
              temporal.reconstructSecondary.Size() == minMaxBytes &&
              temporal.reconstructDepthMinMax.Size() == minMaxBytes,
          "scene CL temporal run reconstructs with min max depth on compute tracing backends");

    check(temporal.reconstructFrameId == SceneClTemporalFrameId &&
              temporal.traceSize ==
                  rocks::IntVec2((cloud.traceSize.x + 1) / 2, (cloud.traceSize.y + 1) / 2),
          "scene CL temporal run traces at quarter resolution and ends on frame id 1");
    rocks::Array<SceneClHistoryTexel> history(allocator);
    const bool simulated = !exact.minMax || SceneClSimulateHistory(exact, allocator, history);
    check(simulated, "scene CL rebuilds the temporal history on the CPU");
    if (!simulated) {
        return;
    }

    const SceneClTemporalResult result =
        SceneClCompareTemporal(exact, history, "scene CL temporal");
    check(result.matches,
          "scene CL temporal reconstruction matches the CPU reference of the frame that last "
          "traced each texel, moved by the change of its neighbors");
    // 마지막 프레임에 추적하지 않은 자리(넷 가운데 셋)는 모두 옮긴다. 절반이면 넉넉하다.
    check(!exact.minMax || result.moved * 2 >= result.compared,
          "scene CL temporal reconstruction moves the history of a far cloud");
    // (7b) 같은 run을 가까운 칸을 나눠 읽는 기본 간격으로 그린 것이다. 위의 run은 표본마다 한
    // 자리만 읽으므로, 기본 설정의 시간 재구성은 여기서만 CPU 참조와 견준다.
    const bool nearSamplesReadable = reconstructed(nearSamples) &&
                                     nearSamples.minMax == exact.minMax &&
                                     nearSamples.reconstructFrameId == exact.reconstructFrameId &&
                                     nearSamples.traceSize == exact.traceSize &&
                                     !SceneClSameBytes(nearSamples.cloudColor, exact.cloudColor);
    check(nearSamplesReadable,
          "scene CL temporal run with split near samples reads back a different trace");
    rocks::Array<SceneClHistoryTexel> nearSamplesHistory(allocator);
    if (nearSamplesReadable &&
        (!nearSamples.minMax ||
         SceneClSimulateHistory(nearSamples, allocator, nearSamplesHistory))) {
        check(SceneClCompareTemporal(nearSamples, nearSamplesHistory,
                                     "scene CL temporal split near samples")
                  .matches,
              "scene CL temporal reconstruction with split near samples matches the CPU reference");
    } else {
        check(false, "scene CL rebuilds the temporal history of the split near samples on the CPU");
    }

    // (8) 기본 시간 run(끄는 거리 5 km — 구름이 그 안): min/max 갈래는 history를 이웃 폭으로
    // 자르고, 그 밖의 갈래는 끄는 거리를 보지 않아 두 run이 같다.
    rocks::uint32 nearCompared = 0;
    rocks::uint32 nearClamped = 0;
    if (temporal.minMax) {
        const bool nearMatches =
            SceneClNearHistoryMatches(temporal, history, nearCompared, nearClamped);
        check(nearMatches && nearCompared >= SceneClTemporalMinCompared &&
                  nearClamped >= nearCompared * SceneClNearMinClampedRatio,
              "scene CL temporal reconstruction clamps the history of a near cloud to the "
              "neighbors traced this frame");
    } else {
        check(SceneClSameBytes(temporal.reconstructColor, exact.reconstructColor),
              "scene CL temporal reconstruction without min max depth ignores the disocclusion "
              "distance");
    }

    // (9) 마지막 프레임에 구름이 사라진 시간 run: min/max 갈래는 하늘 텍셀에 직전 프레임의 구름이
    // 남지 않는다(history의 앞 깊이가 끄는 거리 안이라 이웃 폭으로 자른다).
    if (gone.minMax && reconstructed(gone)) {
        rocks::uint32 clearCompared = 0;
        rocks::uint32 clearLeft = 0;
        for (rocks::int32 y = 0; y < gone.reconstructSize.y; ++y) {
            for (rocks::int32 x = 0; x < gone.reconstructSize.x; ++x) {
                if (SceneClRgba(gone.cloudDepthMinMax, gone.traceSize.x, x / 2, y / 2).z <
                    SceneClSkyTexelDepthKm) {
                    continue;
                }

                const rocks::Vec4d color =
                    SceneClRgba(gone.reconstructColor, gone.reconstructSize.x, x, y);
                ++clearCompared;
                clearLeft +=
                    color.w < 1.0 || color.x > 0.0 || color.y > 0.0 || color.z > 0.0 ? 1u : 0u;
            }
        }

        printf("    scene CL cloud that left: %u sky texels, %u with history left\n", clearCompared,
               clearLeft);
        check(clearCompared >= SceneClTemporalMinCompared && clearLeft == 0,
              "scene CL temporal reconstruction leaves no history of a near cloud in the sky it "
              "left");
    } else {
        check(!temporal.minMax && reconstructed(gone),
              "scene CL run whose cloud leaves reads back like the other temporal runs");
    }

    rocks::uint32 temporalBoxTexels = 0;
    const bool temporalBoxMatches = SceneClBoxTexelsMatch(
        temporal, temporal.minMax ? temporal.reconstructSecondary : temporal.reconstructColor,
        temporal.minMax ? temporal.reconstructDepthMinMax : temporal.reconstructDepth,
        temporal.reconstructSize, temporalBoxTexels, temporal.minMax);
    check(temporalBoxTexels > 0 && temporalBoxMatches,
          "scene CL reconstructed texels inside the box are cloudless at the box depth");
    // 합성: 상자에서 먼 하늘 픽셀은 재구성 텍셀 휘도다.
    bool temporalComposeMatches = true;
    rocks::uint32 temporalSkyPixels = 0;
    for (rocks::int32 y = 1; y + 1 < temporal.size.y; y += 2) {
        for (rocks::int32 x = 1; x + 1 < temporal.size.x; x += 2) {
            const rocks::int32 dx = rocks::math::Abs(x - SceneClBoxPixel);
            const rocks::int32 dy = rocks::math::Abs(y - SceneClBoxPixel);
            if (dx < SceneClSkyDistance && dy < SceneClSkyDistance) {
                continue;
            }

            const rocks::Vec4d scene = SceneClRgba(temporal.color, temporal.size.x, x, y);
            const rocks::Vec4d reconstructed =
                SceneClRgba(temporal.reconstructColor, temporal.reconstructSize.x, x / 2, y / 2);
            temporalComposeMatches =
                temporalComposeMatches &&
                SceneClNear(scene.x, reconstructed.x, SceneClComposeRelativeTolerance,
                            SceneClAbsoluteTolerance);
            ++temporalSkyPixels;
        }
    }

    check(temporalSkyPixels > 0 && temporalComposeMatches,
          "scene CL composes the reconstructed cloud luminance over the black sky");
    printf("    scene CL: traced (%.4f, T %.4f), sky pixels %u, edge box %u sky %u, tilted %u "
           "texels (%.4f..%.4f), temporal %u texels, near history %u·%u clamped, layer boundary "
           "%u·%u·%u, box texels %u·%u\n",
           centerLuminance, centerTransmittance, skyPixels, bandBoxPixels, bandSkyPixels,
           tiltedGrid.compared, tiltedGrid.lowest, tiltedGrid.highest, result.compared,
           nearCompared, nearClamped, traceBoundary, tiltedGrid.boundary, result.boundary,
           traceBoxTexels, temporalBoxTexels);
}

} // namespace sandbox
