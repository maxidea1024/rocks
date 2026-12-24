#include "MaterialSceneVolumeLightmap.h"

#include "MaterialSceneLightmap.h"
#include "MaterialSceneSpecifiedCapture.h"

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

// spot은 화면 밖에서 오른쪽 위 판의 가운데를 비춘다. 상자가 그 사이를 막는다.
constexpr Vec3d SpotPosition(0.0, 700.0, 0.0);
constexpr Vec3d SpotTarget(340.0, 170.0, 170.0);
constexpr double SpotIntensity = 1.0e6;
constexpr float SpotCosOuterCone = 0.9f;
constexpr float SpotInvCosConeDifference = 20.0f;
constexpr double SpotRadius = 5000.0;
constexpr double BlockerFraction = 0.35;
constexpr double BlockerSide = 150.0;

// 하드웨어 거르기의 소수부가 8 bit쯤이고 장면 색이 half다.
constexpr double IrradianceTolerance = 0.01;
constexpr double KeptTolerance = 0.002;
constexpr double DarkTolerance = 0.001;
constexpr double ShadowTolerance = 0.01;
constexpr double SkyTolerance = 0.03;
constexpr double SkyRatioTolerance = 0.015;
constexpr double BlockedTolerance = 0.01;
// 막히지 않은 spot이 적어도 이만큼은 더해야 대조에 뜻이 있다.
constexpr double MinimumSpot = 0.05;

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

// 볼륨이 판(법선 −X)에 주는 조도 ÷ π다. 셰이더의 VolumeLightmapDecode.rsh와 따로 쓴 식이다.
Vec3d IrradianceOf(const VolumeLightmapSample& sample) noexcept {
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
    return (coefficient(0) * Band0 + coefficient(3) * BandX + coefficient(6) * BandZonal +
            coefficient(8) * BandDifference) /
           Pi;
}

// 조도 ÷ π를 하늘 색으로 나눈 값이다(아래 반구만 빛난다).
double SkyLobe(const Vec3d& lookup) noexcept {
    return (1.0 - lookup.z) * 0.5;
}

// 하늘 가림을 곱한 확산 ÷ 곱하지 않은 확산이다(UE GetSkyLighting).
double SkyRatioOf(const VolumeLightmapSample& sample) noexcept {
    const Vec3d normal(-1.0, 0.0, 0.0);
    const Vec3d stored(static_cast<double>(sample.skyBentNormal.x),
                       static_cast<double>(sample.skyBentNormal.y),
                       static_cast<double>(sample.skyBentNormal.z));
    const double visibility = stored.Length();
    const Vec3d bent = stored.NormalizedOr(normal);
    const double weight = 1.0 - (1.0 - visibility) * (1.0 - visibility);
    const Vec3d lookup = bent + (normal - bent) * weight;
    const double geometry = math::Clamp(Dot(bent, normal), 0.0, 1.0);
    return SkyLobe(lookup) / SkyLobe(normal) * visibility * (geometry + (1.0 - geometry) * weight);
}

double RelativeError(const Vec3d& value, const Vec3d& expected) noexcept {
    return math::Max(
        math::Abs(value.x / expected.x - 1.0),
        math::Max(math::Abs(value.y / expected.y - 1.0), math::Abs(value.z / expected.z - 1.0)));
}

// 세 채널에서 value ÷ base가 expected와 다른 최댓값이다.
double RatioError(const Vec3d& value, const Vec3d& base, double expected) noexcept {
    return math::Max(
        math::Abs(value.x / base.x - expected),
        math::Max(math::Abs(value.y / base.y - expected), math::Abs(value.z / base.z - expected)));
}

} // namespace material_scene_volume_lightmap_cpp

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
                                             const Vec3d& origin) noexcept {
    render::ViewDesc desc = MakeSpecifiedCaptureView(path);
    desc.cameraLocation = origin;
    // 반사를 섞지 않아야 확산만 견줄 수 있다(섞기는 장면 LM이 본다).
    desc.reflectionMixingSettings.enabled = false;
    return desc;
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

Mat4d VolumeLightmapSceneBlocker(const Vec3d& origin) noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    const Vec3d center = SpotPosition + (SpotTarget - SpotPosition) * BlockerFraction;
    const Vec3d half(BlockerSide * 0.5, BlockerSide * 0.5, BlockerSide * 0.5);
    return BoxTransform(center - half, center + half, origin);
}

render::RenderLightDesc VolumeLightmapSceneLight(VolumeLightmapSceneFrame frame,
                                                 const Vec3d& origin) noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    render::RenderLightDesc desc;
    desc.kind = render::RenderLightKind::Directional;
    desc.direction = Vec3d(-0.8, 0.0, 0.6);
    desc.tangent = Vec3d(0.0, 1.0, 0.0);
    desc.color = SunColor;
    const auto makeStationary = [&desc](int32 channel) noexcept {
        desc.mobility = render::RenderLightMobility::Stationary;
        desc.castShadows = true;
        desc.castStaticShadows = true;
        desc.precomputedValid = true;
        desc.shadowMapChannel = channel;
    };
    switch (frame) {
    case Frame::SunFull:
        break;
    case Frame::SunMasked:
    case Frame::UnmarkedOnly:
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
    switch (frame) {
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
                              const VolumeLightmapSceneVolume& part, const Vec3d& origin,
                              bool readsMasks, DecalCheck check) noexcept {
    using namespace material_scene_volume_lightmap_cpp;
    const auto at = [&frames](Frame frame, usize pixel) noexcept {
        return PixelAt(frames[static_cast<usize>(frame)], pixel);
    };
    const Vec3d emissive(Emissive, Emissive, Emissive);
    const Vec3d diffuse = BaseColor * (1.0 - Metallic);
    const double skyWeight = SkyLobe(Vec3d(-1.0, 0.0, 0.0));
    const Vec3d skyDiffuse(SkyColor.x * SkyLowerColor.x * diffuse.x * skyWeight,
                           SkyColor.y * SkyLowerColor.y * diffuse.y * skyWeight,
                           SkyColor.z * SkyLowerColor.z * diffuse.z * skyWeight);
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
    double unmarkedSun = 0.0;
    double markedSun = 0.0;
    double otherChannel = 0.0;
    double unmarkedOnly = 0.0;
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

                const auto world = [&](double screen, int32 size) noexcept {
                    return ScreenToView(screen + 0.5, size) * shape.distance;
                };
                const Vec3d position =
                    origin + Vec3d(shape.distance,
                                   world(static_cast<double>(x), SpecifiedCaptureSceneSize.x),
                                   -world(static_cast<double>(y), SpecifiedCaptureSceneSize.y));
                const auto expected = [&](const VolumeLightmapSample& sample) noexcept {
                    const Vec3d value = IrradianceOf(sample);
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
                const Vec3d dynamic = at(Frame::SkyDynamic, pixel) - skyBase;
                const double skyRatio = SkyRatioOf(sample);
                skyDynamic = math::Max(skyDynamic, RelativeError(dynamic, skyDiffuse));
                skyLow = math::Max(skyLow, RatioError(at(Frame::SkyLowQuality, pixel) - skyBase,
                                                      dynamic, skyRatio));
                skyHigh = math::Max(skyHigh, RatioError(at(Frame::SkyHighQuality, pixel) - skyBase,
                                                        dynamic, skyRatio));
                const Vec3d sun = at(Frame::SunFull, pixel) - on;
                const double masked = plate == Plate::SingleSample && readsMasks
                                          ? static_cast<double>(sample.directionalLightShadowing)
                                          : 1.0;
                double& sunError = plate == Plate::SingleSample ? markedSun : unmarkedSun;
                sunError =
                    math::Max(sunError, RatioError(at(Frame::SunMasked, pixel) - on, sun, masked));
                otherChannel = math::Max(
                    otherChannel, RatioError(at(Frame::SunOtherChannel, pixel) - on, sun, 1.0));
                if (plate == Plate::Unmarked) {
                    unmarkedOnly =
                        math::Max(unmarkedOnly, RelativeError(at(Frame::UnmarkedOnly, pixel),
                                                              at(Frame::SunMasked, pixel)));
                    dark =
                        math::Max(dark, (at(Frame::Disabled, pixel) - emissive).MaxAbsComponent());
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
    printf("    scene VL sky: dynamic %.5f, low quality %.5f, high quality %.5f, lightmap %.5f\n",
           skyDynamic, skyLow, skyHigh, lightmapSky);
    printf("    scene VL sun: single sample %.5f, unmarked %.5f, other channel %.5f, unmarked only "
           "%.5f; spot at least %.4f, blocked %.5f\n",
           markedSun, unmarkedSun, otherChannel, unmarkedOnly, weakestSpot, blocked);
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
    check(skyLow <= SkyRatioTolerance && skyHigh <= SkyRatioTolerance,
          "scene VL stationary sky light is multiplied by the occlusion of the volume lightmap");
    check(lightmapSky <= KeptTolerance,
          "scene VL low quality lightmaps keep the sky light they were baked with");
    check(markedSun <= ShadowTolerance,
          "scene VL marked objects read the sun shadow from the volume lightmap");
    check(unmarkedSun <= ShadowTolerance,
          "scene VL unmarked objects are lit by the whole stationary sun");
    check(otherChannel <= ShadowTolerance,
          "scene VL suns outside channel 0 do not use the volume shadow");
    check(unmarkedOnly <= KeptTolerance,
          "scene VL views with only unmarked objects draw the same image");
    check(weakestSpot >= MinimumSpot && blocked <= BlockedTolerance,
          "scene VL static objects block stationary local lights from marked objects");
}

} // namespace sandbox
