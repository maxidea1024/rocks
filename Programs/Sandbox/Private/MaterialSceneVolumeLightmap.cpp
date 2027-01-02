#include "MaterialSceneVolumeLightmap.h"

#include "MaterialSceneSpecifiedCapture.h"

#include <Core/Math/Color.h>
#include <Core/Math/Float3Packed.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <StaticLighting/Volume/SampleVolumeLightmap.h>
#include <StaticLighting/Volume/VolumeLightmapTexel.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace material_scene_volume_lightmap_cpp {

using Frame = VolumeLightmapSceneFrame;
using Plate = VolumeLightmapScenePlate;

// M_LitConstant 원본의 값이다.
constexpr Vec3d BaseColor(0.8, 0.5, 0.3);
constexpr double Metallic = 0.25;
constexpr double Emissive = 0.01;

// 볼륨(카메라 기준 cm)이다. 두 거리의 판이 x축에서 다른 벽돌에 든다.
constexpr IntVec3 Cells(4, 8, 8);
constexpr Vec3d VolumeLow(200.0, -400.0, -400.0);
constexpr Vec3d VolumeHigh(440.0, 400.0, 400.0);
constexpr int32 BrickSize = 4;
constexpr int32 PaddedSize = BrickSize + 1;
constexpr int32 BaseBrickCells = 2;
constexpr uint32 AtlasColumns = 8;
constexpr usize TexelBytes = 4;
constexpr uint32 ShLayerCount = render::RenderVolumeLightmapShLayerCount;
constexpr uint32 ColorLayerCount = ShLayerCount + 1;
constexpr uint32 ShBandCount = 3;
// 조각이 덮는 칸이다. 위쪽 두 판의 일부만 덮는다.
constexpr IntVec3 PartFirstCell(1, 2, 4);
constexpr IntVec3 PartCells(2, 4, 3);

constexpr double MeshSide = 100.0;
constexpr double PlateThickness = 10.0;

// 판의 거리와 화면 화소 범위([first, last))다. 화면은 가로와 세로 시야각이 90°다.
struct PlateShape {
    double distance;
    IntVec2 first;
    IntVec2 last;
};

constexpr PlateShape Plates[] = {{300.0, IntVec2(3, 3), IntVec2(29, 29)},
                                 {340.0, IntVec2(35, 3), IntVec2(61, 29)},
                                 {300.0, IntVec2(3, 35), IntVec2(29, 61)}};
static_assert(sizeof(Plates) / sizeof(Plates[0]) == VolumeLightmapScenePlateCount,
              "Plates lists every plate");
// 판의 가장자리에서 대조하지 않는 화소 수다.
constexpr int32 PlateMargin = 2;

constexpr Vec3d SunColor(4.0, 3.0, 2.0);
constexpr Vec3d SkyColor(1.5, 1.2, 1.0);
constexpr Vec3d SkyLowerColor(0.6, 0.45, 0.3);
constexpr uint32 SkyResolution = 32;
// 아래 반구만 빛나는 하늘의 여섯 면 평균 비율(옆면 넷의 절반과 아랫면)과 UE
// ComputeAverageBrightness의 채널 가중이다.
constexpr double SkyCoverage = 0.5;
constexpr double ChannelAverage = 0.3333;

// spot은 화면 밖에서 오른쪽 위 판의 가운데를 비춘다. 상자가 그 사이를 막는다.
constexpr Vec3d SpotPosition(0.0, 700.0, 0.0);
constexpr Vec3d SpotTarget(340.0, 170.0, 170.0);
constexpr double SpotIntensity = 1.0e6;
constexpr float SpotCosOuterCone = 0.9f;
constexpr float SpotInvCosConeDifference = 20.0f;
constexpr double SpotRadius = 5000.0;
constexpr double BlockerFraction = 0.35;
constexpr double BlockerSide = 150.0;

// 태양 쪽 방향(광원 쪽)과, 그쪽으로 표지 없는 판에서 떨어진 상자다. 판의 태양 쪽 단면을 모두
// 덮는다.
constexpr Vec3d ToSun(-0.8, 0.0, 0.6);
constexpr double SunBlockerDistance = 600.0;
constexpr double SunBlockerSide = 340.0;
// 볼륨의 먼 면(440 cm) 밖에 둔 판의 거리다.
constexpr double OutsideDistance = 460.0;
// 모든 물체의 해상도보다 큰 기준이다.
constexpr uint32 AboveEveryObject = 16384;
// 옅은 preshadow의 기준이다. 판의 해상도(약 10)가 그 사이에 든다.
constexpr uint32 FadedPreshadowResolution = 64;

// 하드웨어 거르기의 소수부가 8 bit쯤이고 장면 색이 half다.
constexpr double IrradianceTolerance = 0.01;
constexpr double KeptTolerance = 0.002;
constexpr double DarkTolerance = 0.001;
constexpr double ShadowTolerance = 0.01;
constexpr double SkyTolerance = 0.03;
constexpr double SkyRatioTolerance = 0.015;
constexpr double BlockedTolerance = 0.01;
// 볼륨의 확산을 빼고 남은 태양이라 두 오차가 더해진다.
constexpr double OutsideTolerance = 0.03;
// 옅은 preshadow의 fade가 이 범위여야 대조에 뜻이 있다.
constexpr double MinimumFade = 0.1;
constexpr double MaximumFade = 0.9;
// 막히지 않은 spot이 적어도 이만큼은 더해야 대조에 뜻이 있다.
constexpr double MinimumSpot = 0.05;

// 안개다. 판까지의 투과율이 절반쯤이다. 격자 칸 하나가 화면 8화소다.
constexpr float FogDensity = 4.0e-3f;
constexpr float FogDistance = 1000.0f;
constexpr float FogForwardDistribution = 0.6f;
constexpr float FogExposure = 0.25f;
constexpr uint32 FogGridPixels = 8;
constexpr int32 FogGridSide = 8;
constexpr uint32 FogGridDepth = 64;
constexpr int32 FogGridCells = FogGridSide * FogGridSide;
static_assert(static_cast<int32>(FogGridPixels) * FogGridSide == SpecifiedCaptureSceneSize.x);
// 가림 둘은 6 bit이고 장면 색과 froxel은 half다.
constexpr double FogTolerance = 0.02;
constexpr double FogExposureTolerance = 0.005;
// 안개가 이만큼은 더해야 대조에 뜻이 있다.
constexpr double MinimumFogShare = 0.1;
constexpr double MinimumFogDifference = 0.05;

// 표본 구다. 노출 전 배율과 구의 확산 반사율(UE), 사각형의 크기 배율이다.
constexpr float SampleExposure = 0.25f;
constexpr double SampleDiffuse = 0.18;
constexpr double SampleQuadScale = 1.41421356;
// 구의 가장자리에서 이 비율 안쪽과 바깥쪽의 화소는 견주지 않는다.
constexpr double SampleEdgeInside = 0.95;
constexpr double SampleEdgeOutside = 1.03;
// 거의 같은 거리에서 겹친 두 구는 어느 것이 앞인지 견주지 않는다(cm).
constexpr double SampleDepthMargin = 1.0;
constexpr double SampleTolerance = 0.02;
// 어두운 채널은 이 값에 견준다. 구의 가장자리에서 법선이 조금만 달라도 상대 오차가 커진다.
constexpr double SampleMinimumColor = 0.05;
constexpr double SampleKeptTolerance = 0.002;

usize CellIndex(const IntVec3& cell) noexcept {
    return static_cast<usize>((cell.z * Cells.y + cell.y) * Cells.x + cell.x);
}

uint8 ToByte(double unorm) noexcept {
    return static_cast<uint8>(math::Clamp(unorm, 0.0, 1.0) * 255.0 + 0.5);
}

// 볼륨 안의 비율 position([0, 1]³)이 갖는 값이다. 조각은 축을 뒤집어 바탕과 다르다.
VolumeLightmapTexel TexelAt(const Vec3d& position, bool isPart) noexcept {
    const Vec3d at = isPart ? Vec3d(1.0, 1.0, 1.0) - position : position;
    const double axes[] = {at.x, at.y, at.z};
    VolumeLightmapTexel texel;
    texel.ambient = Float3Packed::FromVector(Vec3(static_cast<float>(1.0 + at.x + 0.5 * at.z),
                                                  static_cast<float>(0.6 + 1.5 * at.y),
                                                  static_cast<float>(0.8 + 1.2 * at.z)));
    for (uint32 layer = 0; layer < ShLayerCount; ++layer) {
        // 계수마다 축과 크기가 달라 층이나 채널이 바뀌면 드러난다. 조도는 늘 0보다 크다.
        const auto channel = [&](uint32 index) noexcept {
            const double amplitude =
                (static_cast<double>((layer * 4 + index) * 3 % 5) - 2.0) * 0.05;
            return ToByte(0.5 + amplitude * axes[(layer + index) % 3]);
        };
        texel.shCoefficients[layer] = Color(channel(0), channel(1), channel(2), channel(3));
    }

    const Vec3d bent(-0.6 + 0.2 * at.y, 0.1, -0.2 - 0.3 * at.z);
    texel.skyBentNormal = Color(ToByte(bent.x * 0.5 + 0.5), ToByte(bent.y * 0.5 + 0.5),
                                ToByte(bent.z * 0.5 + 0.5), 255);
    texel.directionalLightShadowing = ToByte(0.25 + 0.6 * at.y);
    return texel;
}

Vec3d PixelAt(const Array<uint8>& image, usize pixel) noexcept {
    const uint16* halves = reinterpret_cast<const uint16*>(image.Data()) + pixel * 4;
    return Vec3d(static_cast<double>(platform::PlatformMath::HalfToFloat(halves[0])),
                 static_cast<double>(platform::PlatformMath::HalfToFloat(halves[1])),
                 static_cast<double>(platform::PlatformMath::HalfToFloat(halves[2])));
}

// 화면 가장자리에서 센 화소 자리를 거리 1에서의 좌표로 바꾼다.
double ScreenToView(double pixel, int32 size) noexcept {
    return pixel * 2.0 / static_cast<double>(size) - 1.0;
}

// 정사각 cube 메시를 카메라 기준 [low, high]에 놓는다.
Mat4d BoxTransform(const Vec3d& low, const Vec3d& high, const Vec3d& origin) noexcept {
    return Mat4d::Scale((high - low) / MeshSide) * Mat4d::Translation(origin + (low + high) * 0.5);
}

// BoxTransform이 만든 변환의 배율이다.
Vec3d BoxScale(const Mat4d& transform) noexcept {
    return Vec3d(transform.GetScaledAxis(0).x, transform.GetScaledAxis(1).y,
                 transform.GetScaledAxis(2).z);
}

// 조도 ÷ π를 하늘 색으로 나눈 값이다(아래 반구만 빛난다).
double SkyLobe(const Vec3d& lookup) noexcept {
    return (1.0 - lookup.z) * 0.5;
}

double RelativeError(const Vec3d& value, const Vec3d& expected) noexcept {
    return math::Max(
        math::Abs(value.x / expected.x - 1.0),
        math::Max(math::Abs(value.y / expected.y - 1.0), math::Abs(value.z / expected.z - 1.0)));
}

// 표본 구의 색 오차다. 어두운 채널의 분모에 하한이 있다.
double SampleColorError(const Vec3d& value, const Vec3d& expected, double exposure) noexcept {
    const double least = SampleMinimumColor * exposure;
    const Vec3d difference = value - expected;
    return math::Max(math::Abs(difference.x) / math::Max(expected.x, least),
                     math::Max(math::Abs(difference.y) / math::Max(expected.y, least),
                               math::Abs(difference.z) / math::Max(expected.z, least)));
}

// 세 채널에서 value ÷ base가 expected와 다른 최댓값이다.
double RatioError(const Vec3d& value, const Vec3d& base, double expected) noexcept {
    return math::Max(
        math::Abs(value.x / base.x - expected),
        math::Max(math::Abs(value.y / base.y - expected), math::Abs(value.z / base.z - expected)));
}

bool IsForwardFog(Frame frame) noexcept {
    return frame == Frame::FogForward || frame == Frame::FogExposed;
}

// 안개 프레임에서 안개만 뺀 프레임이다. 안개 프레임이 아니면 그대로다.
Frame FogReference(Frame frame) noexcept {
    switch (frame) {
    case Frame::Fog:
    case Frame::FogForward:
    case Frame::FogExposed:
        return Frame::On;
    case Frame::FogSkyDynamic:
        return Frame::SkyDynamic;
    case Frame::FogSkyOccluded:
        return Frame::SkyHighQuality;
    case Frame::FogSunMasked:
        return Frame::SunMasked;
    case Frame::FogSunOtherChannel:
        return Frame::SunOtherChannel;
    case Frame::FogDisabled:
        return Frame::Disabled;
    default:
        return frame;
    }
}

bool IsFogFrame(Frame frame) noexcept {
    return FogReference(frame) != frame;
}

// 격자 열마다 거리 depth의 판까지 적분한 (내산란, 투과율)이다.
struct FogColumns {
    Vec4d values[FogGridCells];

    // 화소의 값이다. 적용 셰이더처럼 이웃 네 열을 선형으로 섞는다.
    Vec4d At(int32 x, int32 y) const noexcept {
        const double u = (static_cast<double>(x) + 0.5) / FogGridPixels - 0.5;
        const double v = (static_cast<double>(y) + 0.5) / FogGridPixels - 0.5;
        const double left = math::Floor(u);
        const double top = math::Floor(v);
        const auto column = [this](double gridX, double row) noexcept {
            const int32 cellX = math::Clamp(static_cast<int32>(gridX), 0, FogGridSide - 1);
            const int32 cellY = math::Clamp(static_cast<int32>(row), 0, FogGridSide - 1);
            return values[cellY * FogGridSide + cellX];
        };
        const Vec4d upper =
            column(left, top) + (column(left + 1.0, top) - column(left, top)) * (u - left);
        const Vec4d lower = column(left, top + 1.0) +
                            (column(left + 1.0, top + 1.0) - column(left, top + 1.0)) * (u - left);
        return upper + (lower - upper) * (v - top);
    }
};

FogColumns IntegrateFog(Frame frame, const render::VolumetricFogView& volume, double depth,
                        const VolumeLightmapView& baked, const Vec3d& origin,
                        bool readsMasks) noexcept {
    const render::RenderHeightFogDesc fog = VolumeLightmapSceneFog(frame, origin);
    const render::RenderLightDesc sun = VolumeLightmapSceneLight(Frame::SunMasked, origin);
    const bool hasSun = frame == Frame::FogSunMasked || frame == Frame::FogSunOtherChannel;
    FogColumns columns;
    for (int32 index = 0; index < FogGridCells; ++index) {
        const auto view = [](int32 cell) noexcept {
            return ScreenToView(static_cast<double>(cell) + 0.5, FogGridSide);
        };
        const Vec3d ray(1.0, view(index % FogGridSide), -view(index / FogGridSide));
        render::VolumetricFogColumnInputs inputs;
        inputs.cameraLocation = origin;
        inputs.cosToForward = 1.0 / ray.Length();
        inputs.rayDirection = ray * inputs.cosToForward;
        inputs.toLight = sun.direction;
        inputs.lightColor = hasSun ? sun.color : Vec3d();
        if (frame == Frame::FogSkyDynamic || frame == Frame::FogSkyOccluded) {
            // 등방이라 하늘 전체의 평균이다. 아래 반구만 빛난다.
            inputs.skyLighting = Vec3d(SkyColor.x * SkyLowerColor.x, SkyColor.y * SkyLowerColor.y,
                                       SkyColor.z * SkyLowerColor.z) *
                                 0.5;
        }

        render::VolumetricFogBakedCell cells[FogGridDepth];
        for (uint32 slice = 0; frame != Frame::FogDisabled && slice < FogGridDepth; ++slice) {
            const double cellDepth = render::VolumetricFogDepthFromZSlice(
                static_cast<double>(slice) + 0.5, volume.zParams);
            const Vec3d position = origin + ray * cellDepth;
            const VolumeLightmapSample sample = SampleVolumeLightmap(baked, position);
            render::VolumetricFogBakedCell& cell = cells[slice];
            cell.light = render::EvaluateVolumetricFogBakedLight(
                sample.shCoefficients, fog.volumetricFogScatteringDistribution, inputs.rayDirection,
                fog.volumetricFogStaticLightingScatteringIntensity);
            if (frame == Frame::FogSkyOccluded) {
                cell.skyVisibility = static_cast<double>(sample.skyBentNormal.Length());
            }

            if (frame == Frame::FogSunMasked && readsMasks && baked.bounds.Contains(position)) {
                cell.sunVisibility = static_cast<double>(sample.directionalLightShadowing);
            }
        }

        inputs.bakedCells = cells;
        columns.values[index] =
            render::EvaluateVolumetricFogColumnAtDepth(fog, volume, inputs, depth);
    }

    return columns;
}

bool IsSampleFrame(Frame frame) noexcept {
    return frame == Frame::PartSamples || frame == Frame::PartSamplesExposed ||
           frame == Frame::Samples;
}

// SH 계수 아홉이 법선 normal에 주는 조도다. 셰이더와 따로 쓴 식이다.
Vec3d IrradianceAt(const VolumeLightmapSample& sample, const Vec3d& normal,
                   uint32 coefficientCount) noexcept {
    constexpr double Pi = math::Pi<double>;
    constexpr double Band1 = 0.488603 * (2.0 * Pi / 3.0);
    constexpr double Band2 = 1.092548 * (Pi / 4.0);
    const double weights[] = {0.282095 * Pi,
                              -Band1 * normal.y,
                              Band1 * normal.z,
                              -Band1 * normal.x,
                              Band2 * normal.x * normal.y,
                              -Band2 * normal.y * normal.z,
                              0.315392 * (Pi / 4.0) * (3.0 * normal.z * normal.z - 1.0),
                              -Band2 * normal.x * normal.z,
                              Band2 * 0.5 * (normal.x * normal.x - normal.y * normal.y)};
    Vec3d irradiance;
    for (uint32 index = 0; index < coefficientCount; ++index) {
        const Vec3& value = sample.shCoefficients[index];
        irradiance = irradiance + Vec3d(static_cast<double>(value.x), static_cast<double>(value.y),
                                        static_cast<double>(value.z)) *
                                      weights[index];
    }

    return irradiance;
}

// 한 화소를 지나는 광선에서 가장 가까운 구를 찾는다. 카메라가 원점이고 +X를 본다.
struct SamplePixel {
    Vec3d ray;
    // 불투명 판의 깊이다.
    double opaqueDepth = 1.0e9;
    double depth = 1.0e9;
    Vec3d color;
    bool isPart = false;
    // 가장자리거나 다른 구와 거의 같은 거리라 보이는지 알 수 없는 구 가운데 가장 가까운 것이다.
    double uncertainDepth = 2.0e9;

    // 모두 넣은 뒤에, 보이는 것을 확실히 아는지다. 알 수 없는 구가 뒤에 있으면 상관없다.
    bool IsCertain() const noexcept {
        return uncertainDepth > depth + SampleDepthMargin;
    }

    void Add(const Vec3d& center, double cellCount, bool part, const VolumeLightmapView& baked,
             const Vec3d& origin, const render::VolumeLightmapSampleSettings& settings) noexcept {
        // 구의 깊이는 가운데를 지나는 사각형의 깊이다.
        if (center.x >= opaqueDepth || center.x > depth + SampleDepthMargin) {
            return;
        }

        const double distance = center.Length();
        const double worldSize = cellCount * ((VolumeHigh.x - VolumeLow.x) / Cells.x);
        const double onScreen = worldSize * static_cast<double>(settings.radiusScale) / distance;
        const double radius = math::Max(onScreen, static_cast<double>(settings.minScreenFraction) *
                                                      math::Sqrt(cellCount)) *
                              distance;
        const Vec3d direction = ray.NormalizedOr(Vec3d(1.0, 0.0, 0.0));
        const double along = Dot(center, direction);
        const double miss = (center - direction * along).Length();
        const Vec3d onQuad = ray * center.x - center;
        const double edge =
            math::Max(math::Abs(onQuad.y), math::Abs(onQuad.z)) / (radius * SampleQuadScale);
        const double reach = math::Max(miss / radius, edge);
        if (reach > SampleEdgeOutside) {
            return;
        }

        if (reach > SampleEdgeInside || math::Abs(center.x - depth) <= SampleDepthMargin) {
            uncertainDepth = math::Min(uncertainDepth, center.x);
            return;
        }

        const Vec3d hit = direction * (along - math::Sqrt(radius * radius - miss * miss));
        const Vec3d normal = (hit - center).NormalizedOr(Vec3d(-1.0, 0.0, 0.0));
        // 칸의 경계에 놓인 표본은 자기 벽돌의 칸에서 읽는다.
        constexpr double Inside = 1.0e-2;
        const VolumeLightmapSample sample =
            SampleVolumeLightmap(baked, origin + center + Vec3d(Inside, Inside, Inside));
        const double directional = math::Clamp(onScreen * 100.0 - 0.01, 0.0, 1.0);
        const Vec3d flat = IrradianceAt(sample, normal, 1);
        const Vec3d full = IrradianceAt(sample, normal, 9);
        color = (flat + (full - flat) * directional) * (SampleDiffuse / math::Pi<double>);
        depth = center.x;
        isPart = part;
    }
};

} // namespace material_scene_volume_lightmap_cpp

VolumeLightmapScenePixels VolumeLightmapScenePlatePixels(VolumeLightmapScenePlate plate) noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    const PlateShape& shape = Plates[static_cast<usize>(plate)];
    const IntVec2 margin(PlateMargin, PlateMargin);
    return VolumeLightmapScenePixels{shape.first + margin, shape.last - margin};
}

Vec3d VolumeLightmapScenePlatePoint(VolumeLightmapScenePlate plate, const IntVec2& pixel) noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    const double distance = Plates[static_cast<usize>(plate)].distance;
    const IntVec2 size = SpecifiedCaptureSceneSize;
    return Vec3d(distance, ScreenToView(static_cast<double>(pixel.x) + 0.5, size.x) * distance,
                 -ScreenToView(static_cast<double>(pixel.y) + 0.5, size.y) * distance);
}

// 셰이더의 VolumeLightmapDecode.rsh와 따로 쓴 식이다.
Vec3d VolumeLightmapSceneIrradiance(const VolumeLightmapSample& sample, uint32 bandCount) noexcept {
    // 법선 (−1, 0, 0)의 SH 기저 × cos 반구 전달(π, 2π/3, π/4)이다. 나머지 계수의 기저는 0이다.
    constexpr double Pi = math::Pi<double>;
    constexpr double Band0 = 0.282095 * Pi;
    constexpr double BandX = 0.488603 * (2.0 * Pi / 3.0);
    constexpr double BandZonal = -0.315392 * (Pi / 4.0);
    constexpr double BandDifference = 0.546274 * (Pi / 4.0);
    const auto coefficient = [&sample](uint32 index) noexcept {
        const Vec3& value = sample.shCoefficients[index];
        return Vec3d(static_cast<double>(value.x), static_cast<double>(value.y),
                     static_cast<double>(value.z));
    };
    Vec3d irradiance = coefficient(0) * Band0;
    if (bandCount > 1) {
        irradiance = irradiance + coefficient(3) * BandX;
    }

    if (bandCount > 2) {
        irradiance = irradiance + coefficient(6) * BandZonal + coefficient(8) * BandDifference;
    }

    return irradiance / Pi;
}

// UE GetSkyLighting의 식이다.
double VolumeLightmapSceneSkyRatio(const VolumeLightmapSample& sample,
                                   const VolumeLightmapSceneSkySh& sky,
                                   bool ignoresNormal) noexcept {
    // 하늘은 한 가지 색이라 채널마다 비가 같다.
    const auto irradiance = [&sky](const Vec3d& lookup) noexcept {
        return render::SkyShDiffuse(sky.packed, lookup).MaxAbsComponent();
    };
    const Vec3d normal(-1.0, 0.0, 0.0);
    const Vec3d stored(static_cast<double>(sample.skyBentNormal.x),
                       static_cast<double>(sample.skyBentNormal.y),
                       static_cast<double>(sample.skyBentNormal.z));
    const double visibility = stored.Length();
    const Vec3d bent = stored.NormalizedOr(normal);
    if (ignoresNormal) {
        return irradiance(bent) / irradiance(normal) * visibility;
    }

    const double weight = 1.0 - (1.0 - visibility) * (1.0 - visibility);
    const Vec3d lookup = bent + (normal - bent) * weight;
    const double geometry = math::Clamp(Dot(bent, normal), 0.0, 1.0);
    return irradiance(lookup) / irradiance(normal) * visibility *
           (geometry + (1.0 - geometry) * weight);
}

Vec3d VolumeLightmapSceneSkyIrradiance() noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    return Vec3d(SkyColor.x * SkyLowerColor.x, SkyColor.y * SkyLowerColor.y,
                 SkyColor.z * SkyLowerColor.z) *
           SkyLobe(Vec3d(-1.0, 0.0, 0.0));
}

double VolumeLightmapSceneSkyBrightness() noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    return SkyCoverage * ChannelAverage * (SkyLowerColor.x + SkyLowerColor.y + SkyLowerColor.z) *
           static_cast<double>(LinearColor(static_cast<float>(SkyColor.x),
                                           static_cast<float>(SkyColor.y),
                                           static_cast<float>(SkyColor.z), 1.0f)
                                   .Luminance());
}

VolumeLightmapSceneVolume::VolumeLightmapSceneVolume(Allocator& allocator) noexcept
    : indirection_(allocator), positions_(allocator), ambient_(allocator), colors_(allocator),
      shadowing_(allocator) {
}

bool VolumeLightmapSceneVolume::AppendBrick(const IntVec3& firstCell, int32 cellCount,
                                            uint32 brick) noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    const IntVec3 slot(static_cast<int32>(brick % AtlasColumns),
                       static_cast<int32>(brick / AtlasColumns), 0);
    for (int32 z = 0; z < cellCount; ++z) {
        for (int32 y = 0; y < cellCount; ++y) {
            for (int32 x = 0; x < cellCount; ++x) {
                uint8* const entry =
                    indirection_.Data() + CellIndex(firstCell + IntVec3(x, y, z)) * TexelBytes;
                entry[0] = static_cast<uint8>(slot.x);
                entry[1] = static_cast<uint8>(slot.y);
                entry[2] = static_cast<uint8>(slot.z);
                entry[3] = static_cast<uint8>(cellCount);
            }
        }
    }

    const usize layerTexels = shadowing_.Size();
    for (int32 z = 0; z < PaddedSize; ++z) {
        for (int32 y = 0; y < PaddedSize; ++y) {
            for (int32 x = 0; x < PaddedSize; ++x) {
                const auto ratio = [cellCount](int32 cell, int32 texel, int32 cells) noexcept {
                    return (static_cast<double>(cell) +
                            static_cast<double>(texel * cellCount) / BrickSize) /
                           static_cast<double>(cells);
                };
                const VolumeLightmapTexel texel =
                    TexelAt(Vec3d(ratio(firstCell.x, x, Cells.x), ratio(firstCell.y, y, Cells.y),
                                  ratio(firstCell.z, z, Cells.z)),
                            isPart_);
                const IntVec3 at = slot * PaddedSize + IntVec3(x, y, z);
                const usize index = static_cast<usize>((at.z * atlas_.y + at.y) * atlas_.x + at.x);
                for (uint32 byte = 0; byte < TexelBytes; ++byte) {
                    ambient_[index * TexelBytes + byte] =
                        static_cast<uint8>(texel.ambient.bits >> (byte * 8));
                }

                for (uint32 layer = 0; layer < ColorLayerCount; ++layer) {
                    const Color& color =
                        layer < ShLayerCount ? texel.shCoefficients[layer] : texel.skyBentNormal;
                    uint8* const bytes =
                        colors_.Data() + (layerTexels * layer + index) * TexelBytes;
                    bytes[0] = color.r;
                    bytes[1] = color.g;
                    bytes[2] = color.b;
                    bytes[3] = color.a;
                }

                shadowing_[index] = texel.directionalLightShadowing;
            }
        }
    }

    return true;
}

bool VolumeLightmapSceneVolume::Build(const Vec3d& origin, bool isPart) noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    origin_ = origin;
    isPart_ = isPart;
    const int32 cellCount = isPart ? 1 : BaseBrickCells;
    const IntVec3 first = isPart ? PartFirstCell : IntVec3(0, 0, 0);
    const IntVec3 bricks = isPart ? PartCells : Cells / BaseBrickCells;
    const uint32 brickCount = static_cast<uint32>(bricks.x * bricks.y * bricks.z);
    const uint32 rows = (brickCount + AtlasColumns - 1) / AtlasColumns;
    atlas_ = IntVec3(static_cast<int32>(AtlasColumns), static_cast<int32>(rows), 1) * PaddedSize;
    const usize texels = static_cast<usize>(atlas_.x) * static_cast<usize>(atlas_.y * atlas_.z);
    positions_.Clear();
    if (!indirection_.TryResize(static_cast<usize>(Cells.x * Cells.y * Cells.z) * TexelBytes) ||
        !ambient_.TryResize(texels * TexelBytes) ||
        !colors_.TryResize(texels * TexelBytes * ColorLayerCount) ||
        !shadowing_.TryResize(texels) || !positions_.TryReserve(brickCount)) {
        return false;
    }

    uint32 brick = 0;
    for (int32 z = 0; z < bricks.z; ++z) {
        for (int32 y = 0; y < bricks.y; ++y) {
            for (int32 x = 0; x < bricks.x; ++x) {
                const IntVec3 cell = first + IntVec3(x, y, z) * cellCount;
                if (!AppendBrick(cell, cellCount, brick++) ||
                    (isPart && !positions_.TryPushBack(cell))) {
                    return false;
                }
            }
        }
    }

    return true;
}

render::RenderVolumeLightmapDesc VolumeLightmapSceneVolume::Desc() noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    render::RenderVolumeLightmapDesc desc;
    desc.bounds = Box<double>{origin_ + VolumeLow, origin_ + VolumeHigh};
    desc.indirectionDimensions = Cells;
    if (isPart_) {
        desc.subLevelBrickPositions = positions_.View();
    } else {
        desc.indirection = indirection_.View();
    }

    desc.brickSize = BrickSize;
    desc.brickDataDimensions = atlas_;
    desc.ambientVector = {graphics::PixelFormat::RG11B10Ufloat, ambient_.View()};
    const usize layerBytes = shadowing_.Size() * TexelBytes;
    for (uint32 layer = 0; layer < ShLayerCount; ++layer) {
        desc.shCoefficients[layer] = {graphics::PixelFormat::RGBA8Unorm,
                                      colors_.View().Slice(layer * layerBytes, layerBytes)};
    }

    desc.skyBentNormal = {graphics::PixelFormat::RGBA8Unorm,
                          colors_.View().Slice(ShLayerCount * layerBytes, layerBytes)};
    desc.directionalLightShadowing = {graphics::PixelFormat::R8Unorm, shadowing_.View()};
    desc.status = &status_;
    return desc;
}

VolumeLightmapView VolumeLightmapSceneVolume::View() const noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    VolumeLightmapView view;
    view.bounds = Box<double>{origin_ + VolumeLow, origin_ + VolumeHigh};
    view.indirectionDimensions = Cells;
    view.indirection = indirection_.View();
    view.brickSize = BrickSize;
    view.brickDataDimensions = atlas_;
    view.ambientVector = {graphics::PixelFormat::RG11B10Ufloat, ambient_.View()};
    const usize layerBytes = shadowing_.Size() * TexelBytes;
    for (uint32 layer = 0; layer < ShLayerCount; ++layer) {
        view.shCoefficients[layer] = {graphics::PixelFormat::RGBA8Unorm,
                                      colors_.View().Slice(layer * layerBytes, layerBytes)};
    }

    view.skyBentNormal = {graphics::PixelFormat::RGBA8Unorm,
                          colors_.View().Slice(ShLayerCount * layerBytes, layerBytes)};
    view.directionalLightShadowing = {graphics::PixelFormat::R8Unorm, shadowing_.View()};
    return view;
}

bool VolumeLightmapSceneVolume::Covers(const Vec3d& position) const noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    const Vec3d offset = position - origin_ - VolumeLow;
    const Vec3d size = VolumeHigh - VolumeLow;
    const IntVec3 cell(static_cast<int32>(offset.x / size.x * Cells.x),
                       static_cast<int32>(offset.y / size.y * Cells.y),
                       static_cast<int32>(offset.z / size.z * Cells.z));
    return indirection_[CellIndex(cell) * TexelBytes + 3] != 0;
}

render::ViewDesc MakeVolumeLightmapSceneView(render::RenderPath path,
                                             VolumeLightmapSceneFrame frame,
                                             const Vec3d& origin) noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    render::ViewDesc desc = MakeSpecifiedCaptureView(path);
    desc.cameraLocation = origin;
    // 반사를 섞지 않아야 확산만 견줄 수 있다(섞기는 장면 LM이 본다).
    desc.reflectionMixingSettings.enabled = false;
    desc.preExposure = frame == Frame::FogExposed           ? FogExposure
                       : frame == Frame::PartSamplesExposed ? SampleExposure
                                                            : 1.0f;
    desc.showVolumeLightmapSamples = IsSampleFrame(frame);
    return desc;
}

render::VolumeLightmapSampleSettings
VolumeLightmapSceneSampleSettings(render::RenderPath path) noexcept {
    render::VolumeLightmapSampleSettings settings;
    const bool isDeferred = path == render::RenderPath::Deferred;
    settings.radiusScale = isDeferred ? 0.02f : 0.1f;
    settings.minScreenFraction = isDeferred ? 0.03f : 0.001f;
    return settings;
}

render::VolumetricFogSettings VolumeLightmapSceneFogSettings() noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    render::VolumetricFogSettings settings;
    settings.gridPixelSize = FogGridPixels;
    settings.gridSizeZ = FogGridDepth;
    settings.temporalReprojection = false;
    settings.jitter = false;
    settings.conservativeDepth = false;
    // 음수면 표본을 장면 깊이 앞으로 당기지 않는다.
    settings.gridCenterOffsetFromDepth = -1.0f;
    return settings;
}

render::RenderHeightFogDesc VolumeLightmapSceneFog(VolumeLightmapSceneFrame frame,
                                                   const Vec3d& origin) noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    render::RenderHeightFogDesc fog;
    fog.present = IsFogFrame(frame);
    fog.density[0] = FogDensity;
    // 카메라가 안개 높이보다 655.36 m 넘게 위에 있으면 해석 안개가 그 차이만큼 광선을 늘려
    // 불투명해진다(HeightFog.rsh, UE와 같다).
    fog.height[0] = origin.z;
    fog.volumetricFog = true;
    fog.volumetricFogDistance = FogDistance;
    fog.volumetricFogScatteringDistribution = IsForwardFog(frame) ? FogForwardDistribution : 0.0f;
    // 하늘과 capture에 안개가 들어가면 견줄 하늘빛이 바뀐다.
    fog.visibleInReflectionCaptures = false;
    fog.visibleInRealTimeSkyCaptures = false;
    return fog;
}

Mat4d VolumeLightmapScenePlateTransform(VolumeLightmapScenePlate plate,
                                        const Vec3d& origin) noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    const PlateShape& shape = Plates[static_cast<usize>(plate)];
    const auto toWorld = [&shape](int32 pixel, int32 size) noexcept {
        return ScreenToView(static_cast<double>(pixel), size) * shape.distance;
    };
    const IntVec2 size = SpecifiedCaptureSceneSize;
    // 화면의 아래쪽이 −Z다.
    const Vec3d low(shape.distance, toWorld(shape.first.x, size.x), -toWorld(shape.last.y, size.y));
    const Vec3d high(shape.distance + PlateThickness, toWorld(shape.last.x, size.x),
                     -toWorld(shape.first.y, size.y));
    return BoxTransform(low, high, origin);
}

render::RenderInstanceDesc VolumeLightmapSceneParticleObject(const Vec3d& origin) noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    const Mat4d plate =
        VolumeLightmapScenePlateTransform(VolumeLightmapScenePlate::Unmarked, origin);
    render::RenderInstanceDesc desc;
    desc.kind = render::RenderInstanceKind::Particles;
    desc.localToWorld = Mat4d::Translation(plate.GetTranslation());
    desc.actorWorldPosition = plate.GetTranslation();
    desc.localBounds.extent = BoxScale(plate) * (MeshSide / 2);
    desc.localBounds.sphereRadius = desc.localBounds.extent.Length();
    desc.flags = render::RenderInstanceVisible;
    return desc;
}

bool BuildVolumeLightmapSceneParticle(render::RenderInstanceId object,
                                      render::RenderMaterialId material, render::RenderMeshId mesh,
                                      const Vec3d& origin, ParticleSceneFrame& frame) noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    const Mat4d plate =
        VolumeLightmapScenePlateTransform(VolumeLightmapScenePlate::Unmarked, origin);
    const Vec3 scale = particle_scene::ToFloat(BoxScale(plate));
    const float values[] = {0.0f, 0.0f, 0.0f, scale.x, scale.y, scale.z};
    MeshSceneBatch* const data = frame.AddMesh();
    if (data == nullptr || !frame.values.TryAppend(Span<const float>(values, 6))) {
        return false;
    }

    data->sections[0][0].material = material;
    data->lods[0].mesh = mesh;
    data->lods[0].sections = Span<const render::RenderMeshParticleSection>(data->sections[0], 1);
    data->mesh.lods = Span<const render::RenderMeshParticleLod>(data->lods, 1);
    data->mesh.attributes.Bind(render::RenderMeshParticleAttribute::Position, 0);
    data->mesh.attributes.Bind(render::RenderMeshParticleAttribute::Scale, 3);
    data->mesh.settings.worldOrigin = plate.GetTranslation();
    render::RenderParticleBatch batch;
    batch.object = object;
    batch.castShadow = false;
    batch.count = 1;
    batch.floatStride = 1;
    batch.shape = render::RenderParticleShape::Mesh;
    batch.mesh = &data->mesh;
    return frame.batches.TryPushBack(batch).IsOk();
}

Mat4d VolumeLightmapSceneBlocker(const Vec3d& origin) noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    const Vec3d center = SpotPosition + (SpotTarget - SpotPosition) * BlockerFraction;
    const Vec3d half(BlockerSide * 0.5, BlockerSide * 0.5, BlockerSide * 0.5);
    return BoxTransform(center - half, center + half, origin);
}

Mat4d VolumeLightmapSceneSunBlocker(const Vec3d& origin) noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    const Vec3d plate =
        VolumeLightmapScenePlateTransform(VolumeLightmapScenePlate::Unmarked, Vec3d())
            .GetTranslation();
    const Vec3d center = plate + ToSun * SunBlockerDistance;
    const Vec3d half(SunBlockerSide * 0.5, SunBlockerSide * 0.5, SunBlockerSide * 0.5);
    return BoxTransform(center - half, center + half, origin);
}

Mat4d VolumeLightmapSceneOutsidePlate(const Vec3d& origin) noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    const PlateShape& shape = Plates[static_cast<usize>(VolumeLightmapScenePlate::Unmarked)];
    const auto toWorld = [](int32 pixel, int32 size) noexcept {
        return ScreenToView(static_cast<double>(pixel), size) * OutsideDistance;
    };
    const IntVec2 size = SpecifiedCaptureSceneSize;
    return BoxTransform(
        Vec3d(OutsideDistance, toWorld(shape.first.x, size.x), -toWorld(shape.last.y, size.y)),
        Vec3d(OutsideDistance + PlateThickness, toWorld(shape.last.x, size.x),
              -toWorld(shape.first.y, size.y)),
        origin);
}

render::ShadowSettings VolumeLightmapSceneShadowSettings(VolumeLightmapSceneFrame frame,
                                                         render::ShadowSettings settings) noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    // 판의 자기 그림자는 없앤다.
    settings.minResolution = AboveEveryObject;
    settings.fadeResolution = AboveEveryObject;
    settings.objectPreshadowMinResolution = frame == Frame::PreshadowGone ? AboveEveryObject : 1;
    // 판의 해상도를 정하는 배율이다. 제품의 기본값과 무관하게 둔다.
    settings.objectPreshadowResolutionFactor = 0.5f;
    settings.objectPreshadowFadeResolution = frame == Frame::PreshadowGone ? AboveEveryObject
                                             : frame == Frame::PreshadowFaded
                                                 ? FadedPreshadowResolution
                                                 : 2;
    return settings;
}

render::RenderLightDesc VolumeLightmapSceneLight(VolumeLightmapSceneFrame frame,
                                                 const Vec3d& origin) noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    render::RenderLightDesc desc;
    desc.kind = render::RenderLightKind::Directional;
    desc.direction = ToSun;
    desc.tangent = Vec3d(0.0, 1.0, 0.0);
    desc.color = SunColor;
    desc.castVolumetricShadow = true;
    const auto makeStationary = [&desc](int32 channel) noexcept {
        desc.mobility = render::RenderLightMobility::Stationary;
        desc.castShadows = true;
        desc.castStaticShadows = true;
        desc.precomputedValid = true;
        desc.shadowMapChannel = channel;
        // CSM 안에서는 동적 그림자를 쓴다. 구운 값을 보려면 거리가 0이어야 한다.
        desc.dynamicShadowDistance = 0.0;
    };
    switch (FogReference(frame)) {
    case Frame::SunFull:
        break;
    case Frame::SunMasked:
    case Frame::UnmarkedOnly:
    case Frame::MeshParticle:
    case Frame::PreshadowFull:
    case Frame::PreshadowFaded:
    case Frame::PreshadowGone:
    case Frame::OutsideVolume:
        makeStationary(0);
        break;
    case Frame::SunOtherChannel:
        makeStationary(1);
        break;
    case Frame::SpotFull:
    case Frame::SpotBlocked:
        desc.kind = render::RenderLightKind::Spot;
        desc.position = origin + SpotPosition;
        // direction은 광원 쪽이다.
        desc.direction = (SpotPosition - SpotTarget).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
        desc.tangent =
            Cross(desc.direction, Vec3d(0.0, 0.0, 1.0)).NormalizedOr(Vec3d(1.0, 0.0, 0.0));
        desc.color = Vec3d(SpotIntensity, SpotIntensity, SpotIntensity);
        desc.attenuationRadius = SpotRadius;
        desc.cosOuterCone = SpotCosOuterCone;
        desc.invCosConeDifference = SpotInvCosConeDifference;
        if (frame == Frame::SpotBlocked) {
            makeStationary(0);
        }

        break;
    default:
        desc.directLightingBaked = true;
        break;
    }

    return desc;
}

render::RenderSkyLightDesc VolumeLightmapSceneSky(VolumeLightmapSceneFrame frame) noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    render::RenderSkyLightDesc desc;
    desc.present = true;
    desc.color = SkyColor;
    desc.lowerHemisphereIsBlack = true;
    desc.lowerHemisphereColor = SkyLowerColor;
    desc.lowerHemisphereCoverage = 1.0;
    desc.cubemapResolution = SkyResolution;
    switch (FogReference(frame)) {
    case Frame::SkyBaked:
        desc.diffuse = render::RenderSkyLightDiffuse::Baked;
        break;
    case Frame::SkyDynamic:
        desc.diffuse = render::RenderSkyLightDiffuse::Dynamic;
        break;
    case Frame::SkyLowQuality:
        desc.diffuse = render::RenderSkyLightDiffuse::BakedInLightmap;
        break;
    case Frame::SkyHighQuality:
        desc.diffuse = render::RenderSkyLightDiffuse::OccludedInLightmap;
        break;
    default:
        desc.present = false;
        break;
    }

    return desc;
}

void CheckVolumeLightmapScene(const Array<Array<uint8>>& frames,
                              const VolumeLightmapSceneVolume& base,
                              const VolumeLightmapSceneVolume& part,
                              const VolumeLightmapSceneSkySh& sky,
                              const VolumeLightmapScenePreshadows& preshadows, const Vec3d& origin,
                              SurfaceStorage storage, bool readsMasks, DecalCheck check) noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    const auto at = [&frames](Frame frame, usize pixel) noexcept {
        return PixelAt(frames[static_cast<usize>(frame)], pixel);
    };
    const Vec3d emissive(Emissive, Emissive, Emissive);
    const Vec3d diffuse = BaseColor * (1.0 - Metallic);
    const StoredDiffuse storedDiffuse(BaseColor, Metallic, storage);
    const Vec3d skyIrradiance = VolumeLightmapSceneSkyIrradiance();
    const Vec3d skyDiffuse(skyIrradiance.x * diffuse.x, skyIrradiance.y * diffuse.y,
                           skyIrradiance.z * diffuse.z);
    const VolumeLightmapView baseView = base.View();
    const VolumeLightmapView partView = part.View();
    double dark = 0.0;
    double irradiance = 0.0;
    double partIrradiance = 0.0;
    double partOff = 0.0;
    double lightmapKept = 0.0;
    double lightmapSky = 0.0;
    double skyDynamic = 0.0;
    double skyLow = 0.0;
    double skyHigh = 0.0;
    double skyReference = 0.0;
    double unmarkedSun = 0.0;
    double markedSun = 0.0;
    double otherChannel = 0.0;
    double unmarkedOnly = 0.0;
    double meshParticle = 0.0;
    double preshadow = 0.0;
    double outside = 0.0;
    double blocked = 0.0;
    double weakestSpot = 1.0e9;
    uint32 covered = 0;
    uint32 uncovered = 0;
    for (uint32 index = 0; index < VolumeLightmapScenePlateCount; ++index) {
        const PlateShape& shape = Plates[index];
        const Plate plate = static_cast<Plate>(index);
        for (int32 y = shape.first.y + PlateMargin; y < shape.last.y - PlateMargin; ++y) {
            for (int32 x = shape.first.x + PlateMargin; x < shape.last.x - PlateMargin; ++x) {
                const usize pixel =
                    static_cast<usize>(y) * static_cast<usize>(SpecifiedCaptureSceneSize.x) +
                    static_cast<usize>(x);
                const Vec3d off = at(Frame::Off, pixel);
                const Vec3d on = at(Frame::On, pixel);
                const Vec3d skyBase = at(Frame::SkyBaked, pixel);
                if (plate == Plate::Lightmapped) {
                    // 라이트맵이 있는 물체는 볼륨을 읽지 않는다.
                    lightmapKept = math::Max(
                        lightmapKept, math::Max(RelativeError(on, off),
                                                RelativeError(at(Frame::PartOn, pixel), off)));
                    lightmapSky = math::Max(
                        lightmapSky, RelativeError(at(Frame::SkyLowQuality, pixel), skyBase));
                    continue;
                }

                const Vec3d position = origin + VolumeLightmapScenePlatePoint(plate, IntVec2(x, y));
                const auto expected = [&](const VolumeLightmapSample& sample) noexcept {
                    const Vec3d value = VolumeLightmapSceneIrradiance(sample, ShBandCount);
                    return Vec3d(value.x * diffuse.x, value.y * diffuse.y, value.z * diffuse.z);
                };
                const VolumeLightmapSample sample = SampleVolumeLightmap(baseView, position);
                const bool isCovered = part.Covers(position);
                covered += isCovered ? 1u : 0u;
                uncovered += isCovered ? 0u : 1u;
                dark = math::Max(dark, (off - emissive).MaxAbsComponent());
                irradiance = math::Max(irradiance, RelativeError(on - emissive, expected(sample)));
                partIrradiance = math::Max(
                    partIrradiance,
                    RelativeError(
                        at(Frame::PartOn, pixel) - emissive,
                        expected(isCovered ? SampleVolumeLightmap(partView, position) : sample)));
                partOff = math::Max(partOff, RelativeError(at(Frame::PartOff, pixel), on));
                // 하늘 프레임은 SkyBaked를 뺀 차이라 볼륨 확산과 하늘 반사가 빠진다.
                // 볼륨을 읽는 물체의 하늘빛은 base pass가 저장하기 전의 확산색으로 더한다.
                const Vec3d stored = at(Frame::SkyDynamic, pixel) - skyBase;
                const Vec3d dynamic = storedDiffuse.Restore(stored, skyDiffuse);
                const double skyRatio = VolumeLightmapSceneSkyRatio(sample, sky, false);
                skyDynamic = math::Max(skyDynamic, RelativeError(dynamic, skyDiffuse));
                const Vec3d lowQuality = at(Frame::SkyLowQuality, pixel) - skyBase;
                const Vec3d highQuality = at(Frame::SkyHighQuality, pixel) - skyBase;
                skyLow = math::Max(skyLow, RatioError(lowQuality, dynamic, skyRatio));
                skyHigh = math::Max(skyHigh, RatioError(highQuality, dynamic, skyRatio));
                skyReference = math::Max(skyReference,
                                         math::Max(RatioError(lowQuality, skyDiffuse, skyRatio),
                                                   RatioError(highQuality, skyDiffuse, skyRatio)));
                const Vec3d sun = at(Frame::SunFull, pixel) - on;
                const double masked =
                    readsMasks ? static_cast<double>(sample.directionalLightShadowing) : 1.0;
                double& sunError = plate == Plate::SingleSample ? markedSun : unmarkedSun;
                sunError =
                    math::Max(sunError, RatioError(at(Frame::SunMasked, pixel) - on, sun, masked));
                otherChannel = math::Max(
                    otherChannel, RatioError(at(Frame::SunOtherChannel, pixel) - on, sun, 1.0));
                if (plate == Plate::Unmarked) {
                    unmarkedOnly =
                        math::Max(unmarkedOnly, RelativeError(at(Frame::UnmarkedOnly, pixel),
                                                              at(Frame::SunMasked, pixel)));
                    meshParticle =
                        math::Max(meshParticle, RelativeError(at(Frame::MeshParticle, pixel),
                                                              at(Frame::UnmarkedOnly, pixel)));
                    dark =
                        math::Max(dark, (at(Frame::Disabled, pixel) - emissive).MaxAbsComponent());
                    // 상자가 태양을 모두 가리므로 preshadow의 값은 0이다. 구운 mask를 읽지 않는
                    // view에는 CSM도 preshadow도 없어 견주지 않는다.
                    if (readsMasks) {
                        const struct {
                            Frame frame;
                            double fade;
                        } cases[] = {{Frame::PreshadowFull, preshadows.full},
                                     {Frame::PreshadowFaded, preshadows.faded},
                                     {Frame::PreshadowGone, preshadows.gone}};
                        for (const auto& test : cases) {
                            preshadow =
                                math::Max(preshadow, RatioError(at(test.frame, pixel) - on, sun,
                                                                masked * (1.0 - test.fade)));
                        }

                        const Vec3d beyond = position * (OutsideDistance / shape.distance) +
                                             origin * (1.0 - OutsideDistance / shape.distance);
                        const Vec3d baked = expected(SampleVolumeLightmap(baseView, beyond));
                        outside = math::Max(
                            outside, RatioError(at(Frame::OutsideVolume, pixel) - emissive - baked,
                                                sun, 1.0));
                    }
                } else {
                    const Vec3d spot = at(Frame::SpotFull, pixel) - on;
                    weakestSpot =
                        math::Min(weakestSpot, math::Min(spot.x, math::Min(spot.y, spot.z)));
                    blocked = math::Max(blocked,
                                        RatioError(at(Frame::SpotBlocked, pixel) - on, spot, 0.0));
                }
            }
        }
    }

    printf("    scene VL irradiance error %.5f, with a part %.5f (%u of %u pixels), part removed "
           "%.5f, dark %.5f, lightmap %.5f\n",
           irradiance, partIrradiance, covered, covered + uncovered, partOff, dark, lightmapKept);
    printf("    scene VL sky: dynamic %.5f, low quality %.5f, high quality %.5f, reference %.5f, "
           "lightmap %.5f\n",
           skyDynamic, skyLow, skyHigh, skyReference, lightmapSky);
    printf("    scene VL preshadow: fades %.3f, %.3f, %.3f, error %.5f; outside the volume %.5f\n",
           preshadows.full, preshadows.faded, preshadows.gone, preshadow, outside);
    printf("    scene VL sun: single sample %.5f, unmarked %.5f, other channel %.5f, unmarked only "
           "%.5f, mesh particle %.5f; spot at least %.4f, blocked %.5f\n",
           markedSun, unmarkedSun, otherChannel, unmarkedOnly, meshParticle, weakestSpot, blocked);
    check(irradiance <= IrradianceTolerance,
          "scene VL volume lightmap diffuse matches the CPU sample at every pixel");
    check(covered > 0 && uncovered > 0 && partIrradiance <= IrradianceTolerance,
          "scene VL part bricks replace the base where they cover it");
    check(partOff <= KeptTolerance, "scene VL returns to the base when the part is turned off");
    check(dark <= DarkTolerance,
          "scene VL adds nothing while the volume lightmap is uploaded but not used");
    check(lightmapKept <= KeptTolerance,
          "scene VL objects with a lightmap do not read the volume lightmap");
    check(skyDynamic <= SkyTolerance,
          "scene VL dynamic sky light matches the lower hemisphere irradiance");
    check(math::Max(skyLow, skyHigh) <= SkyRatioTolerance,
          "scene VL stationary sky light is multiplied by the occlusion of the volume lightmap");
    check(skyReference <= SkyTolerance,
          "scene VL stationary sky light matches the CPU irradiance and occlusion");
    check(lightmapSky <= KeptTolerance,
          "scene VL low quality lightmaps keep the sky light they were baked with");
    check(markedSun <= ShadowTolerance,
          "scene VL marked objects read the sun shadow from the volume lightmap");
    check(unmarkedSun <= ShadowTolerance,
          "scene VL unmarked objects without a preshadow read the sun shadow from the volume "
          "lightmap");
    check(!readsMasks || (preshadows.full == 1.0 && preshadows.gone == 0.0 &&
                          preshadows.faded >= MinimumFade && preshadows.faded <= MaximumFade),
          "scene VL draws a full, a faded and no preshadow");
    check(preshadow <= ShadowTolerance,
          "scene VL the volume lightmap fills the faded share of a preshadow");
    check(outside <= OutsideTolerance,
          "scene VL objects outside the volume lightmap are lit by the whole stationary sun");
    check(otherChannel <= ShadowTolerance,
          "scene VL suns outside channel 0 do not use the volume shadow");
    check(unmarkedOnly <= KeptTolerance,
          "scene VL views with only unmarked objects draw the same image");
    check(meshParticle <= KeptTolerance,
          "scene VL mesh particles read the volume lightmap like the ordinary mesh");
    check(weakestSpot >= MinimumSpot && blocked <= BlockedTolerance,
          "scene VL static objects block stationary local lights from marked objects");
}

void CheckVolumeLightmapSceneSamples(const Array<Array<uint8>>& frames,
                                     const VolumeLightmapSceneVolume& base,
                                     const VolumeLightmapSceneVolume& part, const Vec3d& origin,
                                     render::RenderPath path, DecalCheck check) noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    const render::VolumeLightmapSampleSettings settings = VolumeLightmapSceneSampleSettings(path);
    const VolumeLightmapView baseView = base.View();
    const VolumeLightmapView partView = part.View();
    const Vec3d cellSize((VolumeHigh.x - VolumeLow.x) / Cells.x,
                         (VolumeHigh.y - VolumeLow.y) / Cells.y,
                         (VolumeHigh.z - VolumeLow.z) / Cells.z);
    const auto isPartCell = [](const IntVec3& cell) noexcept {
        const IntVec3 local = cell - PartFirstCell;
        return local.x >= 0 && local.y >= 0 && local.z >= 0 && local.x < PartCells.x &&
               local.y < PartCells.y && local.z < PartCells.z;
    };
    // 한 화소에 닿는 구를 모두 넣는다. 조각이 덮은 칸에는 조각의 표본만 있다.
    const auto trace = [&](SamplePixel& pixel, bool usesPart) noexcept {
        // 바탕의 표본은 한 칸에 둘, 조각의 표본은 넷이다.
        for (int32 z = 0; z < Cells.z * BrickSize; ++z) {
            for (int32 y = 0; y < Cells.y * BrickSize; ++y) {
                for (int32 x = 0; x < Cells.x * BrickSize; ++x) {
                    const IntVec3 cell(x / BrickSize, y / BrickSize, z / BrickSize);
                    const bool isPart = usesPart && isPartCell(cell);
                    if (!isPart && (x % BaseBrickCells != 0 || y % BaseBrickCells != 0 ||
                                    z % BaseBrickCells != 0)) {
                        continue;
                    }

                    const Vec3d center =
                        VolumeLow + Vec3d(x * cellSize.x, y * cellSize.y, z * cellSize.z) /
                                        static_cast<double>(BrickSize);
                    pixel.Add(center, isPart ? 1.0 : static_cast<double>(BaseBrickCells), isPart,
                              isPart ? partView : baseView, origin, settings);
                }
            }
        }
    };

    struct SampleFrame {
        Frame frame;
        Frame reference;
        double exposure;
    };

    constexpr SampleFrame SampleFrames[] = {
        {Frame::PartSamples, Frame::PartOn, 1.0},
        {Frame::PartSamplesExposed, Frame::PartOn, static_cast<double>(SampleExposure)},
        {Frame::Samples, Frame::On, 1.0}};
    for (const SampleFrame& entry : SampleFrames) {
        double colorError = 0.0;
        double keptError = 0.0;
        uint32 baseSpheres = 0;
        uint32 partSpheres = 0;
        uint32 kept = 0;
        uint32 onPlates = 0;
        for (int32 y = 0; y < SpecifiedCaptureSceneSize.y; ++y) {
            for (int32 x = 0; x < SpecifiedCaptureSceneSize.x; ++x) {
                SamplePixel pixel;
                pixel.ray = Vec3d(
                    1.0, ScreenToView(static_cast<double>(x) + 0.5, SpecifiedCaptureSceneSize.x),
                    -ScreenToView(static_cast<double>(y) + 0.5, SpecifiedCaptureSceneSize.y));
                for (const PlateShape& plate : Plates) {
                    if (x >= plate.first.x && x < plate.last.x && y >= plate.first.y &&
                        y < plate.last.y) {
                        pixel.opaqueDepth = plate.distance;
                    }
                }

                trace(pixel, entry.frame != Frame::Samples);
                if (!pixel.IsCertain()) {
                    continue;
                }

                const usize index =
                    static_cast<usize>(y) * static_cast<usize>(SpecifiedCaptureSceneSize.x) +
                    static_cast<usize>(x);
                const Vec3d value = PixelAt(frames[static_cast<usize>(entry.frame)], index);
                if (pixel.depth < pixel.opaqueDepth) {
                    baseSpheres += pixel.isPart ? 0u : 1u;
                    partSpheres += pixel.isPart ? 1u : 0u;
                    onPlates += pixel.opaqueDepth < 1.0e9 ? 1u : 0u;
                    colorError =
                        math::Max(colorError, SampleColorError(value, pixel.color * entry.exposure,
                                                               entry.exposure));
                } else {
                    ++kept;
                    const Vec3d plain = PixelAt(frames[static_cast<usize>(entry.reference)], index);
                    keptError =
                        math::Max(keptError, (value - plain * entry.exposure).MaxAbsComponent());
                }
            }
        }

        printf("    scene VL samples: base %u, part %u pixels (%u in front of a plate), color "
               "%.5f; %u other pixels, %.5f\n",
               baseSpheres, partSpheres, onPlates, colorError, kept, keptError);
        check(baseSpheres > 100 && onPlates > 20 && kept > 200 &&
                  (partSpheres > 20) == (entry.frame != Frame::Samples),
              "scene VL covers base and part samples and pixels without a sample");
        check(colorError <= SampleTolerance,
              "scene VL sample spheres show the baked irradiance of their sample");
        check(keptError <= SampleKeptTolerance,
              "scene VL draws no other sample sphere and hides those behind the plates");
    }
}

void CheckVolumeLightmapSceneFog(const Array<Array<uint8>>& frames,
                                 const VolumeLightmapSceneVolume& base,
                                 const render::VolumetricFogView& volume, const Vec3d& origin,
                                 bool readsMasks, DecalCheck check) noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    check(volume.enabled && volume.grid.x == FogGridSide && volume.grid.y == FogGridSide &&
              volume.grid.z == static_cast<int32>(FogGridDepth),
          "scene VL builds the volumetric fog grid");
    if (!volume.enabled) {
        return;
    }

    constexpr Frame FogFrames[] = {
        Frame::Fog,          Frame::FogForward,         Frame::FogSkyDynamic, Frame::FogSkyOccluded,
        Frame::FogSunMasked, Frame::FogSunOtherChannel, Frame::FogDisabled};
    constexpr usize FogFrameCount = sizeof(FogFrames) / sizeof(FogFrames[0]);
    const auto at = [&frames](Frame frame, usize pixel) noexcept {
        return PixelAt(frames[static_cast<usize>(frame)], pixel);
    };
    const VolumeLightmapView baked = base.View();
    double errors[FogFrameCount] = {};
    double exposed = 0.0;
    double weakestShare = 1.0;
    double forwardDifference = 0.0;
    double skyDifference = 0.0;
    double sunDifference = 0.0;
    for (uint32 plate = 0; plate < VolumeLightmapScenePlateCount; ++plate) {
        const PlateShape& shape = Plates[plate];
        for (usize index = 0; index < FogFrameCount; ++index) {
            const Frame frame = FogFrames[index];
            // 바탕을 끌 때는 표지 없는 판만 남아 있다.
            if (frame == Frame::FogDisabled && static_cast<Plate>(plate) != Plate::Unmarked) {
                continue;
            }

            const FogColumns columns =
                IntegrateFog(frame, volume, shape.distance, baked, origin, readsMasks);
            for (int32 y = shape.first.y + PlateMargin; y < shape.last.y - PlateMargin; ++y) {
                for (int32 x = shape.first.x + PlateMargin; x < shape.last.x - PlateMargin; ++x) {
                    const usize pixel =
                        static_cast<usize>(y) * static_cast<usize>(SpecifiedCaptureSceneSize.x) +
                        static_cast<usize>(x);
                    const Vec4d column = columns.At(x, y);
                    const Vec3d scattered(column.x, column.y, column.z);
                    const Vec3d expected = at(FogReference(frame), pixel) * column.w + scattered;
                    const Vec3d value = at(frame, pixel);
                    errors[index] = math::Max(errors[index], RelativeError(value, expected));
                    if (frame == Frame::Fog) {
                        weakestShare =
                            math::Min(weakestShare, math::Min(scattered.x / expected.x,
                                                              math::Min(scattered.y / expected.y,
                                                                        scattered.z / expected.z)));
                    } else if (frame == Frame::FogForward) {
                        forwardDifference = math::Max(forwardDifference,
                                                      RelativeError(value, at(Frame::Fog, pixel)));
                        exposed = math::Max(
                            exposed, RelativeError(at(Frame::FogExposed, pixel),
                                                   value * static_cast<double>(FogExposure)));
                    } else if (frame == Frame::FogSkyOccluded) {
                        skyDifference = math::Max(
                            skyDifference, RelativeError(value, at(Frame::FogSkyDynamic, pixel)));
                    } else if (frame == Frame::FogSunOtherChannel) {
                        sunDifference = math::Max(
                            sunDifference, RelativeError(at(Frame::FogSunMasked, pixel), value));
                    }
                }
            }
        }
    }

    printf("    scene VL fog: isotropic %.5f, forward %.5f, exposed %.5f, sky %.5f, occluded sky "
           "%.5f, sun %.5f, other channel %.5f, disabled %.5f\n",
           errors[0], errors[1], exposed, errors[2], errors[3], errors[4], errors[5], errors[6]);
    printf("    scene VL fog share at least %.4f; forward changes %.4f, sky occlusion %.4f, sun "
           "shadow %.4f\n",
           weakestShare, forwardDifference, skyDifference, sunDifference);
    check(errors[0] <= FogTolerance && errors[1] <= FogTolerance,
          "scene VL volumetric fog scatters the baked light of the volume lightmap");
    check(weakestShare >= MinimumFogShare && forwardDifference >= MinimumFogDifference,
          "scene VL volumetric fog follows the scattering distribution");
    check(exposed <= FogExposureTolerance,
          "scene VL volumetric fog is scaled by the view exposure once");
    check(errors[2] <= FogTolerance && errors[3] <= FogTolerance &&
              skyDifference >= MinimumFogDifference,
          "scene VL volumetric fog multiplies the stationary sky light by its occlusion");
    check(errors[4] <= FogTolerance && errors[5] <= FogTolerance &&
              (!readsMasks || sunDifference >= MinimumFogDifference),
          "scene VL volumetric fog reads the sun shadow of channel 0 from the volume lightmap");
    check(errors[6] <= FogTolerance,
          "scene VL volumetric fog adds no baked light without a volume lightmap");
}

} // namespace sandbox
