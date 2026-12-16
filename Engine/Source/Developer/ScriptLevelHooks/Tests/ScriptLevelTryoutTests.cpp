#include "ScriptLevelPackageScene.h"

#include <Core/Memory/SystemAllocator.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <ScriptLevelHooks/ScriptWorldRegistryBinder.h>
#include <World/Actor.generated.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <string.h>

// Sparks 클래스 Actor 레벨의 Tryout 복사 끝단 시험이다(Docs/Design/LevelPackage/03-SaveLoad.ko.md
// 3.7절 LP8b2): 편집 host에 묶인 편집 World의 레벨(Marker와 native 편집 데이터 Actor)을 셸 생성자
// binder로 Encode하고, 편집과 다른 TypeRegistry(Tryout Engine — g2-D2)의 Tryout host가 묶은 Tryout
// World에 World 생성자 binder로 Prepare·AdoptPrepared한다. binder가 없으면 두 쪽 다 WrongContext다.
using namespace rocks;
using namespace rocks::test::script_level_package;
using rocks::test::script_world::Logs;
using world_fixture::NativePayloadComponent;

namespace script_level_tryout_tests_file {

namespace {

constexpr uint8 Payload[] = {0x4c, 0x50, 0x38};

// Tryout Engine의 타입 Registry를 흉내 낸다(편집기와 다른 Registry, 같은 모듈 집합).
struct TryoutTypes {
    TryoutTypes() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     RegisterScriptWorldTypes(modules).IsOk() &&
                     RegisterLevelAssetsTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
    }

    ~TryoutTypes() {
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
};

// host에 묶인 World 하나다(소멸: Shutdown → EndWorld → World). host는 이 객체보다 오래 산다.
struct BoundWorld {
    BoundWorld(Allocator& allocator, TypeRegistry& types, ScriptProgramHost& scripts,
               WorldKind kind, uint64 salt) noexcept
        : host(scripts) {
        subsystems[0] = ScriptWorldSubsystem::Type();
        WorldDesc desc;
        desc.name = kind == WorldKind::Tryout ? "SparksTryout" : "SparksEdit";
        desc.kind = kind;
        desc.context = {0x53505452ull, salt};
        desc.timeStep = SceneTimeStep;
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 1);
        desc.outerSubsystems = {&FindScripts, &host};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (made && made.Value()->Initialize()) {
            world = Move(made.Value());
        }

        ready = world && host.Session().BoundWorld() == world.Get();
    }

    ~BoundWorld() {
        if (!world) {
            return;
        }

        CHECK(world->Shutdown().IsOk());
        if (host.Session().BoundWorld() == world.Get()) {
            CHECK(host.Session().EndWorld(*world, ScriptWorldEnd::Travel).IsOk());
        }

        world.Reset();
    }

    BoundWorld(const BoundWorld&) = delete;
    BoundWorld& operator=(const BoundWorld&) = delete;

    ScriptProgramHost& host;
    WorldSubsystemType subsystems[1];
    UniquePtr<World> world;
    bool ready = false;
};

uint32 CountLevels(World& world) noexcept {
    uint32 count = 0;
    world.ForEachLevel([&](ObjectHandle) noexcept { ++count; });
    return count;
}

// entity Actor의 NativePayloadComponent payload가 Payload인지 본다.
bool PayloadCarried(World& world, Guid entity) noexcept {
    const ObjectHandle actor = world.FindActorByEntityId(entity);
    if (actor.IsNull()) {
        return FailWith("payload", "actor missing");
    }

    Array<ObjectHandle> components(world.Objects().ObjectAllocator());
    (void)world.With<Actor>(
        actor, [&](Actor& value) noexcept { (void)components.TryAppend(value.Components()); });
    for (const ObjectHandle component : components) {
        bool same = false;
        auto read = world.With<NativePayloadComponent>(
            component, [&](NativePayloadComponent& value) noexcept {
                same = value.payload.Size() == sizeof(Payload) &&
                       memcmp(value.payload.Data(), Payload, sizeof(Payload)) == 0;
            });
        if (read) {
            return same || FailWith("payload", "bytes");
        }
    }

    return FailWith("payload", "component missing");
}

} // namespace

// 편집: binder null이면 Encode가 WrongContext이고 본문이 빈다(native 노드 확인 다시 쓰기의 임시
// Registry가 Marker를 만들지 못한다). 셸 생성자 binder면 성공·native 노드 1·묶임이 풀린다.
// Tryout: binder null이면 Prepare가 WrongContext·진단 None·Level 없음, World 생성자 binder면
// Prepare·AdoptPrepared 성공 — Marker는 Score 11·Gain 13·Seeded 7, native payload가 실린다.
TEST(ScriptLevelTryout_CopiesSparksActor) {
    Logs logs;
    PackageTypes types;
    REQUIRE(types.prepared);
    Allocator& allocator = types.env.allocator;
    PackageProgram program(types, "tryout-copy", MarkerV1, MarkerManifest, OtherV1);
    REQUIRE(program.written);
    OpenedHost editHost(allocator, program.ListPath());
    REQUIRE(editHost.ready);
    BoundWorld edit(allocator, types.env.types, editHost.host, WorldKind::Editor, 1);
    REQUIRE(edit.ready);
    World& editWorld = *edit.world;

    auto level = editWorld.CreateLevel("SparksTryout");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto marker = editWorld.SpawnActor(MarkerType, params);
    REQUIRE(marker);
    REQUIRE(WriteInt(editWorld, marker.Value(), MarkerScoreId, AuthoredScore));
    REQUIRE(WriteInt(editWorld, marker.Value(), MarkerGainId, AuthoredGain));
    REQUIRE(WriteInt(editWorld, marker.Value(), MarkerSeededId, AuthoredSeeded));
    const Guid markerEntity = editWorld.GetEntityId(marker.Value());
    auto holder = editWorld.SpawnActorDeferred<world_fixture::SaveActor>(params);
    REQUIRE(holder);
    auto payload = editWorld.AddComponent<NativePayloadComponent>(holder.Value());
    REQUIRE(payload);
    REQUIRE(editWorld.With<NativePayloadComponent>(
        payload.Value(), [](NativePayloadComponent& value) noexcept {
            return value.payload.TryAppend(Span<const uint8>(Payload, sizeof(Payload))).IsOk();
        }));
    REQUIRE(editWorld.FinishSpawning(holder.Value()));
    const Guid holderEntity = editWorld.GetEntityId(holder.Value());
    REQUIRE(SyncLevelsForTryout(editWorld));

    TryoutLevelBody refused(allocator);
    CHECK(EncodeLevelForTryout(allocator, editWorld, level.Value(), nullptr, refused).Error() ==
          ErrorCode::WrongContext);
    CHECK(refused.bytes.IsEmpty() && refused.nativeNodes.IsEmpty());

    ScriptWorldRegistryBinder editBinder(allocator, &editHost.host, types.env.types,
                                         ScriptRegistryContext{});
    TryoutLevelBody body(allocator);
    REQUIRE(EncodeLevelForTryout(allocator, editWorld, level.Value(), &editBinder, body));
    CHECK(body.nativeNodes.Size() == 1);
    CHECK(!editBinder.IsBound());
    // 합류 host가 임시 Registry를 묶고 풀어도 편집 World 묶음은 그대로다.
    CHECK(editHost.host.Session().BoundWorld() == &editWorld);

    TryoutTypes tryoutTypes;
    REQUIRE(tryoutTypes.registered);
    OpenedHost tryoutHost(tryoutTypes.allocator, program.ListPath());
    REQUIRE(tryoutHost.ready);
    {
        BoundWorld tryout(tryoutTypes.allocator, tryoutTypes.types, tryoutHost.host,
                          WorldKind::Tryout, 2);
        REQUIRE(tryout.ready);
        World& tryoutWorld = *tryout.world;
        const uint32 levels = CountLevels(tryoutWorld);
        {
            TryoutLevelAdoption report;
            AssetDiagnosticCode code = AssetDiagnosticCode::CorruptPackage;
            auto prepared = PrepareTryoutLevel(tryoutTypes.allocator, tryoutWorld, body, nullptr,
                                               report, &code);
            CHECK(prepared.Error() == ErrorCode::WrongContext);
            CHECK(code == AssetDiagnosticCode::None);
        }

        CHECK(CountLevels(tryoutWorld) == levels);
        ScriptWorldRegistryBinder tryoutBinder(tryoutTypes.allocator, tryoutWorld);
        REQUIRE(tryoutBinder.Get() != nullptr);
        TryoutLevelAdoption report;
        AssetDiagnosticCode code = AssetDiagnosticCode::CorruptPackage;
        auto prepared = PrepareTryoutLevel(tryoutTypes.allocator, tryoutWorld, body,
                                           tryoutBinder.Get(), report, &code);
        REQUIRE(prepared);
        CHECK(code == AssetDiagnosticCode::None);
        CHECK(!tryoutBinder.IsBound());
        CHECK(tryoutHost.host.Session().BoundWorld() == &tryoutWorld);
        REQUIRE(AdoptPreparedTryoutLevel(tryoutWorld, Move(prepared.Value()), report));
        CHECK(CountLevels(tryoutWorld) == levels + 1);
        CHECK(report.nativeDataNodes == 1);
        CHECK(report.nativeDataError == ErrorCode::None);
        CHECK(MarkerIs(tryoutWorld, markerEntity, AuthoredScore, AuthoredGain, SeededInitial));
        CHECK(PayloadCarried(tryoutWorld, holderEntity));
    }

    // Warning: Sparks 객체 거절 둘(Encode·Prepare). Error: native 노드 확인·native 복사
    // 실패(Encode), 준비 실패 요약(Prepare).
    CHECK(LogCountsAre(logs, 5, 3));
}

} // namespace script_level_tryout_tests_file
