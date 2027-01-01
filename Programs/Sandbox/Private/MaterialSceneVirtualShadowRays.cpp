#include "MaterialSceneVirtualShadowRays.h"

#include "MaterialSceneRadiaCommon.h"
#include "VirtualShadowTestSettings.h"

#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Platform/PlatformMath.h>
#include <Renderer/VirtualShadowDetail.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace virtual_shadow_ray_scene {

using platform::PlatformMath;

constexpr IntVec2 Size = VirtualShadowCacheSceneSize;
constexpr double CubeHalf = 50.0;
constexpr Vec3d FloorHalf(1000.0, 1000.0, 10.0);
constexpr double CameraHeight = 700.0;
constexpr double FovDegrees = 66.0;

// Penumbra와 Transmission의 광원이다. 모두 y = 0인 평면에 있어, 판의 가장자리가 만드는 그늘의
// 한가운데가 화면의 가운데 열이다.
enum BasicLight : uint32 {
    Sun,
    Point,
    Spot,
    BasicLights
};
const Vec3d ToSun = Vec3d(0.3, 0.0, 0.95).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
constexpr double LampHeight = 900.0;
constexpr double LampRadius = 5000.0;
constexpr Vec3d SunColor(3.0, 2.5, 2.0);
constexpr Vec3d LampColor(3.0e6, 2.5e6, 2.0e6);
constexpr double SpotOuterDegrees = 60.0;
constexpr double SpotInnerDegrees = 55.0;

// 반그림자의 광원 크기다. 해는 각반지름의 sin이고, 그림자만 크게 하는 배율이 따로 있다.
constexpr float SunSourceSine = 0.1f;
constexpr float SunShadowScale = 1.5f;
constexpr float LampSourceRadius = 60.0f;

constexpr double PenumbraPlateHeight = 300.0;
constexpr double TransmissionPlateHeight = 20.0;
constexpr double PlateHalfThickness = 1.0;
constexpr Vec3d PlateHalf(1500.0, 750.0, PlateHalfThickness);
// M_Subsurface의 불투명도다.
constexpr double FloorOpacity = 0.5;
constexpr double DensityScale = 0.05;

// ManyLights의 광원 열일곱은 고리에 놓인다. 상자의 그림자도 고리로 지고 이웃끼리 어긋난다.
constexpr uint32 RingLights = VirtualShadowRayMaxLights - 1;
constexpr double RingRadius = 300.0;
constexpr double RingHeight = 500.0;
constexpr Vec3d RingBoxHalf(60.0, 60.0, 10.0);
constexpr double RingBoxHeight = 150.0;
constexpr double RingColorScale = 0.25;

// 부분마다 광원 하나를 그리는 방법들이다.
constexpr VirtualShadowRayMethod PenumbraMethods[] = {
    VirtualShadowRayMethod::Unshadowed, VirtualShadowRayMethod::Rays,
    VirtualShadowRayMethod::ManyRays, VirtualShadowRayMethod::Once};
constexpr VirtualShadowRayMethod TransmissionMethods[] = {
    VirtualShadowRayMethod::Unshadowed, VirtualShadowRayMethod::Rays, VirtualShadowRayMethod::Atlas,
    VirtualShadowRayMethod::Once};
constexpr uint32 MethodCount = 4;

// ReceiverMask의 해 둘이다. 앞의 것만 받는 곳 mask를 쓴다.
constexpr float MaskSunSines[] = {0.001f,
                                  static_cast<float>(render::VirtualShadowMaxMaskSine * 1.05)};
constexpr uint32 MaskSuns = 2;
constexpr VirtualShadowRayMethod MaskMethods[] = {
    VirtualShadowRayMethod::Unshadowed, VirtualShadowRayMethod::Once, VirtualShadowRayMethod::Rays};
constexpr uint32 MaskMethodCount = 3;
// 화면의 오른쪽 절반은 기운 바닥이다. 왼쪽 절반은 반투명 판이고, 그 아래의 가는 띠들이 페이지를
// 요청한다. 띠 사이의 칸은 판의 상자만 켠다.
constexpr Vec3d SlopeHalf(1000.0, 260.0, 5.0);
constexpr Vec3d SlopeCenter(0.0, 235.0, -20.0);
constexpr double SlopeDegrees = 35.0;
constexpr Vec3d GlassHalf(1000.0, 230.0, 2.0);
constexpr Vec3d GlassCenter(0.0, -240.0, 0.0);
constexpr uint32 Strips = 9;
constexpr Vec3d StripHalf(1000.0, 3.0, 2.0);
constexpr double StripStep = 47.0;
constexpr double StripHeight = -60.0;
// 그림자를 드리우는 상자들이다. 기운 바닥의 가장 높은 곳보다 위에 있다.
constexpr uint32 BlockRows = 4;
constexpr uint32 BlockColumns = 5;
constexpr uint32 Blocks = BlockRows * BlockColumns;
constexpr Vec2d BlockStep(150.0, 170.0);
constexpr double BlockHeight = 260.0;
static_assert(2 + Strips + Blocks <= VirtualShadowRayMaxObjects);

// 가운데 띠의 행이다. 카메라에서 바닥까지의 거리가 고르다.
constexpr int32 FirstRow = 34;
constexpr int32 LastRow = 86;
constexpr double PenumbraTolerance = 0.07;
// 기본 설정은 표본이 적어 반그림자가 좁다(10.8절). 지역 광원이 더 거칠다.
constexpr double DefaultSunTolerance = 0.13;
constexpr double DefaultLampTolerance = 0.2;
constexpr double TransmissionTolerance = 0.06;
constexpr double AtlasTolerance = 0.08;
// 그늘의 가장자리에서 이만큼 떨어진 화소만 투과를 견준다(cm).
constexpr double TransmissionMargin = 40.0;
constexpr uint32 MinimumPartialColumns = 6;
constexpr uint32 MaximumHardColumns = 2;

// 두 해의 그림자를 견주는 값이다. 한 번 읽은 그림자는 같은 texel을 읽으므로 같다.
constexpr double MaskTolerance = 0.01;
// 광선은 그늘의 가장자리에서 해의 크기만큼 다르다. 둘레가 모두 이보다 어두운(밝은) 화소만 본다.
constexpr double DarkShare = 0.05;

constexpr double SumTolerance = 0.015;
constexpr double SumOutliers = 0.005;
// 둘레의 밝기가 이 비율 안에서 고른 화소만 합을 견준다.
constexpr double Evenness = 0.08;

double HalfWidthTangent() noexcept {
    return PlatformMath::Tan(math::DegreesToRadians(FovDegrees * 0.5));
}

// 화면의 x에서 보이는 바닥의 월드 y다(cm).
double FloorY(int32 x) noexcept {
    const double half = Size.x * 0.5;
    return (x + 0.5 - half) / half * HalfWidthTangent() * CameraHeight;
}

double FloorX(int32 y) noexcept {
    const double half = Size.x * 0.5;
    return (Size.y * 0.5 - y - 0.5) / half * HalfWidthTangent() * CameraHeight;
}

// 원판의 중심에서 offset(반지름 단위)만큼 떨어진 직선의 안쪽 넓이의 비율이다.
double DiscShare(double offset) noexcept {
    const double at = math::Clamp(offset, -1.0, 1.0);
    const double side = math::Sqrt(1.0 - at * at);
    return 0.5 + (at * side + PlatformMath::Atan2(at, side)) / math::Pi<double>;
}

// 바닥의 월드 y에서 광원의 보이는 비율이다. 점과 판의 가장자리를 지나는 평면이 광원을 자른다.
double PenumbraShare(uint32 light, double y) noexcept {
    constexpr double Height = PenumbraPlateHeight;
    const double length = math::Sqrt(Height * Height + y * y);
    if (light == Sun) {
        return DiscShare(ToSun.z * y / length /
                         static_cast<double>(SunSourceSine * SunShadowScale));
    }

    return DiscShare((LampHeight - Height) * y / length / static_cast<double>(LampSourceRadius));
}

// 투과하는 바닥에서 판까지의 거리로 구한 그림자 값이다. 광선은 화면 광선의 길이만큼 나아간 곳에서
// 떠난다.
double TransmissionShare(uint32 light, double x, double y) noexcept {
    const Vec3d ground(x, y, 0.0);
    const Vec3d toLight =
        light == Sun ? ToSun
                     : (Vec3d(0.0, 0.0, LampHeight) - ground).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
    const double distance = (TransmissionPlateHeight + PlateHalfThickness) / toLight.z;
    const double pushed = static_cast<double>(render::VirtualShadowSettings{}.screenRayLength) *
                          CameraHeight * HalfWidthTangent() * Size.y / Size.x;
    const double density = -DensityScale * PlatformMath::Log(1.0 - FloorOpacity);
    return PlatformMath::Exp(-2.0 * density * math::Max(distance - pushed, 0.0));
}

Mat4d Place(const Vec3d& half, const Vec3d& center) noexcept {
    return Mat4d::Scale(half * (1.0 / CubeHalf)) * Mat4d::Translation(center);
}

Mat4d PlateOf(VirtualShadowRayPart part) noexcept {
    if (part == VirtualShadowRayPart::ManyLights) {
        return Place(RingBoxHalf, Vec3d(0.0, 0.0, RingBoxHeight));
    }

    const double height =
        part == VirtualShadowRayPart::Penumbra ? PenumbraPlateHeight : TransmissionPlateHeight;
    return Place(PlateHalf, Vec3d(0.0, -PlateHalf.y, height));
}

VirtualShadowRayObject MaskObjectOf(uint32 index) noexcept {
    if (index == 0) {
        const Mat4d turn = MakeRotation(
            Quatd::FromUnitAxisAngle(Vec3d(1.0, 0.0, 0.0), math::DegreesToRadians(SlopeDegrees)));
        return {Mat4d::Scale(SlopeHalf * (1.0 / CubeHalf)) * turn * Mat4d::Translation(SlopeCenter),
                VirtualShadowRayRole::Floor};
    }

    if (index == 1) {
        return {Place(GlassHalf, GlassCenter), VirtualShadowRayRole::Translucent};
    }

    index -= 2;
    if (index < Strips) {
        return {Place(StripHalf, Vec3d(0.0, -StripStep * (index + 1), StripHeight)),
                VirtualShadowRayRole::Floor};
    }

    index -= Strips;
    const uint32 row = index % BlockRows;
    const uint32 column = index / BlockRows;
    // 크기와 높이를 조금씩 다르게 한다.
    const double size = 14.0 + 5.0 * static_cast<double>((index * 3) % 5);
    const Vec3d center((row - (BlockRows - 1) * 0.5) * BlockStep.x + 20.0 * (column % 2),
                       (column - (BlockColumns - 1) * 0.5) * BlockStep.y + 15.0 * (row % 3),
                       BlockHeight + 9.0 * static_cast<double>(index % 4));
    return {Place(Vec3d(size, size * 1.4, 8.0), center), VirtualShadowRayRole::Caster};
}

const char* LightName(uint32 light) noexcept {
    constexpr const char* Names[BasicLights] = {"directional", "point", "spot"};
    return Names[light];
}

// light째 광원을 method째 방법으로 그린 그림의 번호다. 첫 그림은 광원이 없다.
constexpr uint32 ImageOf(uint32 light, uint32 method) noexcept {
    return 1 + light * MethodCount + method;
}

// 가운데 띠에서 열마다 평균한 몫이다.
double ColumnShare(const VirtualShadowRayImages& images, uint32 image, uint32 open,
                   int32 x) noexcept {
    double shadowed = 0.0;
    double full = 0.0;
    for (int32 y = FirstRow; y < LastRow; ++y) {
        shadowed += images.Light(image, x, y);
        full += images.Light(open, x, y);
    }

    return full > 0.0 ? shadowed / full : -1.0;
}

void CheckPenumbra(const VirtualShadowRayImages& images, VirtualShadowRayCheck check) noexcept {
    for (uint32 light = 0; light < BasicLights; ++light) {
        const uint32 open = ImageOf(light, 0);
        const double tolerances[2] = {light == Sun ? DefaultSunTolerance : DefaultLampTolerance,
                                      PenumbraTolerance};
        uint32 partial = 0;
        uint32 hard = 0;
        double largest[2] = {};
        double hardError = 0.0;
        for (int32 x = 0; x < Size.x; ++x) {
            const double y = FloorY(x);
            const double expected = PenumbraShare(light, y);
            partial += expected > 0.1 && expected < 0.9 ? 1u : 0u;
            for (uint32 index = 0; index < 2; ++index) {
                const double share = ColumnShare(images, ImageOf(light, 1 + index), open, x);
                largest[index] = math::Max(largest[index], math::Abs(share - expected));
            }

            // 한 번 읽은 그림자는 가장자리가 번지지 않는다.
            const double once = ColumnShare(images, ImageOf(light, 3), open, x);
            hard += once > 0.05 && once < 0.95 ? 1u : 0u;
            if (math::Abs(y) > 15.0) {
                hardError = math::Max(hardError, math::Abs(once - (y > 0.0 ? 1.0 : 0.0)));
            }
        }

        printf("    scene VS penumbra, %s light: %u partly lit columns, largest error %.3f with "
               "the default rays and %.3f with 32, %u soft columns without rays\n",
               LightName(light), partial, largest[0], largest[1], hard);
        check(partial >= MinimumPartialColumns, "scene VS sees a wide penumbra");
        check(largest[0] <= tolerances[0],
              "scene VS default shadow rays follow the visible part of the light");
        check(largest[1] <= tolerances[1],
              "scene VS many shadow rays match the visible part of the light");
        check(hard <= MaximumHardColumns && hardError <= 0.02,
              "scene VS shadows without rays have a hard edge");
    }
}

void CheckTransmission(const VirtualShadowRayImages& images, VirtualShadowRayCheck check) noexcept {
    for (uint32 light = 0; light < BasicLights; ++light) {
        const uint32 open = ImageOf(light, 0);
        double rayError = 0.0;
        double atlasError = 0.0;
        double litError = 0.0;
        double thinnest = 1.0;
        bool isLit = true;
        for (int32 x = 0; x < Size.x; ++x) {
            const double floorY = FloorY(x);
            if (math::Abs(floorY) < TransmissionMargin) {
                continue;
            }

            for (int32 y = FirstRow; y < LastRow; ++y) {
                const double full = images.Light(open, x, y);
                isLit = isLit && full > 0.0;
                double shares[3] = {};
                for (uint32 index = 0; isLit && index < 3; ++index) {
                    shares[index] = images.Light(ImageOf(light, 1 + index), x, y) / full;
                }

                if (floorY > 0.0) {
                    litError = math::Max(litError, math::Abs(shares[0] - 1.0));
                    continue;
                }

                const double expected = TransmissionShare(light, FloorX(y), floorY);
                rayError = math::Max(rayError, math::Abs(shares[0] - expected));
                atlasError = math::Max(atlasError, math::Abs(shares[2] - shares[1]));
                thinnest = math::Min(thinnest, shares[0]);
            }
        }

        printf("    scene VS transmission, %s light: %.3f of the light at least comes through, "
               "largest error %.3f, %.3f against the atlas without rays\n",
               LightName(light), thinnest, rayError, atlasError);
        check(isLit && litError <= 0.02, "scene VS lights the open half of a translucent floor");
        check(rayError <= TransmissionTolerance && thinnest > 0.1,
              "scene VS light through a surface fades with the squared transmittance");
        check(atlasError <= AtlasTolerance,
              "scene VS transmission without rays agrees with the shadow atlas");
    }
}

void CheckManyLights(const VirtualShadowRayImages& images, VirtualShadowRayCheck check) noexcept {
    constexpr uint32 All = VirtualShadowRayMaxLights + 1;
    double peak = 0.0;
    for (int32 y = 0; y < Size.y; ++y) {
        for (int32 x = 0; x < Size.x; ++x) {
            peak = math::Max(peak, images.Light(All, x, y));
        }
    }

    uint32 compared = 0;
    uint32 shadowed = 0;
    uint32 wrong = 0;
    double largest = 0.0;
    for (int32 y = 1; y < Size.y - 1; ++y) {
        for (int32 x = 1; x < Size.x - 1; ++x) {
            // 광원 하나라도 그늘의 가장자리면 잡음이 자리마다 달라 합이 같지 않다.
            bool isEven = true;
            bool hasShade = false;
            double sum = 0.0;
            for (uint32 image = 1; isEven && image < All; ++image) {
                const double center = images.Light(image, x, y);
                double low = center;
                double high = center;
                for (int32 row = y - 1; row <= y + 1; ++row) {
                    for (int32 column = x - 1; column <= x + 1; ++column) {
                        const double value = images.Light(image, column, row);
                        low = math::Min(low, value);
                        high = math::Max(high, value);
                    }
                }

                isEven = high - low <= high * Evenness;
                hasShade = hasShade || high <= 0.0;
                sum += center;
            }

            if (!isEven) {
                continue;
            }

            const double error = math::Abs(images.Light(All, x, y) - sum) / peak;
            ++compared;
            shadowed += hasShade ? 1u : 0u;
            wrong += error <= SumTolerance ? 0u : 1u;
            largest = math::Max(largest, error);
        }
    }

    printf("    scene VS many lights: %u pixels compared, %u in a shadow, %u differ from the sum "
           "of the lights, largest %.3f of the peak\n",
           compared, shadowed, wrong, largest);
    const uint32 pixels = static_cast<uint32>(Size.x * Size.y);
    check(peak > 0.0 && compared * 10 >= pixels * 3 && shadowed * 10 >= pixels,
          "scene VS compares enough lit and shadowed pixels with many lights");
    check(static_cast<double>(wrong) <= static_cast<double>(compared) * SumOutliers,
          "scene VS every light keeps its own shadow when the screen mask is full");
}

// 해와 방법마다의 그림이다. 첫 그림은 광원이 없다.
constexpr uint32 MaskImageOf(uint32 sun, uint32 method) noexcept {
    return 1 + sun * MaskMethodCount + method;
}

void CheckReceiverMask(const VirtualShadowRayImages& images, VirtualShadowRayCheck check) noexcept {
    // 해마다 그림자 없는 그림으로 나눈다. 해의 크기가 바꾸는 반사가 함께 지워진다.
    const auto shareOf = [&images](uint32 sun, uint32 method, int32 x, int32 y) noexcept {
        const double open = images.Light(MaskImageOf(sun, 0), x, y);
        return open > 0.0 ? images.Light(MaskImageOf(sun, method), x, y) / open : 1.0;
    };
    // 화면의 절반(반투명 판, 기운 바닥)마다의 화소 수다.
    uint32 shaded[2] = {};
    uint32 inner[2] = {};
    uint32 wrong = 0;
    uint32 wrongRays = 0;
    double largest = 0.0;
    for (int32 y = 1; y < Size.y - 1; ++y) {
        for (int32 x = 1; x < Size.x - 1; ++x) {
            const uint32 half = x * 2 < Size.x ? 0u : 1u;
            const double expected = shareOf(1, 1, x, y);
            const double error = math::Abs(shareOf(0, 1, x, y) - expected);
            shaded[half] += expected < 0.5 ? 1u : 0u;
            wrong += error > MaskTolerance ? 1u : 0u;
            largest = math::Max(largest, error);
            double low = 1.0;
            double high = 0.0;
            for (int32 row = y - 1; row <= y + 1; ++row) {
                for (int32 column = x - 1; column <= x + 1; ++column) {
                    const double share = shareOf(1, 2, column, row);
                    low = math::Min(low, share);
                    high = math::Max(high, share);
                }
            }

            const double rays = shareOf(0, 2, x, y);
            const bool isDark = high < DarkShare;
            const bool isLit = low > 1.0 - DarkShare;
            inner[half] += isDark ? 1u : 0u;
            wrongRays += (isDark && rays > 0.5) || (isLit && rays < 0.5) ? 1u : 0u;
        }
    }

    printf("    scene VS receiver mask: %u + %u shaded pixels, %u differ from the shadows without "
           "the mask, largest %.3f; with rays %u + %u in the dark, %u wrong\n",
           shaded[0], shaded[1], wrong, largest, inner[0], inner[1], wrongRays);
    const uint32 minimum = static_cast<uint32>(Size.x * Size.y) / 100;
    check(shaded[0] >= minimum && shaded[1] >= minimum && inner[0] + inner[1] >= minimum,
          "scene VS sees shadows on a slope and on a translucent plate");
    check(wrong == 0, "scene VS the receiver mask keeps each shadow that is read once");
    check(wrongRays == 0, "scene VS the receiver mask keeps each shadow that rays read");
}

} // namespace virtual_shadow_ray_scene

const char* VirtualShadowRayPartName(VirtualShadowRayPart part) noexcept {
    constexpr const char* Names[VirtualShadowRayParts] = {"penumbra", "transmission", "many lights",
                                                          "receiver mask"};
    return Names[static_cast<usize>(part)];
}

uint32 VirtualShadowRayImageCount(VirtualShadowRayPart part) noexcept {
    using namespace virtual_shadow_ray_scene;
    switch (part) {
    case VirtualShadowRayPart::ManyLights:
        return 2 + VirtualShadowRayMaxLights;
    case VirtualShadowRayPart::ReceiverMask:
        return 1 + MaskSuns * MaskMethodCount;
    default:
        return 1 + BasicLights * MethodCount;
    }
}

VirtualShadowRayImage VirtualShadowRayImageOf(VirtualShadowRayPart part, uint32 index) noexcept {
    using namespace virtual_shadow_ray_scene;
    VirtualShadowRayImage image;
    if (index == 0) {
        return image;
    }

    if (part == VirtualShadowRayPart::ManyLights) {
        const bool isAll = index > VirtualShadowRayMaxLights;
        image.firstLight = isAll ? 0u : index - 1;
        image.lightCount = isAll ? VirtualShadowRayMaxLights : 1u;
        image.method = VirtualShadowRayMethod::Rays;
        return image;
    }

    if (part == VirtualShadowRayPart::ReceiverMask) {
        image.firstLight = (index - 1) / MaskMethodCount;
        image.lightCount = 1;
        image.method = MaskMethods[(index - 1) % MaskMethodCount];
        return image;
    }

    const uint32 method = (index - 1) % MethodCount;
    image.firstLight = (index - 1) / MethodCount;
    image.lightCount = 1;
    image.method = part == VirtualShadowRayPart::Penumbra ? PenumbraMethods[method]
                                                          : TransmissionMethods[method];
    return image;
}

uint32 VirtualShadowRayObjectCount(VirtualShadowRayPart part) noexcept {
    using namespace virtual_shadow_ray_scene;
    return part == VirtualShadowRayPart::ReceiverMask ? 2 + Strips + Blocks : 2;
}

VirtualShadowRayObject VirtualShadowRayObjectOf(VirtualShadowRayPart part, uint32 index) noexcept {
    using namespace virtual_shadow_ray_scene;
    if (part == VirtualShadowRayPart::ReceiverMask) {
        return MaskObjectOf(index);
    }

    if (index == 0) {
        return {Place(FloorHalf, Vec3d(0.0, 0.0, -FloorHalf.z)), VirtualShadowRayRole::Floor};
    }

    return {PlateOf(part), VirtualShadowRayRole::Caster};
}

render::RenderLightDesc VirtualShadowRayLight(VirtualShadowRayPart part, uint32 light,
                                              VirtualShadowRayMethod method) noexcept {
    using namespace virtual_shadow_ray_scene;
    const bool isRing = part == VirtualShadowRayPart::ManyLights;
    const bool isWide = part == VirtualShadowRayPart::Penumbra;
    render::RenderLightDesc desc;
    desc.castShadows = method != VirtualShadowRayMethod::Unshadowed;
    desc.rayShadow = render::RenderRayShadowMode::Disabled;
    const bool isMask = part == VirtualShadowRayPart::ReceiverMask;
    if (light == Sun || isMask) {
        desc.kind = render::RenderLightKind::Directional;
        desc.direction = ToSun;
        desc.tangent = radia_test::RadiaLightTangent(desc.direction);
        desc.color = SunColor;
        desc.sourceRadius = isWide ? SunSourceSine : 0.0f;
        desc.shadowSourceAngleFactor = isWide ? SunShadowScale : 1.0f;
        if (isMask) {
            desc.sourceRadius = MaskSunSines[light];
        }

        return desc;
    }

    desc.kind =
        !isRing && light == Point ? render::RenderLightKind::Point : render::RenderLightKind::Spot;
    desc.color = LampColor;
    desc.attenuationRadius = LampRadius;
    desc.position = Vec3d(0.0, 0.0, LampHeight);
    desc.sourceRadius = isWide ? LampSourceRadius : 0.0f;
    if (isRing) {
        const double turn = static_cast<double>(light - 1) / static_cast<double>(RingLights) *
                            (math::Pi<double> * 2.0);
        desc.position = Vec3d(PlatformMath::Cos(turn) * RingRadius,
                              PlatformMath::Sin(turn) * RingRadius, RingHeight);
        // 밝기가 같으면 그림자가 옆 광원의 것과 바뀌어도 합이 같다.
        desc.color = LampColor * (RingColorScale * (1.0 + 2.0 * ((light - 1) % 3)));
    }

    if (desc.kind == render::RenderLightKind::Spot) {
        desc.direction = desc.position.NormalizedOr(Vec3d(0.0, 0.0, 1.0));
        desc.tangent = radia_test::RadiaLightTangent(desc.direction);
        const float outer =
            static_cast<float>(PlatformMath::Cos(math::DegreesToRadians(SpotOuterDegrees)));
        const float inner =
            static_cast<float>(PlatformMath::Cos(math::DegreesToRadians(SpotInnerDegrees)));
        desc.cosOuterCone = outer;
        desc.invCosConeDifference = 1.0f / (inner - outer);
    }

    return desc;
}

render::ViewDesc MakeVirtualShadowRayView(uint32 image) noexcept {
    using namespace virtual_shadow_ray_scene;
    render::ViewDesc view = radia_test::MakeRadiaSceneView(Size);
    view.id = render::ViewId{SlotHandle{0, image + 1}};
    view.cameraLocation = Vec3d(0.0, 0.0, CameraHeight);
    view.cameraRotation = Rotator<double>(-90.0, 0.0, 0.0);
    view.horizontalFov = math::DegreesToRadians(FovDegrees);
    view.renderPath = render::RenderPath::Deferred;
    return view;
}

render::RendererSystemSettings VirtualShadowRaySettings(VirtualShadowRayMethod method) noexcept {
    render::RendererSystemSettings settings;
    settings.virtualShadows = PlainVirtualShadowSettings();
    render::VirtualShadowSettings& shadows = settings.virtualShadows;
    shadows.enabled = method != VirtualShadowRayMethod::Atlas;
    if (method == VirtualShadowRayMethod::Once) {
        shadows.directionalRays.rays = 0;
        shadows.localRays.rays = 0;
    } else if (method == VirtualShadowRayMethod::ManyRays) {
        shadows.directionalRays = {32, 32};
        shadows.localRays = {32, 32};
    }

    return settings;
}

bool VirtualShadowRayImages::Add(const VirtualShadowCacheImage& image) noexcept {
    using namespace virtual_shadow_ray_scene;
    const usize first = values_.Size();
    if (!values_.TryResize(first + static_cast<usize>(Size.x) * static_cast<usize>(Size.y))) {
        return false;
    }

    usize at = first;
    for (int32 y = 0; y < Size.y; ++y) {
        for (int32 x = 0; x < Size.x; ++x) {
            values_[at++] = image.At(x, y, 0) + image.At(x, y, 1) + image.At(x, y, 2);
        }
    }

    return true;
}

uint32 VirtualShadowRayImages::Count() const noexcept {
    using namespace virtual_shadow_ray_scene;
    return static_cast<uint32>(values_.Size() /
                               (static_cast<usize>(Size.x) * static_cast<usize>(Size.y)));
}

double VirtualShadowRayImages::Light(uint32 index, int32 x, int32 y) const noexcept {
    return math::Max(At(index, x, y) - At(0, x, y), 0.0);
}

double VirtualShadowRayImages::At(uint32 index, int32 x, int32 y) const noexcept {
    using namespace virtual_shadow_ray_scene;
    const usize pixel = static_cast<usize>(y) * static_cast<usize>(Size.x) + static_cast<usize>(x);
    return static_cast<double>(
        values_[index * static_cast<usize>(Size.x) * static_cast<usize>(Size.y) + pixel]);
}

void CheckVirtualShadowRays(VirtualShadowRayPart part, const VirtualShadowRayImages& images,
                            VirtualShadowRayCheck check) noexcept {
    using namespace virtual_shadow_ray_scene;
    const bool isComplete = images.Count() == VirtualShadowRayImageCount(part);
    check(isComplete, "scene VS shadow ray images are complete");
    if (!isComplete) {
        return;
    }

    switch (part) {
    case VirtualShadowRayPart::Penumbra:
        CheckPenumbra(images, check);
        break;
    case VirtualShadowRayPart::Transmission:
        CheckTransmission(images, check);
        break;
    case VirtualShadowRayPart::ReceiverMask:
        CheckReceiverMask(images, check);
        break;
    default:
        CheckManyLights(images, check);
        break;
    }
}

} // namespace sandbox
