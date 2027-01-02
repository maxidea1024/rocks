#include <LevelMeshBatching/Tests/MeshBatchTestScene.h>

#include <AssetRuntime/AssetBoundsExtension.h>
#include <Hlod/HlodModule.h>
#include <HlodBuild/CollectHlodStandInSources.h>
#include <HlodBuild/MakeHlodActor.h>
#include <HlodBuild/StaticMeshSourceConverter.h>
#include <HlodBuildInterface/HlodSourceTable.h>
#include <Mesh/StaticMesh/StaticMesh.h>

// 앞 단계의 대신을 다음 단계의 소스로 바꾸는 시험이다(Docs/Design/Hlod 3.3절).
namespace rocks::mesh_batch_test::hlod_stand_in_sources_file {

namespace {

constexpr uint64 AuthorSalt = 98;
constexpr uint64 MissingMesh = 5981;
constexpr Guid FirstEntity{98, 1};
constexpr Guid SecondEntity{98, 2};
constexpr Guid EmptyEntity{98, 3};

Result<bool> ReadStandInBox(Allocator&, ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                            Box<double>& box) noexcept {
    box = Box<double>(Vec3d(-10.0, -10.0, -10.0), Vec3d(10.0, 10.0, 10.0));
    return Result<bool>::Success(true);
}

constexpr AssetBoundsHook StandInBoundsHook{&ReadStandInBox};

struct StandInScene : MeshBatchScene {
    explicit StandInScene(const char* name) noexcept
        : MeshBatchScene(name), author(scene, LevelId, LevelPath, AuthorSalt),
          converter(GeneratedType<StaticMeshComponent>::Id()), table(scene.env.allocator) {
        AssetTypeHooks hooks;
        hooks.extension = &StandInBoundsHook;
        hooks.extensionKind = AssetBoundsExtension;
        auto registered = scene.hooks.Register(GeneratedType<StaticMesh>::Id(), hooks);
        if (registered) {
            bounds = Move(registered.Value());
        }

        auto logical = ParseLogicalPath(scene.env.allocator, "/Game/Meshes/Chair");
        ready =
            ready && author.ready && bounds.IsActive() &&
            RegisterHlodTypes(scene.env.modules).IsOk() && table.Add(converter).IsOk() && logical &&
            scene.set->Create(logical.Value(), GeneratedType<StaticMesh>::Id(), FixedId(ChairMesh))
                .IsOk();
    }

    // mesh를 두 자리에 그리는 대신이다. mesh가 0이면 Component가 없다.
    ObjectHandle Make(Guid entity, uint64 mesh) noexcept {
        Allocator& allocator = scene.env.allocator;
        Array<HlodOutputComponent> outputs(allocator);
        if (mesh != 0) {
            HlodOutputComponent output(allocator);
            output.shape = HlodOutputShape::Instances;
            output.mesh = FixedId(mesh);
            CHECK(output.instances.TryPushBack(At(100.0, 0.0, 0.0).ToMatrix()));
            CHECK(output.instances.TryPushBack(At(200.0, 0.0, 0.0).ToMatrix()));
            CHECK(outputs.TryPushBack(Move(output)));
        }

        HlodActorRequest request;
        request.level = author.side.level;
        request.entity = entity;
        request.components = outputs.View();
        auto actor = MakeHlodActor(allocator, author.GetWorld(), request);
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    }

    LevelAuthor author;
    AssetTypeHookRegistration bounds;
    StaticMeshSourceConverter converter;
    HlodSourceTable table;
};

} // namespace

TEST(HlodStandInSources_ReadHiddenStandIns) {
    StandInScene scene("hlod-stand-in-sources");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.scene.env.allocator;
    // 소스는 actors의 차례와 상관없이 Actor의 ID 차례다.
    const ObjectHandle actors[] = {scene.Make(SecondEntity, ChairMesh), scene.Make(EmptyEntity, 0),
                                   scene.Make(FirstEntity, ChairMesh)};
    REQUIRE(scene.author.GetWorld().Settle());
    const HlodSourceContext context{allocator, scene.author.GetWorld(), *scene.scene.set};
    Array<HlodSource> sources(allocator);
    Array<HlodMissingSource> missing(allocator);
    REQUIRE(CollectHlodStandInSources(context, Span<const ObjectHandle>(actors, 3), scene.table,
                                      sources, missing));
    CHECK(missing.IsEmpty());
    REQUIRE(sources.Size() == 2);
    CHECK((sources[0].actor == FirstEntity && sources[1].actor == SecondEntity));
    CHECK((sources[0].mesh == FixedId(ChairMesh) && sources[0].instanced));
    REQUIRE(sources[0].instances.Size() == 2);
    CHECK(sources[0].instances[1].m[12] == 200.0);
    CHECK((sources[0].bounds.min.x == 90.0 && sources[0].bounds.max.x == 210.0));
}

TEST(HlodStandInSources_ReportsUnreadableMesh) {
    StandInScene scene("hlod-stand-in-sources-missing");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.scene.env.allocator;
    const ObjectHandle actor = scene.Make(FirstEntity, MissingMesh);
    REQUIRE(scene.author.GetWorld().Settle());
    const HlodSourceContext context{allocator, scene.author.GetWorld(), *scene.scene.set};
    Array<HlodSource> sources(allocator);
    Array<HlodMissingSource> missing(allocator);
    REQUIRE(CollectHlodStandInSources(context, Span<const ObjectHandle>(&actor, 1), scene.table,
                                      sources, missing));
    CHECK(sources.IsEmpty());
    REQUIRE(missing.Size() == 1);
    CHECK((missing[0].actor == FirstEntity && missing[0].mesh == FixedId(MissingMesh)));
}

} // namespace rocks::mesh_batch_test::hlod_stand_in_sources_file
