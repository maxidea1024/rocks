#include "MaterialScenePathDenoiser.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/SceneGpuFrame.h>
#include <stdio.h>

#include "MaterialScenePathParts.h"
#include "MaterialSceneRadiaCommon.h"

using namespace rocks;

namespace sandbox {

namespace {

TraceScopeName PathSceneDenoisePassName("Sandbox.PathSceneDenoise");

constexpr uint32 GuidePixelStep = 2;
constexpr uint32 GuideMinimumPixels = 40;
// 표면이 하나뿐인 픽셀의 값은 표본마다 같다.
constexpr double GuideTolerance = 0.02;
// 거울에 비친 것은 경로를 끝내는 확률 때문에 표본마다 다르다.
constexpr double GuideMirroredTolerance = 0.2;
constexpr double GuideMirroredAverageTolerance = 0.04;
// 하늘을 비춘 거울의 광선이 PathMirroredOf가 본 폭 밖의 물체로 빠지는 확률의 상한이다. GGX의 법선이
// t보다 기울 확률은 α² ÷ (α² + t²)다. M_SsrMirror의 거칠기 0.05는 α가 0.0025이고, t는 그 폭 0.08의
// 반이다.
constexpr double GuideTailShare = 0.004;
// 한 픽셀에서 그렇게 빠지는 표본의 수다. 표본 64개에서 5개 이상 빠지는 픽셀은 백만 개에 일곱이다.
constexpr double GuideTailSamples = 4.0;

// 안내 그림 하나를 결과로 복사한다.
class PathSceneDenoiser final : public render::PathTracingDenoiser {
public:
    PathSceneDenoiser(bool normal, uint32& calls) noexcept : normal_(normal), calls_(&calls) {
    }

    Result<void> AddPasses(const render::SceneGpuFrame& frame,
                           const render::PathTracingDenoiserInputs& inputs) noexcept override {
        ++*calls_;
        const render::GraphTexture source = normal_ ? inputs.normal : inputs.albedo;
        const render::GraphTexture output = inputs.output;
        render::GraphPassAccesses accesses(frame.graph);
        accesses.Texture(source, graphics::ResourceAccess::CopySource)
            .Texture(output, graphics::ResourceAccess::CopyDestination);
        auto added = frame.graph.AddPass(
            PathSceneDenoisePassName, render::GraphPassKind::Copy, render::GraphPassFlags::None,
            accesses, [source, output](render::GraphPassContext& pass) noexcept {
                auto copied =
                    pass.Commands().CopyTexture(pass.Texture(output), pass.Texture(source));
                if (!copied) {
                    printf("        the denoiser of scene PA could not copy a guide\n");
                }
            });
        return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

private:
    bool normal_;
    uint32* calls_;
};

// 한 무리의 픽셀에서 잰 가장 큰 오차와 평균이다.
struct GuideGroup {
    uint32 count = 0;
    double worst = 0.0;
    Vec3d sum = Vec3d::Zero();

    void Add(const Vec3d& difference) noexcept {
        worst = math::Max(worst, difference.Length());
        sum = sum + difference;
        ++count;
    }

    double Average() const noexcept {
        return (sum * (1.0 / math::Max(count, 1u))).Length();
    }
};

} // namespace

bool PathSceneIsDenoised(PathTracingSceneContent content) noexcept {
    return content == PathTracingSceneContent::DenoisedAlbedo ||
           content == PathTracingSceneContent::DenoisedNormal;
}

Result<UniquePtr<render::PathTracingDenoiser>>
MakePathSceneDenoiser(Allocator& allocator, PathTracingSceneContent content,
                      uint32& calls) noexcept {
    using Out = Result<UniquePtr<render::PathTracingDenoiser>>;
    auto made = UniquePtr<PathSceneDenoiser>::TryMake(
        allocator, content == PathTracingSceneContent::DenoisedNormal, calls);
    return made ? Out::Success(UniquePtr<render::PathTracingDenoiser>(Move(made.Value())))
                : Out::Failure(made.Error());
}

void CheckPathDenoised(PathTracingSceneContent content, const PathTracingSceneReadback& run,
                       PathTracingSceneCheckFn check) noexcept {
    const bool normals = content == PathTracingSceneContent::DenoisedNormal;
    const render::ViewDesc view = MakePathTracingSceneView(content, {});
    const radia_test::RadiaCameraRays rays(view, PathTracingSceneSize);
    const uint32 width = static_cast<uint32>(PathTracingSceneSize.x);
    const uint32 height = static_cast<uint32>(PathTracingSceneSize.y);
    const Vec3d albedo = radia_test::LitConstantDiffuse() + radia_test::LitConstantSpecular();
    GuideGroup objects;
    GuideGroup skies;
    GuideGroup mirrored;
    for (uint32 row = GuidePixelStep / 2; row < height; row += GuidePixelStep) {
        for (uint32 column = GuidePixelStep / 2; column < width; column += GuidePixelStep) {
            const Vec3d direction = rays.DirectionOf(column, row);
            const radia_test::RadiaSurfaceHit hit =
                radia_test::TraceObjects(view.cameraLocation, direction);
            if (!hit.found || !radia_test::IsClearHit(hit, view.cameraLocation, direction)) {
                continue;
            }

            const Vec3d value = radia_test::PixelColor(run.Of(PathTracingSceneImage::Full),
                                                       usize{row} * width + column);
            if (hit.object != radia_test::RadiaSceneFloor) {
                objects.Add(value - (normals ? hit.normal : albedo));
                continue;
            }

            // 매끈한 거울은 자기 법선을 담고 색은 담지 않는다. 비친 물체의 색은 거울의 반사율만큼
            // 담긴다.
            const Vec3d toMirrored(direction.x, direction.y, -direction.z);
            const PathMirrorView seen = PathMirroredOf(hit.position, toMirrored);
            if (seen == PathMirrorView::Sky) {
                skies.Add(value - (normals ? hit.normal : Vec3d::Zero()));
            } else if (seen == PathMirrorView::Object && !normals) {
                mirrored.Add(value - albedo * PathMirrorReflectanceOf(toMirrored));
            }
        }
    }

    printf("        denoised %u times; %u object pixels off by %.4f, %u mirrored sky by %.4f "
           "(average %.4f), %u mirrored objects by %.4f (average %.4f)\n",
           run.denoises, objects.count, objects.worst, skies.count, skies.worst, skies.Average(),
           mirrored.count, mirrored.worst, mirrored.Average());
    check(run.denoises == 1, "scene PA the denoiser runs once, after the last sample");
    check(objects.count >= GuideMinimumPixels && objects.worst <= GuideTolerance,
          normals ? "scene PA the normal guide holds the normals of the surfaces"
                  : "scene PA the albedo guide holds the colors of the surfaces");
    // 표본 하나가 바꾸는 가장 큰 양이다. 색은 1까지고 법선은 반대쪽을 볼 수 있다.
    const double largest = normals ? 2.0 : 1.0;
    const double skyTolerance =
        GuideTolerance + GuideTailSamples * largest / view.post.pathTracing.samplesPerPixel;
    check(skies.count >= GuideMinimumPixels && skies.worst <= skyTolerance &&
              skies.Average() <= GuideTailShare * largest,
          normals ? "scene PA the normal guide holds the normal of the mirror"
                  : "scene PA the albedo guide leaves out the color of a smooth mirror");
    if (!normals) {
        check(mirrored.count >= GuideMinimumPixels && mirrored.worst <= GuideMirroredTolerance &&
                  mirrored.Average() <= GuideMirroredAverageTolerance,
              "scene PA the albedo guide holds the surfaces that a mirror shows");
    }
}

} // namespace sandbox
