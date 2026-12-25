#include <Core/Math/MathUtility.h>
#include <MeshRepresentation/MeshCardBuild.h>
#include <Platform/FloatingPointEnvironment.h>
#include <Platform/PlatformMath.h>
#include <Task/ParallelFor.h>

#include "RepresentationTriangles.h"

// 메시 카드 빌드다(Docs/Design/Renderer 37.5e절, UE GenerateCardRepresentationData —
// MeshCardRepresentationUtilities.cpp).
namespace rocks {
namespace {

using mesh_representation::RepresentationTriangles;

constexpr double CardTargetVoxelSize = 10.0;
constexpr uint32 CardMaxVoxels = 64;
constexpr uint32 CardMinVoxels = 2;
// surfel이 이보다 많으면 격자를 성기게 해서 다시 만든다(양면이 빽빽한 메시).
constexpr usize CardMaxSurfels = 10000;
// 평면 칸마다의 광선 수다(2의 거듭제곱 — 비트 뒤집기).
constexpr uint32 CardCellRays = 32;
constexpr uint32 CardCellRayBits = 5;
// 표면이 카드 쪽을 보는 정도(법선과 방향의 내적)의 하한이다.
constexpr double CardMinFacing = 0.25;
constexpr uint32 CardVisibilityGrid = 5;
constexpr uint32 CardVisibilityRays = CardVisibilityGrid * CardVisibilityGrid;
constexpr double CardVisibilityBias = 0.1;
// 군집이 쓸모 있는 가중치 합과 면을 채운 몫의 하한이다.
constexpr double CardMinClusterWeight = 15.0;
constexpr double CardMinClusterDensity = 0.2 / 3.0;
constexpr double CardDepthMargin = 10.0;

struct CardCell {
    int32 x = 0;
    int32 y = 0;
    int32 z = 0;
};

// 한 방향의 격자다. x·y는 카드 평면, z는 바깥에서 안쪽으로 잰 깊이다.
struct CardGrid {
    StaticMeshCardAxes axes;
    // 칸 (0, 0, 0)의 바깥 모서리다(메시 공간).
    Vec3d origin;
    int32 sizeX = 1;
    int32 sizeY = 1;
    int32 sizeZ = 1;
    double voxel = CardTargetVoxelSize;

    // 격자 좌표(칸 단위) → 메시 공간이다.
    Vec3d Position(double x, double y, double z) const noexcept {
        return origin + (Vec3d(axes.x) * x + Vec3d(axes.y) * y - Vec3d(axes.z) * z) * voxel;
    }

    // 메시 공간 → 격자 좌표(cm)다.
    Vec3d Local(const Vec3d& position) const noexcept {
        const Vec3d offset = position - origin;
        return Vec3d(Dot(offset, Vec3d(axes.x)), Dot(offset, Vec3d(axes.y)),
                     -Dot(offset, Vec3d(axes.z)));
    }
};

struct CardGrids {
    CardGrid grids[StaticMeshCardDirections];
    // 바깥 군집에 쓰는 가중치 하한이다(작은 메시도 카드를 갖는다).
    double minOuterWeight = CardMinClusterWeight;
};

struct CardSurfel {
    CardCell cell;
    // 이보다 앞에 다른 표면이 있다(카드의 가까운 면이 이 칸 이상이어야 이 표면이 보인다).
    int32 nearest = 0;
    double coverage = 0.0;
    double weight = 0.0;
};

struct CardSample {
    Vec3d position;
    Vec3d normal;
    int32 depth = 0;
    int32 nearest = 0;
};

struct CardCluster {
    int32 nearPlane = 0;
    uint32 surfels = 0;
    CardCell min;
    CardCell max;
    double coverage = 0.0;
    double weight = 0.0;
};

// 메시마다 한 번 정해지는 값이다.
struct CardScene {
    explicit CardScene(Allocator& allocator) noexcept : triangles(allocator) {
    }

    RepresentationTriangles triangles;
    Span<const Vec3> positions;
    Vec3d visibility[CardVisibilityRays];
    // 어디서 쏘아도 메시를 벗어나는 광선 길이다.
    double reach = 0.0;
};

// 한 방향의 중간 결과다.
struct CardDirection {
    explicit CardDirection(Allocator& allocator) noexcept
        : surfels(allocator), clusters(allocator), samples(allocator) {
    }

    Array<CardSurfel> surfels;
    Array<CardCluster> clusters;
    Array<CardSample> samples;
};

Vec3d CardTriangleNormal(const CardScene& scene, uint32 triangle) noexcept {
    const uint32* corners =
        scene.triangles.indices.Data() + usize{triangle} * mesh_representation::TriangleCorners;
    const Vec3d a(scene.positions[corners[0]]);
    const Vec3d b(scene.positions[corners[1]]);
    const Vec3d c(scene.positions[corners[2]]);
    const Vec3d front = Cross(c - a, b - a);
    return front / front.Length();
}

// normal을 z로 하는 직교 기저로 옮긴다(Frisvad 2012).
Vec3d CardAroundNormal(const Vec3d& normal, const Vec3d& direction) noexcept {
    if (normal.z < -0.9999999) {
        return Vec3d(-direction.y, -direction.x, -direction.z);
    }

    const double a = 1.0 / (1.0 + normal.z);
    const double b = -normal.x * normal.y * a;
    const Vec3d x(1.0 - normal.x * normal.x * a, b, -normal.x);
    const Vec3d y(b, 1.0 - normal.y * normal.y * a, -normal.y);
    return x * direction.x + y * direction.y + normal * direction.z;
}

// 표본들의 자리에서 본 하늘의 몫이다. 메시 안쪽 표면이면 음수다.
double CardVisibility(const CardScene& scene, Span<const CardSample> samples) noexcept {
    uint32 hits = 0;
    uint32 backHits = 0;
    for (uint32 ray = 0; ray < CardVisibilityRays; ++ray) {
        const CardSample& sample = samples[ray % samples.Size()];
        const Vec3d direction = CardAroundNormal(sample.normal, scene.visibility[ray]);
        const TriangleBvhHit hit = scene.triangles.bvh.ClosestHitAfter(
            sample.position, direction * scene.reach, CardVisibilityBias / scene.reach,
            TriangleBvhNoTriangle);
        if (hit.triangle == TriangleBvhNoTriangle) {
            continue;
        }

        ++hits;
        backHits += hit.backFace && scene.triangles.twoSided[hit.triangle] == 0 ? 1 : 0;
    }

    // 80%보다 많이 막히고 20%보다 많이 뒷면이면 안쪽이다.
    if (hits * 5 > CardVisibilityRays * 4 && backHits * 5 > CardVisibilityRays) {
        return -1.0;
    }

    return static_cast<double>(CardVisibilityRays - hits) / CardVisibilityRays;
}

double CardReversedFraction(uint32 value) noexcept {
    uint32 reversed = 0;
    for (uint32 bit = 0; bit < CardCellRayBits; ++bit) {
        reversed |= ((value >> bit) & 1u) << (CardCellRayBits - 1 - bit);
    }

    return static_cast<double>(reversed) / CardCellRays;
}

// 평면 칸 하나를 지나는 광선들이 만난 표면을 모은다.
Result<void> CollectCardSamples(const CardScene& scene, const CardGrid& grid, int32 x, int32 y,
                                Array<CardSample>& out) noexcept {
    out.Clear();
    // 격자가 반올림으로 메시보다 작을 수 있고 표면이 면에 놓이기도 해서 앞으로 당겨 쏜다.
    constexpr double pullback = 2.0;
    const Vec3d direction = Vec3d(grid.axes.z) * -scene.reach;
    for (uint32 ray = 0; ray < CardCellRays; ++ray) {
        const Vec3d origin =
            grid.Position(x + (ray + 0.5) / CardCellRays, y + CardReversedFraction(ray), -pullback);
        int32 last = -2;
        double start = 0.0;
        uint32 skip = TriangleBvhNoTriangle;
        while (last + 1 < grid.sizeZ) {
            const TriangleBvhHit hit =
                scene.triangles.bvh.ClosestHitAfter(origin, direction, start, skip);
            if (hit.triangle == TriangleBvhNoTriangle) {
                break;
            }

            const double distance = hit.distance * scene.reach;
            const double cells = platform::PlatformMath::Floor(distance / grid.voxel - pullback);
            // 격자 밖 표면은 끝 칸으로 본다. 칸은 늘 앞으로 나아간다.
            const int32 found =
                cells >= grid.sizeZ - 1 ? grid.sizeZ - 1 : static_cast<int32>(cells);
            const int32 depth = math::Max(math::Max(found, last + 1), 0);
            const bool twoSided = scene.triangles.twoSided[hit.triangle] != 0;
            Vec3d normal = CardTriangleNormal(scene, hit.triangle);
            double facing = Dot(normal, Vec3d(grid.axes.z));
            if (facing < 0.0 && twoSided) {
                facing = -facing;
                normal = normal * -1.0;
            }

            if (facing >= CardMinFacing && depth > last + 1) {
                CardSample sample;
                sample.position = origin + direction * hit.distance;
                sample.normal = normal;
                sample.depth = depth;
                sample.nearest = last >= 0 ? last + 1 : 0;
                if (auto added = out.TryPushBack(sample); !added) {
                    return added;
                }
            }

            last = depth;
            start = math::Max((pullback + (last + 1)) * grid.voxel / scene.reach, hit.distance);
            skip = hit.triangle;
        }
    }

    out.Sort([](const CardSample& a, const CardSample& b) noexcept {
        if (a.depth != b.depth) {
            return a.depth < b.depth;
        }

        if (a.nearest != b.nearest) {
            return a.nearest > b.nearest;
        }

        if (a.position.x != b.position.x) {
            return a.position.x < b.position.x;
        }

        return a.position.y != b.position.y ? a.position.y < b.position.y
                                            : a.position.z < b.position.z;
    });
    return Result<void>::Success();
}

// 같은 칸에서 앞을 가리는 표면이 같은 표본끼리 묶어 surfel을 만든다.
Result<void> AddCardSurfels(const CardScene& scene, int32 x, int32 y, CardDirection& out) noexcept {
    const Span<const CardSample> samples = out.samples.View();
    usize cellBegin = 0;
    while (cellBegin < samples.Size()) {
        usize cellEnd = cellBegin;
        while (cellEnd < samples.Size() && samples[cellEnd].depth == samples[cellBegin].depth) {
            ++cellEnd;
        }

        // 하나만 남은 표본은 버린다.
        usize begin = cellBegin;
        while (begin + 1 < cellEnd) {
            usize end = begin;
            while (end < cellEnd && samples[end].nearest == samples[begin].nearest) {
                ++end;
            }

            const double visibility = CardVisibility(scene, samples.Slice(begin, end - begin));
            if (visibility >= 0.0) {
                CardSurfel surfel;
                surfel.cell = CardCell{x, y, samples[begin].depth};
                surfel.nearest = samples[begin].nearest;
                surfel.coverage = static_cast<double>(end - begin) / CardCellRays;
                surfel.weight = surfel.coverage * (1.0 + visibility);
                if (auto added = out.surfels.TryPushBack(surfel); !added) {
                    return added;
                }
            }

            begin = end;
        }

        cellBegin = cellEnd;
    }

    return Result<void>::Success();
}

Result<void> BuildCardSurfels(const CardScene& scene, const CardGrid& grid,
                              CardDirection& out) noexcept {
    out.surfels.Clear();
    for (int32 y = 0; y < grid.sizeY; ++y) {
        for (int32 x = 0; x < grid.sizeX; ++x) {
            if (auto collected = CollectCardSamples(scene, grid, x, y, out.samples); !collected) {
                return collected;
            }

            if (auto added = AddCardSurfels(scene, x, y, out); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

bool InCardCluster(const CardSurfel& surfel, int32 nearPlane) noexcept {
    return surfel.cell.z >= nearPlane && surfel.nearest <= nearPlane;
}

CardCluster MakeCardCluster(Span<const CardSurfel> surfels, int32 nearPlane) noexcept {
    CardCluster cluster;
    cluster.nearPlane = nearPlane;
    for (const CardSurfel& surfel : surfels) {
        if (!InCardCluster(surfel, nearPlane)) {
            continue;
        }

        const CardCell& cell = surfel.cell;
        if (cluster.surfels == 0) {
            cluster.min = cell;
            cluster.max = cell;
        }

        cluster.min = CardCell{math::Min(cluster.min.x, cell.x), math::Min(cluster.min.y, cell.y),
                               math::Min(cluster.min.z, cell.z)};
        cluster.max = CardCell{math::Max(cluster.max.x, cell.x), math::Max(cluster.max.y, cell.y),
                               math::Max(cluster.max.z, cell.z)};
        ++cluster.surfels;
        cluster.coverage += surfel.coverage;
        cluster.weight += surfel.weight;
    }

    return cluster;
}

bool IsUsefulCluster(const CardCluster& cluster, double minOuterWeight) noexcept {
    if (cluster.surfels == 0) {
        return false;
    }

    const double cells = static_cast<double>(cluster.max.x - cluster.min.x + 1) *
                         (cluster.max.y - cluster.min.y + 1);
    return cluster.weight >= (cluster.nearPlane == 0 ? minOuterWeight : CardMinClusterWeight) &&
           cluster.coverage > CardMinClusterDensity * cells;
}

// 덮는 표면이 많은 군집이 앞이다. 같으면 가운데 자리로 정한다.
bool CardClusterBefore(const CardCluster& a, const CardCluster& b) noexcept {
    if (a.weight != b.weight) {
        return a.weight > b.weight;
    }

    if (a.min.x + a.max.x != b.min.x + b.max.x) {
        return a.min.x + a.max.x < b.min.x + b.max.x;
    }

    if (a.min.y + a.max.y != b.min.y + b.max.y) {
        return a.min.y + a.max.y < b.min.y + b.max.y;
    }

    return a.min.z + a.max.z < b.min.z + b.max.z;
}

// 순서를 지키며 끼워 넣는다(같은 군집은 먼저 만든 것이 앞이다).
Result<void> InsertCardCluster(const CardCluster& cluster, Array<CardCluster>& clusters) noexcept {
    if (auto added = clusters.TryPushBack(cluster); !added) {
        return added;
    }

    for (usize index = clusters.Size() - 1;
         index > 0 && CardClusterBefore(cluster, clusters[index - 1]); --index) {
        clusters[index] = clusters[index - 1];
        clusters[index - 1] = cluster;
    }

    return Result<void>::Success();
}

// 군집을 확정하고 그 surfel을 남은 목록에서 뺀다.
Result<void> CommitCardCluster(const CardCluster& cluster, CardDirection& direction) noexcept {
    usize kept = 0;
    for (const CardSurfel& surfel : direction.surfels) {
        if (!InCardCluster(surfel, cluster.nearPlane)) {
            direction.surfels[kept++] = surfel;
        }
    }

    if (auto resized = direction.surfels.TryResize(kept); !resized) {
        return resized;
    }

    return InsertCardCluster(cluster, direction.clusters);
}

Result<void> BuildCardClusters(const CardGrid& grid, double minOuterWeight, bool outerOnly,
                               CardDirection& direction) noexcept {
    direction.clusters.Clear();
    const CardCluster outer = MakeCardCluster(direction.surfels.View(), 0);
    if (IsUsefulCluster(outer, minOuterWeight)) {
        if (auto committed = CommitCardCluster(outer, direction); !committed) {
            return committed;
        }
    }

    // 거의 양면인 메시(잎)는 상자 투영으로 충분하다.
    while (!outerOnly) {
        CardCluster best;
        for (int32 nearPlane = 1; nearPlane < grid.sizeZ; ++nearPlane) {
            const CardCluster cluster = MakeCardCluster(direction.surfels.View(), nearPlane);
            if (IsUsefulCluster(cluster, minOuterWeight) && cluster.weight > best.weight) {
                best = cluster;
            }
        }

        if (best.surfels == 0) {
            break;
        }

        if (auto committed = CommitCardCluster(best, direction); !committed) {
            return committed;
        }
    }

    return Result<void>::Success();
}

CardGrids CardGridsOf(const Box<double>& bounds, uint32 maxVoxels) noexcept {
    const Vec3d size = bounds.Size();
    const double largest = size.MaxComponent();
    const double limit = maxVoxels;
    const double along = math::Clamp(largest / CardTargetVoxelSize + 0.5, 1.0, limit);
    const double voxel = math::Max(CardTargetVoxelSize, largest / along);
    const auto cells = [&](double length) noexcept {
        return static_cast<int32>(
            math::Clamp(platform::PlatformMath::Floor(length / voxel + 0.5), 1.0, limit));
    };
    const int32 x = cells(size.x);
    const int32 y = cells(size.y);
    const int32 z = cells(size.z);
    const Vec3d half = Vec3d(x, y, z) * (voxel * 0.5);
    const Vec3d low = bounds.Center() - half;
    const Vec3d high = bounds.Center() + half;

    CardGrids result;
    for (uint32 direction = 0; direction < StaticMeshCardDirections; ++direction) {
        CardGrid& grid = result.grids[direction];
        grid.axes = StaticMeshCardAxesOf(direction);
        grid.voxel = voxel;
        grid.origin = low;
        const bool positive = (direction & 1u) != 0;
        switch (direction / 2) {
        case 0:
            grid.origin.x = positive ? high.x : low.x;
            grid.sizeX = y;
            grid.sizeY = z;
            grid.sizeZ = x;
            break;
        case 1:
            grid.origin.y = positive ? high.y : low.y;
            grid.sizeX = x;
            grid.sizeY = z;
            grid.sizeZ = y;
            break;
        default:
            grid.origin.z = positive ? high.z : low.z;
            grid.sizeX = x;
            grid.sizeY = y;
            grid.sizeZ = z;
            break;
        }
    }

    const double faceCells =
        (static_cast<double>(x) * y + static_cast<double>(x) * z + static_cast<double>(y) * z) /
        3.0;
    result.minOuterWeight = math::Min(CardMinClusterWeight, faceCells * 0.5);
    return result;
}

StaticMeshCard CardOf(const CardCluster& cluster, const CardGrid& grid, uint32 direction,
                      const Box<double>& bounds) noexcept {
    // 깊이는 앞뒤로 반 칸 넓힌다.
    const Vec3d low = Vec3d(cluster.min.x, cluster.min.y, cluster.min.z - 0.5) * grid.voxel;
    const Vec3d high =
        Vec3d(cluster.max.x + 1, cluster.max.y + 1, cluster.max.z + 1.5) * grid.voxel;

    // 메시 상자로 자른다. 거친 LOD나 변위가 상자를 조금 벗어날 수 있어 깊이만 여유를 둔다.
    const Vec3d first = grid.Local(bounds.min);
    const Vec3d second = grid.Local(bounds.max);
    const Vec3d min(math::Max(low.x, math::Min(first.x, second.x)),
                    math::Max(low.y, math::Min(first.y, second.y)),
                    math::Max(low.z, math::Min(first.z, second.z) - CardDepthMargin));
    const Vec3d max(math::Min(high.x, math::Max(first.x, second.x)),
                    math::Min(high.y, math::Max(first.y, second.y)),
                    math::Min(high.z, math::Max(first.z, second.z) + CardDepthMargin));
    const Vec3d center = (min + max) * (0.5 / grid.voxel);
    StaticMeshCard card;
    card.center = Vec3(grid.Position(center.x, center.y, center.z));
    card.halfExtent = Vec3((max - min) * 0.5);
    card.direction = direction;
    return card;
}

// 방향 여섯을 worker와 나누어 한다. work(방향, 그 방향의 결과)는 Result<void>를 준다.
template <typename Work>
Result<void> ForEachCardDirection(const MeshCardInput& input, const Work& work) noexcept {
    struct Range {
        const Work* work = nullptr;
        ErrorCode* errors = nullptr;
        usize begin = 0;
        usize end = 0;
    };
    ErrorCode errors[StaticMeshCardDirections] = {};
    const auto run = [&](usize begin, usize end) noexcept {
        Range range{&work, errors, begin, end};
        platform::RunWithDeterministicFloatingPoint(
            [](void* context) noexcept {
                const Range& part = *static_cast<const Range*>(context);
                for (usize direction = part.begin; direction < part.end; ++direction) {
                    auto done = (*part.work)(static_cast<uint32>(direction));
                    part.errors[direction] = done ? ErrorCode::None : done.Error();
                }
            },
            &range);
    };
    if (input.scheduler == nullptr) {
        run(0, StaticMeshCardDirections);
    } else if (auto done = ParallelFor(*input.scheduler, *input.scratch,
                                       usize{StaticMeshCardDirections}, run);
               !done) {
        return done;
    }

    for (const ErrorCode error : errors) {
        if (error != ErrorCode::None) {
            return Result<void>::Failure(error);
        }
    }

    return Result<void>::Success();
}

// 모두 합쳐 상한을 넘으면 가장 적게 덮는 군집부터 뺀다.
void LimitCardClusters(Span<CardDirection> directions, uint32 maxCards) noexcept {
    usize total = 0;
    for (const CardDirection& direction : directions) {
        total += direction.clusters.Size();
    }

    for (; total > maxCards; --total) {
        CardDirection* smallest = nullptr;
        for (CardDirection& direction : directions) {
            if (!direction.clusters.IsEmpty() &&
                (smallest == nullptr ||
                 direction.clusters.Last().weight < smallest->clusters.Last().weight)) {
                smallest = &direction;
            }
        }

        (void)smallest->clusters.TryPopBack();
    }
}

struct CardBuildJob {
    const MeshCardInput* input = nullptr;
    StaticMeshCards* result = nullptr;
    Result<void> done = Result<void>::Success();
};

Result<void> BuildCards(const MeshCardInput& input, StaticMeshCards& result) noexcept {
    Allocator& allocator = result.cards.GetAllocator();
    CardScene scene(allocator);
    scene.positions = input.positions;
    if (auto collected = mesh_representation::CollectTriangles(
            input.positions, input.indices, input.sections, input.asIfTwoSided, scene.triangles);
        !collected) {
        return collected;
    }

    if (scene.triangles.IsEmpty() || input.maxCards == 0) {
        return Result<void>::Success();
    }

    render::LcgFractionStream random(0);
    mesh_representation::FillHemisphereDirections(random, CardVisibilityGrid,
                                                  Span<Vec3d>(scene.visibility));

    // 끝없이 얇은 평면도 부피를 갖게 한다. 값은 float로 정확해야 한다.
    const Box<double> grown = input.bounds.ExpandedBy(Vec3d::Splat(1.0));
    const Box<double> bounds(Vec3d(Vec3(grown.min)), Vec3d(Vec3(grown.max)));

    // 대체 메시로 만든 거리장이면 상자가 이 메시보다 작을 수 있다.
    Vec3d low = bounds.min;
    Vec3d high = bounds.max;
    for (const uint32 index : scene.triangles.indices) {
        const Vec3d position(input.positions[index]);
        low = Vec3d(math::Min(low.x, position.x), math::Min(low.y, position.y),
                    math::Min(low.z, position.z));
        high = Vec3d(math::Max(high.x, position.x), math::Max(high.y, position.y),
                     math::Max(high.z, position.z));
    }

    // 광선은 격자의 앞 두 칸에서 시작하고, 격자는 상자보다 칸 하나까지 넓다.
    scene.reach = (high - low).Length() * 2.0 + CardTargetVoxelSize * 4.0;

    CardDirection directions[StaticMeshCardDirections] = {
        CardDirection(allocator), CardDirection(allocator), CardDirection(allocator),
        CardDirection(allocator), CardDirection(allocator), CardDirection(allocator)};
    CardGrids grids;
    for (uint32 voxels = CardMaxVoxels; voxels >= CardMinVoxels; voxels /= 2) {
        grids = CardGridsOf(bounds, voxels);
        const auto build = [&](uint32 direction) noexcept {
            return BuildCardSurfels(scene, grids.grids[direction], directions[direction]);
        };
        if (auto built = ForEachCardDirection(input, build); !built) {
            return built;
        }

        usize surfels = 0;
        for (const CardDirection& direction : directions) {
            surfels += direction.surfels.Size();
        }

        if (surfels <= CardMaxSurfels) {
            break;
        }
    }

    const auto cluster = [&](uint32 direction) noexcept {
        return BuildCardClusters(grids.grids[direction], grids.minOuterWeight,
                                 scene.triangles.mostlyTwoSided, directions[direction]);
    };
    if (auto built = ForEachCardDirection(input, cluster); !built) {
        return built;
    }

    LimitCardClusters(Span<CardDirection>(directions), input.maxCards);
    for (uint32 direction = 0; direction < StaticMeshCardDirections; ++direction) {
        for (const CardCluster& item : directions[direction].clusters) {
            if (auto added = result.cards.TryPushBack(
                    CardOf(item, grids.grids[direction], direction, bounds));
                !added) {
                result.cards.Clear();
                return added;
            }
        }
    }

    if (!result.cards.IsEmpty()) {
        result.bounds = bounds;
        result.mostlyTwoSided = scene.triangles.mostlyTwoSided;
    }

    return Result<void>::Success();
}

bool ValidCardInput(const MeshCardInput& input) noexcept {
    return input.bounds.IsValid() && input.bounds.min.IsFinite() && input.bounds.max.IsFinite() &&
           input.maxCards <= StaticMeshMaxCards &&
           (input.scheduler == nullptr || input.scratch != nullptr) &&
           mesh_representation::ValidTriangles(input.positions, input.indices, input.sections);
}

} // namespace

Result<void> BuildMeshCards(const MeshCardInput& input, StaticMeshCards& result) noexcept {
    result.Reset();
    if (!ValidCardInput(input)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    CardBuildJob job;
    job.input = &input;
    job.result = &result;
    platform::RunWithDeterministicFloatingPoint(
        [](void* context) noexcept {
            CardBuildJob& run = *static_cast<CardBuildJob*>(context);
            run.done = BuildCards(*run.input, *run.result);
        },
        &job);
    return Move(job.done);
}

} // namespace rocks
