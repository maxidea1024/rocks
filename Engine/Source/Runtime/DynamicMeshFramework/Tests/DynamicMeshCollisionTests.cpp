// 편집 메시의 충돌 시험이다(Docs/Design/DynamicMesh 6.5·6.7절). 두 메시 컴포넌트가 함께 쓰는
// 기반(정점 보내기, 거부된 형상, 작업 스레드)은 ProceduralMesh 시험이 확인한다.
#include "../Private/DynamicMeshCollisionFaces.h"
#include "DynamicMeshCollisionTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <DynamicMesh/MeshNormals.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>

namespace dynamic_mesh_collision_tests_file {

using namespace dynamic_mesh_collision_test;

constexpr double BoxTop = 70.0;

// 판 전체를 덮고 윗면이 BoxTop인 상자다.
bool AddCover(CollisionBench& bench) noexcept {
    DynamicMeshSimpleCollision shapes(bench.allocator);
    CollisionBox box;
    box.center = Vec3d(SlabCell, 50.0, BoxTop - 10.0);
    box.size = Vec3d(400.0, 400.0, 20.0);
    return shapes.boxes.TryPushBack(box) && bench.Edit([&](DynamicMeshComponent& mesh) noexcept {
        return mesh.SetSimpleCollision(shapes);
    });
}

TEST(DynamicMeshCollision_StartsOff) {
    CollisionBench bench;
    REQUIRE(bench.ready && bench.EditMesh(&BuildSlab));
    CHECK(bench.Misses(20.0, 20.0) && bench.Misses(20.0, 20.0, true));
    // profile만 켜면 부딪칠 형상이 없다.
    REQUIRE(bench.Block());
    CHECK(bench.Misses(20.0, 20.0) && bench.Misses(20.0, 20.0, true));

    REQUIRE(bench.UseTriangles());
    CHECK(bench.HitsAt(20.0, 20.0, SlabHeight) && bench.HitsAt(180.0, 80.0, SlabHeight, true));
    // 삼각형은 뒤에서도 맞는다.
    HitResult below;
    CHECK(bench.Trace(20.0, 20.0, below, false, true));

    bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.SetComplexAsSimpleCollision(false); });
    CHECK(bench.Misses(20.0, 20.0) && bench.Misses(20.0, 20.0, true));
}

// 삼각형을 지우면 구멍이 나고, 맞은 면은 언제나 메시의 삼각형 번호로 바뀐다.
TEST(DynamicMeshCollision_FollowsTheTriangles) {
    CollisionBench bench;
    REQUIRE(bench.ready && bench.UseTriangles() && bench.EditMesh(&BuildSlab));
    for (uint32 triangle = 0; triangle < 4; ++triangle) {
        CHECK(bench.TriangleAt(triangle) == static_cast<int32>(triangle));
    }

    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept {
        CHECK(mesh.RemoveTriangle(1) == MeshEditStatus::Ok);
        return Result<void>::Success();
    }));
    CHECK(bench.TriangleAt(0) == 0 && bench.TriangleAt(1) == -2);
    CHECK(bench.TriangleAt(2) == 2 && bench.TriangleAt(3) == 3);
    bench.Set([](DynamicMeshComponent& mesh) noexcept {
        CHECK(mesh.TriangleFromCollisionFace(-1) == -1 && mesh.TriangleFromCollisionFace(3) == -1);
    });

    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept { return RaiseAll(mesh, 40.0); }));
    CHECK(bench.HitsAt(20.0, 20.0, 40.0) && bench.TriangleAt(3) == 3);

    // 정점의 번호에 빈자리가 있어도 제자리에 맞는다.
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept {
        CHECK(mesh.RemoveTriangle(0) == MeshEditStatus::Ok && !mesh.IsVertex(0));
        return Result<void>::Success();
    }));
    CHECK(bench.TriangleAt(0) == -2 && bench.TriangleAt(2) == 2 && bench.TriangleAt(3) == 3);
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept {
        mesh = DynamicMesh(mesh.GetAllocator());
        return Result<void>::Success();
    }));
    CHECK(bench.Misses(120.0, 20.0));
}

// 위치만 바꿔도 삼각형이 눌리거나 펴지면 면의 목록이 달라진다.
TEST(DynamicMeshCollision_FlatTrianglesAreLeftOut) {
    CollisionBench bench;
    REQUIRE(bench.ready && bench.UseTriangles() && bench.EditMesh(&BuildSlab));
    const auto move = [&](const Vec3d& place) noexcept {
        return bench.EditMesh([&](DynamicMesh& mesh) noexcept {
            CHECK(mesh.SetPosition(0, place) == MeshEditStatus::Ok);
            return Result<void>::Success();
        });
    };
    // 삼각형 0은 정점 0, 1, 3이다.
    REQUIRE(move(Vec3d(SlabCell, 0.0, SlabHeight)));
    CHECK(bench.TriangleAt(0) == -2 && bench.TriangleAt(1) == 1);
    CHECK(bench.TriangleAt(2) == 2 && bench.TriangleAt(3) == 3);
    REQUIRE(move(Vec3d(0.0, 0.0, SlabHeight)));
    CHECK(bench.TriangleAt(0) == 0 && bench.TriangleAt(3) == 3);
}

TEST(DynamicMeshCollision_FaceListsAreCompared) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    REQUIRE(BuildSlab(mesh) && mesh.Attributes().EnableMaterialIds());
    REQUIRE(mesh.Attributes().MaterialIds()->Set(2, 4000000000u) == MeshEditStatus::Ok);
    TriangleMeshData faces(allocator);
    Array<uint32> ids(allocator);
    REQUIRE(detail::BuildCollisionFaces(mesh, faces, ids) && ids.Size() == 4);
    CHECK(faces.vertices.Size() == 6 && faces.indices.Size() == 12);
    // 슬롯보다 큰 번호는 마지막 슬롯이다.
    CHECK(faces.materialSlots[1] == 0 &&
          faces.materialSlots[2] == static_cast<uint16>(MeshComponent::MaxMaterialSlots - 1));
    const auto same = [&]() noexcept {
        return detail::HasSameCollisionFaces(mesh, faces, ids.View());
    };
    CHECK(same());
    REQUIRE(ComputeVertexNormals(mesh) && RaiseAll(mesh, 3.0));
    CHECK(same());
    REQUIRE(mesh.Attributes().MaterialIds()->Set(3, 1) == MeshEditStatus::Ok);
    CHECK(!same());
    REQUIRE(mesh.Attributes().MaterialIds()->Set(3, 0) == MeshEditStatus::Ok);
    CHECK(same());
    // 정점 5는 마지막 삼각형만 쓴다. 뒤의 면이 빠진 것도 다른 것이다.
    const Vec3d corner = mesh.Position(5);
    REQUIRE(mesh.SetPosition(5, mesh.Position(4)) == MeshEditStatus::Ok);
    CHECK(!same());
    REQUIRE(mesh.SetPosition(5, corner) == MeshEditStatus::Ok);
    CHECK(same());
}

// 단순 질의와 complex 질의가 보는 것이다. 상자의 윗면이 판보다 높다.
TEST(DynamicMeshCollision_Complexity) {
    struct Case {
        CollisionComplexity complexity;
        bool cover;
        // 맞은 높이다. 0은 맞지 않는다.
        double simple;
        double complex;
    };

    const Case cases[] = {{CollisionComplexity::Default, true, BoxTop, SlabHeight},
                          {CollisionComplexity::Default, false, 0.0, SlabHeight},
                          {CollisionComplexity::SimpleAndComplex, true, BoxTop, SlabHeight},
                          {CollisionComplexity::SimpleAsComplex, true, BoxTop, BoxTop},
                          {CollisionComplexity::SimpleAsComplex, false, 0.0, SlabHeight},
                          {CollisionComplexity::ComplexAsSimple, true, SlabHeight, SlabHeight},
                          {CollisionComplexity::ComplexAsSimple, false, SlabHeight, SlabHeight}};
    CollisionBench bench;
    REQUIRE(bench.ready && bench.Block() && bench.EditMesh(&BuildSlab));
    bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.SetComplexCollision(true); });
    for (const Case& value : cases) {
        REQUIRE(value.cover ? AddCover(bench)
                            : bench
                                  .Edit([](DynamicMeshComponent& mesh) noexcept {
                                      return mesh.ClearSimpleCollision();
                                  })
                                  .IsOk());
        bench.Set([&](DynamicMeshComponent& mesh) noexcept {
            mesh.SetCollisionComplexity(value.complexity);
            CHECK(mesh.Complexity() == value.complexity);
        });
        CHECK(value.simple == 0.0 ? bench.Misses(20.0, 20.0)
                                  : bench.HitsAt(20.0, 20.0, value.simple));
        CHECK(bench.HitsAt(20.0, 20.0, value.complex, true));
    }

    // 삼각형을 끄면 상자만 남는다.
    REQUIRE(AddCover(bench));
    bench.Set([](DynamicMeshComponent& mesh) noexcept {
        mesh.SetCollisionComplexity(CollisionComplexity::SimpleAndComplex);
        mesh.SetComplexCollision(false);
    });
    CHECK(bench.HitsAt(20.0, 20.0, BoxTop) && bench.Misses(20.0, 20.0, true));
}

TEST(DynamicMeshCollision_SimpleShapesOfEveryKind) {
    CollisionBench bench;
    REQUIRE(bench.ready && bench.Block());
    DynamicMeshSimpleCollision shapes(bench.allocator);
    CollisionSphere sphere;
    sphere.radius = 10.0f;
    CollisionBox box;
    box.center = Vec3d(100.0, 0.0, 0.0);
    box.size = Vec3d(20.0, 20.0, 40.0);
    CollisionCapsule capsule;
    capsule.center = Vec3d(200.0, 0.0, 0.0);
    capsule.radius = 10.0f;
    capsule.length = 40.0f;
    CollisionTaperedCapsule tapered;
    tapered.center = Vec3d(300.0, 0.0, 0.0);
    tapered.radius0 = 10.0f;
    tapered.radius1 = 10.0f;
    tapered.length = 60.0f;
    CollisionCylinder cylinder;
    cylinder.center = Vec3d(400.0, 0.0, 0.0);
    cylinder.radius = 10.0f;
    cylinder.length = 100.0f;
    ProceduralCollisionConvex convex(bench.allocator);
    for (uint32 corner = 0; corner < 8; ++corner) {
        REQUIRE(convex.points.TryPushBack(Vec3(500.0f + ((corner & 1u) != 0 ? 10.0f : -10.0f),
                                               (corner & 2u) != 0 ? 10.0f : -10.0f,
                                               (corner & 4u) != 0 ? 60.0f : -60.0f)));
    }

    REQUIRE(shapes.spheres.TryPushBack(sphere) && shapes.boxes.TryPushBack(box) &&
            shapes.capsules.TryPushBack(capsule) && shapes.taperedCapsules.TryPushBack(tapered) &&
            shapes.cylinders.TryPushBack(cylinder) && shapes.convexes.TryPushBack(Move(convex)));
    REQUIRE(bench.Edit(
        [&](DynamicMeshComponent& mesh) noexcept { return mesh.SetSimpleCollision(shapes); }));
    const double tops[] = {10.0, 20.0, 30.0, 40.0, 50.0, 60.0};
    double x = 0.0;
    for (const double top : tops) {
        CHECK(bench.HitsAt(x, 0.0, top) && bench.HitsAt(x, 0.0, top, true));
        x += 100.0;
    }

    bench.Set([](DynamicMeshComponent& mesh) noexcept {
        CHECK(mesh.SimpleShapes().ShapeCount() == 6 &&
              mesh.SimpleShapes().convexes[0].points.Size() == 8);
    });
    REQUIRE(bench.Edit(
        [](DynamicMeshComponent& mesh) noexcept { return mesh.ClearSimpleCollision(); }));
    CHECK(bench.Misses(0.0, 0.0) && bench.Misses(500.0, 0.0));
}

// 쓸 수 없는 형상이 하나라도 있으면 앞의 것이 그대로다.
TEST(DynamicMeshCollision_BadShapesAreRefused) {
    CollisionBench bench;
    REQUIRE(bench.ready && bench.Block() && AddCover(bench));
    const auto errorOf = [&](const DynamicMeshSimpleCollision& shapes) noexcept {
        return bench
            .Edit([&](DynamicMeshComponent& mesh) noexcept {
                return mesh.SetSimpleCollision(shapes);
            })
            .Error();
    };
    DynamicMeshSimpleCollision spheres(bench.allocator);
    CollisionSphere sphere;
    REQUIRE(spheres.spheres.TryPushBack(sphere));
    sphere.radius = 0.0f;
    REQUIRE(spheres.spheres.TryPushBack(sphere));
    CHECK(errorOf(spheres) == ErrorCode::InvalidArgument);

    DynamicMeshSimpleCollision flat(bench.allocator);
    ProceduralCollisionConvex sheet(bench.allocator);
    for (const Vec3& point :
         {Vec3(0, 0, 0), Vec3(10, 0, 0), Vec3(0, 10, 0), Vec3(10, 10, 0), Vec3(5, 5, 0)}) {
        REQUIRE(sheet.points.TryPushBack(point));
    }

    REQUIRE(flat.convexes.TryPushBack(Move(sheet)));
    CHECK(errorOf(flat) == ErrorCode::InvalidArgument);

    DynamicMeshSimpleCollision many(bench.allocator);
    sphere.radius = 1.0f;
    for (usize index = 0; index <= DynamicMeshSimpleCollision::MaxShapes; ++index) {
        REQUIRE(many.spheres.TryPushBack(sphere));
    }

    CHECK(errorOf(many) == ErrorCode::CapacityExceeded);
    CHECK(bench.HitsAt(20.0, 20.0, BoxTop));
    bench.Set([](DynamicMeshComponent& mesh) noexcept {
        CHECK(mesh.SimpleShapes().ShapeCount() == 1 && mesh.SimpleShapes().boxes.Size() == 1);
    });
}

// 읽은 값이나 편집한 필드의 나쁜 형상은 한 번 알리고 뺀다. 나머지는 부딪친다.
TEST(DynamicMeshCollision_BadStoredShapesAreLeftOut) {
    LogCounts logs;
    CollisionBench bench;
    REQUIRE(logs.ready && bench.ready && bench.Block() && AddCover(bench));
    const uint32 before = logs.Errors();
    World& world = *bench.world;
    const auto write = [&](const char* name, double number) noexcept {
        auto lease = bench.types.Acquire(ObjectTypeIdOf<DynamicMeshComponent>());
        PropertyPathBuffer path;
        if (!lease || !ParsePropertyPath(lease.Value(), name, path)) {
            return false;
        }

        FieldValue value(bench.allocator);
        value.kind = ValueKind::Float64;
        value.float64 = number;
        return PathWrite(world.Objects(), world.Access(), bench.component, path.View(), value)
            .IsOk();
    };
    REQUIRE(write("simpleCollision.boxes[0].size.z", 0.0) && bench.Step(1));
    CHECK(bench.Misses(20.0, 20.0) && logs.Errors() == before + 1);
    REQUIRE(bench.EditMesh(&BuildSlab));
    CHECK(logs.Errors() == before + 1);
    REQUIRE(write("simpleCollision.boxes[0].size.z", 20.0) && bench.Step(1));
    CHECK(bench.HitsAt(20.0, 20.0, BoxTop) && logs.Errors() == before + 1);

    // 쓸 수 있는 형상이 없으면 삼각형이 complex 질의를 받는다.
    bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.SetComplexCollision(true); });
    CHECK(bench.HitsAt(20.0, 20.0, BoxTop, true));
    REQUIRE(write("simpleCollision.boxes[0].size.z", 0.0) && bench.Step(1));
    CHECK(bench.HitsAt(20.0, 20.0, SlabHeight, true) && bench.Misses(20.0, 20.0));
}

// 미루는 동안 앞 형상으로 부딪친다. 그사이에 메시에서 지운 삼각형은 번호가 없다.
TEST(DynamicMeshCollision_UpdatesCanWait) {
    CollisionBench bench;
    REQUIRE(bench.ready && bench.UseTriangles() && bench.EditMesh(&BuildSlab));
    const auto defer = [&](bool enabled) noexcept {
        bench.Set([&](DynamicMeshComponent& mesh) noexcept {
            mesh.SetDeferCollisionUpdates(enabled);
            CHECK(mesh.DefersCollisionUpdates() == enabled);
        });
    };
    const auto hold = [&](bool held) noexcept {
        bench.Set([&](DynamicMeshComponent& mesh) noexcept { mesh.HoldCollisionUpdates(held); });
    };
    const auto raise = [&](double height) noexcept {
        return bench.EditMesh([&](DynamicMesh& mesh) noexcept { return RaiseAll(mesh, height); });
    };
    const auto isAt = [&](double height) noexcept { return bench.HitsAt(20.0, 20.0, height); };

    defer(true);
    REQUIRE(raise(20.0) && bench.Step(2));
    CHECK(isAt(SlabHeight));
    bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.UpdateCollision(); });
    CHECK(isAt(20.0));
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept {
        CHECK(mesh.RemoveTriangle(1) == MeshEditStatus::Ok);
        return Result<void>::Success();
    }));
    CHECK(bench.TriangleAt(1) == -1 && bench.TriangleAt(0) == 0);
    defer(false);
    CHECK(bench.TriangleAt(1) == -2 && bench.TriangleAt(0) == 0);

    // 둘 중 하나라도 켜져 있으면 미룬다.
    defer(true);
    hold(true);
    REQUIRE(raise(30.0));
    defer(false);
    CHECK(isAt(20.0));
    hold(false);
    CHECK(isAt(30.0));

    // 충돌 설정도 미룬다.
    hold(true);
    bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.SetComplexAsSimpleCollision(false); });
    CHECK(isAt(30.0));
    hold(false);
    CHECK(bench.Misses(20.0, 20.0));
}

// 앞 형상으로 부딪치는 동안 지운 삼각형의 번호를 새 삼각형이 쓴다.
TEST(DynamicMeshCollision_ReusedTriangleIdsAreNotReturned) {
    CollisionBench bench;
    REQUIRE(bench.ready && bench.UseTriangles() && bench.EditMesh(&BuildSlab));
    bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.HoldCollisionUpdates(true); });
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept {
        CHECK(mesh.RemoveTriangle(1) == MeshEditStatus::Ok);
        MeshIndexTriple corners;
        for (int corner = 0; corner < 3; ++corner) {
            const auto vertex = mesh.AddVertex(
                Vec3d(corner == 1 ? 900.0 : 800.0, corner == 2 ? 100.0 : 0.0, SlabHeight));
            if (!vertex) {
                return Result<void>::Failure(vertex.Error());
            }

            corners[corner] = vertex.Value();
        }

        uint32 added = InvalidMeshId;
        CHECK(mesh.AddTriangle(corners, added) == MeshEditStatus::Ok && added == 1);
        return Result<void>::Success();
    }));
    CHECK(bench.TriangleAt(1) == -1 && bench.TriangleAt(0) == 0 && bench.TriangleAt(3) == 3);
    bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.UpdateCollision(); });
    CHECK(bench.TriangleAt(1) == -2 && bench.TriangleAt(3) == 3);
}

// 단순 형상이 모든 질의를 받으면 삼각형이 많아도 알릴 것이 없다.
TEST(DynamicMeshCollision_LimitIsQuietWithoutTriangleCollision) {
    LogCounts logs;
    CollisionBench bench;
    REQUIRE(logs.ready && bench.ready && bench.Block() && AddCover(bench));
    REQUIRE(bench.Command("dynamic_mesh.max_collision_triangles 3"));
    const uint32 before = logs.Warnings();
    bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.SetComplexCollision(true); });
    REQUIRE(bench.EditMesh(&BuildSlab));
    CHECK(bench.HitsAt(20.0, 20.0, BoxTop, true) && logs.Warnings() == before);
}

// 충돌이 꺼져 있으면 알릴 것이 없고, 켜는 때 알린다.
TEST(DynamicMeshCollision_LimitIsReportedWhenCollisionTurnsOn) {
    LogCounts logs;
    CollisionBench bench;
    REQUIRE(logs.ready && bench.ready);
    // 이 World에는 충돌 프로필이 없다. 값으로 끄고 켠다.
    const auto useCollision = [&](CollisionEnabled enabled) noexcept {
        return bench
            .Edit([&](DynamicMeshComponent& mesh) noexcept {
                return mesh.SetCollisionEnabled(enabled);
            })
            .IsOk();
    };
    REQUIRE(useCollision(CollisionEnabled::NoCollision));
    REQUIRE(bench.Command("dynamic_mesh.max_collision_triangles 3"));
    const uint32 before = logs.Warnings();
    bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.SetComplexAsSimpleCollision(true); });
    REQUIRE(bench.EditMesh(&BuildSlab));
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept { return RaiseAll(mesh, 5.0); }));
    CHECK(logs.Warnings() == before);
    REQUIRE(useCollision(CollisionEnabled::QueryAndPhysics));
    CHECK(bench.Misses(20.0, 20.0) && logs.Warnings() == before + 1);
}

// navmesh에 늘 형상을 내면 충돌이 꺼져 있어도 알린다.
TEST(DynamicMeshCollision_LimitIsReportedForNavigation) {
    LogCounts logs;
    CollisionBench bench;
    REQUIRE(logs.ready && bench.ready);
    REQUIRE(bench.Edit([](DynamicMeshComponent& mesh) noexcept {
        return mesh.SetCollisionEnabled(CollisionEnabled::NoCollision);
    }));
    REQUIRE(bench.Edit([](DynamicMeshComponent& mesh) noexcept {
        return mesh.SetNavigationGeometryExport(NavigationGeometryExport::Always);
    }));
    REQUIRE(bench.Command("dynamic_mesh.max_collision_triangles 3"));
    const uint32 before = logs.Warnings();
    bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.SetComplexAsSimpleCollision(true); });
    REQUIRE(bench.EditMesh(&BuildSlab));
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept { return RaiseAll(mesh, 5.0); }));
    CHECK(logs.Warnings() == before + 1);
}

TEST(DynamicMeshCollision_TriangleLimit) {
    LogCounts logs;
    CollisionBench bench;
    REQUIRE(logs.ready && bench.ready && bench.UseTriangles());
    REQUIRE(bench.Command("dynamic_mesh.max_collision_triangles 3"));
    const uint32 before = logs.Warnings();
    REQUIRE(bench.EditMesh(&BuildSlab));
    CHECK(bench.Misses(20.0, 20.0) && logs.Warnings() == before + 1);
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept { return RaiseAll(mesh, 5.0); }));
    CHECK(bench.Misses(20.0, 20.0) && logs.Warnings() == before + 1);
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept {
        CHECK(mesh.RemoveTriangle(3) == MeshEditStatus::Ok);
        return Result<void>::Success();
    }));
    CHECK(bench.HitsAt(20.0, 20.0, 5.0) && logs.Warnings() == before + 1);

    // 다시 넘으면 다시 알리고, 앞의 삼각형도 뺀다.
    const auto build = [](DynamicMesh& mesh) noexcept {
        mesh = DynamicMesh(mesh.GetAllocator());
        return BuildSlab(mesh);
    };
    REQUIRE(bench.EditMesh(build));
    CHECK(bench.Misses(20.0, 20.0) && logs.Warnings() == before + 2);
    REQUIRE(bench.Command("dynamic_mesh.max_collision_triangles -1"));
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept { return RaiseAll(mesh, 7.0); }));
    CHECK(bench.HitsAt(20.0, 20.0, 7.0));
}

#if ROCKS_WITH_EDITOR_DATA
// 되돌리기는 미루지 않는다.
TEST(DynamicMeshCollision_UndoIsNotDeferred) {
    CollisionBench bench;
    REQUIRE(bench.ready && bench.UseTriangles() && bench.EditMesh(&BuildSlab));
    World& world = *bench.world;
    PropertyPathBuffer path;
    {
        auto lease = bench.types.Acquire(ObjectTypeIdOf<DynamicMeshComponent>());
        REQUIRE(lease && ParsePropertyPath(lease.Value(), "mesh", path));
    }

    const Guid fields[] = {path.View().steps[0].fieldId};
    DetachedValue before(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), bench.component, fields[0], before));
    REQUIRE(bench.EditMesh([](DynamicMesh& mesh) noexcept { return RaiseAll(mesh, 50.0); }));
    bench.Set([](DynamicMeshComponent& mesh) noexcept { mesh.HoldCollisionUpdates(true); });
    DetachedValue* const boxes[] = {&before};
    const UndoTarget targets[] = {
        {bench.component, Span<const Guid>(fields), Span<DetachedValue* const>(boxes)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(targets)));
    // World가 다음 갱신에서 편집 효과를 적용한다.
    REQUIRE(bench.Step(1));
    CHECK(bench.HitsAt(20.0, 20.0, SlabHeight));
}
#endif

} // namespace dynamic_mesh_collision_tests_file
