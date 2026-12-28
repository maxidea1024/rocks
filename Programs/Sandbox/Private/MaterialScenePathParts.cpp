#include "MaterialScenePathParts.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

#include "MaterialScenePathSmoke.h"
#include "MaterialScenePathVolume.h"
#include "MaterialScenePathVolumeLit.h"
#include "MaterialSceneRadiaCommon.h"

using namespace rocks;

namespace sandbox {

namespace {

constexpr uint32 MirrorPixelStep = 2;
constexpr uint32 MirrorMinimumPixels = 40;
// M_SsrMirror의 색이다(금속).
constexpr double MirrorPartReflectance = 0.9;
// 비친 광선을 이만큼 흩어도 만나는 것이 같은 픽셀만 견준다. 거울의 lobe와 픽셀의 폭보다 넓다.
constexpr double MirrorSpread = 0.08;
// 비친 방향이 해에서 이보다 먼 픽셀만 견준다(cosine).
constexpr double MirrorSunCosine = 0.9;
constexpr double MirrorSkyTolerance = 0.05;
constexpr double MirrorBlackLimit = 0.02;

} // namespace

PathMirrorView PathMirroredOf(const Vec3d& position, const Vec3d& direction) noexcept {
    uint32 found = 0;
    uint32 rays = 0;
    for (const double x : {-MirrorSpread, 0.0, MirrorSpread}) {
        for (const double y : {-MirrorSpread, 0.0, MirrorSpread}) {
            const Vec3d spread = (direction + Vec3d(x, y, 0.0)).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
            found +=
                radia_test::TraceObjects(position + Vec3d(0.0, 0.0, 0.01), spread).found ? 1u : 0u;
            ++rays;
        }
    }

    return found == 0 ? PathMirrorView::Sky
                      : (found == rays ? PathMirrorView::Object : PathMirrorView::Mixed);
}

double PathMirrorReflectanceOf(const Vec3d& direction) noexcept {
    const double grazing = platform::PlatformMath::Pow(1.0 - direction.z, 5.0);
    return math::Lerp(MirrorPartReflectance, 1.0, grazing);
}

render::PostPathTracingParts PathPartsOf(PathTracingSceneContent content) noexcept {
    render::PostPathTracingParts parts;
    switch (content) {
    case PathTracingSceneContent::DirectDiffuse:
        parts.emissive = parts.specular = false;
        break;
    case PathTracingSceneContent::DirectSpecular:
        parts.emissive = parts.diffuse = false;
        break;
    case PathTracingSceneContent::DirectOnly:
        parts.indirectDiffuse = parts.indirectSpecular = false;
        break;
    case PathTracingSceneContent::BouncedOnly:
        parts.emissive = parts.diffuse = parts.specular = false;
        break;
    case PathTracingSceneContent::DiffuseBounces:
        parts.indirectSpecular = false;
        break;
    default:
        break;
    }

    return parts;
}

bool PathPartsKeepBouncedEmission(PathTracingSceneContent content) noexcept {
    // 볼륨이나 판에서 산란한 광선이 만난 바닥의 빛은 답에 없다.
    return content != PathTracingSceneContent::BouncedOnly && !PathSceneHasFog(content) &&
           !PathSceneHasAtmosphere(content) && !PathSceneHasSmoke(content) &&
           !PathSceneHasVolumeLitPlates(content);
}

void CheckPathMirrorWithoutBounces(const PathTracingSceneReadback& run,
                                   PathTracingSceneCheckFn check) noexcept {
    const render::ViewDesc view =
        MakePathTracingSceneView(PathTracingSceneContent::DiffuseBounces, {});
    const radia_test::RadiaCameraRays rays(view, PathTracingSceneSize);
    const uint32 width = static_cast<uint32>(PathTracingSceneSize.x);
    const uint32 height = static_cast<uint32>(PathTracingSceneSize.y);
    const Vec3d sky(PathTracingSceneSky());
    uint32 skies = 0;
    uint32 objects = 0;
    double skyError = 0.0;
    double brightest = 0.0;
    for (uint32 row = MirrorPixelStep / 2; row < height; row += MirrorPixelStep) {
        for (uint32 column = MirrorPixelStep / 2; column < width; column += MirrorPixelStep) {
            const Vec3d direction = rays.DirectionOf(column, row);
            const radia_test::RadiaSurfaceHit hit =
                radia_test::TraceObjects(view.cameraLocation, direction);
            const Vec3d mirrored(direction.x, direction.y, -direction.z);
            if (!hit.found || hit.object != radia_test::RadiaSceneFloor ||
                !radia_test::IsClearHit(hit, view.cameraLocation, direction) ||
                Dot(mirrored, radia_test::RadiaSceneToSun()) > MirrorSunCosine) {
                continue;
            }

            const Vec3d value = radia_test::PixelColor(run.Of(PathTracingSceneImage::Full),
                                                       usize{row} * width + column);
            const PathMirrorView seen = PathMirroredOf(hit.position, mirrored);
            if (seen == PathMirrorView::Sky) {
                const Vec3d expected = sky * PathMirrorReflectanceOf(mirrored);
                skyError =
                    math::Max(skyError, radia_test::LargestRelativeError(value, expected, 0.05));
                ++skies;
            } else if (seen == PathMirrorView::Object) {
                brightest = math::Max(brightest, value.MaxComponent());
                ++objects;
            }
        }
    }

    printf("        %u pixels mirror the sky (worst error %.4f), %u mirror an object (brightest "
           "%.4f)\n",
           skies, skyError, objects, brightest);
    check(skies >= MirrorMinimumPixels && skyError <= MirrorSkyTolerance,
          "scene PA a mirror keeps the direct light of the sky without specular bounces");
    check(objects >= MirrorMinimumPixels && brightest <= MirrorBlackLimit,
          "scene PA a mirror shows objects black without specular bounces");
}

} // namespace sandbox
