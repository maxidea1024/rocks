#include <LevelMeshBatching/Tests/MeshBatchTestScene.h>

#include <AssetDatabase/AssetIndex.h>
#include <Base/InitializerList.h>
#include <Core/Math/Rotator.h>
#include <Hlod/HlodActor.generated.h>
#include <Hlod/HlodActor.h>
#include <Hlod/HlodInstancedStaticMeshComponent.generated.h>
#include <Hlod/HlodInstancedStaticMeshComponent.h>
#include <Hlod/HlodModule.h>
#include <HlodBuild/HashHlodActor.h>
#include <HlodBuild/HlodAssetHashes.h>
#include <HlodBuild/MakeHlodActor.h>
#include <LevelMeshBatching/MeshBatchRecord.h>
#include <Object/ObjectRegistry.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>

// 굽기의 결과로 HlodActor를 만드는 시험이다(Docs/Design/Hlod 3.6절).
namespace rocks::mesh_batch_test::make_hlod_actor_file {

namespace {

constexpr uint64 AuthorSalt = 97;
constexpr uint64 PaintMaterial = 5831;
constexpr Guid Entity{97, 1};
constexpr double MatrixTolerance = 1.0e-9;

struct ActorScene : MeshBatchScene {
    explicit ActorScene(const char* name) noexcept
        : MeshBatchScene(name), author(scene, LevelId, LevelPath, AuthorSalt),
          outputs(scene.env.allocator) {
        ready = ready && author.ready && RegisterHlodTypes(scene.env.modules).IsOk();
    }

    // 의자 하나를 그리는 결과를 더한다.
    HlodOutputComponent& Add(HlodOutputShape shape, TypeId type = {}) noexcept {
        HlodOutputComponent output(scene.env.allocator);
        output.shape = shape;
        output.type = type;
        output.mesh = FixedId(ChairMesh);
        CHECK(outputs.TryPushBack(Move(output)));
        return outputs[outputs.Size() - 1];
    }

    Result<ObjectHandle> Make(bool castShadow = true) noexcept {
        HlodActorRequest request;
        request.level = author.side.level;
        request.entity = Entity;
        request.stage = 2;
        request.castShadow = castShadow;
        request.components = outputs.View();
        return MakeHlodActor(scene.env.allocator, author.GetWorld(), request);
    }

    // source의 그리는 설정이다. spline이면 스플라인의 것이다.
    bool Record(ObjectHandle source, TypeId target, Array<uint8>& out) noexcept {
        mesh_batch::ComponentRecorder recorder(scene.env.allocator);
        mesh_batch::ComponentRecordOptions options;
        options.target = target;
        mesh_batch::ComponentRecord record(scene.env.allocator);
        if (!recorder.Open(author.GetWorld(), options) || !recorder.Encode(source, {}, record) ||
            record.skipped) {
            return false;
        }

        out = Move(record.bytes);
        return true;
    }

    // name인 Component다.
    ObjectHandle Find(ObjectHandle actor, StringView name) noexcept {
        World& world = author.GetWorld();
        auto found = world.Objects().FindChild(world.Access(), actor, name);
        return found ? found.Value() : ObjectHandle{};
    }

    bool IsExactly(ObjectHandle component, TypeId type) noexcept {
        World& world = author.GetWorld();
        auto lease = world.Objects().AcquireType(world.Access(), component);
        return lease && lease.Value().Schema().id == type;
    }

    LevelAuthor author;
    Array<HlodOutputComponent> outputs;
};

bool IsNear(const Mat4d& left, const Mat4d& right) noexcept {
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            if (math::Abs(left.At(row, column) - right.At(row, column)) > MatrixTolerance) {
                return false;
            }
        }
    }

    return true;
}

Transform Turned(const Vec3d& scale, const Rotator<double>& rotation) noexcept {
    Transform made;
    made.scale = scale;
    made.rotation = rotation.ToQuaternion();
    return made;
}

// 파일 없이 내용 해시만 있는 에셋을 색인에 둔다.
bool PutAsset(MeshBatchScene& scene, uint64 id, uint8 content) noexcept {
    AssetIndex& index = scene.scene.project.index;
    index.RemoveUnsavedDerivedAsset(FixedId(id));
    AssetIndexEntry entry(index.GetAllocator());
    entry.id = FixedId(id);
    entry.derived = true;
    entry.hasContentHash = true;
    entry.contentHash.bytes[0] = content;
    return index.InsertDerivedAsset(Move(entry), DerivedAssetRecipe(index.GetAllocator())).IsOk();
}

} // namespace

TEST(MakeHlodActor_MakesHiddenActorWithInstances) {
    ActorScene scene("hlod-actor-instances");
    REQUIRE(scene.ready);
    HlodOutputComponent& output = scene.Add(HlodOutputShape::Instances);
    output.customFloats = 1;
    output.randomSeed = 77;
    output.forcedLodModel = 3;
    output.disallowPolyte = true;
    output.batching = HlodBatching::Instances;
    REQUIRE(output.materials.TryPushBack(AssetId{}));
    REQUIRE(output.materials.TryPushBack(FixedId(PaintMaterial)));
    for (const double x : {10.0, 20.0}) {
        REQUIRE(output.instances.TryPushBack(At(x, 0.0, 0.0).ToMatrix()));
        REQUIRE(output.customData.TryPushBack(static_cast<float>(x)));
    }

    auto actor = scene.Make();
    REQUIRE(actor);
    World& world = scene.author.GetWorld();
    CHECK(world.GetEntityId(actor.Value()) == Entity);
    CHECK(world.With<HlodActor>(actor.Value(), [](HlodActor& value) noexcept {
        CHECK((value.stage == 2 && value.IsHidden()));
    }));

    const ObjectHandle mesh = scene.Find(actor.Value(), "Mesh_0");
    REQUIRE(scene.IsExactly(mesh, GeneratedType<HlodInstancedStaticMeshComponent>::Id()));
    CHECK(world.With<InstancedStaticMeshComponent>(
        mesh, [&](InstancedStaticMeshComponent& value) noexcept {
            CHECK(value.Parent() == RootOf(world, actor.Value()));
            CHECK(value.GetStaticMesh().asset == FixedId(ChairMesh));
            REQUIRE(value.PerInstanceSmData().Size() == 2);
            CHECK(value.PerInstanceSmData()[1].transform.translation.x == 20.0);
            auto custom = value.CustomDataValue(1, 0);
            CHECK((custom && custom.Value() == 20.0f));
            CHECK((value.InstancingRandomSeed() == 77 && value.ForcedLodModel() == 3));
            CHECK((value.DisallowsNanite() && value.CastsShadow()));
            CHECK(value.HlodBatching() == HlodBatching::Instances);
            // 빈 머티리얼은 메시의 것을 쓴다.
            REQUIRE(value.NumOverrideMaterials() == 2);
            CHECK(value.OverrideMaterial(0)->IsNull());
            CHECK(value.OverrideMaterial(1)->asset == FixedId(PaintMaterial));
            CHECK(value.CollisionProfileName() == "NoCollision");
            CHECK(!value.CanEverAffectNavigation());
        }));
    CHECK(scene.author.Save());
}

// 인스턴스의 거리로 적은 것을 정적 메시의 거리로 되돌리고 나머지 설정은 그대로 옮긴다.
TEST(MakeHlodActor_StaticMeshTakesSourceSettings) {
    ActorScene scene("hlod-actor-settings");
    REQUIRE(scene.ready);
    const ObjectHandle source = scene.author.Mesh(ChairMesh, At(5.0, 0.0, 0.0));
    CHECK(scene.author.Edit<StaticMeshComponent>(
        source, [](StaticMeshComponent& value) noexcept -> Result<void> {
            value.SetRenderCustomDepth(true);
            if (auto set = value.SetMinDrawDistance(100.0f); !set) {
                return set;
            }

            return value.SetDesiredMaxDrawDistance(5000.0f);
        }));
    HlodOutputComponent& output = scene.Add(HlodOutputShape::StaticMesh);
    REQUIRE(scene.Record(source, {}, output.settings));
    REQUIRE(output.instances.TryPushBack(At(5.0, 0.0, 0.0).ToMatrix()));

    auto actor = scene.Make(false);
    REQUIRE(actor);
    World& world = scene.author.GetWorld();
    const ObjectHandle mesh = scene.Find(actor.Value(), "Mesh_0");
    REQUIRE(scene.IsExactly(mesh, GeneratedType<StaticMeshComponent>::Id()));
    CHECK(world.With<StaticMeshComponent>(mesh, [](StaticMeshComponent& value) noexcept {
        CHECK((value.RendersCustomDepth() && !value.CastsShadow()));
        CHECK(value.MinDrawDistance() == 100.0f);
        CHECK(value.DesiredMaxDrawDistance() == 5000.0f);
        CHECK(value.RelativeTransform().translation.x == 5.0);
    }));
}

// 기울어진 것, 뒤집힌 것, 납작한 것도 같은 행렬로 그린다.
TEST(MakeHlodActor_KeepsShear) {
    ActorScene scene("hlod-actor-shear");
    REQUIRE(scene.ready);
    const Mat4d child = Turned(Vec3d(1.0, 2.0, 0.5), Rotator<double>(20.0, 35.0, 10.0)).ToMatrix();
    const Transform stretches[] = {Turned(Vec3d(3.0, 1.0, 1.0), Rotator<double>(0.0, 50.0, 0.0)),
                                   Turned(Vec3d(-3.0, 1.0, 2.0), Rotator<double>(15.0, 50.0, 0.0)),
                                   Turned(Vec3d(3.0, 1.0, 0.0), Rotator<double>(0.0, 50.0, 30.0))};
    for (Transform stretch : stretches) {
        stretch.translation = Vec3d(100.0, -50.0, 25.0);
        HlodOutputComponent& output =
            scene.Add(HlodOutputShape::Copy, GeneratedType<StaticMeshComponent>::Id());
        REQUIRE(output.instances.TryPushBack(child * stretch.ToMatrix()));
    }

    auto actor = scene.Make();
    REQUIRE(actor);
    World& world = scene.author.GetWorld();
    const StringView names[] = {"Mesh_0", "Mesh_1", "Mesh_2"};
    for (usize index = 0; index < scene.outputs.Size(); ++index) {
        const ObjectHandle mesh = scene.Find(actor.Value(), names[index]);
        CHECK(world.With<StaticMeshComponent>(mesh, [&](StaticMeshComponent& value) noexcept {
            CHECK(IsNear(value.WorldMatrix(), scene.outputs[index].instances[0]));
        }));
    }

    CHECK(!scene.Find(actor.Value(), "Frame_2").IsNull());
}

TEST(MakeHlodActor_CopiesKeepWhatTheyNeed) {
    ActorScene scene("hlod-actor-copies");
    REQUIRE(scene.ready);
    const ObjectHandle host = scene.author.Host(At(0.0, 0.0, 0.0));
    const ObjectHandle source =
        scene.author.AttachMesh<SplineMeshComponent>(host, ChairMesh, Transform{});
    CHECK(scene.author.Edit<SplineMeshComponent>(source, [](SplineMeshComponent& value) noexcept {
        return value.SetEndPosition(Vec3d(300.0, 40.0, 0.0));
    }));
    HlodOutputComponent& bent =
        scene.Add(HlodOutputShape::Copy, GeneratedType<SplineMeshComponent>::Id());
    REQUIRE(scene.Record(source, GeneratedType<SplineMeshComponent>::Id(), bent.settings));
    REQUIRE(bent.instances.TryPushBack(Mat4d::Identity()));

    // 인스턴스별 값이 있으면 인스턴스 하나로 남는다.
    HlodOutputComponent& single =
        scene.Add(HlodOutputShape::Copy, GeneratedType<InstancedStaticMeshComponent>::Id());
    single.customFloats = 1;
    REQUIRE(single.customData.TryPushBack(4.0f));
    REQUIRE(single.instances.TryPushBack(At(70.0, 0.0, 0.0).ToMatrix()));

    auto actor = scene.Make();
    REQUIRE(actor);
    World& world = scene.author.GetWorld();
    const ObjectHandle spline = scene.Find(actor.Value(), "Mesh_0");
    REQUIRE(scene.IsExactly(spline, GeneratedType<SplineMeshComponent>::Id()));
    CHECK(world.With<SplineMeshComponent>(spline, [](SplineMeshComponent& value) noexcept {
        CHECK(value.GetSpline().endPos.x == 300.0);
    }));
    const ObjectHandle instanced = scene.Find(actor.Value(), "Mesh_1");
    REQUIRE(scene.IsExactly(instanced, GeneratedType<HlodInstancedStaticMeshComponent>::Id()));
    CHECK(world.With<InstancedStaticMeshComponent>(
        instanced, [](InstancedStaticMeshComponent& value) noexcept {
            CHECK(value.RelativeTransform().translation.x == 70.0);
            CHECK(value.PerInstanceSmData().Size() == 1);
            auto custom = value.CustomDataValue(0, 0);
            CHECK((custom && custom.Value() == 4.0f));
        }));
}

TEST(MakeHlodActor_FailureLeavesNoActor) {
    ActorScene scene("hlod-actor-failure");
    REQUIRE(scene.ready);
    HlodOutputComponent& output = scene.Add(HlodOutputShape::StaticMesh);
    REQUIRE(output.instances.TryPushBack(Mat4d::Identity()));
    // 다른 클래스의 설정이다.
    REQUIRE(output.settings.TryPushBack(1));
    CHECK(!scene.Make());
    World& world = scene.author.GetWorld();
    CHECK(world.Settle());
    output.settings.Clear();
    // 이름과 entity를 다시 쓸 수 있다.
    CHECK(scene.Make());
    auto twice = scene.Make();
    CHECK((!twice && twice.Error() == ErrorCode::AlreadyExists));
}

// 내용 해시는 그리는 것과 쓰는 에셋의 내용만 보고, 저장했다 열어도 같다.
TEST(MakeHlodActor_ContentHash) {
    MeshBatchScene scene("hlod-actor-content");
    REQUIRE((scene.ready && RegisterHlodTypes(scene.scene.env.modules).IsOk()));
    Allocator& allocator = scene.scene.env.allocator;
    Array<HlodOutputComponent> outputs(allocator);
    HlodOutputComponent output(allocator);
    output.mesh = FixedId(ChairMesh);
    output.randomSeed = 5;
    REQUIRE(output.materials.TryPushBack(FixedId(PaintMaterial)));
    REQUIRE(output.instances.TryPushBack(At(10.0, 0.0, 0.0).ToMatrix()));
    REQUIRE(outputs.TryPushBack(Move(output)));

    const auto hash = [&](World& world, ObjectHandle actor) noexcept {
        // 에셋의 해시를 간직하므로 번마다 새로 만든다.
        HlodAssetHashes hashes(allocator, scene.scene.set->Files(), scene.scene.project.index);
        return HashHlodActor(allocator, world, actor, hashes);
    };
    const auto make = [&](LevelAuthor& author, uint64 entity) noexcept {
        HlodActorRequest request;
        request.level = author.side.level;
        request.entity = Guid{97, entity};
        request.components = outputs.View();
        auto actor = MakeHlodActor(allocator, author.GetWorld(), request);
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    };

    ContentHash first;
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        World& world = author.GetWorld();
        const ObjectHandle actor = make(author, 1);
        auto missing = hash(world, actor);
        CHECK((!missing && missing.Error() == ErrorCode::NotFound));
        REQUIRE((PutAsset(scene, ChairMesh, 1) && PutAsset(scene, PaintMaterial, 1)));
        auto made = hash(world, actor);
        REQUIRE(made);
        first = made.Value();
        auto same = hash(world, make(author, 2));
        CHECK((same && same.Value() == first));
        outputs[0].instances[0] = At(11.0, 0.0, 0.0).ToMatrix();
        auto moved = hash(world, make(author, 3));
        CHECK((moved && !(moved.Value() == first)));
        // 저장은 참조하는 에셋을 연다. 색인에만 있는 것은 열 수 없으므로 저장하는 동안 뺀다.
        for (const uint64 asset : {ChairMesh, PaintMaterial}) {
            scene.scene.project.index.RemoveUnsavedDerivedAsset(FixedId(asset));
        }

        REQUIRE(author.Save());
    }

    LevelAuthor reopened(scene.scene, LevelId, LevelPath, AuthorSalt + 1);
    REQUIRE(reopened.ready);
    REQUIRE((PutAsset(scene, ChairMesh, 1) && PutAsset(scene, PaintMaterial, 1)));
    World& world = reopened.GetWorld();
    const ObjectHandle actor = world.FindActorByEntityId(Guid{97, 1});
    auto read = hash(world, actor);
    CHECK((read && read.Value() == first));
    for (const uint64 asset : {ChairMesh, PaintMaterial}) {
        REQUIRE(PutAsset(scene, asset, 2));
        auto changed = hash(world, actor);
        CHECK((changed && !(changed.Value() == first)));
        REQUIRE(PutAsset(scene, asset, 1));
    }
}

} // namespace rocks::mesh_batch_test::make_hlod_actor_file
