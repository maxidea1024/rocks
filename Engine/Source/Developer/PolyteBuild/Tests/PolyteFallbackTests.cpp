#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <MeshReduction/MeshVertexOrder.h>
#include <Platform/Memory.h>
#include <PolyteBuild/PolyteCut.h>
#include <PolyteBuild/PolyteFallback.h>
#include <TestSupport/Test.h>

#include "PolyteTestMeshes.h"

// 대체 메시의 시험이다(Docs/Design/Polyte 3.5절).
using namespace rocks;
using namespace rocks::polyte_test;

namespace polyte_fallback_tests_file {
namespace {

void BuildDag(const TestMesh& mesh, PolyteDag& dag, bool preserveArea = false,
              bool lerpUvs = true) {
    PolyteDagInput input = mesh.Input();
    input.preserveArea = preserveArea;
    input.lerpUvs = lerpUvs;
    REQUIRE(BuildPolyteDag(input, dag));
}

// 배열의 크기와 번호, 섹션 구간이 맞는지 본다.
void CheckShape(const PolyteFallbackMesh& mesh) {
    CHECK(mesh.attributes.Size() == mesh.positions.Size() * mesh.format.AttributeCount());
    uint32 next = 0;
    for (usize index = 0; index < mesh.sections.Size(); ++index) {
        const PolyteFallbackSection& section = mesh.sections[index];
        CHECK(section.firstIndex == next);
        CHECK(section.triangleCount > 0);
        CHECK(index == 0 || section.section > mesh.sections[index - 1].section);
        next += section.triangleCount * 3;
    }

    CHECK(next == mesh.indices.Size());
    for (const uint32 index : mesh.indices) {
        CHECK(index < mesh.positions.Size());
    }
}

// 이웃이 없는 모서리의 수다.
usize OpenEdges(const PolyteFallbackMesh& mesh, Allocator& allocator) {
    Array<uint32> places(allocator);
    CHECK(places.TryResize(mesh.positions.Size()));
    CHECK(FindSharedPositions(mesh.positions.View(), places.View()));
    Array<uint64> edges(allocator);
    for (usize first = 0; first < mesh.indices.Size(); first += 3) {
        for (usize corner = 0; corner < 3; ++corner) {
            const uint32 from = places[mesh.indices[first + corner]];
            const uint32 to = places[mesh.indices[first + (corner + 1) % 3]];
            // 같은 두 점을 잇는 모서리는 방향을 버리고 끝 bit에 적는다.
            const uint64 low = math::Min(from, to);
            const uint64 high = math::Max(from, to);
            CHECK(edges.TryPushBack(low << 33 | high << 1 | (from < to ? 1 : 0)));
        }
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

double Area(const PolyteFallbackMesh& mesh) noexcept {
    double area = 0.0;
    for (usize first = 0; first < mesh.indices.Size(); first += 3) {
        const Vec3& a = mesh.positions[mesh.indices[first]];
        const Vec3& b = mesh.positions[mesh.indices[first + 1]];
        const Vec3& c = mesh.positions[mesh.indices[first + 2]];
        area += static_cast<double>(Cross(b - a, c - a).Length()) * 0.5;
    }

    return area;
}

} // namespace
} // namespace polyte_fallback_tests_file

using namespace polyte_fallback_tests_file;

TEST(PolyteFallback_ReachesTheTriangleTarget) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSphere(mesh, 96, 192);
    PolyteDag dag(allocator);
    BuildDag(mesh, dag);
    PolyteFallbackSettings settings;
    settings.targetTriangles = 2000;
    PolyteFallbackMesh fallback(allocator);
    REQUIRE(BuildPolyteFallback(dag, settings, fallback));
    CheckShape(fallback);
    CHECK(fallback.indices.Size() / 3 <= 2000);
    CHECK(fallback.indices.Size() / 3 >= 1800);
    CHECK(OpenEdges(fallback, allocator) == 0);
    CHECK(fallback.error > 0.0f && fallback.error < 5.0f);
    for (usize vertex = 0; vertex < fallback.positions.Size(); ++vertex) {
        CHECK(math::Abs(fallback.positions[vertex].Length() - 100.0f) < 1.0f);
        const float* const normal = &fallback.attributes[vertex * fallback.format.AttributeCount()];
        CHECK(math::Abs(Vec3(normal[0], normal[1], normal[2]).Length() - 1.0f) < 1.0e-3f);
    }
}

TEST(PolyteFallback_ReachesTheError) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSphere(mesh, 96, 192);
    PolyteDag dag(allocator);
    BuildDag(mesh, dag);
    PolyteFallbackSettings settings;
    settings.targetError = PolyteRelativeErrorUnit(dag);
    PolyteFallbackMesh coarse(allocator);
    REQUIRE(BuildPolyteFallback(dag, settings, coarse));
    CheckShape(coarse);
    CHECK(OpenEdges(coarse, allocator) == 0);
    CHECK(coarse.indices.Size() < mesh.indices.Size() / 4);
    // 절단면의 오차와 다시 줄인 오차가 저마다 목표까지다.
    for (const Vec3& position : coarse.positions) {
        CHECK(math::Abs(position.Length() - 100.0f) < 2.0f * settings.targetError);
    }

    settings.targetError *= 0.25f;
    PolyteFallbackMesh fine(allocator);
    REQUIRE(BuildPolyteFallback(dag, settings, fine));
    CHECK(fine.indices.Size() > coarse.indices.Size());
    CHECK(fine.error < coarse.error);
}

TEST(PolyteFallback_KeepsSections) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSectionBox(mesh, 32);
    PolyteDag dag(allocator);
    BuildDag(mesh, dag);
    PolyteFallbackSettings settings;
    settings.targetTriangles = 200;
    PolyteFallbackMesh fallback(allocator);
    REQUIRE(BuildPolyteFallback(dag, settings, fallback));
    CheckShape(fallback);
    REQUIRE(fallback.sections.Size() == 6);
    CHECK(fallback.indices.Size() / 3 <= 200);
    CHECK(OpenEdges(fallback, allocator) == 0);
    // 면마다 섹션이 다르므로 섹션의 정점은 한 평면에 있고 두 섹션이 정점을 함께 쓰지 않는다.
    uint32 used = 0;
    for (const PolyteFallbackSection& section : fallback.sections) {
        const Vec3 first = fallback.positions[fallback.indices[section.firstIndex]];
        bool flat[3] = {true, true, true};
        uint32 low = ~0u;
        uint32 high = 0;
        for (uint32 at = 0; at < section.triangleCount * 3; ++at) {
            const uint32 vertex = fallback.indices[section.firstIndex + at];
            const Vec3& position = fallback.positions[vertex];
            flat[0] = flat[0] && math::Abs(position.x - first.x) < 0.01f;
            flat[1] = flat[1] && math::Abs(position.y - first.y) < 0.01f;
            flat[2] = flat[2] && math::Abs(position.z - first.z) < 0.01f;
            low = math::Min(low, vertex);
            high = math::Max(high, vertex);
        }

        CHECK(flat[0] || flat[1] || flat[2]);
        CHECK(low == used);
        used = high + 1;
    }

    CHECK(math::Abs(Area(fallback) - 240000.0) < 240000.0 * 0.01);
}

TEST(PolyteFallback_KeepsSmallMeshes) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSectionBox(mesh, 2);
    PolyteDag dag(allocator);
    BuildDag(mesh, dag);
    PolyteFallbackSettings settings;
    settings.targetTriangles = 1;
    settings.targetError = 1000.0f;
    PolyteFallbackMesh fallback(allocator);
    REQUIRE(BuildPolyteFallback(dag, settings, fallback));
    CheckShape(fallback);
    CHECK(fallback.indices.Size() == mesh.indices.Size());
    CHECK(fallback.error == 0.0f);

    PolyteDag empty(allocator);
    REQUIRE(BuildPolyteFallback(empty, settings, fallback));
    CHECK(fallback.positions.IsEmpty() && fallback.sections.IsEmpty());
}

TEST(PolyteFallback_KeepsTheAreaOfCards) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeCards(mesh, 4000);
    PolyteDag thin(allocator);
    BuildDag(mesh, thin);
    PolyteDag wide(allocator);
    BuildDag(mesh, wide, true);
    PolyteFallbackSettings settings;
    settings.targetTriangles = 1000;
    PolyteFallbackMesh lost(allocator);
    REQUIRE(BuildPolyteFallback(thin, settings, lost));
    settings.preserveArea = true;
    PolyteFallbackMesh kept(allocator);
    REQUIRE(BuildPolyteFallback(wide, settings, kept));
    CheckShape(kept);
    CHECK(kept.indices.Size() / 3 <= 1000);
    CHECK(Area(kept) > 1.5 * Area(lost));
    CHECK(Area(kept) > 0.7 * wide.surfaceArea);
}

TEST(PolyteFallback_SameInputGivesTheSameBytes) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeTorus(mesh, 64, 96);
    PolyteDag dag(allocator);
    BuildDag(mesh, dag, false, false);
    PolyteFallbackSettings settings;
    settings.targetTriangles = 1500;
    settings.lerpUvs = false;
    PolyteFallbackMesh first(allocator);
    PolyteFallbackMesh second(allocator);
    REQUIRE(BuildPolyteFallback(dag, settings, first));
    REQUIRE(BuildPolyteFallback(dag, settings, second));
    REQUIRE(first.attributes.Size() == second.attributes.Size());
    CHECK(platform::MemoryEquals(first.attributes.Data(), second.attributes.Data(),
                                 first.attributes.Size() * sizeof(float)));
    REQUIRE(first.indices.Size() == second.indices.Size());
    CHECK(platform::MemoryEquals(first.indices.Data(), second.indices.Data(),
                                 first.indices.Size() * sizeof(uint32)));
    // UV를 섞지 않으면 원래 격자의 값만 남는다.
    for (usize vertex = 0; vertex < first.positions.Size(); ++vertex) {
        const float* const uv =
            &first.attributes[vertex * first.format.AttributeCount() + first.format.UvAt(0)];
        bool found = false;
        for (const Vec2& source : mesh.texCoords) {
            found = found || (source.x == uv[0] && source.y == uv[1]);
        }

        CHECK(found);
    }
}
