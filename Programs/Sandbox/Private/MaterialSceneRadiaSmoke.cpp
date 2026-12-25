#include "MaterialSceneRadiaSmoke.h"

#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

#include "MaterialSceneRadiaCommon.h"

using namespace rocks;

namespace sandbox {

namespace {

using radia_test::LargestRelativeError;
using radia_test::PixelColor;
using radia_test::RadiaCameraRays;
using radia_test::RadiaFaceSum;
using radia_test::RadiaSurfaceHit;

// M_VolumeConstant의 소멸(local 단위마다)과 albedo다.
constexpr double SmokeExtinction = 0.002;
const Vec3d SmokeAlbedo(0.8, 0.6, 0.4);
// 상자의 한쪽 끝에서 다른 끝까지 광학 깊이가 1쯤인 local 크기다.
constexpr double SmokeLocalHalf = 256.0;
constexpr int32 SmokeResolution = 16;
constexpr double CubeHalf = 50.0;

constexpr uint32 SmokePixelStep = 4;
constexpr uint32 SmokeSteps = 64;
constexpr double SmokeAverageTolerance = 0.15;
constexpr double SmokePixelTolerance = 0.4;
constexpr uint32 SmokeWrongShare = 10;

// 볼륨이 차지하는 상자다.
struct SmokeBox {
    Vec3d center = Vec3d::Zero();
    double half = 0.0;
};

SmokeBox BoxOfSmoke() noexcept {
    const Mat4d transform = radia_test::RadiaSceneTransform(radia_test::RadiaSceneTranslucentBox);
    return SmokeBox{transform.GetTranslation(), transform.At(0, 0) * CubeHalf};
}

// 광선이 상자를 지나는 구간이다. 지나지 않으면 leave가 enter보다 크지 않다.
struct SmokeSpan {
    double enter = 0.0;
    double leave = 0.0;
};

SmokeSpan SpanOf(const SmokeBox& box, const Vec3d& start, const Vec3d& direction) noexcept {
    SmokeSpan span{0.0, 1.0e9};
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double offset = box.center[axis] - start[axis];
        if (math::Abs(direction[axis]) < 1.0e-9) {
            if (math::Abs(offset) > box.half) {
                return SmokeSpan{};
            }

            continue;
        }

        const double first = (offset - box.half) / direction[axis];
        const double second = (offset + box.half) / direction[axis];
        span.enter = math::Max(span.enter, math::Min(first, second));
        span.leave = math::Min(span.leave, math::Max(first, second));
    }

    return span;
}

// 가림 볼륨의 CPU 답이다. 셰이더처럼 칸의 가운데에서 구한 값을 섞는다.
class SmokeOcclusion {
public:
    explicit SmokeOcclusion(const render::HeterogeneousVolumeSettings& settings) noexcept {
        const render::RenderHeterogeneousVolumeDesc desc =
            RadiaSmokeVolume(render::RenderMaterialId{});
        const double worldPerLocal = BoxOfSmoke().half / SmokeLocalHalf;
        render::HeterogeneousVolumeReferenceShadow shadow;
        shadow.stepSize = settings.shadowStepSize;
        shadow.stepFactor = desc.shadowStepFactor;
        shadow.resolution = desc.voxelResolution;
        render::HeterogeneousVolumeAmbientOcclusionRays rays =
            render::HeterogeneousVolumeAmbientOcclusionRaysOf(settings);
        rays.distance = static_cast<float>(rays.distance / worldPerLocal);
        const float extinction = static_cast<float>(SmokeExtinction);
        size_ = math::Min(
            render::HeterogeneousVolumeAmbientOcclusionResolution(desc, settings, 0.0f).x, MaxSize);
        for (int32 index = 0; index < size_ * size_ * size_; ++index) {
            const auto center = [this](int32 cell) noexcept {
                return static_cast<float>(((cell + 0.5) / size_ * 2.0 - 1.0) * SmokeLocalHalf);
            };
            const Vec3 position(center(index % size_), center(index / size_ % size_),
                                center(index / (size_ * size_)));
            open_[index] = render::HeterogeneousVolumeReferenceAmbientOcclusion(
                position, desc.localBoundsOrigin, desc.localBoundsExtent,
                Vec3(extinction, extinction, extinction), shadow, rays);
        }
    }

    // at은 상자 안의 자리([−1, 1])다.
    double Sample(const Vec3d& at) const noexcept {
        int32 lower[3];
        double between[3];
        for (uint32 axis = 0; axis < 3; ++axis) {
            const double position =
                math::Clamp((at[axis] * 0.5 + 0.5) * size_ - 0.5, 0.0, size_ - 1.0);
            lower[axis] = static_cast<int32>(position);
            between[axis] = position - lower[axis];
        }

        double sum = 0.0;
        for (uint32 corner = 0; corner < 8; ++corner) {
            int32 cell[3];
            double weight = 1.0;
            for (uint32 axis = 0; axis < 3; ++axis) {
                const bool upper = ((corner >> axis) & 1u) != 0;
                cell[axis] = math::Min(lower[axis] + (upper ? 1 : 0), size_ - 1);
                weight *= upper ? between[axis] : 1.0 - between[axis];
            }

            sum += weight * open_[(cell[2] * size_ + cell[1]) * size_ + cell[0]];
        }

        return sum;
    }

private:
    static constexpr int32 MaxSize = 8;

    int32 size_ = 0;
    double open_[MaxSize * MaxSize * MaxSize] = {};
};

const char* SmokeName(RadiaTranslucencyCase kind) noexcept {
    switch (kind) {
    case RadiaTranslucencyCase::SmokeCache:
        return "in the lighting cache";
    case RadiaTranslucencyCase::SmokeSamples:
        return "at every sample";
    default:
        return "at every sample, occluded";
    }
}

} // namespace

render::RenderHeterogeneousVolumeDesc RadiaSmokeVolume(render::RenderMaterialId material) noexcept {
    const SmokeBox box = BoxOfSmoke();
    const double worldPerLocal = box.half / SmokeLocalHalf;
    const float half = static_cast<float>(SmokeLocalHalf);
    render::RenderHeterogeneousVolumeDesc desc;
    desc.localToWorld = Mat4d::Scale(Vec3d(worldPerLocal, worldPerLocal, worldPerLocal)) *
                        Mat4d::Translation(box.center);
    desc.localBoundsOrigin = Vec3(0.0f, 0.0f, 0.0f);
    desc.localBoundsExtent = Vec3(half, half, half);
    desc.voxelResolution = IntVec3(SmokeResolution, SmokeResolution, SmokeResolution);
    desc.pivotAtCentroid = true;
    desc.minimumVoxelSize = static_cast<float>(box.half * 2.0 / SmokeResolution);
    desc.material = material;
    desc.visible = true;
    return desc;
}

render::HeterogeneousVolumeSettings RadiaSmokeSettings(RadiaTranslucencyCase kind) noexcept {
    render::HeterogeneousVolumeSettings settings;
    if (!RadiaTranslucencyHasSmoke(kind)) {
        return settings;
    }

    // step의 자리를 CPU와 같게 한다.
    settings.jitter = false;
    settings.continuousLod = false;
    settings.indirectLighting = RadiaTranslucencyLightsSmoke(kind) ? 1.0f : 0.0f;
    settings.indirectLightingMode =
        static_cast<int32>(kind == RadiaTranslucencyCase::SmokeCache
                               ? render::HeterogeneousVolumeIndirectLighting::LightingCache
                               : render::HeterogeneousVolumeIndirectLighting::SingleScattering);
    settings.ambientOcclusion = kind == RadiaTranslucencyCase::SmokeOccluded;
    return settings;
}

void CheckRadiaSmoke(RadiaTranslucencyCase kind, const render::ViewDesc& view,
                     const RadiaTranslucencyImages& images,
                     const radia_test::RadiaVolumeImage& volume,
                     RadiaTranslucencyCheckFn check) noexcept {
    const RadiaCameraRays rays(view, view.renderSize);
    const Vec3d forward = view.cameraRotation.ToQuaternion().RotateVector(Vec3d(1.0, 0.0, 0.0));
    const SmokeBox box = BoxOfSmoke();
    const double localPerWorld = SmokeLocalHalf / box.half;
    const bool occluded = kind == RadiaTranslucencyCase::SmokeOccluded;
    const SmokeOcclusion occlusion(RadiaSmokeSettings(kind));
    const uint32 columns = static_cast<uint32>(view.renderSize.x);
    const uint32 rows = static_cast<uint32>(view.renderSize.y);
    RadiaFaceSum sum;
    uint32 wrong = 0;
    double openSum = 0.0;
    for (uint32 row = 0; row < rows; row += SmokePixelStep) {
        for (uint32 column = 0; column < columns; column += SmokePixelStep) {
            const Vec3d direction = rays.DirectionOf(column, row);
            const SmokeSpan span = SpanOf(box, view.cameraLocation, direction);
            const RadiaSurfaceHit behind = radia_test::TraceObjects(view.cameraLocation, direction);
            // 모서리를 스치는 화소와 볼륨 안에서 표면을 만나는 화소는 뺀다.
            if (span.leave - span.enter < box.half ||
                (behind.found && behind.distance < span.leave)) {
                continue;
            }

            const double cosine = Dot(direction, forward);
            const double step = (span.leave - span.enter) / SmokeSteps;
            Vec3d expected = Vec3d::Zero();
            double openAlong = 0.0;
            for (uint32 index = 0; index < SmokeSteps; ++index) {
                const double inside = (index + 0.5) * step;
                const double distance = span.enter + inside;
                const Vec3d position = view.cameraLocation + direction * distance;
                const double open =
                    occluded ? occlusion.Sample((position - box.center) * (1.0 / box.half)) : 1.0;
                const double reached =
                    platform::PlatformMath::Exp(-SmokeExtinction * inside * localPerWorld);
                const Vec3d light = volume.OnRay(column, row, distance * cosine).average;
                expected =
                    expected + light * (open * SmokeExtinction * step * localPerWorld * reached);
                openAlong += open / SmokeSteps;
            }

            expected = Vec3d(expected.x * SmokeAlbedo.x, expected.y * SmokeAlbedo.y,
                             expected.z * SmokeAlbedo.z);
            const uint32 index = row * columns + column;
            const Vec3d value =
                PixelColor(images.color, index) - PixelColor(images.previous, index);
            sum.Add(value, expected);
            openSum += openAlong;
            wrong += LargestRelativeError(value, expected, 0.02) > SmokePixelTolerance ? 1u : 0u;
        }
    }

    const Vec3d value = sum.AverageValue();
    const Vec3d expected = sum.AverageExpected();
    const double error = LargestRelativeError(value, expected, 0.005);
    printf("        smoke lit %s: %u pixels, %u far from the volume, (%.4f, %.4f, %.4f), volume "
           "(%.4f, %.4f, %.4f), error %.3f, open %.3f\n",
           SmokeName(kind), sum.count, wrong, value.x, value.y, value.z, expected.x, expected.y,
           expected.z, error, openSum / math::Max(sum.count, 1u));
    check(sum.count > 30 && wrong * SmokeWrongShare <= sum.count,
          "scene RG the smoke scatters the light of the volume at most pixels");
    check(error <= SmokeAverageTolerance, "scene RG the average smoke follows the volume");
}

} // namespace sandbox
