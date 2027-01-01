#include "FakeThumbnailStage.h"
#include "PreviewTestHost.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorViewport/MeshThumbnail.h>
#include <EditorViewport/ThumbnailActors.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshLoadInfo.h>

// 썸네일 무대에 놓은 Actor들의 시험이다(Docs/Design/RocksStrata 52.4절 15): 보이는 메시만 모아 모두
// 담음, 숨은 것, 메시가 없는 Actor, 로드하지 못한 메시, 부수면 무대가 빔.
namespace thumbnail_actors_tests_file {

using namespace rocks;
using editor::ThumbnailActors;
using editor_viewport_test::FakeThumbnailStage;
using editor_viewport_test::PreviewHost;

namespace {

constexpr AssetId BoxMesh{Guid{0x54484143, 1}};
// 메시의 상자는 원점 둘레의 한 변 20이다.
constexpr double BoxExtent = 10.0;
constexpr double PlaceTolerance = 1.0e-6;

struct ActorsBench {
    ActorsBench() noexcept : spawned(host.allocator) {
        auto made = host.MakeWorld("Thumbnail");
        REQUIRE(host.registered && made);
        world = Move(made.Value());
        stage.Emplace(*world);
    }

    // place에 메시를 그리는 Actor를 놓는다. isLoaded면 로드가 끝난 메시다.
    ObjectHandle AddBox(const Vec3d& place, bool isLoaded = true) noexcept {
        const auto actor = world->SpawnActor<StaticMeshActor>(
            SpawnParams::At(Transform(Quatd::Identity(), place, Vec3d::One())));
        CHECK(actor && spawned.TryPushBack(actor.Value()));
        const ObjectHandle mesh = MeshOf(actor.Value());
        CHECK(world->With<StaticMeshComponent>(
            mesh, [this, isLoaded](StaticMeshComponent& value) noexcept -> Result<void> {
                SoftObjectRef<StaticMesh> reference(host.allocator);
                auto set = reference.TryAssign(BoxMesh, {});
                set = set ? value.SetStaticMesh(reference) : Move(set);
                if (!set || !isLoaded) {
                    return set;
                }

                StaticMeshLoadInfo info(host.allocator);
                info.bounds.boxExtent = Vec3d::Splat(BoxExtent);
                info.bounds.sphereRadius = BoxExtent;
                return value.ApplyLoadedMeshInfo(BoxMesh, info);
            }));
        return actor.Value();
    }

    ObjectHandle MeshOf(ObjectHandle actor) noexcept {
        auto mesh = world->With<StaticMeshActor>(actor, [](const StaticMeshActor& value) noexcept {
            return value.StaticMeshComponentHandle();
        });
        CHECK(mesh);
        return mesh ? mesh.Value() : ObjectHandle{};
    }

    bool IsShown(ObjectHandle actor) noexcept {
        auto shown = world->With<SceneComponent>(
            MeshOf(actor), [](SceneComponent& value) noexcept { return value.IsVisible(); });
        return shown && shown.Value();
    }

    PreviewHost host;
    UniquePtr<World> world;
    Optional<FakeThumbnailStage> stage;
    Array<ObjectHandle> spawned;
};

bool IsNear(const Vec3d& a, const Vec3d& b) noexcept {
    return (a - b).Length() <= PlaceTolerance;
}

} // namespace

// 보이는 메시를 모두 담도록 맞춘다. 게임에서 숨는 것은 무대에서도 보이지 않고 크기에도 들지 않는다.
TEST(ThumbnailActors_FramesTheShownMeshes) {
    ActorsBench bench;
    const Vec3d far(100.0, 0.0, 0.0);
    bench.AddBox(Vec3d::Zero());
    bench.AddBox(far);
    const ObjectHandle hiddenPart = bench.AddBox(Vec3d(0.0, 500.0, 0.0));
    const ObjectHandle hiddenActor = bench.AddBox(Vec3d(0.0, 0.0, 500.0));
    REQUIRE(bench.world->With<SceneComponent>(
        bench.MeshOf(hiddenPart),
        [](SceneComponent& value) noexcept { value.SetHiddenInGame(true); }));
    REQUIRE(bench.world->With<Actor>(
        hiddenActor, [](Actor& value) noexcept { return value.SetActorHiddenInGame(true); }));
    {
        ThumbnailActors actors(bench.host.allocator, *bench.stage);
        REQUIRE(actors.Take(Move(bench.spawned)));
        CHECK(!bench.IsShown(hiddenPart) && !bench.IsShown(hiddenActor));

        const auto framed = actors.Frame();
        REQUIRE(framed && framed.Value());
        CHECK(bench.stage->frames == 1);
        CHECK(IsNear(bench.stage->pose.bounds.min, Vec3d::Splat(-BoxExtent)));
        CHECK(IsNear(bench.stage->pose.bounds.max, far + Vec3d::Splat(BoxExtent)));
        CHECK(bench.stage->pose.pitch == editor::MeshThumbnailPitch &&
              bench.stage->pose.yaw == editor::MeshThumbnailYaw);
        CHECK(bench.stage->Draw({}) && bench.stage->Actors() == 4);
    }

    CHECK(bench.stage->Actors() == 0 && !bench.stage->isDrawing);
}

// 그릴 것이 없으면 그림이 없는 에셋이고, 놓은 Actor는 그래도 거둔다.
TEST(ThumbnailActors_NeedShownMeshes) {
    ActorsBench bench;
    {
        const auto empty = bench.world->SpawnActor<Actor>();
        REQUIRE(empty && bench.spawned.TryPushBack(empty.Value()));
        ThumbnailActors actors(bench.host.allocator, *bench.stage);
        CHECK(actors.Take(Move(bench.spawned)).Error() == ErrorCode::Unsupported);
        CHECK(actors.Take(Array<ObjectHandle>(bench.host.allocator)).Error() ==
              ErrorCode::AlreadyExists);
    }

    CHECK(bench.stage->Actors() == 0);

    // 메시는 있지만 하나도 로드하지 못했다.
    bench.spawned = Array<ObjectHandle>(bench.host.allocator);
    bench.AddBox(Vec3d::Zero(), false);
    ThumbnailActors unloaded(bench.host.allocator, *bench.stage);
    REQUIRE(unloaded.Take(Move(bench.spawned)));
    CHECK(unloaded.Frame().Error() == ErrorCode::Unsupported);
    CHECK(bench.stage->frames == 0);
}

} // namespace thumbnail_actors_tests_file
