#include "MaterialSceneSimpleElements.h"

#include <Core/Math/Color.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector4.h>
#include <stdio.h>
#include <string.h>

// 장면 X(단순 요소 일반 경로 — Docs/Design/Renderer 39.5a절 RS13a) 요소·CPU 참조다.
namespace sandbox {

namespace {

using rocks::render::RenderSimpleColor;
using rocks::render::RenderSimpleLine;
using rocks::render::RenderSimplePoint;

constexpr rocks::uint32 SimpleRed = RenderSimpleColor(230, 30, 30);
constexpr rocks::uint32 SimpleGreen = RenderSimpleColor(30, 220, 40);
constexpr rocks::uint32 SimpleBlue = RenderSimpleColor(40, 60, 235);
constexpr rocks::uint32 SimpleYellow = RenderSimpleColor(240, 220, 20);
constexpr rocks::uint32 SimpleMagenta = RenderSimpleColor(220, 30, 210);
// 두께 5 선과 크기 6 점이다.
constexpr float SimpleThickLine = 5.0f;
constexpr float SimplePointSize = 6.0f;

const RenderSimpleLine WorldLines[] = {
    // 상자 뒤(가운데 |y| < 80이 가려진다).
    {rocks::Vec3d(500.0, -120.0, 10.0), rocks::Vec3d(500.0, 120.0, 10.0), SimpleRed, 0.0f},
    // 상자 앞.
    {rocks::Vec3d(300.0, -120.0, -20.0), rocks::Vec3d(300.0, 120.0, -20.0), SimpleGreen, 0.0f},
    // 상자 앞 두께 5.
    {rocks::Vec3d(300.0, -120.0, 30.0), rocks::Vec3d(300.0, 120.0, 30.0), SimpleBlue,
     SimpleThickLine}};
const RenderSimplePoint WorldPoints[] = {
    {rocks::Vec3d(300.0, 80.0, 0.0), SimpleMagenta, SimplePointSize}};
const RenderSimpleLine ForegroundLines[] = {
    // 상자 뒤지만 Foreground라 늘 보인다.
    {rocks::Vec3d(500.0, -120.0, -10.0), rocks::Vec3d(500.0, 120.0, -10.0), SimpleYellow, 0.0f}};

// 선 위 표본 매개변수다(가림 경계 |y| = 80에서 6 픽셀 넘게 떨어진다).
constexpr double SampleParameters[] = {0.05, 0.25, 0.5, 0.75, 0.95};
// 장면 색 허용 오차(선형)다.
constexpr double SimpleColorTolerance = 0.02;
// 1픽셀 선은 래스터 규칙으로 한 픽셀 어긋날 수 있어 이웃(반경 1)을 본다.
constexpr rocks::int32 SimpleNeighborhood = 1;
// 두께·크기 안쪽·바깥쪽 거리(픽셀)다.
constexpr rocks::int32 ThickInside = 2;
constexpr rocks::int32 ThickOutside = 4;
constexpr rocks::int32 PointInside = 2;
constexpr rocks::int32 PointOutside = 5;
constexpr rocks::uint32 ChannelBits = 8;

// sRGB 8비트 색의 채널 하나를 선형 값으로 바꾼다(Core 정확 decode — 셰이더 SrgbToLinear와 같은 식).
double ChannelOf(rocks::uint32 color, rocks::uint32 channel) noexcept {
    const rocks::Color encoded(static_cast<rocks::uint8>(color & 0xFFu),
                               static_cast<rocks::uint8>((color >> ChannelBits) & 0xFFu),
                               static_cast<rocks::uint8>((color >> (2 * ChannelBits)) & 0xFFu));
    const rocks::LinearColor linear = rocks::LinearColor::FromSRGB(encoded);
    return channel == 0 ? linear.r : channel == 1 ? linear.g : linear.b;
}

double HalfAt(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

// 픽셀 (x, y)가 color(선형)인가다(밖은 거짓).
bool PixelIs(const rocks::Array<rocks::uint8>& image, rocks::IntVec2 size, rocks::int32 x,
             rocks::int32 y, rocks::uint32 color) noexcept {
    if (x < 0 || y < 0 || x >= size.x || y >= size.y) {
        return false;
    }

    const rocks::usize pixel = static_cast<rocks::usize>(y) * size.x + x;
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        if (rocks::math::Abs(HalfAt(image, pixel * 4 + channel) - ChannelOf(color, channel)) >
            SimpleColorTolerance) {
            return false;
        }
    }

    return true;
}

bool NeighborhoodHas(const rocks::Array<rocks::uint8>& image, rocks::IntVec2 size, rocks::int32 x,
                     rocks::int32 y, rocks::uint32 color) noexcept {
    for (rocks::int32 dy = -SimpleNeighborhood; dy <= SimpleNeighborhood; ++dy) {
        for (rocks::int32 dx = -SimpleNeighborhood; dx <= SimpleNeighborhood; ++dx) {
            if (PixelIs(image, size, x + dx, y + dy, color)) {
                return true;
            }
        }
    }

    return false;
}

// world 점의 픽셀이다(viewport — y 아래).
rocks::IntVec2 PixelOf(const rocks::render::RenderView& view, const rocks::Vec3d& world) noexcept {
    const rocks::Vec3d relative = world - view.cameraLocation;
    const rocks::Vec4d clip = view.translatedWorldToClip.TransformVector4(
        rocks::Vec4d(relative.x, relative.y, relative.z, 1.0));
    const double x = (clip.x / clip.w * 0.5 + 0.5) * view.renderSize.x + view.viewRectMin.x;
    const double y = (clip.y / clip.w * -0.5 + 0.5) * view.renderSize.y + view.viewRectMin.y;
    return rocks::IntVec2(static_cast<rocks::int32>(rocks::math::Floor(x)),
                          static_cast<rocks::int32>(rocks::math::Floor(y)));
}

// 카메라 → 점 광선이 점 앞에서 상자에 닿는가다(slab).
bool OccludedByCube(const rocks::Vec3d& camera, const rocks::Vec3d& point) noexcept {
    const rocks::Vec3d direction = point - camera;
    double near = 0.0;
    double far = 1.0;
    const double origin[3] = {camera.x, camera.y, camera.z};
    const double delta[3] = {direction.x, direction.y, direction.z};
    const double center[3] = {SimpleSceneCubeCenter.x, SimpleSceneCubeCenter.y,
                              SimpleSceneCubeCenter.z};
    for (int axis = 0; axis < 3; ++axis) {
        const double low = center[axis] - SimpleSceneCubeHalf;
        const double high = center[axis] + SimpleSceneCubeHalf;
        if (rocks::math::Abs(delta[axis]) < 1.0e-12) {
            if (origin[axis] < low || origin[axis] > high) {
                return false;
            }

            continue;
        }

        double t0 = (low - origin[axis]) / delta[axis];
        double t1 = (high - origin[axis]) / delta[axis];
        if (t0 > t1) {
            const double swap = t0;
            t0 = t1;
            t1 = swap;
        }

        near = rocks::math::Max(near, t0);
        far = rocks::math::Min(far, t1);
    }

    return near < far && near < 1.0;
}

} // namespace

rocks::Span<const rocks::render::RenderSimpleLine> SimpleSceneWorldLines() noexcept {
    return WorldLines;
}

rocks::Span<const rocks::render::RenderSimplePoint> SimpleSceneWorldPoints() noexcept {
    return WorldPoints;
}

rocks::Span<const rocks::render::RenderSimpleLine> SimpleSceneForegroundLines() noexcept {
    return ForegroundLines;
}

void CheckSimpleScene(const SimpleSceneReadback& run, SimpleSceneCheck check) noexcept {
    check(run.present, "scene X reads back");
    if (!run.present) {
        return;
    }

    const char* const names[2] = {"Forward+", "Deferred"};
    for (rocks::uint32 path = 0; path < 2; ++path) {
        const rocks::render::RenderView& view = path == 0 ? run.forwardView : run.deferredView;
        const rocks::Array<rocks::uint8>& image = path == 0 ? run.forwardColor : run.deferredColor;
        rocks::uint32 visible = 0;
        rocks::uint32 occluded = 0;
        rocks::uint32 mismatches = 0;
        const auto checkLine = [&](const RenderSimpleLine& line, bool foreground) noexcept {
            for (const double t : SampleParameters) {
                const rocks::Vec3d point = line.start + (line.end - line.start) * t;
                const rocks::IntVec2 pixel = PixelOf(view, point);
                const bool hidden = !foreground && OccludedByCube(view.cameraLocation, point);
                const bool drawn = NeighborhoodHas(image, run.size, pixel.x, pixel.y, line.color);
                visible += hidden ? 0u : 1u;
                occluded += hidden ? 1u : 0u;
                if (drawn == hidden) {
                    if (mismatches < 4) {
                        printf("    scene X %s line sample (%.0f, %.0f, %.0f) at (%d, %d): %s\n",
                               names[path], point.x, point.y, point.z, pixel.x, pixel.y,
                               hidden ? "drawn though occluded" : "missing");
                    }

                    ++mismatches;
                }
            }
        };
        for (const RenderSimpleLine& line : WorldLines) {
            checkLine(line, false);
        }

        for (const RenderSimpleLine& line : ForegroundLines) {
            checkLine(line, true);
        }

        // 두께 5 선(가로 — 화면 수직은 y): 가운데에서 ±2 픽셀은 선 색, ±4 픽셀은 아니다.
        const RenderSimpleLine& thick = WorldLines[2];
        const rocks::IntVec2 center = PixelOf(view, (thick.start + thick.end) * 0.5);
        const bool thickInside =
            PixelIs(image, run.size, center.x, center.y - ThickInside, thick.color) &&
            PixelIs(image, run.size, center.x, center.y + ThickInside, thick.color);
        const bool thickOutside =
            !PixelIs(image, run.size, center.x, center.y - ThickOutside, thick.color) &&
            !PixelIs(image, run.size, center.x, center.y + ThickOutside, thick.color);
        // 점(크기 6): 가운데 ±2 픽셀은 점 색, ±5 픽셀은 아니다.
        const RenderSimplePoint& point = WorldPoints[0];
        const rocks::IntVec2 dot = PixelOf(view, point.position);
        const bool pointInside =
            PixelIs(image, run.size, dot.x - PointInside, dot.y - PointInside, point.color) &&
            PixelIs(image, run.size, dot.x + PointInside, dot.y + PointInside, point.color);
        const bool pointOutside =
            !PixelIs(image, run.size, dot.x - PointOutside, dot.y, point.color) &&
            !PixelIs(image, run.size, dot.x + PointOutside, dot.y, point.color);
        printf("    scene X %s: visible samples %u, occluded samples %u, mismatches %u, thick %s, "
               "point %s\n",
               names[path], visible, occluded, mismatches,
               thickInside && thickOutside ? "ok" : "wrong",
               pointInside && pointOutside ? "ok" : "wrong");
        check(visible >= 15 && occluded >= 3 && mismatches == 0,
              "scene X simple element lines are occluded by scene depth (World) or drawn on top "
              "(Foreground)");
        check(thickInside && thickOutside, "scene X thick simple element line has its width");
        check(pointInside && pointOutside, "scene X simple element point has its size");
    }
}

} // namespace sandbox
