#include "PlantLightScene.h"

#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>
#include <Task/ParallelFor.h>

namespace rocks::plant {

namespace {

constexpr uint32 MaxLightBounces = 3;
// 면에 부딪칠 때마다 쌓이는 빛이다.
constexpr double LightPerBounce = 0.1;
// 하늘은 이 높이(방향의 z)에서 가장 밝고, 낮은 쪽으로 가며 어두워져 DimHeight에서 DimLight다.
constexpr double BrightHeight = 0.85;
constexpr double DimHeight = 0.1;
constexpr double DimLight = 0.1;
// 설정의 기본값들이 전제하는 배율이다(UE와 같다).
constexpr double AverageLight = 0.674108;
// 되비친 광선이 같은 면을 다시 맞지 않게 띄우는 거리(cm)다.
constexpr double BounceOffset = 1.0e-3;
// 눈이 이만큼(cm) 안의 면에 있으면 면에 꼭 놓인 것이다.
constexpr double RestingDistance = 1.0e-3;
// 광선 64개의 합은 꼭 0이 아니라 평균의 길이가 0.003쯤이다. 그보다 짧으면 서로 지워진 것이다. 한
// 방향만 열렸을 때의 길이(1 ÷ 63)보다는 짧아야 한다.
constexpr double ShortestLightMean = 1.0e-2;
// 이만큼의 눈마다 취소를 본다.
constexpr usize BudsPerLightBatch = 16;

// 공 위에 고르게 놓은 방향들이다. 위쪽부터 차례다.
struct LightDirections {
    Vec3d rays[PlantLightField::RayCount];

    LightDirections() noexcept {
        // 피보나치 나선이다: 높이는 같은 간격이고 한 점마다 황금각(π의 이 배수)을 돈다. 첫 광선은
        // 꼭 위쪽이다. 기울어 있으면 트인 곳의 식물이 모두 그 쪽으로 기운다.
        const double turn = 3.0 - math::Sqrt(5.0);
        for (uint32 index = 0; index < PlantLightField::RayCount; ++index) {
            const double z = 1.0 - 2.0 * index / (PlantLightField::RayCount - 1);
            const double across = math::Sqrt(math::Max(1.0 - z * z, 0.0));
            const double angle = turn * index;
            rays[index] = Vec3d(across * deterministic::CosPi(angle),
                                across * deterministic::SinPi(angle), z);
        }
    }
};

const LightDirections& SharedLightDirections() noexcept {
    static const LightDirections directions;
    return directions;
}

double SkyLight(double height) noexcept {
    if (height >= BrightHeight) {
        return 1.0;
    }

    const double share =
        (math::Clamp(height, DimHeight, 1.0) - DimHeight) / (BrightHeight - DimHeight);
    return DimLight + share * (1.0 - DimLight);
}

struct LightRay {
    uint32 hits = 0;
    double light = 0.0;
    // 하늘로 나간 방향이다.
    Vec3d direction;
};

// 밝은 쪽, 밝기가 같으면 덜 부딪친 쪽, 그것도 같으면 높은 쪽이 낫다.
bool IsBetterLight(const LightRay& ray, const LightRay& best) noexcept {
    if (ray.light != best.light) {
        return ray.light > best.light;
    }

    return ray.hits != best.hits ? ray.hits < best.hits : ray.direction.z > best.direction.z;
}

} // namespace

PlantLightField::PlantLightField(Allocator& allocator) noexcept
    : allocator_(allocator), scene_(nullptr) {
}

PlantLightField::~PlantLightField() noexcept = default;

Result<void> PlantLightField::Build(Span<const PlantShadowSegment> segments,
                                    Span<const PlantShadowMesh> meshes) noexcept {
    scene_.Reset();
    auto made = UniquePtr<Scene>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto built = made.Value()->Build(segments, meshes); !built) {
        return built;
    }

    scene_ = Move(made.Value());
    return Result<void>::Success();
}

PlantBudExposure PlantLightField::Measure(const PlantLightBud& bud) const noexcept {
    const Vec3d start(bud.position);
    double total = 0.0;
    Vec3d shaded;
    uint32 shadedCount = 0;
    uint32 blockedCount = 0;
    LightRay best;
    for (const Vec3d& first : SharedLightDirections().rays) {
        LightRay ray{.direction = first};
        Vec3d origin = start;
        while (scene_ && ray.hits < MaxLightBounces) {
            const Scene::Hit hit = scene_->Cast(origin, ray.direction, bud.branch,
                                                ray.hits == 0 ? RestingDistance : 0.0);
            if (!hit.found) {
                break;
            }

            ++ray.hits;
            ray.direction = ray.direction - hit.normal * (2.0 * Dot(ray.direction, hit.normal));
            origin = hit.position + hit.normal * BounceOffset;
        }

        if (ray.hits > 0) {
            shaded = shaded - first;
            ++shadedCount;
        }

        if (ray.hits == MaxLightBounces) {
            ++blockedCount;
            total += LightPerBounce;
            continue;
        }

        const double sky = SkyLight(ray.direction.z);
        ray.light =
            ray.hits == 0 ? sky : math::Min((LightPerBounce * ray.hits + sky) / ray.hits, 1.0);
        total += ray.light;
        if (ray.direction.z > 0.0 && IsBetterLight(ray, best)) {
            best = ray;
        }
    }

    PlantBudExposure exposure;
    // 모든 쪽이 막혔으면 물체 안이다.
    if (blockedCount < RayCount) {
        exposure.available = static_cast<float>(total / RayCount / AverageLight);
    }

    if (best.light > 0.0) {
        exposure.optimal = Vec3(best.direction).NormalizedOr(Vec3::Up());
    }

    exposure.suboptimal =
        shadedCount == 0 ? exposure.optimal
                         : Vec3(shaded / static_cast<double>(shadedCount))
                               .NormalizedOr(Vec3::Up(), static_cast<float>(ShortestLightMean));
    return exposure;
}

Result<void> PlantLightField::Measure(Span<const PlantLightBud> buds,
                                      Span<PlantBudExposure> exposures, WorkerScheduler* scheduler,
                                      const CancelToken& cancel) const noexcept {
    if (buds.Size() != exposures.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const PlantLightBud& bud : buds) {
        if (!bud.position.IsFinite()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const auto measure = [&](usize begin, usize end) noexcept -> ErrorCode {
        for (usize index = begin; index < end; ++index) {
            if ((index - begin) % BudsPerLightBatch == 0 && cancel.IsCancellationRequested()) {
                return ErrorCode::Cancelled;
            }

            exposures[index] = Measure(buds[index]);
        }

        return ErrorCode::None;
    };

    if (scheduler != nullptr) {
        return ParallelFor(*scheduler, allocator_, buds.Size(), measure,
                           ParallelForOptions{.minBatchSize = BudsPerLightBatch});
    }

    const ErrorCode error = measure(0, buds.Size());
    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

} // namespace rocks::plant
