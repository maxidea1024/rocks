#include "MaterialSceneTransmission.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/BuiltinResources.h>
#include <Renderer/RendererGpu.h>
#include <stdio.h>

namespace sandbox {

namespace {

// 대조 허용(32.6.19절 — 채널 2/255 + 3%)이다.
constexpr double TransmissionAbsoluteTolerance = 2.0 / 255.0;
constexpr double TransmissionRelativeTolerance = 0.03;
// 음성(투과 없음 — 조명이 정확히 0인 픽셀) 대조의 허용이다(half 장면 색).
constexpr double TransmissionZeroTolerance = 1.0 / 1024.0;
// 재합성 뒤 색 허용이다(장면 I 산란 대조와 같다 — half 반올림 두 번과 sRGB 해독 차).
constexpr double RecombineAbsoluteTolerance = 1.0 / 512.0;
constexpr double RecombineRelativeTolerance = 0.005;
// 대조 픽셀은 면 경계에서 화면 이 픽셀 수 이상 안쪽이고, 표본 texel의 이 texel 수 이웃까지 판의
// 광원 쪽 면에 맞아야 한다.
constexpr rocks::int32 TransmissionEdgeMargin = 2;
constexpr rocks::int32 TransmissionNeighborTexels = 2;
// Deferred view마다 CPU 투과가 보이는(채널 최대가 TransmissionVisibleColor보다 큰) 대조 픽셀 수
// 하한이다.
constexpr rocks::uint32 MinimumTransmissionPixels = 64;
constexpr double TransmissionVisibleColor = 4.0 * TransmissionAbsoluteTolerance;
// 판 앞면(카메라 쪽 local −X 면)의 면 번호(주축 × 2 + 부호 — ReferenceShadingModelPixels)다.
constexpr rocks::uint32 PlateFrontFace = 0;
// 출력할 첫 어긋남 수다.
constexpr rocks::uint32 PrintedMismatches = 3;
// 광원 데이터 안 유일한 광원(슬롯 0)의 위치·역반경 칸과 그림자 칸, 그림자 view 데이터 칸이다
// (Renderer/LightGrid.h·ShadowSetup.h 머리 주석).
constexpr rocks::usize LightPositionSlot = 0;
constexpr rocks::usize LightShadowSlot = 6;
constexpr rocks::uint32 ShadowMappingRow = 4;
constexpr rocks::uint32 ShadowBoundsRow = 5;
constexpr rocks::uint32 ShadowParametersRow = 6;
constexpr rocks::uint32 ShadowSplitRow = 7;
constexpr rocks::uint32 ShadowExtraRow = 8;
// point 그림자 면 수(−X, +X, −Y, +Y, −Z, +Z)다.
constexpr rocks::uint32 PointShadowFaceCount = 6;
// 경우마다 대조 픽셀의 해독 광학 깊이(셰이더가 투과 profile에 넘기는 값 — (1 − y) × 5) 범위다(리뷰
// 반영 — 두 쪽이 모두 "그림자 없음 → 광학 깊이 0"이나 표본 하한으로 떨어져도 통과하지 않게).
// directional은 두께 1 cm가 광원 축 그대로라 약 2.2(측정), spot은 fade에 따라 낮아질 수 있어 하한을
// 낮춘다, point는 두께 0.2 cm × 10에 제곱이 없어 약 1.9다.
constexpr double MinimumDecodedOpticalDepth[TransmissionCaseCount] = {1.5, 1.0, 1.0, 1.0,
                                                                      1.0, 1.0, 1.0};
constexpr double MaximumDecodedOpticalDepth[TransmissionCaseCount] = {3.5, 3.5, 4.0, 4.0,
                                                                      4.0, 3.5, 4.0};
// point 면 경계 경우(32.7.9절)에 표본 하나라도 면이 중심 면과 다른 대조 픽셀 수 하한이다(띠가 좁다
// — 원판 반경 약 1.25 texel).
constexpr rocks::uint32 MinimumCrossFacePixels = 16;
// cross-face golden(32.7.9절)이다: 안쪽 해상도 둘, 광원 거리(cm)·감쇠 반경, NormalScale(cm),
// 방위·고도 흔들기 단계(texel 각도 배수), 허용, 공허 방지 하한, 주축 동점 한계.
constexpr rocks::uint32 CrossFaceGoldenResolutions[] = {120, 504};
constexpr double CrossFaceGoldenDistance = 150.0;
constexpr double CrossFaceGoldenRadius = 400.0;
constexpr double CrossFaceGoldenNormalScale = 0.45;
constexpr rocks::int32 CrossFaceGoldenSteps = 6;
constexpr double CrossFaceGoldenTolerance = 1.0e-9;
constexpr rocks::uint32 CrossFaceGoldenMinimumCrossings = 32;
constexpr double CrossFaceGoldenTieLimit = 1.0e-9;
// cascade 전환 경우(32.7.8절)의 단 수·전환 비율이다(분포 지수는 광원 기본값).
constexpr rocks::uint32 TransmissionCascadeCount = 2;
constexpr float TransmissionCascadeTransitionFraction = 0.3f;
// cascade 전환 경우의 판은 광원 쪽에서 이만큼(도) pitch를 더 든다. 저장 깊이의 slope bias가 단의
// texel 크기에 비례하므로 단마다 광학 깊이가 달라져 GPU 섞기가 색으로 드러난다(32.7.8절 리뷰 반영
// — 광원을 마주 보면 두 단의 광학 깊이가 같아 섞지 않아도 통과했다).
// 30°는 1단 slope bias(약 7.5 × texel × tan)가 두께 1 cm를 넘어 두 단 모두 광학 깊이 하한이었다
// (측정 0.768). 5°도 1단이 하한(0.768)이었다 — 0단 1.537(측정). 2.5°는 1단을 하한 위에 둔다(리뷰
// 반영 — 하한이면 1단 쪽 광학 깊이 크기 오류가 가려진다).
constexpr double TransmissionCascadePlateTiltDegrees = 2.5;
// spot 경우의 해상도 fade(시험 설정 — fade 해상도 2048, 상한 1024라 늘 < 1)를 렌더러 식과 대조하는
// 허용과, 공허하지 않은 범위다.
constexpr double SpotFadeTolerance = 1.0e-5;
constexpr double MinimumSpotFade = 0.05;
constexpr double MaximumSpotFade = 0.95;
// 쓴 깊이의 GPU 불확실성(D16 코드 단위)이다: 하한 D16RoundingAmbiguity, 그리고 그림자 pass가 보간한
// 위치(카메라 상대 cm)의 하드웨어 상대 오차 HardwarePositionRelativeError를 코드 크기(깊이 범위 /
// 65535)로 나눈 값 가운데 큰 쪽(상한 0.5 — 한 코드)이다. 쓴 깊이가 반올림 경계(코드 + 0.5)에서 이
// 안이면 GPU가 어느 쪽으로든 반올림할 수 있다고 본다. point 면은 깊이 범위가 약 400 cm라 한 코드가
// 약 0.006 cm로, 300 cm 위치의 float 보간 정밀도와 같은 크기다(측정 — 고정 0.05 코드면 point 퇴화
// 축 경우의 대조 픽셀 2.5%가 D3D12·D3D11·Vulkan 하드웨어에서 한 코드 어긋났다, WARP는 0. 한 코드는
// 광학 깊이 0.06, 투과 약 6%다). directional은 한 코드가 약 0.15 cm라 하한에 머문다.
constexpr double D16RoundingAmbiguity = 0.05;
constexpr double HardwarePositionRelativeError = 1.0 / 131072.0;
constexpr double MaximumRoundingAmbiguity = 0.5;
// 축소 위치 golden(리뷰 반영)이다: 비대칭·jitter 원근 투영 값, 큰 NS(cm), 허용(cm).
constexpr double ShrinkGoldenP00 = 1.3;
constexpr double ShrinkGoldenP11 = 2.1;
constexpr double ShrinkGoldenP20 = 0.07;
constexpr double ShrinkGoldenP21 = -0.11;
constexpr double ShrinkGoldenNear = 10.0;
constexpr double ShrinkGoldenNormalScale = 3.0;
constexpr double ShrinkGoldenTolerance = 1.0e-9;
// 공허한 통과 방지: 축소가 위치를 이만큼(cm) 이상 옮긴다(가로 이동은 NS × Vn / P라 NS보다 작다).
constexpr double ShrinkGoldenMinimumMove = 1.0;
// 투과 광원(32.6.19절·32.7절)이다: directional 광원 쪽과 색, local 광원 감쇠 반경, spot 원뿔 안·밖
// 반각(도). local 광원 자리는 TransmissionLightOffsets다.
constexpr double TransmissionLightToward[3] = {1.0, 0.15, 0.5};
constexpr double TransmissionLightColor[3] = {6.0, 5.6, 5.0};
constexpr float TransmissionLocalRadius = 400.0f;
constexpr double TransmissionSpotInnerDegrees = 20.0;
constexpr double TransmissionSpotOuterDegrees = 30.0;
// 경우마다 판 두께(큐브 메시 local X 배율)다.
constexpr double TransmissionPlateThickness[TransmissionCaseCount] = {0.01, 0.01, 0.002, 0.002,
                                                                      0.01, 0.01, 0.002};
// 경우마다 판 변 배율과 자리(Place offset)·광원의 판 기준 위치(local 광원 — directional은 쓰지
// 않는다)다.
constexpr double TransmissionPlateExtent[TransmissionCaseCount] = {0.6, 1.0, 1.0, 1.0,
                                                                   0.5, 0.6, 1.0};
constexpr double TransmissionPlatePositions[TransmissionCaseCount][3] = {
    {400.0, 0.0, 0.0},   {400.0, 0.0, 0.0}, {400.0, 0.0, 0.0}, {150.0, 0.0, -120.0},
    {400.0, -32.0, 0.0}, {400.0, 0.0, 0.0}, {400.0, 0.0, 0.0}};
// 경우마다 광원 세기 배율이다. point 퇴화 축 경우는 광원이 판 바로 아래이고 카메라가 위에서
// 비스듬히 봐 전방 산란 위상(ApproximateHG)과 감쇠 mask가 투과를 줄여, 대조 픽셀 모두 보임
// 하한(8/255) 아래였다(측정). 두께 계단 경우는 판 B(2 cm, 해독 광학 깊이 약 3.5)의 투과가 배율
// 32에서도 CPU 최대 0.025로 같은 하한 아래였다(측정 - 32.7.7절, 판 A는 1.37). 128은 약 세 배
// 여유다.
constexpr double TransmissionStepsLightScale = 128.0;
// point 면 경계 경우는 카메라가 광원 방향을 45° 비껴 봐 전방 산란 위상이 줄고(해독 광학
// 깊이 2.3–3.3) 배율 1에서 CPU 최대 0.021로 보임 하한 아래였다(측정 - 32.7.9절). 8은 약 다섯 배
// 여유다.
constexpr double TransmissionPointEdgeLightScale = 8.0;
constexpr double TransmissionLightScale[TransmissionCaseCount] = {
    1.0, 1.0, 1.0, 32.0, TransmissionStepsLightScale, 1.0, TransmissionPointEdgeLightScale};
constexpr double TransmissionLightOffsets[TransmissionCaseCount][3] = {
    {0.0, 0.0, 0.0},
    {150.0, 0.0, 0.0},
    {150.0, 0.0, 0.0},
    {0.0, 0.0, -300.0},
    {0.0, 0.0, 0.0},
    {0.0, 0.0, 0.0},
    // point 면 경계: 판에서 방위 45°로 150 cm(150 / √2).
    {106.06601717798213, 106.06601717798213, 0.0}};
// point 퇴화 축 경우에 대체 축 갈래(|d.z| > 한계)를 타는 대조 픽셀 수 하한이다(공허한 통과 방지).
constexpr rocks::uint32 MinimumAxisParallelPixels = 32;
// 그림자 atlas 깊이의 최대 정수 값이다(RendererShadowAtlasFormat D16Unorm).
static_assert(rocks::render::RendererShadowAtlasFormat == rocks::graphics::PixelFormat::D16Unorm,
              "the stored depth reproduction quantizes to the D16 shadow atlas");
constexpr double ShadowAtlasDepthMaxCode = 65535.0;
// 경우 이름(출력)이다.
constexpr const char* TransmissionCaseNames[TransmissionCaseCount] = {
    "directional", "spot", "point", "point axis", "steps", "cascade blend", "point edge"};
// 두께 계단 경우 판 A·B의 이름(출력)과 판 사이 해독 광학 깊이 평균 차 하한(32.7.7절)이다.
constexpr const char* TransmissionPlateAName = "steps plate A";
constexpr const char* TransmissionPlateBName = "steps plate B";
constexpr double MinimumStepOpticalDepthDifference = 0.5;

rocks::Vec4d Row(const rocks::shader::ShaderFloat4& value) noexcept {
    return rocks::Vec4d(value.x, value.y, value.z, value.w);
}

// 큐브 메시의 local 상자다(내장 메시 정점의 최소·최대).
struct LocalBox {
    rocks::Vec3d minimum;
    rocks::Vec3d maximum;
};

LocalBox CubeMeshBox() noexcept {
    const rocks::render::BuiltinMeshData data =
        rocks::render::GetBuiltinMeshData(rocks::render::BuiltinMesh::Cube);
    LocalBox box{rocks::Vec3d(1e300, 1e300, 1e300), rocks::Vec3d(-1e300, -1e300, -1e300)};
    for (const rocks::render::BuiltinVertex& vertex : data.vertices) {
        box.minimum = rocks::Vec3d(rocks::math::Min<double>(box.minimum.x, vertex.position[0]),
                                   rocks::math::Min<double>(box.minimum.y, vertex.position[1]),
                                   rocks::math::Min<double>(box.minimum.z, vertex.position[2]));
        box.maximum = rocks::Vec3d(rocks::math::Max<double>(box.maximum.x, vertex.position[0]),
                                   rocks::math::Max<double>(box.maximum.y, vertex.position[1]),
                                   rocks::math::Max<double>(box.maximum.z, vertex.position[2]));
    }

    return box;
}

// 투과 프레임 장면의 CPU 기하다(카메라 상대 translated world — 큐브와 그 경우의 판 상자).
struct TransmissionScene {
    LocalBox box;
    rocks::Vec3d cameraLocation;
    // instance마다 translated world → local 행렬과 local 법선 → world 법선 행렬(역행렬의 전치)이다.
    rocks::Mat4d toLocal[SubsurfaceTransmissionInstanceCount];
    rocks::Mat4d normalToWorld[SubsurfaceTransmissionInstanceCount];
    // 그 경우의 instance 수(판 B가 없으면 하나 적다)와 대조하는 판이다.
    rocks::uint32 instanceCount = SubsurfaceTransmissionInstanceCount;
    rocks::uint32 targetPlate = SubsurfaceTransmissionPlate;
};

TransmissionScene MakeScene(const ShadingModelSceneReadback& run,
                            const SubsurfaceTransmissionCase& transmission) noexcept {
    TransmissionScene scene;
    scene.box = CubeMeshBox();
    scene.cameraLocation = run.transmissionView.cameraLocation;
    const rocks::Mat4d toCameraRelative = rocks::Mat4d::Translation(scene.cameraLocation * -1.0);
    scene.instanceCount = transmission.hasPlateB ? SubsurfaceTransmissionInstanceCount
                                                 : SubsurfaceTransmissionInstanceCount - 1;
    for (rocks::uint32 index = 0; index < scene.instanceCount; ++index) {
        const rocks::Mat4d& world = index == SubsurfaceTransmissionPlate ? transmission.plate
                                    : index == SubsurfaceTransmissionPlateB
                                        ? transmission.plateB
                                        : run.transmissionCubes[index];
        scene.toLocal[index] = (world * toCameraRelative).TryInverse().Value();
        scene.normalToWorld[index] = world.TryInverse().Value().Transposed();
    }

    return scene;
}

// local 광선과 상자의 들어가는 교차다(slab). 들어가는 면의 축과 부호를 준다. 원점이 상자 안이면
// 거짓이다(그림자 광선 원점은 광원·깊이 범위 앞 — 상자 밖).
bool IntersectBox(const LocalBox& box, const rocks::Vec3d& origin, const rocks::Vec3d& direction,
                  double& enter, rocks::uint32& axis, bool& positive) noexcept {
    double near = -1e300;
    double far = 1e300;
    for (rocks::uint32 index = 0; index < 3; ++index) {
        const double d = direction[index];
        const double o = origin[index];
        if (rocks::math::Abs(d) < 1e-300) {
            if (o < box.minimum[index] || o > box.maximum[index]) {
                return false;
            }

            continue;
        }

        const double a = (box.minimum[index] - o) / d;
        const double b = (box.maximum[index] - o) / d;
        const double entry = rocks::math::Min(a, b);
        if (entry > near) {
            near = entry;
            axis = index;
            positive = d < 0.0;
        }

        far = rocks::math::Min(far, rocks::math::Max(a, b));
    }

    if (!(near <= far) || !(near > 0.0)) {
        return false;
    }

    enter = near;
    return true;
}

// 표본 texel이 재현 범위 밖인 까닭(진단 — 첫 교차 instance, 빗나감, 판의 다른 면)이다.
inline constexpr rocks::uint32 BlockerMiss = SubsurfaceTransmissionInstanceCount;
inline constexpr rocks::uint32 BlockerPlateOtherFace = SubsurfaceTransmissionInstanceCount + 1;
inline constexpr rocks::uint32 BlockerCount = SubsurfaceTransmissionInstanceCount + 2;

// 픽셀 재현 가능 여부와, 아니면 그 까닭이다.
struct Validity {
    bool valid = true;
    rocks::uint32 blocker = BlockerMiss;
    // 고른 단과 다음 단 섞기 가중(진단 출력 — directional)이다.
    rocks::uint32 cascade = 0;
    double blend = 0.0;
    // point 표본 → 광원 방향이 Z축과 거의 평행해 대체 축 갈래를 탔는가(32.7.6절)다.
    bool axisParallel = false;
    // point 표본 하나라도 면이 중심 면과 다른가(32.7.9절)다.
    bool crossFace = false;
};

// translated world 광선의 첫 교차다. 판의 광원 쪽 면(local +X)이면 그 점과 world 법선을 주고,
// 아니면 blocker에 까닭을 적는다.
bool FirstHitIsPlateLightFace(const TransmissionScene& scene, const rocks::Vec3d& origin,
                              const rocks::Vec3d& direction, rocks::Vec3d& point,
                              rocks::Vec3d& normal, rocks::uint32& blocker) noexcept {
    double best = 1e300;
    rocks::uint32 bestInstance = SubsurfaceTransmissionInstanceCount;
    rocks::uint32 bestAxis = 0;
    bool bestPositive = false;
    for (rocks::uint32 index = 0; index < scene.instanceCount; ++index) {
        double t = 0.0;
        rocks::uint32 axis = 0;
        bool positive = false;
        const rocks::Vec3d localOrigin = scene.toLocal[index].TransformPoint(origin);
        const rocks::Vec3d localDirection = scene.toLocal[index].TransformVector(direction);
        if (IntersectBox(scene.box, localOrigin, localDirection, t, axis, positive) && t < best) {
            best = t;
            bestInstance = index;
            bestAxis = axis;
            bestPositive = positive;
        }
    }

    if (bestInstance != scene.targetPlate || bestAxis != 0 || !bestPositive) {
        blocker = bestInstance == scene.targetPlate ? BlockerPlateOtherFace : bestInstance;
        return false;
    }

    point = origin + direction * best;
    normal = scene.normalToWorld[scene.targetPlate]
                 .TransformVector(rocks::Vec3d(1.0, 0.0, 0.0))
                 .TryNormalize()
                 .Value();
    return true;
}

// 그림자 view 하나의 CPU 재현 값이다: GPU와 같은 광원 데이터(float — 표본 uv·수신 깊이)와 그 그림자
// view 설정의 double 행렬(그림자 pass 재현), 카메라 상대 투영 원점(local view는 광원 위치)이다.
struct ShadowViewReference {
    const rocks::shader::ShaderFloat4* data = nullptr;
    const rocks::render::ShadowViewSetup* setup = nullptr;
    rocks::Mat4d toClip;
    rocks::Mat4d fromClip;
    rocks::Vec3d origin;
};

// atlas texel (x, y)에 그림자 pass가 쓰는 깊이(D16 양자화 전)의 재현이다(셰이더 ShadowDepthValue —
// 광원 쪽 첫 면의 선형 깊이 + 상수 bias + slope × slope bias). texel 중심 광선은 cascade면 직교
// 깊이 축, local이면 광원에서 나간다. 첫 면이 판의 광원 쪽 면이 아니면 거짓이다.
bool WrittenDepth(const TransmissionScene& scene, const ShadowViewReference& view, rocks::int32 x,
                  rocks::int32 y, double& written, double& uncertainty,
                  rocks::uint32& blocker) noexcept {
    const rocks::Vec4d mapping = Row(view.data[ShadowMappingRow]);
    const double atlas = view.data[ShadowExtraRow].x;
    const double u = (x + 0.5) / atlas;
    const double v = (y + 0.5) / atlas;
    const double ndcX = (u - mapping.y) / mapping.x;
    const double ndcY = (v - mapping.w) / mapping.z;
    const rocks::render::ShadowViewSetup& setup = *view.setup;
    const bool cascade = setup.kind == rocks::render::ShadowViewKind::Cascade;
    const rocks::Vec4d nearClip =
        view.fromClip.TransformVector4(rocks::Vec4d(ndcX, ndcY, 0.0, 1.0));
    const rocks::Vec4d farClip = view.fromClip.TransformVector4(rocks::Vec4d(ndcX, ndcY, 1.0, 1.0));
    const rocks::Vec3d nearPoint = nearClip.Xyz() / nearClip.w;
    const rocks::Vec3d origin = cascade ? nearPoint : view.origin;
    const rocks::Vec3d direction = (cascade ? farClip.Xyz() / farClip.w : nearPoint) - origin;
    rocks::Vec3d point;
    rocks::Vec3d normal;
    if (!FirstHitIsPlateLightFace(scene, origin, direction, point, normal, blocker)) {
        return false;
    }

    const double depth = rocks::render::ShadowLinearDepth(
        setup, view.toClip.TransformVector4(rocks::Vec4d::Point(point)));
    const double maxSlope = setup.maxSlopeBias;
    const double NoL = rocks::math::Abs(Dot(normal, setup.axisZ));
    const double slope = rocks::math::Clamp(
        NoL > 0.0
            ? rocks::platform::PlatformMath::Sqrt(rocks::math::Clamp(1.0 - NoL * NoL, 0.0, 1.0)) /
                  NoL
            : maxSlope,
        0.0, maxSlope);
    // point 면은 저장 깊이에 bias가 없다(UE — 투영 때 수신 쪽, 32.7.6절).
    const bool pointFace = setup.kind == rocks::render::ShadowViewKind::PointFace;
    written = pointFace
                  ? rocks::math::Clamp(depth, 0.0, 1.0)
                  : rocks::math::Clamp(depth + setup.depthBias + slope * setup.slopeBias, 0.0, 1.0);
    const double span = setup.kind == rocks::render::ShadowViewKind::Cascade
                            ? 2.0 * setup.depthRange
                            : setup.farZ - setup.nearZ;
    const double codeCm = span / ShadowAtlasDepthMaxCode;
    uncertainty = rocks::math::Clamp(point.Length() * HardwarePositionRelativeError / codeCm,
                                     D16RoundingAmbiguity, MaximumRoundingAmbiguity);
    return true;
}

// 표본 texel (x, y)의 저장 깊이 범위다(D16 — 쓴 깊이가 반올림 경계에서 GPU 불확실성 안이면 두 값).
// ±TransmissionNeighborTexels 이웃까지 판의 광원 쪽 면이어야 한다.
bool StoredDepthRange(const TransmissionScene& scene, const ShadowViewReference& view,
                      rocks::int32 x, rocks::int32 y, double& low, double& high,
                      Validity& validity) noexcept {
    double written = 1.0;
    double uncertainty = D16RoundingAmbiguity;
    for (rocks::int32 dy = -TransmissionNeighborTexels; dy <= TransmissionNeighborTexels; ++dy) {
        for (rocks::int32 dx = -TransmissionNeighborTexels; dx <= TransmissionNeighborTexels;
             ++dx) {
            double neighbor = 0.0;
            double neighborUncertainty = 0.0;
            if (!WrittenDepth(scene, view, x + dx, y + dy, neighbor, neighborUncertainty,
                              validity.blocker)) {
                validity.valid = false;
                return false;
            }

            if (dx == 0 && dy == 0) {
                written = neighbor;
                uncertainty = neighborUncertainty;
            }
        }
    }

    const double code = written * ShadowAtlasDepthMaxCode;
    const double lower = rocks::math::Floor(code);
    const bool ambiguous = rocks::math::Abs(code - lower - 0.5) < uncertainty;
    const double nearest = rocks::math::Floor(code + 0.5);
    low = (ambiguous ? lower : nearest) / ShadowAtlasDepthMaxCode;
    high = (ambiguous ? lower + 1.0 : nearest) / ShadowAtlasDepthMaxCode;
    return true;
}

// 부호화 광학 깊이의 범위다(D16 반올림 경계에 걸린 표본은 두 값을 모두 허용 — low는 광학 깊이가 큰
// 쪽).
struct EncodedRange {
    double low = 1.0;
    double high = 1.0;
};

// 그림자 view 하나의 부호화 광학 깊이 범위다(셰이더 ShadowViewOpticalDepth — directional·spot).
// atlas는 D16Unorm이라(UE PF_ShadowDepth와 같다) CSM 깊이 범위 10000 cm면 한 단계가 약 0.15 cm다.
// 표본 texel이나 그 이웃이 판의 광원 쪽 면이 아니면 validity가 거짓(까닭은 첫 교차)이다.
EncodedRange ViewOpticalDepth(const TransmissionScene& scene, const ShadowViewReference& view,
                              const rocks::Vec3d& shrunk, double extinctionScale,
                              double normalScale, double fade, Validity& validity) noexcept {
    const rocks::Vec4d parameters = Row(view.data[ShadowParametersRow]);
    if (!(parameters.w > 0.0)) {
        return EncodedRange{};
    }

    const rocks::Mat4d toClip = rocks::Mat4d::FromRows(Row(view.data[0]), Row(view.data[1]),
                                                       Row(view.data[2]), Row(view.data[3]));
    const rocks::Vec4d clip = toClip.TransformVector4(rocks::Vec4d::Point(shrunk));
    if (!(clip.w > 0.0)) {
        return EncodedRange{};
    }

    const rocks::Vec4d extra = Row(view.data[ShadowExtraRow]);
    const rocks::Vec4d mapping = Row(view.data[ShadowMappingRow]);
    const rocks::Vec4d bounds = Row(view.data[ShadowBoundsRow]);
    const double depth = parameters.x > 0.5 ? clip.z : (clip.w - parameters.y) * parameters.z;
    const double receiver = depth + extra.w;
    const double extinction = extinctionScale / parameters.z;
    const double u = clip.x / clip.w * mapping.x + mapping.y;
    const double v = clip.y / clip.w * mapping.z + mapping.w;
    double sumLarge = 0.0;
    double sumSmall = 0.0;
    for (rocks::uint32 index = 0; index < rocks::render::SubsurfaceTransmissionSampleCount;
         ++index) {
        const float* disk = rocks::render::SubsurfaceTransmissionPoissonDisk[index];
        const double sampleU = rocks::math::Clamp(u + disk[0] * extra.y, bounds.x, bounds.z);
        const double sampleV = rocks::math::Clamp(v + disk[1] * extra.y, bounds.y, bounds.w);
        double low = 1.0;
        double high = 1.0;
        if (!StoredDepthRange(scene, view,
                              static_cast<rocks::int32>(rocks::math::Floor(sampleU * extra.x)),
                              static_cast<rocks::int32>(rocks::math::Floor(sampleV * extra.x)), low,
                              high, validity)) {
            return EncodedRange{};
        }

        // 저장 깊이가 낮을수록 두께(광학 깊이)가 크다.
        sumLarge += ReferenceSubsurfaceOpticalDepth(low, receiver, extinction, normalScale, 1.0);
        sumSmall += ReferenceSubsurfaceOpticalDepth(high, receiver, extinction, normalScale, 1.0);
    }

    const auto encode = [fade](double sum) noexcept {
        const double encoded = 1.0 - sum / rocks::render::SubsurfaceTransmissionSampleCount /
                                         rocks::render::SubsurfaceMaxTransmissionProfileDistance;
        return 1.0 + (encoded * encoded - 1.0) * fade;
    };
    return EncodedRange{encode(sumLarge), encode(sumSmall)};
}

// point 그림자 면 번호다(셰이더 PointShadowFace — 광원 → 표본 방향의 주축).
rocks::uint32 PointShadowFace(const rocks::Vec3d& direction) noexcept {
    const double x = rocks::math::Abs(direction.x);
    const double y = rocks::math::Abs(direction.y);
    const double z = rocks::math::Abs(direction.z);
    if (x >= y && x >= z) {
        return direction.x > 0.0 ? 1u : 0u;
    }

    if (y >= z) {
        return direction.y > 0.0 ? 3u : 2u;
    }

    return direction.z > 0.0 ? 5u : 4u;
}

// point 투과 표본 index의 광원 → 표본 방향이다(셰이더 PointLightOpticalDepth와 같다 — d는 표본 →
// 광원 단위 벡터, 원판 반경 2.5 × invResolution, |d.z| > 한계면 대체 축 X — 32.6.13절). UE
// SamplePos의 반대다(32.7.9절 거울 cube).
rocks::Vec3d PointTransmissionSampleDirection(const rocks::Vec3d& d, double invResolution,
                                              rocks::uint32 index) noexcept {
    const rocks::Vec3d crossAxis =
        rocks::math::Abs(d.z) > rocks::render::SubsurfacePointAxisParallelLimit
            ? rocks::Vec3d(1.0, 0.0, 0.0)
            : rocks::Vec3d(0.0, 0.0, 1.0);
    const rocks::Vec3d side = Cross(d, crossAxis).TryNormalize().Value();
    const rocks::Vec3d up = Cross(side, d);
    const float* disk = rocks::render::SubsurfacePointTransmissionDisk[index];
    return (d + side * (disk[0] * invResolution) + up * (disk[1] * invResolution)) * -1.0;
}

// point 광원의 부호화 광학 깊이 범위다(셰이더 PointLightOpticalDepth — 32.7절). views는 면 여섯(면
// 순서)이다.
EncodedRange PointOpticalDepth(const TransmissionScene& scene, const ShadowViewReference* views,
                               const rocks::Vec3d& lightPosition, double invRadius,
                               const rocks::Vec3d& position, const rocks::Vec3d& normal,
                               double extinctionScale, double normalScale, Validity& validity,
                               bool centerFaceOnly = false) noexcept {
    const rocks::Vec3d toLight = lightPosition - position;
    const double distance = toLight.Length();
    const ShadowViewReference& center = views[PointShadowFace(toLight * -1.0)];
    if (!(distance * invRadius < 1.0)) {
        // UE처럼 반경 밖은 od 1이다(부호화 0.8 — 32.7.6절).
        const double outside = 1.0 - 1.0 / rocks::render::SubsurfaceMaxTransmissionProfileDistance;
        return EncodedRange{outside, outside};
    }

    if (!(distance > 0.0) || !(center.data[ShadowParametersRow].w > 0.0f)) {
        return EncodedRange{};
    }

    validity.axisParallel =
        rocks::math::Abs(toLight.z / distance) > rocks::render::SubsurfacePointAxisParallelLimit;

    const rocks::Vec3d d = toLight / distance;
    const rocks::Vec3d biased = position - normal * normalScale;
    const rocks::Mat4d centerToClip = rocks::Mat4d::FromRows(
        Row(center.data[0]), Row(center.data[1]), Row(center.data[2]), Row(center.data[3]));
    const double sceneDepth =
        centerToClip.TransformVector4(rocks::Vec4d::Point(biased)).w * invRadius;
    const double invResolution = center.data[ShadowSplitRow].x;
    const rocks::uint32 centerFace = PointShadowFace(toLight * -1.0);
    const double extinction =
        extinctionScale * rocks::render::SubsurfacePointExtinctionScale / invRadius;
    const double NoL = rocks::math::Clamp(Dot(d * -1.0, normal), 0.0, 1.0);
    double sumLarge = 0.0;
    double sumSmall = 0.0;
    for (rocks::uint32 index = 0; index < rocks::render::SubsurfacePointTransmissionSampleCount;
         ++index) {
        const rocks::Vec3d direction = PointTransmissionSampleDirection(d, invResolution, index);
        // centerFaceOnly면 표본마다 면을 다시 고르지 않는다(면 재선택 민감도 — 32.7.9절 리뷰 반영).
        const rocks::uint32 face = centerFaceOnly ? centerFace : PointShadowFace(direction);
        validity.crossFace = validity.crossFace || PointShadowFace(direction) != centerFace;
        const ShadowViewReference& view = views[face];
        // 배치되지 않은 면의 표본은 od 0이다(셰이더와 같다 — 32.7.6절).
        if (!(view.data[ShadowParametersRow].w > 0.0f)) {
            continue;
        }

        const rocks::Mat4d toClip = rocks::Mat4d::FromRows(Row(view.data[0]), Row(view.data[1]),
                                                           Row(view.data[2]), Row(view.data[3]));
        const rocks::Vec4d clip =
            toClip.TransformVector4(rocks::Vec4d::Point(lightPosition + direction));
        const rocks::Vec4d parameters = Row(view.data[ShadowParametersRow]);
        const rocks::Vec4d mapping = Row(view.data[ShadowMappingRow]);
        const rocks::Vec4d bounds = Row(view.data[ShadowBoundsRow]);
        const rocks::Vec4d extra = Row(view.data[ShadowExtraRow]);
        const double u =
            rocks::math::Clamp(clip.x / clip.w * mapping.x + mapping.y, bounds.x, bounds.z);
        const double v =
            rocks::math::Clamp(clip.y / clip.w * mapping.z + mapping.w, bounds.y, bounds.w);
        double low = 1.0;
        double high = 1.0;
        if (!StoredDepthRange(
                scene, view, static_cast<rocks::int32>(rocks::math::Floor(u * extra.x)),
                static_cast<rocks::int32>(rocks::math::Floor(v * extra.x)), low, high, validity)) {
            return EncodedRange{};
        }

        const auto shadowDepth = [&](double stored) noexcept {
            return (parameters.y + stored / parameters.z) * invRadius;
        };
        sumLarge += ReferenceSubsurfaceOpticalDepth(shadowDepth(low), sceneDepth, extinction,
                                                    normalScale, NoL);
        sumSmall += ReferenceSubsurfaceOpticalDepth(shadowDepth(high), sceneDepth, extinction,
                                                    normalScale, NoL);
    }

    const auto encode = [](double sum) noexcept {
        return 1.0 - sum / rocks::render::SubsurfacePointTransmissionSampleCount /
                         rocks::render::SubsurfaceMaxTransmissionProfileDistance;
    };
    return EncodedRange{encode(sumLarge), encode(sumSmall)};
}

// render view 하나의 투과 광원 그림자 view 재현 값이다(광원 데이터 순서).
struct LightShadowReference {
    ShadowViewReference views[rocks::render::MaxShadowCascades > PointShadowFaceCount
                                  ? rocks::render::MaxShadowCascades
                                  : PointShadowFaceCount];
    rocks::uint32 count = 0;
};

// 투과 광원의 부호화 광학 깊이 범위다(셰이더 ForwardLightShadow y 칸): directional은 view 깊이로
// 단을 고르고 전환 구간은 다음 단과 섞고, spot은 view 하나, point는 PointOpticalDepth다.
EncodedRange LightOpticalDepth(const TransmissionScene& scene, rocks::render::RenderLightKind kind,
                               const rocks::Array<rocks::shader::ShaderFloat4>& data,
                               const LightShadowReference& shadows, double viewDepth,
                               const rocks::Vec3d& translated, const rocks::Vec3d& normal,
                               const rocks::Vec3d& shrunk, double extinctionScale,
                               double normalScale, Validity& validity, double forcedBlend = -1.0,
                               bool pointCenterFaceOnly = false) noexcept {
    const rocks::Vec4d slot = Row(data[LightShadowSlot]);
    const rocks::uint32 count = static_cast<rocks::uint32>(slot.y + 0.5);
    const double fade = slot.z;
    if (count == 0) {
        return EncodedRange{};
    }

    if (count != shadows.count) {
        validity.valid = false;
        return EncodedRange{};
    }

    if (kind == rocks::render::RenderLightKind::Point) {
        const rocks::Vec4d light = Row(data[LightPositionSlot]);
        return PointOpticalDepth(scene, shadows.views, light.Xyz(), light.w, translated, normal,
                                 extinctionScale, normalScale, validity, pointCenterFaceOnly);
    }

    if (kind == rocks::render::RenderLightKind::Spot) {
        return ViewOpticalDepth(scene, shadows.views[0], shrunk, extinctionScale, normalScale, fade,
                                validity);
    }

    rocks::uint32 cascade = count;
    for (rocks::uint32 index = 0; index < count; ++index) {
        if (cascade == count && viewDepth < shadows.views[index].data[ShadowSplitRow].y) {
            cascade = index;
        }
    }

    if (cascade == count) {
        return EncodedRange{};
    }

    const rocks::Vec4d split = Row(shadows.views[cascade].data[ShadowSplitRow]);
    EncodedRange value = ViewOpticalDepth(scene, shadows.views[cascade], shrunk, extinctionScale,
                                          normalScale, fade, validity);
    // forcedBlend ≥ 0이면 그 가중으로 섞는다(섞기 민감도 — 32.7.8절 리뷰 반영).
    const double blend = forcedBlend >= 0.0 ? forcedBlend
                         : split.w > 0.0
                             ? rocks::math::Clamp((viewDepth - split.z) / split.w, 0.0, 1.0)
                             : 0.0;
    validity.cascade = cascade;
    validity.blend = blend;
    if (blend > 0.0) {
        const EncodedRange next =
            cascade + 1 < count ? ViewOpticalDepth(scene, shadows.views[cascade + 1], shrunk,
                                                   extinctionScale, normalScale, fade, validity)
                                : EncodedRange{};
        value.low = value.low + (next.low - value.low) * blend;
        value.high = value.high + (next.high - value.high) * blend;
    }

    return value;
}

// 셰이더 SubsurfaceShrunkPosition의 CPU 짝이다(translated world).
rocks::Vec3d ShrunkPosition(const rocks::render::RenderView& view, const rocks::Vec3d& translated,
                            const rocks::Vec3d& normal, double normalScale) noexcept {
    const rocks::Vec3d viewPosition = view.translatedWorldToView.TransformPoint(translated);
    const rocks::Vec3d viewNormal = view.translatedWorldToView.TransformVector(normal);
    const rocks::Vec4d clip = view.viewToClip.TransformVector4(rocks::Vec4d::Point(viewPosition));
    const rocks::Mat4d& projection = view.viewToClip;
    rocks::Vec3d shrunk;
    shrunk.z = viewPosition.z - normalScale * viewNormal.z;
    shrunk.x = (clip.x - normalScale * viewNormal.x - shrunk.z * projection.At(2, 0) -
                projection.At(3, 0)) /
               projection.At(0, 0);
    shrunk.y = (clip.y - normalScale * viewNormal.y - shrunk.z * projection.At(2, 1) -
                projection.At(3, 1)) /
               projection.At(1, 1);
    return view.viewToTranslatedWorld.TransformPoint(shrunk);
}

// 판 앞면 픽셀이 면 경계에서 TransmissionEdgeMargin 이상 안쪽인가다.
bool PlateFrontInterior(const ShadingModelSceneReadback& run,
                        const SubsurfaceTransmissionCase& transmission, rocks::uint32 plate,
                        rocks::int32 x, rocks::int32 y) noexcept {
    const rocks::uint32 front = plate * 8 + PlateFrontFace;
    for (rocks::int32 dy = -TransmissionEdgeMargin; dy <= TransmissionEdgeMargin; ++dy) {
        for (rocks::int32 dx = -TransmissionEdgeMargin; dx <= TransmissionEdgeMargin; ++dx) {
            const rocks::int32 nx = x + dx;
            const rocks::int32 ny = y + dy;
            if (nx < 0 || ny < 0 || nx >= run.size.x || ny >= run.size.y ||
                transmission.pixels[static_cast<rocks::usize>(ny) * run.size.x + nx].id != front) {
                return false;
            }
        }
    }

    return true;
}

// 판 표면이다(판 A M_ProfileSkinDefault — 장면 I profile A 큐브 표면에 profile A 행의 투과 값, 판 B
// M_ProfileTransmission — 같은 표면에 profile T 행의 이중 반사·투과 값, 투과 켬).
ReferenceSurface PlateSurface(const ShadingModelSceneReadback& run, const ShadingModelPixel& pixel,
                              rocks::uint32 plate) noexcept {
    ShadingModelPixel skin = pixel;
    skin.id = SubsurfaceProfileCubeSkinDefault * 8 + pixel.id % 8;
    ReferenceSurface surface = ShadingModelPixelSurface(run, skin);
    const rocks::uint32 row = plate == SubsurfaceTransmissionPlateB
                                  ? run.subsurfaceProfileRows[SubsurfaceProfileSceneTransmission]
                                  : SubsurfaceProfileCubeRow(run, SubsurfaceProfileCubeSkinDefault);
    surface.subsurfaceProfileDualSpecular =
        SubsurfaceProfileAtlasTexel(run, row, rocks::render::SubsurfaceDualSpecularColumn).Xyz();
    const rocks::Vec4d params =
        SubsurfaceProfileAtlasTexel(run, row, rocks::render::SubsurfaceTransmissionColumn);
    surface.subsurfaceProfileTransmission = true;
    surface.subsurfaceTransmissionParams.extinctionScale =
        params.x / rocks::render::SubsurfaceExtinctionScaleEncode;
    surface.subsurfaceTransmissionParams.normalScale = params.y;
    surface.subsurfaceTransmissionParams.scatteringDistribution = params.z * 2.0 - 1.0;
    surface.subsurfaceTransmissionParams.oneOverIor = params.w;
    for (rocks::uint32 index = 0; index < rocks::render::SubsurfaceTransmissionProfileSize;
         ++index) {
        surface.subsurfaceTransmissionProfile[index] =
            SubsurfaceProfileAtlasTexel(run, row,
                                        rocks::render::SubsurfaceTransmissionProfileColumn + index)
                .Xyz();
    }

    return surface;
}

bool Within(const rocks::Vec3d& actual, const rocks::Vec3d& expected, double absolute,
            double relative) noexcept {
    for (rocks::usize channel = 0; channel < 3; ++channel) {
        if (!(rocks::math::Abs(actual[channel] - expected[channel]) <=
              absolute + relative * rocks::math::Abs(expected[channel]))) {
            return false;
        }
    }

    return true;
}

// actual이 두 CPU 끝(a, b — D16 반올림 경계 범위) 사이에 채널마다 대조 허용(2/255 + 3%)을 더한 구간
// 안인가다.
bool WithinRange(const rocks::Vec3d& actual, const rocks::Vec3d& a,
                 const rocks::Vec3d& b) noexcept {
    for (rocks::usize channel = 0; channel < 3; ++channel) {
        const double low = rocks::math::Min(a[channel], b[channel]);
        const double high = rocks::math::Max(a[channel], b[channel]);
        const double value = actual[channel];
        if (!(value >= low - (TransmissionAbsoluteTolerance +
                              TransmissionRelativeTolerance * rocks::math::Abs(low)) &&
              value <= high + (TransmissionAbsoluteTolerance +
                               TransmissionRelativeTolerance * rocks::math::Abs(high)))) {
            return false;
        }
    }

    return true;
}

bool NearZero(const rocks::Vec3d& value) noexcept {
    return Within(value, rocks::Vec3d(), TransmissionZeroTolerance, 0.0);
}

double MaxChannel(const rocks::Vec3d& value) noexcept {
    return rocks::math::Max(value.x, rocks::math::Max(value.y, value.z));
}

// 축소 위치의 UE 그대로 재구성이다(32.6.19절 리뷰 반영 — UE ShadowProjectionPixelShader
// ScreenPosition = (ndc.xy × W, W)에서 NS × view 법선을 빼고, ScreenToShadowMatrix처럼 (S.x, S.y,
// S.z × M22 + M32, S.z)를 clip으로 보고 역투영한다). ShrunkPosition의 view 공간 해법과 독립인
// 계산이다.
rocks::Vec3d LiteralUeShrunkPosition(const rocks::render::RenderView& view,
                                     const rocks::Vec3d& translated, const rocks::Vec3d& normal,
                                     double normalScale) noexcept {
    const rocks::Vec3d viewNormal = view.translatedWorldToView.TransformVector(normal);
    const rocks::Vec4d clip = view.viewToClip.TransformVector4(
        rocks::Vec4d::Point(view.translatedWorldToView.TransformPoint(translated)));
    const double w = clip.w;
    const rocks::Vec3d screen(clip.x / w * w - normalScale * viewNormal.x,
                              clip.y / w * w - normalScale * viewNormal.y,
                              w - normalScale * viewNormal.z);
    const rocks::Vec4d shrunkClip(screen.x, screen.y,
                                  screen.z * view.viewToClip.At(2, 2) + view.viewToClip.At(3, 2),
                                  screen.z);
    const rocks::Vec4d viewPoint =
        view.viewToClip.TryInverse().Value().TransformVector4(shrunkClip);
    return view.viewToTranslatedWorld.TransformPoint(viewPoint.Xyz() / viewPoint.w);
}

// Deferred view 하나의 대조 집계다.
struct ViewTally {
    rocks::uint32 compared = 0;
    rocks::uint32 visible = 0;
    rocks::uint32 invalid = 0;
    rocks::uint32 mismatches = 0;
    // 해독 광학 깊이가 경우의 범위 밖인 대조 픽셀 수다.
    rocks::uint32 outOfBand = 0;
    // D16 반올림 경계에 걸려 두 끝이 다른 대조 픽셀 수다(진단 출력).
    rocks::uint32 ambiguous = 0;
    // point 대체 축 갈래(|d.z| > 한계)를 탄 대조 픽셀 수다.
    rocks::uint32 axisParallel = 0;
    // point 표본이 면 경계를 넘은 대조 픽셀 수와, 그 가운데 표본 면을 중심 면으로 고정한 CPU 색이
    // 기대 범위 밖인 수(GPU가 면을 다시 고르지 않으면 어긋나는 픽셀 — 32.7.9절 리뷰 반영)다.
    rocks::uint32 crossFace = 0;
    rocks::uint32 crossFaceSensitive = 0;
    // 섞기 가중이 (0, 1) 안인(cascade 전환 구간) 대조 픽셀 수와, 그 가운데 가중을 0·1로 강제한 CPU
    // 색이 둘 다 기대 범위 밖인 수(GPU가 섞지 않았거나 한 단만 읽었으면 어긋나는 픽셀)다.
    rocks::uint32 blended = 0;
    rocks::uint32 blendSensitive = 0;
    // 가중을 0·1로 강제한 해독 광학 깊이 합(전환 구간 픽셀 — 단마다 평균 진단 출력)이다.
    double forcedOpticalDepth[2] = {};
    // 대조 픽셀 CPU 투과 색의 채널 최대(보임 하한 진단 출력)다.
    double maximumExpected = 0.0;
    // 대조 픽셀 해독 광학 깊이의 최소·최대(진단 출력)다.
    double minimumOpticalDepth = 1e300;
    double maximumOpticalDepth = -1e300;
    // 빠진 픽셀의 까닭별 수(Blocker* — 첫 교차 instance, 빗나감, 판의 다른 면)다.
    rocks::uint32 blockers[BlockerCount] = {};
};

void PrintMismatch(ViewTally& tally, const char* label, const char* name, const char* what,
                   rocks::int32 x, rocks::int32 y, const rocks::Vec3d& actual,
                   const rocks::Vec3d& expected) noexcept {
    if (tally.mismatches++ < PrintedMismatches) {
        printf("    %s scene I %s transmission %s (%d, %d): GPU (%.5f, %.5f, %.5f) CPU (%.5f, "
               "%.5f, %.5f)\n",
               label, name, what, x, y, actual.x, actual.y, actual.z, expected.x, expected.y,
               expected.z);
    }
}

// 투과 경우 하나를 대조한다(켬 프레임 — directional은 끔 프레임 음성도).
void CheckTransmissionCase(const char* label, const ShadingModelSceneReadback& run,
                           rocks::uint32 caseIndex, ShadingModelSceneCheck check) noexcept {
    const SubsurfaceTransmissionCase& transmission = run.transmissionCases[caseIndex];
    const char* caseName = TransmissionCaseNames[caseIndex];
    const bool directional = caseIndex == TransmissionCaseDirectional;
    check(transmission.present, "scene I transmission frames render and read back");
    if (!transmission.present) {
        return;
    }

    const char* name = caseName;

    // 장면 색 readback이 모두 있다(Deferred 셋은 GBuffer D를 받는 형식에서만 본다).
    const rocks::usize pixelCount = static_cast<rocks::usize>(run.size.x) * run.size.y;
    const rocks::usize colorBytes = pixelCount * 4 * sizeof(rocks::uint16);
    bool sized = transmission.pixels.Size() == pixelCount;
    for (rocks::uint32 target = 0; target < TransmissionTargetCount; ++target) {
        const bool needed = target == TransmissionTargetForward || run.deferredCustomData;
        sized = sized &&
                (!needed || (transmission.on[target].Size() == colorBytes &&
                             (!directional || run.transmissionOff[target].Size() == colorBytes)));
    }

    check(sized, "scene I transmission frames read back every compared scene color");
    if (!sized) {
        return;
    }

    TransmissionScene scene = MakeScene(run, transmission);
    // Deferred view마다 광원 그림자 view의 CPU 재현 값이다(광원 데이터 순서 = 설정 순서 —
    // directional은 그 view의 cascade, local은 광원의 view 전부).
    LightShadowReference shadows[SubsurfaceTransmissionDeferredViews];
    for (rocks::uint32 view = 0; view < SubsurfaceTransmissionDeferredViews; ++view) {
        const rocks::Array<rocks::shader::ShaderFloat4>& data = transmission.lightData[view];
        const rocks::usize first = data.Size() > LightShadowSlot
                                       ? static_cast<rocks::usize>(data[LightShadowSlot].x + 0.5)
                                       : 0;
        LightShadowReference& reference = shadows[view];
        const rocks::uint32 capacity =
            static_cast<rocks::uint32>(sizeof(reference.views) / sizeof(reference.views[0]));
        for (const rocks::render::ShadowViewSetup& setup : transmission.shadowViews) {
            const bool cascade = setup.kind == rocks::render::ShadowViewKind::Cascade;
            if (cascade !=
                    (transmission.light.kind == rocks::render::RenderLightKind::Directional) ||
                (cascade && setup.viewIndex != run.transmissionViewIndex[view]) ||
                reference.count >= capacity) {
                continue;
            }

            const rocks::usize at = first + reference.count * rocks::render::ShadowViewFloat4Count;
            if (at + rocks::render::ShadowViewFloat4Count > data.Size()) {
                break;
            }

            ShadowViewReference& shadow = reference.views[reference.count++];
            shadow.data = &data[at];
            shadow.setup = &setup;
            shadow.toClip = rocks::render::TranslatedWorldToShadowClip(setup, scene.cameraLocation);
            shadow.fromClip = shadow.toClip.TryInverse().Value();
            shadow.origin = setup.origin - scene.cameraLocation;
        }
    }

    // cascade 전환 경우: Deferred view마다 단 둘이 모두 배치되었다(32.7.8절).
    if (caseIndex == TransmissionCaseCascadeBlend) {
        for (const LightShadowReference& reference : shadows) {
            bool placed = reference.count == TransmissionCascadeCount;
            for (rocks::uint32 index = 0; placed && index < reference.count; ++index) {
                placed = reference.views[index].setup->placed;
            }

            check(placed, "scene I cascade blend light places both cascades");
        }
    }

    // spot 경우: 광원 데이터의 해상도 fade가 렌더러 식(LocalLightScreenRadius × texel 배율 →
    // ComputeLocalShadowResolution)과 같고 1보다 작다(32.7.8절 — CPU 부호화는 그 fade를 쓴다).
    // 렌더러는 프레임 view들의 반경 최댓값을 쓴다. 장면 I의 view(Forward+·Deferred 둘)는 모두 같은
    // 카메라·크기라 투과 view 하나의 반경과 같다(다른 view를 더하면 이 기대값도 최댓값으로 바꾼다).
    if (caseIndex == TransmissionCaseSpot) {
        const double expectedFade =
            rocks::render::ComputeLocalShadowResolution(
                rocks::render::LocalLightScreenRadius(run.transmissionView, transmission.light) *
                    run.shadowSettings.texelsPerPixelSpot,
                transmission.light.shadowResolutionScale, run.shadowSettings)
                .fadeAlpha;
        for (rocks::uint32 view = 0; view < SubsurfaceTransmissionDeferredViews; ++view) {
            const rocks::Array<rocks::shader::ShaderFloat4>& data = transmission.lightData[view];
            const double fade = data.Size() > LightShadowSlot ? Row(data[LightShadowSlot]).z : -1.0;
            printf("    %s scene I %s transmission shadow fade %.5f (expected %.5f)\n", label,
                   caseName, fade, expectedFade);
            check(rocks::math::Abs(fade - expectedFade) <= SpotFadeTolerance &&
                      fade > MinimumSpotFade && fade < MaximumSpotFade,
                  "scene I spot transmission uses the renderer's resolution fade below 1");
        }
    }

    const rocks::render::RenderView& renderView = run.transmissionView;
    const double preExposure = renderView.preExposure;
    // 판마다 대조한다(두께 계단 경우만 판 둘 — 32.7.7절). 판의 산란 끔 view 해독 광학 깊이 평균과
    // 판 B 축소 민감 픽셀 수를 모은다.
    const rocks::uint32 plateCount = transmission.hasPlateB ? 2u : 1u;
    double plateMeanOpticalDepth[2] = {};
    rocks::uint32 shrinkSensitive = 0;
    for (rocks::uint32 plateSlot = 0; plateSlot < plateCount; ++plateSlot) {
        const rocks::uint32 plate =
            plateSlot == 0 ? SubsurfaceTransmissionPlate : SubsurfaceTransmissionPlateB;
        scene.targetPlate = plate;
        name = !transmission.hasPlateB ? caseName
               : plateSlot == 0        ? TransmissionPlateAName
                                       : TransmissionPlateBName;
        double opticalDepthSum = 0.0;
        rocks::uint32 opticalDepthCount = 0;
        rocks::uint32 forwardCompared = 0;
        rocks::uint32 negativeMismatches = 0;
        ViewTally tallies[SubsurfaceTransmissionDeferredViews];
        ViewTally recombine;
        const auto negative = [&](const rocks::Array<rocks::uint8>& bytes, rocks::usize index,
                                  bool alpha, const char* what, rocks::int32 x,
                                  rocks::int32 y) noexcept {
            const rocks::Vec3d color = ShadingModelColorAt(bytes, index);
            const bool zero =
                NearZero(color) && (!alpha || rocks::math::Abs(ShadingModelAlphaAt(bytes, index)) <=
                                                  TransmissionZeroTolerance);
            if (!zero && negativeMismatches++ < PrintedMismatches) {
                printf("    %s scene I %s transmission %s (%d, %d) not black: (%.5f, %.5f, %.5f)\n",
                       label, name, what, x, y, color.x, color.y, color.z);
            }
        };

        for (rocks::int32 y = 0; y < run.size.y; ++y) {
            for (rocks::int32 x = 0; x < run.size.x; ++x) {
                if (!PlateFrontInterior(run, transmission, plate, x, y)) {
                    continue;
                }

                const rocks::usize index = static_cast<rocks::usize>(y) * run.size.x + x;
                const ShadingModelPixel& pixel = transmission.pixels[index];
                ++forwardCompared;
                // 음성: Forward+(투과 없음)는 0이다.
                negative(transmission.on[TransmissionTargetForward], index, false, "Forward+ on", x,
                         y);
                if (directional) {
                    negative(run.transmissionOff[TransmissionTargetForward], index, false,
                             "Forward+ off", x, y);
                }

                if (!run.deferredCustomData) {
                    continue;
                }

                // 음성: 투과 끔 프레임의 Deferred view는 0이다.
                if (directional) {
                    negative(run.transmissionOff[TransmissionTargetDeferred], index, false,
                             "scatter-off Deferred off", x, y);
                    negative(run.transmissionOff[TransmissionTargetScatterLit], index, true,
                             "scatter-on lit off", x, y);
                    negative(run.transmissionOff[TransmissionTargetScatterFinal], index, false,
                             "scatter-on final off", x, y);
                }

                const ReferenceSurface surface = PlateSurface(run, pixel, plate);
                rocks::Vec3d normal;
                ReferenceLightingInputs inputs;
                inputs.subsurfaceTransmittanceDistance = renderView.subsurfaceTransmittanceDistance;
                ReferenceSurface shaded = ShadingModelQuantizedSurface(
                    surface, pixel.normal, normal, inputs.gbufferAmbientOcclusion);
                shaded.subsurfaceProfileDualLobe = true;
                const double normalScale = shaded.subsurfaceTransmissionParams.normalScale *
                                           rocks::render::SubsurfaceTransmissionNormalScaleFactor;
                const rocks::Vec3d translated = pixel.position - renderView.cameraLocation;
                const rocks::Vec3d shrunk =
                    ShrunkPosition(renderView, translated, normal, normalScale);
                const double viewDepth =
                    renderView.translatedWorldToView.TransformPoint(translated).z;
                for (rocks::uint32 view = 0; view < SubsurfaceTransmissionDeferredViews; ++view) {
                    ViewTally& tally = tallies[view];
                    Validity validity;
                    const EncodedRange encoded = LightOpticalDepth(
                        scene, transmission.light.kind, transmission.lightData[view], shadows[view],
                        viewDepth, translated, normal, shrunk,
                        shaded.subsurfaceTransmissionParams.extinctionScale, normalScale, validity);
                    if (!validity.valid) {
                        ++tally.invalid;
                        ++tally.blockers[validity.blocker < BlockerCount ? validity.blocker
                                                                         : BlockerMiss];
                        continue;
                    }

                    // 해독 광학 깊이(low 끝 — 큰 쪽, high 끝 — 작은 쪽)다.
                    const double decodedLarge =
                        (1.0 - encoded.low) *
                        rocks::render::SubsurfaceMaxTransmissionProfileDistance;
                    const double decodedSmall =
                        (1.0 - encoded.high) *
                        rocks::render::SubsurfaceMaxTransmissionProfileDistance;
                    if (!(decodedSmall >= MinimumDecodedOpticalDepth[caseIndex] &&
                          decodedLarge <= MaximumDecodedOpticalDepth[caseIndex])) {
                        ++tally.outOfBand;
                    }

                    tally.ambiguous += encoded.low != encoded.high ? 1u : 0u;
                    if (view == SubsurfaceTransmissionScatterOff) {
                        opticalDepthSum += 0.5 * (decodedSmall + decodedLarge);
                        ++opticalDepthCount;
                    }

                    tally.axisParallel += validity.axisParallel ? 1u : 0u;
                    tally.crossFace += validity.crossFace ? 1u : 0u;
                    tally.minimumOpticalDepth =
                        rocks::math::Min(tally.minimumOpticalDepth, decodedSmall);
                    tally.maximumOpticalDepth =
                        rocks::math::Max(tally.maximumOpticalDepth, decodedLarge);

                    // 범위 두 끝의 CPU 값이다(반올림 경계가 없으면 같다).
                    ReferenceSurface lit = shaded;
                    lit.subsurfaceScatterAlbedo = view == SubsurfaceTransmissionScatterOn;
                    rocks::Vec3d expected[2];
                    double expectedAlpha[2] = {};
                    const double ends[2] = {encoded.low, encoded.high};
                    for (rocks::uint32 end = 0; end < 2; ++end) {
                        ReferenceLightShadow shadow;
                        shadow.transmission = ends[end];
                        const ReferenceLightSplit split = ReferenceLightContributionSplit(
                            lit, pixel.position, normal, pixel.toCamera, transmission.light, shadow,
                            inputs);
                        expected[end] = (split.diffuse + split.specular) * preExposure;
                        expectedAlpha[end] = ReferenceLuminance(split.diffuse) * preExposure;
                    }

                    // 판 B: 축소 없는 위치의 CPU 색(두 끝)이 둘 다 축소 기준 기대 범위(대조와 같은
                    // 허용) 밖인 픽셀을 센다. 그런 픽셀에서 GPU가 기대와 맞으면 축소를 한
                    // 것이다(32.7.7절 리뷰 반영 — 광학 깊이 차만으로는 색 허용에 묻힐 수 있다).
                    if (view == SubsurfaceTransmissionScatterOff &&
                        plate == SubsurfaceTransmissionPlateB) {
                        Validity unshrunkValidity;
                        const EncodedRange unshrunk = LightOpticalDepth(
                            scene, transmission.light.kind, transmission.lightData[view],
                            shadows[view], viewDepth, translated, normal, translated,
                            shaded.subsurfaceTransmissionParams.extinctionScale, normalScale,
                            unshrunkValidity);
                        const double unshrunkEnds[2] = {unshrunk.low, unshrunk.high};
                        bool separated = unshrunkValidity.valid;
                        for (rocks::uint32 end = 0; separated && end < 2; ++end) {
                            ReferenceLightShadow shadow;
                            shadow.transmission = unshrunkEnds[end];
                            const ReferenceLightSplit split = ReferenceLightContributionSplit(
                                lit, pixel.position, normal, pixel.toCamera, transmission.light,
                                shadow, inputs);
                            separated = !WithinRange((split.diffuse + split.specular) * preExposure,
                                                     expected[0], expected[1]);
                        }

                        shrinkSensitive += separated ? 1u : 0u;
                    }

                    if (caseIndex == TransmissionCaseCascadeBlend && validity.blend > 0.0 &&
                        validity.blend < 1.0) {
                        bool separated = true;
                        for (rocks::uint32 forced = 0; forced < 2; ++forced) {
                            Validity forcedValidity;
                            const EncodedRange single = LightOpticalDepth(
                                scene, transmission.light.kind, transmission.lightData[view],
                                shadows[view], viewDepth, translated, normal, shrunk,
                                shaded.subsurfaceTransmissionParams.extinctionScale, normalScale,
                                forcedValidity, static_cast<double>(forced));
                            const double singleEnds[2] = {single.low, single.high};
                            tally.forcedOpticalDepth[forced] +=
                                (1.0 - single.low) *
                                rocks::render::SubsurfaceMaxTransmissionProfileDistance;
                            separated = separated && forcedValidity.valid;
                            for (rocks::uint32 end = 0; separated && end < 2; ++end) {
                                ReferenceLightShadow shadow;
                                shadow.transmission = singleEnds[end];
                                const ReferenceLightSplit split = ReferenceLightContributionSplit(
                                    lit, pixel.position, normal, pixel.toCamera, transmission.light,
                                    shadow, inputs);
                                separated =
                                    !WithinRange((split.diffuse + split.specular) * preExposure,
                                                 expected[0], expected[1]);
                            }
                        }

                        tally.blendSensitive += separated ? 1u : 0u;
                    }

                    if (caseIndex == TransmissionCasePointEdge && validity.crossFace) {
                        Validity fixedValidity;
                        const EncodedRange fixed = LightOpticalDepth(
                            scene, transmission.light.kind, transmission.lightData[view],
                            shadows[view], viewDepth, translated, normal, shrunk,
                            shaded.subsurfaceTransmissionParams.extinctionScale, normalScale,
                            fixedValidity, -1.0, true);
                        const double fixedEnds[2] = {fixed.low, fixed.high};
                        bool separated = fixedValidity.valid;
                        for (rocks::uint32 end = 0; separated && end < 2; ++end) {
                            ReferenceLightShadow shadow;
                            shadow.transmission = fixedEnds[end];
                            const ReferenceLightSplit split = ReferenceLightContributionSplit(
                                lit, pixel.position, normal, pixel.toCamera, transmission.light,
                                shadow, inputs);
                            separated = !WithinRange((split.diffuse + split.specular) * preExposure,
                                                     expected[0], expected[1]);
                        }

                        tally.crossFaceSensitive += separated ? 1u : 0u;
                    }

                    ++tally.compared;
                    tally.blended += validity.blend > 0.0 && validity.blend < 1.0 ? 1u : 0u;
                    tally.visible += MaxChannel(expected[0]) > TransmissionVisibleColor ? 1u : 0u;
                    tally.maximumExpected =
                        rocks::math::Max(tally.maximumExpected, MaxChannel(expected[0]));
                    if (view == SubsurfaceTransmissionScatterOff) {
                        const rocks::Vec3d actual =
                            ShadingModelColorAt(transmission.on[TransmissionTargetDeferred], index);
                        if (!WithinRange(actual, expected[0], expected[1])) {
                            if (tally.mismatches < PrintedMismatches) {
                                printf("    %s scene I %s transmission pixel (%d, %d): cascade %u "
                                       "blend %.4f decoded optical depth %.4f-%.4f view depth "
                                       "%.3f\n",
                                       label, name, x, y, validity.cascade, validity.blend,
                                       decodedSmall, decodedLarge, viewDepth);
                            }

                            PrintMismatch(tally, label, name, "scatter-off Deferred", x, y, actual,
                                          expected[0]);
                        }

                        continue;
                    }

                    const rocks::Array<rocks::uint8>& litBytes =
                        transmission.on[TransmissionTargetScatterLit];
                    const rocks::Vec3d actual = ShadingModelColorAt(litBytes, index);
                    const double alpha = ShadingModelAlphaAt(litBytes, index);
                    if (!WithinRange(actual, expected[0], expected[1]) ||
                        !WithinRange(
                            rocks::Vec3d(alpha, alpha, alpha),
                            rocks::Vec3d(expectedAlpha[0], expectedAlpha[0], expectedAlpha[0]),
                            rocks::Vec3d(expectedAlpha[1], expectedAlpha[1], expectedAlpha[1]))) {
                        PrintMismatch(tally, label, name, "scatter-on lit", x, y, actual,
                                      expected[0]);
                    }

                    const rocks::Vec3d final =
                        ShadingModelColorAt(transmission.on[TransmissionTargetScatterFinal], index);
                    const rocks::Vec3d recombined =
                        ReferenceSubsurfaceRecombine(actual, alpha, shaded.baseColor);
                    ++recombine.compared;
                    if (!Within(final, recombined, RecombineAbsoluteTolerance,
                                RecombineRelativeTolerance)) {
                        PrintMismatch(recombine, label, name, "scatter-on recombined", x, y, final,
                                      recombined);
                    }
                }
            }
        }

        const ViewTally& off = tallies[SubsurfaceTransmissionScatterOff];
        const ViewTally& on = tallies[SubsurfaceTransmissionScatterOn];
        printf(
            "    %s scene I %s transmission: %u Forward+ px, scatter-off %u/%u visible (%u "
            "skipped), scatter-on %u/%u visible (%u skipped), mismatches %u/%u/%u, negative %u\n",
            label, name, forwardCompared, off.visible, off.compared, off.invalid, on.visible,
            on.compared, on.invalid, off.mismatches, on.mismatches, recombine.mismatches,
            negativeMismatches);
        // 빠진 픽셀의 까닭(산란 끔 view — 첫 교차가 큐브 0–4, 판의 다른 면, 빗나감)이다.
        printf(
            "    %s scene I %s transmission skipped by: cubes %u %u %u %u %u, plates %u %u, plate "
            "side %u, miss %u\n",
            label, name, off.blockers[0], off.blockers[1], off.blockers[2], off.blockers[3],
            off.blockers[4], off.blockers[SubsurfaceTransmissionPlate],
            off.blockers[SubsurfaceTransmissionPlateB], off.blockers[BlockerPlateOtherFace],
            off.blockers[BlockerMiss]);
        if (off.compared > 0) {
            printf("    %s scene I %s transmission decoded optical depth %.4f-%.4f (band "
                   "%.4f-%.4f), %u px on a D16 rounding edge, CPU maximum %.5f (visible above "
                   "%.5f)\n",
                   label, name, off.minimumOpticalDepth, off.maximumOpticalDepth,
                   MinimumDecodedOpticalDepth[caseIndex], MaximumDecodedOpticalDepth[caseIndex],
                   off.ambiguous, off.maximumExpected, TransmissionVisibleColor);
            if (caseIndex == TransmissionCasePointAxis) {
                printf("    %s scene I %s transmission: %u px on the axis-parallel fallback\n",
                       label, name, off.axisParallel);
            }

            if (caseIndex == TransmissionCasePointEdge) {
                printf(
                    "    %s scene I %s transmission: %u px sample across a cube face boundary, %u "
                    "px separate per-sample faces from the center face alone\n",
                    label, name, off.crossFace, off.crossFaceSensitive);
            }

            if (caseIndex == TransmissionCaseCascadeBlend) {
                printf("    %s scene I %s transmission: %u px blend two cascades, %u px separate "
                       "the blend from either cascade alone, mean decoded optical depth cascade 0 "
                       "%.4f cascade 1 %.4f\n",
                       label, name, off.blended, off.blendSensitive,
                       off.blended > 0 ? off.forcedOpticalDepth[0] / off.blended : 0.0,
                       off.blended > 0 ? off.forcedOpticalDepth[1] / off.blended : 0.0);
            }
        }

        check(forwardCompared >= MinimumTransmissionPixels,
              "scene I transmission finds plate front pixels away from the face edges");
        check(negativeMismatches == 0,
              "scene I transmission is black in Forward+ and with the light's transmission off");
        plateMeanOpticalDepth[plateSlot] =
            opticalDepthCount > 0 ? opticalDepthSum / opticalDepthCount : 0.0;
        if (!run.deferredCustomData) {
            continue;
        }

        for (const ViewTally& tally : tallies) {
            check(tally.visible >= MinimumTransmissionPixels,
                  "scene I transmission compares enough visible plate pixels per Deferred view");
            check(tally.mismatches == 0,
                  "scene I Deferred transmission matches the CPU optical depth reference");
            check(tally.outOfBand == 0,
                  "scene I transmission optical depth of the plate stays in the expected band");
            if (caseIndex == TransmissionCasePointAxis) {
                check(tally.axisParallel >= MinimumAxisParallelPixels,
                      "scene I point transmission exercises the axis-parallel fallback");
            }

            if (caseIndex == TransmissionCasePointEdge) {
                check(tally.crossFace >= MinimumCrossFacePixels,
                      "scene I point transmission samples across a cube face boundary");
                check(tally.crossFaceSensitive >= MinimumCrossFacePixels,
                      "scene I point transmission color separates per-sample face selection from "
                      "the center face alone");
            }

            if (caseIndex == TransmissionCaseCascadeBlend) {
                check(tally.blended >= MinimumTransmissionPixels,
                      "scene I transmission blends two cascades in the transition band");
                check(tally.blendSensitive >= MinimumTransmissionPixels,
                      "scene I transmission color separates the cascade blend from either "
                      "cascade alone");
            }
        }

        check(recombine.mismatches == 0,
              "scene I recombined transmission matches the CPU recombine of the lighting pass");
    }

    // 두께 계단(32.7.7절): 두께·법선 배율이 다른 두 판의 광학 깊이가 다르고, 판 B 축소가 결과를
    // 바꾼다.
    if (transmission.hasPlateB && run.deferredCustomData) {
        const double difference =
            rocks::math::Abs(plateMeanOpticalDepth[1] - plateMeanOpticalDepth[0]);
        printf("    %s scene I %s: decoded optical depth plate A %.4f, plate B %.4f, %u plate B px "
               "whose unshrunk color falls outside the tolerance\n",
               label, caseName, plateMeanOpticalDepth[0], plateMeanOpticalDepth[1],
               shrinkSensitive);
        check(difference >= MinimumStepOpticalDepthDifference,
              "scene I transmission optical depth follows the plate thickness");
        check(shrinkSensitive >= MinimumTransmissionPixels,
              "scene I transmission color separates the shrunk receiver position from the "
              "unshrunk one");
    }
}

} // namespace

SubsurfaceTransmissionCase::SubsurfaceTransmissionCase(rocks::Allocator& allocator) noexcept
    : pixels(allocator), shadowViews(allocator),
      lightData{rocks::Array<rocks::shader::ShaderFloat4>(allocator),
                rocks::Array<rocks::shader::ShaderFloat4>(allocator)},
      on{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
         rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)} {
}

namespace {

// UE CalcCubemapVectorAndFaceIndex의 면이다(+X 0, −X 1, +Y 2, −Y 3, +Z 4, −Z 5 — 주축, 동점은 X·Y
// 먼저, ShadowProjectionCommon.ush:122–147). 하드웨어 cube 표본의 면 선택도 주축이다.
rocks::uint32 UeCubeFace(const rocks::Vec3d& v) noexcept {
    const double x = rocks::math::Abs(v.x);
    const double y = rocks::math::Abs(v.y);
    const double z = rocks::math::Abs(v.z);
    const double maximum = rocks::math::Max(x, rocks::math::Max(y, z));
    if (maximum == x) {
        return v.x >= 0.0 ? 0u : 1u;
    }

    if (maximum == y) {
        return v.y >= 0.0 ? 2u : 3u;
    }

    return v.z >= 0.0 ? 4u : 5u;
}

// 주축 둘의 |성분| 차가 동점 한계 안인가다(장치마다 면 선택이 다를 수 있어 golden에서 뺀다).
bool CubeFaceTie(const rocks::Vec3d& v) noexcept {
    double values[3] = {rocks::math::Abs(v.x), rocks::math::Abs(v.y), rocks::math::Abs(v.z)};
    for (rocks::uint32 i = 0; i < 2; ++i) {
        for (rocks::uint32 j = i + 1; j < 3; ++j) {
            if (values[j] > values[i]) {
                const double swap = values[i];
                values[i] = values[j];
                values[j] = swap;
            }
        }
    }

    return values[0] - values[1] < CrossFaceGoldenTieLimit;
}

// 면 축(UE 면 번호 — +X 0 … −Z 5)이다.
rocks::Vec3d CubeFaceAxis(rocks::uint32 face) noexcept {
    const double sign = (face & 1u) == 0u ? 1.0 : -1.0;
    return face < 2u   ? rocks::Vec3d(sign, 0.0, 0.0)
           : face < 4u ? rocks::Vec3d(0.0, sign, 0.0)
                       : rocks::Vec3d(0.0, 0.0, sign);
}

} // namespace

void CheckPointCrossFaceGolden(ShadingModelSceneCheck check) noexcept {
    const rocks::Vec3d lightPosition(12.0, -7.0, 30.0);
    rocks::render::RenderLightDesc light;
    light.kind = rocks::render::RenderLightKind::Point;
    light.position = lightPosition;
    light.attenuationRadius = CrossFaceGoldenRadius;
    const rocks::render::ShadowSettings settings;
    const double invRadius = 1.0 / CrossFaceGoldenRadius;
    // 방향(표본 → 광원)의 중심: −X/−Y 면 경계(방위 45° — 광원 → 표본은 225°), 고도 0°·20°, 세 면
    // 모서리.
    const double centers[][2] = {{45.0, 0.0}, {45.0, 20.0}, {45.0, 35.26438968275466}};
    rocks::uint32 compared = 0;
    rocks::uint32 crossings = 0;
    rocks::uint32 directionErrors = 0;
    rocks::uint32 faceErrors = 0;
    rocks::uint32 centerErrors = 0;
    rocks::uint32 depthErrors = 0;
    for (const rocks::uint32 resolution : CrossFaceGoldenResolutions) {
        const double invResolution = 1.0 / static_cast<double>(resolution);
        for (const auto& around : centers) {
            for (rocks::int32 a = -CrossFaceGoldenSteps; a <= CrossFaceGoldenSteps; ++a) {
                for (rocks::int32 e = -CrossFaceGoldenSteps; e <= CrossFaceGoldenSteps; ++e) {
                    // 한 단계는 texel 각도의 반쯤(라디안 invResolution)이다.
                    const double azimuth =
                        rocks::math::DegreesToRadians(around[0]) + a * invResolution;
                    const double elevation =
                        rocks::math::DegreesToRadians(around[1]) + e * invResolution;
                    const rocks::Vec3d d(rocks::math::Cos(elevation) * rocks::math::Cos(azimuth),
                                         rocks::math::Cos(elevation) * rocks::math::Sin(azimuth),
                                         rocks::math::Sin(elevation));
                    if (rocks::math::Abs(d.z) > rocks::render::SubsurfacePointAxisParallelLimit ||
                        CubeFaceTie(d)) {
                        continue;
                    }

                    // UE: SideVector = normalize(cross(L, Z)) × r, UpVector = cross(side, L) × r.
                    const rocks::Vec3d ueSide =
                        Cross(d, rocks::Vec3d(0.0, 0.0, 1.0)).TryNormalize().Value();
                    const rocks::Vec3d ueUp = Cross(ueSide, d);
                    const rocks::uint32 ueCenter = UeCubeFace(d);
                    const rocks::Vec3d position = lightPosition - d * CrossFaceGoldenDistance;
                    const rocks::Vec3d normal =
                        (d + rocks::Vec3d(0.1, -0.2, 0.05)).TryNormalize().Value();
                    const rocks::Vec3d biased = position - normal * CrossFaceGoldenNormalScale;
                    // Rocks 중심 면(광원 → 표본)과 수신 깊이(그 면 그림자 view의 clip w ×
                    // invRadius).
                    const rocks::uint32 center = PointShadowFace((lightPosition - position) * -1.0);
                    centerErrors += center != ueCenter ? 1u : 0u;
                    const rocks::render::ShadowViewSetup setup = rocks::render::MakePointFaceShadow(
                        light, 0, center, resolution, 1.0f, settings);
                    const double rocksDepth =
                        rocks::render::ShadowClipOf(setup, biased).w * invRadius;
                    // UE: 중심 면 축의 선형 깊이(CalcShadowLinearDepth — 면 view 깊이) × invRadius.
                    const double ueDepth =
                        rocks::math::Abs(Dot(biased - lightPosition, CubeFaceAxis(ueCenter))) *
                        invRadius;
                    depthErrors +=
                        rocks::math::Abs(rocksDepth - ueDepth) > CrossFaceGoldenTolerance ? 1u : 0u;
                    for (rocks::uint32 index = 0;
                         index < rocks::render::SubsurfacePointTransmissionSampleCount; ++index) {
                        const float* disk = rocks::render::SubsurfacePointTransmissionDisk[index];
                        const rocks::Vec3d samplePos = d + ueSide * (disk[0] * invResolution) +
                                                       ueUp * (disk[1] * invResolution);
                        const rocks::Vec3d direction =
                            PointTransmissionSampleDirection(d, invResolution, index);
                        directionErrors += (direction + samplePos).Length() > 1.0e-12 ? 1u : 0u;
                        if (CubeFaceTie(samplePos)) {
                            continue;
                        }

                        const rocks::uint32 face = PointShadowFace(direction);
                        const rocks::uint32 ueFace = UeCubeFace(samplePos);
                        ++compared;
                        faceErrors += face != ueFace ? 1u : 0u;
                        crossings += ueFace != ueCenter ? 1u : 0u;
                    }
                }
            }
        }
    }

    printf("    point cross-face golden: %u samples, %u cross a face, errors direction %u face %u "
           "center %u depth %u\n",
           compared, crossings, directionErrors, faceErrors, centerErrors, depthErrors);
    check(directionErrors == 0 && faceErrors == 0 && centerErrors == 0 && depthErrors == 0,
          "point transmission samples match UE's mirrored cube faces and center-face depth");
    check(crossings >= CrossFaceGoldenMinimumCrossings,
          "point cross-face golden exercises samples across a face boundary");
}

void CheckSubsurfaceShrunkPositionGolden(ShadingModelSceneCheck check) noexcept {
    // 기운 view(yaw·pitch), 비대칭·jitter 원근 투영(reversed-Z 무한 — P20·P21 ≠ 0), 큰 NS, 비스듬한
    // 법선이다.
    rocks::render::RenderView view;
    const rocks::Mat4d rotation = rocks::Mat4d::FromRows(
        rocks::Vec4d(0.8, 0.36, 0.48, 0.0), rocks::Vec4d(-0.6, 0.48, 0.64, 0.0),
        rocks::Vec4d(0.0, -0.8, 0.6, 0.0), rocks::Vec4d(0.0, 0.0, 0.0, 1.0));
    view.translatedWorldToView = rotation;
    view.viewToTranslatedWorld = rotation.TryInverse().Value();
    view.viewToClip = rocks::Mat4d::FromRows(
        rocks::Vec4d(ShrinkGoldenP00, 0.0, 0.0, 0.0), rocks::Vec4d(0.0, ShrinkGoldenP11, 0.0, 0.0),
        rocks::Vec4d(ShrinkGoldenP20, ShrinkGoldenP21, 0.0, 1.0),
        rocks::Vec4d(0.0, 0.0, ShrinkGoldenNear, 0.0));
    const rocks::Vec3d position(120.0, -45.0, 380.0);
    const rocks::Vec3d normal = rocks::Vec3d(-0.7, 0.4, -0.6).TryNormalize().Value();
    const rocks::Vec3d derived = ShrunkPosition(view, position, normal, ShrinkGoldenNormalScale);
    const rocks::Vec3d literal =
        LiteralUeShrunkPosition(view, position, normal, ShrinkGoldenNormalScale);
    const double error = (derived - literal).Length();
    // 공허한 통과 방지: 축소가 실제로 위치를 바꾼다.
    const double moved = (derived - position).Length();
    if (!(error <= ShrinkGoldenTolerance) || !(moved > ShrinkGoldenMinimumMove)) {
        printf("    shrunk position golden: view-space (%.6f, %.6f, %.6f) literal UE (%.6f, %.6f, "
               "%.6f), moved %.6f\n",
               derived.x, derived.y, derived.z, literal.x, literal.y, literal.z, moved);
    }

    check(error <= ShrinkGoldenTolerance && moved > ShrinkGoldenMinimumMove,
          "the shrunk transmission position matches UE's screen-position reconstruction");
}

double SubsurfaceTransmissionPlateExtent(rocks::uint32 transmissionCase) noexcept {
    return TransmissionPlateExtent[transmissionCase < TransmissionCaseCount
                                       ? transmissionCase
                                       : TransmissionCaseDirectional];
}

rocks::Vec3d SubsurfaceTransmissionPlatePosition(rocks::uint32 transmissionCase) noexcept {
    const double* position = TransmissionPlatePositions[transmissionCase < TransmissionCaseCount
                                                            ? transmissionCase
                                                            : TransmissionCaseDirectional];
    return rocks::Vec3d(position[0], position[1], position[2]);
}

double SubsurfaceTransmissionPlateThickness(rocks::uint32 transmissionCase) noexcept {
    return TransmissionPlateThickness[transmissionCase < TransmissionCaseCount
                                          ? transmissionCase
                                          : TransmissionCaseDirectional];
}

rocks::Rotator<double>
SubsurfaceTransmissionPlateRotation(rocks::uint32 transmissionCase) noexcept {
    if (transmissionCase == TransmissionCasePointAxis) {
        // local +X(두께 축)가 −Z다(윗면이 카메라, 아랫면이 광원 쪽).
        return rocks::math::ToOrientationRotator(rocks::Vec3d(0.0, 0.0, -1.0));
    }

    if (transmissionCase == TransmissionCasePointEdge) {
        // local +X(두께 축)가 광원 쪽(방위 45°)이다.
        return rocks::math::ToOrientationRotator(rocks::Vec3d(1.0, 1.0, 0.0));
    }

    if (transmissionCase != TransmissionCaseDirectional &&
        transmissionCase != TransmissionCaseSteps &&
        transmissionCase != TransmissionCaseCascadeBlend) {
        return rocks::Rotator<double>(0.0, 0.0, 0.0);
    }

    rocks::Rotator<double> rotation = rocks::math::ToOrientationRotator(rocks::Vec3d(
        TransmissionLightToward[0], TransmissionLightToward[1], TransmissionLightToward[2]));
    if (transmissionCase == TransmissionCaseCascadeBlend) {
        rotation.pitch += TransmissionCascadePlateTiltDegrees;
    }

    return rotation;
}

void SetSubsurfaceTransmissionCascades(rocks::render::RenderLightDesc& desc, double plateViewDepth,
                                       double nearPlane,
                                       const rocks::render::ShadowSettings& settings) noexcept {
    desc.dynamicShadowCascades = TransmissionCascadeCount;
    desc.cascadeTransitionFraction = TransmissionCascadeTransitionFraction;
    // 0단 전환 구간은 [S1, S1 + (S1 - near) f t]다. 판 가운데가 그 가운데면 S1 = near + (z - near)
    // / (1 + f t / 2)이고, 단 둘의 S1은 near + (거리 - near) / (1 + e)다(CsmSplitDistance).
    const double transition =
        static_cast<double>(TransmissionCascadeTransitionFraction) *
        rocks::math::Clamp(static_cast<double>(settings.csmTransitionScale), 0.0, 2.0);
    const double firstSplit = nearPlane + (plateViewDepth - nearPlane) / (1.0 + 0.5 * transition);
    const double exponent = static_cast<double>(desc.cascadeDistributionExponent);
    const double distance = nearPlane + (firstSplit - nearPlane) * (1.0 + exponent);
    // 배율 0이면 렌더러 거리가 0이라 단이 없다 — 나누지 않고 두면 단 둘 배치 단언이 실패한다.
    const double scale = rocks::math::Clamp(static_cast<double>(settings.distanceScale), 0.0, 2.0);
    desc.dynamicShadowDistance = scale > 0.0 ? distance / scale : distance;
}

rocks::render::RenderLightDesc SubsurfaceTransmissionLight(rocks::uint32 transmissionCase,
                                                           const rocks::Vec3d& plateWorldPosition,
                                                           bool transmission) noexcept {
    rocks::render::RenderLightDesc desc;
    desc.castShadows = true;
    desc.transmission = transmission;
    const rocks::Vec3d color(TransmissionLightColor[0], TransmissionLightColor[1],
                             TransmissionLightColor[2]);
    const rocks::Vec3d up(0.0, 0.0, 1.0);
    // 두께 계단·cascade 전환 경우는 directional 경우와 같은 광원이다(32.7.7·32.7.8절 — cascade
    // 설정은 SetSubsurfaceTransmissionCascades가 더한다).
    if (transmissionCase == TransmissionCaseDirectional ||
        transmissionCase == TransmissionCaseSteps ||
        transmissionCase == TransmissionCaseCascadeBlend) {
        desc.kind = rocks::render::RenderLightKind::Directional;
        desc.direction = rocks::Vec3d(TransmissionLightToward[0], TransmissionLightToward[1],
                                      TransmissionLightToward[2])
                             .TryNormalize()
                             .Value();
        desc.tangent = (up - desc.direction * Dot(up, desc.direction)).TryNormalize().Value();
        desc.color = color * TransmissionLightScale[transmissionCase];
        return desc;
    }

    // 광원은 판 +X 쪽(point 퇴화 축은 −Z 쪽)이다(direction은 광원 쪽 — spot 축은 −X).
    const double* offset =
        TransmissionLightOffsets[transmissionCase < TransmissionCaseCount ? transmissionCase
                                                                          : TransmissionCasePoint];
    const rocks::Vec3d toLight(offset[0], offset[1], offset[2]);
    const double distance = toLight.Length();
    desc.kind = transmissionCase == TransmissionCaseSpot ? rocks::render::RenderLightKind::Spot
                                                         : rocks::render::RenderLightKind::Point;
    desc.position = plateWorldPosition + toLight;
    desc.direction = toLight / distance;
    desc.tangent = rocks::math::Abs(desc.direction.z) > 0.5 ? rocks::Vec3d(1.0, 0.0, 0.0) : up;
    desc.attenuationRadius = TransmissionLocalRadius;
    desc.color =
        color *
        ((distance * distance + 1.0) *
         TransmissionLightScale[transmissionCase < TransmissionCaseCount ? transmissionCase
                                                                         : TransmissionCasePoint]);
    if (transmissionCase == TransmissionCaseSpot) {
        const double cosInner =
            rocks::math::Cos(rocks::math::DegreesToRadians(TransmissionSpotInnerDegrees));
        const double cosOuter =
            rocks::math::Cos(rocks::math::DegreesToRadians(TransmissionSpotOuterDegrees));
        desc.cosOuterCone = static_cast<float>(cosOuter);
        desc.invCosConeDifference = static_cast<float>(1.0 / (cosInner - cosOuter));
    }

    return desc;
}

void CheckSubsurfaceTransmission(const char* label, const ShadingModelSceneReadback& run,
                                 ShadingModelSceneCheck check) noexcept {
    if (run.kind != ShadingModelSceneKind::SubsurfaceProfile) {
        return;
    }

    for (rocks::uint32 caseIndex = 0; caseIndex < TransmissionCaseCount; ++caseIndex) {
        CheckTransmissionCase(label, run, caseIndex, check);
    }
}

} // namespace sandbox
