#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelBody.h>
#include <Object/ConstructionContext.h>
#include <TestSupport/Test.h>
#include <World/World.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/WorldTypes.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 레벨 본문 인코딩 시험이다(Docs/Design/LevelPackage/03-SaveLoad.ko.md 3.1절 LP2c): World Level에서
// graph Include로 본문을 만들고(노드 1 = Level), 표·Actor 수·Soft 쓰임 합치기(같은 (asset, 경로)는
// 하나)·다른 Level SoftEntityId 값(같은 Level 원래 값은 빼고 중복 없음)을 낸다. 같은 World 두 번
// 인코딩은 같은 byte, Editor·Cooked 본문 모두 세 단계 해석으로 다른 Registry에 다시 읽힌다. Level이
// 아닌 handle은 TypeMismatch다.
using namespace rocks;
using world_fixture::SaveActor;
namespace level_body_encode_tests_file {

namespace {

constexpr Guid OtherLevelEntity{0x0e7e0000aa110000ull, 0x77};
constexpr AssetId MeshAsset{Guid{0x0a55e7000000aa01ull, 0x1}};

struct EncodeWorld {
    EncodeWorld() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "LevelBodyEncode";
        desc.context = {0x4c4245ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~EncodeWorld() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
};

} // namespace

TEST(LevelBody_EncodeWorldLevel) {
    EncodeWorld fixture;
    REQUIRE(fixture.registered && fixture.world.Get() != nullptr);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Encoded");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto first = world.SpawnActorDeferred<SaveActor>(params);
    auto second = world.SpawnActorDeferred<SaveActor>(params);
    REQUIRE(first && second);
    auto secondGuid = world.With<Actor>(
        second.Value(), [](Actor& actor) noexcept { return actor.GetEntityGuid(); });
    REQUIRE(secondGuid);
    // first → second(같은 Level 원래 값 — 다른 Level 목록에 들지 않는다), second → 다른 Level
    // Entity ID, 둘 다 같은 Soft 값(합쳐진다).
    auto filled = world.With<SaveActor>(first.Value(), [&](SaveActor& actor) noexcept {
        actor.target.entity = secondGuid.Value();
        return actor.asset.TryAssign(MeshAsset, "Body");
    });
    REQUIRE(filled);
    filled = world.With<SaveActor>(second.Value(), [&](SaveActor& actor) noexcept {
        actor.target.entity = OtherLevelEntity;
        return actor.asset.TryAssign(MeshAsset, "Body");
    });
    REQUIRE(filled);

    LevelBodyEncodeResult editor(fixture.allocator);
    REQUIRE(EncodeLevelBody(fixture.allocator, world.Objects(), fixture.types, world.Access(),
                            level.Value(), LevelSaveConfig::Editor, editor));
    CHECK(editor.actorCount == 2);
    CHECK(editor.description.objectCount >= 3);
    REQUIRE(editor.softUses.Size() == 1);
    CHECK(editor.softUses[0].value.asset == MeshAsset &&
          editor.softUses[0].value.objectPath.View() == "Body" && editor.softUses[0].plain &&
          !editor.softUses[0].lazy && !editor.softUses[0].editorOnly);
    REQUIRE(editor.crossLevelEntities.Size() == 1);
    CHECK(editor.crossLevelEntities[0] == OtherLevelEntity);

    // 결정성: 같은 World를 다시 인코딩하면 같은 byte다.
    LevelBodyEncodeResult again(fixture.allocator);
    REQUIRE(EncodeLevelBody(fixture.allocator, world.Objects(), fixture.types, world.Access(),
                            level.Value(), LevelSaveConfig::Editor, again));
    CHECK(again.bytes.Size() == editor.bytes.Size() &&
          platform::MemoryEquals(again.bytes.Data(), editor.bytes.Data(), editor.bytes.Size()));

    LevelBodyEncodeResult cooked(fixture.allocator);
    REQUIRE(EncodeLevelBody(fixture.allocator, world.Objects(), fixture.types, world.Access(),
                            level.Value(), LevelSaveConfig::Cooked, cooked));

    // Level이 아닌 handle.
    LevelBodyEncodeResult wrong(fixture.allocator);
    CHECK(EncodeLevelBody(fixture.allocator, world.Objects(), fixture.types, world.Access(),
                          first.Value(), LevelSaveConfig::Editor, wrong)
              .Error() == ErrorCode::TypeMismatch);

    // 두 본문 모두 다른 Registry로 다시 읽힌다(Level 하나와 Actor 둘).
    struct Case {
        const LevelBodyEncodeResult* body;
        ClassDefaultsConfiguration configuration;
    };
    const Case cases[] = {{&editor, ClassDefaultsConfiguration::Editor},
                          {&cooked, ClassDefaultsConfiguration::Cooked}};
    for (const Case& item : cases) {
        ObjectRegistry target(fixture.allocator, fixture.types, {0x4c4245ull, 2});
        {
            WorldBodyLoadOptions options;
            options.configuration = item.configuration;
            auto stage = BeginLevelBody(fixture.allocator, target, fixture.types,
                                        target.OwnerAccess(), item.body->bytes.View(),
                                        WorldBodyTables{item.body->description.types.View(),
                                                        item.body->description.subobjects.View()},
                                        options);
            REQUIRE(stage);
            REQUIRE(ValidateWorldBody(*stage.Value()));
            ConstructionContext transaction(target, target.OwnerAccess());
            auto root = CommitLevelBody(*stage.Value(), transaction, {});
            REQUIRE(root);
            auto loaded = target.Resolve<Level>(target.OwnerAccess(), root.Value().Handle());
            REQUIRE(loaded);
            CHECK(loaded.Value().Get().Value()->Actors().Size() == 2);
        }

        CHECK(target.Shutdown(target.OwnerAccess()));
    }

    REQUIRE(world.Shutdown());
}

// 편입(3.3절 5단계 — AdoptLevelBody): 원본 World에서 인코딩한 본문을 다른 World registry로 해석해
// 생성 허가 문맥으로 Commit하고 편입한다(Actor 둘). 같은 본문을 인스턴스 Guid 없이 다시 편입하면
// 같은 Entity ID라 AlreadyExists, 인스턴스 Guid를 주면 된다. 초기화 전 World는 허가 발급이
// InvalidArgument다.
TEST(LevelBody_AdoptIntoWorld) {
    EncodeWorld source;
    REQUIRE(source.registered && source.world.Get() != nullptr);
    REQUIRE(source.world->Initialize());
    auto level = source.world->CreateLevel("Source");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    REQUIRE(source.world->SpawnActorDeferred<SaveActor>(params));
    REQUIRE(source.world->SpawnActorDeferred<SaveActor>(params));
    LevelBodyEncodeResult body(source.allocator);
    REQUIRE(EncodeLevelBody(source.allocator, source.world->Objects(), source.types,
                            source.world->Access(), level.Value(), LevelSaveConfig::Editor, body));
    const WorldBodyTables tables{body.description.types.View(), body.description.subobjects.View()};
    WorldBodyLoadOptions options;
    options.configuration = ClassDefaultsConfiguration::Editor;

    WorldDesc desc;
    desc.name = "LevelBodyAdopt";
    desc.context = {0x4c4241ull, 1};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    auto made = UniquePtr<World>::TryMake(source.allocator, source.allocator, source.types, desc);
    REQUIRE(made);
    World& target = *made.Value();
    auto begin = [&]() noexcept {
        auto stage = BeginLevelBody(source.allocator, target.Objects(), source.types,
                                    target.Access(), body.bytes.View(), tables, options);
        CHECK(stage && ValidateWorldBody(*stage.Value()));
        return stage;
    };
    {
        auto stage = begin();
        REQUIRE(stage);
        CHECK(AdoptLevelBody(source.allocator, target, *stage.Value()).Error() ==
              ErrorCode::InvalidArgument);
    }

    REQUIRE(target.Initialize());
    {
        auto stage = begin();
        REQUIRE(stage);
        auto adopted = AdoptLevelBody(source.allocator, target, *stage.Value());
        REQUIRE(adopted);
        CHECK(adopted.Value().actors == 2 && adopted.Value().failedActors == 0 &&
              target.HasLevel(adopted.Value().level));
    }

    {
        auto stage = begin();
        REQUIRE(stage);
        CHECK(AdoptLevelBody(source.allocator, target, *stage.Value()).Error() ==
              ErrorCode::AlreadyExists);
    }

    {
        auto stage = begin();
        REQUIRE(stage);
        auto instanced = AdoptLevelBody(source.allocator, target, *stage.Value(),
                                        LevelAdoptOptions{Guid{0x1a57a2ce, 0x2}, AssetId{}, {}});
        REQUIRE(instanced);
        CHECK(instanced.Value().actors == 2);
    }

    REQUIRE(target.Shutdown());
    made.Value().Reset();
    REQUIRE(source.world->Shutdown());
}

// Level의 Actor 배열 상한은 본문 객체 한도 이상이다(02-PackageFormat 2.6절 — 리플렉션 기본 배열
// 상한 65,536이면 그보다 많은 Actor의 Level을 저장할 수 없다).
TEST(LevelBody_LevelActorArrayCoversObjectLimit) {
    EncodeWorld fixture;
    REQUIRE(fixture.registered);
    auto lease = fixture.types.Acquire(GeneratedType<Level>::Id());
    REQUIRE(lease);
    bool found = false;
    for (const FieldSchema& field : lease.Value().Schema().fields) {
        const StringView name(field.name.Data(), field.name.Size());
        if (name == "actors_") {
            found = true;
            CHECK(field.maxElements >= MaxLevelObjects);
        }
    }

    CHECK(found);
}

} // namespace level_body_encode_tests_file
