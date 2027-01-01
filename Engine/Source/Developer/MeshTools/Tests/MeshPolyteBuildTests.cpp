#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <MeshReduction/MeshVertexOrder.h>
#include <PolyteData/PolytePageView.h>
#include <Platform/PlatformMath.h>
#include <PolyteBuild/PolyteFallback.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

#include "../Private/MeshPolyteBuild.h"
#include "../Private/MeshPolyteSettings.h"
#include "../Private/MeshPolyteSource.h"

// 정적 메시 빌드 결과에서 Polyte와 대체 메시를 만드는 시험이다(Docs/Design/Polyte 3.5절).
using namespace rocks;
using namespace rocks::mesh_cook;

namespace mesh_polyte_build_tests_file {
namespace {

constexpr uint32 Cells = 64;
constexpr float CellSize = 5.0f;
constexpr float ColorTolerance = 1.0e-6f;

float HillHeight(float x, float y) noexcept {
    return 20.0f * platform::PlatformMath::Sin(x * 0.03f) * platform::PlatformMath::Cos(y * 0.04f);
}

// 언덕진 정사각형이다. U는 가운데 선에서 거울처럼 접힌다. 섹션은 왼쪽, 오른쪽, 빈 것 하나다.
bool MakeHill(StaticMeshBuildResult& mesh, bool uv = true, bool colors = true) noexcept {
    const uint32 side = Cells + 1;
    mesh.texCoordChannels = uv ? 2 : 0;
    for (uint32 y = 0; y < side; ++y) {
        for (uint32 x = 0; x < side; ++x) {
            const float px = static_cast<float>(x) * CellSize;
            const float py = static_cast<float>(y) * CellSize;
            const float dx = (HillHeight(px + 0.5f, py) - HillHeight(px - 0.5f, py));
            const float dy = (HillHeight(px, py + 0.5f) - HillHeight(px, py - 0.5f));
            const float length = platform::PlatformMath::Sqrt(dx * dx + dy * dy + 1.0f);
            const Color color(static_cast<uint8>(x * 3), static_cast<uint8>(y * 3), 128, 255);
            const LinearColor linear = LinearColor::FromSRGB(color);
            if (!mesh.positions.TryPushBack(Vec3(px, py, HillHeight(px, py))) ||
                !mesh.normals.TryPushBack(Vec3(-dx / length, -dy / length, 1.0f / length)) ||
                !mesh.tangents.TryPushBack(Vec3(1.0f, 0.0f, 0.0f)) ||
                !mesh.binormalSigns.TryPushBack(1.0f) ||
                (colors &&
                 !mesh.colors.TryPushBack(Vec4(linear.r, linear.g, linear.b, linear.a)))) {
                return false;
            }
        }
    }

    for (uint32 channel = 0; channel < mesh.texCoordChannels; ++channel) {
        for (uint32 y = 0; y < side; ++y) {
            for (uint32 x = 0; x < side; ++x) {
                const uint32 folded = channel == 0 ? math::Min(x, Cells - x) : x;
                if (!mesh.texCoords.TryPushBack(
                        Vec2(static_cast<float>(folded) / static_cast<float>(Cells),
                             static_cast<float>(y) / static_cast<float>(Cells)))) {
                    return false;
                }
            }
        }
    }

    for (uint32 half = 0; half < 2; ++half) {
        MeshBuildSection section;
        section.materialIndex = half + 3;
        section.castShadow = half == 0;
        section.firstIndex = static_cast<uint32>(mesh.indices.Size());
        for (uint32 y = 0; y < Cells; ++y) {
            for (uint32 x = half * Cells / 2; x < (half + 1) * Cells / 2; ++x) {
                const uint32 corner = y * side + x;
                // 법선 쪽에서 보아 시계 방향이다.
                const uint32 corners[] = {corner, corner + side + 1, corner + 1,
                                          corner, corner + side,     corner + side + 1};
                if (!mesh.indices.TryAppend(Span<const uint32>(corners, 6))) {
                    return false;
                }
            }
        }

        section.triangleCount = static_cast<uint32>(mesh.indices.Size() - section.firstIndex) / 3;
        if (!mesh.sections.TryPushBack(section)) {
            return false;
        }
    }

    MeshBuildSection empty;
    empty.materialIndex = 9;
    return mesh.sections.TryPushBack(empty).IsOk();
}

// 정점이 경도 이음매와 극점에서 나뉜 구다. skewed면 이음매 양쪽과 아래 극점의 위치가 계산 오차만큼
// 어긋난다(도구가 만든 메시에 흔하다).
bool MakeSphere(uint32 rings, uint32 slices, bool skewed, StaticMeshBuildResult& mesh) noexcept {
    constexpr float Radius = 50.0f;
    mesh.texCoordChannels = 1;
    for (uint32 ring = 0; ring <= rings; ++ring) {
        const float v = static_cast<float>(ring) / static_cast<float>(rings);
        const float across = math::Sin(v * math::Pi<float>);
        for (uint32 slice = 0; slice <= slices; ++slice) {
            const float u = static_cast<float>(slice) / static_cast<float>(slices);
            const float angle = u * 2.0f * math::Pi<float>;
            const Vec3 around(math::Cos(angle), math::Sin(angle), 0.0f);
            const Vec3 normal(around.x * across, around.y * across, math::Cos(v * math::Pi<float>));
            Vec3 position = normal * Radius;
            if (!skewed && (ring == 0 || ring == rings)) {
                position = Vec3(0.0f, 0.0f, ring == 0 ? Radius : -Radius);
            } else if (!skewed && slice == slices) {
                position = mesh.positions[static_cast<usize>(ring) * (slices + 1)];
            }

            if (!mesh.positions.TryPushBack(position) || !mesh.normals.TryPushBack(normal) ||
                !mesh.tangents.TryPushBack(Vec3(-around.y, around.x, 0.0f)) ||
                !mesh.binormalSigns.TryPushBack(1.0f) || !mesh.texCoords.TryPushBack(Vec2(u, v))) {
                return false;
            }
        }
    }

    const uint32 side = slices + 1;
    for (uint32 ring = 0; ring < rings; ++ring) {
        for (uint32 slice = 0; slice < slices; ++slice) {
            const uint32 a = ring * side + slice;
            const uint32 b = a + side;
            const uint32 lower[] = {a, b, b + 1};
            const uint32 upper[] = {a, b + 1, a + 1};
            if ((ring + 1 != rings && !mesh.indices.TryAppend(Span<const uint32>(lower, 3))) ||
                (ring != 0 && !mesh.indices.TryAppend(Span<const uint32>(upper, 3)))) {
                return false;
            }
        }
    }

    MeshBuildSection section;
    section.triangleCount = static_cast<uint32>(mesh.indices.Size() / 3);
    section.maxVertex = mesh.VertexCount() - 1;
    return mesh.sections.TryPushBack(section).IsOk();
}

// 한 삼각형만 쓰는 변의 수다. 위치가 똑같은 정점만 붙은 것으로 본다.
usize OpenEdges(Span<const Vec3> positions, Span<const uint32> indices, Allocator& allocator) {
    Array<uint32> places(allocator);
    CHECK(places.TryResize(positions.Size()));
    CHECK(FindSharedPositions(positions, places.View()));
    Array<uint64> edges(allocator);
    for (usize corner = 0; corner < indices.Size(); ++corner) {
        const usize next = corner % 3 == 2 ? corner - 2 : corner + 1;
        const uint32 from = places[indices[corner]];
        const uint32 to = places[indices[next]];
        const uint64 low = math::Min(from, to);
        const uint64 high = math::Max(from, to);
        // 방향을 끝 bit에 적는다.
        CHECK(edges.TryPushBack(low << 33 | high << 1 | (from < to ? 1 : 0)));
    }

    algo::Sort(edges.View());
    usize open = 0;
    for (usize begin = 0; begin < edges.Size();) {
        usize end = begin;
        int32 balance = 0;
        for (; end < edges.Size() && edges[end] >> 1 == edges[begin] >> 1; ++end) {
            balance += (edges[end] & 1) != 0 ? 1 : -1;
        }

        open += balance != 0 ? 1 : 0;
        begin = end;
    }

    return open;
}

usize OpenEdges(const StaticMeshBuildResult& mesh, Allocator& allocator) {
    return OpenEdges(mesh.positions.View(), mesh.indices.View(), allocator);
}

template <class T>
bool SameValues(const Array<T>& left, const Array<T>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

VirtualGeometrySettings Settings() noexcept {
    VirtualGeometrySettings settings;
    settings.enabled = true;
    settings.fallbackTarget = VirtualGeometryFallbackTarget::PercentTriangles;
    settings.fallbackPercentTriangles = 0.1f;
    return settings;
}

} // namespace

TEST(MeshPolyteBuild_FallbackKeepsTheMeshShape) {
    SystemAllocator allocator;
    StaticMeshBuildResult mesh(allocator);
    REQUIRE(MakeHill(mesh));
    MeshPolyteBuild built(allocator);
    REQUIRE(BuildStaticMeshPolyte(mesh, Settings(), nullptr, nullptr, built));
    CHECK(built.issue == PolyteCookIssue::None);
    CHECK(built.leafTriangles == Cells * Cells * 2);
    CHECK(built.rootClusters != 0 && built.rootClusters <= 8);
    CHECK(built.encoded.tangentBits == 0 && built.encoded.format.colors);
    CHECK(built.encoded.format.texCoordChannels == 2);
    REQUIRE(built.hasFallback);

    const StaticMeshBuildResult& fallback = built.fallback;
    const usize vertices = fallback.positions.Size();
    CHECK(fallback.indices.Size() / 3 <= built.leafTriangles / 10);
    CHECK(fallback.indices.Size() / 3 >= built.leafTriangles / 12);
    CHECK(fallback.normals.Size() == vertices && fallback.tangents.Size() == vertices &&
          fallback.binormalSigns.Size() == vertices && fallback.colors.Size() == vertices &&
          fallback.texCoordChannels == 2 && fallback.texCoords.Size() == vertices * 2);
    CHECK(fallback.bounds.boxMin.x == 0.0 && fallback.bounds.boxMax.x == Cells * CellSize);
    CHECK(fallback.maxDeviation > 0.0f && fallback.maxDeviation < 5.0f);
    CHECK(built.fallbackError == fallback.maxDeviation);

    // 섹션의 차례와 값은 원본과 같고 빈 섹션도 남는다.
    REQUIRE(fallback.sections.Size() == 3);
    uint32 triangles = 0;
    for (usize index = 0; index < 3; ++index) {
        const MeshBuildSection& section = fallback.sections[index];
        CHECK(section.materialIndex == mesh.sections[index].materialIndex &&
              section.castShadow == mesh.sections[index].castShadow);
        triangles += section.triangleCount;
        for (uint32 at = 0; at < section.triangleCount * 3; ++at) {
            const uint32 vertex = fallback.indices[section.firstIndex + at];
            REQUIRE(vertex < vertices);
            CHECK(vertex >= section.minVertex && vertex <= section.maxVertex);
        }
    }

    CHECK(fallback.sections[0].triangleCount != 0 && fallback.sections[1].triangleCount != 0 &&
          fallback.sections[2].triangleCount == 0);
    CHECK(triangles * 3 == fallback.indices.Size());

    // 접힌 U 때문에 가운데 선의 왼쪽과 오른쪽은 tangent가 반대다. 채널 1은 U가 X와 같다.
    for (usize vertex = 0; vertex < vertices; ++vertex) {
        const Vec3 normal = fallback.normals[vertex];
        const Vec3 tangent = fallback.tangents[vertex];
        CHECK(math::Abs(Dot(normal, normal) - 1.0f) < 1.0e-3f);
        CHECK(math::Abs(Dot(tangent, tangent) - 1.0f) < 1.0e-3f);
        CHECK(math::Abs(Dot(normal, tangent)) < 1.0e-2f);
        CHECK(math::Abs(fallback.binormalSigns[vertex]) == 1.0f);
        const float middle = static_cast<float>(Cells) * CellSize * 0.5f;
        const float x = fallback.positions[vertex].x;
        const Vec2 first = fallback.texCoords[vertex];
        const Vec2 second = fallback.texCoords[vertices + vertex];
        CHECK(math::Abs(second.x * static_cast<float>(Cells) * CellSize - x) < 2.0f);
        CHECK(math::Abs((middle - math::Abs(x - middle)) / (middle * 2.0f) - first.x) < 0.01f);
    }

    for (const MeshBuildSection& section : fallback.sections) {
        const float side = &section == &fallback.sections[0] ? 1.0f : -1.0f;
        for (uint32 at = 0; at < section.triangleCount * 3; ++at) {
            const uint32 vertex = fallback.indices[section.firstIndex + at];
            CHECK(fallback.tangents[vertex].x * side > 0.5f);
            CHECK(fallback.binormalSigns[vertex] == side);
        }
    }
}

// 정점 색은 sRGB byte로 저장한 것과 같은 값으로 돌아온다. 줄이지 않는 정점의 색을 본다.
// 이음매와 아래 극점이 조금 어긋난 구다. 떨어진 것으로 보면 대체 메시의 이음매가 벌어지고, 목표가
// 작으면 모두 없어져 말없이 원본이 쓰였다. 위치를 맞춘 구와 똑같이 줄어야 한다.
TEST(MeshPolyteBuild_NearlyClosedSeamsStayClosed) {
    SystemAllocator allocator;
    StaticMeshBuildResult skewed(allocator);
    StaticMeshBuildResult exact(allocator);
    REQUIRE(MakeSphere(128, 512, true, skewed) && MakeSphere(128, 512, false, exact));
    constexpr uint32 Triangles = 130048;
    REQUIRE(skewed.indices.Size() / 3 == Triangles);
    CHECK(OpenEdges(skewed, allocator) != 0 && OpenEdges(exact, allocator) == 0);
    VirtualGeometrySettings settings = Settings();
    settings.shapePreservation = VirtualGeometryShapePreservation::PreserveArea;
    const uint32 targets[] = {1000, 200, 64};
    for (const uint32 target : targets) {
        settings.fallbackPercentTriangles =
            static_cast<float>(target) / static_cast<float>(Triangles);
        MeshPolyteBuild built(allocator);
        MeshPolyteBuild wanted(allocator);
        REQUIRE(BuildStaticMeshPolyte(skewed, settings, nullptr, nullptr, built));
        REQUIRE(BuildStaticMeshPolyte(exact, settings, nullptr, nullptr, wanted));
        REQUIRE(built.hasFallback && wanted.hasFallback);
        const usize triangles = built.fallback.indices.Size() / 3;
        CHECK(triangles <= target + 1 && triangles + 8 >= target);
        CHECK(OpenEdges(built.fallback, allocator) == 0);
        CHECK(built.fallbackError > 0.0f && built.fallbackError < 1.5f * wanted.fallbackError);
        CHECK(built.leafTriangles == Triangles && built.rootClusters == wanted.rootClusters);
    }
}

// 계층의 거친 단계에도 이음매가 벌어지지 않는다.
TEST(MeshPolyteBuild_NearlyClosedSeamsStayClosedInTheHierarchy) {
    SystemAllocator allocator;
    StaticMeshBuildResult mesh(allocator);
    REQUIRE(MakeSphere(96, 192, true, mesh));
    PolyteSourceArrays source(allocator);
    REQUIRE(FillPolyteSource(mesh, {}, source));
    PolyteDagInput input = MeshPolyteDagInput(Settings(), nullptr, &allocator);
    input.vertices = PolyteVerticesOf(mesh, source);
    input.indices = mesh.indices.View();
    input.triangleSections = source.sections.View();
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteDag(input, dag));
    const uint32 targets[] = {40000, 10000, 3000, 1000, 200};
    for (const uint32 triangles : targets) {
        PolyteCutTarget target;
        target.triangles = triangles;
        PolyteFallbackMesh cut(allocator);
        REQUIRE(ExpandPolyteMesh(dag, target, nullptr, cut));
        CHECK(!cut.indices.IsEmpty());
        CHECK(OpenEdges(cut.positions.View(), cut.indices.View(), allocator) == 0);
    }
}

TEST(MeshPolyteBuild_ColorsRoundTrip) {
    SystemAllocator allocator;
    StaticMeshBuildResult mesh(allocator);
    REQUIRE(MakeHill(mesh, false));
    const LinearColor expected = LinearColor::FromSRGB(Color(10, 20, 30, 40));
    for (Vec4& color : mesh.colors) {
        color = Vec4(expected.r, expected.g, expected.b, expected.a);
    }

    MeshPolyteBuild built(allocator);
    REQUIRE(BuildStaticMeshPolyte(mesh, Settings(), nullptr, nullptr, built));
    REQUIRE(built.hasFallback && !built.fallback.colors.IsEmpty());
    for (const Vec4& color : built.fallback.colors) {
        CHECK(math::Abs(color.x - expected.r) < ColorTolerance &&
              math::Abs(color.y - expected.g) < ColorTolerance &&
              math::Abs(color.z - expected.b) < ColorTolerance &&
              math::Abs(color.w - expected.a) < ColorTolerance);
    }

    const PolyteEncodedPage& page = built.encoded.pages[0];
    auto opened = PolytePageView::Open(built.encoded.PageWords(page), 3);
    REQUIRE(opened);
    const PolytePageVertex vertex = opened.Value().Attributes(opened.Value().Cluster(0), 0);
    const Vec4 bytes = vertex.color * 255.0f;
    CHECK(math::Round(bytes.x) == 10.0f && math::Round(bytes.y) == 20.0f &&
          math::Round(bytes.z) == 30.0f && math::Round(bytes.w) == 40.0f);
    // UV가 없어도 tangent는 있다.
    CHECK(built.fallback.texCoordChannels == 0 &&
          built.fallback.tangents.Size() == built.fallback.positions.Size());
}

TEST(MeshPolyteBuild_FollowsTheSettings) {
    SystemAllocator allocator;
    StaticMeshBuildResult mesh(allocator);
    REQUIRE(MakeHill(mesh));
    const auto build = [&](const VirtualGeometrySettings& settings, MeshPolyteBuild& out) noexcept {
        return BuildStaticMeshPolyte(mesh, settings, nullptr, nullptr, out).IsOk() &&
               out.issue == PolyteCookIssue::None;
    };

    // 100%와 오차 0은 줄이지 않는다.
    VirtualGeometrySettings settings = Settings();
    settings.fallbackPercentTriangles = 1.0f;
    MeshPolyteBuild whole(allocator);
    REQUIRE(build(settings, whole));
    CHECK(!whole.hasFallback && whole.fallback.indices.IsEmpty() && whole.fallbackError == 0.0f);
    settings.fallbackTarget = VirtualGeometryFallbackTarget::RelativeError;
    settings.fallbackRelativeError = 0.0f;
    MeshPolyteBuild exact(allocator);
    REQUIRE(build(settings, exact));
    CHECK(!exact.hasFallback);

    // 큰 오차를 허락하면 더 적게 남고, 자동은 상대 오차 1과 같다.
    settings.fallbackRelativeError = 1.0f;
    MeshPolyteBuild one(allocator);
    REQUIRE(build(settings, one));
    settings.fallbackRelativeError = 4.0f;
    MeshPolyteBuild coarse(allocator);
    REQUIRE(build(settings, coarse));
    REQUIRE(one.hasFallback && coarse.hasFallback);
    CHECK(coarse.fallback.indices.Size() < one.fallback.indices.Size());
    settings.fallbackTarget = VirtualGeometryFallbackTarget::Auto;
    MeshPolyteBuild automatic(allocator);
    REQUIRE(build(settings, automatic));
    CHECK(SameValues(automatic.fallback.indices, one.fallback.indices));

    // 원본을 버리면 가장 자세한 단계가 성기다. 묶음째 버리므로 목표보다 조금 많이 남는다.
    settings.keepPercentTriangles = 0.25f;
    MeshPolyteBuild trimmed(allocator);
    REQUIRE(build(settings, trimmed));
    CHECK(trimmed.leafTriangles >= whole.leafTriangles / 4 &&
          trimmed.leafTriangles < whole.leafTriangles / 2);
    CHECK(trimmed.encoded.clusterCount < whole.encoded.clusterCount);

    // 저장한 tangent를 쓰면 대체 메시의 tangent도 그것에서 나온다.
    settings = Settings();
    settings.explicitTangents = true;
    settings.tangentPrecision = 9;
    settings.normalPrecision = 10;
    settings.positionPrecision = 6;
    MeshPolyteBuild stored(allocator);
    REQUIRE(build(settings, stored));
    CHECK(stored.encoded.tangentBits == 9 && stored.encoded.normalBits == 10 &&
          stored.encoded.positionPrecision == 6);
    for (const Vec3& tangent : stored.fallback.tangents) {
        CHECK(tangent.x > 0.5f);
    }
}

// Voxelize는 voxel 단계를 만들고, 대체 메시는 삼각형으로 남는다. 넓이를 지키는 축소와 함께 쓰지
// 않는다. 설정 여섯은 저마다 결과를 바꾼다(Docs/Design/Polyte 10.5절).
TEST(MeshPolyteBuild_Voxelizes) {
    SystemAllocator allocator;
    StaticMeshBuildResult mesh(allocator);
    REQUIRE(MakeHill(mesh));
    using Preservation = VirtualGeometryShapePreservation;
    VirtualGeometrySettings settings = Settings();
    settings.shapePreservation = Preservation::Voxelize;
    settings.voxelLevel = 1;
    settings.numRays = 16;
    MeshPolyteBuild base(allocator);
    REQUIRE(BuildStaticMeshPolyte(mesh, settings, nullptr, nullptr, base));
    REQUIRE(base.issue == PolyteCookIssue::None);
    CHECK(base.encoded.voxelClusterCount != 0 &&
          base.encoded.voxelClusterCount < base.encoded.clusterCount);
    CHECK(base.encoded.brickCount >= base.encoded.voxelClusterCount &&
          base.encoded.voxelCount >= base.encoded.brickCount);
    CHECK(base.leafTriangles == Cells * Cells * 2);
    REQUIRE(base.hasFallback);
    CHECK(base.fallback.indices.Size() / 3 <= base.leafTriangles / 10 &&
          !base.fallback.indices.IsEmpty());

    // 적은 수와 page를 읽어 센 수가 같다.
    uint32 voxelClusters = 0;
    uint32 bricks = 0;
    uint32 voxels = 0;
    for (const PolyteEncodedPage& page : base.encoded.pages) {
        auto opened = PolytePageView::Open(base.encoded.PageWords(page), 3);
        REQUIRE(opened);
        for (uint32 index = 0; index < opened.Value().ClusterCount(); ++index) {
            const PolytePageCluster cluster = opened.Value().Cluster(index);
            voxelClusters += cluster.brickCount != 0 ? 1 : 0;
            bricks += cluster.brickCount;
            voxels += cluster.brickCount != 0 ? cluster.vertexCount : 0;
        }
    }

    CHECK(voxelClusters == base.encoded.voxelClusterCount && bricks == base.encoded.brickCount &&
          voxels == base.encoded.voxelCount);

    // 광선 수는 16의 배수로 올린다.
    const auto same = [&](const VirtualGeometrySettings& changed) noexcept {
        MeshPolyteBuild built(allocator);
        CHECK(BuildStaticMeshPolyte(mesh, changed, nullptr, nullptr, built));
        CHECK(built.issue == PolyteCookIssue::None);
        return SameValues(built.encoded.pageWords, base.encoded.pageWords);
    };
    VirtualGeometrySettings changed = settings;
    changed.numRays = 2;
    CHECK(same(changed));
    void (*const changes[])(VirtualGeometrySettings&) = {
        [](VirtualGeometrySettings& value) { value.numRays = 17; },
        [](VirtualGeometrySettings& value) { value.voxelLevel = 2; },
        [](VirtualGeometrySettings& value) { value.separable = true; },
        [](VirtualGeometrySettings& value) { value.rayBackUp = 4.0f; },
        [](VirtualGeometrySettings& value) { value.voxelNdf = false; },
        [](VirtualGeometrySettings& value) { value.voxelOpacity = true; },
        [](VirtualGeometrySettings& value) {
            value.shapePreservation = Preservation::PreserveArea;
        },
    };
    for (const auto change : changes) {
        changed = settings;
        change(changed);
        CHECK(!same(changed));
    }
}

TEST(MeshPolyteBuild_VoxelSettings) {
    VirtualGeometrySettings settings = Settings();
    // Voxelize가 아니면 값을 보지 않는다.
    settings.voxelLevel = -1;
    settings.numRays = -5;
    settings.rayBackUp = platform::PlatformMath::QuietNaN<float>();
    CHECK(AreMeshVoxelSettingsValid(settings) && !MeshVoxelSettings(settings).enabled);
    settings.shapePreservation = VirtualGeometryShapePreservation::PreserveArea;
    CHECK(AreMeshVoxelSettingsValid(settings) && !MeshVoxelSettings(settings).enabled);

    settings = Settings();
    settings.shapePreservation = VirtualGeometryShapePreservation::Voxelize;
    settings.voxelLevel = 3;
    settings.separable = true;
    settings.rayBackUp = 2.0f;
    settings.voxelNdf = false;
    settings.voxelOpacity = true;
    CHECK(AreMeshVoxelSettingsValid(settings));
    const PolyteVoxelSettings voxels = MeshVoxelSettings(settings);
    CHECK(voxels.enabled && voxels.level == 3 && voxels.rayCount == 64 && voxels.separable &&
          voxels.rayBackUp == 2.0f && !voxels.normalDistribution && voxels.opacity);
    settings.separable = false;
    settings.voxelNdf = true;
    settings.voxelOpacity = false;
    const PolyteVoxelSettings other = MeshVoxelSettings(settings);
    CHECK(!other.separable && other.normalDistribution && !other.opacity);
    const struct {
        int32 rays;
        uint32 expected;
    } cases[] = {{0, 1},       {1, 1},       {2, 16},
                 {16, 16},     {17, 32},     {1009, 1024},
                 {1024, 1024}, {5000, 1024}, {NumericLimits<int32>::Max(), 1024}};
    for (const auto& item : cases) {
        settings.numRays = item.rays;
        CHECK(MeshVoxelSettings(settings).rayCount == item.expected);
    }

    // 틀린 값은 빌드도 거절한다.
    SystemAllocator allocator;
    StaticMeshBuildResult mesh(allocator);
    REQUIRE(MakeHill(mesh));
    void (*const breaks[])(VirtualGeometrySettings&) = {
        [](VirtualGeometrySettings& value) { value.voxelLevel = -1; },
        [](VirtualGeometrySettings& value) { value.numRays = -1; },
        [](VirtualGeometrySettings& value) { value.rayBackUp = -0.5f; },
        [](VirtualGeometrySettings& value) {
            value.rayBackUp = platform::PlatformMath::QuietNaN<float>();
        },
        [](VirtualGeometrySettings& value) {
            value.rayBackUp = platform::PlatformMath::Infinity<float>();
        },
    };
    for (const auto change : breaks) {
        VirtualGeometrySettings broken = Settings();
        broken.shapePreservation = VirtualGeometryShapePreservation::Voxelize;
        change(broken);
        CHECK(!AreMeshVoxelSettingsValid(broken));
        MeshPolyteBuild built(allocator);
        CHECK(BuildStaticMeshPolyte(mesh, broken, nullptr, nullptr, built).Error() ==
              ErrorCode::InvalidArgument);
    }
}

TEST(MeshPolyteBuild_BytesDoNotDependOnThreads) {
    SystemAllocator allocator;
    StaticMeshBuildResult mesh(allocator);
    REQUIRE(MakeHill(mesh));
    MeshPolyteBuild single(allocator);
    REQUIRE(BuildStaticMeshPolyte(mesh, Settings(), nullptr, nullptr, single));
    WorkerScheduler scheduler(allocator);
    WorkerSchedulerConfig config;
    config.workerCount = 4;
    REQUIRE(scheduler.Start(config));
    MeshPolyteBuild threaded(allocator);
    const bool built =
        BuildStaticMeshPolyte(mesh, Settings(), &scheduler, &allocator, threaded).IsOk();
    REQUIRE(scheduler.Shutdown());
    REQUIRE(built);
    CHECK(SameValues(single.encoded.pageWords, threaded.encoded.pageWords));
    CHECK(SameValues(single.fallback.indices, threaded.fallback.indices));
    CHECK(SameValues(single.fallback.positions, threaded.fallback.positions));
    CHECK(SameValues(single.fallback.tangents, threaded.fallback.tangents));
}

TEST(MeshPolyteBuild_ReportsMeshesItCannotBuild) {
    SystemAllocator allocator;
    StaticMeshBuildResult empty(allocator);
    REQUIRE(empty.sections.TryPushBack(MeshBuildSection{}));
    MeshPolyteBuild built(allocator);
    REQUIRE(BuildStaticMeshPolyte(empty, Settings(), nullptr, nullptr, built));
    CHECK(built.issue == PolyteCookIssue::Empty && built.encoded.pages.IsEmpty() &&
          !built.hasFallback);

    // 섹션이 index를 벗어난다.
    StaticMeshBuildResult broken(allocator);
    REQUIRE(MakeHill(broken));
    broken.sections[1].triangleCount += 1;
    CHECK(BuildStaticMeshPolyte(broken, Settings(), nullptr, nullptr, built).Error() ==
          ErrorCode::InvalidArgument);

    // 가장 거친 격자에도 담을 수 없게 크다.
    StaticMeshBuildResult huge(allocator);
    REQUIRE(MakeHill(huge));
    for (Vec3& position : huge.positions) {
        position = position * 1.0e13f;
    }

    REQUIRE(BuildStaticMeshPolyte(huge, Settings(), nullptr, nullptr, built));
    CHECK(built.issue == PolyteCookIssue::PositionRange && !built.hasFallback);
}

// 높이 그림이 있는 섹션만 밀고, 줄이지 않는 설정에서도 민 모양이 대체 메시다.
TEST(MeshPolyteBuild_DisplacesTheSections) {
    SystemAllocator allocator;
    StaticMeshBuildResult mesh(allocator);
    REQUIRE(MakeHill(mesh));
    constexpr uint32 MapSize = 16;
    constexpr float Push = 10.0f;
    PolyteHeightMapSettings mapSettings;
    mapSettings.width = MapSize;
    mapSettings.height = MapSize;
    mapSettings.magnitude = Push;
    Array<float> flatTexels(allocator);
    Array<float> bumpyTexels(allocator);
    for (uint32 index = 0; index < MapSize * MapSize; ++index) {
        REQUIRE(flatTexels.TryPushBack(1.0f));
        REQUIRE(
            bumpyTexels.TryPushBack(((index / 2 + index / MapSize / 2) & 1) != 0 ? 1.0f : 0.0f));
    }

    PolyteHeightMap flat(allocator);
    PolyteHeightMap bumpy(allocator);
    REQUIRE(flat.Build(mapSettings, Move(flatTexels)));
    REQUIRE(bumpy.Build(mapSettings, Move(bumpyTexels)));
    VirtualGeometrySettings settings = Settings();
    settings.fallbackPercentTriangles = 1.0f;
    settings.trimRelativeError = 0.02f;

    // 슬롯 3은 왼쪽 섹션이다. 고른 높이는 삼각형을 늘리지 않는다.
    const PolyteHeightMap* const left[] = {nullptr, nullptr, nullptr, &flat};
    MeshPolyteBuild built(allocator);
    REQUIRE(BuildStaticMeshPolyte(mesh, settings, nullptr, nullptr, built,
                                  Span<const PolyteHeightMap* const>(left, 4)));
    REQUIRE(built.displaced && built.hasFallback && !built.displacementTruncated);
    REQUIRE(built.issue == PolyteCookIssue::None && built.fallback.sections.Size() == 3);
    CHECK(built.leafTriangles == Cells * Cells * 2 &&
          built.fallback.indices.Size() / 3 == Cells * Cells * 2);
    CHECK(built.fallback.tangents.Size() == built.fallback.positions.Size());
    CHECK(built.displacedBounds.boxMax.z == built.fallback.bounds.boxMax.z);
    const MeshBuildSection& right = built.fallback.sections[1];
    CHECK(built.fallback.sections[0].materialIndex == 3 && right.materialIndex == 4);
    CHECK(built.fallback.sections[2].triangleCount == 0);
    // 언덕의 높이에서 얼마나 올라갔는지 본다. 오른쪽은 경계의 열을 빼면 그대로다.
    const auto lift = [&](uint32 index) noexcept {
        const Vec3& position = built.fallback.positions[built.fallback.indices[index]];
        return position.z - HillHeight(position.x, position.y);
    };
    float lowest = Push;
    for (uint32 index = 0; index < built.fallback.sections[0].triangleCount * 3; ++index) {
        const uint32 corner = built.fallback.sections[0].firstIndex + index;
        const float x = built.fallback.positions[built.fallback.indices[corner]].x;
        lowest = x < Cells * CellSize / 2 - CellSize * 2 ? math::Min(lowest, lift(corner)) : lowest;
    }

    CHECK(lowest > Push * 0.7f);
    float highest = 0.0f;
    for (uint32 index = 0; index < right.triangleCount * 3; ++index) {
        const uint32 corner = right.firstIndex + index;
        const float x = built.fallback.positions[built.fallback.indices[corner]].x;
        highest = x > Cells * CellSize / 2 + CellSize ? math::Max(highest, lift(corner)) : highest;
    }

    CHECK(highest < 0.5f);

    // 울퉁불퉁하면 나눈다.
    const PolyteHeightMap* const both[] = {nullptr, nullptr, nullptr, &bumpy, &bumpy};
    MeshPolyteBuild divided(allocator);
    REQUIRE(BuildStaticMeshPolyte(mesh, settings, nullptr, nullptr, divided,
                                  Span<const PolyteHeightMap* const>(both, 5)));
    CHECK(divided.displaced && divided.leafTriangles > Cells * Cells * 2);
    CHECK(divided.fallback.indices.Size() / 3 == divided.leafTriangles);

    // 메시가 쓰지 않는 슬롯의 그림은 밀지 않는다. 대체 메시는 잘랐으므로 만든다.
    MeshPolyteBuild unused(allocator);
    REQUIRE(BuildStaticMeshPolyte(mesh, settings, nullptr, nullptr, unused,
                                  Span<const PolyteHeightMap* const>(both + 3, 1)));
    CHECK(!unused.displaced && unused.hasFallback &&
          unused.fallback.indices.Size() / 3 == unused.leafTriangles);

    settings.displacementUvChannel = 2;
    CHECK(!BuildStaticMeshPolyte(mesh, settings, nullptr, nullptr, unused,
                                 Span<const PolyteHeightMap* const>(left, 4)));
    settings.displacementUvChannel = 0;
    settings.trimRelativeError = 0.0f;
    CHECK(!BuildStaticMeshPolyte(mesh, settings, nullptr, nullptr, unused,
                                 Span<const PolyteHeightMap* const>(left, 4)));
}

// 펼친 메시는 voxel을 켜도 상한에서 멈춘다. 상한 안이면 자른 계층의 잎 그대로다.
TEST(MeshPolyteBuild_FinestStaysUnderTheLimit) {
    SystemAllocator allocator;
    StaticMeshBuildResult mesh(allocator);
    REQUIRE(MakeHill(mesh));
    PolyteHeightMapSettings mapSettings;
    mapSettings.width = 1;
    mapSettings.height = 1;
    mapSettings.magnitude = 10.0f;
    Array<float> texels(allocator);
    REQUIRE(texels.TryPushBack(1.0f));
    PolyteHeightMap flat(allocator);
    REQUIRE(flat.Build(mapSettings, Move(texels)));
    const PolyteHeightMap* const maps[] = {nullptr, nullptr, nullptr, &flat, &flat};
    constexpr usize Limit = 1000;
    for (const auto preservation :
         {VirtualGeometryShapePreservation::None, VirtualGeometryShapePreservation::Voxelize}) {
        VirtualGeometrySettings settings = Settings();
        settings.trimRelativeError = 0.02f;
        settings.shapePreservation = preservation;
        settings.voxelLevel = 1;
        settings.numRays = 16;
        MeshPolyteBuild whole(allocator);
        StaticMeshBuildResult leaves(allocator);
        REQUIRE(BuildStaticMeshPolyte(mesh, settings, nullptr, nullptr, whole, maps, &leaves));
        REQUIRE(whole.displaced);
        CHECK(leaves.indices.Size() / 3 == whole.leafTriangles);
        MeshPolyteBuild limited(allocator);
        StaticMeshBuildResult cut(allocator);
        REQUIRE(BuildStaticMeshPolyte(mesh, settings, nullptr, nullptr, limited, maps, &cut,
                                      static_cast<uint32>(Limit)));
        // 묶음 단위로 펼치므로 조금 넘는다.
        CHECK(cut.indices.Size() / 3 >= Limit && cut.indices.Size() / 3 < Limit * 2);
        CHECK(cut.sections.Size() == mesh.sections.Size());
        // 상한은 펼친 메시만 바꾼다.
        CHECK(SameValues(limited.encoded.pageWords, whole.encoded.pageWords));
        CHECK(limited.leafTriangles == whole.leafTriangles);
    }
}

} // namespace mesh_polyte_build_tests_file
