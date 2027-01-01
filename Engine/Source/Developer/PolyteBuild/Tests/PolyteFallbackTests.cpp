#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <PolyteBuild/PolyteCut.h>
#include <PolyteBuild/PolyteFallback.h>
#include <TestSupport/NFailAllocator.h>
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

template <class T>
bool Same(const Array<T>& a, const Array<T>& b) noexcept {
    return a.Size() == b.Size() && platform::MemoryEquals(a.Data(), b.Data(), a.Size() * sizeof(T));
}

bool SameMesh(const PolyteFallbackMesh& a, const PolyteFallbackMesh& b) noexcept {
    return Same(a.positions, b.positions) && Same(a.attributes, b.attributes) &&
           Same(a.indices, b.indices) && a.sections.Size() == b.sections.Size() &&
           a.error == b.error;
}

// 할당이 몇 번째에 실패해도 OutOfMemory이고 out의 앞 내용이 그대로인지 본다.
template <class Make>
void CheckFailedAllocations(const PolyteFallbackMesh& expected, Make&& make) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    failing.DisableFailure();
    PolyteFallbackMesh out(failing);
    REQUIRE(make(out));
    CHECK(SameMesh(out, expected));
    const uint64 attempts = failing.Attempts();
    REQUIRE(attempts > 10);
    for (uint64 attempt = 1; attempt <= attempts;
         attempt += attempt < 100 ? 1 : 1 + attempts / 97) {
        failing.FailOnAttempt(attempt);
        auto made = make(out);
        failing.DisableFailure();
        CHECK(!made && made.Error() == ErrorCode::OutOfMemory);
        CHECK(SameMesh(out, expected));
    }
}

} // namespace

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

// 크기가 거의 같은 카드가 많아도 목표 수대로 남는다. 작은 조각을 없애는 한도 하나에 거의 모든
// 카드가 걸려 한꺼번에 없어지던 것이다.
TEST(PolyteFallback_ReducesManySimilarCards) {
    constexpr uint32 Cards = 20000;
    const float growths[] = {0.0f, 0.001f};
    for (const float growth : growths) {
        SystemAllocator allocator;
        TestMesh mesh(allocator);
        MakeSimilarCards(mesh, Cards, growth);
        PolyteDag dag(allocator);
        BuildDag(mesh, dag);
        const uint32 targets[] = {1000, 200, PolyteFallbackMinTriangles};
        for (const uint32 target : targets) {
            PolyteFallbackSettings settings;
            settings.targetTriangles = target;
            PolyteFallbackMesh fallback(allocator);
            REQUIRE(BuildPolyteFallback(dag, settings, fallback));
            CheckShape(fallback);
            CHECK(fallback.indices.Size() / 3 <= target);
            CHECK(fallback.indices.Size() / 3 >= target / 2);
            // 한쪽에 몰리지 않고 메시 전체에 남는다.
            uint32 halves[2] = {};
            for (usize index = 0; index < fallback.indices.Size(); index += 3) {
                const Vec3& position = fallback.positions[fallback.indices[index]];
                ++halves[position.y * 2.0f < dag.boxMin.y + dag.boxMax.y ? 0 : 1];
            }

            CHECK(halves[0] * 3 >= halves[1] * 2 && halves[1] * 3 >= halves[0] * 2);
        }

        // 오차만 목표로 주어 카드가 모두 없어도 되는 때에도 비지 않는다.
        PolyteFallbackSettings loose;
        loose.targetError = 50.0f;
        PolyteFallbackMesh coarse(allocator);
        REQUIRE(BuildPolyteFallback(dag, loose, coarse));
        CHECK(coarse.indices.Size() / 3 >= 128 && coarse.indices.Size() / 3 <= 256);
    }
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

// 목표를 주지 않으면 잎을 모두 이은 원본이다.
TEST(PolyteExpand_JoinsTheLeaves) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSectionBox(mesh, 24);
    PolyteDag dag(allocator);
    BuildDag(mesh, dag);
    PolyteFallbackMesh expanded(allocator);
    REQUIRE(ExpandPolyteMesh(dag, {}, nullptr, expanded));
    CheckShape(expanded);
    CHECK(expanded.sections.Size() == 6);
    CHECK(expanded.indices.Size() == mesh.indices.Size());
    CHECK(expanded.error == 0.0f);
    CHECK(OpenEdges(expanded, allocator) == 0);
    CHECK(math::Abs(Area(expanded) - 240000.0) < 1.0);

    PolyteDag empty(allocator);
    REQUIRE(ExpandPolyteMesh(empty, {}, nullptr, expanded));
    CHECK(expanded.positions.IsEmpty() && expanded.indices.IsEmpty() &&
          expanded.sections.IsEmpty());
}

// 절단면의 cluster를 다시 줄이지 않고 그대로 잇는다.
TEST(PolyteExpand_KeepsTheCut) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSphere(mesh, 96, 192, 3);
    PolyteDag dag(allocator);
    BuildDag(mesh, dag);
    PolyteCutTarget few;
    few.triangles = 2000;
    PolyteCutTarget close;
    close.error = PolyteRelativeErrorUnit(dag) * 0.25f;
    for (const PolyteCutTarget* target : {&few, &close}) {
        PolyteCut cut(allocator);
        REQUIRE(FindPolyteCut(dag, *target, cut));
        PolyteFallbackMesh expanded(allocator);
        REQUIRE(ExpandPolyteMesh(dag, *target, &allocator, expanded));
        CheckShape(expanded);
        CHECK(expanded.sections.Size() == 3);
        CHECK(expanded.indices.Size() / 3 == cut.triangleCount);
        CHECK(cut.triangleCount > 0 && cut.triangleCount < mesh.indices.Size() / 6);
        CHECK(expanded.error == cut.error && expanded.error > 0.0f);
        // 이웃한 cluster는 경계의 정점을 bit까지 함께 쓰므로 틈이 없다.
        CHECK(OpenEdges(expanded, allocator) == 0);
    }
}

TEST(PolyteFallback_FailedAllocationsLeaveTheResult) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    MakeSectionBox(mesh, 12);
    PolyteDag dag(allocator);
    BuildDag(mesh, dag, true);
    PolyteFallbackSettings settings;
    settings.targetTriangles = 300;
    settings.preserveArea = true;
    PolyteFallbackMesh expected(allocator);
    REQUIRE(BuildPolyteFallback(dag, settings, expected));
    CheckFailedAllocations(expected, [&](PolyteFallbackMesh& out) noexcept {
        return BuildPolyteFallback(dag, settings, out);
    });

    PolyteCutTarget target;
    target.triangles = 300;
    REQUIRE(ExpandPolyteMesh(dag, target, nullptr, expected));
    CheckFailedAllocations(expected, [&](PolyteFallbackMesh& out) noexcept {
        return ExpandPolyteMesh(dag, target, nullptr, out);
    });
}

} // namespace polyte_fallback_tests_file
