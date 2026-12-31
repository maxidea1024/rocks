#include "SkinGridTestSupport.h"
#include "SkinnedMeshTestSupport.h"

#include "../Private/SkinBoneReplacement.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <MeshTools/SkinnedMeshBones.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 뺀 본 대신 쓸 본과, 조립 메시의 붙임에서 본을 빼는 시험이다(Docs/Design/Polyte 11.6.1절,
// Docs/Design/MeshAnimationAssets 6.8.2절).
using namespace rocks;

namespace skin_bone_replacement_tests_file {

namespace {

namespace grid = rocks::skin_grid_test;

// 본 5개다: b0(루트) ← b1 ← b2, b1 ← b3, b0 ← b4. 기준 pose는 모두 단위다.
struct Rig {
    Rig() noexcept : bones(fixture.allocator), inverseBind(fixture.allocator) {
        ready = fixture.ready;
        for (const int32 parent : {NoParentBone, 0, 1, 1, 0}) {
            ready =
                ready &&
                skinned_mesh_test::AddBone(fixture.names, bones, parent, Transform::Identity()) &&
                inverseBind.TryPushBack(Mat4d::Identity()).IsOk();
        }
    }

    Result<void> Remove(uint32 bone, Span<const Transform> pose,
                        PolyteAttachment& attachment) noexcept {
        const Name removed[] = {bones.bones[bone].name};
        return skin_bones::RemoveAttachmentBones(bones, removed, pose, inverseBind.View(),
                                                 fixture.allocator,
                                                 Span<PolyteAttachment>(&attachment, 1));
    }

    skinned_mesh_test::SkinFixture fixture;
    BoneHierarchy bones;
    Array<Mat4d> inverseBind;
    bool ready = false;
};

PolyteAttachment Following(Span<const BoneInfluence> bones) noexcept {
    PolyteAttachment attachment;
    attachment.influenceCount = static_cast<uint32>(bones.Size());
    for (usize at = 0; at < bones.Size(); ++at) {
        attachment.bones[at] = bones[at].boneIndex;
        attachment.weights[at] = bones[at].weight;
    }

    return attachment;
}

bool Follows(const PolyteAttachment& attachment, Span<const BoneInfluence> bones) noexcept {
    bool same = attachment.influenceCount == bones.Size();
    for (uint32 at = 0; at < PolyteMaxInfluences; ++at) {
        const BoneInfluence wanted = at < bones.Size() ? bones[at] : BoneInfluence{};
        same = same && attachment.bones[at] == wanted.boneIndex &&
               attachment.weights[at] == wanted.weight;
    }

    return same;
}

bool Near(const Vec3& a, const Vec3& b) noexcept {
    constexpr float Tolerance = 1.0e-3f;
    return math::Abs(a.x - b.x) <= Tolerance && math::Abs(a.y - b.y) <= Tolerance &&
           math::Abs(a.z - b.z) <= Tolerance;
}

Vec3 Direction(const Vec3& value) noexcept {
    return value * (1.0f / platform::PlatformMath::Sqrt(Dot(value, value)));
}

} // namespace

// 뺀 본은 남은 조상을 쓴다. 자식도 함께 빠진다. 루트와 없는 이름은 빼지 않는다.
TEST(SkinBoneReplacement_FindsTheKeptAncestor) {
    Rig rig;
    REQUIRE(rig.ready);
    const auto finds = [&](Span<const Name> removed, bool any, Span<const uint16> wanted) noexcept {
        Array<uint16> found(rig.fixture.allocator);
        auto removes = skin_bones::FindReplacements(rig.bones, removed, found);
        bool same = removes && removes.Value() == any && found.Size() == wanted.Size();
        for (usize bone = 0; same && bone < wanted.Size(); ++bone) {
            same = found[bone] == wanted[bone];
        }

        return same;
    };
    const Name middle[] = {rig.bones.bones[1].name};
    const uint16 withoutMiddle[] = {0, 0, 0, 0, 4};
    CHECK(finds(middle, true, withoutMiddle));
    const Name leaves[] = {rig.bones.bones[4].name, rig.bones.bones[3].name};
    const uint16 withoutLeaves[] = {0, 1, 2, 1, 0};
    CHECK(finds(leaves, true, withoutLeaves));
    const uint16 all[] = {0, 1, 2, 3, 4};
    const Name kept[] = {rig.bones.bones[0].name, rig.fixture.names.TryIntern("nothing").Value()};
    CHECK(finds(kept, false, all) && finds({}, false, all));
}

// 같은 본이 되면 가중치를 더하고 다시 큰 것부터 놓는다. 같은 크기면 본 번호가 작은 것이 앞이다.
TEST(SkinBoneReplacement_MergesTheWeights) {
    Rig rig;
    REQUIRE(rig.ready);
    const BoneInfluence before[] = {{4, 30000}, {2, 20000}, {3, 10000}, {0, 5535}};
    PolyteAttachment attachment = Following(before);
    attachment.transform.origin = Vec3(1.0f, 2.0f, 3.0f);
    REQUIRE(rig.Remove(1, {}, attachment));
    const BoneInfluence merged[] = {{0, 35535}, {4, 30000}};
    CHECK(Follows(attachment, merged));
    CHECK(attachment.transform.origin == Vec3(1.0f, 2.0f, 3.0f));

    const BoneInfluence even[] = {{4, 32000}, {2, 32000}, {1, 1535}};
    attachment = Following(even);
    REQUIRE(rig.Remove(2, {}, attachment));
    const BoneInfluence raised[] = {{1, 33535}, {4, 32000}};
    CHECK(Follows(attachment, raised));
    const BoneInfluence tied[] = {{4, 32000}, {3, 32000}, {2, 1535}};
    attachment = Following(tied);
    REQUIRE(rig.Remove(3, {}, attachment));
    const BoneInfluence ordered[] = {{1, 32000}, {4, 32000}, {2, 1535}};
    CHECK(Follows(attachment, ordered));

    // 루트는 빼지 않으므로 그대로다.
    attachment = Following(before);
    REQUIRE(rig.Remove(0, {}, attachment));
    CHECK(Follows(attachment, before));
}

// 붙임을 굽는 자리는 같은 영향을 가진 정점을 굽는 자리와 같다.
TEST(SkinBoneReplacement_BakesLikeAVertex) {
    Rig rig;
    SkinnedMeshBuildResult mesh(rig.fixture.allocator);
    grid::SkinGrid shape;
    shape.high = true;
    REQUIRE(rig.ready && grid::MakeSkinGrid(shape, mesh) && mesh.boneMap.Size() == 5);
    Transform pose[5];
    pose[1].rotation = Quaternion(0.0, 0.3826834323650898, 0.0, 0.9238795325112867);
    pose[1].translation = Vec3d(0.0, 0.0, 30.0);
    pose[3].translation = Vec3d(10.0, -20.0, 0.0);
    pose[3].scale = Vec3d(2.0, 2.0, 2.0);
    // 빼지 않는 본의 pose는 쓰지 않는다.
    pose[4].translation = Vec3d(900.0, 0.0, 0.0);

    Array<PolyteAttachment> attachments(rig.fixture.allocator);
    const uint32 vertices = mesh.mesh.VertexCount();
    for (uint32 vertex = 0; vertex < vertices; ++vertex) {
        PolyteAttachment attachment;
        attachment.transform.origin = mesh.mesh.positions[vertex];
        for (uint32 slot = 0; slot < shape.influences; ++slot) {
            const BoneInfluence influence = grid::InfluenceAt(mesh, mesh.influences, vertex, slot);
            attachment.bones[slot] = influence.boneIndex;
            attachment.weights[slot] = influence.weight;
        }

        attachment.influenceCount = shape.influences;
        REQUIRE(attachments.TryPushBack(attachment));
    }

    const Name removed[] = {rig.bones.bones[1].name};
    REQUIRE(skin_bones::RemoveAttachmentBones(rig.bones, removed, pose, rig.inverseBind.View(),
                                              rig.fixture.allocator, attachments.View()));
    const Vec3 still = mesh.mesh.positions[0];
    SkinnedMeshBoneRemoval removal;
    removal.bonesToRemove = removed;
    removal.bakePose = pose;
    REQUIRE(RemoveSkinnedMeshBones(rig.bones, removal, mesh));
    uint32 wrong = 0;
    uint32 moved = 0;
    for (uint32 vertex = 0; vertex < vertices; ++vertex) {
        const PolyteAttachment& attachment = attachments[vertex];
        wrong += Near(attachment.transform.origin, mesh.mesh.positions[vertex]) ? 0 : 1;
        wrong += Near(Direction(attachment.transform.axisZ), mesh.mesh.normals[vertex]) &&
                         Near(Direction(attachment.transform.axisX), mesh.mesh.tangents[vertex])
                     ? 0
                     : 1;
        moved += attachment.transform.axisX == Vec3(1.0f, 0.0f, 0.0f) ? 0 : 1;
        for (uint32 slot = 0; slot < attachment.influenceCount; ++slot) {
            const BoneInfluence influence = grid::InfluenceAt(mesh, mesh.influences, vertex, slot);
            wrong += influence.boneIndex == attachment.bones[slot] &&
                             influence.weight == attachment.weights[slot]
                         ? 0
                         : 1;
        }
    }

    CHECK(wrong == 0 && moved != 0);
    CHECK(!Near(still, mesh.mesh.positions[0]));
}

// 구운 변환이 부피를 잃으면 오류다. 남는 본의 pose는 상관없다.
TEST(SkinBoneReplacement_RejectsAFlattenedAttachment) {
    Rig rig;
    REQUIRE(rig.ready);
    Transform pose[5];
    pose[3].scale = Vec3d(1.0, 0.0, 1.0);
    const BoneInfluence bones[] = {{3, BoneWeightTotal}};
    PolyteAttachment attachment = Following(bones);
    auto flattened = rig.Remove(3, pose, attachment);
    CHECK(!flattened && flattened.Error() == ErrorCode::InvalidArgument);
    attachment = Following(bones);
    CHECK(rig.Remove(4, pose, attachment) && Follows(attachment, bones));
}

} // namespace skin_bone_replacement_tests_file
