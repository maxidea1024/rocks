#include "MaterialSceneVirtualShadow.h"
#include "VirtualShadowTestSettings.h"
#include "VolumetricFogTestSettings.h"

#include "MaterialSceneRadiaCommon.h"
#include "MaterialSceneTerrainContent.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Rotator.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace {

using platform::PlatformMath;

constexpr double CubeHalf = 50.0;

// 광원 넷 모두에서 물체의 그림자가 화면 안의 바닥에 지고, 앞의 물체에 가리지 않는 배치다.
constexpr double ObjectRows[2] = {-200.0, 220.0};
constexpr double ObjectColumns[4] = {-255.0, -85.0, 85.0, 255.0};
constexpr double ObjectHeight = 85.0;
constexpr double ObjectHalf = 45.0;
// 안개와 볼륨은 물체 아래에만 있어, 화면의 광선이 그늘진 곳을 길게 지난다. 옆 물체와 닿은 넓은
// 상자라 그늘이 이어진다.
constexpr double MediumHeight = 170.0;
constexpr Vec3d MediumHalf(75.0, 85.0, 30.0);

constexpr Vec3d FloorHalf(620.0, 560.0, 10.0);
constexpr double WaterDepth = 60.0;
// 판은 y로 나눈 띠 셋이다. 띠마다 그림자가 하나 넘게 진다.
constexpr double PlateHeight = 5.0;
constexpr double PlateBorder = 170.0;
constexpr uint32 PlateCells[2] = {64, 24};

constexpr double GroundHalf = 630.0;
constexpr uint32 RidgeObjects[2] = {5, 6};
constexpr double RidgeHalfWidth = 110.0;
constexpr double RidgeHeight = 70.0;
// 가상 그림자는 지형의 깊이를 빛을 따라 150 cm 민다(VirtualShadows 5.5절). 바닥에서 그보다 멀리
// 떠야 그림자가 진다. 광원도 그만큼 높아야 그림자가 앞의 상자까지 덮지 않는다.
constexpr double RidgeCenterHeight = 240.0;
constexpr double TerrainLampHeight = 900.0;

const Vec3d Camera(-700.0, 0.0, 780.0);
constexpr double CameraPitch = -48.0;
constexpr double CameraFovDegrees = 66.0;

const Vec3d ToSun = Vec3d(0.55, -0.15, 0.8).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
const Vec3d LampPosition(300.0, -30.0, 420.0);
const Vec3d PointPosition(300.0, -30.0, 360.0);
const Vec3d LampTarget(-60.0, 0.0, 0.0);
constexpr double LampRadius = 2500.0;
constexpr double LampOuterDegrees = 70.0;
constexpr double LampInnerDegrees = 64.0;
// 이 넓은 원뿔에서는 atlas의 texel이 점광원 면의 약 세 배다. 그대로면 atlas의 그림자 경계가 틀려
// 견줄 기준이 되지 못한다.
constexpr float LampShadowResolutionScale = 4.0f;
// 매질은 가장 성긴 mip(한 변 128 texel)을 읽는다. 원뿔을 점광원의 한 면만큼 좁혀 texel이 조명
// 부피의 칸보다 작게 한다.
constexpr double MediumLampOuterDegrees = 45.0;
constexpr double MediumLampInnerDegrees = 39.0;
// 반투명 부분의 spot과 rect의 자리다. 반투명 조명 부피의 칸 하나(66 cm)는 중심 한 점에서 그림자를
// 읽는다. LampPosition에서는 판 아래 칸의 줄 하나가 상자 그림자의 경계에서 texel 하나(약 11 cm)
// 안에 놓여, 칸이 통째로 빛과 그늘로 갈린다. 여기서는 그런 칸이 가장 적다.
const Vec3d PlateLampPosition(320.0, -30.0, 510.0);
constexpr float RectHalfSize = 8.0f;
constexpr Vec3d SunColor(3.0, 2.5, 2.0);
constexpr Vec3d LampColor(3.0e5, 2.5e5, 2.0e5);
// 매질이 받는 빛은 표면보다 약하다. 장면 색(half)의 반올림이 몫을 흔들지 않게 광원을 키운다.
constexpr double MediumLightScale = 20.0;
constexpr double ShadowDistance = 3000.0;

constexpr float FogDensity = 2.0e-3f;
constexpr float FogHeightFalloff = 0.02f;
constexpr float FogDistance = 2500.0f;
constexpr double VolumeHeight = 110.0;
constexpr double VolumeVoxelSize = 10.0;

// 구름과 하늘의 부분이다. 가상 그림자의 거친 페이지는 원점 둘레의 카메라에서 약 2.6 km까지
// 덮으므로, 보이는 매질을 모두 그 안에 둔다.
constexpr double CmPerKm = 100000.0;
constexpr double CloudBottomKm = 0.6;
constexpr double CloudHeightKm = 0.6;
// 구름은 이 거리까지만 추적한다: 층에 들어가는 곳까지와, 층 안에서다. 하늘빛 capture는 지평선까지
// 보므로 막지 않으면 거친 페이지 밖의 구름이 든다.
constexpr float CloudEntryLimitKm = 1.2f;
constexpr float CloudTraceLimitKm = 0.5f;
constexpr double CloudRoofKm = 1.5;
constexpr double SkyTopKm = 1.2;
constexpr double SkyCameraKm = 1.5;
constexpr double SkyRoofKm = 1.8;
constexpr double SkyViewTopKm = 1.0;
constexpr double SkyViewCameraKm = 0.3;
constexpr double SkyViewRoofKm = 1.3;
constexpr double SkyViewPitch = 60.0;
constexpr Vec3d RoofHalfKm(6.0, 3.0, 0.01);
constexpr double PlanetRadiusKm = 6360.0;
// 얇은 대기에서도 밝게, 산란만 두고 키운다.
constexpr double SkyScatteringScale = 10.0;
// 지난 표를 읽는 부분에서 카메라가 한 프레임에 옮기는 거리다.
constexpr double SkyViewStepKm = 0.15;
constexpr double CloudCaptureStepKm = 0.2;
constexpr double PillarDistance = 100.0;
constexpr Vec3d PillarHalf(2000.0, 2000.0, 20000.0);
constexpr double WideShadowDistance = 400000.0;
// 해가 화면에 들지 않는다. y가 0이라 그늘의 경계가 카메라를 지난다.
const Vec3d ToWideSun = Vec3d(0.3, 0.0, 0.95).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
const Vec3d ToSkyViewSun = Vec3d(-0.5, 0.0, 0.87).NormalizedOr(Vec3d(0.0, 0.0, 1.0));

// 판정의 값이다. 표면과 매질이 다르다.
struct Limits {
    // 둘레 화소의 atlas 몫이 이만큼 고른 화소만 견준다.
    int32 radius = 3;
    double evenness = 0.03;
    double tolerance = 0.05;
    double shade = 0.1;
    double lit = 0.95;
    // 견주는 화소 가운데 그늘과 빛의 하한이다.
    uint32 minimumShade = 300;
    uint32 minimumLit = 2000;
};

constexpr double OutlierFraction = 0.005;
// 그림자 없는 빛이 밝은 값의 이 비율보다 작은 화소는 보지 않는다.
constexpr double MinimumLight = 0.02;
// 밝은 값은 화소를 빛의 차례로 늘어놓아 이 자리에 있는 것이다. 가장 밝은 화소를 쓰면 반사
// 하이라이트 하나가 다른 화소를 모두 뺀다.
constexpr double BrightFraction = 0.99;
// 물체의 그림자가 있어야 하는 자리(중심을 지나는 빛이 바닥에 닿는 점)의 둘레다.
constexpr int32 FootprintRadius = 6;
constexpr uint32 MinimumFootprint = 6;

bool IsMedium(VirtualShadowScenePart part) noexcept {
    return part == VirtualShadowScenePart::Translucent || part == VirtualShadowScenePart::Fog ||
           part == VirtualShadowScenePart::Volume;
}

Limits LimitsOf(VirtualShadowScenePart part) noexcept {
    Limits limits;
    if (IsMedium(part)) {
        limits.evenness = 0.06;
        limits.tolerance = 0.1;
        limits.shade = 0.8;
        limits.minimumLit = 100;
    } else if (part == VirtualShadowScenePart::CloudCapture) {
        // 하늘빛은 온 하늘에서 오므로 면마다 그늘진 구름과 빛 받은 구름이 섞인다. 예상한 몫은
        // 0.14와 0.86이고, 지난 표를 카메라가 옮긴 만큼 어긋나게 읽으면 0.05와 0.71이다.
        limits.shade = 0.35;
        limits.lit = 0.65;
        limits.minimumShade = 1000;
        limits.minimumLit = 1000;
    } else if (IsWideVirtualShadowScenePart(part)) {
        // 화면의 반이 그늘이고 반이 빛이다.
        limits.minimumShade = 5000;
        limits.minimumLit = 5000;
    }

    return limits;
}

const char* LightName(uint32 light) noexcept {
    constexpr const char* Names[VirtualShadowSceneLights] = {"directional", "spot", "point",
                                                             "rect"};
    return Names[light];
}

Mat4d Place(const Vec3d& half, const Vec3d& center) noexcept {
    return Mat4d::Scale(half * (1.0 / CubeHalf)) * Mat4d::Translation(center);
}

// 지형 component를 상자 [center − half, center + half]에 놓는다. local 경계는 부르는 쪽이 정한다.
void PlaceTerrain(const Vec3d& center, const Vec3d& half,
                  render::TerrainRenderDesc& desc) noexcept {
    const Vec3d& extent = desc.localBounds.extent;
    const Vec3d scale(half.x / extent.x, half.y / extent.y, half.z / extent.z);
    const Vec3d& local = desc.localBounds.center;
    const Vec3d origin = center - Vec3d(local.x * scale.x, local.y * scale.y, local.z * scale.z);
    desc.localToWorld = Mat4d::Scale(scale) * Mat4d::Translation(origin);
    desc.actorWorldPosition = origin;
    desc.bounds.origin = center;
    desc.bounds.boxExtent = half;
    desc.bounds.sphereRadius = half.Length();
    // 첫 LOD만 쓴다. 강제한 LOD는 마지막 LOD와 같아야 한다(TerrainRenderDesc::forcedLod).
    desc.forcedLod = 0;
    desc.lastLodIndex = 0;
    desc.lodToMaterial = desc.lodToMaterial.Left(1);
}

// 광원에서 물체의 중심을 지나 바닥(z = 0)에 닿는 점의 화소다.
IntVec2 FootprintPixel(uint32 light, uint32 object) noexcept {
    const Vec3d center = VirtualShadowSceneCenter(VirtualShadowScenePart::Objects, object);
    const render::RenderLightDesc desc = VirtualShadowSceneLight(
        VirtualShadowScenePart::Objects, light, VirtualShadowSceneShadow::None);
    const Vec3d toLight =
        desc.kind == render::RenderLightKind::Directional ? desc.direction : desc.position - center;
    const Vec3d ground = center - toLight * (center.z / toLight.z);
    const double pitch = math::DegreesToRadians(CameraPitch);
    const double sine = PlatformMath::Sin(pitch);
    const double cosine = PlatformMath::Cos(pitch);
    const Vec3d offset = ground - Camera;
    const double depth = offset.x * cosine + offset.z * sine;
    const double up = offset.z * cosine - offset.x * sine;
    const double width = static_cast<double>(VirtualShadowSceneSize.x);
    const double height = static_cast<double>(VirtualShadowSceneSize.y);
    const double scale =
        width * 0.5 / PlatformMath::Tan(math::DegreesToRadians(CameraFovDegrees * 0.5)) / depth;
    return IntVec2(math::FloorToInt32(width * 0.5 + offset.y * scale),
                   math::FloorToInt32(height * 0.5 - up * scale));
}

double Brightness(const Array<uint8>& image, usize pixel) noexcept {
    uint16 values[4];
    platform::MemoryCopy(values, image.Data() + pixel * sizeof(values), sizeof(values));
    return static_cast<double>(PlatformMath::HalfToFloat(values[0])) +
           static_cast<double>(PlatformMath::HalfToFloat(values[1])) +
           static_cast<double>(PlatformMath::HalfToFloat(values[2]));
}

// 그림 하나의 몫들이다. 견줄 수 없는 화소는 음수다.
constexpr double NoShare = -1.0;

struct Shares {
    explicit Shares(Allocator& allocator) noexcept : atlas(allocator), paged(allocator) {
    }

    double At(const Array<double>& values, int32 x, int32 y) const noexcept {
        return values[static_cast<usize>(y) * static_cast<usize>(VirtualShadowSceneSize.x) +
                      static_cast<usize>(x)];
    }

    // 몫들을 구한다. 할당하지 못하거나, 숫자가 아닌 화소가 있으면 거짓이다.
    bool Build(const VirtualShadowSceneImages& images) noexcept {
        const usize count = static_cast<usize>(VirtualShadowSceneSize.x) *
                            static_cast<usize>(VirtualShadowSceneSize.y);
        const Array<uint8>& open =
            images.images[static_cast<usize>(VirtualShadowSceneShadow::None)];
        const Array<uint8>& first =
            images.images[static_cast<usize>(VirtualShadowSceneShadow::Atlas)];
        const Array<uint8>& second =
            images.images[static_cast<usize>(VirtualShadowSceneShadow::Virtual)];
        if (!atlas.TryResize(count) || !paged.TryResize(count)) {
            return false;
        }

        Array<double> lights(atlas.GetAllocator());
        Array<double> sorted(atlas.GetAllocator());
        if (!lights.TryResize(count) || !sorted.TryResize(count)) {
            return false;
        }

        bool isFinite = true;
        for (usize pixel = 0; pixel < count; ++pixel) {
            lights[pixel] = Brightness(open, pixel) - Brightness(images.unlit, pixel);
            sorted[pixel] = lights[pixel];
            isFinite = isFinite && PlatformMath::IsFinite(lights[pixel]);
        }

        if (!isFinite) {
            return false;
        }

        sorted.Sort();
        const double bright =
            sorted[static_cast<usize>(static_cast<double>(count - 1) * BrightFraction)];
        for (usize pixel = 0; pixel < count; ++pixel) {
            const double base = Brightness(images.unlit, pixel);
            const double light = lights[pixel];
            const double values[2] = {Brightness(first, pixel) - base,
                                      Brightness(second, pixel) - base};
            isFinite =
                isFinite && PlatformMath::IsFinite(values[0]) && PlatformMath::IsFinite(values[1]);
            const bool isLit = light > 0.0 && light >= bright * MinimumLight;
            atlas[pixel] = isLit ? math::Max(values[0] / light, 0.0) : NoShare;
            paged[pixel] = isLit ? math::Max(values[1] / light, 0.0) : NoShare;
        }

        return isFinite;
    }

    // (x, y)의 둘레 화소가 모두 견줄 수 있고 atlas의 몫이 고른가다.
    bool IsEven(int32 x, int32 y, const Limits& limits) const noexcept {
        double lowest = 1.0e9;
        double highest = 0.0;
        for (int32 row = y - limits.radius; row <= y + limits.radius; ++row) {
            for (int32 column = x - limits.radius; column <= x + limits.radius; ++column) {
                const double share = At(atlas, column, row);
                if (share < 0.0) {
                    return false;
                }

                lowest = math::Min(lowest, share);
                highest = math::Max(highest, share);
            }
        }

        return highest - lowest <= limits.evenness;
    }

    // 점 둘레에서 그늘인 화소의 수다.
    uint32 ShadeNear(const Array<double>& values, const IntVec2& point,
                     double shade) const noexcept {
        uint32 count = 0;
        for (int32 y = math::Max(point.y - FootprintRadius, 0);
             y <= math::Min(point.y + FootprintRadius, VirtualShadowSceneSize.y - 1); ++y) {
            for (int32 x = math::Max(point.x - FootprintRadius, 0);
                 x <= math::Min(point.x + FootprintRadius, VirtualShadowSceneSize.x - 1); ++x) {
                const double share = At(values, x, y);
                count += share >= 0.0 && share <= shade ? 1u : 0u;
            }
        }

        return count;
    }

    Array<double> atlas;
    Array<double> paged;
};

} // namespace

const char* VirtualShadowScenePartName(VirtualShadowScenePart part) noexcept {
    constexpr const char* Names[VirtualShadowSceneParts] = {
        "objects", "terrain", "translucent", "water",    "fog",          "volume",
        "layered", "cloud",   "sky",         "sky view", "cloud capture"};
    return Names[static_cast<usize>(part)];
}

bool IsWideVirtualShadowScenePart(VirtualShadowScenePart part) noexcept {
    return part == VirtualShadowScenePart::Cloud || part == VirtualShadowScenePart::Sky ||
           part == VirtualShadowScenePart::SkyView || part == VirtualShadowScenePart::CloudCapture;
}

uint32 VirtualShadowSceneLightCount(VirtualShadowScenePart part) noexcept {
    return IsWideVirtualShadowScenePart(part) ? 1u : VirtualShadowSceneLights;
}

uint32 VirtualShadowSceneFrames(VirtualShadowScenePart part) noexcept {
    uint32 frames = 1;
    if (part == VirtualShadowScenePart::SkyView) {
        frames = 3;
    } else if (part == VirtualShadowScenePart::CloudCapture) {
        // capture한 하늘빛을 다음 프레임에 쓰더라도 지난 표로 찍은 것이다.
        frames = 4;
    }

    return frames;
}

Vec3d VirtualShadowSceneCenter(VirtualShadowScenePart part, uint32 index) noexcept {
    return Vec3d(ObjectRows[index / 4], ObjectColumns[index % 4],
                 IsMedium(part) ? MediumHeight : ObjectHeight);
}

Mat4d VirtualShadowSceneBox(VirtualShadowScenePart part, uint32 index) noexcept {
    return Place(IsMedium(part) ? MediumHalf : Vec3d::Splat(ObjectHalf),
                 VirtualShadowSceneCenter(part, index));
}

Mat4d VirtualShadowSceneFloor(VirtualShadowScenePart part) noexcept {
    const double top = part == VirtualShadowScenePart::Water ? -WaterDepth : 0.0;
    return Place(FloorHalf, Vec3d(0.0, 0.0, top - FloorHalf.z));
}

Mat4d VirtualShadowSceneHalfFloor(uint32 side) noexcept {
    const double half = FloorHalf.y * 0.5;
    return Place(Vec3d(FloorHalf.x, half, FloorHalf.z),
                 Vec3d(0.0, side == 0 ? -half : half, -FloorHalf.z));
}

Mat4d VirtualShadowSceneRoof(VirtualShadowScenePart part) noexcept {
    double height = CloudRoofKm;
    if (part == VirtualShadowScenePart::Sky) {
        height = SkyRoofKm;
    } else if (part == VirtualShadowScenePart::SkyView) {
        height = SkyViewRoofKm;
    }

    return Place(RoofHalfKm * CmPerKm, Vec3d(0.0, -RoofHalfKm.y, height) * CmPerKm);
}

Mat4d VirtualShadowSceneCapturePillar() noexcept {
    constexpr double Turn = 45.0;
    // 가장 가까운 모서리가 x = PillarDistance에 온다.
    const double center = PillarDistance + PillarHalf.x * math::Sqrt(2.0);
    return Mat4d::Scale(PillarHalf * (1.0 / CubeHalf)) *
           MakeRotation(Rotator<double>(0.0, Turn, 0.0).ToQuaternion()) *
           Mat4d::Translation(Vec3d(center, 0.0, 0.0));
}

Mat4d VirtualShadowSceneWater() noexcept {
    // 옆면이 바닥에 닿지 않게 조금 얕다.
    const double half = WaterDepth * 0.4;
    return Place(Vec3d(FloorHalf.x, FloorHalf.y, half), Vec3d(0.0, 0.0, -half));
}

Mat4d VirtualShadowScenePlateTransform(uint32 plate) noexcept {
    const double edges[VirtualShadowScenePlates + 1] = {-FloorHalf.y, -PlateBorder, PlateBorder,
                                                        FloorHalf.y};
    const double half = (edges[plate + 1] - edges[plate]) * 0.5;
    return Mat4d::Scale(Vec3d(FloorHalf.x / CubeHalf, half / CubeHalf, 1.0)) *
           Mat4d::Translation(Vec3d(0.0, edges[plate] + half, PlateHeight));
}

bool MakeVirtualShadowScenePlate(double frontSign, SplineMeshSceneGeometry& out) noexcept {
    constexpr int16 SnormOne = 32767;
    constexpr uint32 Columns = PlateCells[0] + 1;
    constexpr uint32 Rows = PlateCells[1] + 1;
    static_assert(Columns * Rows <= 65535, "the plate indices are 16 bit");
    if (!out.vertices.TryResize(Columns * Rows) ||
        !out.indices.TryResize(static_cast<usize>(PlateCells[0]) * PlateCells[1] * 6)) {
        return false;
    }

    for (uint32 row = 0; row < Rows; ++row) {
        for (uint32 column = 0; column < Columns; ++column) {
            const float u = static_cast<float>(column) / static_cast<float>(PlateCells[0]);
            const float v = static_cast<float>(row) / static_cast<float>(PlateCells[1]);
            SplineMeshSceneVertex& vertex = out.vertices[row * Columns + column];
            vertex = SplineMeshSceneVertex{{u * 100.0f - 50.0f, v * 100.0f - 50.0f, 0.0f},
                                           {u, v},
                                           {SnormOne, 0, 0, SnormOne},
                                           {0, 0, SnormOne, SnormOne}};
        }
    }

    // 세 꼭짓점의 차례는 cross((둘째 − 첫째), (셋째 − 첫째)) × frontSign이 +Z인 쪽이다.
    const uint32 second = frontSign > 0.0 ? 1u : 2u;
    usize at = 0;
    for (uint32 row = 0; row < PlateCells[1]; ++row) {
        for (uint32 column = 0; column < PlateCells[0]; ++column) {
            const uint32 corner = row * Columns + column;
            const uint32 triangles[2][3] = {{corner, corner + 1, corner + Columns + 1},
                                            {corner, corner + Columns + 1, corner + Columns}};
            for (const uint32(&triangle)[3] : triangles) {
                out.indices[at++] = static_cast<uint16>(triangle[0]);
                out.indices[at++] = static_cast<uint16>(triangle[second]);
                out.indices[at++] = static_cast<uint16>(triangle[3 - second]);
            }
        }
    }

    out.bounds.center = Vec3d();
    out.bounds.extent = Vec3d(CubeHalf, CubeHalf, 1.0);
    out.bounds.sphereRadius = out.bounds.extent.Length();
    return true;
}

void PlaceVirtualShadowSceneGround(render::TerrainRenderDesc& desc) noexcept {
    // 평평한 heightmap의 면은 local 경계의 가운데다.
    PlaceTerrain(Vec3d(), Vec3d(GroundHalf, GroundHalf, 1.0), desc);
}

void PlaceVirtualShadowSceneRidge(render::TerrainRenderDesc& desc) noexcept {
    // local 높이는 0에서 TerrainSceneRidgeHeight까지다.
    desc.localBounds.center.z = TerrainSceneRidgeHeight * 0.5;
    desc.localBounds.extent.z = TerrainSceneRidgeHeight * 0.5;
    desc.localBounds.sphereRadius = desc.localBounds.extent.Length();
    // 이웃한 component가 아니다.
    desc.gridCoord = IntVec2(8, 8);
    desc.sectionBase = IntVec2(static_cast<int32>(TerrainSceneComponentQuads) * 8,
                               static_cast<int32>(TerrainSceneComponentQuads) * 8);
    const Vec3d first = VirtualShadowSceneCenter(VirtualShadowScenePart::Terrain, RidgeObjects[0]);
    const Vec3d last = VirtualShadowSceneCenter(VirtualShadowScenePart::Terrain, RidgeObjects[1]);
    const Vec3d center((first.x + last.x) * 0.5, (first.y + last.y) * 0.5, RidgeCenterHeight);
    PlaceTerrain(center, Vec3d(RidgeHalfWidth, last.y - center.y + ObjectHalf, RidgeHeight * 0.5),
                 desc);
}

bool IsVirtualShadowSceneRidge(uint32 index) noexcept {
    return index == RidgeObjects[0] || index == RidgeObjects[1];
}

render::RenderHeightFogDesc VirtualShadowSceneFog() noexcept {
    render::RenderHeightFogDesc fog;
    fog.present = true;
    fog.density[0] = FogDensity;
    fog.heightFalloff[0] = FogHeightFalloff;
    fog.volumetricFog = true;
    fog.volumetricFogDistance = FogDistance;
    return fog;
}

render::RenderHeterogeneousVolumeDesc
VirtualShadowSceneVolume(render::RenderMaterialId material) noexcept {
    const Vec3d half(FloorHalf.x, FloorHalf.y, VolumeHeight * 0.5);
    const Vec3d voxels = half * (1.0 / VolumeVoxelSize);
    render::RenderHeterogeneousVolumeDesc desc;
    desc.localToWorld =
        Mat4d::Scale(Vec3d::Splat(VolumeVoxelSize)) * Mat4d::Translation(Vec3d(0.0, 0.0, half.z));
    desc.localBoundsExtent = Vec3(static_cast<float>(voxels.x), static_cast<float>(voxels.y),
                                  static_cast<float>(voxels.z));
    desc.voxelResolution =
        IntVec3(static_cast<int32>(voxels.x * 2.0), static_cast<int32>(voxels.y * 2.0),
                static_cast<int32>(voxels.z * 2.0));
    desc.minimumVoxelSize = static_cast<float>(VolumeVoxelSize);
    desc.pivotAtCentroid = true;
    desc.material = material;
    return desc;
}

render::RenderVolumetricCloudDesc
VirtualShadowSceneCloud(VirtualShadowScenePart part, render::RenderMaterialId material) noexcept {
    render::RenderVolumetricCloudDesc cloud;
    cloud.present = true;
    cloud.layerBottomAltitudeKm = static_cast<float>(CloudBottomKm);
    cloud.layerHeightKm = static_cast<float>(CloudHeightKm);
    cloud.tracingStartMaxDistanceKm = CloudEntryLimitKm;
    cloud.tracingMaxDistanceKm = CloudTraceLimitKm;
    cloud.material = material;
    // capture 부분은 벽이 받는 하늘빛만 본다.
    cloud.renderInMainPass = part == VirtualShadowScenePart::Cloud;
    return cloud;
}

render::VolumetricCloudSettings VirtualShadowSceneCloudSettings() noexcept {
    render::VolumetricCloudSettings settings;
    // 이력을 쓰지 않는 방식이다.
    settings.renderTargetMode = 1;
    // 구름이 앞 프레임의 하늘빛을 받지 않아 해의 빛만 남는다.
    settings.distantSkyLightSampling = false;
    settings.skyCaptureShadowFromOpaque = true;
    return settings;
}

render::RenderSkyAtmosphereDesc VirtualShadowSceneAtmosphere(VirtualShadowScenePart part) noexcept {
    const double top = part == VirtualShadowScenePart::Sky ? SkyTopKm : SkyViewTopKm;
    render::RenderSkyAtmosphereDesc atmosphere;
    atmosphere.present = true;
    atmosphere.bottomRadiusKm = static_cast<float>(PlanetRadiusKm);
    atmosphere.topRadiusKm = static_cast<float>(PlanetRadiusKm + top);
    // 그림자에 막히지 않는 빛(여러 번 산란한 빛, 지면이 되비친 빛)을 없앤다.
    atmosphere.multiScatteringFactor = 0.0f;
    atmosphere.groundAlbedo = Vec3d();
    atmosphere.rayleighScattering = Vec3d(0.005802, 0.013558, 0.0331) * SkyScatteringScale;
    atmosphere.planetCenterKm = Vec3d(0.0, 0.0, -PlanetRadiusKm);
    return atmosphere;
}

render::RenderSkyLightDesc VirtualShadowSceneSkyLight() noexcept {
    render::RenderSkyLightDesc sky;
    sky.present = true;
    sky.color = Vec3d::Splat(1.0);
    sky.realTimeCapture = true;
    sky.cubemapResolution = 32;
    return sky;
}

render::RenderLightDesc VirtualShadowSceneLight(VirtualShadowScenePart part, uint32 light,
                                                VirtualShadowSceneShadow shadow) noexcept {
    constexpr render::RenderLightKind Kinds[VirtualShadowSceneLights] = {
        render::RenderLightKind::Directional, render::RenderLightKind::Spot,
        render::RenderLightKind::Point, render::RenderLightKind::Rect};
    const double scale = part == VirtualShadowScenePart::Objects ||
                                 part == VirtualShadowScenePart::Terrain ||
                                 part == VirtualShadowScenePart::Layered
                             ? 1.0
                             : MediumLightScale;
    render::RenderLightDesc desc;
    desc.kind = Kinds[light];
    desc.castShadows = shadow != VirtualShadowSceneShadow::None;
    desc.castVolumetricShadow = true;
    desc.rayShadow = render::RenderRayShadowMode::Disabled;
    if (desc.kind == render::RenderLightKind::Directional) {
        desc.direction = ToSun;
        desc.tangent = radia_test::RadiaLightTangent(desc.direction);
        desc.color = SunColor * scale;
        desc.dynamicShadowDistance = ShadowDistance;
        if (IsWideVirtualShadowScenePart(part)) {
            desc.direction = part == VirtualShadowScenePart::SkyView ? ToSkyViewSun : ToWideSun;
            desc.tangent = radia_test::RadiaLightTangent(desc.direction);
            desc.atmosphereSunLightIndex = 0;
            desc.castShadowsOnClouds = true;
            desc.castShadowsOnAtmosphere = true;
            // 구름과 대기는 가장 먼 단만 읽는다. 단이 하나면 화면을 모두 덮는다.
            desc.dynamicShadowDistance = WideShadowDistance;
            desc.dynamicShadowCascades = 1;
        }

        return desc;
    }

    desc.color = LampColor * scale;
    desc.attenuationRadius = LampRadius;
    const bool isPoint = desc.kind == render::RenderLightKind::Point;
    desc.position = isPoint ? PointPosition : LampPosition;
    if (part == VirtualShadowScenePart::Terrain) {
        desc.position.z = TerrainLampHeight;
    } else if (part == VirtualShadowScenePart::Translucent && !isPoint) {
        desc.position = PlateLampPosition;
    }

    if (isPoint) {
        return desc;
    }

    desc.direction = (desc.position - LampTarget).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
    desc.tangent = radia_test::RadiaLightTangent(desc.direction);
    if (desc.kind == render::RenderLightKind::Spot) {
        double outerDegrees = LampOuterDegrees;
        double innerDegrees = LampInnerDegrees;
        if (IsMedium(part)) {
            outerDegrees = MediumLampOuterDegrees;
            innerDegrees = MediumLampInnerDegrees;
        } else {
            desc.shadowResolutionScale = LampShadowResolutionScale;
        }

        const float outer =
            static_cast<float>(PlatformMath::Cos(math::DegreesToRadians(outerDegrees)));
        const float inner =
            static_cast<float>(PlatformMath::Cos(math::DegreesToRadians(innerDegrees)));
        desc.cosOuterCone = outer;
        desc.invCosConeDifference = 1.0f / (inner - outer);
    } else {
        desc.sourceRadius = RectHalfSize;
        desc.sourceLength = RectHalfSize;
    }

    return desc;
}

render::ViewDesc MakeVirtualShadowSceneView(VirtualShadowScenePart part, uint32 image,
                                            uint32 framesLeft) noexcept {
    render::ViewDesc view = radia_test::MakeRadiaSceneView(VirtualShadowSceneSize);
    view.id = render::ViewId{SlotHandle{0, image + 1}};
    view.cameraLocation = Camera;
    double pitch = CameraPitch;
    const double left = static_cast<double>(framesLeft);
    switch (part) {
    case VirtualShadowScenePart::Cloud:
        view.cameraLocation = Vec3d();
        pitch = 90.0;
        break;
    case VirtualShadowScenePart::Sky:
        view.cameraLocation = Vec3d(0.0, 0.0, SkyCameraKm) * CmPerKm;
        pitch = -90.0;
        break;
    case VirtualShadowScenePart::SkyView:
        view.cameraLocation = Vec3d(0.0, left * SkyViewStepKm, SkyViewCameraKm) * CmPerKm;
        pitch = SkyViewPitch;
        break;
    case VirtualShadowScenePart::CloudCapture:
        view.cameraLocation = Vec3d(0.0, left * CloudCaptureStepKm, 0.0) * CmPerKm;
        pitch = 90.0;
        break;
    case VirtualShadowScenePart::Objects:
        // Polyte 구의 WPO는 시간에 비례한다. 꺼지지 않으면 1 m 넘게 어긋난다.
        view.time = 5.0f;
        break;
    default:
        break;
    }

    view.cameraRotation = Rotator<double>(pitch, 0.0, 0.0);
    view.horizontalFov = math::DegreesToRadians(CameraFovDegrees);
    view.renderPath = render::RenderPath::Deferred;
    return view;
}

render::RendererSystemSettings
VirtualShadowSceneSettings(VirtualShadowSceneShadow shadow) noexcept {
    render::RendererSystemSettings settings;
    settings.virtualShadows = PlainVirtualShadowSettings();
    settings.virtualShadows.enabled = shadow == VirtualShadowSceneShadow::Virtual;
    // 그림마다 프레임 하나라 이력과 흔들기를 끄고, 그늘이 뭉개지지 않게 격자를 촘촘히 한다.
    settings.volumetricFog = TestVolumetricFogSettings();
    settings.volumetricFog.temporalReprojection = false;
    settings.volumetricFog.jitter = false;
    settings.volumetricFog.conservativeDepth = false;
    settings.volumetricFog.gridPixelSize = 4;
    // 칸은 중심 한 점에서 그림자를 읽으므로 경계에 걸린 칸은 통째로 빛과 그늘로 갈린다. 시험의 깊이
    // 칸 64개는 바닥 근처에서 35 cm라 칸 하나가 화소의 몫을 0.1 넘게 바꾼다. 거리의 분포는 그대로
    // 두고 넷으로 더 나눈다.
    const uint32 testDepth = settings.volumetricFog.gridSizeZ;
    settings.volumetricFog.gridSizeZ = render::VolumetricFogMaxGridSizeZ;
    settings.volumetricFog.depthDistributionScale *=
        static_cast<float>(render::VolumetricFogMaxGridSizeZ / testDepth);
    settings.heterogeneousVolume.jitter = false;
    settings.heterogeneousVolume.continuousLod = false;
    settings.translucencyLightingVolume.dim = 128;
    settings.translucencyLightingVolume.innerDistance = 2000.0f;
    settings.translucencyLightingVolume.blur = false;
    // Polyte를 화면과 그림자에서 모두 가장 자세한 cluster로 그린다. 고른 단계가 다르면 두 표면이
    // 어긋나 구가 제 그림자를 받는데, 이 장면은 화소 하나가 약 6 cm라 그 차이가 크다.
    settings.polyte.maxPixelsPerEdge = 0.05f;
    settings.polyte.loadAllPages = true;
    settings.shadows.polyteLodBias = 0.0f;
    // 하늘빛 capture를 프레임에 나누면 그림 하나의 프레임 안에 끝나지 않는다.
    settings.skyLightTimeSlice.enabled = false;
    return settings;
}

void CheckVirtualShadowScene(VirtualShadowScenePart part, uint32 light,
                             const VirtualShadowSceneImages& images, Allocator& allocator,
                             VirtualShadowSceneCheck check) noexcept {
    const usize bytes = static_cast<usize>(VirtualShadowSceneSize.x) *
                        static_cast<usize>(VirtualShadowSceneSize.y) * 4 * sizeof(uint16);
    bool isComplete = images.unlit.Size() == bytes;
    for (const Array<uint8>& image : images.images) {
        isComplete = isComplete && image.Size() == bytes;
    }

    Shares shares(allocator);
    isComplete = isComplete && shares.Build(images);
    check(isComplete, "scene VS images are complete and finite");
    if (!isComplete) {
        return;
    }

    const Limits limits = LimitsOf(part);
    uint32 compared = 0;
    uint32 shade = 0;
    uint32 lit = 0;
    uint32 outliers = 0;
    double largest = 0.0;
    IntVec2 worst;
    for (int32 y = limits.radius; y < VirtualShadowSceneSize.y - limits.radius; ++y) {
        for (int32 x = limits.radius; x < VirtualShadowSceneSize.x - limits.radius; ++x) {
            if (!shares.IsEven(x, y, limits)) {
                continue;
            }

            const double expected = shares.At(shares.atlas, x, y);
            const double difference = math::Abs(shares.At(shares.paged, x, y) - expected);
            ++compared;
            shade += expected <= limits.shade ? 1u : 0u;
            lit += expected >= limits.lit ? 1u : 0u;
            outliers += difference > limits.tolerance ? 1u : 0u;
            if (difference > largest) {
                largest = difference;
                worst = IntVec2(x, y);
            }
        }
    }

    printf("    scene VS %s, %s light: %u pixels compared (%u shadowed, %u lit), %u beyond "
           "tolerance, largest %.3f at (%d, %d)\n",
           VirtualShadowScenePartName(part), LightName(light), compared, shade, lit, outliers,
           largest, worst.x, worst.y);
    check(shade >= limits.minimumShade && lit >= limits.minimumLit,
          "scene VS compares both shadowed and lit pixels");
    check(static_cast<double>(outliers) <= static_cast<double>(compared) * OutlierFraction,
          "scene VS virtual shadows agree with the shadow atlas away from the edges");
    if (part != VirtualShadowScenePart::Objects) {
        return;
    }

    for (uint32 object = 0; object < VirtualShadowSceneObjects; ++object) {
        const IntVec2 point = FootprintPixel(light, object);
        const uint32 counts[2] = {shares.ShadeNear(shares.atlas, point, limits.shade),
                                  shares.ShadeNear(shares.paged, point, limits.shade)};
        const bool hasShadow = counts[0] >= MinimumFootprint && counts[1] >= MinimumFootprint;
        if (!hasShadow) {
            printf("    scene VS object %u near (%d, %d): %u shadowed pixels in the atlas image, "
                   "%u in the virtual one\n",
                   object, point.x, point.y, counts[0], counts[1]);
        }

        check(hasShadow, "scene VS every object casts its shadow with both methods");
    }
}

void CheckVirtualShadowSceneVisualization(const VirtualShadowSceneVisualizations& images,
                                          VirtualShadowSceneCheck check) noexcept {
    constexpr usize Channels = 4;
    const usize pixels =
        static_cast<usize>(VirtualShadowSceneSize.x) * static_cast<usize>(VirtualShadowSceneSize.y);
    const bool isComplete = images.paged.Size() == pixels * Channels &&
                            images.atlas.Size() == images.paged.Size() &&
                            images.atlasPlain.Size() == images.paged.Size();
    check(isComplete, "scene VS visualization images are complete");
    if (!isComplete) {
        return;
    }

    // 덮은 화면은 조명한 화면과 크게 다르다. 그대로 둔 화면은 표시할 때의 반올림만큼만 다를 수
    // 있다.
    constexpr int32 CoveredDifference = 40;
    constexpr int32 Rounding = 1;
    usize covered = 0;
    usize changed = 0;
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        int32 pagedDifference = 0;
        int32 atlasDifference = 0;
        for (usize channel = 0; channel < 3; ++channel) {
            const usize at = pixel * Channels + channel;
            const int32 plain = images.atlasPlain[at];
            pagedDifference =
                math::Max(pagedDifference, math::Abs(static_cast<int32>(images.paged[at]) - plain));
            atlasDifference =
                math::Max(atlasDifference, math::Abs(static_cast<int32>(images.atlas[at]) - plain));
        }

        covered += pagedDifference >= CoveredDifference ? 1u : 0u;
        changed += atlasDifference > Rounding ? 1u : 0u;
    }

    printf("    scene VS visualization: of %zu pixels, %zu covered in the virtual shadow view and "
           "%zu changed in the atlas view\n",
           pixels, covered, changed);
    check(covered >= pixels / 2,
          "scene VS the visualization covers a view that reads virtual shadows");
    check(changed == 0, "scene VS the visualization leaves a view that reads the atlas alone");
}

} // namespace sandbox
