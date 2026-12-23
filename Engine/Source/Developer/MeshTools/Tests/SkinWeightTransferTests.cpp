#include "SkinnedMeshTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <MeshTools/Import/SkinWeightTransfer.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 스킨 가중치를 형상이 다른 메시에 옮기는 규칙의 시험이다(Docs/Design/MeshEditor 11.7절): 같은
// 자리·가까운 자리·먼 자리, 겹친 정점을 삼각형으로 가르기, 거리 합이 같을 때, 쓰지 않는 정점,
// 프로필, 거부, 할당 실패.
using namespace rocks;
namespace skin_weight_transfer_tests_file {
namespace {

using namespace rocks::skinned_mesh_test;

// 정점마다 다른 본 하나에 붙인다(본 번호 = 정점 번호 + first).
uint32 NumberedWeights(MeshSource& mesh, StringView name, uint32 first) noexcept {
    const uint32 key = AddWeights(mesh, name);
    for (uint32 vertex = 0; key != MeshNoAttribute && vertex < mesh.Count(MeshElement::Vertex);
         ++vertex) {
        const BoneInfluence influence{static_cast<uint16>(vertex + first), BoneWeightTotal};
        if (!SetWeights(mesh, key, vertex, Span<const BoneInfluence>(&influence, 1))) {
            return MeshNoAttribute;
        }
    }

    return key;
}

// 정점이 붙은 하나뿐인 본이다(아니면 MeshNoIndex).
uint32 OnlyBone(const MeshSource& mesh, uint32 vertex,
                StringView name = MeshAttributeName::SkinWeights) noexcept {
    const uint32 key = mesh.FindAttribute(MeshElement::Vertex, name);
    if (key == MeshNoAttribute) {
        return MeshNoIndex;
    }

    const Span<const BoneInfluence> influences = mesh.Influences(key, vertex);
    return influences.Size() == 1 && influences[0].weight == BoneWeightTotal
               ? influences[0].boneIndex
               : MeshNoIndex;
}

// 한 변이 100 cm인 사각형을 여러 개 만든다. origins는 사각형마다 첫 꼭짓점이고, 정점은 나누지
// 않는다.
bool BuildQuads(MeshSource& mesh, Span<const Vec3> origins, uint32 extraVertices = 0) noexcept {
    Array<Vec3> positions(mesh.GetAllocator());
    uint32 numbers[8][4] = {};
    PolygonSpec polygons[8];
    if (origins.Size() > 8) {
        return false;
    }

    for (usize quad = 0; quad < origins.Size(); ++quad) {
        const Vec3 offsets[4] = {Vec3(0, 0, 0), Vec3(100, 0, 0), Vec3(100, 100, 0),
                                 Vec3(0, 100, 0)};
        for (uint32 corner = 0; corner < 4; ++corner) {
            numbers[quad][corner] = static_cast<uint32>(positions.Size());
            if (!positions.TryPushBack(origins[quad] + offsets[corner])) {
                return false;
            }
        }

        polygons[quad].vertices = Span<const uint32>(numbers[quad], 4);
    }

    // 삼각형이 쓰지 않는 정점이다. 첫 사각형의 첫 꼭짓점과 같은 자리다.
    for (uint32 extra = 0; extra < extraVertices; ++extra) {
        if (!positions.TryPushBack(origins[0])) {
            return false;
        }
    }

    return BuildPolygonMesh(mesh, positions.View(),
                            Span<const PolygonSpec>(polygons, origins.Size()), 1, false);
}

} // namespace

// 정점 수와 자리가 모두 같으면 번호대로다. 겹친 정점과 쓰지 않는 정점도 자기 값을 지킨다.
TEST(SkinWeightTransfer_SamePositionsKeepNumbers) {
    SystemAllocator allocator;
    const Vec3 origins[] = {Vec3(0, 0, 0), Vec3(0, 0, 0)};
    MeshSource rig(allocator);
    MeshSource geometry(allocator);
    REQUIRE(BuildQuads(rig, origins, 1) && BuildQuads(geometry, origins, 1) &&
            NumberedWeights(rig, MeshAttributeName::SkinWeights, 1) != MeshNoAttribute);
    auto unmatched = TransferSkinWeights(rig, geometry);
    REQUIRE(unmatched);
    CHECK(unmatched.Value() == 0);
    for (uint32 vertex = 0; vertex < 9; ++vertex) {
        CHECK(OnlyBone(geometry, vertex) == vertex + 1);
    }
}

// 순서가 바뀌어도 자리로 찾는다. 원점에서 멀어도 같다.
TEST(SkinWeightTransfer_FindsSamePlace) {
    SystemAllocator allocator;
    for (const float far : {0.0f, 1.0e6f}) {
        const Vec3 first(far, far, -far);
        const Vec3 second = first + Vec3(300, 0, 0);
        const Vec3 forward[] = {first, second};
        const Vec3 backward[] = {second, first};
        MeshSource rig(allocator);
        MeshSource geometry(allocator);
        REQUIRE(BuildQuads(rig, forward) && BuildQuads(geometry, backward) &&
                NumberedWeights(rig, MeshAttributeName::SkinWeights, 1) != MeshNoAttribute);
        auto unmatched = TransferSkinWeights(rig, geometry);
        REQUIRE(unmatched);
        CHECK(unmatched.Value() == 0);
        for (uint32 vertex = 0; vertex < 4; ++vertex) {
            CHECK(OnlyBone(geometry, vertex) == vertex + 5 &&
                  OnlyBone(geometry, vertex + 4) == vertex + 1);
        }
    }
}

// 옮겨 간 정점은 가까운 것을 찾는다. 조금(첫 상자)·많이(넓힌 상자) 모두 되고, 20%를 넘으면 본 0에
// 붙이고 센다.
TEST(SkinWeightTransfer_NearAndFar) {
    SystemAllocator allocator;
    MeshSource rig(allocator);
    const Vec3 origin[] = {Vec3(0, 0, 0)};
    REQUIRE(BuildQuads(rig, origin) &&
            NumberedWeights(rig, MeshAttributeName::SkinWeights, 1) != MeshNoAttribute);
    for (const float offset : {0.3f, 10.0f}) {
        const Vec3 moved[] = {Vec3(offset, 0, 0)};
        MeshSource geometry(allocator);
        REQUIRE(BuildQuads(geometry, moved));
        auto unmatched = TransferSkinWeights(rig, geometry);
        REQUIRE(unmatched);
        CHECK(unmatched.Value() == 0);
        for (uint32 vertex = 0; vertex < 4; ++vertex) {
            CHECK(OnlyBone(geometry, vertex) == vertex + 1);
        }
    }

    const Vec3 away[] = {Vec3(1000, 0, 0)};
    MeshSource geometry(allocator);
    REQUIRE(BuildQuads(geometry, away));
    auto unmatched = TransferSkinWeights(rig, geometry);
    REQUIRE(unmatched);
    CHECK(unmatched.Value() == 4);
    for (uint32 vertex = 0; vertex < 4; ++vertex) {
        CHECK(OnlyBone(geometry, vertex) == 0);
    }
}

// 솔기에서 겹친 두 정점은 그 정점을 쓰는 삼각형으로 가른다.
TEST(SkinWeightTransfer_SeamFollowsTriangles) {
    SystemAllocator allocator;
    const Vec3 forward[] = {Vec3(0, 0, 0), Vec3(100, 0, 0)};
    const Vec3 backward[] = {Vec3(100, 0, 0), Vec3(0, 0, 0)};
    MeshSource rig(allocator);
    MeshSource geometry(allocator);
    REQUIRE(BuildQuads(rig, forward) && BuildQuads(geometry, backward) &&
            NumberedWeights(rig, MeshAttributeName::SkinWeights, 1) != MeshNoAttribute);
    REQUIRE(TransferSkinWeights(rig, geometry));
    for (uint32 vertex = 0; vertex < 4; ++vertex) {
        CHECK(OnlyBone(geometry, vertex) == vertex + 5 &&
              OnlyBone(geometry, vertex + 4) == vertex + 1);
    }
}

// 거리 합까지 같으면 번호가 작은 정점이다.
TEST(SkinWeightTransfer_TieTakesLowerNumber) {
    SystemAllocator allocator;
    const Vec3 twice[] = {Vec3(0, 0, 0), Vec3(0, 0, 0)};
    const Vec3 once[] = {Vec3(0, 0, 0)};
    MeshSource rig(allocator);
    MeshSource geometry(allocator);
    REQUIRE(BuildQuads(rig, twice) && BuildQuads(geometry, once) &&
            NumberedWeights(rig, MeshAttributeName::SkinWeights, 1) != MeshNoAttribute);
    REQUIRE(TransferSkinWeights(rig, geometry));
    for (uint32 vertex = 0; vertex < 4; ++vertex) {
        CHECK(OnlyBone(geometry, vertex) == vertex + 1);
    }
}

// 삼각형이 쓰지 않는 정점은 후보가 되지 않는다. 형상 쪽에 있으면 본 0에 붙이고 세지 않는다.
TEST(SkinWeightTransfer_UnusedVertices) {
    SystemAllocator allocator;
    const Vec3 origin[] = {Vec3(0, 0, 0)};
    const Vec3 lifted[] = {Vec3(0, 0, 0.2f)};
    MeshSource rig(allocator);
    REQUIRE(BuildQuads(rig, lifted));
    // 형상의 첫 꼭짓점과 자리가 똑같지만 삼각형이 쓰지 않는다.
    REQUIRE(rig.AddVertex(Vec3(0, 0, 0)) &&
            NumberedWeights(rig, MeshAttributeName::SkinWeights, 1) != MeshNoAttribute);
    MeshSource geometry(allocator);
    REQUIRE(BuildQuads(geometry, origin, 2));
    auto unmatched = TransferSkinWeights(rig, geometry);
    REQUIRE(unmatched);
    CHECK(unmatched.Value() == 0 && OnlyBone(geometry, 0) == 1 && OnlyBone(geometry, 3) == 4 &&
          OnlyBone(geometry, 4) == 0 && OnlyBone(geometry, 5) == 0);
}

// 모든 정점이 한 자리에 있어도 된다(전체 상자의 크기가 0이다).
TEST(SkinWeightTransfer_SinglePlace) {
    SystemAllocator allocator;
    const Vec3 points[] = {Vec3(5, 5, 5), Vec3(5, 5, 5), Vec3(5, 5, 5), Vec3(5, 5, 5)};
    const uint32 triangle[] = {0, 1, 2};
    const PolygonSpec polygon{Span<const uint32>(triangle, 3), 0};
    MeshSource rig(allocator);
    MeshSource geometry(allocator);
    REQUIRE(BuildPolygonMesh(rig, Span<const Vec3>(points, 4), Span<const PolygonSpec>(&polygon, 1),
                             1, false) &&
            BuildPolygonMesh(geometry, Span<const Vec3>(points, 3),
                             Span<const PolygonSpec>(&polygon, 1), 1, false) &&
            NumberedWeights(rig, MeshAttributeName::SkinWeights, 1) != MeshNoAttribute);
    auto unmatched = TransferSkinWeights(rig, geometry);
    REQUIRE(unmatched);
    CHECK(unmatched.Value() == 0 && OnlyBone(geometry, 0) == 1 && OnlyBone(geometry, 2) == 1);
}

// 프로필도 함께 옮긴다. rig에 없는 프로필은 그대로고, 지우기는 가중치만 지운다.
TEST(SkinWeightTransfer_Profiles) {
    SystemAllocator allocator;
    MeshSource rig(allocator);
    MeshSource geometry(allocator);
    REQUIRE(mesh_source_test::BuildQuad(rig) && mesh_source_test::BuildQuad(geometry) &&
            NumberedWeights(rig, MeshAttributeName::SkinWeights, 1) != MeshNoAttribute &&
            NumberedWeights(rig, "SkinWeights-Bulky", 11) != MeshNoAttribute &&
            NumberedWeights(geometry, "SkinWeights-Mine", 21) != MeshNoAttribute &&
            NumberedWeights(geometry, MeshAttributeName::SkinWeights, 31) != MeshNoAttribute &&
            geometry.AddAttribute(MeshElement::Corner, MeshAttributeName::Normal,
                                  MeshValueType::Vec3, 1));
    REQUIRE(TransferSkinWeights(rig, geometry));
    CHECK(OnlyBone(geometry, 2) == 3 && OnlyBone(geometry, 2, "SkinWeights-Bulky") == 13 &&
          OnlyBone(geometry, 2, "SkinWeights-Mine") == 23);
    RemoveSkinWeights(geometry);
    CHECK(geometry.AttributeCount() == 1 &&
          geometry.FindAttribute(MeshElement::Corner, MeshAttributeName::Normal) == 0);
}

// 옮길 것이 없으면 거부하고 형상은 그대로다.
TEST(SkinWeightTransfer_Rejects) {
    SystemAllocator allocator;
    MeshSource rig(allocator);
    MeshSource geometry(allocator);
    REQUIRE(mesh_source_test::BuildQuad(rig) && mesh_source_test::BuildQuad(geometry));
    CHECK(TransferSkinWeights(rig, geometry).Error() == ErrorCode::InvalidArgument);
    // 프로필만 있는 것도 안 된다.
    REQUIRE(AddWeights(rig, "SkinWeights-Bulky") != MeshNoAttribute);
    CHECK(TransferSkinWeights(rig, geometry).Error() == ErrorCode::InvalidArgument);
    MeshSource points(allocator);
    REQUIRE(points.AddVertex(Vec3(0, 0, 0)) && RigidWeights(points, 1) != MeshNoAttribute);
    CHECK(TransferSkinWeights(points, geometry).Error() == ErrorCode::InvalidArgument &&
          geometry.AttributeCount() == 0);
}

// 어느 할당이 실패해도 OutOfMemory이고 rig는 그대로다.
TEST(SkinWeightTransfer_AllocationFailures) {
    SystemAllocator backing;
    test::NFailAllocator allocator(backing);
    const Vec3 forward[] = {Vec3(0, 0, 0), Vec3(100, 0, 0)};
    const Vec3 backward[] = {Vec3(100, 0, 0), Vec3(0, 0, 0)};
    MeshSource rig(allocator);
    REQUIRE(BuildQuads(rig, forward) &&
            NumberedWeights(rig, MeshAttributeName::SkinWeights, 1) != MeshNoAttribute);
    bool done = false;
    uint64 attempt = 1;
    for (; !done && attempt < 1000; ++attempt) {
        allocator.DisableFailure();
        MeshSource geometry(allocator);
        REQUIRE(BuildQuads(geometry, backward));
        allocator.FailOnAttempt(attempt);
        auto unmatched = TransferSkinWeights(rig, geometry);
        done = unmatched.IsOk();
        CHECK(done || unmatched.Error() == ErrorCode::OutOfMemory);
        allocator.DisableFailure();
    }

    CHECK(done && attempt > 5 && OnlyBone(rig, 7) == 8);
}

} // namespace skin_weight_transfer_tests_file
