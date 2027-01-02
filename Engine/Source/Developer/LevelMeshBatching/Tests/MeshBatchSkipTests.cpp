#include "MeshBatchTestScene.h"

#include <Core/Math/Rotator.h>
#include <LevelMeshBatchingTestFixtures/DerivedMeshComponent.generated.h>
#include <LevelMeshBatchingTestFixtures/LevelMeshBatchingTestFixtures.module.generated.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <World/ChildActorComponent.generated.h>
#include <World/ChildActorComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>

// 묶지 못하는 컴포넌트와 묶으면서 잃는 것의 보고 시험이다(Docs/Design/Prefab/
// 35-Pf9cMeshBatch.ko.md 16.43.2절 MB8·MB10·MB11): 이유마다 하나씩 두고, 그것들이 남아도 나머지는
// 묶이는지 본다.
namespace rocks::mesh_batch_test::mesh_batch_skip_file {

namespace {

using mesh_batch_fixture::DerivedMeshComponent;

constexpr uint64 AuthorSalt = 70;
constexpr double SkipSpacing = 300.0;

Transform Slot(int32 index) noexcept {
    return At(0.0, SkipSpacing * double(index), 0.0);
}

struct SkipScene : MeshBatchScene {
    explicit SkipScene(const char* name) noexcept : MeshBatchScene(name) {
        ready =
            ready &&
            generated::LevelMeshBatchingTestFixtures::RegisterModuleTypes(scene.env.modules).IsOk();
    }

    // 이유가 reason인 항목 수다.
    usize Skipped(MeshBatchSkipReason reason) const noexcept {
        usize count = 0;
        for (const SkippedMeshComponent& skipped : report.skipped) {
            count += skipped.reason == reason ? 1 : 0;
        }

        return count;
    }
};

} // namespace

// 자식 Actor는 레벨을 열 때마다 컴포넌트가 다시 만든다. 묶으면 같은 메시가 둘이 되므로 모으지
// 않는다.
TEST(MeshBatchSkip_ChildActorsAreNotSources) {
    SkipScene scene("mesh-batch-child");
    REQUIRE(scene.ready);
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, Slot(0));
        auto mount = author.GetWorld().AddComponent<ChildActorComponent>(author.Host(Slot(1)));
        REQUIRE(mount);
        CHECK(author.Edit<ChildActorComponent>(
            mount.Value(), [](ChildActorComponent& value) noexcept {
                return value.SetChildActorClass(ClassRef<Actor>(ObjectTypeIdOf<StaticMeshActor>()));
            }));
        CHECK(!author.GetWorld().ChildActorOf(mount.Value()).IsNull());
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    CHECK(scene.report.sourceComponents == 1);
    CHECK(scene.report.skipped.IsEmpty());
    CHECK(scene.report.instances == 1);
}

TEST(MeshBatchSkip_EachReasonIsReported) {
    SkipScene scene("mesh-batch-skip");
    REQUIRE(scene.ready);
    int32 slot = 1;
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        World& world = author.GetWorld();
        author.Mesh(ChairMesh, Slot(0));

        author.AttachMesh<DerivedMeshComponent>(author.Host(Slot(slot++)), ChairMesh, Transform{});
        // 메시가 빈 Actor다. 이름은 "<표시 이름>.<컴포넌트 이름>"이다.
        const ObjectHandle blank = author.Spawn<StaticMeshActor>(Slot(slot++));
        CHECK(author.Edit<Actor>(
            blank, [](Actor& value) noexcept { return value.SetLabel("Blank chair"); }));

        // 축마다 다른 scale 아래에서 돌린 메시는 shear가 된다.
        Transform stretched = Slot(slot++);
        stretched.scale = Vec3d(3.0, 1.0, 1.0);
        Transform turned;
        turned.rotation = Rotator<double>(0.0, 45.0, 0.0).ToQuaternion();
        author.AttachMesh<StaticMeshComponent>(author.Host(stretched), ChairMesh, turned);

        const ObjectHandle falling = author.Mesh(ChairMesh, Slot(slot++));
        CHECK(author.Edit<StaticMeshComponent>(
            falling, [](StaticMeshComponent& value) noexcept { value.SetSimulatePhysics(true); }));

        // 0 scale로는 놓을 수 없어 놓은 뒤에 바꾼다.
        Transform flat = Slot(slot++);
        const ObjectHandle flattened = author.Mesh(ChairMesh, flat);
        flat.scale = Vec3d(1.0, 0.0, 1.0);
        CHECK(author.Edit<SceneComponent>(flattened, [&](SceneComponent& value) noexcept {
            return value.SetRelativeTransform(flat);
        }));

        const ObjectHandle disabled = author.Mesh(ChairMesh, Slot(slot++));
        CHECK(author.Edit<Actor>(author.OwnerOf(disabled),
                                 [](Actor& value) noexcept { return value.SetEnabled(false); }));
        const ObjectHandle mortal = author.Mesh(ChairMesh, Slot(slot++));
        CHECK(author.Edit<Actor>(author.OwnerOf(mortal),
                                 [](Actor& value) noexcept { return value.SetLifeSpan(3.0); }));
        const ObjectHandle stateful = author.Mesh(ChairMesh, Slot(slot++));
        CHECK(author.Edit<Actor>(author.OwnerOf(stateful),
                                 [](Actor& value) noexcept { value.SetSavesWithWorld(true); }));

        // 같은 Actor의 다른 컴포넌트에 묶은 이벤트다.
        const ObjectHandle host = author.Host(Slot(slot++));
        const ObjectHandle listener =
            author.AttachMesh<DerivedMeshComponent>(host, ChairMesh, Transform{});
        const ObjectHandle publisher =
            author.AttachMesh<StaticMeshComponent>(host, ChairMesh, Transform{});
        auto handler = scene.scene.env.types.FindFunctionByName(
            GeneratedType<DerivedMeshComponent>::Id(), "OnNeighborWake");
        REQUIRE(handler);
        CHECK(author.Edit<StaticMeshComponent>(publisher, [&](StaticMeshComponent& value) noexcept {
            CHECK(value.componentWake.TryBind(world.Objects(), world.Access(), listener,
                                              handler.Value().Schema().id));
        }));
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    // 파생 컴포넌트 둘(하나는 이벤트 대상)과 나머지 여덟이다.
    CHECK(scene.report.sourceComponents == 11);
    CHECK(scene.report.batches == 1 && scene.report.instances == 1);
    CHECK(scene.report.skipped.Size() == 10);
    CHECK(scene.Skipped(MeshBatchSkipReason::DerivedClass) == 2);
    CHECK(scene.Skipped(MeshBatchSkipReason::NoMesh) == 1);
    CHECK(scene.Skipped(MeshBatchSkipReason::Sheared) == 1);
    CHECK(scene.Skipped(MeshBatchSkipReason::SimulatesPhysics) == 1);
    CHECK(scene.Skipped(MeshBatchSkipReason::ObjectReference) == 1);
    CHECK(scene.Skipped(MeshBatchSkipReason::InvalidTransform) == 1);
    CHECK(scene.Skipped(MeshBatchSkipReason::OwnerState) == 3);
    for (const SkippedMeshComponent& skipped : scene.report.skipped) {
        CHECK(skipped.actor != Guid{});
        CHECK(skipped.reason != MeshBatchSkipReason::NoMesh ||
              skipped.name.View().StartsWith("Blank chair."));
        CHECK(skipped.reason != MeshBatchSkipReason::SimulatesPhysics ||
              skipped.name.View().StartsWith("StaticMeshActor."));
    }

    OpenedBatch opened(scene.scene, BatchPrefabId);
    REQUIRE(opened.ready && opened.components.Size() == 1);
    CHECK(opened.HasInstance(ChairMesh, Slot(0)));
}

TEST(MeshBatchSkip_LossesAreReported) {
    SkipScene scene("mesh-batch-loss");
    REQUIRE(scene.ready);
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, Slot(0));
        // 클래스가 하는 일이 있는 Actor다.
        author.AttachMesh<StaticMeshComponent>(author.Spawn<SubobjectActor>(Slot(1)), ChairMesh,
                                               Transform{});
        auto tag = scene.scene.env.names.TryIntern("Prop");
        REQUIRE(tag);
        const ObjectHandle tagged = author.Mesh(ChairMesh, Slot(2));
        CHECK(author.Edit<Actor>(author.OwnerOf(tagged),
                                 [&](Actor& value) noexcept { return value.AddTag(tag.Value()); }));
        const ObjectHandle persistent = author.Mesh(ChairMesh, Slot(3));
        CHECK(author.Edit<Actor>(author.OwnerOf(persistent),
                                 [&](Actor& value) noexcept -> Result<void> {
                                     if (auto spatial = value.SetSpatiallyLoaded(false); !spatial) {
                                         return spatial;
                                     }

                                     return value.AddTag(tag.Value());
                                 }));
        const ObjectHandle excluded = author.Mesh(ChairMesh, Slot(7));
        CHECK(author.Edit<Actor>(author.OwnerOf(excluded), [](Actor& value) noexcept {
            return value.SetIncludeInHlod(false);
        }));
        const ObjectHandle layered = author.Mesh(ChairMesh, Slot(8));
        CHECK(
            author.Edit<Actor>(author.OwnerOf(layered), [&](Actor& value) noexcept -> Result<void> {
                SoftObjectRef<Object> layer(scene.scene.env.allocator);
                if (auto set = layer.TryAssign(AssetId{Guid{0x4c41, 1}}, ""); !set) {
                    return set;
                }

                return value.SetHlodLayer(layer);
            }));
        // 메시를 하나도 묶지 못하면 잃는 것도 없다.
        const ObjectHandle blank = author.Spawn<StaticMeshActor>(Slot(4));
        CHECK(author.Edit<Actor>(blank,
                                 [&](Actor& value) noexcept { return value.AddTag(tag.Value()); }));
        // 인스턴스가 없는 컴포넌트도 마찬가지다.
        const ObjectHandle hollow = author.Instanced(ChairMesh, Slot(6), Span<const Transform>());
        CHECK(author.Edit<Actor>(author.OwnerOf(hollow),
                                 [&](Actor& value) noexcept { return value.AddTag(tag.Value()); }));
        // 편집기 전용 Actor는 세지 않는다.
        author.AttachMesh<StaticMeshComponent>(author.Spawn<EditorMarkerActor>(Slot(5)), ChairMesh,
                                               Transform{});
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    CHECK(scene.report.sourceComponents == 8);
    // AddComponent로 붙인 메시는 StaticMeshActor의 것과 기본값(충돌 등)이 달라 따로 묶인다.
    CHECK(scene.report.batches == 2 && scene.report.instances == 6);
    CHECK(scene.report.skipped.Size() == 1);
    REQUIRE(scene.report.reduced.Size() == 5);
    usize behaviors = 0;
    usize tags = 0;
    usize streaming = 0;
    usize hlod = 0;
    for (const ReducedMeshActor& reduced : scene.report.reduced) {
        CHECK(reduced.actor != Guid{} && !reduced.name.IsEmpty());
        behaviors += reduced.losses == MeshBatchActorLoss::ClassBehavior ? 1 : 0;
        tags += reduced.losses == MeshBatchActorLoss::Tags ? 1 : 0;
        streaming +=
            reduced.losses == (MeshBatchActorLoss::Tags | MeshBatchActorLoss::Streaming) ? 1 : 0;
        hlod += reduced.losses == MeshBatchActorLoss::Hlod ? 1 : 0;
    }

    CHECK(behaviors == 1 && tags == 1 && streaming == 1 && hlod == 2);
}

// 유한하지 않은 custom data가 다른 메시까지 막지 않는다.
TEST(MeshBatchSkip_BadCustomDataIsReported) {
    SkipScene scene("mesh-batch-custom");
    REQUIRE(scene.ready);
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, Slot(0));
        const Transform one[] = {Transform{}};
        const ObjectHandle broken = author.Instanced(ChairMesh, Slot(1), one);
        // 공개 함수는 막으므로 저장된 자료가 이미 그런 경우를 리플렉션으로 만든다.
        World& world = author.GetWorld();
        auto lease =
            scene.scene.env.types.Acquire(GeneratedType<InstancedStaticMeshComponent>::Id());
        PropertyPathBuffer path;
        REQUIRE(lease && ParsePropertyPath(lease.Value(), "perInstanceSmCustomData[0]", path));
        CHECK(author.Edit<InstancedStaticMeshComponent>(
            broken, [&](InstancedStaticMeshComponent& value) noexcept -> Result<void> {
                if (auto sized = value.SetNumCustomDataFloats(1); !sized) {
                    return sized;
                }

                const PathTarget target = PathTarget::Raw(value, lease.Value());
                FieldValue number(scene.scene.env.allocator);
                if (auto read =
                        PathRead(world.Objects(), world.Access(), target, path.View(), number);
                    !read) {
                    return read;
                }

                number.float32 = platform::PlatformMath::QuietNaN<float>();
                return PathWrite(world.Objects(), world.Access(), target, path.View(), number);
            }));
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    CHECK(scene.report.batches == 1 && scene.report.instances == 1);
    CHECK(scene.report.skipped.Size() == 1);
    CHECK(scene.Skipped(MeshBatchSkipReason::InvalidCustomData) == 1);
}

} // namespace rocks::mesh_batch_test::mesh_batch_skip_file
