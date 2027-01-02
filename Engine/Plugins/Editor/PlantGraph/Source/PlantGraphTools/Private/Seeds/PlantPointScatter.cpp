// Point Scatter 노드의 계산이다(Docs/Design/Foliage 15.4절).
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector2.h>
#include <Platform/PlatformMath.h>
#include <PlantGraphTools/Seeds/PlantSeeding.h>

namespace rocks::plant {

namespace {

// 씨앗 하나를 놓아 보는 횟수다. 모두 막히면 그 씨앗을 버린다.
constexpr uint32 ScatterTries = 32;
// 칸 표의 한 변이다.
constexpr int32 ScatterCells = 128;

// 놓은 씨앗을 칸에 담아 가까운 씨앗만 견준다.
class ScatterGrid {
public:
    ScatterGrid(Allocator& allocator, float radius, float spacing) noexcept
        : heads_(allocator), next_(allocator), radius_(radius), spacing_(spacing),
          cellSize_(math::Max(spacing, 2.0f * radius / static_cast<float>(ScatterCells))) {
    }

    Result<void> Initialize(usize count) noexcept {
        if (auto sized = heads_.TryResize(static_cast<usize>(ScatterCells * ScatterCells));
            !sized) {
            return sized;
        }

        for (uint32& head : heads_) {
            head = None;
        }

        return next_.TryReserve(count);
    }

    // point 둘레의 간격 안에 씨앗이 없는지다.
    bool IsFree(const PlantSeeds& seeds, const Vec3& point) const noexcept {
        const int32 column = CellOf(point.x);
        const int32 row = CellOf(point.y);
        for (int32 y = math::Max(row - 1, 0); y <= math::Min(row + 1, ScatterCells - 1); ++y) {
            for (int32 x = math::Max(column - 1, 0); x <= math::Min(column + 1, ScatterCells - 1);
                 ++x) {
                for (uint32 seed = heads_[Index(x, y)]; seed != None; seed = next_[seed]) {
                    if (Distance(seeds.points[seed].position, point) < spacing_) {
                        return false;
                    }
                }
            }
        }

        return true;
    }

    // seeds의 마지막 씨앗을 담는다.
    Result<void> AddLast(const PlantSeeds& seeds) noexcept {
        const Vec3& point = seeds.points.Last().position;
        uint32& head = heads_[Index(CellOf(point.x), CellOf(point.y))];
        if (auto added = next_.TryPushBack(head); !added) {
            return added;
        }

        head = static_cast<uint32>(seeds.points.Size() - 1);
        return Result<void>::Success();
    }

private:
    static constexpr uint32 None = NumericLimits<uint32>::Max();

    static usize Index(int32 x, int32 y) noexcept {
        return static_cast<usize>(y * ScatterCells + x);
    }

    int32 CellOf(float value) const noexcept {
        return math::Clamp(static_cast<int32>((value + radius_) / cellSize_), 0, ScatterCells - 1);
    }

    Array<uint32> heads_;
    Array<uint32> next_;
    float radius_;
    float spacing_;
    float cellSize_;
};

Vec3 RandomSeedPosition(const PlantPointScatterSettings& settings, RandomStream& random) noexcept {
    const float first = random.NextFloat01();
    const float second = random.NextFloat01();
    if (settings.shape == PlantScatterShape::Square) {
        return Vec3((2.0f * first - 1.0f) * settings.radius,
                    (2.0f * second - 1.0f) * settings.radius, 0.0f);
    }

    // 넓이에 고르게 놓이도록 제곱근을 쓴다.
    const float distance = math::Sqrt(first) * settings.radius;
    const float angle = second * 2.0f * math::Pi<float>;
    return Vec3(distance * platform::PlatformMath::Cos(angle),
                distance * platform::PlatformMath::Sin(angle), 0.0f);
}

} // namespace

Result<void> ScatterPlantSeeds(const PlantPointScatterSettings& settings, PlantSeeds& seeds,
                               uint32& missing) noexcept {
    missing = 0;
    seeds.points.Clear();
    const auto count = static_cast<usize>(settings.count);
    if (auto reserved = seeds.points.TryReserve(count); !reserved) {
        return reserved;
    }

    // 굵기는 자리와 다른 수열에서 뽑는다. 굵기의 범위를 바꿔도 자리는 그대로다.
    const auto seed = static_cast<uint64>(static_cast<uint32>(settings.randomSeed));
    RandomStream random(seed);
    RandomStream radii(seed, 1);
    const auto nextRadius = [&settings, &radii]() noexcept {
        return math::Lerp(settings.seedRadius.min, settings.seedRadius.max, radii.NextFloat01());
    };
    if (count == 1) {
        return seeds.points.TryPushBack({.position = Vec3(), .radius = nextRadius()});
    }

    const bool isSpaced = settings.minSpacing > 0.0f;
    ScatterGrid grid(seeds.points.GetAllocator(), settings.radius, settings.minSpacing);
    if (isSpaced) {
        if (auto ready = grid.Initialize(count); !ready) {
            return ready;
        }
    }

    for (usize index = 0; index < count; ++index) {
        const float radius = nextRadius();
        Vec3 position = RandomSeedPosition(settings, random);
        bool isFree = !isSpaced || grid.IsFree(seeds, position);
        for (uint32 tried = 1; tried < ScatterTries && !isFree; ++tried) {
            position = RandomSeedPosition(settings, random);
            isFree = grid.IsFree(seeds, position);
        }

        if (!isFree) {
            ++missing;
            continue;
        }

        if (auto added = seeds.points.TryPushBack({.position = position, .radius = radius});
            !added) {
            return added;
        }

        if (isSpaced) {
            if (auto added = grid.AddLast(seeds); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::plant
