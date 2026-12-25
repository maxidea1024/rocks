#include "MaterialSceneRadiaRough.h"

#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Renderer/SkyLight.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

using radia_test::PixelColor;
using radia_test::RadiaCameraRays;
using radia_test::RadiaFaceSum;
using radia_test::RadiaSceneObjects;
using radia_test::RadiaSceneRoughness;
using radia_test::RadiaSurfaceHit;

constexpr uint32 RoughPixelStep = 6;
// probe의 칸과 줄인 격자가 lobe를 넓히고, 밝은 빛을 눌러서 섞는다. 물체마다의 평균은 가깝다.
constexpr double RoughAverageTolerance = 0.35;
constexpr double RoughPixelTolerance = 0.8;
constexpr uint32 RoughWrongShare = 10;

// 반각이 first, second이고 축이 apart(라디안)만큼 벌어진 두 원뿔이 겹치는 정도다.
double ConeOverlap(double first, double second, double apart) noexcept {
    const double inside = math::Abs(first - second);
    const double t = 1.0 - math::Clamp((apart - inside) / (first + second - inside), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

} // namespace

void CheckRadiaRoughReflection(const render::ViewDesc& view, const Array<uint8>& gather,
                               const radia_test::RadiaSceneLight& light,
                               RadiaRoughCheckFn check) noexcept {
    const RadiaCameraRays rays(view, view.renderSize);
    const uint32 width = static_cast<uint32>(view.renderSize.x);
    const uint32 height = static_cast<uint32>(view.renderSize.y);
    const usize first = usize{width} * height * radia_test::RadiaGatherImageRoughRow;
    RadiaFaceSum faces[RadiaSceneObjects];
    uint32 count = 0;
    uint32 wrong = 0;
    for (uint32 row = RoughPixelStep / 2; row < height; row += RoughPixelStep) {
        for (uint32 column = RoughPixelStep / 2; column < width; column += RoughPixelStep) {
            const Vec3d direction = rays.DirectionOf(column, row);
            const RadiaSurfaceHit hit = radia_test::TraceObjects(view.cameraLocation, direction);
            if (!hit.found || !radia_test::IsClearHit(hit, view.cameraLocation, direction)) {
                continue;
            }

            const uint32 index = row * width + column;
            const Vec3d expected = radia_test::ReflectedRadiance(
                hit, direction * -1.0, RadiaSceneRoughness, index + 1, light);
            const Vec3d value = PixelColor(gather, first + index);
            faces[hit.object].Add(value, expected);
            ++count;
            wrong += radia_test::LargestRelativeError(value, expected, 0.05) > RoughPixelTolerance
                         ? 1u
                         : 0u;
        }
    }

    printf("        rough reflections: %u pixels, %u far from the path tracer\n", count, wrong);
    check(count > 0 && wrong * RoughWrongShare <= count,
          "scene RG the rough reflection is close to the path tracer at most pixels");
    for (uint32 object = 0; object < RadiaSceneObjects; ++object) {
        const Vec3d value = faces[object].AverageValue();
        const Vec3d expected = faces[object].AverageExpected();
        const double error = radia_test::LargestRelativeError(value, expected, 0.02);
        printf("        %s reflects (%.3f, %.3f, %.3f), path tracer (%.3f, %.3f, %.3f), error "
               "%.3f\n",
               radia_test::RadiaObjectName(object), value.x, value.y, value.z, expected.x,
               expected.y, expected.z, error);
        check(error <= RoughAverageTolerance,
              "scene RG the average rough reflection follows the path tracer");
    }
}

Vec3d RadiaRoughContribution(const Vec3d& radiance, const Vec3d& normal, const Vec3d& toCamera,
                             const Vec3d* openDirection) noexcept {
    const double facing = math::Clamp(Dot(normal, toCamera), 0.0, 1.0);
    const Vec2 split = render::PreintegratedGfSample(static_cast<float>(facing),
                                                     static_cast<float>(RadiaSceneRoughness));
    const Vec3d f0 = radia_test::LitConstantSpecular();
    // F90은 F0의 초록이 0.02보다 크면 1이다.
    const double edge = math::Clamp(f0.y * 50.0, 0.0, 1.0) * static_cast<double>(split.y);
    const Vec3d reflectance = f0 * static_cast<double>(split.x) + Vec3d::Splat(edge);
    double visibility = 1.0;
    if (openDirection != nullptr) {
        // 거친 표면의 반사는 거울 방향보다 법선 쪽에 모인다.
        const double alpha = RadiaSceneRoughness * RadiaSceneRoughness;
        const Vec3d mirror = normal * (2.0 * facing) - toCamera;
        const double toMirror = (1.0 - alpha) * (math::Sqrt(1.0 - alpha) + alpha);
        const Vec3d reflection = normal * (1.0 - toMirror) + mirror * toMirror;
        const double open = openDirection->Length();
        const double cosine = Dot(*openDirection, reflection) / math::Max(open, 1.0e-3);
        const double openAngle = math::Clamp(open, 0.0, 1.0) * math::Pi<double>;
        visibility = ConeOverlap(RadiaSceneRoughness * math::Pi<double>, openAngle,
                                 math::Acos(math::Clamp(cosine, -1.0, 1.0))) *
                     math::Clamp((openAngle - 0.1) / 0.2, 0.0, 1.0);
    }

    return Vec3d(radiance.x * reflectance.x, radiance.y * reflectance.y,
                 radiance.z * reflectance.z) *
           visibility;
}

} // namespace sandbox
