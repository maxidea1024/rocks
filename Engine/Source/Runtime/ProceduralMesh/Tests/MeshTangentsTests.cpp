#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <ProceduralMesh/MeshTangents.h>
#include <ProceduralMesh/ProceduralShapes.h>
#include <TestSupport/Test.h>

// 법선과 접선 계산 시험이다(Docs/Design/DynamicMesh 3.3·3.7절).
using namespace rocks;
namespace mesh_tangents_tests_file {
namespace {

constexpr float Tolerance = 1.0e-5f;

struct Computed {
    explicit Computed(Allocator& allocator) noexcept : normals(allocator), tangents(allocator) {
    }

    Result<void> Run(Span<const Vec3> positions, Span<const uint32> indices,
                     Span<const Vec2> uvs) noexcept {
        return CalculateMeshTangents(positions, indices, uvs, normals, tangents);
    }

    Array<Vec3> normals;
    Array<ProceduralMeshTangent> tangents;
};

} // namespace

TEST(MeshTangents_BoxFacesMatchGeneratedTangents) {
    SystemAllocator allocator;
    ProceduralMeshGeometry box(allocator);
    REQUIRE(GenerateBoxMesh(Vec3(10.0f, 20.0f, 30.0f), box));

    Computed computed(allocator);
    REQUIRE(computed.Run(box.positions.View(), box.indices.View(), box.uvs.View()));
    REQUIRE(computed.normals.Size() == 24);
    // 꼭짓점에서는 세 면의 법선이 섞인다. 무게는 그 꼭짓점을 쓰는 삼각형 수다(UE와 같다 — 첫
    // 꼭짓점은 -X 면의 삼각형 둘, +Y와 +Z 면의 삼각형 하나씩이 쓴다).
    CHECK(computed.normals[0].Equals(Vec3(-2.0f, 1.0f, 1.0f) / math::Sqrt(6.0f), Tolerance));

    for (usize vertex = 0; vertex < 24; ++vertex) {
        const Vec3& normal = computed.normals[vertex];
        const Vec3& tangent = computed.tangents[vertex].direction;
        CHECK(math::Abs(Dot(normal, tangent)) < Tolerance);
        CHECK(math::Abs(tangent.Length() - 1.0f) < Tolerance);
        // 상자의 접선을 섞인 법선에 직교하게 만든 값이다.
        const Vec3& expected = box.tangents[vertex].direction;
        const Vec3 projected = (expected - normal * Dot(normal, expected)).NormalizedOr(Vec3());
        CHECK(tangent.Equals(projected, Tolerance));
        CHECK(computed.tangents[vertex].flipBitangent == box.tangents[vertex].flipBitangent);
    }
}

TEST(MeshTangents_FlatQuadKeepsUvDirections) {
    SystemAllocator allocator;
    const Vec3 positions[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f),
                              Vec3(0.0f, 1.0f, 0.0f)};
    // 앞면이 위를 보는 차례다.
    const uint32 indices[] = {0, 2, 1};
    const Vec2 uvs[] = {Vec2(0.0f, 0.0f), Vec2(1.0f, 0.0f), Vec2(0.0f, 1.0f)};
    Computed computed(allocator);
    REQUIRE(computed.Run(Span<const Vec3>(positions), Span<const uint32>(indices),
                         Span<const Vec2>(uvs)));
    CHECK(computed.normals[0].Equals(Vec3(0.0f, 0.0f, 1.0f), Tolerance));
    CHECK(computed.tangents[0].direction.Equals(Vec3(1.0f, 0.0f, 0.0f), Tolerance));
    // Cross(+Z, +X) = +Y이고 V도 +Y로 늘어난다.
    CHECK(!computed.tangents[0].flipBitangent);

    // V를 뒤집으면 접선은 그대로고 쌍법선만 뒤집힌다.
    const Vec2 mirrored[] = {Vec2(0.0f, 1.0f), Vec2(1.0f, 1.0f), Vec2(0.0f, 0.0f)};
    REQUIRE(computed.Run(Span<const Vec3>(positions), Span<const uint32>(indices),
                         Span<const Vec2>(mirrored)));
    CHECK(computed.tangents[0].direction.Equals(Vec3(1.0f, 0.0f, 0.0f), Tolerance));
    CHECK(computed.tangents[0].flipBitangent);
}

TEST(MeshTangents_SplitVerticesShareTheNormal) {
    SystemAllocator allocator;
    // 직각으로 만나는 두 면이 모서리의 정점을 따로 갖는다. 한 정점은 허용 오차 안에서 조금
    // 어긋난다.
    const Vec3 positions[] = {Vec3(0.0f, 0.0f, 0.0f),  Vec3(0.0f, 10.0f, 0.0f),
                              Vec3(10.0f, 0.0f, 0.0f), Vec3(0.00005f, 0.0f, 0.0f),
                              Vec3(0.0f, 0.0f, 10.0f), Vec3(0.0f, 10.0f, 0.0f)};
    const uint32 indices[] = {0, 1, 2, 3, 5, 4};
    Computed computed(allocator);
    REQUIRE(computed.Run(Span<const Vec3>(positions), Span<const uint32>(indices), {}));
    CHECK(computed.normals[0].Equals(computed.normals[3], 1.0e-4f));
    CHECK(computed.normals[1].Equals(computed.normals[5], 1.0e-4f));
    CHECK(math::Abs(math::Abs(computed.normals[0].x) - math::Sqrt(0.5f)) < 1.0e-3f);
    CHECK(math::Abs(math::Abs(computed.normals[0].z) - math::Sqrt(0.5f)) < 1.0e-3f);
    // 나누지 않은 정점은 자기 면의 법선이다.
    CHECK(math::Abs(math::Abs(computed.normals[2].z) - 1.0f) < 1.0e-3f);
}

TEST(MeshTangents_UndefinedDirectionsUseDefaults) {
    SystemAllocator allocator;
    const Vec3 positions[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f),
                              Vec3(0.0f, 1.0f, 0.0f), Vec3(5.0f, 5.0f, 5.0f)};
    const uint32 indices[] = {0, 2, 1};
    // UV가 한 점에 모였다. 마지막 정점은 삼각형이 쓰지 않는다.
    const Vec2 uvs[] = {Vec2(0.5f, 0.5f), Vec2(0.5f, 0.5f), Vec2(0.5f, 0.5f), Vec2()};
    Computed computed(allocator);
    REQUIRE(computed.Run(Span<const Vec3>(positions), Span<const uint32>(indices),
                         Span<const Vec2>(uvs)));
    CHECK(computed.normals[3] == Vec3(0.0f, 0.0f, 1.0f));
    for (const usize vertex : {usize{0}, usize{3}}) {
        const Vec3& tangent = computed.tangents[vertex].direction;
        CHECK(math::Abs(tangent.Length() - 1.0f) < Tolerance);
        CHECK(math::Abs(Dot(tangent, computed.normals[vertex])) < Tolerance);
        CHECK(!computed.tangents[vertex].flipBitangent);
    }

    // 앞뒤로 겹친 두 삼각형은 법선이 서로 지운다.
    const uint32 opposite[] = {0, 2, 1, 0, 1, 2};
    REQUIRE(computed.Run(Span<const Vec3>(positions), Span<const uint32>(opposite), {}));
    CHECK(computed.normals[0] == Vec3(0.0f, 0.0f, 1.0f));
}

TEST(MeshTangents_SliversDoNotTurnTheTangent) {
    SystemAllocator allocator;
    // T자 이음을 메운 삼각형 [0, 1, 2]의 세 점은 한 직선 위이지만, UV는 반올림 때문에 조금
    // 벌어졌다.
    const Vec3 positions[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(30.0f, 10.0f, 0.0f),
                              Vec3(21.0f, 7.0f, 0.0f), Vec3(31.0f, -23.0f, 0.0f)};
    Vec2 uvs[4];
    for (usize vertex = 0; vertex < 4; ++vertex) {
        uvs[vertex] = Vec2(static_cast<float>(positions[vertex].x * 0.01),
                           static_cast<float>(positions[vertex].y * 0.01));
    }

    const uint32 indices[] = {0u, 1u, 2u, 0u, 2u, 3u, 2u, 1u, 3u};
    Array<Vec3> normals(allocator);
    Array<ProceduralMeshTangent> tangents(allocator);
    REQUIRE(CalculateMeshTangents(Span<const Vec3>(positions), Span<const uint32>(indices),
                                  Span<const Vec2>(uvs), normals, tangents));
    for (const ProceduralMeshTangent& tangent : tangents) {
        CHECK(tangent.direction.Equals(Vec3(1.0f, 0.0f, 0.0f), 1.0e-4f));
    }
}

TEST(MeshTangents_SliversDoNotTurnTheNormal) {
    SystemAllocator allocator;
    // 위를 보는 삼각형 곁에 옆을 보는 아주 가는 삼각형이 정점을 나눠 쓴다(두 변의 외적 길이 5e-5).
    const Vec3 positions[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f),
                              Vec3(0.0f, 1.0f, 0.0f), Vec3(0.5f, 0.0f, 0.00005f)};
    const uint32 indices[] = {0u, 1u, 2u, 0u, 1u, 3u};
    Array<Vec3> normals(allocator);
    Array<ProceduralMeshTangent> tangents(allocator);
    REQUIRE(CalculateMeshTangents(Span<const Vec3>(positions), Span<const uint32>(indices), {},
                                  normals, tangents));
    CHECK(math::Abs(math::Abs(normals[0].z) - 1.0f) < 1.0e-6f);
    CHECK(math::Abs(math::Abs(normals[1].z) - 1.0f) < 1.0e-6f);
    // 가는 삼각형만 쓰는 정점은 기본값이다.
    CHECK(normals[3] == Vec3(0.0f, 0.0f, 1.0f));
}

TEST(MeshTangents_RejectsBadInputAndKeepsOutput) {
    SystemAllocator allocator;
    const Vec3 positions[] = {Vec3(), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f)};
    const uint32 indices[] = {0, 2, 1};
    Computed computed(allocator);
    REQUIRE(computed.Run(Span<const Vec3>(positions), Span<const uint32>(indices), {}));

    const uint32 outside[] = {0, 2, 3};
    CHECK(computed.Run(Span<const Vec3>(positions), Span<const uint32>(outside), {}).Error() ==
          ErrorCode::InvalidArgument);
    const Vec2 uvs[] = {Vec2(), Vec2()};
    CHECK(computed
              .Run(Span<const Vec3>(positions), Span<const uint32>(indices), Span<const Vec2>(uvs))
              .Error() == ErrorCode::InvalidArgument);
    const Vec3 bad[] = {Vec3(), Vec3(platform::PlatformMath::Infinity<float>(), 0.0f, 0.0f),
                        Vec3()};
    CHECK(computed.Run(Span<const Vec3>(bad), Span<const uint32>(indices), {}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(computed.normals.Size() == 3);
    CHECK(computed.tangents.Size() == 3);
}

} // namespace mesh_tangents_tests_file
