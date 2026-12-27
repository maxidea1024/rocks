// 절차 메시 컴포넌트를 둘로 나누는 시험이다(Docs/Design/DynamicMesh 4.5·4.8절).
#include "ProceduralMeshComponentTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/Quaternion.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Object/SoftObjectRef.h>
#include <ProceduralMesh/ProceduralMeshGeometry.h>
#include <ProceduralMesh/ProceduralMeshSlicing.h>
#include <ProceduralMesh/ProceduralShapes.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>

namespace procedural_mesh_slicing_tests_file {

using namespace procedural_mesh_component_test_support;

constexpr float BoxHalf = 50.0f;
constexpr AssetId BarkAsset{Guid{0xba4c, 1}};
constexpr AssetId RingAsset{Guid{0x4196, 2}};

// 반 크기 50인 상자 하나와 같은 볼록체를 넣는다.
bool FillWithBox(MeshBench& bench) noexcept {
    ProceduralMeshGeometry box(bench.allocator);
    if (!GenerateBoxMesh(Vec3(BoxHalf, BoxHalf, BoxHalf), box)) {
        return false;
    }

    ProceduralMeshStreams streams;
    streams.positions = box.positions.View();
    streams.normals = box.normals.View();
    const BoxPoints hull(BoxHalf);
    return bench
        .Edit([&](ProceduralMeshComponent& mesh) noexcept {
            auto made = mesh.CreateMeshSection(0, streams, box.indices.View(), true);
            return made ? mesh.AddCollisionConvexMesh(hull.View()) : Move(made);
        })
        .IsOk();
}

bool HasMaterial(MeshBench& bench, int32 slot, AssetId asset) noexcept {
    return bench.Of([&](ProceduralMeshComponent& mesh) noexcept {
        const SoftObjectRef<MaterialBase>* material = mesh.OverrideMaterial(slot);
        return material != nullptr && material->asset == asset;
    });
}

// 파괴한 컴포넌트는 정리한 뒤에 센다.
usize ComponentCount(MeshBench& bench) noexcept {
    CHECK(bench.world->Settle());
    usize count = 0;
    CHECK(bench.world->With<Actor>(
        bench.actor, [&](Actor& actor) noexcept { count = actor.Components().Size(); }));
    return count;
}

TEST(ProceduralMeshSlicing_SplitsIntoTwoComponents) {
    MeshBench bench;
    REQUIRE(bench.ready && FillWithBox(bench));
    SoftObjectRef<MaterialBase> bark(bench.allocator);
    SoftObjectRef<MaterialBase> rings(bench.allocator);
    REQUIRE(bark.TryAssign(BarkAsset, {}) && rings.TryAssign(RingAsset, {}));
    REQUIRE(bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
        auto placed = mesh.SetRelativeLocation(Vec3d(1000, 0, 200));
        return placed ? mesh.SetMaterial(0, bark) : Move(placed);
    }));
    REQUIRE(bench.Edit([](ProceduralMeshComponent& mesh) noexcept {
        return mesh.SetCollisionResponseToChannel(CollisionChannel::Camera,
                                                  CollisionResponse::Ignore);
    }));

    ProceduralMeshSliceOptions options;
    options.createOtherHalf = true;
    options.cap = ProceduralMeshCapOption::CreateNewSection;
    options.capMaterial = &rings;
    // 위에서 10 cm 아래를 자르고 아래쪽을 남긴다.
    auto sliced = SliceProceduralMesh(*bench.world, bench.component, Vec3d(0, 0, 240),
                                      Vec3d(0, 0, -3), options);
    REQUIRE(sliced && !sliced.Value().IsNull());
    CHECK(ComponentCount(bench) == 2);

    // 남는 조각의 윗면이 자른 면이다.
    CHECK(bench.Of([](ProceduralMeshComponent& mesh) noexcept { return mesh.NumSections(); }) == 2);
    CHECK(HasMaterial(bench, 0, BarkAsset) && HasMaterial(bench, 1, RingAsset));
    const ObjectHandle kept = bench.component;
    HitResult hit;
    CHECK(!bench.Trace(1010.0, 20.0, hit));
    CHECK(hit.component == sliced.Value());
    CHECK(math::Abs(hit.impactPoint.z - 250.0) <= HeightTolerance);

    // 빠진 조각을 치우면 자른 면에 맞는다.
    REQUIRE(bench.world->DestroyComponent(sliced.Value()) && bench.world->Settle());
    CHECK(bench.HitsAt(1010.0, 20.0, 240.0));
    CHECK(bench.HitsAt(1010.0, 20.0, 240.0, ComplexQuery()));
    CHECK(bench.component == kept);
}

TEST(ProceduralMeshSlicing_OtherHalfCopiesTheSetup) {
    MeshBench bench;
    REQUIRE(bench.ready && FillWithBox(bench));
    SoftObjectRef<MaterialBase> bark(bench.allocator);
    REQUIRE(bark.TryAssign(BarkAsset, {}));
    REQUIRE(bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
        mesh.SetUseComplexAsSimpleCollision(false);
        return mesh.SetMaterial(0, bark);
    }));
    REQUIRE(bench.Edit([](ProceduralMeshComponent& mesh) noexcept {
        return mesh.SetCollisionResponseToChannel(CollisionChannel::Camera,
                                                  CollisionResponse::Ignore);
    }));
    ProceduralMeshSliceOptions options;
    options.createOtherHalf = true;
    options.cap = ProceduralMeshCapOption::UseLastSection;
    auto sliced =
        SliceProceduralMesh(*bench.world, bench.component, Vec3d(), Vec3d(1, 0, 0), options);
    REQUIRE(sliced && !sliced.Value().IsNull());

    bench.component = sliced.Value();
    CHECK(HasMaterial(bench, 0, BarkAsset));
    CHECK(bench.Of([](ProceduralMeshComponent& mesh) noexcept {
        auto collision = mesh.ResolveOwnCollision();
        return collision.IsOk() && !mesh.UsesComplexAsSimpleCollision() &&
               mesh.CollisionConvexMeshes().Size() == 1 && mesh.NumSections() == 1 &&
               collision.Value().responses.Get(CollisionChannel::Camera) ==
                   CollisionResponse::Ignore &&
               collision.Value().responses.Get(CollisionChannel::Visibility) ==
                   CollisionResponse::Block &&
               collision.Value().collisionEnabled == CollisionEnabled::QueryAndPhysics;
    }));
    // 볼록체도 반만 남았다(단순 질의는 볼록체를 본다).
    CHECK(bench.HitsAt(-25.0, 10.0, 50.0));
    CHECK(bench.Misses(25.0, 10.0));
}

// 회전하고 축마다 다르게 늘린 컴포넌트도 월드 평면에서 잘린다.
TEST(ProceduralMeshSlicing_UsesTheWorldPlane) {
    for (const bool mirrored : {false, true}) {
        MeshBench bench;
        REQUIRE(bench.ready && FillWithBox(bench));
        const Vec3d scale(mirrored ? -3.0 : 3.0, 1.0, 0.5);
        auto turn = Quatd::FromUnitAxisAngle(Vec3d(0, 0, 1), math::DegreesToRadians(45.0));
        REQUIRE(bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
            return mesh.SetRelativeTransform(Transform(turn, Vec3d(0, 0, 100), scale));
        }));
        ProceduralMeshSliceOptions options;
        options.cap = ProceduralMeshCapOption::CreateNewSection;
        // 월드 x = 20에서 잘라 큰 쪽을 남긴다.
        auto sliced = SliceProceduralMesh(*bench.world, bench.component, Vec3d(20, 0, 0),
                                          Vec3d(1, 0, 0), options);
        REQUIRE(sliced && sliced.Value().IsNull());
        CHECK(bench.Misses(18.0, 20.0));
        CHECK(bench.HitsAt(22.0, 20.0, 125.0));
        CHECK(bench.HitsAt(60.0, 55.0, 125.0));
    }
}

TEST(ProceduralMeshSlicing_RefusesBadPlanes) {
    MeshBench bench;
    REQUIRE(bench.ready && FillWithBox(bench));
    World& world = *bench.world;
    CHECK(SliceProceduralMesh(world, bench.component, Vec3d(), Vec3d()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!SliceProceduralMesh(world, bench.actor, Vec3d(), Vec3d(0, 0, 1)));

    // 비껴간 평면은 아무것도 바꾸지 않는다.
    ProceduralMeshSliceOptions options;
    options.createOtherHalf = true;
    auto missed =
        SliceProceduralMesh(world, bench.component, Vec3d(0, 0, -80), Vec3d(0, 0, 1), options);
    CHECK(missed && missed.Value().IsNull());
    CHECK(ComponentCount(bench) == 1);
    CHECK(bench.HitsAt(10.0, 20.0, 50.0));

    // 통째로 빠지면 원본은 빈 구간만 남는다.
    auto removed =
        SliceProceduralMesh(world, bench.component, Vec3d(0, 0, 80), Vec3d(0, 0, 1), options);
    REQUIRE(removed && !removed.Value().IsNull());
    CHECK(bench.Of([](ProceduralMeshComponent& mesh) noexcept {
        return mesh.NumSections() == 1 && mesh.MeshSection(0)->indices.IsEmpty() &&
               mesh.CollisionConvexMeshes().IsEmpty() && mesh.BodyHandle().IsNull();
    }));
    bench.component = removed.Value();
    CHECK(bench.HitsAt(10.0, 20.0, 50.0));
}

// 닫히지 않은 메시는 잘리지만 메우지 못한 자리를 알린다.
TEST(ProceduralMeshSlicing_WarnsAboutOpenMeshes) {
    LogCounts logs;
    MeshBench bench;
    REQUIRE(logs.ready && bench.ready);
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)));
    const uint32 before = logs.Warnings();
    ProceduralMeshSliceOptions options;
    options.cap = ProceduralMeshCapOption::CreateNewSection;
    REQUIRE(SliceProceduralMesh(*bench.world, bench.component, Vec3d(50, 0, 0), Vec3d(1, 0, 0),
                                options));
    CHECK(logs.Warnings() == before + 1);
    CHECK(bench.Of([](ProceduralMeshComponent& mesh) noexcept { return mesh.NumSections(); }) == 1);
    CHECK(bench.HitsAt(75.0, 40.0, 0.0));
    CHECK(bench.Misses(25.0, 40.0));
}

// 새 컴포넌트의 겹침 이벤트를 받은 코드가 원본을 바꾸면 그 값을 덮어쓰지 않고 자르기를 물린다.
TEST(ProceduralMeshSlicing_KeepsEditsMadeByOverlapHandlers) {
    MeshBench bench;
    REQUIRE(bench.ready && FillWithBox(bench));
    auto triggerActor = bench.world->SpawnActor<Actor>();
    REQUIRE(triggerActor);
    auto trigger = bench.world->AddComponent<BoxComponent>(triggerActor.Value());
    REQUIRE(trigger);
    uint32 edits = 0;
    REQUIRE(bench.world->With<BoxComponent>(
        trigger.Value(), [&](BoxComponent& box) noexcept -> Result<void> {
            if (auto sized = box.SetBoxExtent(Vec3d(500, 500, 500)); !sized) {
                return sized;
            }
            if (auto set = box.SetCollisionResponseToAllChannels(CollisionResponse::Overlap);
                !set) {
                return set;
            }
            auto bound = box.componentOverlapBegan.TryAddLambda(
                [&](WeakObjectRef<PrimitiveComponent>, WeakObjectRef<Actor>,
                    WeakObjectRef<PrimitiveComponent> other, bool, const HitResult&) noexcept {
                    if (other.Handle() != bench.component && edits == 0) {
                        ++edits;
                        CHECK(bench.CreateQuad(4, Quad(300.0f, 10.0f)));
                    }
                });
            return bound ? Result<void>::Success() : Result<void>::Failure(bound.Error());
        }));
    // 새 조각의 겹침은 단순 형상으로 찾는다.
    REQUIRE(bench.Edit([](ProceduralMeshComponent& mesh) noexcept {
        mesh.SetUseComplexAsSimpleCollision(false);
        return Result<void>::Success();
    }));
    // 겹침은 Actor가 시작한 뒤에 센다.
    REQUIRE(bench.Step(1) && edits == 0);

    ProceduralMeshSliceOptions options;
    options.createOtherHalf = true;
    options.cap = ProceduralMeshCapOption::CreateNewSection;
    CHECK(SliceProceduralMesh(*bench.world, bench.component, Vec3d(), Vec3d(0, 0, 1), options)
              .Error() == ErrorCode::Busy);
    CHECK(edits == 1);
    CHECK(ComponentCount(bench) == 1);
    CHECK(bench.Of([](ProceduralMeshComponent& mesh) noexcept { return mesh.NumSections(); }) == 5);
    CHECK(bench.HitsAt(350.0, 40.0, 10.0, ComplexQuery()));
    CHECK(bench.HitsAt(10.0, 20.0, 50.0));

    // 다시 자르면 바꾼 것까지 함께 잘린다.
    auto sliced =
        SliceProceduralMesh(*bench.world, bench.component, Vec3d(), Vec3d(0, 0, 1), options);
    CHECK(sliced && !sliced.Value().IsNull());
}

// 자른 면이 머티리얼을 넣을 수 없는 번호에 놓이면 거부하고 아무것도 바꾸지 않는다. 머티리얼이
// 없으면 자른다.
TEST(ProceduralMeshSlicing_CapMaterialNeedsALoadableSlot) {
    MeshBench bench;
    REQUIRE(bench.ready && FillWithBox(bench));
    constexpr auto lastLoadable = static_cast<int32>(ComponentMaterialSlotCount) - 1;
    REQUIRE(bench.CreateQuad(lastLoadable, Quad(300.0f, 10.0f)));
    SoftObjectRef<MaterialBase> rings(bench.allocator);
    REQUIRE(rings.TryAssign(RingAsset, {}));
    ProceduralMeshSliceOptions options;
    options.createOtherHalf = true;
    options.cap = ProceduralMeshCapOption::CreateNewSection;
    options.capMaterial = &rings;
    const auto slice = [&]() noexcept {
        return SliceProceduralMesh(*bench.world, bench.component, Vec3d(), Vec3d(0, 0, 1), options);
    };
    CHECK(slice().Error() == ErrorCode::CapacityExceeded);
    CHECK(ComponentCount(bench) == 1);
    CHECK(bench.Of([](ProceduralMeshComponent& mesh) noexcept { return mesh.NumSections(); }) ==
          ComponentMaterialSlotCount);
    CHECK(bench.HitsAt(10.0, 20.0, 50.0));
    options.capMaterial = nullptr;
    CHECK(slice());
    CHECK(ComponentCount(bench) == 2);
}

} // namespace procedural_mesh_slicing_tests_file
