#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelBody.h>
#include <Object/ConstructionContext.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/LevelExpandedReference.generated.h>
#include <World/LevelSaveChecks.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <WorldTestFixtures/ExpandedReferenceFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 펼친 노드 참조 행의 레벨 본문 시험이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.8절 PF5f1):
// EncodeLevelBody가 넘긴 행을 저장하고 Level 필드를 되돌리며(실패 경로 포함), 편입한 Level에
// spawnedActors가 있는데 행이 없으면 InvalidArgument, null이면 Level에 남은 행을 쓰고, 같은 Level
// 판정에 spawnedActors와 행 대상이 들며, AdoptLevelBody가 행을 되살리고 고아 수를 낸다.
using namespace rocks;
using world_fixture::ExpandedReferenceProbe;
using world_fixture::SaveActor;
using world_fixture::SubobjectActor;
namespace level_expanded_reference_tests_file {

namespace {

// 펼친 Actor의 entityGuid다.
constexpr Guid ExpandedEntity{0x1E5Eull, 1};

// 값을 돌려주는 도우미 안의 전제다(실패하면 시험 중단).
void Must(bool condition, const char* what) noexcept {
    if (!condition) {
        platform::Fatal(what);
    }
}

struct ReferenceWorld {
    ReferenceWorld(SystemAllocator& allocator_, TypeRegistry& types_, uint64 context) noexcept
        : allocator(allocator_), types(types_) {
        WorldDesc desc;
        desc.name = "LevelExpandedReference";
        desc.context = {0x4c455852ull, context};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    bool Ready() noexcept {
        return world.Get() != nullptr && world->Initialize().IsOk();
    }

    // SubobjectActor 하나를 entity로 묶음 편입한다(영구 Level의 spawnedActors).
    ObjectHandle Expand(Guid entity) noexcept {
        auto permit = world->BeginExternalCreation();
        Must(permit.IsOk(), "creation permit");
        auto context = permit.Value().CreateContext(allocator);
        Must(context.IsOk(), "creation context");
        auto actor = context.Value()->Create<Actor>(ObjectTypeIdOf<SubobjectActor>());
        Must(actor.IsOk(), "expanded actor");
        ObjectHandle subobjects[MaxClassSubobjects];
        Must(context.Value()
                 ->CreateDeclaredSubobjects(actor.Value(),
                                            Span<ObjectHandle>(subobjects, MaxClassSubobjects))
                 .IsOk(),
             "subobjects");
        RootRef<Object> held[1];
        const ObjectHandle roots[] = {actor.Value()};
        Must(context.Value()
                 ->Commit(Span<const ObjectHandle>(roots, 1), Span<RootRef<Object>>(held, 1))
                 .IsOk(),
             "commit");
        const ObjectHandle expanded = held[0].Handle();
        const Guid ids[] = {entity};
        ActorAdoptGroup group;
        group.actorCount = 1;
        const ActorAdoptGroup groups[] = {group};
        ActorAdoptOptions options;
        options.entityIds = ids;
        options.groups = groups;
        Must(world->AdoptActors(held, options).IsOk(), "adopt actors");
        return expanded;
    }

    ObjectHandle SingleOf(ObjectHandle probe) noexcept {
        auto single = world->With<ExpandedReferenceProbe>(
            probe, [](ExpandedReferenceProbe& value) noexcept { return value.single.Handle(); });
        Must(single.IsOk(), "probe single");
        return single.Value();
    }

    usize RowCount(ObjectHandle level) noexcept {
        auto count = world->With<Level>(
            level, [](Level& value) noexcept { return value.ExpandedReferences().Size(); });
        Must(count.IsOk(), "row count");
        return count.Value();
    }

    SystemAllocator& allocator;
    TypeRegistry& types;
    UniquePtr<World> world;
};

// 펼친 Actor를 가리키는 영속 probe(holder Actor의 첫 Component)와, 그 Actor를 SoftEntityId로
// 가리키는 SaveActor를 둔 원본이다.
struct SourceScene {
    ObjectHandle level;
    ObjectHandle probe;
    ObjectHandle expanded;
};

bool BuildSource(ReferenceWorld& env, SourceScene& scene) noexcept {
    World& world = *env.world;
    scene.level = world.PersistentLevel();
    auto holder = world.SpawnActor<Actor>();
    if (!holder) {
        return false;
    }

    auto probe = world.AddComponent<ExpandedReferenceProbe>(holder.Value());
    auto pointer = world.SpawnActor<SaveActor>();
    if (!probe || !pointer) {
        return false;
    }

    scene.probe = probe.Value();
    scene.expanded = env.Expand(ExpandedEntity);
    return world
               .With<ExpandedReferenceProbe>(scene.probe,
                                             [&](ExpandedReferenceProbe& value) noexcept {
                                                 value.single =
                                                     WeakObjectRef<Object>(scene.expanded);
                                             })
               .IsOk() &&
           world
               .With<SaveActor>(
                   pointer.Value(),
                   [](SaveActor& value) noexcept { value.target.entity = ExpandedEntity; })
               .IsOk();
}

// body를 world에 편입한다(편집 구성 본문).
Result<LevelAdoption> Adopt(SystemAllocator& allocator, TypeRegistry& types, World& world,
                            const LevelBodyEncodeResult& body) noexcept {
    WorldBodyLoadOptions options;
    options.configuration = ClassDefaultsConfiguration::Editor;
    auto stage = BeginLevelBody(
        allocator, world.Objects(), types, world.Access(), body.bytes.View(),
        WorldBodyTables{body.description.types.View(), body.description.subobjects.View()},
        options);
    if (!stage) {
        return Result<LevelAdoption>::Failure(stage.Error());
    }

    if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
        return Result<LevelAdoption>::Failure(valid.Error());
    }

    return AdoptLevelBody(allocator, world, *stage.Value());
}

// 편입한 Level의 첫 Actor(holder)의 첫 Component(probe)다. 0번은 편입이 만든 그 Level의
// WorldSettings라 holder는 그 다음이다.
ObjectHandle LoadedProbe(World& world, ObjectHandle level) noexcept {
    ObjectHandle probe;
    auto found = world.With<Level>(level, [&](Level& value) noexcept {
        Must(value.Actors().Size() >= 2 && value.Actors()[0] == world.LevelWorldSettings(level),
             "settings first");
        const ObjectHandle holder = value.Actors()[1];
        Must(
            world.With<Actor>(holder, [&](Actor& actor) noexcept { probe = actor.Components()[0]; })
                .IsOk(),
            "holder");
    });
    Must(found.IsOk(), "loaded level");
    return probe;
}

} // namespace

// 편집 World 인코딩: 편입한 Level에 펼친 Actor가 있으면 행 인자 없이 InvalidArgument다. 저장 검증이
// 만든 행을 넘기면 저장하고 끝나면 행 배열과 Level 필드가 되돌아온다(인코딩이 실패해도 —
// MaxElements를 넘는 행 경로). 펼친 Actor를 가리키는 SoftEntityId는 다른 Level 값이 아니다. 본문을
// 다시 읽으면 Level 행의 referrer가 다시 읽은 probe이고 probe의 weak 자리는 비어 있다.
TEST(LevelExpandedReference_EncodeSwapsRowsAndRestoresLevel) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWorldTypes(modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(modules));
    {
        ReferenceWorld env(allocator, types, 1);
        REQUIRE(env.Ready());
        World& world = *env.world;
        SourceScene scene;
        REQUIRE(BuildSource(env, scene));

        LevelBodyEncodeResult body(allocator);
        CHECK(EncodeLevelBody(allocator, world.Objects(), types, world.Access(), scene.level,
                              LevelSaveConfig::Editor, body)
                  .Error() == ErrorCode::InvalidArgument);

        Array<LevelDiagnostic> found(allocator);
        Array<LevelExpandedReference> rows(allocator);
        REQUIRE(ValidateLevelForSave(world.Objects(), types, world.Access(), scene.level,
                                     LevelCheckPoint::EditorSave, found, &rows));
        REQUIRE(rows.Size() == 1);
        REQUIRE(EncodeLevelBody(allocator, world.Objects(), types, world.Access(), scene.level,
                                LevelSaveConfig::Editor, body, {}, &rows));
        CHECK(rows.Size() == 1 && rows[0].referrer.Handle() == scene.probe);
        CHECK(env.RowCount(scene.level) == 0);
        CHECK(body.crossLevelEntities.IsEmpty());

        // 실패 경로: 경로 단계가 MaxElements(17)를 넘는 행은 인코딩이 거부하고 그래도 되돌린다.
        Array<LevelExpandedReference> broken(allocator);
        LevelExpandedReference row(allocator);
        row.referrer = WeakObjectRef<Object>(scene.probe);
        row.target.entity = ExpandedEntity;
        for (uint32 index = 0; index <= MaxPropertyPathSteps; ++index) {
            REQUIRE(row.path.TryPushBack(rows[0].path[0]));
        }

        REQUIRE(broken.TryPushBack(Move(row)));
        LevelBodyEncodeResult failed(allocator);
        CHECK(!EncodeLevelBody(allocator, world.Objects(), types, world.Access(), scene.level,
                               LevelSaveConfig::Editor, failed, {}, &broken));
        CHECK(broken.Size() == 1 && broken[0].path.Size() == MaxPropertyPathSteps + 1);
        CHECK(env.RowCount(scene.level) == 0);

        // 다시 읽은 본문(편입하지 않은 임시 Registry): Level 행의 referrer는 다시 읽은 probe이고
        // probe의 weak 자리는 0으로 저장됐다. null 행 인자의 다시 인코딩은 Level에 남은 행을 쓰고
        // 행 대상은 같은 Level 값이다.
        ObjectRegistry scratch(allocator, types, {0x4c455852ull, 9});
        {
            WorldBodyLoadOptions options;
            options.configuration = ClassDefaultsConfiguration::Editor;
            auto stage = BeginLevelBody(
                allocator, scratch, types, scratch.OwnerAccess(), body.bytes.View(),
                WorldBodyTables{body.description.types.View(), body.description.subobjects.View()},
                options);
            REQUIRE(stage);
            REQUIRE(ValidateWorldBody(*stage.Value()));
            ConstructionContext transaction(scratch, scratch.OwnerAccess());
            auto root = CommitLevelBody(*stage.Value(), transaction, {});
            REQUIRE(root);
            const ObjectHandle level = root.Value().Handle();
            ObjectHandle referrer;
            ObjectHandle holder;
            {
                auto loaded = scratch.Resolve<Level>(scratch.OwnerAccess(), level);
                REQUIRE(loaded);
                auto value = loaded.Value().Get();
                REQUIRE(value);
                REQUIRE(value.Value()->ExpandedReferences().Size() == 1);
                referrer = value.Value()->ExpandedReferences()[0].referrer.Handle();
                CHECK(value.Value()->ExpandedReferences()[0].target.entity == ExpandedEntity);
                // persistent Level 본문: [0] WorldSettings, [1] holder, [2] pointer.
                REQUIRE(value.Value()->Actors().Size() == 3);
                holder = value.Value()->Actors()[1];
            }

            {
                auto actor = scratch.Resolve<Actor>(scratch.OwnerAccess(), holder);
                REQUIRE(actor);
                auto value = actor.Value().Get();
                REQUIRE(value);
                CHECK(value.Value()->Components()[0] == referrer);
            }

            {
                auto probe =
                    scratch.Resolve<ExpandedReferenceProbe>(scratch.OwnerAccess(), referrer);
                REQUIRE(probe);
                auto value = probe.Value().Get();
                REQUIRE(value);
                CHECK(value.Value()->single.Handle().IsNull());
            }

            LevelBodyEncodeResult again(allocator);
            REQUIRE(EncodeLevelBody(allocator, scratch, types, scratch.OwnerAccess(), level,
                                    LevelSaveConfig::Editor, again));
            CHECK(again.crossLevelEntities.IsEmpty());
            // 빈 행을 넘긴 인코딩은 행이 없어 본문이 짧고, 행 대상 entity가 빠지므로 펼친 Actor를
            // 가리키던 SoftEntityId가 다른 Level 값이 된다(임시 Registry에는 펼친 Actor가 없다).
            Array<LevelExpandedReference> none(allocator);
            LevelBodyEncodeResult rowless(allocator);
            REQUIRE(EncodeLevelBody(allocator, scratch, types, scratch.OwnerAccess(), level,
                                    LevelSaveConfig::Editor, rowless, {}, &none));
            CHECK(rowless.bytes.Size() < again.bytes.Size());
            REQUIRE(rowless.crossLevelEntities.Size() == 1);
            CHECK(rowless.crossLevelEntities[0] == ExpandedEntity);
            CHECK(none.IsEmpty());
        }

        CHECK(scratch.Shutdown(scratch.OwnerAccess()));
        REQUIRE(world.Shutdown());
    }

    CHECK(modules.Unregister());
}

// AdoptLevelBody가 편입 뒤 행을 처리한다: 대상 entity가 World의 다른 Level에만 있으면 그 Actor로
// 풀지 않고(행은 정의상 같은 Level — Prefab 14.8절 PF5f1 리뷰 반영) 고아로 세며, 대상이 없는
// World에서도 고아로 센다. 어느 쪽이든 편입은 성공하고 Level 행은 빈다. 편입 Level 안 펼친 Actor로
// 되살리는 길은 PrefabEditor 끝 시험(PF5f2 — 배치 hook이 펼친다)이 본다.
TEST(LevelExpandedReference_AdoptLevelBodyCountsOrphans) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWorldTypes(modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(modules));
    {
        LevelBodyEncodeResult body(allocator);
        {
            ReferenceWorld source(allocator, types, 1);
            REQUIRE(source.Ready());
            SourceScene scene;
            REQUIRE(BuildSource(source, scene));
            Array<LevelDiagnostic> found(allocator);
            Array<LevelExpandedReference> rows(allocator);
            REQUIRE(ValidateLevelForSave(source.world->Objects(), types, source.world->Access(),
                                         scene.level, LevelCheckPoint::EditorSave, found, &rows));
            REQUIRE(EncodeLevelBody(allocator, source.world->Objects(), types,
                                    source.world->Access(), scene.level, LevelSaveConfig::Editor,
                                    body, {}, &rows));
            REQUIRE(source.world->Shutdown());
        }

        {
            ReferenceWorld target(allocator, types, 2);
            REQUIRE(target.Ready());
            const ObjectHandle expanded = target.Expand(ExpandedEntity);
            auto adopted = Adopt(allocator, types, *target.world, body);
            REQUIRE(adopted);
            REQUIRE(!expanded.IsNull());
            CHECK(target.world->FindActorByEntityId(ExpandedEntity) == expanded);
            CHECK(adopted.Value().orphanedReferences == 1);
            CHECK(target.RowCount(adopted.Value().level) == 0);
            CHECK(target.SingleOf(LoadedProbe(*target.world, adopted.Value().level)).IsNull());
            REQUIRE(target.world->Shutdown());
        }

        {
            ReferenceWorld target(allocator, types, 3);
            REQUIRE(target.Ready());
            auto adopted = Adopt(allocator, types, *target.world, body);
            REQUIRE(adopted);
            CHECK(adopted.Value().orphanedReferences == 1);
            CHECK(target.RowCount(adopted.Value().level) == 0);
            CHECK(target.SingleOf(LoadedProbe(*target.world, adopted.Value().level)).IsNull());
            REQUIRE(target.world->Shutdown());
        }
    }

    CHECK(modules.Unregister());
}

#if ROCKS_WITH_EDITOR_DATA
// 편입한 Level에 끌어 놓기의 미리보기만 있으면 참조 행 없이 저장하고 본문도 그대로다(RocksStrata
// 42.10절 6 — 끄는 동안 자동 저장이 돈다).
TEST(LevelExpandedReference_EditorPreviewNeedsNoRows) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWorldTypes(modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(modules));
    {
        LevelBodyEncodeResult body(allocator);
        {
            ReferenceWorld source(allocator, types, 1);
            REQUIRE(source.Ready());
            REQUIRE(source.world->SpawnActor<SaveActor>());
            REQUIRE(EncodeLevelBody(allocator, source.world->Objects(), types,
                                    source.world->Access(), source.world->PersistentLevel(),
                                    LevelSaveConfig::Editor, body));
            REQUIRE(source.world->Shutdown());
        }

        ReferenceWorld target(allocator, types, 2);
        REQUIRE(target.Ready());
        World& world = *target.world;
        auto adopted = Adopt(allocator, types, world, body);
        REQUIRE(adopted);
        const ObjectHandle level = adopted.Value().level;
        const auto encode = [&](LevelBodyEncodeResult& out) noexcept {
            return EncodeLevelBody(allocator, world.Objects(), types, world.Access(), level,
                                   LevelSaveConfig::Editor, out);
        };
        LevelBodyEncodeResult before(allocator);
        REQUIRE(encode(before));
        SpawnParams params;
        params.level = level;
        params.editorPreview = true;
        REQUIRE(world.SpawnActor<SaveActor>(params));
        LevelBodyEncodeResult during(allocator);
        REQUIRE(encode(during));
        CHECK(
            during.bytes.Size() == before.bytes.Size() &&
            platform::MemoryEquals(during.bytes.Data(), before.bytes.Data(), before.bytes.Size()));
        REQUIRE(world.Shutdown());
    }

    CHECK(modules.Unregister());
}
#endif

} // namespace level_expanded_reference_tests_file
