// 구간의 정점을 그릴 정점으로 옮기는 시험이다(Docs/Design/DynamicMesh 4.4절).
#include "../Private/ProceduralDrawVertices.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace procedural_draw_vertices_tests_file {

constexpr float LengthTolerance = 1.0e-5f;

ProceduralMeshVertex PlainVertex() noexcept {
    ProceduralMeshVertex vertex;
    vertex.position = Vec3(1.0f, 2.0f, 3.0f);
    vertex.normal = Vec3(0.0f, 1.0f, 0.0f);
    vertex.tangent = ProceduralMeshTangent(Vec3(0.0f, 0.0f, 1.0f), true);
    vertex.color = Color(10, 20, 30, 40);
    vertex.uv0 = Vec2(0.1f, 0.2f);
    vertex.uv1 = Vec2(1.1f, 1.2f);
    vertex.uv2 = Vec2(2.1f, 2.2f);
    vertex.uv3 = Vec2(3.1f, 3.2f);
    return vertex;
}

TEST(ProceduralDrawVertices_CopiesEveryValue) {
    SystemAllocator allocator;
    ProceduralMeshSection section(allocator);
    ProceduralMeshVertex other = PlainVertex();
    other.position = Vec3(4.0f, 5.0f, 6.0f);
    other.tangent.flipBitangent = false;
    REQUIRE(section.vertices.TryPushBack(PlainVertex()) && section.vertices.TryPushBack(other));

    detail::ProceduralDrawVertices drawn(allocator);
    REQUIRE(drawn.Reserve(4));
    drawn.Append(section);
    drawn.Append(section);
    REQUIRE(drawn.Vertices().Size() == 4);
    CHECK(drawn.Repaired() == 0);
    const SceneMeshVertex& first = drawn.Vertices()[0];
    CHECK(first.position == Vec3(1.0f, 2.0f, 3.0f) && first.normal == Vec3(0.0f, 1.0f, 0.0f));
    CHECK(first.tangent == Vec3(0.0f, 0.0f, 1.0f) && first.bitangentSign == -1.0f);
    CHECK(first.color == Color(10, 20, 30, 40) && first.uv == Vec2(0.1f, 0.2f));
    CHECK(drawn.Vertices()[3].position == other.position &&
          drawn.Vertices()[3].bitangentSign == 1.0f);
    const Vec2 extra[] = {Vec2(1.1f, 1.2f), Vec2(2.1f, 2.2f), Vec2(3.1f, 3.2f)};
    for (usize channel = 0; channel < SceneMeshDesc::MaxExtraUvs; ++channel) {
        REQUIRE(drawn.ExtraUvs(channel).Size() == 4);
        CHECK(drawn.ExtraUvs(channel)[0] == extra[channel] &&
              drawn.ExtraUvs(channel)[3] == extra[channel]);
    }
}

// 그릴 수 없는 값만 고친다. 고친 접선은 법선에 수직인 단위 벡터다.
TEST(ProceduralDrawVertices_RepairsOnlyBrokenValues) {
    SystemAllocator allocator;
    const float infinity = platform::PlatformMath::Infinity<float>();
    const float nan = platform::PlatformMath::QuietNaN<float>();
    ProceduralMeshVertex vertices[6];
    for (ProceduralMeshVertex& vertex : vertices) {
        vertex = PlainVertex();
    }

    vertices[1].normal = Vec3();
    vertices[2].tangent.direction = Vec3();
    vertices[2].normal = Vec3(0.0f, 3.0f, 4.0f);
    vertices[3].normal = Vec3(nan, 0.0f, 0.0f);
    vertices[3].tangent.direction = Vec3(0.0f, infinity, 0.0f);
    vertices[4].uv0.x = nan;
    vertices[5].uv3.y = infinity;
    ProceduralMeshSection section(allocator);
    REQUIRE(section.vertices.TryAppend(Span<const ProceduralMeshVertex>(vertices)));

    detail::ProceduralDrawVertices drawn(allocator);
    REQUIRE(drawn.Reserve(6));
    drawn.Append(section);
    REQUIRE(drawn.Vertices().Size() == 6);
    // 한 정점의 여러 값을 고쳐도 한 번 센다.
    CHECK(drawn.Repaired() == 5);
    const Span<const SceneMeshVertex> out = drawn.Vertices();
    CHECK(out[1].normal == Vec3(0.0f, 0.0f, 1.0f) && out[1].tangent == Vec3(0.0f, 0.0f, 1.0f));
    CHECK(out[2].normal == Vec3(0.0f, 3.0f, 4.0f));
    CHECK(out[3].normal == Vec3(0.0f, 0.0f, 1.0f));
    for (const usize index : {usize{2}, usize{3}}) {
        CHECK(math::Abs(out[index].tangent.Length() - 1.0f) <= LengthTolerance);
        CHECK(math::Abs(Dot(out[index].tangent, out[index].normal)) <= LengthTolerance);
    }

    CHECK(out[4].uv == Vec2() && out[5].uv == Vec2(0.1f, 0.2f));
    CHECK(drawn.ExtraUvs(2)[4] == Vec2(3.1f, 3.2f) && drawn.ExtraUvs(2)[5] == Vec2());

    // 저장한 값은 그대로다.
    CHECK(section.vertices[1].normal == Vec3());
}

TEST(ProceduralDrawVertices_ReserveReportsFailure) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    for (usize attempt = 1; attempt <= 1 + SceneMeshDesc::MaxExtraUvs; ++attempt) {
        detail::ProceduralDrawVertices drawn(failing);
        failing.FailOnAttempt(attempt);
        CHECK(drawn.Reserve(3).Error() == ErrorCode::OutOfMemory);
        failing.DisableFailure();
        CHECK(drawn.Reserve(3));
    }
}

} // namespace procedural_draw_vertices_tests_file
