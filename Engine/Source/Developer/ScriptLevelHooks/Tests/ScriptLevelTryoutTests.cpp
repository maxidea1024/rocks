#include "ScriptLevelTryoutScene.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Memory/SystemAllocator.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <ScriptGame/ScriptRegistryBinder.h>
#include <World/Actor.generated.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <string.h>

// Sparks 클래스 Actor 레벨의 Tryout 복사 끝단 시험이다(Docs/Design/LevelPackage/03-SaveLoad.ko.md
// 3.7절): 편집 host에 묶인 편집 World의 레벨(Marker와 native 편집 데이터 Actor)을 Encode하고,
// 편집과 다른 TypeRegistry(Tryout Engine — g2-D2)의 Tryout host가 묶은 Tryout World에
// Prepare·AdoptPrepared한다. 두 쪽 다 자기 TypeRegistry에 건 binder를
// 쓰고(Docs/Design/ScriptRuntime/ 54-EI11.ko.md 54.3절), binder가 없으면 WrongContext다.
using namespace rocks;
using namespace rocks::test::script_level_package;
using namespace rocks::test::script_level_tryout;
using rocks::test::script_world::Logs;
using world_fixture::NativePayloadComponent;

namespace script_level_tryout_tests_file {

namespace {

constexpr uint8 Payload[] = {0x4c, 0x50, 0x38};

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

// 편집: binder가 없으면 Encode가 WrongContext이고 본문이 빈다(native 노드 확인 다시 쓰기의 임시
// Registry가 Marker를 만들지 못한다). 셸 생성자 binder를 걸면 성공·native 노드 1·묶임이 풀린다.
// Tryout: binder가 없으면 Prepare가 WrongContext·진단 None·Level 없음, 게임 생성자 binder를 걸면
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
    CHECK(EncodeLevelForTryout(allocator, editWorld, level.Value(), refused).Error() ==
          ErrorCode::WrongContext);
    CHECK(refused.bytes.IsEmpty() && refused.nativeNodes.IsEmpty());

    ScriptRegistryBinder editBinder(allocator, types.env.types, ScriptRegistryContext{});
    REQUIRE(editBinder.Install());
    REQUIRE(editBinder.SetHost(&editHost.host));
    TryoutLevelBody body(allocator);
    REQUIRE(EncodeLevelForTryout(allocator, editWorld, level.Value(), body));
    CHECK(body.nativeNodes.Size() == 1);
    CHECK(editBinder.BoundCount() == 0);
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
            auto prepared =
                PrepareTryoutLevel(tryoutTypes.allocator, tryoutWorld, body, report, &code);
            CHECK(prepared.Error() == ErrorCode::WrongContext);
            CHECK(code == AssetDiagnosticCode::None);
        }

        CHECK(CountLevels(tryoutWorld) == levels);
        ScriptRegistryBinder tryoutBinder(tryoutTypes.allocator, tryoutTypes.types);
        REQUIRE(tryoutBinder.Install());
        REQUIRE(tryoutBinder.SetHost(&tryoutHost.host));
        TryoutLevelAdoption report;
        AssetDiagnosticCode code = AssetDiagnosticCode::CorruptPackage;
        auto prepared = PrepareTryoutLevel(tryoutTypes.allocator, tryoutWorld, body, report, &code);
        REQUIRE(prepared);
        CHECK(code == AssetDiagnosticCode::None);
        CHECK(tryoutBinder.BoundCount() == 0);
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
