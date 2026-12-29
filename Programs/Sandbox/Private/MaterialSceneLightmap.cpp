#include "MaterialSceneLightmap.h"

#include "MaterialSceneLightOverlap.h"
#include "MaterialSceneSpecifiedCapture.h"
#include "MaterialSceneStoredColor.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Rotator.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/BuiltinResources.h>
#include <Renderer/LightmapTexelMarkColors.h>
#include <StaticLighting/Lightmap/LightmapDecode.h>
#include <StaticLighting/Lightmap/LightmapDecodeInput.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

// M_LitConstant 원본의 값이다.
constexpr Vec3d BaseColor(0.8, 0.5, 0.3);
constexpr double Metallic = 0.25;
constexpr double Emissive = 0.01;
constexpr Vec3d SunColor(4.0, 3.0, 2.0);
constexpr double RelativeTolerance = 0.01;
// voxel GI를 켠 프레임에서 라이트맵 휘도에 대한 비율이다. 끄면 emissive가 돌려주는 빛만 조금
// 남고, 그대로 두면 voxel 가림이 곱해져도 대부분 남는다.
constexpr double VoxelGiResidualLimit = 0.05;
constexpr double VoxelGiKeptRatio = 0.7;
// mask는 8 bit로 GBuffer를 지나고(반 칸 0.002), 태양이 장면 색 half에서 라이트맵과 더해진다.
constexpr double MaskTolerance = 0.01;

// 벽이 쓰는 계수다. 방향 절반의 a는 고품질에서 LogL 잔차, 저품질에서 SH 상수항이다.
constexpr Color ColorTexel(200, 150, 100, 180);
constexpr Color DirectionTexel(60, 128, 90, 77);
constexpr Color UnusedTexel(10, 250, 10, 250);
// 벽이 쓰는 자리는 가로 오른쪽 절반의 안쪽이다(필터가 바깥 texel을 읽지 않는다).
constexpr Vec4 CoordinateScaleBias(0.25f, 0.5f, 0.625f, 0.25f);

// 정적 그림자다. 태양의 채널만 중간 값이고 나머지는 다른 값이라 채널이 틀리면 밝기가 달라진다.
constexpr int32 SunShadowChannel = 2;
constexpr Color ShadowTexel(255, 0, 140, 30);
constexpr Color UnusedShadowTexel(0, 255, 255, 255);
constexpr float InvPenumbraSize = 2.0f;
constexpr uint32 AllShadowChannels = 0xF;

// 하늘이다. 아래 반구만 한 색이라 조도 ÷ π가 색 × (1 − n.z) ÷ 2이고, 2차 SH까지로 정확하다.
constexpr Vec3d SkyColor(1.5, 1.2, 1.0);
constexpr Vec3d SkyLowerColor(0.6, 0.45, 0.3);
constexpr uint32 SkyResolution = 32;
// bent normal은 벽 앞쪽 아래를 보고 가림은 0.5쯤이다. 가림만 곱한 값과 조회 방향까지 바꾼 값이
// 다르다.
constexpr Color SkyTexel(51, 128, 26, 180);
constexpr Color UnusedSkyTexel(255, 128, 255, 20);
// cube 해상도로 적분한 SH의 오차다. 비율은 서로 나눠 없어진다.
constexpr double SkyTolerance = 0.03;
constexpr double SkyRatioTolerance = 0.015;

// 반사 capture다. 배율을 재기 쉽게 반사만 밝게 한다. 평균 밝기에는 이 값이 들어가지 않는다.
constexpr double CaptureBrightness = 10.0;
constexpr double CaptureDistance = 200.0;
constexpr double CaptureOffset = 150.0;
constexpr double CaptureRadius = 250.0;
// 이 사각형 안에서는 capture의 거리 알파가 1이다(영향 구 반지름의 0.6 안쪽).
constexpr int32 CaptureFirstColumn = 13;
constexpr int32 CaptureLastColumn = 20;
constexpr int32 CaptureFirstRow = 25;
constexpr int32 CaptureLastRow = 39;
// UE ComputeAverageBrightness의 채널 가중이다.
constexpr double ChannelAverage = 0.3333;
// 아래 반구만 빛나는 하늘의 여섯 면 평균 비율이다(옆면 넷의 절반과 아랫면).
constexpr double SkyCoverage = 0.5;
// Deferred는 간접 조도를 8 bit log2로 저장한다: 한 칸이 4.4 %이고 dither와 반올림이 반 칸씩이다.
constexpr double DeferredMixTolerance = 0.055;
constexpr double ForwardMixTolerance = 0.02;
constexpr double KeptTolerance = 0.002;
// 배율이 이만큼은 1에서 벗어나야 대조에 뜻이 있다.
constexpr double MinimumMixChange = 0.1;

// 선반(cm)이다. 그림의 가운데 네 줄(30–33)을 가린다. Forward+의 화면 AO는 furthest HZB만 읽으므로
// 앞면이 HZB texel(2×2 화소) 두 줄을 모두 덮어야 한다.
constexpr Vec3d ShelfLow(230.0, -260.0, -15.0);
constexpr Vec3d ShelfHigh(300.0, -40.0, 15.0);
constexpr double MeshSide = 100.0;
constexpr int32 ShelfFirstRow = 29;
constexpr int32 ShelfLastRow = 35;
constexpr float OcclusionIntensity = 1.0f;
// 선반 옆의 벽이 적어도 이만큼은 어두워진다.
constexpr double MinimumOcclusion = 0.03;
constexpr double OcclusionTolerance = 0.004;

// 라이트맵 UV 화소의 오차 한도다. half의 정밀도와 보간 오차다.
constexpr double LightmapUvTolerance = 0.006;
// 벽 안에서 UV가 이만큼은 변해야 한다(메시 UV 단위).
constexpr double MinimumUvRange = 0.3;

// Lightmap Density다. 왼쪽 벽은 atlas에서 4×8 texel을 쓴다(축이 바뀌면 격자가 달라진다). 오른쪽
// 벽은 한 변 12 texel이고, 머티리얼 프레임에서는 최대를 넘는 16 texel이다.
constexpr Vec4 DensityScaleBias(0.25f, 1.0f, 0.625f, 0.0f);
constexpr uint32 UnbuiltInnerResolution = 12;
constexpr uint32 UnbuiltOverResolution = 16;
// 엔진 셰이더 프레임의 오른쪽 벽을 돌린 각(도)이다. 가운데를 40도 남짓 비스듬히 본다.
constexpr double DensityWallTurn = -15.0;
constexpr float DensityIdeal = 0.02f;
constexpr float DensityMax = 0.04f;
// 화면 미분으로 잰 넓이의 오차가 색에 남기는 한도다.
constexpr double DensityTolerance = 0.02;
constexpr double DensityGridDark = 0.7;
// 예측한 격자 밝기와의 차이다. 화면 미분과 보간의 오차다.
constexpr double DensityGridTolerance = 0.04;
// 화면(90도)에서 벽까지의 거리 1에 해당하는 화소 수다.
constexpr double PixelsPerSlope = 32.0;
constexpr double WallDistance = 300.0;
// 두 벽의 가운데 사이(cm)다.
constexpr double WallSpacing = 300.0;
// M_Wpo가 벽을 올리는 높이(cm)다.
constexpr double WpoOffset = 20.0;
// M_Masked의 구멍은 UV의 왼쪽 위 사분면이다. 필터가 섞이는 경계는 견주지 않는다.
constexpr double HoleEdge = 0.5;
constexpr double HoleMargin = 0.08;
// Lightmap Texels에서 texel 경계에 이만큼(texel) 가까운 화소는 견주지 않는다. 보간 오차가
// 이웃 texel을 고를 수 있다.
constexpr double TexelEdgeMargin = 0.08;
// 벽 하나에서 적어도 이만큼의 화소를 견준다.
constexpr uint32 MinimumTexelPixels = 200;
// 선반 가운데의 화소다(선반은 왼쪽 벽 앞에 있다).
constexpr int32 ShelfColumn = 18;
constexpr int32 ShelfRow = 32;

constexpr int32 FirstColumn = 9;
constexpr int32 LastColumn = 24;
constexpr int32 FirstRow = 12;
constexpr int32 LastRow = 52;

Vec3d PixelAt(const Array<uint8>& image, usize pixel) noexcept {
    const uint16* halves = reinterpret_cast<const uint16*>(image.Data()) + pixel * 4;
    return Vec3d(static_cast<double>(platform::PlatformMath::HalfToFloat(halves[0])),
                 static_cast<double>(platform::PlatformMath::HalfToFloat(halves[1])),
                 static_cast<double>(platform::PlatformMath::HalfToFloat(halves[2])));
}

// CPU 디코딩으로 구한 벽의 라이트맵 휘도다(벽 법선은 −X).
Vec3d ExpectedLightmap(uint32 side) noexcept {
    const render::RenderStaticLightingDesc lighting = LightmapSceneLighting(side);
    LightmapDecodeInput input;
    input.coefficient0 = ColorTexel;
    input.coefficient1 = DirectionTexel;
    for (uint32 index = 0; index < render::RenderLightmapCoefficientCount; ++index) {
        input.scale[index] = lighting.scaleVectors[index];
        input.add[index] = lighting.addVectors[index];
    }

    input.worldNormal = Vec3(-1.0f, 0.0f, 0.0f);
    const LightmapLighting decoded = side == 0 ? DecodeLightmapHq(input) : DecodeLightmapLq(input);
    const double diffuse = 1.0 - Metallic;
    return Vec3d(static_cast<double>(decoded.diffuse.x) * BaseColor.x * diffuse,
                 static_cast<double>(decoded.diffuse.y) * BaseColor.y * diffuse,
                 static_cast<double>(decoded.diffuse.z) * BaseColor.z * diffuse);
}

// CPU 디코딩으로 구한 벽의 태양 mask다.
double ExpectedMask(uint32 side) noexcept {
    const render::RenderStaticLightingDesc lighting = LightmapSceneLighting(side);
    constexpr float UnormScale = 1.0f / 255.0f;
    const Vec4 distance(static_cast<float>(ShadowTexel.r) * UnormScale,
                        static_cast<float>(ShadowTexel.g) * UnormScale,
                        static_cast<float>(ShadowTexel.b) * UnormScale,
                        static_cast<float>(ShadowTexel.a) * UnormScale);
    const Vec4 shadow = DecodeStaticShadow(distance, lighting.invUniformPenumbraSize,
                                           static_cast<uint8>(lighting.shadowChannelMask));
    static_assert(SunShadowChannel == 2, "the sun reads the blue channel");
    return static_cast<double>(shadow.z);
}

// 조도 ÷ π를 하늘 색으로 나눈 값이다(lookup은 단위 길이가 아니어도 된다 — 셰이더의 SH 조회와 같다).
double SkyLobe(const Vec3d& lookup) noexcept {
    return (1.0 - lookup.z) * 0.5;
}

// 하늘 가림을 곱한 확산 ÷ 곱하지 않은 확산이다(UE GetSkyLighting — 벽 법선은 −X).
double ExpectedSkyRatio(uint32 side) noexcept {
    if (side != 0) {
        return 1.0;
    }

    const Vec3d normal(-1.0, 0.0, 0.0);
    const SkyOcclusionSample sample = DecodeSkyOcclusion(SkyTexel);
    const Vec3d bent =
        Vec3d(static_cast<double>(sample.bentNormal.x), static_cast<double>(sample.bentNormal.y),
              static_cast<double>(sample.bentNormal.z))
            .NormalizedOr(normal);
    const double visibility = static_cast<double>(sample.occlusion);
    const double weight = 1.0 - (1.0 - visibility) * (1.0 - visibility);
    const Vec3d lookup = bent + (normal - bent) * weight;
    const double geometry = math::Clamp(Dot(bent, normal), 0.0, 1.0);
    return SkyLobe(lookup) / SkyLobe(normal) * visibility * (geometry + (1.0 - geometry) * weight);
}

bool FillTexels(Array<Color>& texels, const Color& upper, const Color& lower,
                const Color& unused) noexcept {
    if (!texels.TryResize(usize{LightmapSceneAtlasSize} * LightmapSceneAtlasSize)) {
        return false;
    }

    for (uint32 y = 0; y < LightmapSceneAtlasSize; ++y) {
        for (uint32 x = 0; x < LightmapSceneAtlasSize; ++x) {
            texels[usize{y} * LightmapSceneAtlasSize + x] = x < LightmapSceneAtlasSize / 2 ? unused
                                                            : y < LightmapSceneAtlasSize / 2
                                                                ? upper
                                                                : lower;
        }
    }

    return true;
}

double RelativeError(const Vec3d& value, const Vec3d& expected) noexcept {
    return math::Max(
        math::Abs(value.x / expected.x - 1.0),
        math::Max(math::Abs(value.y / expected.y - 1.0), math::Abs(value.z / expected.z - 1.0)));
}

} // namespace

bool FillLightmapSceneTexels(Array<Color>& texels) noexcept {
    return FillTexels(texels, ColorTexel, DirectionTexel, UnusedTexel);
}

bool FillLightmapSceneShadowTexels(Array<Color>& texels) noexcept {
    return FillTexels(texels, ShadowTexel, ShadowTexel, UnusedShadowTexel);
}

bool FillLightmapSceneSkyTexels(Array<Color>& texels) noexcept {
    return FillTexels(texels, SkyTexel, SkyTexel, UnusedSkyTexel);
}

render::RenderStaticLightingDesc LightmapSceneLighting(uint32 side) noexcept {
    render::RenderStaticLightingDesc desc;
    desc.coordinateScaleBias = CoordinateScaleBias;
    desc.invUniformPenumbraSize =
        Vec4(InvPenumbraSize, InvPenumbraSize, InvPenumbraSize, InvPenumbraSize);
    // 오른쪽 벽은 태양의 채널이 없다.
    desc.shadowChannelMask =
        side == 0 ? AllShadowChannels : AllShadowChannels & ~(1u << SunShadowChannel);
    if (side == 0) {
        desc.scaleVectors[0] = Vec4(1.0f, 1.0f, 1.0f, 8.0f);
        desc.addVectors[0] = Vec4(0.0f, 0.0f, 0.0f, -4.0f);
        desc.scaleVectors[1] = Vec4(2.0f, 2.0f, 2.0f, 0.0f);
        desc.addVectors[1] = Vec4(-1.0f, -1.0f, -1.0f, 0.6f);
        return desc;
    }

    desc.scaleVectors[0] = Vec4(0.6f, 0.6f, 0.6f, 1.0f);
    desc.addVectors[0] = Vec4(0.1f, 0.1f, 0.1f, 0.0f);
    desc.scaleVectors[1] = Vec4(2.0f, 2.0f, 2.0f, 1.0f);
    desc.addVectors[1] = Vec4(-1.0f, -1.0f, -1.0f, 0.0f);
    return desc;
}

render::ViewDesc MakeLightmapSceneView(render::RenderPath path, LightmapSceneFrame frame) noexcept {
    render::ViewDesc desc = MakeSpecifiedCaptureView(path);
    using Frame = LightmapSceneFrame;
    desc.reflectionMixingSettings.enabled =
        frame == Frame::CaptureLeft || frame == Frame::CaptureBoth ||
        frame == Frame::SkyEmptySlots || frame == Frame::SkyMixed;
    if (frame >= Frame::OcclusionKept && frame <= Frame::SunOcclusionApplied) {
        const bool applied =
            frame == Frame::OcclusionApplied || frame == Frame::SunOcclusionApplied;
        desc.post.ambientOcclusionIntensity = OcclusionIntensity;
        desc.post.ambientOcclusionStaticFraction = applied ? 1.0f : 0.0f;
    }

    if (frame == Frame::BakedWithVoxelGi) {
        desc.post.dynamicGlobalIlluminationMethod = render::DynamicGiMethod::VoxelConeTracing;
    }

    if (IsLightmapDensityFrame(frame)) {
        desc.viewMode = render::RenderViewMode::LightmapDensity;
    }

    if (IsLightmapTexelFrame(frame)) {
        desc.viewMode = render::RenderViewMode::LightmapTexels;
    }

    if (IsLightOverlapFrame(frame)) {
        desc.viewMode = render::RenderViewMode::StationaryLightOverlap;
        desc.preExposure = LightOverlapPreExposure;
    }

    return desc;
}

render::RenderReflectionCaptureDesc LightmapSceneCapture(uint32 side,
                                                         LightmapSceneFrame frame) noexcept {
    render::RenderReflectionCaptureDesc desc;
    desc.position = Vec3d(CaptureDistance, side == 0 ? -CaptureOffset : CaptureOffset, 0.0);
    desc.influenceRadius = CaptureRadius;
    desc.brightness = CaptureBrightness;
    desc.source = render::RenderReflectionCaptureSource::SpecifiedCubemap;
    // 선언한 밉 수가 텍스처와 다르면 렌더러가 slot을 비운다.
    desc.cubemapMips = frame == LightmapSceneFrame::SkyEmptySlots ? SpecifiedCaptureCubeMips + 1
                                                                  : SpecifiedCaptureCubeMips;
    return desc;
}

Vec3 LightmapSceneCaptureColor(uint32 side) noexcept {
    return side == 0 ? Vec3(2.0f, 4.0f, 1.0f) : Vec3(3.0f, 0.5f, 1.0f);
}

Mat4d LightmapSceneShelf() noexcept {
    return Mat4d::Scale((ShelfHigh - ShelfLow) / MeshSide) *
           Mat4d::Translation((ShelfLow + ShelfHigh) * 0.5);
}

render::RenderLightDesc LightmapSceneSun(LightmapSceneFrame frame) noexcept {
    render::RenderLightDesc desc;
    desc.kind = render::RenderLightKind::Directional;
    desc.direction = Vec3d(-0.8, 0.0, 0.6);
    desc.tangent = Vec3d(0.0, 1.0, 0.0);
    desc.color = SunColor;
    const bool masked = frame == LightmapSceneFrame::Masked ||
                        frame == LightmapSceneFrame::SunOcclusionKept ||
                        frame == LightmapSceneFrame::SunOcclusionApplied;
    desc.directLightingBaked = !masked && frame != LightmapSceneFrame::Unbaked;
    if (masked) {
        desc.mobility = render::RenderLightMobility::Stationary;
        desc.castStaticShadows = true;
        desc.precomputedValid = true;
        desc.shadowMapChannel = SunShadowChannel;
    }

    return desc;
}

render::RenderSkyLightDesc LightmapSceneSky(LightmapSceneFrame frame) noexcept {
    render::RenderSkyLightDesc desc;
    desc.present = true;
    desc.color = SkyColor;
    desc.lowerHemisphereIsBlack = true;
    desc.lowerHemisphereColor = SkyLowerColor;
    desc.lowerHemisphereCoverage = 1.0;
    desc.cubemapResolution = SkyResolution;
    switch (frame) {
    case LightmapSceneFrame::SkyBaked:
        desc.diffuse = render::RenderSkyLightDiffuse::BakedInLightmap;
        break;
    case LightmapSceneFrame::SkyDynamic:
        desc.diffuse = render::RenderSkyLightDiffuse::Dynamic;
        break;
    case LightmapSceneFrame::SkyUnoccluded:
        desc.diffuse = render::RenderSkyLightDiffuse::OccludedInLightmap;
        desc.castShadows = false;
        break;
    case LightmapSceneFrame::SkyRecaptured:
        desc.diffuse = render::RenderSkyLightDiffuse::OccludedInLightmap;
        desc.castShadows = false;
        desc.captureRevision = 1;
        break;
    case LightmapSceneFrame::SkyOccluded:
    case LightmapSceneFrame::SkyEmptySlots:
    case LightmapSceneFrame::SkyMixed:
        desc.diffuse = render::RenderSkyLightDiffuse::OccludedInLightmap;
        // 번호가 그대로면 다시 찍지 않는다.
        desc.captureRevision = 1;
        break;
    default:
        desc.present = false;
        break;
    }

    return desc;
}

namespace {

// 채널마다 value ÷ expected의 최소와 최대다.
struct ChannelRange {
    Vec3d low = Vec3d::Splat(1.0e9);
    Vec3d high = Vec3d::Splat(-1.0e9);

    void Add(const Vec3d& value, const Vec3d& expected) noexcept {
        const Vec3d ratio(value.x / expected.x, value.y / expected.y, value.z / expected.z);
        low =
            Vec3d(math::Min(low.x, ratio.x), math::Min(low.y, ratio.y), math::Min(low.z, ratio.z));
        high = Vec3d(math::Max(high.x, ratio.x), math::Max(high.y, ratio.y),
                     math::Max(high.z, ratio.z));
    }

    void Print(const char* side, const char* name) const noexcept {
        printf("    scene LM %s sky, %s light over the reference: red %.5f to %.5f, green %.5f to "
               "%.5f, blue %.5f to %.5f\n",
               side, name, low.x, high.x, low.y, high.y, low.z, high.z);
    }
};

// 하늘 프레임 다섯을 대조한다. 모두 SkyBaked를 뺀 차이라 라이트맵과 하늘 반사가 빠진다.
void CheckLightmapSceneSky(const Array<Array<uint8>>& frames, bool layered, bool readsSkyOcclusion,
                           DecalCheck check) noexcept {
    const Array<uint8>& base = frames[static_cast<usize>(LightmapSceneFrame::SkyBaked)];
    const double weight = SkyLobe(Vec3d(-1.0, 0.0, 0.0)) * (1.0 - Metallic);
    const Vec3d expected(SkyColor.x * SkyLowerColor.x * BaseColor.x * weight,
                         SkyColor.y * SkyLowerColor.y * BaseColor.y * weight,
                         SkyColor.z * SkyLowerColor.z * BaseColor.z * weight);
    const LayeredStoredDiffuse storedDiffuse(BaseColor, Metallic);
    for (uint32 side = 0; side < LightmapSceneSideCount; ++side) {
        const double ratio = readsSkyOcclusion ? ExpectedSkyRatio(side) : 1.0;
        double dynamicError = 0.0;
        double lightmapError = 0.0;
        double referenceError = 0.0;
        double recapturedError = 0.0;
        double ratioError = 0.0;
        double ratioSample = 0.0;
        ChannelRange storedRange;
        ChannelRange bakedRange;
        for (int32 y = FirstRow; y < LastRow; ++y) {
            for (int32 x = FirstColumn; x < LastColumn; ++x) {
                const int32 column = side == 0 ? x : SpecifiedCaptureSceneSize.x - 1 - x;
                const usize pixel =
                    static_cast<usize>(y) * static_cast<usize>(SpecifiedCaptureSceneSize.x) +
                    static_cast<usize>(column);
                const auto added = [&](LightmapSceneFrame frame) noexcept {
                    return PixelAt(frames[static_cast<usize>(frame)], pixel) - PixelAt(base, pixel);
                };
                // 동적 하늘빛만 저장한 확산색을 쓴다. 라이트맵과 더하는 하늘빛은 base pass가
                // 저장하기 전의 색으로 더한다.
                const Vec3d stored = added(LightmapSceneFrame::SkyDynamic);
                const Vec3d dynamic = layered ? storedDiffuse.Restore(stored, expected) : stored;
                const Vec3d unoccluded = added(LightmapSceneFrame::SkyUnoccluded);
                const Vec3d recaptured = added(LightmapSceneFrame::SkyRecaptured);
                const Vec3d occluded = added(LightmapSceneFrame::SkyOccluded);
                storedRange.Add(stored, expected);
                bakedRange.Add(unoccluded, expected);
                dynamicError = math::Max(dynamicError, RelativeError(dynamic, expected));
                lightmapError = math::Max(lightmapError, RelativeError(unoccluded, dynamic));
                referenceError = math::Max(referenceError, RelativeError(unoccluded, expected));
                recapturedError = math::Max(recapturedError, RelativeError(recaptured, unoccluded));
                ratioSample = occluded.x / unoccluded.x;
                ratioError = math::Max(
                    ratioError, math::Max(math::Abs(ratioSample - ratio),
                                          math::Max(math::Abs(occluded.y / unoccluded.y - ratio),
                                                    math::Abs(occluded.z / unoccluded.z - ratio))));
            }
        }

        const char* name = side == 0 ? "left" : "right";
        printf("    scene LM %s sky: dynamic error %.5f, lightmap error %.5f (reference %.5f), "
               "recaptured error %.5f, occlusion %.4f, reference %.4f, error %.5f\n",
               name, dynamicError, lightmapError, referenceError, recapturedError, ratioSample,
               ratio, ratioError);
        storedRange.Print(name, "dynamic");
        bakedRange.Print(name, "lightmap");
        check(dynamicError <= SkyTolerance,
              "scene LM dynamic sky light matches the lower hemisphere irradiance");
        check(lightmapError <= RelativeTolerance,
              "scene LM sky light added with the lightmap matches the dynamic sky light");
        check(referenceError <= SkyTolerance,
              "scene LM sky light added with the lightmap matches the CPU irradiance");
        check(
            recapturedError <= RelativeTolerance,
            "scene LM sky light added with the lightmap is kept in a frame that captures the sky");
        check(ratioError <= SkyRatioTolerance,
              side == 0
                  ? "scene LM stationary sky light is multiplied by the baked sky occlusion"
                  : "scene LM stationary sky light is whole where the atlas has no occlusion");
    }
}

double Luminance(const Vec3d& color) noexcept {
    return static_cast<double>(LinearColor(static_cast<float>(color.x), static_cast<float>(color.y),
                                           static_cast<float>(color.z), 1.0f)
                                   .Luminance());
}

// 벽이 받는 정적 간접 조도의 휘도다(확산 색을 곱하기 전).
double ExpectedIrradiance(uint32 side) noexcept {
    const Vec3d lightmap = ExpectedLightmap(side);
    const double diffuse = 1.0 - Metallic;
    return Luminance(Vec3d(lightmap.x / (BaseColor.x * diffuse),
                           lightmap.y / (BaseColor.y * diffuse),
                           lightmap.z / (BaseColor.z * diffuse)));
}

// 화소 하나의 세 채널에서 value ÷ base의 최대·최소다.
struct RatioRange {
    double low = 1.0e9;
    double high = -1.0e9;

    void Add(const Vec3d& value, const Vec3d& base) noexcept {
        const double ratios[] = {value.x / base.x, value.y / base.y, value.z / base.z};
        for (const double ratio : ratios) {
            low = math::Min(low, ratio);
            high = math::Max(high, ratio);
        }
    }

    double Error(double expected) const noexcept {
        return math::Max(math::Abs(low / expected - 1.0), math::Abs(high / expected - 1.0));
    }
};

usize ScenePixel(uint32 side, int32 x, int32 y) noexcept {
    const int32 column = side == 0 ? x : SpecifiedCaptureSceneSize.x - 1 - x;
    return static_cast<usize>(y) * static_cast<usize>(SpecifiedCaptureSceneSize.x) +
           static_cast<usize>(column);
}

// 반사와 구운 조명의 섞기를 대조한다(30.6.8절 RS7e3). 벽의 roughness 0.45는 섞기 구간(0.1–0.3)
// 밖이라 배율은 간접 조도 ÷ 평균 밝기 그대로다.
void CheckLightmapSceneMixing(const Array<Array<uint8>>& frames, bool deferred,
                              bool readsSkyOcclusion, DecalCheck check) noexcept {
    using Frame = LightmapSceneFrame;
    const auto at = [&frames](Frame frame, usize pixel) noexcept {
        return PixelAt(frames[static_cast<usize>(frame)], pixel);
    };
    const double tolerance = deferred ? DeferredMixTolerance : ForwardMixTolerance;
    for (uint32 side = 0; side < LightmapSceneSideCount; ++side) {
        const Vec3 color = LightmapSceneCaptureColor(side);
        const double captureAverage =
            static_cast<double>(color.x + color.y + color.z) * ChannelAverage;
        const double irradiance = ExpectedIrradiance(side);
        const double captureWeight = irradiance / captureAverage;
        const double skyRatio = readsSkyOcclusion ? ExpectedSkyRatio(side) : 1.0;
        const double skyIrradiance =
            Luminance(Vec3d(SkyColor.x * SkyLowerColor.x, SkyColor.y * SkyLowerColor.y,
                            SkyColor.z * SkyLowerColor.z)) *
            SkyLobe(Vec3d(-1.0, 0.0, 0.0)) * skyRatio;
        const double skyAverage = SkyCoverage * ChannelAverage *
                                  (SkyLowerColor.x + SkyLowerColor.y + SkyLowerColor.z) *
                                  Luminance(SkyColor);
        const double skyWeight = (irradiance + skyIrradiance) / skyAverage;
        RatioRange captureRatio;
        RatioRange skyMixed;
        double grown = 0.0;
        double empty = 0.0;
        for (int32 y = CaptureFirstRow; y < CaptureLastRow; ++y) {
            for (int32 x = CaptureFirstColumn; x < CaptureLastColumn; ++x) {
                const usize pixel = ScenePixel(side, x, y);
                const Vec3d baked = at(Frame::Baked, pixel);
                const Vec3d mixed = at(Frame::CaptureBoth, pixel);
                captureRatio.Add(mixed - baked, at(Frame::CapturePlain, pixel) - baked);
                if (side == 0) {
                    grown = math::Max(grown, RelativeError(at(Frame::CaptureLeft, pixel), mixed));
                }

                const Vec3d sky = at(Frame::SkyMixed, pixel);
                empty = math::Max(empty, RelativeError(at(Frame::SkyEmptySlots, pixel), sky));
                // 섞지 않은 하늘 반사는 SkyBaked에서 라이트맵을 뺀 값이다.
                const Vec3d reflection = at(Frame::SkyBaked, pixel) - baked;
                skyMixed.Add(sky - at(Frame::SkyOccluded, pixel) + reflection, reflection);
            }
        }

        const char* name = side == 0 ? "left" : "right";
        printf(
            "    scene LM %s reflection: weight %.4f to %.4f, reference %.4f; sky weight %.4f to "
            "%.4f, reference %.4f; grown array %.5f, empty slots %.5f\n",
            name, captureRatio.low, captureRatio.high, captureWeight, skyMixed.low, skyMixed.high,
            skyWeight, grown, empty);
        check(math::Abs(captureWeight - 1.0) >= MinimumMixChange &&
                  math::Abs(skyWeight - 1.0) >= MinimumMixChange,
              "scene LM reflections are mixed by a weight away from one");
        check(captureRatio.Error(captureWeight) <= tolerance,
              "scene LM capture reflection is scaled by the baked irradiance over its brightness");
        check(grown <= KeptTolerance,
              "scene LM keeps the capture brightness when the capture array grows");
        check(skyMixed.Error(skyWeight) <= tolerance,
              "scene LM stationary sky reflection is mixed with the baked irradiance");
        check(empty <= KeptTolerance,
              "scene LM empty capture slots leave the mixed sky reflection alone");
    }
}

// 구운 조명의 화면 AO를 대조한다(30.6.8절 RS7e3). 왼쪽 벽에서 선반을 뺀 화소만 본다.
void CheckLightmapSceneOcclusion(const Array<Array<uint8>>& frames, bool deferred,
                                 DecalCheck check) noexcept {
    using Frame = LightmapSceneFrame;
    const auto at = [&frames](Frame frame, usize pixel) noexcept {
        return PixelAt(frames[static_cast<usize>(frame)], pixel);
    };
    double kept = 0.0;
    double fraction = 0.0;
    double sunError = 0.0;
    RatioRange applied;
    for (int32 y = FirstRow; y < LastRow; ++y) {
        if (y >= ShelfFirstRow && y < ShelfLastRow) {
            continue;
        }

        for (int32 x = FirstColumn; x < LastColumn; ++x) {
            const usize pixel = ScenePixel(0, x, y);
            const Vec3d baked = at(Frame::Baked, pixel);
            const Vec3d off = at(Frame::OcclusionKept, pixel);
            const Vec3d on = at(Frame::OcclusionApplied, pixel);
            kept = math::Max(kept, RelativeError(off, baked));
            fraction = math::Max(fraction, RelativeError(on, off));
            applied.Add(on, baked);
            // 태양의 몫은 비율과 상관없다.
            const Vec3d added = at(Frame::SunOcclusionKept, pixel) - off;
            const Vec3d addedApplied = at(Frame::SunOcclusionApplied, pixel) - on;
            sunError = math::Max(sunError, RelativeError(addedApplied + baked, added + baked));
        }
    }

    printf("    scene LM occlusion: static fraction 0 error %.5f, 1 scales by %.4f to %.4f, change "
           "%.5f, sun error %.5f\n",
           kept, applied.low, applied.high, fraction, sunError);
    check(applied.low <= 1.0 - MinimumOcclusion && applied.high <= 1.0 + OcclusionTolerance,
          "scene LM screen occlusion darkens the baked lighting beside the shelf");
    check(sunError <= OcclusionTolerance,
          "scene LM static occlusion fraction leaves the direct light alone");
    if (deferred) {
        check(kept <= OcclusionTolerance,
              "scene LM static occlusion fraction 0 keeps the baked lighting whole");
    } else {
        // Forward+는 늘 라이트맵에 화면 AO를 곱하고 비율을 읽지 않는다(UE forward와 같다).
        check(fraction <= OcclusionTolerance,
              "scene LM Forward+ ignores the static occlusion fraction");
    }
}

// 정면으로 보는 왼쪽 벽의 화면 → 메시 UV 식이다. 내장 cube의 −X 면이 가진 UV와 벽의 자리로 구한다.
// 그 면의 u는 화면의 세로라 두 방향의 기울기를 UV 축마다 둔다. LightmapUvs 노드는 SM5부터라(UE와
// 같다) GLES 형식에서는 화면에서 UV를 읽을 수 없다.
struct WallUvMap {
    WallUvMap() noexcept {
        const render::BuiltinMeshData cube = render::GetBuiltinMeshData(render::BuiltinMesh::Cube);
        const auto positionOf = [&cube](uint16 index) noexcept {
            const float* const position = cube.vertices[index].position;
            return Vec3d(static_cast<double>(position[0]), static_cast<double>(position[1]),
                         static_cast<double>(position[2]));
        };
        const auto uvOf = [&cube](uint16 index) noexcept {
            const float* const uv = cube.vertices[index].texCoord;
            return Vec2d(static_cast<double>(uv[0]), static_cast<double>(uv[1]));
        };
        for (usize index = 0; index + 2 < cube.indices.Size(); index += 3) {
            const uint16* const corners = &cube.indices[index];
            const Vec3d a = positionOf(corners[0]);
            const Vec3d ab = positionOf(corners[1]) - a;
            const Vec3d ac = positionOf(corners[2]) - a;
            if (a.x > 0.0 || ab.x != 0.0 || ac.x != 0.0) {
                continue;
            }

            // 삼각형 하나가 면 전체의 UV 식을 준다.
            const Vec2d uvA = uvOf(corners[0]);
            const Vec2d uvAb = uvOf(corners[1]) - uvA;
            const Vec2d uvAc = uvOf(corners[2]) - uvA;
            const double inverseArea = 1.0 / (ab.y * ac.z - ab.z * ac.y);
            const Vec2d perY = (uvAb * ac.z - uvAc * ab.z) * inverseArea;
            const Vec2d perZ = (uvAc * ab.y - uvAb * ac.y) * inverseArea;
            // 화소 가운데가 보는 벽 위의 자리다. 화면의 오른쪽이 +Y, 아래가 −Z다.
            const Mat4d wall = SpecifiedCaptureWall(0);
            const Vec3d center = wall.GetTranslation();
            constexpr double PixelSize = WallDistance / PixelsPerSlope;
            constexpr double HalfWidth = 0.5 * SpecifiedCaptureSceneSize.x;
            constexpr double HalfHeight = 0.5 * SpecifiedCaptureSceneSize.y;
            const double firstY = ((0.5 - HalfWidth) * PixelSize - center.y) / wall.m[5];
            const double firstZ = ((HalfHeight - 0.5) * PixelSize - center.z) / wall.m[10];
            perColumn = perY * (PixelSize / wall.m[5]);
            perRow = perZ * (-PixelSize / wall.m[10]);
            origin = uvA + perY * (firstY - a.y) + perZ * (firstZ - a.z);
            return;
        }
    }

    // x와 y는 화소 번호다.
    Vec2d At(double x, double y) const noexcept {
        return origin + perColumn * x + perRow * y;
    }

    // 메시 UV 1이 texels일 때 화소 하나의 texel 폭이다(셰이더의 |ddx| + |ddy|).
    Vec2d PixelWidth(const Vec2d& texels) const noexcept {
        return Vec2d((math::Abs(perColumn.x) + math::Abs(perRow.x)) * texels.x,
                     (math::Abs(perColumn.y) + math::Abs(perRow.y)) * texels.y);
    }

    Vec2d perColumn;
    Vec2d perRow;
    Vec2d origin;
};

// M_LightmapUvs의 화소는 (라이트맵 UV, u + 2v)다(30.7.8절 RS7e5e). 왼쪽 벽은 라이트맵 UV를 되돌린
// 메시 UV가 셋째 채널과 메시의 UV 식에 맞고, 라이트맵이 없는 오른쪽 벽은 (0, 0)이다.
void CheckLightmapSceneUvs(const Array<Array<uint8>>& frames, DecalCheck check) noexcept {
    const Array<uint8>& image = frames[static_cast<usize>(LightmapSceneFrame::LightmapUvs)];
    const WallUvMap uvMap;
    double error = 0.0;
    double placeError = 0.0;
    double unbaked = 0.0;
    double unbakedMesh = 1.0e9;
    Vec2d low(1.0e9, 1.0e9);
    Vec2d high(-1.0e9, -1.0e9);
    for (int32 y = FirstRow; y < LastRow; ++y) {
        for (int32 x = FirstColumn; x < LastColumn; ++x) {
            const Vec3d baked = PixelAt(image, ScenePixel(0, x, y));
            const Vec2d uv((baked.x - CoordinateScaleBias.z) / CoordinateScaleBias.x,
                           (baked.y - CoordinateScaleBias.w) / CoordinateScaleBias.y);
            error = math::Max(error, math::Abs(uv.x + uv.y * 2.0 - baked.z));
            const Vec2d place = uv - uvMap.At(x, y);
            placeError = math::Max(placeError, math::Max(math::Abs(place.x), math::Abs(place.y)));
            low = Vec2d(math::Min(low.x, uv.x), math::Min(low.y, uv.y));
            high = Vec2d(math::Max(high.x, uv.x), math::Max(high.y, uv.y));
            const Vec3d plain = PixelAt(image, ScenePixel(1, x, y));
            unbaked = math::Max(unbaked, math::Max(math::Abs(plain.x), math::Abs(plain.y)));
            unbakedMesh = math::Min(unbakedMesh, plain.z);
        }
    }

    printf("    scene LM lightmap UVs: mesh UV (%.3f, %.3f)-(%.3f, %.3f), error %.5f, off "
           "the mesh UVs by %.5f, without a lightmap %.5f\n",
           low.x, low.y, high.x, high.y, error, placeError, unbaked);
    check(error <= LightmapUvTolerance,
          "scene LM material reads the atlas UVs of the instance lightmap");
    check(placeError <= LightmapUvTolerance,
          "scene LM lightmap UVs are the mesh UVs at every wall pixel");
    check(high.x - low.x >= MinimumUvRange && high.y - low.y >= MinimumUvRange && low.x >= 0.0 &&
              low.y >= 0.0 && high.x <= 1.0 && high.y <= 1.0,
          "scene LM lightmap UVs cover the wall");
    check(unbaked == 0.0 && unbakedMesh > 0.0,
          "scene LM material reads zero lightmap UVs without a lightmap");
}

// 화소에 곱해진 격자 밝기다.
double DensityGridOf(const Vec3d& pixel, const Vec3& expected) noexcept {
    const Vec3d color(static_cast<double>(expected.x), static_cast<double>(expected.y),
                      static_cast<double>(expected.z));
    return Dot(pixel, color) / Dot(color, color);
}

// 화소 ÷ 기대 색이 격자 밝기 하나로 맞는지 본다. 격자는 화소 안에서 평균되므로 0.7과 1 사이다.
struct DensityMeasure {
    double error = 0.0;
    double gridLow = 1.0e9;
    double gridHigh = 0.0;

    void Add(const Vec3d& pixel, const Vec3& expected) noexcept {
        const Vec3d color(static_cast<double>(expected.x), static_cast<double>(expected.y),
                          static_cast<double>(expected.z));
        const double grid = DensityGridOf(pixel, expected);
        const Vec3d rest = pixel - color * grid;
        error = math::Max(
            error, math::Max(math::Abs(rest.x), math::Max(math::Abs(rest.y), math::Abs(rest.z))));
        gridLow = math::Min(gridLow, grid);
        gridHigh = math::Max(gridHigh, grid);
    }
};

// LightmapDensityColor.rsh의 격자와 같은 식이다. width는 화소의 texel 폭이다.
double ReferenceDensityGrid(const Vec2d& texel, const Vec2d& width) noexcept {
    const auto wave = [](double at, double span) noexcept {
        const auto ramp = [](double value) noexcept {
            const double half = value * 0.5;
            return math::Abs(half - math::Floor(half) - 0.5);
        };
        return 2.0 * (ramp(at - 0.5 * span) - ramp(at + 0.5 * span)) / span;
    };
    const double dark = 0.5 - 0.5 * wave(texel.x, width.x) * wave(texel.y, width.y);
    return 1.0 + (DensityGridDark - 1.0) * dark;
}

// 편집 보기 모드 Lightmap Density를 CPU 참조 색과 대조한다(Ignis 14.19.3절). layered 장면에는
// M_Masked가 없어 오른쪽 벽도 M_Wpo다.
void CheckLightmapSceneDensity(const Array<Array<uint8>>& frames, bool layered,
                               DecalCheck check) noexcept {
    constexpr double GridSlack = 0.01;
    const render::LightmapDensitySettings settings = LightmapSceneDensitySettings();
    const WallUvMap uvMap;
    for (uint32 step = 0; step < 2; ++step) {
        const bool material = step == 1;
        const LightmapSceneFrame frame = material ? LightmapSceneFrame::LightmapDensityMaterial
                                                  : LightmapSceneFrame::LightmapDensity;
        const Array<uint8>& image = frames[static_cast<usize>(frame)];
        const char* name = material ? "material" : "engine";
        const double unbuilt = LightmapSceneUnbuiltLightmap(frame).innerResolution;
        const Vec2d texels[LightmapSceneSideCount] = {
            Vec2d(static_cast<double>(DensityScaleBias.x) * LightmapSceneAtlasSize,
                  static_cast<double>(DensityScaleBias.y) * (LightmapSceneAtlasSize / 2)),
            Vec2d(unbuilt, unbuilt)};
        const Vec2d starts[LightmapSceneSideCount] = {
            Vec2d(static_cast<double>(DensityScaleBias.z) * LightmapSceneAtlasSize,
                  static_cast<double>(DensityScaleBias.w) * (LightmapSceneAtlasSize / 2)),
            Vec2d(0.0, 0.0)};
        for (uint32 side = 0; side < LightmapSceneSideCount; ++side) {
            const Mat4d wall = SpecifiedCaptureWall(side);
            const double area = wall.m[5] * wall.m[10] * MeshSide * MeshSide;
            const double density = math::Sqrt(texels[side].x * texels[side].y / area);
            const Vec3 expected =
                render::ReferenceLightmapDensityColor(static_cast<float>(density), settings);
            const bool masked = material && side == 1 && !layered;
            // 돌린 벽은 격자가 원근으로 휘어 색만 본다.
            const bool turned = !material && side == 1;
            // 벽을 올리면 같은 화소가 그만큼 아래의 UV를 본다.
            const double rise =
                material && !masked ? WpoOffset / WallDistance * PixelsPerSlope : 0.0;
            const double column = side == 0 ? 0.0 : WallSpacing / WallDistance * PixelsPerSlope;
            const Vec2d width = uvMap.PixelWidth(texels[side]);
            DensityMeasure measure;
            double gridError = 0.0;
            double holeLight = 0.0;
            uint32 holes = 0;
            for (int32 y = FirstRow; y < LastRow; ++y) {
                // 왼쪽 벽 앞의 선반과 그 이웃 줄은 뺀다(미분이 다른 물체에 걸친다).
                if (side == 0 && y >= ShelfFirstRow - 2 && y <= ShelfLastRow + 2) {
                    continue;
                }

                for (int32 x = FirstColumn; x < LastColumn; ++x) {
                    const Vec3d pixel = PixelAt(image, ScenePixel(side, x, y));
                    const int32 screenX = side == 0 ? x : SpecifiedCaptureSceneSize.x - 1 - x;
                    const Vec2d uv = uvMap.At(screenX - column, y + rise);
                    if (masked && uv.x < HoleEdge + HoleMargin && uv.y < HoleEdge + HoleMargin) {
                        if (uv.x < HoleEdge - HoleMargin && uv.y < HoleEdge - HoleMargin) {
                            ++holes;
                            holeLight = math::Max(holeLight,
                                                  math::Max(pixel.x, math::Max(pixel.y, pixel.z)));
                        }

                        continue;
                    }

                    measure.Add(pixel, expected);
                    if (!turned) {
                        const Vec2d texel(uv.x * texels[side].x + starts[side].x,
                                          uv.y * texels[side].y + starts[side].y);
                        gridError =
                            math::Max(gridError, math::Abs(DensityGridOf(pixel, expected) -
                                                           ReferenceDensityGrid(texel, width)));
                    }
                }
            }

            printf("    scene LM density, %s shader, %s wall: %.5f texel/cm, color (%.4f, %.4f, "
                   "%.4f), error %.5f, grid %.4f to %.4f, grid error %.5f, holes %u (%.4f)\n",
                   name, side == 0 ? "atlas" : "unbuilt", density, static_cast<double>(expected.x),
                   static_cast<double>(expected.y), static_cast<double>(expected.z), measure.error,
                   measure.gridLow, measure.gridHigh, gridError, holes, holeLight);
            check(measure.error <= DensityTolerance,
                  "scene LM density view shows the CPU reference color");
            check(measure.gridLow >= DensityGridDark - GridSlack &&
                      measure.gridHigh <= 1.0 + GridSlack,
                  "scene LM density view keeps the texel grid between its two shades");
            check(gridError <= DensityGridTolerance,
                  material ? "scene LM density view draws the material walls where they are"
                           : "scene LM density view places the grid on the lightmap texels");
            check((holes != 0) == masked && holeLight == 0.0,
                  "scene LM density view keeps the holes of a masked material");
            if (side == 0) {
                // texel 하나가 화소 여러 개라 두 밝기가 그대로 나온다.
                check(measure.gridLow <= DensityGridDark + GridSlack &&
                          measure.gridHigh >= 1.0 - GridSlack,
                      "scene LM density view shows both shades of the texel grid");
            }
        }

        const Vec3 shelf =
            material ? render::LightmapDensitySelectedColor : render::LightmapDensityUnmappedColor;
        const Vec3d pixel = PixelAt(image, ScenePixel(0, ShelfColumn, ShelfRow));
        printf("    scene LM density, %s shader, shelf: (%.4f, %.4f, %.4f)\n", name, pixel.x,
               pixel.y, pixel.z);
        check(math::Abs(pixel.x - static_cast<double>(shelf.x)) <= DensityTolerance &&
                  math::Abs(pixel.y - static_cast<double>(shelf.y)) <= DensityTolerance &&
                  math::Abs(pixel.z - static_cast<double>(shelf.z)) <= DensityTolerance,
              material ? "scene LM density view marks the selected instance"
                       : "scene LM density view shows an instance without a lightmap");
    }
}

// 편집 보기 모드 Lightmap Texels를 상태마다의 색과 대조한다(Ignis 14.19.6절). 두 벽은 atlas에서
// 같은 자리를 쓰지만 상태가 다르다.
void CheckLightmapSceneTexels(const Array<Array<uint8>>& frames, DecalCheck check) noexcept {
    using Mark = render::RenderLightmapTexelMark;
    constexpr uint32 AllMarks = (1u << render::RenderLightmapTexelMarkCount) - 1;
    const WallUvMap uvMap;
    const Vec2d texels(static_cast<double>(DensityScaleBias.x) * LightmapSceneAtlasSize,
                       static_cast<double>(DensityScaleBias.y) * (LightmapSceneAtlasSize / 2));
    const Vec2d start(static_cast<double>(DensityScaleBias.z) * LightmapSceneAtlasSize,
                      static_cast<double>(DensityScaleBias.w) * (LightmapSceneAtlasSize / 2));
    const Vec2d width = uvMap.PixelWidth(texels);
    const auto isNearEdge = [](double texel) noexcept {
        const double inside = texel - math::Floor(texel);
        return inside < TexelEdgeMargin || inside > 1.0 - TexelEdgeMargin;
    };
    for (uint32 step = 0; step < 3; ++step) {
        const LightmapSceneFrame frame = static_cast<LightmapSceneFrame>(
            static_cast<uint32>(LightmapSceneFrame::LightmapTexels) + step);
        const Array<uint8>& image = frames[static_cast<usize>(frame)];
        uint32 seen = 0;
        for (uint32 side = 0; side < LightmapSceneSideCount; ++side) {
            const bool isUnknown = side == 0 && frame == LightmapSceneFrame::LightmapTexelsReplaced;
            const double column = side == 0 ? 0.0 : WallSpacing / WallDistance * PixelsPerSlope;
            double error = 0.0;
            uint32 compared = 0;
            for (int32 y = FirstRow; y < LastRow; ++y) {
                if (side == 0 && y >= ShelfFirstRow - 2 && y <= ShelfLastRow + 2) {
                    continue;
                }

                for (int32 x = FirstColumn; x < LastColumn; ++x) {
                    const int32 screenX = side == 0 ? x : SpecifiedCaptureSceneSize.x - 1 - x;
                    const Vec2d uv = uvMap.At(screenX - column, y);
                    const Vec2d texel(uv.x * texels.x + start.x, uv.y * texels.y + start.y);
                    if (isNearEdge(texel.x) || isNearEdge(texel.y)) {
                        continue;
                    }

                    const Mark mark =
                        isUnknown
                            ? Mark::Unknown
                            : LightmapSceneTexelMark(frame, side, static_cast<uint32>(texel.x),
                                                     static_cast<uint32>(texel.y));
                    const Vec3 color = render::LightmapTexelMarkColors[static_cast<uint32>(mark)];
                    const double grid = ReferenceDensityGrid(texel, width);
                    const Vec3d expected(static_cast<double>(color.x) * grid,
                                         static_cast<double>(color.y) * grid,
                                         static_cast<double>(color.z) * grid);
                    const Vec3d rest = PixelAt(image, ScenePixel(side, x, y)) - expected;
                    error = math::Max(error, rest.MaxAbsComponent());
                    seen |= isUnknown ? 0u : 1u << static_cast<uint32>(mark);
                    ++compared;
                }
            }

            printf("    scene LM texel states, frame %u, %s wall: error %.5f over %u pixels\n",
                   step, side == 0 ? "left" : "right", error, compared);
            check(compared >= MinimumTexelPixels,
                  "scene LM texel state view compares enough of the wall");
            check(error <= DensityGridTolerance,
                  isUnknown ? "scene LM texel state view shows an atlas without states as unknown"
                            : "scene LM texel state view shows the state of every texel");
        }

        check(seen == AllMarks, "scene LM texel state view covers every state");
        // 고른 물체도 상태를 칠한다. 선반의 상태는 무효다.
        const Vec3d shelf = PixelAt(image, ScenePixel(0, ShelfColumn, ShelfRow));
        printf("    scene LM texel states, frame %u, shelf: (%.4f, %.4f, %.4f)\n", step, shelf.x,
               shelf.y, shelf.z);
        check(shelf.x >= DensityGridDark - DensityTolerance && shelf.x <= 1.0 + DensityTolerance &&
                  shelf.y == 0.0 && shelf.z == 0.0,
              "scene LM texel state view shows the state of an object without an atlas");
    }
}

} // namespace

bool IsLightmapTexelFrame(LightmapSceneFrame frame) noexcept {
    return frame == LightmapSceneFrame::LightmapTexels ||
           frame == LightmapSceneFrame::LightmapTexelsKept ||
           frame == LightmapSceneFrame::LightmapTexelsReplaced;
}

render::RenderLightmapTexelMark LightmapSceneTexelMark(LightmapSceneFrame frame, uint32 side,
                                                       uint32 x, uint32 y) noexcept {
    // 가로와 세로의 이웃이 모두 다르고, 벽과 프레임마다 자리가 밀린다.
    constexpr uint32 RowStep = 2;
    constexpr uint32 SideStep = 1;
    constexpr uint32 ReplacedStep = 3;
    const uint32 replaced = frame == LightmapSceneFrame::LightmapTexelsReplaced ? ReplacedStep : 0u;
    return static_cast<render::RenderLightmapTexelMark>(
        (x + y * RowStep + side * SideStep + replaced) % render::RenderLightmapTexelMarkCount);
}

bool FillLightmapSceneTexelMarks(Array<uint32>& words, LightmapSceneFrame frame,
                                 uint32 side) noexcept {
    constexpr uint32 Height = LightmapSceneAtlasSize / 2;
    words.Clear();
    if (!words.TryResize(static_cast<usize>(
            render::RenderLightmapTexelWordCount(LightmapSceneAtlasSize, Height)))) {
        return false;
    }

    for (uint32 y = 0; y < Height; ++y) {
        for (uint32 x = 0; x < LightmapSceneAtlasSize; ++x) {
            const uint32 texel = y * LightmapSceneAtlasSize + x;
            const uint32 lane = texel % render::RenderLightmapTexelMarksPerWord;
            words[texel / render::RenderLightmapTexelMarksPerWord] |=
                static_cast<uint32>(LightmapSceneTexelMark(frame, side, x, y))
                << (lane * render::RenderLightmapTexelMarkBits);
        }
    }

    return true;
}

render::RenderUnbuiltLightmapDesc LightmapSceneShelfTexels() noexcept {
    render::RenderUnbuiltLightmapDesc desc;
    desc.innerResolution = UnbuiltInnerResolution;
    desc.mark = render::RenderLightmapTexelMark::Invalid;
    return desc;
}

bool IsLightmapDensityFrame(LightmapSceneFrame frame) noexcept {
    return frame == LightmapSceneFrame::LightmapDensity ||
           frame == LightmapSceneFrame::LightmapDensityMaterial;
}

bool IsLightOverlapFrame(LightmapSceneFrame frame) noexcept {
    return frame == LightmapSceneFrame::LightOverlapEmpty ||
           frame == LightmapSceneFrame::LightOverlapEmptyAgain ||
           frame == LightmapSceneFrame::LightOverlap;
}

render::LightmapDensitySettings LightmapSceneDensitySettings() noexcept {
    render::LightmapDensitySettings settings;
    settings.ideal = DensityIdeal;
    settings.max = DensityMax;
    return settings;
}

render::RenderUnbuiltLightmapDesc LightmapSceneUnbuiltLightmap(LightmapSceneFrame frame) noexcept {
    render::RenderUnbuiltLightmapDesc desc;
    desc.innerResolution = frame == LightmapSceneFrame::LightmapDensityMaterial
                               ? UnbuiltOverResolution
                               : UnbuiltInnerResolution;
    return desc;
}

Vec4 LightmapSceneDensityScaleBias() noexcept {
    return DensityScaleBias;
}

Mat4d LightmapSceneTurnedWall() noexcept {
    const Mat4d wall = SpecifiedCaptureWall(1);
    const Vec3d center = wall.GetTranslation();
    return wall * Mat4d::Translation(center * -1.0) *
           MakeRotation(Rotator<double>(0.0, DensityWallTurn, 0.0).ToQuaternion()) *
           Mat4d::Translation(center);
}

void CheckLightmapScene(const Array<Array<uint8>>& frames, bool deferred, bool layered,
                        bool readsMasks, bool readsSkyOcclusion, bool hasLightmapUvs,
                        LightmapSceneVoxelGi voxelGi, DecalCheck check) noexcept {
    const Array<uint8>& bakedImage = frames[static_cast<usize>(LightmapSceneFrame::Baked)];
    const Array<uint8>& maskedImage = frames[static_cast<usize>(LightmapSceneFrame::Masked)];
    const Array<uint8>& voxelImage =
        frames[static_cast<usize>(LightmapSceneFrame::BakedWithVoxelGi)];
    const Array<uint8>& litImage = frames[static_cast<usize>(LightmapSceneFrame::Unbaked)];
    const Vec3d expected[LightmapSceneSideCount] = {ExpectedLightmap(0), ExpectedLightmap(1)};
    const Vec3d emissive(Emissive, Emissive, Emissive);
    // 태양 확산만의 휘도다(정반사가 있어 화소는 이보다 밝다).
    const double weight = -LightmapSceneSun(LightmapSceneFrame::Unbaked).direction.x *
                          (1.0 - Metallic) / math::Pi<double>;
    // 태양은 저장한 확산색을 비춘다. 다층 저장은 원래 색보다 어두운 값을 고르는 화소가 있다.
    const Vec3d stored =
        layered ? LayeredStoredDiffuse(BaseColor, Metallic).Lowest() : Vec3d::Splat(1.0);
    const Vec3d sun(BaseColor.x * SunColor.x * weight * stored.x,
                    BaseColor.y * SunColor.y * weight * stored.y,
                    BaseColor.z * SunColor.z * weight * stored.z);
    double errors[LightmapSceneSideCount] = {};
    // 둘째 프레임에 더해진 태양 ÷ 가려지지 않은 태양과 CPU mask의 차이다.
    const double masks[LightmapSceneSideCount] = {readsMasks ? ExpectedMask(0) : 1.0,
                                                  readsMasks ? ExpectedMask(1) : 1.0};
    double maskErrors[LightmapSceneSideCount] = {};
    double maskSample[LightmapSceneSideCount] = {};
    double weakest = 1.0e9;
    double voxelLowest = 1.0e9;
    double voxelHighest = 0.0;
    Vec3d sample[LightmapSceneSideCount];
    for (int32 y = FirstRow; y < LastRow; ++y) {
        for (int32 x = FirstColumn; x < LastColumn; ++x) {
            const usize row =
                static_cast<usize>(y) * static_cast<usize>(SpecifiedCaptureSceneSize.x);
            const usize pixels[LightmapSceneSideCount] = {
                row + static_cast<usize>(x),
                row + static_cast<usize>(SpecifiedCaptureSceneSize.x - 1 - x)};
            for (uint32 side = 0; side < LightmapSceneSideCount; ++side) {
                sample[side] = PixelAt(bakedImage, pixels[side]) - emissive;
                errors[side] = math::Max(errors[side], RelativeError(sample[side], expected[side]));
                const Vec3d voxel = PixelAt(voxelImage, pixels[side]) - emissive;
                const double ratios[] = {voxel.x / expected[side].x, voxel.y / expected[side].y,
                                         voxel.z / expected[side].z};
                for (const double ratio : ratios) {
                    voxelLowest = math::Min(voxelLowest, ratio);
                    voxelHighest = math::Max(voxelHighest, ratio);
                }

                const Vec3d lit = PixelAt(litImage, pixels[side]) - emissive;
                weakest = math::Min(
                    weakest, math::Min(lit.x / sun.x, math::Min(lit.y / sun.y, lit.z / sun.z)));
                const Vec3d added = PixelAt(maskedImage, pixels[side]) - emissive - sample[side];
                maskSample[side] = added.x / lit.x;
                maskErrors[side] =
                    math::Max(maskErrors[side],
                              math::Max(math::Abs(maskSample[side] - masks[side]),
                                        math::Max(math::Abs(added.y / lit.y - masks[side]),
                                                  math::Abs(added.z / lit.z - masks[side]))));
            }
        }
    }

    for (uint32 side = 0; side < LightmapSceneSideCount; ++side) {
        printf("    scene LM %s quality: (%.4f, %.4f, %.4f), reference (%.4f, %.4f, %.4f), error "
               "%.5f\n",
               side == 0 ? "high" : "low", sample[side].x, sample[side].y, sample[side].z,
               expected[side].x, expected[side].y, expected[side].z, errors[side]);
        printf("    scene LM %s quality sun mask: %.4f, reference %.4f, error %.5f\n",
               side == 0 ? "high" : "low", maskSample[side], masks[side], maskErrors[side]);
    }

    printf("    scene LM with voxel GI: %.4f to %.4f of the lightmap light\n", voxelLowest,
           voxelHighest);
    printf("    scene LM without lightmaps: at least %.4f of the sun diffuse\n", weakest);
    check(errors[0] <= RelativeTolerance,
          "scene LM high quality lightmap matches the CPU decoding and the baked sun adds nothing");
    check(errors[1] <= RelativeTolerance,
          "scene LM low quality lightmap matches the CPU decoding and the baked sun adds nothing");
    check(maskErrors[0] <= MaskTolerance,
          "scene LM stationary sun is multiplied by its baked shadow channel");
    check(maskErrors[1] <= MaskTolerance,
          "scene LM stationary sun is shadowed where the lightmap has no channel for it");
    if (voxelGi == LightmapSceneVoxelGi::ReplacesLightmap) {
        check(math::Abs(voxelLowest) <= VoxelGiResidualLimit &&
                  math::Abs(voxelHighest) <= VoxelGiResidualLimit,
              "scene LM lightmaps are off in a view that draws voxel diffuse GI");
    } else {
        check(voxelLowest >= VoxelGiKeptRatio && voxelHighest <= 1.0 + VoxelGiResidualLimit,
              "scene LM lightmaps stay on when they do not get voxel diffuse GI");
    }

    check(weakest >= 1.0 - RelativeTolerance,
          "scene LM walls without lightmaps are lit by the sun again");
    CheckLightmapSceneSky(frames, layered, readsSkyOcclusion, check);
    CheckLightmapSceneMixing(frames, deferred, readsSkyOcclusion, check);
    CheckLightmapSceneOcclusion(frames, deferred, check);
    if (hasLightmapUvs) {
        CheckLightmapSceneUvs(frames, check);
    } else {
        printf("    scene LM lightmap UVs: not checked, the LightmapUvs material needs SM5\n");
    }

    CheckLightmapSceneDensity(frames, layered, check);
    CheckLightmapSceneTexels(frames, check);
}

} // namespace sandbox
