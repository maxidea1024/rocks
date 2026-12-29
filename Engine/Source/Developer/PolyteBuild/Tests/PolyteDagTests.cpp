#include <Base/NumericLimits.h>
#include <Platform/PlatformMath.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <MeshReduction/MeshVertexOrder.h>
#include <Platform/Memory.h>
#include <PolyteBuild/PolyteCut.h>
#include <PolyteBuild/PolyteDag.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

#include "PolyteTestMeshes.h"

// cluster 계층과 절단면의 시험이다(Docs/Design/Polyte 7.2절).
using namespace rocks;
using namespace rocks::polyte_test;

namespace polyte_dag_tests_file {
namespace {

double Distance(const Vec3& a, const Vec3& b) noexcept {
    return (Vec3d(a) - Vec3d(b)).Length();
}

bool Contains(const PolyteSphere& outer, const PolyteSphere& inner) noexcept {
    return Distance(outer.center, inner.center) + static_cast<double>(inner.radius) <=
           static_cast<double>(outer.radius);
}

uint64 EdgeKey(uint32 from, uint32 to) noexcept {
    return static_cast<uint64>(from) << 32 | to;
}

usize Count(Span<const uint64> sorted, uint64 key) noexcept {
    usize low = 0;
    usize high = sorted.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (sorted[middle] < key) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    usize count = 0;
    for (; low < sorted.Size() && sorted[low] == key; ++low) {
        ++count;
    }

    return count;
}

// 절단면을 한 삼각형 목록으로 모은 것이다. 위치가 같은 정점은 번호가 같다.
struct CutMesh {
    explicit CutMesh(Allocator& allocator) noexcept
        : corners(allocator), places(allocator), edges(allocator) {
    }

    Array<Vec3> corners;
    Array<uint32> places;
    Array<uint64> edges;
};

void GatherCut(const PolyteDag& dag, const PolyteCut& cut, CutMesh& out) {
    for (const uint32 index : cut.clusters) {
        const PolyteCluster& cluster = dag.set.clusters[index];
        const Span<const Vec3> positions = dag.set.Positions(cluster);
        for (const uint8 vertex : dag.set.Triangles(cluster)) {
            CHECK(out.corners.TryPushBack(positions[vertex]));
        }
    }

    CHECK(out.places.TryResize(out.corners.Size()));
    CHECK(FindSharedPositions(out.corners.View(), out.places.View()));
    for (usize first = 0; first < out.places.Size(); first += 3) {
        for (usize corner = 0; corner < 3; ++corner) {
            CHECK(out.edges.TryPushBack(
                EdgeKey(out.places[first + corner], out.places[first + (corner + 1) % 3])));
        }
    }

    algo::Sort(out.edges.View());
}

// 이웃이 없는 모서리마다 visit(시작, 끝)를 부른다.
template <class Visit>
void ForOpenEdges(const CutMesh& mesh, Visit&& visit) {
    for (const uint64 edge : mesh.edges) {
        const auto from = static_cast<uint32>(edge >> 32);
        const auto to = static_cast<uint32>(edge);
        if (Count(mesh.edges.View(), edge) != Count(mesh.edges.View(), EdgeKey(to, from))) {
            visit(mesh.corners[from], mesh.corners[to]);
        }
    }
}

uint32 OpenEdgeCount(const PolyteDag& dag, const PolyteCut& cut, Allocator& allocator) {
    CutMesh mesh(allocator);
    GatherCut(dag, cut, mesh);
    uint32 count = 0;
    ForOpenEdges(mesh, [&](const Vec3&, const Vec3&) noexcept { ++count; });
    return count;
}

// 계층이 늘 지켜야 하는 것을 확인한다.
void CheckHierarchy(const PolyteDag& dag) {
    uint32 leafTriangles = 0;
    uint32 roots = 0;
    for (uint32 index = 0; index < dag.set.clusters.Size(); ++index) {
        const PolyteCluster& cluster = dag.set.clusters[index];
        CHECK(cluster.triangleCount > 0 && cluster.triangleCount <= PolyteClusterMaxTriangles);
        CHECK(cluster.vertexCount >= 3 && cluster.vertexCount <= PolyteClusterMaxVertices);
        REQUIRE(cluster.group < dag.groups.Size());
        const PolyteClusterGroup& group = dag.groups[cluster.group];
        CHECK(group.parentLodError >= cluster.lodError);
        CHECK(Contains(group.lodSphere, cluster.lodSphere));
        CHECK(Contains(group.sphere, cluster.sphere));
        bool listed = false;
        for (const uint32 child : dag.Children(group)) {
            listed = listed || child == index;
        }

        CHECK(listed);
        if (cluster.generatingGroup == PolyteNoGroup) {
            CHECK(cluster.level == 0 && cluster.lodError == 0.0f);
            leafTriangles += cluster.triangleCount;
        } else {
            const PolyteClusterGroup& source = dag.groups[cluster.generatingGroup];
            CHECK(cluster.generatingGroup < cluster.group);
            CHECK(cluster.level == source.level + 1);
            CHECK(cluster.lodError == source.parentLodError);
            CHECK(cluster.lodSphere.radius == source.lodSphere.radius);
            CHECK(cluster.lodSphere.center == source.lodSphere.center);
            CHECK(index >= source.firstParent && index < source.firstParent + source.parentCount);
        }

        uint16 last = 0;
        for (const uint16 section : dag.set.TriangleSections(cluster)) {
            CHECK(section >= last);
            last = section;
        }

        for (const uint8 vertex : dag.set.Triangles(cluster)) {
            CHECK(vertex < cluster.vertexCount);
        }

        for (const Vec3& position : dag.set.Positions(cluster)) {
            CHECK(Distance(position, cluster.sphere.center) <=
                  static_cast<double>(cluster.sphere.radius));
        }
    }

    for (const PolyteClusterGroup& group : dag.groups) {
        CHECK(group.childCount > 0 && group.childCount <= PolyteGroupMaxClusters);
        CHECK(group.root == (group.parentCount == 0));
        CHECK(group.root || group.parentCount < group.childCount);
        roots += group.root ? group.childCount : 0;
    }

    CHECK(leafTriangles == dag.leafTriangles);
    CHECK(roots == dag.rootClusters);
}

// UV 조각을 놓는 방식이다.
enum class IslandLayout : uint8 {
    // 조각 하나가 텍스처 한가운데에 있다.
    One,
    // 큰 고리의 앞 절반과 뒤 절반이 서로 떨어진 조각이다.
    Two,
    // 작은 고리의 위아래가 조각 하나를 거울처럼 함께 쓴다.
    Mirrored
};

constexpr float IslandLow = 0.3f;
constexpr float SecondIslandLow = 0.7f;
constexpr float IslandSize = 0.2f;

// 조각을 layout대로 놓은 토러스다.
void MakeIslandTorus(TestMesh& mesh, IslandLayout layout) {
    constexpr float RingTurns = 4.0f;
    MakeTorus(mesh, 96, 48);
    const auto vertices = static_cast<uint32>(mesh.positions.Size());
    if (layout == IslandLayout::Two) {
        // 뒤 절반의 삼각형은 복사한 정점을 쓴다.
        for (uint32 vertex = 0; vertex < vertices; ++vertex) {
            const Vec3 position = mesh.positions[vertex];
            const Vec3 normal = mesh.normals[vertex];
            const Vec2 uv = mesh.texCoords[vertex];
            REQUIRE(mesh.positions.TryPushBack(position));
            REQUIRE(mesh.normals.TryPushBack(normal));
            REQUIRE(mesh.texCoords.TryPushBack(uv));
        }

        for (usize first = 0; first < mesh.indices.Size(); first += 3) {
            const float around = mesh.texCoords[mesh.indices[first]].x +
                                 mesh.texCoords[mesh.indices[first + 1]].x +
                                 mesh.texCoords[mesh.indices[first + 2]].x;
            for (usize corner = first; around > RingTurns * 1.5f && corner < first + 3; ++corner) {
                mesh.indices[corner] += vertices;
            }
        }
    }

    for (uint32 vertex = 0; vertex < mesh.texCoords.Size(); ++vertex) {
        Vec2& uv = mesh.texCoords[vertex];
        const float around = uv.x / RingTurns;
        const float tube =
            layout == IslandLayout::Mirrored ? 1.0f - math::Abs(uv.y * 2.0f - 1.0f) : uv.y;
        float column = IslandLow + around * IslandSize;
        if (layout == IslandLayout::Two) {
            column = vertex < vertices ? IslandLow + around * 2.0f * IslandSize
                                       : SecondIslandLow + (around * 2.0f - 1.0f) * IslandSize;
        }

        uv = Vec2(column, IslandLow + tube * IslandSize);
    }
}

// 삼각형의 세 UV가 모두 같은 조각 안에 있다. 조각 크기의 1%까지는 벗어나도 된다.
bool InsideOneIsland(const PolyteVertexFormat& format, Span<const float> attributes,
                     IslandLayout layout, uint32 a, uint32 b, uint32 c) noexcept {
    constexpr float Allowed = IslandSize * 0.01f;
    const auto inside = [&](uint32 vertex, float left) noexcept {
        const float* const uv = &attributes[vertex * format.Stride() + format.UvAt(0)];
        return uv[0] >= left - Allowed && uv[0] <= left + IslandSize + Allowed &&
               uv[1] >= IslandLow - Allowed && uv[1] <= IslandLow + IslandSize + Allowed;
    };

    const auto within = [&](float left) noexcept {
        return inside(a, left) && inside(b, left) && inside(c, left);
    };

    return within(IslandLow) || (layout == IslandLayout::Two && within(SecondIslandLow));
}

struct ViewCase {
    Vec3d eye;
    double maxPixelError;
};

// 눈 자리와 허용 오차를 바꿔 가며 고른 절단면을 visit에 넘긴다.
template <class Visit>
void ForViews(const PolyteDag& dag, Allocator& allocator, Visit&& visit) {
    constexpr double Distances[] = {120.0, 300.0, 2000.0, 20000.0};
    constexpr double Errors[] = {0.1, 1.0, 8.0};
    for (const double distance : Distances) {
        for (const double error : Errors) {
            PolyteCutView view;
            view.eye = Vec3d(distance, distance * 0.3, -distance * 0.2);
            view.pixelsPerUnit = 1000.0;
            view.maxPixelError = error;
            PolyteCut cut(allocator);
            REQUIRE(SelectPolyteCut(dag, view, cut));
            visit(cut);
        }
    }
}

} // namespace

TEST(PolyteDag_SphereHierarchyIsWatertight) {
    SystemAllocator allocator;
    TestMesh sphere(allocator);
    MakeSphere(sphere, 80, 160, 3);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(sphere.Input(), dag));
    CheckHierarchy(dag);
    CHECK(dag.rootClusters == 1);
    CHECK(dag.leafTriangles == 160u * 2 * 79);
    uint32 most = 0;
    uint32 fewest = ~0u;
    ForViews(dag, allocator, [&](const PolyteCut& cut) {
        CHECK(OpenEdgeCount(dag, cut, allocator) == 0);
        most = math::Max(most, cut.triangleCount);
        fewest = math::Min(fewest, cut.triangleCount);
        // 원본은 반지름 100의 구다. 원본 자체가 면이라 안쪽으로 조금 들어간다.
        CutMesh mesh(allocator);
        GatherCut(dag, cut, mesh);
        double farthest = 0.0;
        for (const Vec3& corner : mesh.corners) {
            farthest = math::Max(farthest, math::Abs(Vec3d(corner).Length() - 100.0));
        }

        CHECK(farthest <= 2.0 * static_cast<double>(cut.error) + 0.1);
    });
    // cluster 하나가 빠지면 열린 모서리가 보인다(위 확인이 헛돌지 않는다).
    PolyteCut holed(allocator);
    REQUIRE(FindPolyteCut(dag, {}, holed));
    REQUIRE(holed.clusters.TryRemoveAtSwap(holed.clusters.Size() / 2));
    CHECK(OpenEdgeCount(dag, holed, allocator) > 0);
    // 멀면 cluster 하나, 가까우면 훨씬 많다.
    CHECK(fewest <= PolyteClusterMaxTriangles);
    CHECK(most > fewest * 20);
}

TEST(PolyteDag_TorusHierarchyIsWatertight) {
    SystemAllocator allocator;
    TestMesh torus(allocator);
    MakeTorus(torus, 160, 64);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(torus.Input(), dag));
    CheckHierarchy(dag);
    CHECK(dag.rootClusters == 1);
    ForViews(dag, allocator,
             [&](const PolyteCut& cut) { CHECK(OpenEdgeCount(dag, cut, allocator) == 0); });
}

TEST(PolyteDag_KeepsSectionBorders) {
    SystemAllocator allocator;
    TestMesh box(allocator);
    MakeSectionBox(box, 48);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(box.Input(), dag));
    CheckHierarchy(dag);
    CHECK(dag.rootClusters == 1);
    ForViews(dag, allocator, [&](const PolyteCut& cut) {
        CHECK(OpenEdgeCount(dag, cut, allocator) == 0);
        double areas[6] = {};
        for (const uint32 index : cut.clusters) {
            const PolyteCluster& cluster = dag.set.clusters[index];
            const Span<const Vec3> positions = dag.set.Positions(cluster);
            const Span<const uint8> triangles = dag.set.Triangles(cluster);
            const Span<const uint16> sections = dag.set.TriangleSections(cluster);
            for (uint32 triangle = 0; triangle < cluster.triangleCount; ++triangle) {
                const uint32 section = sections[triangle];
                const Vec3 corners[] = {positions[triangles[triangle * 3]],
                                        positions[triangles[triangle * 3 + 1]],
                                        positions[triangles[triangle * 3 + 2]]};
                areas[section] += static_cast<double>(
                    Cross(corners[1] - corners[0], corners[2] - corners[0]).Length() * 0.5f);
                // 섹션마다 한 면이므로 꼭짓점이 그 면 위에 있다.
                const float side = section % 2 == 0 ? 100.0f : -100.0f;
                for (const Vec3& corner : corners) {
                    CHECK(math::Abs(corner[section / 2] - side) < 0.01f);
                }
            }
        }

        for (const double area : areas) {
            CHECK(math::Abs(area - 40000.0) < 20.0);
        }
    });
}

TEST(PolyteDag_OpenTerrainOpensOnlyAtTheBorder) {
    SystemAllocator allocator;
    TestMesh terrain(allocator);
    constexpr float Size = 1000.0f;
    MakeTerrain(terrain, 100, Size, 40.0f);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(terrain.Input(), dag));
    CheckHierarchy(dag);
    ForViews(dag, allocator, [&](const PolyteCut& cut) {
        CutMesh mesh(allocator);
        GatherCut(dag, cut, mesh);
        const float slack = 2.0f * cut.error + 0.01f;
        const auto inside = [&](const Vec3& point) noexcept {
            const float edge =
                math::Min(math::Min(point.x, Size - point.x), math::Min(point.y, Size - point.y));
            return edge > slack;
        };
        ForOpenEdges(
            mesh, [&](const Vec3& from, const Vec3& to) { CHECK(!inside(from) && !inside(to)); });
    });
}

TEST(PolyteDag_ReducesDisconnectedCards) {
    SystemAllocator allocator;
    TestMesh cards(allocator);
    MakeCards(cards, 6000);
    const auto areaOf = [&](const PolyteDag& dag, const PolyteCut& cut) noexcept {
        double area = 0.0;
        for (const uint32 index : cut.clusters) {
            area += static_cast<double>(dag.set.clusters[index].surfaceArea);
        }

        return area;
    };
    PolyteDagInput input = cards.Input();
    PolyteDag plain(allocator);
    REQUIRE(BuildPolyteDag(input, plain));
    CheckHierarchy(plain);
    CHECK(plain.rootClusters <= 4);
    input.preserveArea = true;
    PolyteDag kept(allocator);
    REQUIRE(BuildPolyteDag(input, kept));
    CheckHierarchy(kept);

    PolyteCutTarget target;
    target.triangles = 3000;
    PolyteCut plainCut(allocator);
    PolyteCut keptCut(allocator);
    REQUIRE(FindPolyteCut(plain, target, plainCut));
    REQUIRE(FindPolyteCut(kept, target, keptCut));
    const double whole = kept.surfaceArea;
    CHECK(math::Abs(whole - 6000.0 * 36.0) < 100.0);
    // 넓이를 지키면 지키지 않을 때보다 원본에 가깝다.
    CHECK(math::Abs(areaOf(kept, keptCut) - whole) < math::Abs(areaOf(plain, plainCut) - whole));
}

TEST(PolyteDag_BytesDoNotDependOnThreads) {
    SystemAllocator allocator;
    TestMesh sphere(allocator);
    MakeSphere(sphere, 60, 120, 2);
    PolyteDagInput input = sphere.Input();
    PolyteDag serial(allocator);
    REQUIRE(BuildPolyteDag(input, serial));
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
        const PolyteClusterSet& a = serial.set;
        const PolyteClusterSet& b = parallel.set;
        REQUIRE(a.clusters.Size() == b.clusters.Size());
        REQUIRE(a.positions.Size() == b.positions.Size());
        REQUIRE(a.triangles.Size() == b.triangles.Size());
        CHECK(platform::MemoryEquals(a.positions.Data(), b.positions.Data(),
                                     a.positions.Size() * sizeof(Vec3)));
        CHECK(platform::MemoryEquals(a.attributes.Data(), b.attributes.Data(),
                                     a.attributes.Size() * sizeof(float)));
        CHECK(platform::MemoryEquals(a.triangles.Data(), b.triangles.Data(), a.triangles.Size()));
        for (usize index = 0; index < a.clusters.Size(); ++index) {
            CHECK(a.clusters[index].lodError == b.clusters[index].lodError);
            CHECK(a.clusters[index].lodSphere.radius == b.clusters[index].lodSphere.radius);
            CHECK(a.clusters[index].group == b.clusters[index].group);
        }
    }
}

TEST(PolyteDag_AttributesStayValid) {
    SystemAllocator allocator;
    TestMesh sphere(allocator);
    MakeSphere(sphere, 60, 120);
    for (const Vec3& normal : sphere.normals) {
        REQUIRE(sphere.colors.TryPushBack(Vec4(normal.z > 0.0f ? 1.0f : 0.0f, 0.5f, 0.0f, 1.0f)));
    }

    Array<Vec3> tangents(allocator);
    Array<float> signs(allocator);
    for (const Vec3& normal : sphere.normals) {
        const Vec3 across = math::Abs(normal.z) < 0.9f ? Vec3(-normal.y, normal.x, 0.0f)
                                                       : Vec3(0.0f, -normal.z, normal.y);
        REQUIRE(tangents.TryPushBack(across / across.Length()));
        REQUIRE(signs.TryPushBack(-1.0f));
    }

    PolyteDagInput input = sphere.Input();
    input.explicitTangents = true;
    input.vertices.tangents = tangents.View();
    input.vertices.binormalSigns = signs.View();
    constexpr bool Choices[] = {true, false};
    for (const bool lerp : Choices) {
        input.lerpUvs = lerp;
        PolyteDag dag(allocator);
        REQUIRE(BuildPolyteDag(input, dag));
        CheckHierarchy(dag);
        const PolyteVertexFormat& format = dag.set.format;
        CHECK(format.tangents && format.colors && format.texCoordChannels == 1);
        const usize stride = format.AttributeCount();
        CHECK(stride == 13);
        for (const PolyteCluster& cluster : dag.set.clusters) {
            const Span<const float> attributes = dag.set.Attributes(cluster);
            const Span<const Vec3> positions = dag.set.Positions(cluster);
            for (uint32 vertex = 0; vertex < cluster.vertexCount; ++vertex) {
                const float* const values = &attributes[vertex * stride];
                const Vec3 normal(values[0], values[1], values[2]);
                const Vec3 tangent(values[3], values[4], values[5]);
                CHECK(math::Abs(normal.Length() - 1.0f) < 1.0e-3f);
                CHECK(math::Abs(tangent.Length() - 1.0f) < 1.0e-3f);
                CHECK(math::Abs(normal.x * tangent.x + normal.y * tangent.y +
                                normal.z * tangent.z) < 1.0e-3f);
                CHECK(values[6] == -1.0f);
                CHECK(values[7] >= 0.0f && values[7] <= 1.0f);
                // 법선이 바깥을 본다.
                const Vec3& position = positions[vertex];
                CHECK(normal.x * position.x + normal.y * position.y + normal.z * position.z >
                      50.0f);
                if (!lerp) {
                    // 섞지 않은 U는 원래 격자의 값이다.
                    const float column = values[format.UvAt(0)] * 120.0f;
                    CHECK(math::Abs(column - math::Round(column)) < 1.0e-3f);
                }
            }
        }
    }
}

TEST(PolyteDag_KeepsUvsInsideTheirIsland) {
    // 이음매를 넘어 줄이면 새 정점의 UV가 조각 밖으로 나가 옆 조각의 색을 읽는다. 줄인 정점의 UV가
    // 조각 크기의 1%보다 멀리 나가지 않는지, 한 삼각형이 두 조각을 함께 쓰지 않는지 본다.
    // 조각이 둘이거나 거울로 접히면 많이 줄인 단계는 이음매를 넘을 수 있으므로(2.2절) 자세한 단계만
    // 본다.
    struct Case {
        IslandLayout layout;
        uint32 lastLevel;
        uint32 fallbackTriangles;
    };

    constexpr Case Cases[] = {{IslandLayout::One, NumericLimits<uint32>::Max(), 600},
                              {IslandLayout::Two, 2, 2304},
                              {IslandLayout::Mirrored, 2, 2304}};
    SystemAllocator allocator;
    for (const Case& test : Cases) {
        TestMesh torus(allocator);
        MakeIslandTorus(torus, test.layout);
        PolyteDag dag(allocator);
        REQUIRE(BuildPolyteDag(torus.Input(), dag));
        CheckHierarchy(dag);
        const PolyteVertexFormat& format = dag.set.format;
        REQUIRE(format.texCoordChannels == 1);
        uint32 reduced = 0;
        for (const PolyteCluster& cluster : dag.set.clusters) {
            if (cluster.level > test.lastLevel) {
                continue;
            }

            reduced += cluster.level != 0 ? 1 : 0;
            const Span<const uint8> triangles = dag.set.Triangles(cluster);
            for (usize first = 0; first < triangles.Size(); first += 3) {
                CHECK(InsideOneIsland(format, dag.set.Attributes(cluster), test.layout,
                                      triangles[first], triangles[first + 1],
                                      triangles[first + 2]));
            }
        }

        CHECK(reduced > 0);
        PolyteFallbackSettings settings;
        settings.targetTriangles = test.fallbackTriangles;
        PolyteFallbackMesh fallback(allocator);
        REQUIRE(BuildPolyteFallback(dag, settings, fallback));
        CheckShape(fallback);
        CHECK(!fallback.indices.IsEmpty());
        CHECK(fallback.indices.Size() / 3 <= test.fallbackTriangles);
        for (usize first = 0; first < fallback.indices.Size(); first += 3) {
            CHECK(InsideOneIsland(fallback.format, fallback.attributes.View(), test.layout,
                                  fallback.indices[first], fallback.indices[first + 1],
                                  fallback.indices[first + 2]));
        }
    }
}

TEST(PolyteDag_LongEdgesRaiseTheError) {
    SystemAllocator allocator;
    TestMesh box(allocator);
    MakeSectionBox(box, 32);
    PolyteDagInput input = box.Input();
    input.maxEdgeLengthFactor = 10.0f;
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(input, dag));
    CheckHierarchy(dag);
    for (const PolyteCluster& cluster : dag.set.clusters) {
        CHECK(cluster.level == 0 || cluster.lodError >= cluster.edgeLength / 10.0f);
    }
}

TEST(PolyteDag_HandlesSmallAndBadInput) {
    SystemAllocator allocator;
    PolyteDag dag(allocator);
    TestMesh empty(allocator);
    REQUIRE(BuildPolyteDag(empty.Input(), dag));
    CHECK(dag.groups.IsEmpty() && dag.set.clusters.IsEmpty() && dag.rootClusters == 0);
    PolyteCut cut(allocator);
    REQUIRE(FindPolyteCut(dag, {}, cut));
    CHECK(cut.clusters.IsEmpty() && cut.triangleCount == 0);
    REQUIRE(SelectPolyteCut(dag, {}, cut));
    CHECK(cut.clusters.IsEmpty());

    TestMesh card(allocator);
    MakeCards(card, 1);
    REQUIRE(BuildPolyteDag(card.Input(), dag));
    CheckHierarchy(dag);
    CHECK(dag.rootClusters == 1 && dag.leafTriangles == 2 && dag.groups.Size() == 1);

    // 두 꼭짓점이 같은 자리인 삼각형만 있으면 빈 계층이다.
    TestMesh flat(allocator);
    MakeCards(flat, 1);
    flat.positions[1] = flat.positions[0];
    flat.positions[2] = flat.positions[0];
    REQUIRE(BuildPolyteDag(flat.Input(), dag));
    CHECK(dag.set.clusters.IsEmpty());

    REQUIRE(BuildPolyteDag(card.Input(), dag));
    TestMesh bad(allocator);
    MakeCards(bad, 1);
    bad.positions[3].y = platform::PlatformMath::QuietNaN<float>();
    auto failed = BuildPolyteDag(bad.Input(), dag);
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    PolyteDagInput input = card.Input();
    input.indices = input.indices.Left(4);
    failed = BuildPolyteDag(input, dag);
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    input = card.Input();
    input.explicitTangents = true;
    failed = BuildPolyteDag(input, dag);
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    // 실패하면 앞 결과가 그대로다.
    CHECK(dag.rootClusters == 1 && dag.leafTriangles == 2);
}

TEST(PolyteDag_ReportsTooManyMaterials) {
    SystemAllocator allocator;
    TestMesh cards(allocator);
    // 삼각형 80개는 한 cluster에 든다.
    MakeCards(cards, 40);
    for (usize triangle = 0; triangle < cards.sections.Size(); ++triangle) {
        cards.sections[triangle] = static_cast<uint16>(triangle);
    }

    PolyteDag dag(allocator);
    PolyteDagIssue issue = PolyteDagIssue::None;
    auto failed = BuildPolyteDag(cards.Input(), dag, &issue);
    CHECK(!failed && failed.Error() == ErrorCode::Unsupported);
    CHECK(issue == PolyteDagIssue::TooManyMaterials);
    for (uint16& section : cards.sections) {
        section = static_cast<uint16>(section % 64);
    }

    REQUIRE(BuildPolyteDag(cards.Input(), dag, &issue));
    CHECK(issue == PolyteDagIssue::None);
}

TEST(PolyteCut_FindsTargetsAndTrims) {
    SystemAllocator allocator;
    TestMesh sphere(allocator);
    MakeSphere(sphere, 80, 160);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(sphere.Input(), dag));
    PolyteCut leaves(allocator);
    REQUIRE(FindPolyteCut(dag, {}, leaves));
    CHECK(leaves.triangleCount == dag.leafTriangles && leaves.error == 0.0f);

    uint32 previous = 0;
    constexpr uint32 Targets[] = {100, 1000, 5000, 12000};
    for (const uint32 triangles : Targets) {
        PolyteCutTarget target;
        target.triangles = triangles;
        PolyteCut cut(allocator);
        REQUIRE(FindPolyteCut(dag, target, cut));
        // 한 묶음을 펼칠 때 느는 만큼만 넘친다.
        CHECK(cut.triangleCount > triangles);
        CHECK(cut.triangleCount <= triangles + PolyteGroupMaxClusters * PolyteClusterMaxTriangles);
        CHECK(cut.triangleCount >= previous);
        CHECK(OpenEdgeCount(dag, cut, allocator) == 0);
        previous = cut.triangleCount;
        target.extraTriangles = 2000;
        PolyteCut wider(allocator);
        REQUIRE(FindPolyteCut(dag, target, wider));
        CHECK(wider.triangleCount > cut.triangleCount || cut.triangleCount == dag.leafTriangles);
    }

    PolyteCutTarget byError;
    byError.triangles = ~0u;
    byError.error = 0.5f;
    PolyteCut coarse(allocator);
    REQUIRE(FindPolyteCut(dag, byError, coarse));
    CHECK(coarse.error < 0.5f && coarse.triangleCount < dag.leafTriangles / 2);
    CHECK(OpenEdgeCount(dag, coarse, allocator) == 0);

    REQUIRE(TrimPolyteDag(dag, byError));
    CHECK(dag.leafTriangles == coarse.triangleCount && dag.rootClusters == 1);
    PolyteCut trimmed(allocator);
    REQUIRE(FindPolyteCut(dag, {}, trimmed));
    CHECK(trimmed.triangleCount == coarse.triangleCount && trimmed.error == coarse.error);
    for (const PolyteCluster& cluster : dag.set.clusters) {
        const PolyteClusterGroup& group = dag.groups[cluster.group];
        CHECK(group.parentLodError >= cluster.lodError);
        CHECK(cluster.generatingGroup == PolyteNoGroup || cluster.generatingGroup < cluster.group);
    }

    // 자른 잎은 오차가 0이 아니어도 가까이에서 고른다.
    ForViews(dag, allocator, [&](const PolyteCut& cut) {
        CHECK(OpenEdgeCount(dag, cut, allocator) == 0);
        CHECK(cut.triangleCount > 0);
    });
}

TEST(PolyteCut_RelativeErrorUnitFollowsTheSmallerArea) {
    SystemAllocator allocator;
    PolyteDag dag(allocator);
    dag.boxMax = Vec3(100.0f, 100.0f, 100.0f);
    dag.surfaceArea = 1.0e9;
    // 상자 겉넓이 60000이 작다.
    CHECK(math::Abs(PolyteRelativeErrorUnit(dag) - 2.4494897f) < 1.0e-5f);
    dag.surfaceArea = 5000.0;
    CHECK(math::Abs(PolyteRelativeErrorUnit(dag) - 1.0f) < 1.0e-6f);
}
} // namespace polyte_dag_tests_file
