// 정적 메시 충돌 삼각형의 모서리 UV 시험이다(Docs/Design/PhysicsModule 14.10절 메시): 꺼낸 UV의
// 차례와 쿠킹 byte의 왕복·손상.
#include "StaticMeshLodTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <MeshSource/MeshSourceTypes.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

namespace static_mesh_collision_source_tests_file {

using namespace static_mesh_lod_test_support;

namespace {

constexpr uint32 VertexTotal = 5;
constexpr uint32 Indices[] = {0, 1, 2, 4, 3, 1, 2, 3, 4};
// 충돌을 켠 첫째와 셋째 삼각형의 정점이다. 처음 둘을 바꾼 차례다.
constexpr uint32 CollisionCorners[] = {1, 0, 2, 3, 2, 4};
constexpr usize CollisionTriangles = 2;
// 삼각형 하나가 채널마다 쓰는 byte 수다.
constexpr usize TriangleBytes = 3 * 2 * sizeof(float);

// half로도 정확한 값이다.
Vec2 UvOf(uint32 channel, uint32 vertex) noexcept {
    const auto step = static_cast<float>(vertex);
    return Vec2(step + 0.25f * static_cast<float>(channel),
                -step - 0.5f * static_cast<float>(channel));
}

// 삼각형 셋이 섹션 하나씩인 LOD다. 가운데 섹션은 충돌을 껐다.
struct CollisionLod {
    explicit CollisionLod(const LodLayout& layout) noexcept : lod(allocator), bytes(allocator) {
        LodVertex vertices[VertexTotal];
        for (uint32 vertex = 0; vertex < VertexTotal; ++vertex) {
            vertices[vertex].position = Vec3(static_cast<float>(vertex), 1.0f, 2.0f);
            for (uint32 channel = 0; channel < MaxTestTexCoords; ++channel) {
                vertices[vertex].uvs[channel] = UvOf(channel, vertex);
            }
        }

        ready = WriteLod(lod, bytes, Span<const LodVertex>(vertices), Span<const uint32>(Indices),
                         layout);
        for (uint32 triangle = 0; triangle < 3; ++triangle) {
            MeshRenderSection section;
            section.firstIndex = triangle * 3;
            section.triangleCount = 1;
            section.maxVertex = VertexTotal - 1;
            section.enableCollision = triangle != 1;
            ready = ready && lod.sections.TryPushBack(section);
        }
    }

    SystemAllocator allocator;
    StaticMeshRenderLod lod;
    Array<uint8> bytes;
    bool ready = false;
};

} // namespace

// UV는 채널마다 이어지고, 채널 안에서는 삼각형과 모서리의 차례가 indices와 같다. 충돌을 끈 섹션은
// 빠진다.
TEST(StaticMeshCollisionUv_FollowsTriangleCorners) {
    LodLayout layouts[4];
    layouts[1].texCoordChannels = 3;
    layouts[2].texCoordChannels = MaxTestTexCoords;
    layouts[2].fullTexCoords = true;
    layouts[3].texCoordChannels = 2;
    layouts[3].fullTexCoords = true;
    layouts[3].wideIndices = true;
    for (const LodLayout& layout : layouts) {
        CollisionLod scene(layout);
        REQUIRE(scene.ready);
        Array<Vec3d> vertices(scene.allocator);
        Array<uint32> indices(scene.allocator);
        Array<Vec2> uvs(scene.allocator);
        // 앞선 내용은 지운다.
        REQUIRE(uvs.TryPushBack(Vec2(9.0f, 9.0f)));
        REQUIRE(ExtractStaticMeshCollisionTriangles(scene.lod, scene.bytes.View(), vertices,
                                                    indices, nullptr, &uvs));
        constexpr usize Corners = CollisionTriangles * 3;
        REQUIRE(indices.Size() == Corners);
        REQUIRE(uvs.Size() == Corners * layout.texCoordChannels);
        for (usize corner = 0; corner < Corners; ++corner) {
            CHECK(indices[corner] == CollisionCorners[corner]);
            for (uint32 channel = 0; channel < layout.texCoordChannels; ++channel) {
                CHECK(uvs[channel * Corners + corner] == UvOf(channel, CollisionCorners[corner]));
            }
        }
    }
}

// 충돌 삼각형이나 UV가 없으면 UV도 없다.
TEST(StaticMeshCollisionUv_EmptyWithoutSource) {
    LodLayout bare;
    bare.texCoordChannels = 0;
    CollisionLod flat(bare);
    REQUIRE(flat.ready);
    Array<Vec3d> vertices(flat.allocator);
    Array<uint32> indices(flat.allocator);
    Array<Vec2> uvs(flat.allocator);
    REQUIRE(uvs.TryPushBack(Vec2(9.0f, 9.0f)));
    REQUIRE(ExtractStaticMeshCollisionTriangles(flat.lod, flat.bytes.View(), vertices, indices,
                                                nullptr, &uvs));
    CHECK(!indices.IsEmpty() && uvs.IsEmpty());

    CollisionLod off(LodLayout{});
    REQUIRE(off.ready);
    for (MeshRenderSection& section : off.lod.sections) {
        section.enableCollision = false;
    }

    REQUIRE(ExtractStaticMeshCollisionTriangles(off.lod, off.bytes.View(), vertices, indices,
                                                nullptr, &uvs));
    CHECK(indices.IsEmpty() && uvs.IsEmpty());
}

// byte는 값을 그대로 되돌린다. 채널 수나 길이가 맞지 않으면 손상이다.
TEST(StaticMeshCollisionUv_BytesRoundTrip) {
    SystemAllocator allocator;
    constexpr uint32 Channels = 2;
    Array<Vec2> uvs(allocator);
    for (uint32 corner = 0; corner < CollisionTriangles * 3 * Channels; ++corner) {
        REQUIRE(uvs.TryPushBack(Vec2(0.1f * static_cast<float>(corner), -3.0f)));
    }

    Array<uint8> bytes(allocator);
    REQUIRE(EncodeTriangleUvs(uvs.View(), bytes));
    REQUIRE(bytes.Size() == CollisionTriangles * Channels * TriangleBytes);
    Array<Vec2> read(allocator);
    REQUIRE(DecodeTriangleUvs(bytes.View(), Channels, read));
    REQUIRE(read.Size() == uvs.Size());
    for (usize index = 0; index < uvs.Size(); ++index) {
        CHECK(read[index] == uvs[index]);
    }

    const auto rejects = [&](usize size, uint32 channels) noexcept {
        return DecodeTriangleUvs(bytes.View().Slice(0, size), channels, read).Error() ==
                   ErrorCode::CorruptData &&
               read.IsEmpty();
    };
    CHECK(rejects(0, Channels));
    CHECK(rejects(bytes.Size() - 1, Channels));
    CHECK(rejects(bytes.Size() - sizeof(float) * 2, Channels));
    // 삼각형 셋은 채널 둘로 나뉘지 않는다.
    CHECK(rejects(3 * TriangleBytes, Channels));
    CHECK(rejects(bytes.Size(), 0));
    CHECK(rejects(bytes.Size(), MeshMaxTexCoords + 1));

    // 빈 UV는 빈 byte다.
    REQUIRE(EncodeTriangleUvs({}, bytes));
    CHECK(bytes.IsEmpty());
}

// 할당이 어디서 실패해도 OutOfMemory로 끝난다.
TEST(StaticMeshCollisionUv_AllocationFailures) {
    LodLayout layout;
    layout.texCoordChannels = 2;
    CollisionLod scene(layout);
    REQUIRE(scene.ready);
    test::NFailAllocator gate(scene.allocator);
    constexpr uint64 MaxAttempts = 32;
    uint64 failures = 0;
    bool finished = false;
    for (uint64 attempt = 1; attempt < MaxAttempts && !finished; ++attempt) {
        Array<Vec3d> vertices(gate);
        Array<uint32> indices(gate);
        Array<Vec2> uvs(gate);
        Array<uint8> bytes(gate);
        Array<Vec2> read(gate);
        gate.FailOnAttempt(attempt);
        Result<void> result = ExtractStaticMeshCollisionTriangles(scene.lod, scene.bytes.View(),
                                                                  vertices, indices, nullptr, &uvs);
        if (result) {
            result = EncodeTriangleUvs(uvs.View(), bytes);
        }

        if (result) {
            result = DecodeTriangleUvs(bytes.View(), layout.texCoordChannels, read);
        }

        gate.DisableFailure();
        CHECK(result || result.Error() == ErrorCode::OutOfMemory);
        finished = result.IsOk();
        failures += finished ? 0u : 1u;
    }

    // 정점, 번호, UV, byte, 다시 읽은 UV다.
    CHECK(finished && failures == 5u);
}

} // namespace static_mesh_collision_source_tests_file
