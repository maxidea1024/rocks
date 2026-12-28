#include "MaterialSceneLightOverlap.h"

#include "MaterialSceneSpecifiedCapture.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/StationaryLightOverlap.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

constexpr double WallDistance = 300.0;
// 화면(90도)에서 거리 1에 해당하는 화소 수다.
constexpr double PixelsPerSlope = 32.0;
// 벽 안쪽의 화소다(왼쪽 벽 기준, 오른쪽은 좌우를 뒤집는다). 왼쪽 벽은 선반이 가리는 줄을 뺀다.
constexpr int32 FirstColumn = 9;
constexpr int32 LastColumn = 24;
constexpr int32 FirstRow = 12;
constexpr int32 LastRow = 52;
constexpr int32 ShelfFirstRow = 27;
constexpr int32 ShelfLastRow = 37;
constexpr double DisplayGamma = 2.2;
constexpr double ColorTolerance = 0.004;
// 광원의 경계가 이만큼(cm) 안에 있는 화소는 견주지 않는다.
constexpr double BoundaryMargin = 0.5;

// 장면 LO의 view 사각형과, 그 화면에서 거리 1에 해당하는 화소 수다(90도).
constexpr IntVec2 FarRectMin(8, 16);
constexpr IntVec2 FarRectSize(48, 40);
constexpr double FarPixelsPerSlope = 24.0;
// 벽 안쪽의 기울기다.
constexpr double WallMinSlope = 0.27;
constexpr double WallMaxSlope = 0.7;
constexpr double WallMaxRise = 0.6;

render::RenderOverlapLight LightAt(render::RenderLightKind kind, const Vec3d& position,
                                   double radius, int32 channel) noexcept {
    render::RenderOverlapLight light;
    light.kind = kind;
    light.position = position;
    light.attenuationRadius = radius;
    light.shadowMapChannel = channel;
    return light;
}

struct OverlapLights {
    OverlapLights() noexcept {
        using Kind = render::RenderLightKind;
        // 반지름이 달라 벽 위에 수가 다른 자리들이 생긴다. 채널이 없는 것을 가운데에 두어 올릴 때
        // 채널이 있는 것이 앞으로 가는지도 본다.
        lights[0] = LightAt(Kind::Point, Vec3d(250.0, -145.0, 60.0), 130.0, 0);
        lights[1] = LightAt(Kind::Point, Vec3d(250.0, -145.0, 60.0), 110.0, 1);
        lights[2] = LightAt(Kind::Point, Vec3d(250.0, -145.0, 90.0), 75.0,
                            render::RenderNoShadowMapChannel);
        lights[3] = LightAt(Kind::Point, Vec3d(250.0, -145.0, 60.0), 90.0, 2);
        lights[4] = LightAt(Kind::Point, Vec3d(250.0, -145.0, 60.0), 70.0, 3);
        lights[5] = LightAt(Kind::Rect, Vec3d(280.0, 145.0, -120.0), 60.0,
                            render::RenderNoShadowMapChannel);
        // 벽에서 반지름 72.8 cm인 원이다.
        lights[6] = LightAt(Kind::Spot, Vec3d(100.0, 145.0, 40.0), 400.0, 1);
        lights[6].direction = Vec3d(1.0, 0.0, 0.0);
        lights[6].cosOuterConeAngle = 0.9396926f;
        lights[7].kind = Kind::Directional;
        lights[7].shadowMapChannel = 0;
    }

    render::RenderOverlapLight lights[8];
};

Vec3d PixelAt(const Array<uint8>& image, int32 x, int32 y) noexcept {
    const usize pixel = static_cast<usize>(y) * static_cast<usize>(SpecifiedCaptureSceneSize.x) +
                        static_cast<usize>(x);
    const uint16* halves = reinterpret_cast<const uint16*>(image.Data()) + pixel * 4;
    return Vec3d(static_cast<double>(platform::PlatformMath::HalfToFloat(halves[0])),
                 static_cast<double>(platform::PlatformMath::HalfToFloat(halves[1])),
                 static_cast<double>(platform::PlatformMath::HalfToFloat(halves[2])));
}

double PeakOf(const Vec3d& value) noexcept {
    return math::Max(math::Abs(value.x), math::Max(math::Abs(value.y), math::Abs(value.z)));
}

bool IsBlack(const Array<uint8>& image) noexcept {
    double peak = 0.0;
    for (int32 y = 0; y < SpecifiedCaptureSceneSize.y; ++y) {
        for (int32 x = 0; x < SpecifiedCaptureSceneSize.x; ++x) {
            peak = math::Max(peak, PeakOf(PixelAt(image, x, y)));
        }
    }

    return peak == 0.0;
}

// 화소가 벽에서 보는 자리다.
Vec3d WallPointOf(int32 x, int32 y) noexcept {
    const double halfWidth = SpecifiedCaptureSceneSize.x * 0.5;
    const double halfHeight = SpecifiedCaptureSceneSize.y * 0.5;
    return Vec3d(WallDistance, (x + 0.5 - halfWidth) / PixelsPerSlope * WallDistance,
                 (halfHeight - y - 0.5) / PixelsPerSlope * WallDistance);
}

bool SameCount(const render::StationaryLightOverlapCount& left,
               const render::StationaryLightOverlapCount& right) noexcept {
    return left.withChannel == right.withChannel && left.withoutChannel == right.withoutChannel;
}

// 이웃한 자리의 수가 다르면 광원의 경계다.
bool IsOnBoundary(const Vec3d& point, const render::StationaryLightOverlapCount& count) noexcept {
    for (const Vec3d offset : {Vec3d(0.0, BoundaryMargin, 0.0), Vec3d(0.0, -BoundaryMargin, 0.0),
                               Vec3d(0.0, 0.0, BoundaryMargin), Vec3d(0.0, 0.0, -BoundaryMargin)}) {
        if (!SameCount(
                render::CountStationaryLightOverlap(LightOverlapSceneLights(), point + offset),
                count)) {
            return true;
        }
    }

    return false;
}

Vec3d ExpectedSceneColor(const render::StationaryLightOverlapCount& count) noexcept {
    const Vec3 color = render::ReferenceStationaryLightOverlapColor(count);
    const auto scene = [](float value) noexcept {
        return platform::PlatformMath::Pow(static_cast<double>(value), DisplayGamma) *
               static_cast<double>(LightOverlapPreExposure);
    };
    return Vec3d(scene(color.x), scene(color.y), scene(color.z));
}

} // namespace

Result<void> LightOverlapWarningSink::Write(const LogEvent& event) noexcept {
    if (event.level == LogLevel::Warning &&
        event.messageTemplate.StartsWith("The scene has no stationary light overlap list")) {
        ++warnings_;
    }

    return output_.Write(event);
}

Result<void> LightOverlapWarningSink::Flush() noexcept {
    return output_.Flush();
}

Span<const render::RenderOverlapLight> LightOverlapSceneLights() noexcept {
    static const OverlapLights Scene;
    return Span<const render::RenderOverlapLight>(Scene.lights,
                                                  sizeof(Scene.lights) / sizeof(Scene.lights[0]));
}

void CheckLightOverlapScene(const Array<uint8>& empty, const Array<uint8>& emptyAgain,
                            const Array<uint8>& overlap, const Array<uint8>& drawn, uint32 warnings,
                            bool hasHoles, DecalCheck check) noexcept {
    check(IsBlack(empty) && IsBlack(emptyAgain),
          "scene LM overlap view without a light list is black");
    check(warnings == 1, "scene LM overlap view warns once that the scene has no light list");

    double error = 0.0;
    double holeLight = 0.0;
    uint32 compared = 0;
    uint32 holes = 0;
    // 광원 수의 짝마다 하나씩이다.
    constexpr uint32 MaxLights = 8;
    bool seen[MaxLights + 1][MaxLights + 1] = {};
    for (uint32 side = 0; side < 2; ++side) {
        for (int32 y = FirstRow; y < LastRow; ++y) {
            if (side == 0 && y >= ShelfFirstRow && y <= ShelfLastRow) {
                continue;
            }

            for (int32 column = FirstColumn; column < LastColumn; ++column) {
                const int32 x = side == 0 ? column : SpecifiedCaptureSceneSize.x - 1 - column;
                const Vec3d pixel = PixelAt(overlap, x, y);
                if (PeakOf(PixelAt(drawn, x, y)) == 0.0) {
                    ++holes;
                    holeLight = math::Max(holeLight, PeakOf(pixel));
                    continue;
                }

                const Vec3d point = WallPointOf(x, y);
                const render::StationaryLightOverlapCount count =
                    render::CountStationaryLightOverlap(LightOverlapSceneLights(), point);
                if (IsOnBoundary(point, count)) {
                    continue;
                }

                ++compared;
                seen[count.withChannel][count.withoutChannel] = true;
                error = math::Max(error, PeakOf(pixel - ExpectedSceneColor(count)));
            }
        }
    }

    uint32 distinct = 0;
    for (const auto& row : seen) {
        for (const bool found : row) {
            distinct += found ? 1u : 0u;
        }
    }

    printf("    scene LM light overlap: %u pixels, %u light counts, error %.5f, holes %u (%.4f), "
           "warnings %u\n",
           compared, distinct, error, holes, holeLight, warnings);
    // 모두 겹친 자리(directional과 point 다섯), directional만 있는 자리, spot과 rect의 자리다.
    check(compared > 500 && seen[5][1] && seen[1][0] && seen[2][0] && seen[1][1],
          "scene LM overlap view covers the light counts of the test");
    check(error <= ColorTolerance, "scene LM overlap view shows the CPU reference color");
    check((holes != 0) == hasHoles && holeLight == 0.0,
          "scene LM overlap view keeps the holes of a masked material black");
}

Vec3d LightOverlapFarOrigin() noexcept {
    return Vec3d(1.0e6, -5.0e5, 2.0e5);
}

render::ViewDesc MakeLightOverlapFarView(render::RenderPath path) noexcept {
    render::ViewDesc desc = MakeSpecifiedCaptureView(path);
    desc.cameraLocation = LightOverlapFarOrigin();
    desc.viewRectMin = FarRectMin;
    desc.renderSize = FarRectSize;
    desc.viewMode = render::RenderViewMode::StationaryLightOverlap;
    desc.preExposure = LightOverlapPreExposure;
    return desc;
}

bool AppendLightOverlapFarLights(Array<render::RenderOverlapLight>& out) noexcept {
    if (!out.TryAppend(LightOverlapSceneLights())) {
        return false;
    }

    for (render::RenderOverlapLight& light : out) {
        light.position = light.position + LightOverlapFarOrigin();
    }

    return true;
}

void CheckLightOverlapFarScene(const Array<Array<uint8>>& images, uint32 warnings,
                               DecalCheck check) noexcept {
    const Array<uint8>& overlap = images[0];
    double error = 0.0;
    double outside = 0.0;
    uint32 compared = 0;
    bool seesAll = false;
    bool seesSun = false;
    const Vec2d center(FarRectMin.x + FarRectSize.x * 0.5, FarRectMin.y + FarRectSize.y * 0.5);
    for (int32 y = 0; y < SpecifiedCaptureSceneSize.y; ++y) {
        for (int32 x = 0; x < SpecifiedCaptureSceneSize.x; ++x) {
            const Vec3d pixel = PixelAt(overlap, x, y);
            if (x < FarRectMin.x || x >= FarRectMin.x + FarRectSize.x || y < FarRectMin.y ||
                y >= FarRectMin.y + FarRectSize.y) {
                outside = math::Max(outside, PeakOf(pixel));
                continue;
            }

            const double right = (x + 0.5 - center.x) / FarPixelsPerSlope;
            const double up = (center.y - y - 0.5) / FarPixelsPerSlope;
            if (math::Abs(right) < WallMinSlope || math::Abs(right) > WallMaxSlope ||
                math::Abs(up) > WallMaxRise) {
                continue;
            }

            const Vec3d point(WallDistance, right * WallDistance, up * WallDistance);
            const render::StationaryLightOverlapCount count =
                render::CountStationaryLightOverlap(LightOverlapSceneLights(), point);
            if (IsOnBoundary(point, count)) {
                continue;
            }

            ++compared;
            seesAll = seesAll || (count.withChannel == 5 && count.withoutChannel == 1);
            seesSun = seesSun || (count.withChannel == 1 && count.withoutChannel == 0);
            error = math::Max(error, PeakOf(pixel - ExpectedSceneColor(count)));
        }
    }

    printf("    scene LO light overlap: %u pixels, error %.5f, outside %.4f, warnings %u\n",
           compared, error, outside, warnings);
    check(compared > 250 && seesAll && seesSun, "scene LO covers the light counts of the test");
    check(error <= ColorTolerance, "scene LO shows the CPU reference color far from the origin");
    check(outside == 0.0, "scene LO draws only its view rectangle");
    check(IsBlack(images[1]) && IsBlack(images[2]) && IsBlack(images[3]),
          "scene LO scenes without a light list are black");
    // 둘째 장면이 한 번, 목록을 거둔 첫째 장면이 한 번이다.
    check(warnings == 2, "scene LO warns once for each scene without a light list");
}

} // namespace sandbox
