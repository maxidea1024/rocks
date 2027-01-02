#include <LevelMeshBatching/Tests/MeshBatchTestScene.h>

#include <Base/InitializerList.h>
#include <ContentHashing/DeriveGuid.h>
#include <HlodBuild/CollectHlodSources.h>
#include <HlodBuild/HlodLevelInstances.h>
#include <HlodBuildInterface/HlodSourceConverter.h>
#include <HlodBuildInterface/HlodSourceTable.h>
#include <LevelAssets/LevelInstanceSubsystem.h>
#include <LevelAssetsEditor/LevelStreamingOwners.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

// 셀마다 HLOD 소스를 모으고 층으로 나누는 시험이다(Docs/Design/Hlod 2.3.1·2.3.2·3.2절). 셀 표는
// 시험이 직접 적고, 소스 변환은 메시 에셋을 열지 않는 시험용이다.
namespace rocks::mesh_batch_test::collect_hlod_sources_file {

namespace {

constexpr uint64 AuthorSalt = 96;
constexpr uint64 DefaultLayer = 5901;
constexpr uint64 NearLayer = 5902;
constexpr uint64 TypeLayer = 5903;
constexpr uint64 BrokenMesh = 5904;
constexpr uint64 FoliageMesh = 5905;
constexpr uint64 InnerId = 5906;
constexpr const char* InnerPath = "/Game/Maps/HlodInner";
constexpr uint64 MiddleId = 5907;
constexpr const char* MiddlePath = "/Game/Maps/HlodMiddle";

// 메시 값만 옮긴다. BrokenMesh는 읽지 못하고 FoliageMesh는 스스로 층을 정한다.
struct TestConverter final : HlodSourceConverter {
    TypeId ComponentType() const noexcept override {
        return GeneratedType<StaticMeshComponent>::Id();
    }

    Result<void> Begin(const HlodSourceContext&) noexcept override {
        ++begun;
        return Result<void>::Success();
    }

    void End() noexcept override {
        ++ended;
    }

    Result<bool> Convert(const HlodSourceContext& context, ObjectHandle component,
                         HlodSource& out) noexcept override {
        auto read = context.world.With<StaticMeshComponent>(
            component,
            [&](StaticMeshComponent& value) noexcept { out.mesh = value.GetStaticMesh().asset; });
        if (!read) {
            return Result<bool>::Failure(read.Error());
        }

        if (out.mesh == FixedId(BrokenMesh)) {
            return Result<bool>::Failure(ErrorCode::NotFound);
        }

        if (out.mesh == FixedId(FoliageMesh)) {
            out.layerOverride = FixedId(TypeLayer);
        }

        return Result<bool>::Success(!out.mesh.IsNull());
    }

    int begun = 0;
    int ended = 0;
};

struct CollectScene : MeshBatchScene {
    explicit CollectScene(const char* name) noexcept
        : MeshBatchScene(name), owners(scene.env.allocator), table(scene.env.allocator),
          scopes(scene.env.allocator), out(scene.env.allocator) {
        ready = ready && table.Add(converter).IsOk();
    }

    // 셀 하나를 더하고 번호를 준다.
    uint32 AddCell(bool spatial = true) noexcept {
        LevelStreamingCell cell(scene.env.allocator);
        cell.spatial = spatial;
        CHECK(owners.cells.TryPushBack(Move(cell)));
        return static_cast<uint32>(owners.cells.Size() - 1);
    }

    void PutActor(const Guid& actor, uint32 cell) noexcept {
        CHECK(owners.actors.Insert(actor, cell));
    }

    bool SetDefaultLayer(LevelAuthor& author, uint64 layer) noexcept {
        return author.GetWorld()
            .WithWorldSettings<WorldSettings>([&](WorldSettings& settings) noexcept {
                return settings.streaming.defaultHlodLayer.TryAssign(FixedId(layer), StringView());
            })
            .IsOk();
    }

    Result<void> Collect(LevelAuthor& author) noexcept {
        out = HlodCollectedSources(scene.env.allocator);
        const HlodSourceContext context{scene.env.allocator, author.GetWorld(), *scene.set};
        if (auto opened =
                OpenHlodLevelInstances(context, author.side.level, FixedId(author.asset), scopes);
            !opened) {
            return opened;
        }

        return CollectHlodSources(context, scopes.View(), owners, table, out);
    }

    TestConverter converter;
    LevelStreamingOwners owners;
    HlodSourceTable table;
    Array<HlodLevelScope> scopes;
    HlodCollectedSources out;
};

// 번호가 커질수록 뒤에 오는 Entity ID다.
constexpr Guid Entity(uint64 number) noexcept {
    return Guid{0x484c4f44ull, number};
}

bool SetLayer(LevelAuthor& author, ObjectHandle actor, uint64 layer) noexcept {
    SoftObjectRef<Object> value(author.side.scene.env.allocator);
    return value.TryAssign(FixedId(layer), StringView()).IsOk() &&
           author.Edit<Actor>(actor,
                              [&](Actor& target) noexcept { return target.SetHlodLayer(value); });
}

} // namespace

TEST(HlodSources_GroupByCellAndLayer) {
    CollectScene scene("hlod-collect-groups");
    REQUIRE(scene.ready);
    LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
    REQUIRE((author.ready && scene.SetDefaultLayer(author, DefaultLayer)));
    const uint32 first = scene.AddCell();
    const uint32 second = scene.AddCell();
    const uint32 always = scene.AddCell(false);
    // 놓은 차례와 상관없이 Entity ID 순서로 나온다.
    author.MeshAs(Entity(3), ChairMesh, At(0.0, 0.0, 0.0));
    author.MeshAs(Entity(1), ChairMesh, At(10.0, 0.0, 0.0));
    const ObjectHandle chosen = author.MeshAs(Entity(2), TableMesh, At(20.0, 0.0, 0.0));
    CHECK(SetLayer(author, author.OwnerOf(chosen), NearLayer));
    author.MeshAs(Entity(4), FoliageMesh, At(30.0, 0.0, 0.0));
    author.MeshAs(Entity(5), ChairMesh, At(40.0, 0.0, 0.0));
    author.MeshAs(Entity(6), ChairMesh, At(50.0, 0.0, 0.0));
    // 셀에 들지 않은 Actor다.
    author.MeshAs(Entity(7), ChairMesh, At(60.0, 0.0, 0.0));
    for (const uint64 number : {1ull, 2ull, 3ull, 4ull}) {
        scene.PutActor(Entity(number), first);
    }

    scene.PutActor(Entity(5), second);
    scene.PutActor(Entity(6), always);
    REQUIRE(scene.Collect(author));
    const Array<HlodCellSources>& cells = scene.out.cells;
    REQUIRE(cells.Size() == 4);
    CHECK((cells[0].cell == first && cells[1].cell == first && cells[2].cell == first));
    for (usize index = 1; index < 3; ++index) {
        CHECK(GuidLess(cells[index - 1].layer.value, cells[index].layer.value));
    }

    usize checked = 0;
    for (usize index = 0; index < 3; ++index) {
        const Array<HlodSource>& sources = cells[index].sources;
        if (cells[index].layer == FixedId(DefaultLayer)) {
            REQUIRE(sources.Size() == 2);
            CHECK((sources[0].actor == Entity(1) && sources[1].actor == Entity(3)));
            CHECK((sources[0].type == GeneratedType<StaticMeshComponent>::Id() &&
                   !sources[0].component.IsEmpty()));
            ++checked;
        } else {
            REQUIRE(sources.Size() == 1);
            const bool isNear = cells[index].layer == FixedId(NearLayer);
            CHECK((isNear || cells[index].layer == FixedId(TypeLayer)));
            CHECK(sources[0].actor == Entity(isNear ? 2 : 4));
            ++checked;
        }
    }

    CHECK(checked == 3);
    CHECK((cells[3].cell == second && cells[3].sources.Size() == 1));
    CHECK((scene.converter.begun == 1 && scene.converter.ended == 1));
    CHECK((scene.out.missing.IsEmpty() && scene.out.movable == 0 && scene.out.withoutLayer == 0));
}

TEST(HlodSources_SkipsWhatIsNotDrawnFarAway) {
    CollectScene scene("hlod-collect-skips");
    REQUIRE(scene.ready);
    LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
    REQUIRE((author.ready && scene.SetDefaultLayer(author, DefaultLayer)));
    const uint32 cell = scene.AddCell();
    const auto place = [&](uint64 number) noexcept {
        scene.PutActor(Entity(number), cell);
        return author.MeshAs(Entity(number), ChairMesh, At(10.0 * double(number), 0.0, 0.0));
    };
    const auto edit = [&](ObjectHandle component, auto&& change) noexcept {
        CHECK(author.Edit<StaticMeshComponent>(component, change));
    };
    place(1);
    edit(place(2), [](StaticMeshComponent& value) noexcept { value.SetVisibility(false); });
    edit(place(3), [](StaticMeshComponent& value) noexcept { value.SetHiddenInGame(true); });
    edit(place(4), [](StaticMeshComponent& value) noexcept { value.SetIncludeInHlod(false); });
    edit(place(5), [](StaticMeshComponent& value) noexcept {
        value.SetMobility(ComponentMobility::Movable);
    });
    CHECK(author.Edit<Actor>(author.OwnerOf(place(6)),
                             [](Actor& value) noexcept { return value.SetIncludeInHlod(false); }));
    CHECK(author.Edit<Actor>(author.OwnerOf(place(7)), [](Actor& value) noexcept {
        return value.SetActorHiddenInGame(true);
    }));
    REQUIRE(scene.Collect(author));
    REQUIRE(scene.out.cells.Size() == 1);
    REQUIRE(scene.out.cells[0].sources.Size() == 1);
    CHECK(scene.out.cells[0].sources[0].actor == Entity(1));
    CHECK(scene.out.movable == 1);
}

// 변환이 없는 종류, 층이 없는 것, 읽지 못한 것은 조용히 빠지지 않는다.
TEST(HlodSources_ReportsWhatIsLeftOut) {
    CollectScene scene("hlod-collect-reports");
    REQUIRE(scene.ready);
    LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
    REQUIRE(author.ready);
    const uint32 cell = scene.AddCell();
    author.MeshAs(Entity(1), ChairMesh, At(0.0, 0.0, 0.0));
    author.MeshAs(Entity(2), BrokenMesh, At(10.0, 0.0, 0.0));
    scene.PutActor(Entity(1), cell);
    scene.PutActor(Entity(2), cell);
    REQUIRE(scene.Collect(author));
    CHECK((scene.out.cells.IsEmpty() && scene.out.withoutLayer == 1));
    REQUIRE(scene.out.missing.Size() == 1);
    const HlodMissingSource& missing = scene.out.missing[0];
    CHECK((missing.cell == cell && missing.actor == Entity(2) &&
           missing.mesh == FixedId(BrokenMesh) && missing.error == ErrorCode::NotFound));

    CHECK(scene.table.Remove(scene.converter));
    REQUIRE(scene.Collect(author));
    REQUIRE(scene.out.unsupported.Size() == 1);
    CHECK((scene.out.unsupported[0].type == GeneratedType<StaticMeshComponent>::Id() &&
           scene.out.unsupported[0].components == 2));

    // 저장한 뒤 지운 Actor가 셀 표에 남아 있다.
    scene.PutActor(Entity(9), cell);
    auto collected = scene.Collect(author);
    CHECK((!collected && collected.Error() == ErrorCode::CorruptData));
}

// 레벨 인스턴스 안의 Actor는 자기 층, 가장 안쪽 레벨 인스턴스의 층, 맵의 층 순으로 고른다.
TEST(HlodSources_LevelInstancesPassTheirLayerAndExclusion) {
    CollectScene scene("hlod-collect-instances");
    REQUIRE(scene.ready);
    {
        LevelAuthor inner(scene.scene, InnerId, InnerPath, AuthorSalt);
        REQUIRE(inner.ready);
        inner.MeshAs(Entity(1), ChairMesh, At(0.0, 0.0, 0.0));
        REQUIRE(inner.Save());
    }

    {
        LevelAuthor middle(scene.scene, MiddleId, MiddlePath, AuthorSalt);
        REQUIRE(middle.ready);
        middle.PlaceLevel(InnerId, At(0.0, 0.0, 0.0));
        REQUIRE(middle.Save());
    }

    LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
    REQUIRE((author.ready && scene.SetDefaultLayer(author, DefaultLayer)));
    const uint32 cell = scene.AddCell();
    const ObjectHandle plain = author.PlaceLevel(InnerId, At(1000.0, 0.0, 0.0));
    const ObjectHandle layered = author.PlaceLevel(MiddleId, At(2000.0, 0.0, 0.0));
    const ObjectHandle excluded = author.PlaceLevel(MiddleId, At(3000.0, 0.0, 0.0));
    const ObjectHandle separate = author.PlaceLevel(InnerId, At(4000.0, 0.0, 0.0));
    CHECK(SetLayer(author, layered, NearLayer));
    CHECK(author.Edit<Actor>(excluded,
                             [](Actor& value) noexcept { return value.SetIncludeInHlod(false); }));
    CHECK(author.Edit<LevelInstanceActor>(separate, [](LevelInstanceActor& value) noexcept {
        value.runtimeBehavior = LevelInstanceRuntimeBehavior::Standalone;
    }));
    // 셀 표는 비워 두고 먼저 열어 안쪽 Actor의 Entity ID를 얻는다.
    const HlodSourceContext context{scene.scene.env.allocator, author.GetWorld(), *scene.scene.set};
    REQUIRE(OpenHlodLevelInstances(context, author.side.level, FixedId(LevelId), scene.scopes));
    REQUIRE(scene.scopes.Size() == 6);
    const Guid plainLevel =
        LevelInstanceSubsystem::DeriveLevelInstanceGuid(author.GetWorld().GetEntityId(plain));
    const Guid plainActor = DeriveGuid(World::LevelInstanceEntityDomain, plainLevel, Entity(1));
    usize actors = 0;
    Array<ObjectHandle> meshes(scene.scene.env.allocator);
    author.GetWorld().ForEachActor(
        [&](ObjectHandle actor) noexcept { CHECK(meshes.TryPushBack(actor)); });
    for (const ObjectHandle actor : meshes) {
        auto type = author.GetWorld().Objects().AcquireType(author.GetWorld().Access(), actor);
        REQUIRE(type);
        if (type.Value().IsNativeA(NativeTypeKey<StaticMeshActor>())) {
            scene.PutActor(author.GetWorld().GetEntityId(actor), cell);
            ++actors;
        }
    }

    CHECK(actors == 3);
    REQUIRE(CollectHlodSources(context, scene.scopes.View(), scene.owners, scene.table, scene.out));
    REQUIRE(scene.out.cells.Size() == 2);
    for (const HlodCellSources& row : scene.out.cells) {
        REQUIRE(row.sources.Size() == 1);
        const bool isPlain = row.sources[0].actor == plainActor;
        CHECK(row.layer == FixedId(isPlain ? DefaultLayer : NearLayer));
    }
}

TEST(HlodSources_RefusesMissingInnerLevels) {
    CollectScene scene("hlod-collect-inner-missing");
    REQUIRE(scene.ready);
    LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
    REQUIRE(author.ready);
    author.PlaceLevel(InnerId, At(0.0, 0.0, 0.0));
    auto collected = scene.Collect(author);
    CHECK((!collected && collected.Error() == ErrorCode::DependencyFailed));
}

} // namespace rocks::mesh_batch_test::collect_hlod_sources_file
