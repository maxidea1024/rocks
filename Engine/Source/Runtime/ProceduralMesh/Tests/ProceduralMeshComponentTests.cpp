// 절차 메시 컴포넌트의 구간·경계·저장 시험이다(Docs/Design/DynamicMesh 4.1·4.2·4.8절).
#include "ProceduralMeshComponentTestSupport.h"

#include <Base/Compiler.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/PlatformMath.h>
#include <World/Level.generated.h>
#include <World/WorldCreationPermit.h>

namespace procedural_mesh_component_tests_file {

using namespace procedural_mesh_component_test_support;

constexpr int32 LastSectionIndex = ProceduralMeshComponent::MaxMaterialSlots - 1;

usize SectionCount(MeshBench& bench) noexcept {
    return bench.Of([](ProceduralMeshComponent& mesh) noexcept { return mesh.NumSections(); });
}

usize VertexCount(MeshBench& bench, int32 index) noexcept {
    return bench.Of([&](ProceduralMeshComponent& mesh) noexcept {
        const ProceduralMeshSection* section = mesh.MeshSection(index);
        return section != nullptr ? section->vertices.Size() : usize{0};
    });
}

ComponentBounds BoundsOf(MeshBench& bench) noexcept {
    return bench.Of([](ProceduralMeshComponent& mesh) noexcept { return mesh.Bounds(); });
}

bool NearVector(const Vec3d& value, const Vec3d& expected) noexcept {
    return (value - expected).Length() <= HeightTolerance;
}

TEST(ProceduralMeshComponent_CreateFillsTheGap) {
    MeshBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.CreateQuad(2, Quad(0.0f, 0.0f)));
    CHECK(SectionCount(bench) == 3);
    CHECK(VertexCount(bench, 0) == 0);
    CHECK(VertexCount(bench, 2) == 4);
    CHECK(bench.Of([](ProceduralMeshComponent& mesh) noexcept { return mesh.NumMaterials(); }) ==
          3);
    CHECK(bench.Of([](ProceduralMeshComponent& mesh) noexcept {
        return mesh.IsMeshSectionVisible(1) && !mesh.IsMeshSectionVisible(3) &&
               !mesh.IsMeshSectionVisible(-1) && mesh.MeshSection(3) == nullptr &&
               mesh.MeshSection(-1) == nullptr;
    }));

    // 비운 구간은 번호를 지키고, 모두 지우면 수가 0이다.
    REQUIRE(bench.CreateQuad(1, Quad(0.0f, 0.0f)));
    REQUIRE(bench.Edit(
        [](ProceduralMeshComponent& mesh) noexcept { return mesh.ClearMeshSection(1); }));
    CHECK(SectionCount(bench) == 3);
    CHECK(VertexCount(bench, 1) == 0);
    CHECK(VertexCount(bench, 2) == 4);
    REQUIRE(bench.Edit(
        [](ProceduralMeshComponent& mesh) noexcept { return mesh.ClearAllMeshSections(); }));
    CHECK(SectionCount(bench) == 0);
}

TEST(ProceduralMeshComponent_RejectsBadNumbersAndKeepsTheValue) {
    MeshBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)));
    const Quad other(0.0f, 50.0f);
    CHECK(bench.CreateQuad(-1, other).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.CreateQuad(LastSectionIndex + 1, other).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.MoveQuad(1, other).Error() == ErrorCode::NotFound);
    CHECK(bench.MoveQuad(-1, other).Error() == ErrorCode::InvalidArgument);
    CHECK(
        bench.Edit([](ProceduralMeshComponent& mesh) noexcept { return mesh.ClearMeshSection(1); })
            .Error() == ErrorCode::NotFound);
    CHECK(bench
              .Edit([](ProceduralMeshComponent& mesh) noexcept {
                  return mesh.SetMeshSectionVisible(1, false);
              })
              .Error() == ErrorCode::NotFound);

    // 범위 밖 정점 번호로 만들기는 앞 구간을 둔다.
    const uint32 broken[] = {0, 1, 4};
    CHECK(bench
              .Edit([&](ProceduralMeshComponent& mesh) noexcept {
                  return mesh.CreateMeshSection(0, other.Streams(), Span<const uint32>(broken),
                                                true);
              })
              .Error() == ErrorCode::InvalidArgument);
    CHECK(bench.HitsAt(50.0, 40.0, 0.0));

    // 유한하지 않은 위치도 같다.
    Quad infinite(0.0f, 50.0f);
    infinite.positions[1].x = platform::PlatformMath::Infinity<float>();
    CHECK(bench.MoveQuad(0, infinite).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.HitsAt(50.0, 40.0, 0.0));
    CHECK(SectionCount(bench) == 1);
}

// 같은 정점을 두 번 쓰는 삼각형은 버리고 한 번 알린다.
TEST(ProceduralMeshComponent_WarnsAboutDroppedTriangles) {
    LogCounts logs;
    MeshBench bench;
    REQUIRE(logs.ready && bench.ready);
    const Quad quad(0.0f, 0.0f);
    REQUIRE(bench.CreateQuad(1, quad));
    const uint32 indices[] = {0, 2, 1, 1, 1, 2, 3, 0, 0};
    const uint32 before = logs.Warnings();
    REQUIRE(bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
        return mesh.CreateMeshSection(0, quad.Streams(), Span<const uint32>(indices), false);
    }));
    CHECK(logs.Warnings() == before + 1);
    CHECK(bench.Of([](ProceduralMeshComponent& mesh) noexcept {
        return mesh.MeshSection(0)->indices.Size();
    }) == 3);
}

// 자기 구간을 자기에게 넣어도 된다. 받은 값이 온전하지 않으면 그대로 둔다.
TEST(ProceduralMeshComponent_SetSectionCopies) {
    MeshBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 20.0f)));
    REQUIRE(bench.Edit([](ProceduralMeshComponent& mesh) noexcept {
        return mesh.SetMeshSection(5, *mesh.MeshSection(0));
    }));
    REQUIRE(bench.Edit([](ProceduralMeshComponent& mesh) noexcept {
        return mesh.SetMeshSection(0, *mesh.MeshSection(0));
    }));
    CHECK(SectionCount(bench) == 6);
    CHECK(VertexCount(bench, 0) == 4);
    CHECK(VertexCount(bench, 5) == 4);

    ProceduralMeshSection broken(bench.allocator);
    REQUIRE(broken.indices.TryPushBack(0));
    CHECK(bench
              .Edit([&](ProceduralMeshComponent& mesh) noexcept {
                  return mesh.SetMeshSection(0, broken);
              })
              .Error() == ErrorCode::InvalidArgument);
    CHECK(VertexCount(bench, 0) == 4);
}

TEST(ProceduralMeshComponent_BoundsFollowTheSections) {
    MeshBench bench;
    REQUIRE(bench.ready);
    // 구간이 없으면 원점의 크기 0 상자다.
    REQUIRE(bench.Edit([](ProceduralMeshComponent& mesh) noexcept {
        return mesh.SetRelativeLocation(Vec3d(10, 20, 30));
    }));
    CHECK(NearVector(BoundsOf(bench).origin, Vec3d(10, 20, 30)));
    CHECK(BoundsOf(bench).sphereRadius <= HeightTolerance);

    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)));
    REQUIRE(bench.CreateQuad(1, Quad(200.0f, 40.0f), false));
    CHECK(NearVector(BoundsOf(bench).origin, Vec3d(160, 70, 50)));
    CHECK(NearVector(BoundsOf(bench).boxExtent, Vec3d(150, 50, 20)));

    // 숨긴 구간도 넣는다. 옮긴 정점은 따라온다.
    REQUIRE(bench.Edit([](ProceduralMeshComponent& mesh) noexcept {
        return mesh.SetMeshSectionVisible(1, false);
    }));
    CHECK(NearVector(BoundsOf(bench).boxExtent, Vec3d(150, 50, 20)));
    REQUIRE(bench.MoveQuad(1, Quad(0.0f, -80.0f)));
    CHECK(NearVector(BoundsOf(bench).origin, Vec3d(60, 70, -10)));
    CHECK(NearVector(BoundsOf(bench).boxExtent, Vec3d(50, 50, 40)));

    REQUIRE(bench.Edit(
        [](ProceduralMeshComponent& mesh) noexcept { return mesh.ClearAllMeshSections(); }));
    CHECK(NearVector(BoundsOf(bench).origin, Vec3d(10, 20, 30)));
}

// 바뀐 값은 sections의 통지로 알리고, 바꾸지 못한 호출은 알리지 않는다.
TEST(ProceduralMeshComponent_NotifiesSectionChanges) {
    MeshBench bench;
    REQUIRE(bench.ready);
    uint32 notices = 0;
    PropertyPathBuffer path;
    auto lease = bench.types.Acquire(ObjectTypeIdOf<ProceduralMeshComponent>());
    REQUIRE(lease && ParsePropertyPath(lease.Value(), "sections", path));
    auto subscribed = bench.world->Objects().TrySubscribe(
        bench.world->Access(), bench.component, NotifyTarget{path.View().steps[0].fieldId},
        FieldChangeDelegate::CreateLambda([&notices](ObjectHandle, Guid) noexcept { ++notices; }));
    REQUIRE(subscribed);

    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)));
    CHECK(notices == 1);
    REQUIRE(bench.MoveQuad(0, Quad(0.0f, 10.0f)));
    CHECK(notices == 2);
    CHECK(!bench.MoveQuad(3, Quad(0.0f, 10.0f)));
    REQUIRE(bench.Edit([](ProceduralMeshComponent& mesh) noexcept {
        return mesh.SetMeshSectionVisible(0, true);
    }));
    CHECK(notices == 2);
    REQUIRE(bench.world->Objects().Unsubscribe(bench.world->Access(), subscribed.Value()));
}

// 저장하고 읽은 World에서 같은 자리에 충돌한다. 번호가 깨진 구간은 Error를 남기고 나머지는 산다.
TEST(ProceduralMeshComponent_SaveRoundTripIgnoresBrokenSections) {
    LogCounts logs;
    REQUIRE(logs.ready);
    SystemAllocator allocator;
    Array<uint8> saved(allocator);
    {
        MeshBench bench(WorldKind::Editor);
        REQUIRE(bench.ready);
        World& world = *bench.world;
        auto level = world.CreateLevel("Tunnel");
        REQUIRE(level);
        SpawnParams params;
        params.level = level.Value();
        auto actor = world.SpawnActor<Actor>(params);
        REQUIRE(actor);
        auto added = world.AddComponent<ProceduralMeshComponent>(actor.Value());
        REQUIRE(added);
        bench.component = added.Value();
        // 한 평면에 모인 볼록체다. 물리가 받지 않지만, 읽을 때 컴포넌트가 지워지지 않는다.
        Array<ProceduralMeshSection> none(allocator);
        Array<ProceduralCollisionConvex> convexes(allocator);
        const Quad flat(0.0f, 0.0f);
        REQUIRE(AppendConvex(convexes, Span<const Vec3>(flat.positions)));
        REQUIRE(bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
            return mesh.ReplaceContents(Move(none), Move(convexes));
        }));
        REQUIRE(bench.CreateQuad(0, Quad(0.0f, 30.0f)));
        REQUIRE(bench.CreateQuad(1, Quad(200.0f, 60.0f)));

        // 함수가 막는 값을 저장된 데이터로 만든다.
        REQUIRE(bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
            auto lease = bench.types.Acquire(ObjectTypeIdOf<ProceduralMeshComponent>());
            PropertyPathBuffer path;
            if (!lease || !ParsePropertyPath(lease.Value(), "sections[1].indices[2]", path)) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            FieldValue value(allocator);
            value.kind = ValueKind::UInt32;
            value.unsignedInteger = 99;
            return PathWrite(world.Objects(), world.Access(), PathTarget::Raw(mesh, lease.Value()),
                             path.View(), value);
        }));
        auto bytes = SaveObjectGraph(allocator, world.Objects(), world.Access(), level.Value());
        REQUIRE(bytes);
        saved = Move(bytes.Value());
    }

    const uint32 before = logs.Errors();
    MeshBench target;
    REQUIRE(target.ready);
    World& world = *target.world;
    ObjectHandle levelHandle;
    {
        auto permit = world.BeginExternalCreation();
        REQUIRE(permit);
        ObjectGraphLoadOptions load;
        load.worldOnlyCreationKey = permit.Value().CreationKey();
        auto root = LoadObjectGraph(allocator, world.Objects(), target.types, world.Access(),
                                    saved.View(), load);
        REQUIRE(root);
        auto adopted = world.AdoptLevel(Move(root.Value()), LevelAdoptOptions{});
        permit.Value().Release();
        REQUIRE(adopted);
        levelHandle = adopted.Value().level;
    }

    // 망가진 구간과 볼록체를 하나씩 알린다.
    CHECK(logs.Errors() == before + 2);
    ObjectHandle loaded;
    REQUIRE(world.With<Level>(levelHandle, [&](Level& level) noexcept {
        for (const ObjectHandle actorHandle : level.Actors()) {
            (void)world.With<Actor>(actorHandle, [&](Actor& owner) noexcept {
                for (const ObjectHandle candidate : owner.Components()) {
                    if (world.With<ProceduralMeshComponent>(
                            candidate, [](ProceduralMeshComponent&) noexcept {})) {
                        loaded = candidate;
                    }
                }
            });
        }
    }));
    REQUIRE(!loaded.IsNull());
    target.component = loaded;
    REQUIRE(target.Step(1));
    CHECK(target.HitsAt(50.0, 40.0, 30.0));
    CHECK(target.Misses(250.0, 40.0));
    // 값은 지우지 않는다.
    CHECK(SectionCount(target) == 2);
    CHECK(VertexCount(target, 1) == 4);
    CHECK(NearVector(BoundsOf(target).boxExtent, Vec3d(50, 50, 0)));
}

#if ROCKS_WITH_EDITOR_DATA
// 되돌리기는 구간 함수를 거치지 않는다. 경계와 충돌이 다음 프레임에 되돌린 값을 따른다.
TEST(ProceduralMeshComponent_UndoRestoresCollision) {
    MeshBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)));
    PropertyPathBuffer path;
    auto lease = bench.types.Acquire(ObjectTypeIdOf<ProceduralMeshComponent>());
    REQUIRE(lease && ParsePropertyPath(lease.Value(), "sections", path));
    const Guid fields[] = {path.View().steps[0].fieldId};
    DetachedValue before(bench.world->Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(bench.world->Objects(), bench.world->Access(), bench.component,
                             fields[0], before));

    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 70.0f)));
    REQUIRE(bench.CreateQuad(1, Quad(200.0f, 70.0f)));
    CHECK(bench.HitsAt(250.0, 40.0, 70.0));

    DetachedValue* const boxes[] = {&before};
    const UndoTarget targets[] = {
        {bench.component, Span<const Guid>(fields), Span<DetachedValue* const>(boxes)}};
    REQUIRE(
        ApplyUndo(bench.world->Objects(), bench.world->Access(), Span<const UndoTarget>(targets)));
    REQUIRE(bench.Step(1));
    CHECK(SectionCount(bench) == 1);
    CHECK(bench.HitsAt(50.0, 40.0, 0.0));
    CHECK(bench.Misses(250.0, 40.0));
    CHECK(NearVector(BoundsOf(bench).boxExtent, Vec3d(50, 50, 0)));
    // 되돌린 뒤의 정점 갱신도 새 형상에 간다.
    REQUIRE(bench.MoveQuad(0, Quad(0.0f, 25.0f)));
    CHECK(bench.HitsAt(50.0, 40.0, 25.0));
}
#endif

} // namespace procedural_mesh_component_tests_file
