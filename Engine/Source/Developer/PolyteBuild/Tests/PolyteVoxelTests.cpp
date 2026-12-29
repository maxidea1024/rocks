#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <PolyteBuild/PolyteCut.h>
#include <PolyteBuild/PolyteDag.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "PolyteTestMeshes.h"

// voxel cluster가 든 계층의 시험이다(Docs/Design/Polyte 10.9절).
using namespace rocks;
using namespace rocks::polyte_test;

namespace polyte_voxel_tests_file {
namespace {

constexpr float CrownRadius = 200.0f;
constexpr float LeafSize = 12.0f;

uint32 VoxelClusters(const PolyteDag& dag) noexcept {
    uint32 count = 0;
    for (const PolyteCluster& cluster : dag.set.clusters) {
        count += cluster.IsVoxels() ? 1 : 0;
    }

    return count;
}

template <class T>
bool Same(const Array<T>& a, const Array<T>& b) noexcept {
    return a.Size() == b.Size() && platform::MemoryEquals(a.Data(), b.Data(), a.Size() * sizeof(T));
}

bool SameBricks(const Array<PolyteBrick>& a, const Array<PolyteBrick>& b) noexcept {
    bool same = a.Size() == b.Size();
    for (usize index = 0; same && index < a.Size(); ++index) {
        const PolyteBrick& left = a[index];
        const PolyteBrick& right = b[index];
        same = left.mask == right.mask && left.x == right.x && left.y == right.y &&
               left.z == right.z && left.firstVoxel == right.firstVoxel &&
               left.section == right.section && left.bone == right.bone;
    }

    return same;
}

bool SameDag(const PolyteDag& a, const PolyteDag& b) noexcept {
    bool same =
        Same(a.set.positions, b.set.positions) && Same(a.set.attributes, b.set.attributes) &&
        Same(a.set.triangles, b.set.triangles) && Same(a.set.voxelShapes, b.set.voxelShapes) &&
        SameBricks(a.set.bricks, b.set.bricks) && Same(a.groupClusters, b.groupClusters) &&
        a.groups.Size() == b.groups.Size() && a.set.clusters.Size() == b.set.clusters.Size();
    for (usize index = 0; same && index < a.set.clusters.Size(); ++index) {
        const PolyteCluster& left = a.set.clusters[index];
        const PolyteCluster& right = b.set.clusters[index];
        same = left.lodError == right.lodError && left.voxelSize == right.voxelSize &&
               left.group == right.group && left.lodSphere.radius == right.lodSphere.radius;
    }

    return same;
}

// 직교로 본 그림에서 덮인 칸을 센다.
class Silhouette {
public:
    explicit Silhouette(Allocator& allocator) noexcept : cells_(allocator) {
    }

    void Begin(const Vec3d& direction) {
        cells_.Clear();
        REQUIRE(cells_.TryResize(usize{Side} * Side));
        const Vec3d helper = math::Abs(direction.z) < 0.9 ? Vec3d::UnitZ() : Vec3d::UnitX();
        const Vec3d side = Cross(helper, direction);
        right_ = side / side.Length();
        up_ = Cross(direction, right_);
    }

    void AddTriangle(const Vec3d& a, const Vec3d& b, const Vec3d& c) noexcept {
        const double x[3] = {ToPixel(a, right_), ToPixel(b, right_), ToPixel(c, right_)};
        const double y[3] = {ToPixel(a, up_), ToPixel(b, up_), ToPixel(c, up_)};
        const double area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
        if (area == 0.0) {
            return;
        }

        const int32 top = Limit(math::Min(math::Min(y[0], y[1]), y[2]));
        const int32 bottom = Limit(math::Max(math::Max(y[0], y[1]), y[2]) + 1.0);
        const int32 left = Limit(math::Min(math::Min(x[0], x[1]), x[2]));
        const int32 end = Limit(math::Max(math::Max(x[0], x[1]), x[2]) + 1.0);
        for (int32 row = top; row < bottom; ++row) {
            for (int32 column = left; column < end; ++column) {
                bool inside = true;
                for (uint32 edge = 0; edge < 3; ++edge) {
                    const uint32 next = (edge + 1) % 3;
                    const double side = (x[next] - x[edge]) * (row + 0.5 - y[edge]) -
                                        (y[next] - y[edge]) * (column + 0.5 - x[edge]);
                    inside = inside && side * area >= 0.0;
                }

                cells_[usize(row) * Side + column] |= inside ? 1 : 0;
            }
        }
    }

    void AddBox(const Vec3d& low, double size) noexcept {
        for (uint32 axis = 0; axis < 3; ++axis) {
            Vec3d u = axis == 0 ? Vec3d::UnitY() : axis == 1 ? Vec3d::UnitZ() : Vec3d::UnitX();
            Vec3d v = axis == 0 ? Vec3d::UnitZ() : axis == 1 ? Vec3d::UnitX() : Vec3d::UnitY();
            u = u * size;
            v = v * size;
            // 맞은편 면은 같은 자리를 덮거나 옆면이 채운다: 정육면체의 그림자는 볼록하므로 세 면의
            // 앞뒤를 모두 넣는다.
            const Vec3d across = Cross(u, v) / size;
            for (uint32 face = 0; face < 2; ++face) {
                const Vec3d start = low + across * static_cast<double>(face);
                AddTriangle(start, start + u, start + v);
                AddTriangle(start + u, start + u + v, start + v);
            }
        }
    }

    double Covered() const noexcept {
        uint32 count = 0;
        for (const uint8 cell : cells_) {
            count += cell;
        }

        return static_cast<double>(count) * PixelSize * PixelSize;
    }

private:
    static constexpr int32 Side = 440;
    static constexpr double PixelSize = 1.0;

    static double ToPixel(const Vec3d& place, const Vec3d& axis) noexcept {
        return Dot(place, axis) / PixelSize + Side * 0.5;
    }

    static int32 Limit(double pixel) noexcept {
        return static_cast<int32>(math::Clamp(math::Floor(pixel), 0.0, double{Side}));
    }

    Array<uint8> cells_;
    Vec3d right_{};
    Vec3d up_{};
};

Vec3d SphereDirection(uint32 index, uint32 count) noexcept {
    const double z = 1.0 - (2.0 * index + 1.0) / count;
    const double side = math::Sqrt(1.0 - z * z);
    const double angle = index * 2.399963229728653;
    return Vec3d(side * math::Cos(angle), side * math::Sin(angle), z);
}

void DrawCut(const PolyteDag& dag, const PolyteCut& cut, Silhouette& out) {
    for (const uint32 index : cut.clusters) {
        const PolyteCluster& cluster = dag.set.clusters[index];
        const Span<const Vec3> positions = dag.set.Positions(cluster);
        const Span<const uint8> triangles = dag.set.Triangles(cluster);
        for (usize first = 0; first < triangles.Size(); first += 3) {
            out.AddTriangle(Vec3d(positions[triangles[first]]),
                            Vec3d(positions[triangles[first + 1]]),
                            Vec3d(positions[triangles[first + 2]]));
        }

        const auto size = static_cast<double>(cluster.voxelSize);
        for (uint32 voxel = 0; cluster.IsVoxels() && voxel < cluster.vertexCount; ++voxel) {
            out.AddBox(Vec3d(positions[voxel]) - Vec3d(0.5, 0.5, 0.5) * size, size);
        }
    }
}

// 절단면이 방향마다 덮는 넓이의 평균이다.
double AverageArea(const PolyteDag& dag, const PolyteCut& cut, Allocator& allocator) {
    constexpr uint32 Directions = 24;
    Silhouette picture(allocator);
    double sum = 0.0;
    for (uint32 index = 0; index < Directions; ++index) {
        picture.Begin(SphereDirection(index, Directions));
        DrawCut(dag, cut, picture);
        sum += picture.Covered();
    }

    return sum / Directions;
}

// 오차가 error(cm)인 단계를 고르는 화면이다. 물체보다 훨씬 멀어 어느 자리나 거리가 비슷하다.
PolyteCutView FarView(double error) noexcept {
    PolyteCutView view;
    view.eye = Vec3d(1.0e7, 0.0, 0.0);
    view.pixelsPerUnit = 1.0e7 / error;
    return view;
}

} // namespace
} // namespace polyte_voxel_tests_file

using namespace polyte_voxel_tests_file;

TEST(PolyteVoxel_LeavesShrinkToOneCluster) {
    SystemAllocator allocator;
    TestMesh leaves(allocator);
    MakeLeaves(leaves, 3000, CrownRadius, LeafSize);
    PolyteDagInput input = leaves.Input();
    input.voxels.enabled = true;
    input.voxels.rayCount = 16;
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(input, dag));
    CheckHierarchy(dag);
    CHECK(dag.leafTriangles == 6000);
    CHECK(VoxelClusters(dag) > 0);
    CHECK(dag.rootClusters == 1);
    // 마지막 하나는 더 작은 단계까지 준다.
    const PolyteCluster& root = dag.set.clusters[dag.set.clusters.Size() - 1];
    CHECK(root.IsVoxels() && root.brickCount <= 32);
    // 켜지 않으면 voxel이 없다.
    input.voxels.enabled = false;
    REQUIRE(BuildPolyteDag(input, dag));
    CheckHierarchy(dag);
    CHECK(VoxelClusters(dag) == 0 && dag.set.bricks.IsEmpty() && dag.set.voxelShapes.IsEmpty());
}

TEST(PolyteVoxel_BytesDoNotDependOnThreads) {
    SystemAllocator allocator;
    TestMesh leaves(allocator);
    MakeLeaves(leaves, 2500, CrownRadius, LeafSize);
    PolyteDagInput input = leaves.Input();
    input.voxels.enabled = true;
    input.voxels.rayCount = 16;
    PolyteDag serial(allocator);
    REQUIRE(BuildPolyteDag(input, serial));
    CHECK(VoxelClusters(serial) > 0);
    constexpr uint32 WorkerCounts[] = {1, 7};
    for (const uint32 workers : WorkerCounts) {
        WorkerScheduler scheduler(allocator);
        WorkerSchedulerConfig config;
        config.workerCount = workers;
        REQUIRE(scheduler.Start(config));
        input.scheduler = &scheduler;
        input.scratch = &allocator;
        PolyteDag parallel(allocator);
        REQUIRE(BuildPolyteDag(input, parallel));
        REQUIRE(scheduler.Shutdown());
        CHECK(SameDag(serial, parallel));
    }
}

TEST(PolyteVoxel_KeepsTheCoveredArea) {
    SystemAllocator allocator;
    TestMesh leaves(allocator);
    MakeLeaves(leaves, 1500, CrownRadius, LeafSize);
    PolyteDagInput input = leaves.Input();
    input.voxels.enabled = true;
    PolyteDag voxels(allocator);
    REQUIRE(BuildPolyteDag(input, voxels));
    input.voxels.enabled = false;
    input.preserveArea = true;
    PolyteDag widened(allocator);
    REQUIRE(BuildPolyteDag(input, widened));
    PolyteCut cut(allocator);
    REQUIRE(FindPolyteCut(widened, {}, cut));
    const double original = AverageArea(widened, cut, allocator);
    CHECK(original > 10000.0);
    constexpr double Errors[] = {10.0, 16.0, 30.0};
    for (const double error : Errors) {
        REQUIRE(SelectPolyteCut(voxels, FarView(error), cut));
        bool drawsVoxels = false;
        for (const uint32 index : cut.clusters) {
            drawsVoxels = drawsVoxels || voxels.set.clusters[index].IsVoxels();
        }

        CHECK(drawsVoxels);
        const double voxelArea = AverageArea(voxels, cut, allocator);
        REQUIRE(SelectPolyteCut(widened, FarView(error), cut));
        const double widenedArea = AverageArea(widened, cut, allocator);
        CHECK(math::Abs(voxelArea - original) < original * 0.15);
        CHECK(math::Abs(voxelArea - original) <= math::Abs(widenedArea - original));
    }
}

TEST(PolyteVoxel_SmoothSurfacesStayTriangles) {
    SystemAllocator allocator;
    TestMesh sphere(allocator);
    MakeSphere(sphere, 60, 120);
    PolyteDagInput input = sphere.Input();
    input.voxels.enabled = true;
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(input, dag));
    CheckHierarchy(dag);
    // 처음 몇 단계는 삼각형이 훨씬 낫다.
    for (const PolyteCluster& cluster : dag.set.clusters) {
        CHECK(cluster.level > 3 || !cluster.IsVoxels());
    }
}

TEST(PolyteVoxel_LevelTurnsEveryCoarserClusterIntoVoxels) {
    SystemAllocator allocator;
    TestMesh sphere(allocator);
    MakeSphere(sphere, 60, 120, 2);
    PolyteDagInput input = sphere.Input();
    input.voxels.enabled = true;
    input.voxels.rayCount = 16;
    constexpr uint32 Levels[] = {1, 3};
    for (const uint32 level : Levels) {
        input.voxels.level = level;
        PolyteDag dag(allocator);
        REQUIRE(BuildPolyteDag(input, dag));
        CheckHierarchy(dag);
        CHECK(VoxelClusters(dag) > 0);
        for (const PolyteCluster& cluster : dag.set.clusters) {
            CHECK(cluster.level < level || cluster.IsVoxels());
        }
    }
}

TEST(PolyteVoxel_SettingsChangeTheVoxels) {
    SystemAllocator allocator;
    TestMesh leaves(allocator);
    MakeLeaves(leaves, 500, CrownRadius, LeafSize);
    PolyteDagInput input = leaves.Input();
    input.voxels.enabled = true;
    input.voxels.level = 1;
    input.voxels.rayCount = 16;
    PolyteDag usual(allocator);
    REQUIRE(BuildPolyteDag(input, usual));
    bool flat = false;
    for (const PolyteVoxelShape& shape : usual.set.voxelShapes) {
        CHECK(shape.coverage == 255);
        flat = flat || shape.roughness < 128;
    }

    CHECK(flat);

    PolyteDag dag(allocator);
    input.voxels.opacity = true;
    REQUIRE(BuildPolyteDag(input, dag));
    CheckHierarchy(dag);
    uint32 partial = 0;
    for (const PolyteVoxelShape& shape : dag.set.voxelShapes) {
        CHECK(shape.coverage != 0);
        partial += shape.coverage < 255 ? 1 : 0;
    }

    CHECK(partial > dag.set.voxelShapes.Size() / 2);

    input.voxels.opacity = false;
    input.voxels.normalDistribution = false;
    REQUIRE(BuildPolyteDag(input, dag));
    CheckHierarchy(dag);
    for (const PolyteVoxelShape& shape : dag.set.voxelShapes) {
        CHECK(shape.roughness == 128 && shape.coverage == 255);
    }

    input.voxels.normalDistribution = true;
    constexpr uint32 Changes = 3;
    for (uint32 change = 0; change < Changes; ++change) {
        input.voxels.rayCount = change == 0 ? 1 : 16;
        input.voxels.separable = change == 1;
        input.voxels.rayBackUp = change == 2 ? 1.0f : 0.0f;
        REQUIRE(BuildPolyteDag(input, dag));
        CheckHierarchy(dag);
        CHECK(VoxelClusters(dag) > 0 && !SameDag(usual, dag));
    }
}

TEST(PolyteVoxel_EndsForOddMeshes) {
    SystemAllocator allocator;
    // 아주 작은 메시, 아주 큰 메시, 원점에서 아주 먼 메시다.
    constexpr float Scales[] = {0.0001f, 1.0f, 5000.0f};
    for (const float scale : Scales) {
        TestMesh leaves(allocator);
        MakeLeaves(leaves, 700, CrownRadius * scale, LeafSize * scale);
        PolyteDagInput input = leaves.Input();
        input.voxels.enabled = true;
        input.voxels.rayCount = 8;
        PolyteDag dag(allocator);
        REQUIRE(BuildPolyteDag(input, dag));
        CheckHierarchy(dag);
        CHECK(VoxelClusters(dag) > 0);
        if (scale == 1.0f) {
            for (Vec3& position : leaves.positions) {
                position = position + Vec3(4.0e6f, -4.0e6f, 1.0e6f);
            }

            REQUIRE(BuildPolyteDag(input, dag));
            CheckHierarchy(dag);
        }
    }

    // 넓이가 0인 삼각형만 있는 묶음이다. 광선이 맞지 않아도 끝난다.
    TestMesh flat(allocator);
    MakeCards(flat, 300);
    for (Vec3& position : flat.positions) {
        position = Vec3(position.x, 0.0f, 0.0f);
    }

    PolyteDagInput input = flat.Input();
    input.voxels.enabled = true;
    input.voxels.level = 1;
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(input, dag));
    CheckHierarchy(dag);

    // 칸보다 훨씬 작은 삼각형이 흩어져 광선이 하나도 맞지 않는다. 그래도 voxel 하나는 남는다.
    TestMesh dust(allocator);
    MakeLeaves(dust, 300, CrownRadius, 0.001f);
    input = dust.Input();
    input.voxels.enabled = true;
    input.voxels.level = 1;
    REQUIRE(BuildPolyteDag(input, dag));
    CheckHierarchy(dag);
    CHECK(dag.rootClusters == 1 && dag.set.clusters.Last().IsVoxels());

    // 잎 하나와 빈 메시다.
    TestMesh one(allocator);
    MakeCards(one, 1);
    input = one.Input();
    input.voxels.enabled = true;
    input.voxels.level = 1;
    REQUIRE(BuildPolyteDag(input, dag));
    CheckHierarchy(dag);
    CHECK(dag.rootClusters == 1);
    TestMesh empty(allocator);
    input = empty.Input();
    input.voxels.enabled = true;
    REQUIRE(BuildPolyteDag(input, dag));
    CHECK(dag.groups.IsEmpty());
}

TEST(PolyteVoxel_RejectsWrongSettings) {
    SystemAllocator allocator;
    TestMesh card(allocator);
    MakeCards(card, 1);
    PolyteDag dag(allocator);
    PolyteDagInput input = card.Input();
    const auto rejects = [&]() noexcept {
        auto built = BuildPolyteDag(input, dag);
        return !built && built.Error() == ErrorCode::InvalidArgument;
    };
    input.voxels.rayCount = 0;
    // 끈 설정은 보지 않는다.
    CHECK(!rejects());
    input.voxels.enabled = true;
    CHECK(rejects());
    input.voxels.rayCount = 1;
    CHECK(!rejects());
    input.voxels.rayBackUp = -1.0f;
    CHECK(rejects());
    input.voxels.rayBackUp = platform::PlatformMath::QuietNaN<float>();
    CHECK(rejects());
    input.voxels.rayBackUp = 0.0f;
    input.preserveArea = true;
    CHECK(rejects());
}

TEST(PolyteVoxel_BricksFollowTheHeaviestBone) {
    SystemAllocator allocator;
    TestMesh leaves(allocator);
    MakeLeaves(leaves, 1500, CrownRadius, LeafSize);
    TestSkin skin(allocator);
    constexpr uint32 Bones = 8;
    skin.Fill(leaves, 2, Bones);
    PolyteDagInput input = skin.InputOf(leaves);
    input.voxels.enabled = true;
    input.voxels.rayCount = 8;
    input.voxels.level = 1;
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(input, dag));
    CheckHierarchy(dag);
    // 본은 z를 따라 늘어서 있다. 같은 단계에서 위의 brick일수록 번호가 크거나 비슷하다.
    double low = 0.0;
    double high = 0.0;
    uint32 lowCount = 0;
    uint32 highCount = 0;
    for (const PolyteCluster& cluster : dag.set.clusters) {
        for (const PolyteBrick& brick : dag.set.Bricks(cluster)) {
            CHECK(brick.bone < Bones);
            const float z = static_cast<float>(brick.z) * cluster.voxelSize;
            if (cluster.level == 1 && z < -100.0f) {
                low += brick.bone;
                ++lowCount;
            } else if (cluster.level == 1 && z > 100.0f) {
                high += brick.bone;
                ++highCount;
            }
        }
    }

    REQUIRE(lowCount > 0 && highCount > 0);
    CHECK(low / lowCount < 2.5 && high / highCount > 4.5);
}

TEST(PolyteVoxel_FailedAllocationsLeaveTheResult) {
    SystemAllocator system;
    TestMesh leaves(system);
    MakeLeaves(leaves, 260, CrownRadius, LeafSize);
    PolyteDagInput input = leaves.Input();
    input.voxels.enabled = true;
    input.voxels.level = 1;
    input.voxels.rayCount = 2;
    test::NFailAllocator failing(system);
    PolyteDag expected(system);
    REQUIRE(BuildPolyteDag(input, expected));
    CHECK(VoxelClusters(expected) > 0);
    PolyteDag dag(failing);
    failing.DisableFailure();
    REQUIRE(BuildPolyteDag(input, dag));
    const uint64 attempts = failing.Attempts();
    REQUIRE(attempts > 100);
    // 실패를 모두 넣으면 오래 걸리므로 처음은 모두, 뒤는 건너뛰며 본다.
    for (uint64 attempt = 1; attempt <= attempts;
         attempt += attempt < 100 ? 1 : 1 + attempts / 97) {
        PolyteDag out(failing);
        failing.FailOnAttempt(attempt);
        auto built = BuildPolyteDag(input, out);
        failing.DisableFailure();
        CHECK(!built && built.Error() == ErrorCode::OutOfMemory);
        CHECK(out.set.clusters.IsEmpty() && out.groups.IsEmpty());
    }

    REQUIRE(BuildPolyteDag(input, dag));
    CHECK(SameDag(expected, dag));
}
