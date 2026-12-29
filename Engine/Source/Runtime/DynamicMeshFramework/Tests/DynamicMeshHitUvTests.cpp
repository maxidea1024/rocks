// 편집 메시 hit의 UV 시험이다(Docs/Design/DynamicMesh 6.5·6.7절).
#include "../Private/DynamicMeshCollisionFaces.h"
#include "DynamicMeshCollisionTestSupport.h"

#include <Core/Guid.h>
#include <DynamicMesh/MeshNormals.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <TestSupport/NFailAllocator.h>

namespace dynamic_mesh_hit_uv_tests_file {

using namespace dynamic_mesh_collision_test;

bool EditSlabUvs(CollisionBench& bench, float scale) noexcept {
    return bench.EditMesh([&](DynamicMesh& mesh) noexcept { return SetSlabUvs(mesh, scale); })
        .IsOk();
}

TEST(DynamicMeshHitUv_FollowsTheSetting) {
    CollisionBench off;
    REQUIRE(off.ready && off.UseTriangles() && off.EditMesh(&BuildSlab) && EditSlabUvs(off, 1.0f));
    CHECK(off.TriangleAt(0) == 0 && off.HasNoUvs());

    CollisionBench on({}, nullptr, true);
    REQUIRE(on.ready && on.UseTriangles() && on.EditMesh(&BuildSlab));
    // UV 층이 없는 메시다.
    CHECK(on.TriangleAt(0) == 0 && on.HasNoUvs());
    REQUIRE(EditSlabUvs(on, 1.0f));
    CHECK(on.HasSlabUvs(1.0f) && on.UvAt(0, 2).Error() == ErrorCode::NotFound);
}

TEST(DynamicMeshHitUv_FollowsEdits) {
    CollisionBench bench({}, nullptr, true);
    REQUIRE(bench.ready && bench.UseTriangles() && bench.EditMesh(&BuildSlab));
    REQUIRE(EditSlabUvs(bench, 1.0f));
    // 정점만 보낸 뒤에도 UV가 남는다.
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept { return RaiseAll(mesh, 30.0); }));
    CHECK(bench.HitsAt(20.0, 20.0, 30.0) && bench.HasSlabUvs(1.0f));
    // UV만 고쳤다.
    REQUIRE(EditSlabUvs(bench, 3.0f));
    CHECK(bench.HasSlabUvs(3.0f));
    // 위치와 UV를 함께 고쳤다.
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept {
        auto raised = RaiseAll(mesh, 50.0);
        return raised ? SetSlabUvs(mesh, 2.0f) : Move(raised);
    }));
    CHECK(bench.HitsAt(20.0, 20.0, 50.0) && bench.HasSlabUvs(2.0f));
    // 값을 없앤 삼각형은 (0, 0)이고 이웃은 그대로다.
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept {
        CHECK(mesh.Attributes().UvLayer(0)->UnsetTriangle(3) == MeshEditStatus::Ok);
        return Result<void>::Success();
    }));
    const auto unset = bench.UvAt(3, 0);
    CHECK(unset && unset.Value() == Vec2());
    CHECK(bench.UvAt(3, 1).IsOk());
    const auto kept = bench.UvAt(2, 0);
    CHECK(kept && kept.Value() != Vec2());
}

// 지운 삼각형 뒤에서는 면의 번호와 삼각형의 번호가 다르다. 삼각형 3은 이웃과 다른 원소를 쓴다.
TEST(DynamicMeshHitUv_FacesSkipTriangles) {
    CollisionBench bench({}, nullptr, true);
    REQUIRE(bench.ready && bench.UseTriangles() && bench.EditMesh(&BuildSlab));
    REQUIRE(EditSlabUvs(bench, 1.0f));
    constexpr Vec2 Seam(9.0f, 7.0f);
    REQUIRE(bench.EditMesh([&](DynamicMesh& mesh) noexcept {
        CHECK(mesh.RemoveTriangle(1) == MeshEditStatus::Ok);
        MeshUvOverlay& uvs = *mesh.Attributes().UvLayer(0);
        MeshIndexTriple elements;
        for (uint32& element : elements.ids) {
            auto added = uvs.AddElement(Seam);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            element = added.Value();
        }

        CHECK(uvs.SetTriangle(3, elements) == MeshEditStatus::Ok);
        return Result<void>::Success();
    }));
    CHECK(bench.TriangleAt(1) == -2 && bench.TriangleAt(2) == 2 && bench.TriangleAt(3) == 3);
    CHECK(CollisionBench::IsNear(bench.UvAt(2, 0), Vec2(0.6f, 0.1f)));
    CHECK(CollisionBench::IsNear(bench.UvAt(2, 1), Vec2(0.1f, 0.6f)));
    CHECK(CollisionBench::IsNear(bench.UvAt(3, 0), Seam));
    CHECK(CollisionBench::IsNear(bench.UvAt(3, 1), Vec2(0.4f, 0.9f)));
}

// 실행 중에 바꾼 물리 설정은 다음 편집이 맞춘다. UV를 고치지 않은 편집이어도 된다.
TEST(DynamicMeshHitUv_NextEditFollowsTheSetting) {
    CollisionBench bench({}, nullptr, true);
    REQUIRE(bench.ready && bench.UseTriangles() && bench.EditMesh(&BuildSlab));
    REQUIRE(EditSlabUvs(bench, 1.0f));
    const auto support = [&](bool enabled) noexcept {
        config::ConfigContext& settings = bench.settings.Context();
        return settings
                   .AddAssignment(config::ConfigLayer::Project, "HitUv",
                                  "Engine.Physics.supportUvFromHitResults",
                                  enabled ? "true" : "false")
                   .IsOk() &&
               settings.Sync().IsOk();
    };
    REQUIRE(support(false));
    CHECK(bench.HasSlabUvs(1.0f));
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept { return ComputeVertexNormals(mesh); }));
    CHECK(bench.HasNoUvs());
    REQUIRE(support(true));
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept { return RaiseAll(mesh, 40.0); }));
    CHECK(bench.HasSlabUvs(1.0f));
}

// 저장한 레벨과 프리팹은 메시를 가진 채 등록한다.
TEST(DynamicMeshHitUv_SurvivesRegistration) {
    CollisionBench bench({}, nullptr, true);
    REQUIRE(bench.ready);
    auto actor = bench.world->SpawnActorDeferred<Actor>();
    REQUIRE(actor);
    auto added = bench.world->AddComponent<DynamicMeshComponent>(actor.Value());
    REQUIRE(added);
    bench.component = added.Value();
    REQUIRE(bench.UseTriangles() && bench.EditMesh(&BuildSlab) && EditSlabUvs(bench, 1.0f));
    REQUIRE(bench.world->FinishSpawning(actor.Value()));
    CHECK(bench.HasSlabUvs(1.0f));
}

TEST(DynamicMeshHitUv_DisablingCanBeUndone) {
    CollisionBench bench({}, nullptr, true);
    REQUIRE(bench.ready && bench.UseTriangles() && bench.EditMesh(&BuildSlab));
    REQUIRE(EditSlabUvs(bench, 1.0f));
    World& world = *bench.world;
    PropertyPathBuffer path;
    {
        auto lease = bench.types.Acquire(ObjectTypeIdOf<DynamicMeshComponent>());
        REQUIRE(lease && ParsePropertyPath(lease.Value(), "disableUvHitResults", path));
    }

    const Guid fields[] = {path.View().steps[0].fieldId};
    DetachedValue before(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), bench.component, fields[0], before));
    bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.SetDisableUvHitResults(true); });
    CHECK(bench.HasNoUvs());
    DetachedValue* const boxes[] = {&before};
    const UndoTarget targets[] = {
        {bench.component, Span<const Guid>(fields), Span<DetachedValue* const>(boxes)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(targets)));
    // World가 다음 갱신에서 편집 효과를 적용한다.
    REQUIRE(bench.Step(1));
    CHECK(bench.HasSlabUvs(1.0f));
}

TEST(DynamicMeshHitUv_CanBeDisabled) {
    CollisionBench bench({}, nullptr, true);
    REQUIRE(bench.ready && bench.UseTriangles() && bench.EditMesh(&BuildSlab));
    REQUIRE(EditSlabUvs(bench, 1.0f) && bench.HasSlabUvs(1.0f));
    const auto disable = [&](bool disabled) noexcept {
        bench.Set(
            [&](DynamicMeshComponent& mesh) noexcept { mesh.SetDisableUvHitResults(disabled); });
    };
    disable(true);
    CHECK(bench.TriangleAt(0) == 0 && bench.HasNoUvs());
    REQUIRE(EditSlabUvs(bench, 2.0f));
    CHECK(bench.HasNoUvs());
    disable(false);
    CHECK(bench.HasSlabUvs(2.0f));
    // 미루는 동안에는 앞 UV를 둔다.
    bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.HoldCollisionUpdates(true); });
    REQUIRE(EditSlabUvs(bench, 4.0f));
    disable(true);
    CHECK(bench.HasSlabUvs(2.0f));
    disable(false);
    bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.HoldCollisionUpdates(false); });
    CHECK(bench.HasSlabUvs(4.0f));
}

TEST(DynamicMeshHitUv_ValuesAreCompared) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    REQUIRE(BuildSlab(mesh) && SetSlabUvs(mesh, 1.0f));
    TriangleMeshData faces(allocator);
    Array<uint32> ids(allocator);
    REQUIRE(detail::BuildCollisionFaces(mesh, faces, ids));
    TriangleUvData uvs(allocator);
    REQUIRE(detail::BuildCollisionUvs(mesh, ids.View(), uvs));
    REQUIRE(uvs.channelCount == 2 && uvs.triangleCount == 4 && uvs.uvs.Size() == 24);
    // 모서리의 차례가 충돌 면과 같다.
    for (uint32 face = 0; face < 4; ++face) {
        for (uint32 corner = 0; corner < 3; ++corner) {
            const Vec3 at(faces.vertices[faces.indices[face * 3 + corner]] / (2.0 * SlabCell));
            CHECK(uvs.At(0, face, corner) == Vec2(at.x, at.y));
            CHECK(uvs.At(1, face, corner) == Vec2(at.y, at.x));
        }
    }

    const auto same = [&]() noexcept { return detail::HasSameCollisionUvs(mesh, ids.View(), uvs); };
    CHECK(same());
    REQUIRE(ComputeVertexNormals(mesh) && RaiseAll(mesh, 3.0));
    CHECK(same());
    // 마지막 층의 마지막 삼각형만 쓰는 정점이다.
    MeshUvOverlay& last = *mesh.Attributes().UvLayer(1);
    const uint32 element = last.ElementAt(3, 5);
    const Vec2 before = last.GetValue(element);
    REQUIRE(last.SetValue(element, Vec2(before.x, before.y + 1.0f)) == MeshEditStatus::Ok);
    CHECK(!same());
    REQUIRE(last.SetValue(element, before) == MeshEditStatus::Ok);
    CHECK(same());
    REQUIRE(mesh.Attributes().SetUvLayerCount(1));
    CHECK(!same());
}

TEST(DynamicMeshHitUv_AllocationFailureIsReported) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    REQUIRE(BuildSlab(mesh) && SetSlabUvs(mesh, 1.0f));
    const uint32 ids[] = {0, 1, 2, 3};
    test::NFailAllocator failing(allocator);
    failing.FailFromAttempt(1);
    TriangleUvData uvs(failing);
    const auto built = detail::BuildCollisionUvs(mesh, Span<const uint32>(ids), uvs);
    CHECK(!built && built.Error() == ErrorCode::OutOfMemory);
    CHECK(uvs.channelCount == 0 && uvs.triangleCount == 0 && uvs.uvs.IsEmpty());
}

} // namespace dynamic_mesh_hit_uv_tests_file
