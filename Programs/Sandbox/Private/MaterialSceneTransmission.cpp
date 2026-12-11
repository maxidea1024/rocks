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
// 광원 데이터 안 directional 광원(유일한 광원 — 슬롯 0)의 그림자 칸 위치와 그림자 view 데이터
// 칸이다 (Renderer/LightGrid.h·ShadowSetup.h 머리 주석).
constexpr rocks::usize DirectionalShadowSlot = 6;
constexpr rocks::uint32 ShadowMappingRow = 4;
constexpr rocks::uint32 ShadowBoundsRow = 5;
constexpr rocks::uint32 ShadowParametersRow = 6;
constexpr rocks::uint32 ShadowSplitRow = 7;
constexpr rocks::uint32 ShadowExtraRow = 8;
// 대조 픽셀의 해독 광학 깊이(셰이더가 투과 profile에 넘기는 값 — (1 − y) × 5) 범위다(리뷰 반영 — 두
// 쪽이 모두 "그림자 없음 → 광학 깊이 0"이나 표본 하한(0.15 + 0.25 → 해독 0.768)으로 떨어져도
// 통과하지 않게). 판은 광원 쪽을 향해 두께 1 cm가 광원 축 그대로라 약 2.3이다.
constexpr double MinimumDecodedOpticalDepth = 1.5;
constexpr double MaximumDecodedOpticalDepth = 3.5;
// 쓴 깊이가 D16 반올림 경계(코드 + 0.5)에서 이 코드 수 안이면 GPU float 계산이 어느 쪽으로든
// 반올림할 수 있다고 본다(위치 float 오차는 코드의 1/1000보다 작다 — 여유 10배).
constexpr double D16RoundingAmbiguity = 0.01;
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
// 투과 광원(32.6.19절 — 광원 쪽, 색)이다.
constexpr double TransmissionLightToward[3] = {1.0, 0.15, 0.5};
// 그림자 atlas 깊이의 최대 정수 값이다(RendererShadowAtlasFormat D16Unorm).
static_assert(rocks::render::RendererShadowAtlasFormat == rocks::graphics::PixelFormat::D16Unorm,
              "the stored depth reproduction quantizes to the D16 shadow atlas");
constexpr double ShadowAtlasDepthMaxCode = 65535.0;
constexpr double TransmissionLightColor[3] = {6.0, 5.6, 5.0};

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

// 투과 프레임 장면의 CPU 기하다(카메라 상대 translated world — 큐브와 판 상자).
struct TransmissionScene {
    LocalBox box;
    rocks::Vec3d cameraLocation;
    // instance마다 translated world → local 행렬과 local 법선 → world 법선 행렬(역행렬의 전치)이다.
    rocks::Mat4d toLocal[SubsurfaceTransmissionInstanceCount];
    rocks::Mat4d normalToWorld[SubsurfaceTransmissionInstanceCount];
};

TransmissionScene MakeScene(const ShadingModelSceneReadback& run) noexcept {
    TransmissionScene scene;
    scene.box = CubeMeshBox();
    scene.cameraLocation = run.transmissionView.cameraLocation;
    const rocks::Mat4d toCameraRelative = rocks::Mat4d::Translation(scene.cameraLocation * -1.0);
    for (rocks::uint32 index = 0; index < SubsurfaceTransmissionInstanceCount; ++index) {
        const rocks::Mat4d& world = run.transmissionInstances[index];
        scene.toLocal[index] = (world * toCameraRelative).TryInverse().Value();
        scene.normalToWorld[index] = world.TryInverse().Value().Transposed();
    }

    return scene;
}

// local 광선과 상자의 들어가는 교차다(slab). 들어가는 면의 축과 부호를 준다. 원점이 상자 안이면
// 거짓이다(그림자 광선 원점은 깊이 범위 앞 — 장면 밖).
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
    // 고른 단과 다음 단 섞기 가중(진단 출력)이다.
    rocks::uint32 cascade = 0;
    double blend = 0.0;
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
    for (rocks::uint32 index = 0; index < SubsurfaceTransmissionInstanceCount; ++index) {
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

    if (bestInstance != SubsurfaceTransmissionPlate || bestAxis != 0 || !bestPositive) {
        blocker =
            bestInstance == SubsurfaceTransmissionPlate ? BlockerPlateOtherFace : bestInstance;
        return false;
    }

    point = origin + direction * best;
    normal = scene.normalToWorld[SubsurfaceTransmissionPlate]
                 .TransformVector(rocks::Vec3d(1.0, 0.0, 0.0))
                 .TryNormalize()
                 .Value();
    return true;
}

// 그림자 view 하나의 CPU 재현 값이다: GPU와 같은 광원 데이터(float — 표본 uv·수신 깊이)와 그 그림자
// view 설정의 double 행렬(그림자 pass 재현)이다.
struct ShadowViewReference {
    const rocks::shader::ShaderFloat4* data = nullptr;
    const rocks::render::ShadowViewSetup* setup = nullptr;
    rocks::Mat4d toClip;
    rocks::Mat4d fromClip;
};

// atlas texel (x, y)에 그림자 pass가 쓰는 깊이(D16 양자화 전)의 재현이다(셰이더 ShadowDepthValue —
// 광원 쪽 첫 면의 선형 깊이 + 상수 bias + slope × slope bias). 첫 면이 판의 광원 쪽 면이 아니면
// 거짓이다.
bool WrittenDepth(const TransmissionScene& scene, const ShadowViewReference& view, rocks::int32 x,
                  rocks::int32 y, double& written, rocks::uint32& blocker) noexcept {
    const rocks::Vec4d mapping = Row(view.data[ShadowMappingRow]);
    const double atlas = view.data[ShadowExtraRow].x;
    const double u = (x + 0.5) / atlas;
    const double v = (y + 0.5) / atlas;
    const double ndcX = (u - mapping.y) / mapping.x;
    const double ndcY = (v - mapping.w) / mapping.z;
    const rocks::Vec4d nearClip =
        view.fromClip.TransformVector4(rocks::Vec4d(ndcX, ndcY, 0.0, 1.0));
    const rocks::Vec4d farClip = view.fromClip.TransformVector4(rocks::Vec4d(ndcX, ndcY, 1.0, 1.0));
    const rocks::Vec3d origin = nearClip.Xyz() / nearClip.w;
    const rocks::Vec3d direction = farClip.Xyz() / farClip.w - origin;
    rocks::Vec3d point;
    rocks::Vec3d normal;
    if (!FirstHitIsPlateLightFace(scene, origin, direction, point, normal, blocker)) {
        return false;
    }

    const rocks::render::ShadowViewSetup& setup = *view.setup;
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
    written = rocks::math::Clamp(depth + setup.depthBias + slope * setup.slopeBias, 0.0, 1.0);
    return true;
}

// 부호화 광학 깊이의 범위다(D16 반올림 경계에 걸린 표본은 두 값을 모두 허용 — low는 광학 깊이가 큰
// 쪽).
struct EncodedRange {
    double low = 1.0;
    double high = 1.0;
};

// 광학 깊이 평균의 부호화·과블러 제곱·fade다(셰이더 ShadowViewOpticalDepth 끝).
double EncodeOpticalDepth(double sum, double fade) noexcept {
    const double encoded = 1.0 - sum / rocks::render::SubsurfaceTransmissionSampleCount /
                                     rocks::render::SubsurfaceMaxTransmissionProfileDistance;
    return 1.0 + (encoded * encoded - 1.0) * fade;
}

// 그림자 view 하나의 부호화 광학 깊이 범위다(셰이더 ShadowViewOpticalDepth). atlas는
// D16Unorm이라(UE PF_ShadowDepth와 같다) 쓴 깊이는 가장 가까운 16 bit 값이 된다 — CSM 깊이 범위
// 10000 cm면 한 단계 약 0.15 cm라 1 cm 판에서는 빼놓을 수 없다. 쓴 깊이가 반올림 경계에서
// D16RoundingAmbiguity 코드 안이면 GPU float 계산이 어느 쪽으로든 반올림할 수 있어 두 값을 모두
// 허용한다. 표본 texel이나 그 이웃이 판의 광원 쪽 면이 아니면 validity가 거짓(까닭은 첫 교차)이다.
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
        const rocks::int32 x = static_cast<rocks::int32>(rocks::math::Floor(sampleU * extra.x));
        const rocks::int32 y = static_cast<rocks::int32>(rocks::math::Floor(sampleV * extra.x));
        double written = 1.0;
        for (rocks::int32 dy = -TransmissionNeighborTexels; dy <= TransmissionNeighborTexels;
             ++dy) {
            for (rocks::int32 dx = -TransmissionNeighborTexels; dx <= TransmissionNeighborTexels;
                 ++dx) {
                double neighbor = 0.0;
                if (!WrittenDepth(scene, view, x + dx, y + dy, neighbor, validity.blocker)) {
                    validity.valid = false;
                    return EncodedRange{};
                }

                if (dx == 0 && dy == 0) {
                    written = neighbor;
                }
            }
        }

        const double code = written * ShadowAtlasDepthMaxCode;
        const double lower = rocks::math::Floor(code);
        const bool ambiguous = rocks::math::Abs(code - lower - 0.5) < D16RoundingAmbiguity;
        const double nearest = rocks::math::Floor(code + 0.5);
        const double low = (ambiguous ? lower : nearest) / ShadowAtlasDepthMaxCode;
        const double high = (ambiguous ? lower + 1.0 : nearest) / ShadowAtlasDepthMaxCode;
        // 저장 깊이가 낮을수록 두께(광학 깊이)가 크다.
        sumLarge += ReferenceSubsurfaceOpticalDepth(low, receiver, extinction, normalScale);
        sumSmall += ReferenceSubsurfaceOpticalDepth(high, receiver, extinction, normalScale);
    }

    return EncodedRange{EncodeOpticalDepth(sumLarge, fade), EncodeOpticalDepth(sumSmall, fade)};
}

// directional 광원의 부호화 광학 깊이다(셰이더 ForwardLightShadow directional 갈래 — view 깊이로
// 단을 고르고 전환 구간은 다음 단과 섞는다). views는 그 render view의 단(광원 데이터 순서)이다.
EncodedRange LightOpticalDepth(const TransmissionScene& scene,
                               const rocks::Array<rocks::shader::ShaderFloat4>& data,
                               const ShadowViewReference* views, rocks::uint32 viewCount,
                               double viewDepth, const rocks::Vec3d& shrunk, double extinctionScale,
                               double normalScale, Validity& validity) noexcept {
    const rocks::Vec4d slot = Row(data[DirectionalShadowSlot]);
    const rocks::uint32 count = static_cast<rocks::uint32>(slot.y + 0.5);
    const double fade = slot.z;
    if (count == 0) {
        return EncodedRange{};
    }

    if (count != viewCount) {
        validity.valid = false;
        return EncodedRange{};
    }

    rocks::uint32 cascade = count;
    for (rocks::uint32 index = 0; index < count; ++index) {
        if (cascade == count && viewDepth < views[index].data[ShadowSplitRow].y) {
            cascade = index;
        }
    }

    if (cascade == count) {
        return EncodedRange{};
    }

    const rocks::Vec4d split = Row(views[cascade].data[ShadowSplitRow]);
    EncodedRange value = ViewOpticalDepth(scene, views[cascade], shrunk, extinctionScale,
                                          normalScale, fade, validity);
    const double blend =
        split.w > 0.0 ? rocks::math::Clamp((viewDepth - split.z) / split.w, 0.0, 1.0) : 0.0;
    validity.cascade = cascade;
    validity.blend = blend;
    if (blend > 0.0) {
        const EncodedRange next =
            cascade + 1 < count ? ViewOpticalDepth(scene, views[cascade + 1], shrunk,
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
bool PlateFrontInterior(const ShadingModelSceneReadback& run, rocks::int32 x,
                        rocks::int32 y) noexcept {
    const rocks::uint32 front = SubsurfaceTransmissionPlate * 8 + PlateFrontFace;
    for (rocks::int32 dy = -TransmissionEdgeMargin; dy <= TransmissionEdgeMargin; ++dy) {
        for (rocks::int32 dx = -TransmissionEdgeMargin; dx <= TransmissionEdgeMargin; ++dx) {
            const rocks::int32 nx = x + dx;
            const rocks::int32 ny = y + dy;
            if (nx < 0 || ny < 0 || nx >= run.size.x || ny >= run.size.y ||
                run.transmissionPixels[static_cast<rocks::usize>(ny) * run.size.x + nx].id !=
                    front) {
                return false;
            }
        }
    }

    return true;
}

// 판 표면이다(M_ProfileSkinDefault — 장면 I profile A 큐브 표면에 profile A 행의 투과 값, 투과 켬).
ReferenceSurface PlateSurface(const ShadingModelSceneReadback& run,
                              const ShadingModelPixel& pixel) noexcept {
    ShadingModelPixel skin = pixel;
    skin.id = SubsurfaceProfileCubeSkinDefault * 8 + pixel.id % 8;
    ReferenceSurface surface = ShadingModelPixelSurface(run, skin);
    const rocks::uint32 row = SubsurfaceProfileCubeRow(run, SubsurfaceProfileCubeSkinDefault);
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
    // 해독 광학 깊이가 [MinimumDecodedOpticalDepth, MaximumDecodedOpticalDepth] 밖인 대조 픽셀
    // 수다.
    rocks::uint32 outOfBand = 0;
    // D16 반올림 경계에 걸려 두 끝이 다른 대조 픽셀 수다(진단 출력).
    rocks::uint32 ambiguous = 0;
    // 대조 픽셀 해독 광학 깊이의 최소·최대(진단 출력)다.
    double minimumOpticalDepth = 1e300;
    double maximumOpticalDepth = -1e300;
    // 빠진 픽셀의 까닭별 수(Blocker* — 첫 교차 instance, 빗나감, 판의 다른 면)다.
    rocks::uint32 blockers[BlockerCount] = {};
};

void PrintMismatch(ViewTally& tally, const char* label, const char* what, rocks::int32 x,
                   rocks::int32 y, const rocks::Vec3d& actual,
                   const rocks::Vec3d& expected) noexcept {
    if (tally.mismatches++ < PrintedMismatches) {
        printf("    %s scene I transmission %s (%d, %d): GPU (%.5f, %.5f, %.5f) CPU (%.5f, %.5f, "
               "%.5f)\n",
               label, what, x, y, actual.x, actual.y, actual.z, expected.x, expected.y, expected.z);
    }
}

} // namespace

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

rocks::Rotator<double> SubsurfaceTransmissionPlateRotation() noexcept {
    return rocks::math::ToOrientationRotator(SubsurfaceTransmissionLight(true).direction);
}

rocks::render::RenderLightDesc SubsurfaceTransmissionLight(bool transmission) noexcept {
    rocks::render::RenderLightDesc desc;
    desc.kind = rocks::render::RenderLightKind::Directional;
    desc.direction = rocks::Vec3d(TransmissionLightToward[0], TransmissionLightToward[1],
                                  TransmissionLightToward[2])
                         .TryNormalize()
                         .Value();
    const rocks::Vec3d up(0.0, 0.0, 1.0);
    desc.tangent = (up - desc.direction * Dot(up, desc.direction)).TryNormalize().Value();
    desc.color = rocks::Vec3d(TransmissionLightColor[0], TransmissionLightColor[1],
                              TransmissionLightColor[2]);
    desc.castShadows = true;
    desc.transmission = transmission;
    return desc;
}

void CheckSubsurfaceTransmission(const char* label, const ShadingModelSceneReadback& run,
                                 ShadingModelSceneCheck check) noexcept {
    if (run.kind != ShadingModelSceneKind::SubsurfaceProfile) {
        return;
    }

    check(run.transmissionPresent, "scene I transmission frames render and read back");
    if (!run.transmissionPresent) {
        return;
    }

    // 장면 색 readback이 모두 있다(Deferred 셋은 GBuffer D를 받는 형식에서만 본다).
    const rocks::usize pixelCount = static_cast<rocks::usize>(run.size.x) * run.size.y;
    const rocks::usize colorBytes = pixelCount * 4 * sizeof(rocks::uint16);
    bool sized = run.transmissionPixels.Size() == pixelCount;
    for (rocks::uint32 target = 0; target < TransmissionTargetCount; ++target) {
        const bool needed = target == TransmissionTargetForward || run.deferredCustomData;
        sized = sized && (!needed || (run.transmissionOn[target].Size() == colorBytes &&
                                      run.transmissionOff[target].Size() == colorBytes));
    }

    check(sized, "scene I transmission frames read back every compared scene color");
    if (!sized) {
        return;
    }

    const TransmissionScene scene = MakeScene(run);
    // Deferred view마다 단의 CPU 재현 값이다(광원 데이터 순서 = 그 view의 cascade 설정 순서).
    ShadowViewReference views[SubsurfaceTransmissionDeferredViews]
                             [rocks::render::MaxShadowCascades];
    rocks::uint32 viewCounts[SubsurfaceTransmissionDeferredViews] = {};
    for (rocks::uint32 view = 0; view < SubsurfaceTransmissionDeferredViews; ++view) {
        const rocks::Array<rocks::shader::ShaderFloat4>& data = run.transmissionLightData[view];
        const rocks::usize first =
            data.Size() > DirectionalShadowSlot
                ? static_cast<rocks::usize>(data[DirectionalShadowSlot].x + 0.5)
                : 0;
        for (const rocks::render::ShadowViewSetup& setup : run.transmissionShadowViews) {
            if (setup.kind != rocks::render::ShadowViewKind::Cascade ||
                setup.viewIndex != run.transmissionViewIndex[view] ||
                viewCounts[view] >= rocks::render::MaxShadowCascades) {
                continue;
            }

            const rocks::usize at = first + viewCounts[view] * rocks::render::ShadowViewFloat4Count;
            if (at + rocks::render::ShadowViewFloat4Count > data.Size()) {
                break;
            }

            ShadowViewReference& reference = views[view][viewCounts[view]++];
            reference.data = &data[at];
            reference.setup = &setup;
            reference.toClip =
                rocks::render::TranslatedWorldToShadowClip(setup, scene.cameraLocation);
            reference.fromClip = reference.toClip.TryInverse().Value();
        }
    }

    const rocks::render::RenderView& renderView = run.transmissionView;
    const double preExposure = renderView.preExposure;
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
            printf("    %s scene I transmission %s (%d, %d) not black: (%.5f, %.5f, %.5f)\n", label,
                   what, x, y, color.x, color.y, color.z);
        }
    };

    for (rocks::int32 y = 0; y < run.size.y; ++y) {
        for (rocks::int32 x = 0; x < run.size.x; ++x) {
            if (!PlateFrontInterior(run, x, y)) {
                continue;
            }

            const rocks::usize index = static_cast<rocks::usize>(y) * run.size.x + x;
            const ShadingModelPixel& pixel = run.transmissionPixels[index];
            ++forwardCompared;
            // 음성: Forward+(투과 없음)는 켬·끔 모두 0이다.
            negative(run.transmissionOn[TransmissionTargetForward], index, false, "Forward+ on", x,
                     y);
            negative(run.transmissionOff[TransmissionTargetForward], index, false, "Forward+ off",
                     x, y);
            if (!run.deferredCustomData) {
                continue;
            }

            // 음성: 투과 끔 프레임의 Deferred view는 0이다.
            negative(run.transmissionOff[TransmissionTargetDeferred], index, false,
                     "scatter-off Deferred off", x, y);
            negative(run.transmissionOff[TransmissionTargetScatterLit], index, true,
                     "scatter-on lit off", x, y);
            negative(run.transmissionOff[TransmissionTargetScatterFinal], index, false,
                     "scatter-on final off", x, y);

            const ReferenceSurface surface = PlateSurface(run, pixel);
            rocks::Vec3d normal;
            ReferenceLightingInputs inputs;
            inputs.subsurfaceTransmittanceDistance = renderView.subsurfaceTransmittanceDistance;
            ReferenceSurface shaded = ShadingModelQuantizedSurface(surface, pixel.normal, normal,
                                                                   inputs.gbufferAmbientOcclusion);
            shaded.subsurfaceProfileDualLobe = true;
            const double normalScale = shaded.subsurfaceTransmissionParams.normalScale *
                                       rocks::render::SubsurfaceTransmissionNormalScaleFactor;
            const rocks::Vec3d translated = pixel.position - renderView.cameraLocation;
            const rocks::Vec3d shrunk = ShrunkPosition(renderView, translated, normal, normalScale);
            const double viewDepth = renderView.translatedWorldToView.TransformPoint(translated).z;
            for (rocks::uint32 view = 0; view < SubsurfaceTransmissionDeferredViews; ++view) {
                ViewTally& tally = tallies[view];
                Validity validity;
                const EncodedRange encoded = LightOpticalDepth(
                    scene, run.transmissionLightData[view], views[view], viewCounts[view],
                    viewDepth, shrunk, shaded.subsurfaceTransmissionParams.extinctionScale,
                    normalScale, validity);
                if (!validity.valid) {
                    ++tally.invalid;
                    ++tally.blockers[validity.blocker < BlockerCount ? validity.blocker
                                                                     : BlockerMiss];
                    continue;
                }

                // 해독 광학 깊이(low 끝 — 큰 쪽, high 끝 — 작은 쪽)다.
                const double decodedLarge =
                    (1.0 - encoded.low) * rocks::render::SubsurfaceMaxTransmissionProfileDistance;
                const double decodedSmall =
                    (1.0 - encoded.high) * rocks::render::SubsurfaceMaxTransmissionProfileDistance;
                if (!(decodedSmall >= MinimumDecodedOpticalDepth &&
                      decodedLarge <= MaximumDecodedOpticalDepth)) {
                    ++tally.outOfBand;
                }

                tally.ambiguous += encoded.low != encoded.high ? 1u : 0u;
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
                    const ReferenceLightSplit split =
                        ReferenceLightContributionSplit(lit, pixel.position, normal, pixel.toCamera,
                                                        run.transmissionLight, shadow, inputs);
                    expected[end] = (split.diffuse + split.specular) * preExposure;
                    expectedAlpha[end] = ReferenceLuminance(split.diffuse) * preExposure;
                }

                ++tally.compared;
                tally.visible += MaxChannel(expected[0]) > TransmissionVisibleColor ? 1u : 0u;
                if (view == SubsurfaceTransmissionScatterOff) {
                    const rocks::Vec3d actual =
                        ShadingModelColorAt(run.transmissionOn[TransmissionTargetDeferred], index);
                    if (!WithinRange(actual, expected[0], expected[1])) {
                        if (tally.mismatches < PrintedMismatches) {
                            printf("    %s scene I transmission pixel (%d, %d): cascade %u blend "
                                   "%.4f decoded optical depth %.4f-%.4f view depth %.3f\n",
                                   label, x, y, validity.cascade, validity.blend, decodedSmall,
                                   decodedLarge, viewDepth);
                        }

                        PrintMismatch(tally, label, "scatter-off Deferred", x, y, actual,
                                      expected[0]);
                    }

                    continue;
                }

                const rocks::Array<rocks::uint8>& litBytes =
                    run.transmissionOn[TransmissionTargetScatterLit];
                const rocks::Vec3d actual = ShadingModelColorAt(litBytes, index);
                const double alpha = ShadingModelAlphaAt(litBytes, index);
                if (!WithinRange(actual, expected[0], expected[1]) ||
                    !WithinRange(
                        rocks::Vec3d(alpha, alpha, alpha),
                        rocks::Vec3d(expectedAlpha[0], expectedAlpha[0], expectedAlpha[0]),
                        rocks::Vec3d(expectedAlpha[1], expectedAlpha[1], expectedAlpha[1]))) {
                    PrintMismatch(tally, label, "scatter-on lit", x, y, actual, expected[0]);
                }

                const rocks::Vec3d final =
                    ShadingModelColorAt(run.transmissionOn[TransmissionTargetScatterFinal], index);
                const rocks::Vec3d recombined =
                    ReferenceSubsurfaceRecombine(actual, alpha, shaded.baseColor);
                ++recombine.compared;
                if (!Within(final, recombined, RecombineAbsoluteTolerance,
                            RecombineRelativeTolerance)) {
                    PrintMismatch(recombine, label, "scatter-on recombined", x, y, final,
                                  recombined);
                }
            }
        }
    }

    printf("    %s scene I transmission: %u Forward+ px, scatter-off %u/%u visible (%u skipped), "
           "scatter-on %u/%u visible (%u skipped), mismatches %u/%u/%u, negative %u\n",
           label, forwardCompared, tallies[SubsurfaceTransmissionScatterOff].visible,
           tallies[SubsurfaceTransmissionScatterOff].compared,
           tallies[SubsurfaceTransmissionScatterOff].invalid,
           tallies[SubsurfaceTransmissionScatterOn].visible,
           tallies[SubsurfaceTransmissionScatterOn].compared,
           tallies[SubsurfaceTransmissionScatterOn].invalid,
           tallies[SubsurfaceTransmissionScatterOff].mismatches,
           tallies[SubsurfaceTransmissionScatterOn].mismatches, recombine.mismatches,
           negativeMismatches);
    // 빠진 픽셀의 까닭(산란 끔 view — 첫 교차가 큐브 0–4, 판의 다른 면, 빗나감)이다.
    const ViewTally& skipped = tallies[SubsurfaceTransmissionScatterOff];
    printf("    %s scene I transmission skipped by: cubes %u %u %u %u %u, plate side %u, miss %u\n",
           label, skipped.blockers[0], skipped.blockers[1], skipped.blockers[2],
           skipped.blockers[3], skipped.blockers[4], skipped.blockers[BlockerPlateOtherFace],
           skipped.blockers[BlockerMiss]);
    if (skipped.compared > 0) {
        printf("    %s scene I transmission decoded optical depth %.4f-%.4f (band %.4f-%.4f), "
               "%u px on a D16 rounding edge\n",
               label, skipped.minimumOpticalDepth, skipped.maximumOpticalDepth,
               MinimumDecodedOpticalDepth, MaximumDecodedOpticalDepth, skipped.ambiguous);
    }

    check(forwardCompared >= MinimumTransmissionPixels,
          "scene I transmission finds plate front pixels away from the face edges");
    check(negativeMismatches == 0,
          "scene I transmission is black in Forward+ and with the light's transmission off");
    if (!run.deferredCustomData) {
        return;
    }

    for (const ViewTally& tally : tallies) {
        check(tally.visible >= MinimumTransmissionPixels,
              "scene I transmission compares enough visible plate pixels per Deferred view");
        check(tally.mismatches == 0,
              "scene I Deferred transmission matches the CPU optical depth reference");
        check(tally.outOfBand == 0,
              "scene I transmission optical depth of the 1 cm plate stays in the expected band");
    }

    check(recombine.mismatches == 0,
          "scene I recombined transmission matches the CPU recombine of the lighting pass");
}

} // namespace sandbox
