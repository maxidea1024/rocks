#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelBody.h>
#include <Object/ClassRef.h>
#include <Object/InstancedStruct.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/LevelScript.generated.h>
#include <World/LevelScript.h>
#include <World/Private/LevelGraphTestAccess.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldTestFixtures/LevelScriptFixture.generated.h>
#include <WorldTestFixtures/LevelScriptFixture.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 편입 전 본문 준비 시험이다(Docs/Design/WorldSettings 4.4절 1 — WT2): PrepareLevelBody가 Commit·
// 검사 뒤 World 생성 허가를 놓고 편입 전 Level을 PreparedLevel로 주며(예약하면 그 WorldSettings가
// 유효 것), AdoptPreparedLevel의 편입 결과가 AdoptLevelBody와 같고, 편입하지 않고 놓으면 GC가
// 회수한다. 쿠킹 본문 검사의 WorldSettings 위반은 CorruptData, 편집 World 수리는 없는 것을 만들고,
// 게임 World 수리는 InvalidArgument다(허가는 모두 놓인다). 레벨 스크립트는 배치 펼치기·참조
// 되살리기 뒤에 깨어난다(Docs/Design/LevelScript 11.5절 — 펼친 Actor가 먼저 켜진다). 레벨 스크립트
// 규칙 위반 본문은 쿠킹 본문 검사에서 CorruptData다(11.8절).
using namespace rocks;
using world_fixture::LevelScriptTrace;
using world_fixture::PlainLevelScript;
using world_fixture::SaveActor;
using world_fixture::SavePlacement;
using world_fixture::TraceActor;
using world_fixture::TraceLevelScript;
namespace level_prepared_tests_file {

namespace {

constexpr uint32 SourceActors = 2;

UniquePtr<World> MakeWorld(SystemAllocator& allocator, TypeRegistry& types, WorldKind kind,
                           uint64 context) noexcept {
    WorldDesc desc;
    desc.name = "LevelPrepared";
    desc.context = {0x4c505245ull, context};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    desc.kind = kind;
    auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
    if (!created || !created.Value()->Initialize()) {
        return UniquePtr<World>();
    }

    return Move(created.Value());
}

// kind World의 CreateLevel에 SaveActor SourceActors개를 두고 편집 구성으로 인코딩한다(편집 World면
// 0번 WorldSettings가 있고 게임 World면 없다).
bool EncodeSource(SystemAllocator& allocator, TypeRegistry& types, WorldKind kind,
                  LevelBodyEncodeResult& body) noexcept {
    UniquePtr<World> source = MakeWorld(allocator, types, kind, 1);
    if (source.Get() == nullptr) {
        return false;
    }

    auto level = source->CreateLevel("Map");
    if (!level) {
        return false;
    }

    SpawnParams params;
    params.level = level.Value();
    for (uint32 index = 0; index < SourceActors; ++index) {
        auto actor = source->SpawnActor<SaveActor>(params);
        if (!actor || !source->With<SaveActor>(actor.Value(), [index](SaveActor& value) noexcept {
                value.score = static_cast<int32>(index + 5);
            })) {
            return false;
        }
    }

    return EncodeLevelBody(allocator, source->Objects(), types, source->Access(), level.Value(),
                           LevelSaveConfig::Editor, body)
               .IsOk() &&
           source->Shutdown().IsOk();
}

// body를 world registry로 해석·검증한다.
Result<UniquePtr<WorldBodyStage>> Stage(SystemAllocator& allocator, TypeRegistry& types,
                                        World& world, const LevelBodyEncodeResult& body) noexcept {
    WorldBodyLoadOptions options;
    options.configuration = ClassDefaultsConfiguration::Editor;
    auto stage = BeginLevelBody(
        allocator, world.Objects(), types, world.Access(), body.bytes.View(),
        WorldBodyTables{body.description.types.View(), body.description.subobjects.View()},
        options);
    if (stage) {
        if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
            return Result<UniquePtr<WorldBodyStage>>::Failure(valid.Error());
        }
    }

    return stage;
}

bool IsAlive(World& world, ObjectHandle handle) noexcept {
    auto state = world.Objects().InspectLifecycle(world.Access(), handle);
    return state && state.Value() == ObjectLifecycle::Alive;
}

usize LevelCount(World& world) noexcept {
    usize count = 0;
    world.ForEachLevel([&](ObjectHandle) noexcept { ++count; });
    return count;
}

// level actors의 index번째다(없으면 null).
ObjectHandle ActorAt(World& world, ObjectHandle level, usize index) noexcept {
    auto found = world.With<Level>(level, [index](Level& value) noexcept {
        return index < value.Actors().Size() ? value.Actors()[index] : ObjectHandle{};
    });
    return found ? found.Value() : ObjectHandle{};
}

struct TypesScope {
    explicit TypesScope(SystemAllocator& allocator) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
    }

    ~TypesScope() {
        CHECK(modules.Unregister().IsOk());
    }

    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
};

// 배치 hook 기록이다: 부른 수, 그때 레벨 스크립트 상태, 펼친 Actor.
struct ScriptPlacementProbe {
    LevelScriptTrace* trace = nullptr;
    uint32 calls = 0;
    bool sawConstructed = false;
    ObjectHandle expanded;
};

// 원소마다 TraceActor 하나를 펼친다(지연 spawn으로 기록할 곳을 먼저 잇는다).
Result<uint32> SpawnTraceActors(World& world, ObjectHandle level, Span<const uint32> elements,
                                void* user) noexcept {
    ScriptPlacementProbe& probe = *static_cast<ScriptPlacementProbe*>(user);
    ++probe.calls;
    const ObjectHandle script = world.GetLevelScript(level);
    auto state = world.GetActorState(script);
    probe.sawConstructed = !script.IsNull() && state && state.Value() == ActorState::Constructed;
    uint32 failed = 0;
    for (usize index = 0; index < elements.Size(); ++index) {
        SpawnParams params;
        params.level = level;
        auto made = world.SpawnActorDeferred<TraceActor>(params);
        if (!made) {
            ++failed;
            continue;
        }

        (void)world.With<TraceActor>(
            made.Value(), [&](TraceActor& value) noexcept { value.trace = probe.trace; });
        if (!world.FinishSpawning(made.Value())) {
            ++failed;
            continue;
        }

        probe.expanded = made.Value();
    }

    return Result<uint32>::Success(failed);
}

// 편집 World의 CreateLevel에 TraceActor 하나·레벨 스크립트(TraceLevelScript)·배치 원소 하나를 두고
// 편집 구성으로 인코딩한다.
bool EncodeScriptSource(SystemAllocator& allocator, TypeRegistry& types,
                        LevelBodyEncodeResult& body) noexcept {
    UniquePtr<World> source = MakeWorld(allocator, types, WorldKind::Editor, 11);
    if (source.Get() == nullptr) {
        return false;
    }

    auto level = source->CreateLevel("Map");
    if (!level) {
        return false;
    }

    SpawnParams params;
    params.level = level.Value();
    if (!source->SpawnActor<TraceActor>(params) ||
        !source->SetLevelScript(level.Value(), ClassRef<LevelScript>::Of<TraceLevelScript>())) {
        return false;
    }

    InstancedStruct<> element;
    if (!element.Emplace<SavePlacement>(types, allocator)) {
        return false;
    }

    Array<InstancedStruct<>> placements(allocator);
    if (!placements.TryPushBack(Move(element)) ||
        !source->SetLevelPlacements(level.Value(), Move(placements))) {
        return false;
    }

    return EncodeLevelBody(allocator, source->Objects(), types, source->Access(), level.Value(),
                           LevelSaveConfig::Editor, body)
               .IsOk() &&
           source->Shutdown().IsOk();
}

// 편집 World의 CreateLevel에 레벨 스크립트(PlainLevelScript)를 두고 levelScript 필드를 비워 편집
// 구성으로 인코딩한다(편집 경로가 만들지 못하는 본문 — 필드가 null인데 레벨 스크립트가 하나, LD5).
bool EncodeUnnamedScriptSource(SystemAllocator& allocator, TypeRegistry& types,
                               LevelBodyEncodeResult& body) noexcept {
    UniquePtr<World> source = MakeWorld(allocator, types, WorldKind::Editor, 14);
    if (source.Get() == nullptr) {
        return false;
    }

    auto level = source->CreateLevel("Map");
    if (!level) {
        return false;
    }

    auto script =
        source->SetLevelScript(level.Value(), ClassRef<LevelScript>::Of<PlainLevelScript>());
    if (!script ||
        !detail::LevelGraphTestAccess::SetLevelScript(*source, level.Value(), ObjectHandle{})) {
        return false;
    }

    return EncodeLevelBody(allocator, source->Objects(), types, source->Access(), level.Value(),
                           LevelSaveConfig::Editor, body)
               .IsOk() &&
           source->Shutdown().IsOk();
}

} // namespace

// 준비 → 예약 → 편입: 준비는 편입 전 Level(장부 밖)을 주고 허가를 놓는다. 예약하면 그 Level의
// WorldSettings가 유효 것이고, AdoptPreparedLevel이 주 Level로 편입하며 수는 AdoptLevelBody의 것과
// 같다. 빈 PreparedLevel·다른 World는 InvalidArgument이고 그때 prepared는 그대로다.
TEST(LevelPackage_WorldSettingsPrepareThenAdopt) {
    SystemAllocator allocator;
    TypesScope scope(allocator);
    REQUIRE(scope.registered);
    TypeRegistry& types = scope.types;
    LevelBodyEncodeResult body(allocator);
    REQUIRE(EncodeSource(allocator, types, WorldKind::Editor, body));
    LevelAdoption direct;
    {
        UniquePtr<World> world = MakeWorld(allocator, types, WorldKind::Game, 2);
        REQUIRE(world.Get() != nullptr);
        auto stage = Stage(allocator, types, *world, body);
        REQUIRE(stage);
        auto adopted = AdoptLevelBody(allocator, *world, *stage.Value());
        REQUIRE(adopted);
        direct = adopted.Value();
        CHECK(direct.actors == SourceActors + 1);
        REQUIRE(world->Shutdown());
    }

    UniquePtr<World> world = MakeWorld(allocator, types, WorldKind::Game, 3);
    UniquePtr<World> other = MakeWorld(allocator, types, WorldKind::Game, 4);
    REQUIRE(world.Get() != nullptr && other.Get() != nullptr);
    const usize levels = LevelCount(*world);
    const ObjectHandle persistentSettings = world->WorldSettingsActor();
    {
        auto stage = Stage(allocator, types, *world, body);
        REQUIRE(stage);
        LevelAdoptOptions options;
        options.main = true;
        auto prepared = PrepareLevelBody(allocator, *world, *stage.Value(), Move(options));
        REQUIRE(prepared);
        stage.Value().Reset();
        PreparedLevel& value = prepared.Value();
        CHECK(value.IsValid() && value.IsMain() && value.Asset().IsNull());
        CHECK(!value.WorldSettingsRepair().Changed());
        const ObjectHandle level = value.Level();
        CHECK(!world->HasLevel(level) && LevelCount(*world) == levels);
        CHECK(world->ExternalCreationPermits() == 0);
        const ObjectHandle settings = ActorAt(*world, level, 0);
        REQUIRE(!settings.IsNull());
        CHECK(world->With<WorldSettings>(settings, [](WorldSettings&) noexcept {}));
        CHECK(world->WorldSettingsActor() == persistentSettings);
        REQUIRE(world->ReserveMainLevel(level));
        CHECK(world->WorldSettingsActor() == settings);

        CHECK(AdoptPreparedLevel(*other, Move(value)).Error() == ErrorCode::InvalidArgument);
        CHECK(value.IsValid());
        PreparedLevel empty(allocator);
        CHECK(AdoptPreparedLevel(*world, Move(empty)).Error() == ErrorCode::InvalidArgument);

        auto adopted = AdoptPreparedLevel(*world, Move(value));
        REQUIRE(adopted);
        CHECK(!value.IsValid());
        CHECK(adopted.Value().level == level && world->HasLevel(level));
        CHECK(world->MainLevel() == level);
        CHECK(world->LevelWorldSettings(level) == settings);
        CHECK(world->WorldSettingsActor() == settings);
        CHECK(adopted.Value().actors == direct.actors &&
              adopted.Value().failedActors == direct.failedActors &&
              adopted.Value().droppedEntries == direct.droppedEntries &&
              adopted.Value().failedPlacements == direct.failedPlacements &&
              adopted.Value().orphanedReferences == direct.orphanedReferences);
    }

    REQUIRE(world->Shutdown());
    REQUIRE(other->Shutdown());
}

// 편입하지 않고 PreparedLevel을 놓으면 Level과 그 Actor를 GC가 회수하고 World의 Level 목록은
// 그대로다. 준비가 허가를 놓았으므로 그 뒤 Shutdown은 Busy가 아니다.
TEST(LevelPackage_WorldSettingsPreparedDropReclaims) {
    SystemAllocator allocator;
    TypesScope scope(allocator);
    REQUIRE(scope.registered);
    TypeRegistry& types = scope.types;
    LevelBodyEncodeResult body(allocator);
    REQUIRE(EncodeSource(allocator, types, WorldKind::Editor, body));
    UniquePtr<World> world = MakeWorld(allocator, types, WorldKind::Game, 5);
    REQUIRE(world.Get() != nullptr);
    const usize levels = LevelCount(*world);
    ObjectHandle level;
    ObjectHandle settings;
    {
        auto stage = Stage(allocator, types, *world, body);
        REQUIRE(stage);
        auto prepared = PrepareLevelBody(allocator, *world, *stage.Value());
        REQUIRE(prepared);
        stage.Value().Reset();
        level = prepared.Value().Level();
        settings = ActorAt(*world, level, 0);
        REQUIRE(world->Objects().Collect(world->Access()));
        CHECK(IsAlive(*world, level) && IsAlive(*world, settings));
    }

    REQUIRE(world->Objects().Collect(world->Access()));
    CHECK(!IsAlive(*world, level) && !IsAlive(*world, settings));
    CHECK(LevelCount(*world) == levels && !world->HasLevel(level));
    CHECK(world->ExternalCreationPermits() == 0);
    REQUIRE(world->Shutdown());
}

// 주 예약한 PreparedLevel을 편입하지 않고 놓으면 그 예약이 풀린다: 유효 WorldSettings가 persistent
// 것으로 돌아오고 다음 맵의 예약이 된다. 이동 대입은 먼저 쥔 것의 예약을 풀고, 다른 Level의 예약은
// 건드리지 않는다.
TEST(LevelPackage_WorldSettingsPreparedDropReleasesReservation) {
    SystemAllocator allocator;
    TypesScope scope(allocator);
    REQUIRE(scope.registered);
    TypeRegistry& types = scope.types;
    LevelBodyEncodeResult body(allocator);
    REQUIRE(EncodeSource(allocator, types, WorldKind::Editor, body));
    UniquePtr<World> world = MakeWorld(allocator, types, WorldKind::Game, 9);
    REQUIRE(world.Get() != nullptr);
    const ObjectHandle persistent = world->WorldSettingsActor();
    REQUIRE(!persistent.IsNull());
    const auto prepare = [&](bool main) noexcept -> Result<PreparedLevel> {
        auto stage = Stage(allocator, types, *world, body);
        if (!stage) {
            return Result<PreparedLevel>::Failure(stage.Error());
        }

        LevelAdoptOptions options;
        options.main = main;
        return PrepareLevelBody(allocator, *world, *stage.Value(), Move(options));
    };

    // 소멸이 예약을 푼다.
    {
        auto prepared = prepare(true);
        REQUIRE(prepared);
        const ObjectHandle level = prepared.Value().Level();
        REQUIRE(world->ReserveMainLevel(level));
        CHECK(world->ReservedMainLevel() == level);
        CHECK(world->WorldSettingsActor() == ActorAt(*world, level, 0));
    }

    CHECK(world->ReservedMainLevel().IsNull());
    CHECK(world->WorldSettingsActor() == persistent);

    // 이동 대입은 먼저 쥔 것(예약한 first)의 예약을 풀고, 옮겨 온 second의 예약은 그대로 둔다.
    {
        auto first = prepare(true);
        auto second = prepare(true);
        REQUIRE(first && second);
        const ObjectHandle firstLevel = first.Value().Level();
        const ObjectHandle secondLevel = second.Value().Level();
        REQUIRE(world->ReserveMainLevel(firstLevel));
        first.Value() = Move(second.Value());
        CHECK(world->ReservedMainLevel().IsNull());
        CHECK(first.Value().Level() == secondLevel && !second.Value().IsValid());
        REQUIRE(world->ReserveMainLevel(secondLevel));
        // 빈 값의 소멸은 예약을 건드리지 않는다.
        second.Value() = PreparedLevel(allocator);
        CHECK(world->ReservedMainLevel() == secondLevel);
    }

    CHECK(world->ReservedMainLevel().IsNull() && world->WorldSettingsActor() == persistent);

    // 다른 Level의 예약은 놓아도 그대로다.
    {
        auto reserved = prepare(true);
        REQUIRE(reserved);
        const ObjectHandle level = reserved.Value().Level();
        REQUIRE(world->ReserveMainLevel(level));
        {
            auto other = prepare(false);
            REQUIRE(other);
        }

        CHECK(world->ReservedMainLevel() == level);
        auto adopted = AdoptPreparedLevel(*world, Move(reserved.Value()));
        REQUIRE(adopted);
        CHECK(world->MainLevel() == level && world->ReservedMainLevel().IsNull());
    }

    REQUIRE(world->Objects().Collect(world->Access()));
    CHECK(world->ExternalCreationPermits() == 0);
    REQUIRE(world->Shutdown());
}

// 검사 구성: WorldSettings 없는 본문(게임 World Level)은 쿠킹 본문 검사에서 CorruptData이고
// 편입하지 않는다. 편집 World 수리는 0번에 설정 클래스의 것을 만들어 준비하고 결과를 준다(편입하면
// 주 Level의 것이 유효). 게임 World 수리는 InvalidArgument다. 어느 경우든 허가는 놓인다.
TEST(LevelPackage_WorldSettingsPrepareChecks) {
    SystemAllocator allocator;
    TypesScope scope(allocator);
    REQUIRE(scope.registered);
    TypeRegistry& types = scope.types;
    LevelBodyEncodeResult body(allocator);
    REQUIRE(EncodeSource(allocator, types, WorldKind::Game, body));
    {
        UniquePtr<World> world = MakeWorld(allocator, types, WorldKind::Game, 6);
        REQUIRE(world.Get() != nullptr);
        const usize levels = LevelCount(*world);
        auto stage = Stage(allocator, types, *world, body);
        REQUIRE(stage);
        LevelBodyAdoptChecks checks;
        checks.cookedLoad = true;
        CHECK(PrepareLevelBody(allocator, *world, *stage.Value(), {}, checks).Error() ==
              ErrorCode::CorruptData);
        CHECK(world->ExternalCreationPermits() == 0 && LevelCount(*world) == levels);
        stage.Value().Reset();
        REQUIRE(world->Shutdown());
    }

    {
        UniquePtr<World> world = MakeWorld(allocator, types, WorldKind::Editor, 7);
        REQUIRE(world.Get() != nullptr);
        auto stage = Stage(allocator, types, *world, body);
        REQUIRE(stage);
        LevelBodyAdoptChecks checks;
        checks.repairWorldSettings = true;
        LevelAdoptOptions options;
        options.main = true;
        auto prepared = PrepareLevelBody(allocator, *world, *stage.Value(), Move(options), checks);
        REQUIRE(prepared);
        stage.Value().Reset();
        CHECK(world->ExternalCreationPermits() == 0);
        const LevelWorldSettingsRepair repair = prepared.Value().WorldSettingsRepair();
        CHECK(repair.created && repair.Changed() && repair.removed == 0 && !repair.movedToFront);
        const ObjectHandle level = prepared.Value().Level();
        const ObjectHandle settings = ActorAt(*world, level, 0);
        CHECK(world->With<WorldSettings>(settings, [](WorldSettings&) noexcept {}));
        auto adopted = AdoptPreparedLevel(*world, Move(prepared.Value()));
        REQUIRE(adopted);
        CHECK(adopted.Value().actors == SourceActors + 1);
        CHECK(world->WorldSettingsActor() == settings);
        REQUIRE(world->Shutdown());
    }

    {
        UniquePtr<World> world = MakeWorld(allocator, types, WorldKind::Game, 8);
        REQUIRE(world.Get() != nullptr);
        auto stage = Stage(allocator, types, *world, body);
        REQUIRE(stage);
        LevelBodyAdoptChecks checks;
        checks.repairWorldSettings = true;
        CHECK(PrepareLevelBody(allocator, *world, *stage.Value(), {}, checks).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(world->ExternalCreationPermits() == 0);
        stage.Value().Reset();
        REQUIRE(world->Shutdown());
    }
}

// AdoptPreparedLevel은 레벨 스크립트를 미뤄 편입하고 배치 펼치기·참조 되살리기 뒤에 깨운다: 배치
// hook 때 레벨 스크립트는 Constructed이고, 배치 Actor와 펼친 Actor가 모두 레벨 스크립트 OnAwake보다
// 먼저 켜지며, 레벨 스크립트 OnEnable은 그 둘을 켜진 것으로 본다. 편입 뒤 레벨 스크립트는
// Initialized다.
TEST(LevelPackage_LevelScriptWakesAfterPlacements) {
    SystemAllocator allocator;
    TypesScope scope(allocator);
    REQUIRE(scope.registered);
    TypeRegistry& types = scope.types;
    LevelBodyEncodeResult body(allocator);
    REQUIRE(EncodeScriptSource(allocator, types, body));
    UniquePtr<World> world = MakeWorld(allocator, types, WorldKind::Game, 12);
    REQUIRE(world.Get() != nullptr);
    REQUIRE(world->BeginPlay());
    LevelScriptTrace trace;
    ScriptPlacementProbe probe;
    probe.trace = &trace;
    LevelPlacementHooks hooks;
    hooks.spawn = &SpawnTraceActors;
    hooks.user = &probe;
    REQUIRE(world->BindLevelPlacementHooks(GeneratedType<SavePlacement>::Id(), hooks));
    {
        auto stage = Stage(allocator, types, *world, body);
        REQUIRE(stage);
        auto prepared = PrepareLevelBody(allocator, *world, *stage.Value());
        REQUIRE(prepared);
        stage.Value().Reset();
        const ObjectHandle level = prepared.Value().Level();
        // 0번은 WorldSettings, 1번은 배치 TraceActor, 2번은 레벨 스크립트다.
        const ObjectHandle placed = ActorAt(*world, level, 1);
        const ObjectHandle script = ActorAt(*world, level, 2);
        REQUIRE(world->With<TraceActor>(placed,
                                        [&](TraceActor& value) noexcept { value.trace = &trace; }));
        REQUIRE(world->With<TraceLevelScript>(
            script, [&](TraceLevelScript& value) noexcept { value.trace = &trace; }));

        auto adopted = AdoptPreparedLevel(*world, Move(prepared.Value()));
        REQUIRE(adopted);
        CHECK(adopted.Value().failedActors == 0 && adopted.Value().failedPlacements == 0);
        CHECK(world->GetLevelScript(level) == script);
        CHECK(probe.calls == 1 && probe.sawConstructed);
        REQUIRE(!probe.expanded.IsNull());
        const usize scriptAwake = trace.Find(script, LevelScriptTrace::Event::Awake);
        REQUIRE(scriptAwake != LevelScriptTrace::NotFound);
        CHECK(trace.Find(placed, LevelScriptTrace::Event::Enable) < scriptAwake);
        CHECK(trace.Find(probe.expanded, LevelScriptTrace::Event::Enable) < scriptAwake);
        auto seen = world->With<TraceLevelScript>(
            script, [](TraceLevelScript& value) noexcept { return value.enabledSeen; });
        CHECK(seen && seen.Value() == 2);
        auto state = world->GetActorState(script);
        CHECK(state && state.Value() == ActorState::Initialized);
    }

    REQUIRE(world->Shutdown());
}

// 쿠킹 본문 검사는 레벨 스크립트 규칙도 본다(Docs/Design/LevelScript 11.8절): levelScript 필드를
// 비운 본문(레벨 스크립트가 actors에 하나)은 CorruptData이고 World에 Level이 남지 않으며, 만든
// 객체는 GC가 회수하고 허가는 놓인다.
TEST(LevelPackage_LevelScriptCookedLoadRejects) {
    SystemAllocator allocator;
    TypesScope scope(allocator);
    REQUIRE(scope.registered);
    TypeRegistry& types = scope.types;
    LevelBodyEncodeResult body(allocator);
    REQUIRE(EncodeUnnamedScriptSource(allocator, types, body));
    UniquePtr<World> world = MakeWorld(allocator, types, WorldKind::Game, 13);
    REQUIRE(world.Get() != nullptr);
    const usize levels = LevelCount(*world);
    REQUIRE(world->Objects().Collect(world->Access()));
    const uint32 live = world->Objects().Stats().liveObjects;
    {
        auto stage = Stage(allocator, types, *world, body);
        REQUIRE(stage);
        LevelBodyAdoptChecks checks;
        checks.cookedLoad = true;
        CHECK(PrepareLevelBody(allocator, *world, *stage.Value(), {}, checks).Error() ==
              ErrorCode::CorruptData);
        stage.Value().Reset();
    }

    CHECK(world->ExternalCreationPermits() == 0 && LevelCount(*world) == levels);
    REQUIRE(world->Objects().Collect(world->Access()));
    CHECK(world->Objects().Stats().liveObjects == live);
    REQUIRE(world->Shutdown());
}

} // namespace level_prepared_tests_file
