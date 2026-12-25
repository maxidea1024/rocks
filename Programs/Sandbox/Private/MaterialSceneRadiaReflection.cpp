#include "MaterialSceneRadiaReflection.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

using radia_test::PixelAlpha;
using radia_test::PixelColor;
using radia_test::RadiaCameraRays;
using radia_test::RadiaFaceSum;
using radia_test::RadiaSceneObjects;
using radia_test::RadiaSurfaceHit;

constexpr uint32 ReflectionPixelStep = 6;
constexpr double ReflectionAverageTolerance = 0.25;
// 화면에서 맞은 빛은 표면의 거친 반사(색의 15%쯤)를 담지 않는다.
constexpr double ReflectionScreenAverageTolerance = 0.35;
constexpr double ReflectionPixelTolerance = 0.7;
constexpr uint32 ReflectionWrongShare = 10;
constexpr double ReflectionShadowMargin = 20.0;
// 이력이 이어진 화소는 이보다 많이 센다. 처음 드러난 화소는 1이다.
constexpr double ReflectionKeptFrames = 1.5;
// 물체의 번호다(바닥, 벽, 상자).
constexpr uint32 ReflectionBox = 2;

// 거울 방향으로 본 자리가 가장자리와 그림자의 경계에서 멀다.
bool SeesClearSurface(const RadiaSurfaceHit& hit, const Vec3d& direction) noexcept {
    const Vec3d mirrored = direction - hit.normal * (2.0 * Dot(direction, hit.normal));
    const Vec3d start = hit.position + hit.normal * 0.01;
    const RadiaSurfaceHit seen = radia_test::TraceObjects(start, mirrored);
    // 거울 바닥은 광선이 떠나는 물체라 IsClearHit가 늘 가깝다고 본다. 만난 면만 본다.
    return seen.found && seen.object != hit.object && radia_test::IsClearSurface(seen) &&
           radia_test::ShadeOf(seen, ReflectionShadowMargin) != radia_test::RadiaShade::Unknown;
}

} // namespace

void CheckRadiaReflection(const render::ViewDesc& view, const Array<uint8>& layer,
                          const radia_test::RadiaSceneLight& light,
                          RadiaReflectionSurfaces surfaces, RadiaReflectionCheckFn check) noexcept {
    const bool mirror = surfaces == RadiaReflectionSurfaces::MirrorFloor;
    const double roughness =
        mirror ? radia_test::RadiaSceneMirrorRoughness : radia_test::RadiaSceneRoughness;
    const RadiaCameraRays rays(view, view.renderSize);
    const uint32 width = static_cast<uint32>(view.renderSize.x);
    const uint32 height = static_cast<uint32>(view.renderSize.y);
    RadiaFaceSum faces[RadiaSceneObjects];
    // 상자의 보이는 세 면(x, y, z축)이다.
    RadiaFaceSum boxFaces[3];
    uint32 count = 0;
    uint32 wrong = 0;
    uint32 uncovered = 0;
    for (uint32 row = ReflectionPixelStep / 2; row < height; row += ReflectionPixelStep) {
        for (uint32 column = ReflectionPixelStep / 2; column < width;
             column += ReflectionPixelStep) {
            const uint32 index = row * width + column;
            const Vec3d direction = rays.DirectionOf(column, row);
            const RadiaSurfaceHit hit = radia_test::TraceObjects(view.cameraLocation, direction);
            if (!hit.found || !radia_test::IsClearHit(hit, view.cameraLocation, direction)) {
                continue;
            }

            // 상한이 1이라 모든 표면을 추적한다.
            uncovered += PixelAlpha(layer, index) < 1.0 ? 1u : 0u;
            if (mirror &&
                (hit.object != radia_test::RadiaSceneFloor || !SeesClearSurface(hit, direction))) {
                continue;
            }

            const Vec3d expected =
                radia_test::ReflectedRadiance(hit, direction * -1.0, roughness, index + 1, light);
            const Vec3d value = PixelColor(layer, index);
            faces[hit.object].Add(value, expected);
            if (hit.object == ReflectionBox) {
                const uint32 axis = hit.normal.x != 0.0 ? 0u : (hit.normal.y != 0.0 ? 1u : 2u);
                boxFaces[axis].Add(value, expected);
            }

            ++count;
            wrong +=
                radia_test::LargestRelativeError(value, expected, 0.05) > ReflectionPixelTolerance
                    ? 1u
                    : 0u;
        }
    }

    printf("        traced reflections: %u pixels, %u far from the path tracer, %u not traced\n",
           count, wrong, uncovered);
    for (uint32 axis = 0; axis < 3; ++axis) {
        printf("        box side %u reflects %.3f in %u pixels, path tracer %.3f\n", axis,
               boxFaces[axis].AverageValue().x, boxFaces[axis].count,
               boxFaces[axis].AverageExpected().x);
    }

    check(uncovered == 0, "scene RG traces the reflection of every surface");
    check(count > 0 && wrong * ReflectionWrongShare <= count,
          "scene RG the traced reflection is close to the path tracer at most pixels");
    for (uint32 object = 0; object < RadiaSceneObjects; ++object) {
        const RadiaFaceSum& face = faces[object];
        if (mirror && object != radia_test::RadiaSceneFloor) {
            continue;
        }

        const Vec3d value = face.AverageValue();
        const Vec3d expected = face.AverageExpected();
        const double error = radia_test::LargestRelativeError(value, expected, 0.02);
        printf("        %s reflects (%.3f, %.3f, %.3f) in %u pixels, path tracer (%.3f, %.3f, "
               "%.3f), error %.3f\n",
               radia_test::RadiaObjectName(object), value.x, value.y, value.z, face.count,
               expected.x, expected.y, expected.z, error);
        const double tolerance = view.post.radia.reflectionScreenTraces
                                     ? ReflectionScreenAverageTolerance
                                     : ReflectionAverageTolerance;
        check(face.count > 4 && error <= tolerance,
              "scene RG the average traced reflection follows the path tracer");
    }
}

void CheckRadiaReflectionFrames(const render::ViewDesc& view, const Array<uint8>& frames,
                                RadiaReflectionCheckFn check) noexcept {
    const RadiaCameraRays rays(view, view.renderSize);
    const uint32 width = static_cast<uint32>(view.renderSize.x);
    const uint32 height = static_cast<uint32>(view.renderSize.y);
    const uint16* halves = reinterpret_cast<const uint16*>(frames.Data());
    uint32 surface = 0;
    uint32 kept = 0;
    uint32 skipped = 0;
    for (uint32 row = 0; row < height; ++row) {
        for (uint32 column = 0; column < width; ++column) {
            const Vec3d direction = rays.DirectionOf(column, row);
            if (!radia_test::TraceObjects(view.cameraLocation, direction).found) {
                continue;
            }

            const double count = static_cast<double>(
                platform::PlatformMath::HalfToFloat(halves[usize{row} * width + column]));
            ++surface;
            kept += count > ReflectionKeptFrames ? 1u : 0u;
            skipped += count <= 0.0 ? 1u : 0u;
        }
    }

    printf("        reflection history: %u surface pixels, %u kept, %u without a reflection\n",
           surface, kept, skipped);
    // 물체의 가장자리에서만 CPU와 GPU의 표면이 다를 수 있다.
    check(skipped * 50 <= surface, "scene RG counts the reflection frames of the surfaces");
    check(kept < surface && kept * 4 > surface * 3,
          "scene RG the reflection history follows the surfaces when the camera moves");
}

} // namespace sandbox
