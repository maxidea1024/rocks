#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <Object/EditorScriptScope.h>
#include <Object/EditorWriteObserver.h>
#include <Object/ObjectSlotHold.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/LevelSaveChecks.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <World/WorldSettingsClassResolve.h>
#include <WorldTestFixtures/WorldSettingsFixture.generated.h>
#include <WorldTestFixtures/WorldSettingsFixture.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <math.h>
#include <string.h>

// WorldSettings 시험이다(Docs/Design/WorldSettings 6.4절 WT1): persistent Level의 것, 주
// Level·예약· 유효 접근자와 이벤트, 편입 규칙, 편집 수리, 파괴 경로, 재생성, 편집·게임 CreateLevel.
// WT2: 새 레벨 본문의 WorldSettings(World::AddNewLevelWorldSettings·IsWorldSettingsClass)와 저장
// 검증 규칙(ValidateLevelForSave — 세 지점).
using namespace rocks;
namespace world_settings_tests_file {

namespace {

using world_fixture::AbstractWorldSettings;
using world_fixture::ArenaNightWorldSettings;
using world_fixture::ArenaWorldSettings;
using world_fixture::SettingsProbeActor;
using world_fixture::SettingsProbeWorldSettings;

constexpr double FrameSeconds = 1.0 / 60.0;

// "WorldSettings"가 든 Warning을 센다(Manual 모드 LogSystem에 붙여 Pump로 받는다).
class SettingsLogCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning && Contains(event.message, "WorldSettings")) {
            ++warnings;
            if (Contains(event.message, "fields not carried over")) {
                ++replaced;
            }
        }

        return Result<void>::Success();
    }

    static bool Contains(StringView text, const char* needle) noexcept {
        const usize length = strlen(needle);
        for (usize start = 0; start + length <= text.ByteCount(); ++start) {
            if (memcmp(text.Data() + start, needle, length) == 0) {
                return true;
            }
        }

        return false;
    }

    uint32 warnings = 0;
    uint32 replaced = 0;
};

// 진단을 받는 LogSystem이다(World보다 먼저 만들고 나중에 지운다).
struct SettingsLogCapture {
    SettingsLogCapture() noexcept : logs(allocator, Config()) {
        started = logs.Start().IsOk() && logs.AddSink(counter).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Warnings() noexcept {
        (void)logs.Pump();
        return counter.warnings;
    }

    SettingsLogCounter counter;
    SystemAllocator allocator;
    LogSystem logs;
    bool started = false;
};

// 유효 WorldSettings 이벤트 기록이다.
struct SettingsEvents {
    static void Record(void* owner, World&, ObjectHandle previous, ObjectHandle current) noexcept {
        auto* events = static_cast<SettingsEvents*>(owner);
        ++events->count;
        events->previous = previous;
        events->current = current;
    }

    uint32 count = 0;
    ObjectHandle previous;
    ObjectHandle current;
};

// 첫 알림 안에서 유효 것을 또 바꾸는 listener다(예약을 푼다). 그 안의 Shutdown·listener 추가가
// Busy인지도 적는다.
struct NestedEvents {
    static void Record(void* owner, World& world, ObjectHandle previous,
                       ObjectHandle current) noexcept {
        auto* events = static_cast<NestedEvents*>(owner);
        if (events->count++ == 0) {
            events->first = current;
            auto shut = world.Shutdown();
            events->shutdownBusy = !shut && shut.Error() == ErrorCode::Busy;
            auto added = world.AddWorldSettingsListener(&Record, nullptr);
            events->addBusy = !added && added.Error() == ErrorCode::Busy;
            world.ReleaseMainLevelReservation();
        }

        events->previous = previous;
        events->current = current;
    }

    uint32 count = 0;
    ObjectHandle first;
    ObjectHandle previous;
    ObjectHandle current;
    bool shutdownBusy = false;
    bool addBusy = false;
};

// 시험 World(world)와 레벨 그래프를 지을 게임 World(author)다. author에서 지은 Level을 저장해
// world registry로 읽으면 world의 편입 전 본문 Level이 된다.
struct SettingsFixture {
    explicit SettingsFixture(WorldKind kind = WorldKind::Game, TypeId settingsType = {}) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        world = MakeWorld("Settings", 1, kind, settingsType);
        author = MakeWorld("Author", 2, WorldKind::Game, {});
        ready = registered && world && author && author->Initialize().IsOk();
    }

    ~SettingsFixture() {
        world.Reset();
        if (author && author->State() != WorldState::Created) {
            CHECK(author->Shutdown().IsOk());
        }

        author.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    UniquePtr<World> MakeWorld(StringView name, uint64 context, WorldKind kind,
                               TypeId settingsType) noexcept {
        WorldDesc desc;
        desc.name = name;
        desc.context = {0x57534554ull, context};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
        desc.worldSettingsType = settingsType;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        return created ? Move(created.Value()) : UniquePtr<World>();
    }

    // author에 Level을 짓는다: 앞에 plain Actor leading개, WorldSettings형 Actor(settings의 형)들,
    // 뒤에 SettingsProbeActor 하나.
    ObjectHandle Author(Span<const TypeId> settings, uint32 leading = 0) noexcept {
        auto level = author->CreateLevel("Source");
        if (!level) {
            return {};
        }

        SpawnParams params;
        params.level = level.Value();
        for (uint32 index = 0; index < leading; ++index) {
            if (!author->SpawnActor<Actor>(params)) {
                return {};
            }
        }

        for (const TypeId type : settings) {
            if (!author->SpawnActor(type, params)) {
                return {};
            }
        }

        if (!author->SpawnActor<SettingsProbeActor>(params)) {
            return {};
        }

        return level.Value();
    }

    // author Level을 저장해 world registry로 읽는다(편입 전 — 장부 밖). repair가 있으면 같은 허가로
    // 편집 수리를 한다.
    Result<RootRef<Object>> Transfer(ObjectHandle source,
                                     Result<LevelWorldSettingsRepair>* repair = nullptr) noexcept {
        auto bytes = SaveObjectGraph(allocator, author->Objects(), author->Access(), source);
        if (!bytes) {
            return Result<RootRef<Object>>::Failure(bytes.Error());
        }

        auto permit = world->BeginExternalCreation();
        if (!permit) {
            return Result<RootRef<Object>>::Failure(permit.Error());
        }

        ObjectGraphLoadOptions options;
        options.worldOnlyCreationKey = permit.Value().CreationKey();
        auto loaded = LoadObjectGraph(allocator, world->Objects(), types, world->Access(),
                                      bytes.Value().View(), options);
        if (loaded && repair != nullptr) {
            *repair = world->RepairLevelWorldSettings(loaded.Value().Handle(), permit.Value());
        }

        return loaded;
    }

    // author에 지어 바로 옮긴다.
    Result<RootRef<Object>> Build(std::initializer_list<TypeId> settings,
                                  uint32 leading = 0) noexcept {
        const ObjectHandle source =
            Author(Span<const TypeId>(settings.begin(), settings.size()), leading);
        if (source.IsNull()) {
            return Result<RootRef<Object>>::Failure(ErrorCode::InvalidArgument);
        }

        return Transfer(source);
    }

    // level의 actors index번째다(없으면 null).
    ObjectHandle ActorAt(ObjectHandle level, usize index) noexcept {
        auto found = world->With<Level>(level, [index](Level& value) noexcept {
            return index < value.Actors().Size() ? value.Actors()[index] : ObjectHandle{};
        });
        return found ? found.Value() : ObjectHandle{};
    }

    usize ActorCount(ObjectHandle level) noexcept {
        auto found =
            world->With<Level>(level, [](Level& value) noexcept { return value.Actors().Size(); });
        return found ? found.Value() : 0;
    }

    // level actors에서 WorldSettingsProbe를 찾는다.
    ObjectHandle Probe(ObjectHandle level) noexcept {
        const usize count = ActorCount(level);
        for (usize index = 0; index < count; ++index) {
            const ObjectHandle actor = ActorAt(level, index);
            if (world->With<SettingsProbeActor>(actor, [](SettingsProbeActor&) noexcept {})) {
                return actor;
            }
        }

        return {};
    }

    template <class T>
    bool Is(ObjectHandle actor) noexcept {
        return world->With<T>(actor, [](T&) noexcept {}).IsOk();
    }

    static LevelAdoptOptions Main() noexcept {
        LevelAdoptOptions options;
        options.main = true;
        return options;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    bool ready = false;
    UniquePtr<World> world;
    UniquePtr<World> author;
};

// 옛 → 새 한 쌍의 재생성 옮김 표다.
struct RegenerationPair {
    static ObjectHandle Map(void* user, ObjectHandle old) noexcept {
        const auto* pair = static_cast<const RegenerationPair*>(user);
        return old == pair->from ? pair->to : old;
    }

    ObjectHandle from;
    ObjectHandle to;
};

// 알림 때 World가 맡은 killZ를 적는 listener다(listener가 새 값을 보는지).
struct KillZEvents {
    static void Record(void* owner, World& world, ObjectHandle, ObjectHandle) noexcept {
        auto* events = static_cast<KillZEvents*>(owner);
        ++events->count;
        events->seen = world.SettingsValues().killZ;
    }

    uint32 count = 0;
    double seen = 0.0;
};

// 유효 WorldSettings의 필드를 쓴다(쓰기만 — World가 다시 읽기 전에는 맡은 값이 그대로다).
template <class Write>
bool WriteSettings(World& world, Write&& write) noexcept {
    return world
        .WithWorldSettings<WorldSettings>(
            [&](WorldSettings& settings) noexcept { write(settings); })
        .IsOk();
}

// Tick 안(엔진 자리 ScriptInput)에서 killZ를 한 번 쓰고, 자리마다 맡은 killZ를 기록한다.
struct TickWrite {
    double killZ = 0.0;
    double seen = 0.0;
    bool wrote = false;
};

Result<void> WriteKillZInTick(World& world, const TickContext&, void* user) noexcept {
    auto& state = *static_cast<TickWrite*>(user);
    if (!state.wrote) {
        state.wrote = true;
        const double killZ = state.killZ;
        auto written = world.WithWorldSettings<WorldSettings>(
            [killZ](WorldSettings& settings) noexcept { settings.killZ = killZ; });
        if (!written) {
            return Result<void>::Failure(written.Error());
        }
    }

    state.seen = world.SettingsValues().killZ;
    return Result<void>::Success();
}

} // namespace

// persistent Level에 설정 클래스의 WorldSettings가 하나 생기고 맵 없는 World의 유효 것이다. 게임
// World에서도 Level actors 0번이고 Level 레코드 handle과 같다.
TEST(WorldSettings_PersistentLevelHasOne) {
    for (const WorldKind kind : {WorldKind::Game, WorldKind::Editor}) {
        SettingsFixture fixture(kind, ObjectTypeIdOf<ArenaWorldSettings>());
        REQUIRE(fixture.ready);
        World& world = *fixture.world;
        CHECK(world.WorldSettingsActor().IsNull());
        REQUIRE(world.Initialize());
        const ObjectHandle persistent = world.PersistentLevel();
        const ObjectHandle settings = world.LevelWorldSettings(persistent);
        REQUIRE(!settings.IsNull());
        CHECK(world.WorldSettingsActor() == settings);
        CHECK(fixture.ActorAt(persistent, 0) == settings);
        CHECK(fixture.ActorCount(persistent) == 1);
        CHECK(fixture.Is<ArenaWorldSettings>(settings));
        CHECK(world.MainLevel().IsNull());
        auto rounds = world.WithWorldSettings<ArenaWorldSettings>(
            [](ArenaWorldSettings& value) noexcept { return value.rounds; });
        CHECK(rounds && rounds.Value() == 3);
        CHECK(world
                  .WithWorldSettings<ArenaNightWorldSettings>(
                      [](ArenaNightWorldSettings&) noexcept {})
                  .Error() == ErrorCode::TypeMismatch);
#if ROCKS_WITH_EDITOR_DATA
        auto label = world.With<Actor>(settings, [](Actor& value) noexcept {
            return value.Label() == StringView("WorldSettings");
        });
        CHECK(label && label.Value());
        // label은 사용자·도구 편집으로 바꾸지 못한다(UE bActorLabelEditable = false). undo·복사는
        // 거치지 않는다. LabelFieldName은 도구 이름이라 실효 도구 이름으로 찾는다.
        Guid labelField{};
        for (const FieldSchema& schema : GeneratedType<Actor>::Schema().fields) {
            const Span<const char> name = EffectiveToolName(schema);
            if (StringView(name.Data(), name.Size()) == Actor::LabelFieldName) {
                labelField = schema.id;
            }
        }

        REQUIRE(labelField != Guid{});
        auto locked = world.With<WorldSettings>(settings, [&](WorldSettings& value) noexcept {
            return !value.CanEdit(EditQuery{labelField, PropertyPath{}, EditOrigin::User}) &&
                   !value.CanEdit(EditQuery{labelField, PropertyPath{}, EditOrigin::Tool}) &&
                   value.CanEdit(EditQuery{labelField, PropertyPath{}, EditOrigin::Undo});
        });
        CHECK(locked && locked.Value());
#endif
        REQUIRE(world.Shutdown());
        CHECK(world.WorldSettingsActor().IsNull());
    }

    // 클래스를 주지 않으면 WorldSettings다.
    SettingsFixture plain;
    REQUIRE(plain.ready);
    REQUIRE(plain.world->Initialize());
    const ObjectHandle settings = plain.world->WorldSettingsActor();
    CHECK(plain.Is<WorldSettings>(settings) && !plain.Is<ArenaWorldSettings>(settings));
    REQUIRE(plain.world->Shutdown());
}

// WorldDesc::worldSettingsType이 WorldSettings 파생이 아니거나 추상이면 Initialize가 실패한다.
TEST(WorldSettings_RejectsInvalidClass) {
    for (const TypeId type : {ObjectTypeIdOf<Actor>(), ObjectTypeIdOf<AbstractWorldSettings>(),
                              ObjectTypeIdOf<Level>()}) {
        SettingsFixture fixture(WorldKind::Game, type);
        REQUIRE(fixture.ready);
        CHECK(fixture.world->Initialize().Error() == ErrorCode::InvalidArgument);
        CHECK(fixture.world->WorldSettingsActor().IsNull());
    }
}

// 프로젝트 클래스 이름 해석(Engine·Strata 셸 공용 — RocksStrata 41.3절 4): 빈 이름·none은
// WorldSettings, 도구 이름은 그 클래스, 미등록 NotFound·파생 아님·클래스 아님·추상
// InvalidArgument와 원인 칸이다.
TEST(WorldSettings_ResolveClassText) {
    SettingsFixture fixture;
    REQUIRE(fixture.ready);
    TypeRegistry& types = fixture.types;
    for (const StringView empty : {StringView{}, StringView("none")}) {
        auto resolved = ResolveWorldSettingsClass(types, empty);
        REQUIRE(resolved);
        CHECK(resolved.Value() == ObjectTypeIdOf<WorldSettings>());
    }

    auto arena = ResolveWorldSettingsClass(types, "ArenaWorldSettings");
    REQUIRE(arena);
    CHECK(arena.Value() == ObjectTypeIdOf<ArenaWorldSettings>());
    // TypeId 글(36자 Guid 표기)도 받는다.
    StringBuilder<> typeText(fixture.allocator);
    REQUIRE(typeText.TryAppendFormat("{}", ObjectTypeIdOf<ArenaWorldSettings>()));
    auto byId = ResolveWorldSettingsClass(types, typeText.View());
    REQUIRE(byId);
    CHECK(byId.Value() == ObjectTypeIdOf<ArenaWorldSettings>());

    WorldSettingsClassFailure why{};
    CHECK(ResolveWorldSettingsClass(types, "NoSuchWorldSettings", &why).Error() ==
          ErrorCode::NotFound);
    CHECK(why.parse == ClassReferenceTextFailure::UnknownClass && !why.abstract);
    why = {};
    CHECK(ResolveWorldSettingsClass(types, "Actor", &why).Error() == ErrorCode::InvalidArgument);
    CHECK(why.parse == ClassReferenceTextFailure::NotDerived);
    why = {};
    CHECK(ResolveWorldSettingsClass(types, "Level", &why).Error() == ErrorCode::InvalidArgument);
    CHECK(why.parse == ClassReferenceTextFailure::NotDerived);
    why = {};
    CHECK(ResolveWorldSettingsClass(types, "AbstractWorldSettings", &why).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(why.abstract && why.parse == ClassReferenceTextFailure::None);
    CHECK(StringView(WorldSettingsClassFailureReason(why)).Contains("abstract"));
}

// 주 편입은 유효 것을 맵의 것으로 바꾸고 이벤트를 한 번 낸다. 둘째 주 편입은 AlreadyExists, 하위
// 레벨 편입은 유효를 바꾸지 않는다. 주 Level 파괴는 요청 즉시 persistent 것으로 돌아오고(이벤트),
// 회수 전에 새 주 편입이 된다. 주 편입은 WorldSettings를 먼저 생성 마친다(OnAwake가 맵의 것을
// 본다).
TEST(WorldSettings_MainLevelSwitchesEffective) {
    SettingsFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    SettingsEvents events;
    REQUIRE(world.AddWorldSettingsListener(&SettingsEvents::Record, &events));
    CHECK(world.AddWorldSettingsListener(&SettingsEvents::Record, &events).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(world.AddWorldSettingsListener(nullptr, &events).Error() == ErrorCode::InvalidArgument);
    const ObjectHandle persistentSettings = world.WorldSettingsActor();

    auto map = fixture.Build({ObjectTypeIdOf<ArenaWorldSettings>()});
    REQUIRE(map);
    const ObjectHandle mapLevel = map.Value().Handle();
    const ObjectHandle mapSettings = fixture.ActorAt(mapLevel, 0);
    auto adopted = world.AdoptLevel(Move(map.Value()), SettingsFixture::Main());
    REQUIRE(adopted);
    CHECK(world.MainLevel() == mapLevel);
    CHECK(world.LevelWorldSettings(mapLevel) == mapSettings);
    CHECK(world.WorldSettingsActor() == mapSettings);
    CHECK(events.count == 1);
    CHECK(events.previous == persistentSettings && events.current == mapSettings);
    // 같은 묶음의 다른 Actor OnAwake에서 이미 맵의 것이다.
    const ObjectHandle probe = fixture.Probe(mapLevel);
    auto seen = world.With<SettingsProbeActor>(
        probe, [](SettingsProbeActor& value) noexcept { return value.awakeSettings; });
    CHECK(seen && seen.Value() == mapSettings);

    // 둘째 주 편입.
    auto second = fixture.Build({ObjectTypeIdOf<WorldSettings>()});
    REQUIRE(second);
    CHECK(world.AdoptLevel(Move(second.Value()), SettingsFixture::Main()).Error() ==
          ErrorCode::AlreadyExists);

    // 하위 레벨: WorldSettings가 있으면 기록만, 없으면 null. 유효는 그대로다.
    auto sub = fixture.Build({ObjectTypeIdOf<WorldSettings>()});
    auto bare = fixture.Build({});
    REQUIRE(sub && bare);
    const ObjectHandle subLevel = sub.Value().Handle();
    const ObjectHandle subSettings = fixture.ActorAt(subLevel, 0);
    const ObjectHandle bareLevel = bare.Value().Handle();
    REQUIRE(world.AdoptLevel(Move(sub.Value())));
    REQUIRE(world.AdoptLevel(Move(bare.Value())));
    CHECK(world.LevelWorldSettings(subLevel) == subSettings);
    CHECK(world.LevelWorldSettings(bareLevel).IsNull());
    CHECK(world.WorldSettingsActor() == mapSettings);
    CHECK(events.count == 1);

    // 주 Level 파괴 요청: 즉시 persistent 것으로 돌아온다.
    REQUIRE(world.DestroyLevel(mapLevel));
    CHECK(world.MainLevel().IsNull());
    CHECK(world.WorldSettingsActor() == persistentSettings);
    CHECK(events.count == 2);
    CHECK(events.previous == mapSettings && events.current == persistentSettings);

    // 회수 전 새 주 편입.
    auto next = fixture.Build({ObjectTypeIdOf<WorldSettings>()});
    REQUIRE(next);
    const ObjectHandle nextLevel = next.Value().Handle();
    REQUIRE(world.AdoptLevel(Move(next.Value()), SettingsFixture::Main()));
    CHECK(world.MainLevel() == nextLevel);
    CHECK(events.count == 3);
    REQUIRE(world.Settle());
    CHECK(world.WorldSettingsActor() == world.LevelWorldSettings(nextLevel));

    REQUIRE(world.RemoveWorldSettingsListener(&SettingsEvents::Record, &events));
    CHECK(world.RemoveWorldSettingsListener(&SettingsEvents::Record, &events).Error() ==
          ErrorCode::NotFound);
    REQUIRE(world.Shutdown());
    CHECK(events.count == 3);
}

// 편입 규칙: WorldSettings가 둘 이상인 Level은 InvalidArgument(아무것도 바꾸지 않음), 없는 Level의
// 주 편입은 InvalidArgument다.
TEST(WorldSettings_AdoptionRules) {
    SettingsFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle persistentSettings = world.WorldSettingsActor();

    auto twice = fixture.Build({ObjectTypeIdOf<WorldSettings>(), ObjectTypeIdOf<WorldSettings>()});
    REQUIRE(twice);
    const ObjectHandle twiceLevel = twice.Value().Handle();
    CHECK(world.AdoptLevel(Move(twice.Value())).Error() == ErrorCode::InvalidArgument);
    CHECK(world.LevelWorldSettings(twiceLevel).IsNull());
    CHECK(world.MainLevel().IsNull());

    auto none = fixture.Build({});
    REQUIRE(none);
    CHECK(world.AdoptLevel(Move(none.Value()), SettingsFixture::Main()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(world.MainLevel().IsNull());
    CHECK(world.WorldSettingsActor() == persistentSettings);
    REQUIRE(world.Shutdown());
}

// 예약: 유효가 예약 Level의 것이고(이벤트), 주 편입이 풀며(이벤트 없음), 해제·편입 실패가
// 되돌린다(이벤트). 예약 중 다른 주 편입·둘째 예약은 AlreadyExists, WorldSettings가 하나가 아닌
// Level 예약은 InvalidArgument다.
TEST(WorldSettings_Reservation) {
    SettingsFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    SettingsEvents events;
    REQUIRE(world.AddWorldSettingsListener(&SettingsEvents::Record, &events));
    const ObjectHandle persistentSettings = world.WorldSettingsActor();

    auto none = fixture.Build({});
    auto twice = fixture.Build({ObjectTypeIdOf<WorldSettings>(), ObjectTypeIdOf<WorldSettings>()});
    REQUIRE(none && twice);
    CHECK(world.ReserveMainLevel(none.Value().Handle()).Error() == ErrorCode::InvalidArgument);
    CHECK(world.ReserveMainLevel(twice.Value().Handle()).Error() == ErrorCode::InvalidArgument);
    CHECK(world.ReserveMainLevel(world.PersistentLevel()).Error() == ErrorCode::InvalidArgument);
    CHECK(events.count == 0);

    auto map = fixture.Build({ObjectTypeIdOf<ArenaWorldSettings>()});
    auto other = fixture.Build({ObjectTypeIdOf<WorldSettings>()});
    REQUIRE(map && other);
    const ObjectHandle mapLevel = map.Value().Handle();
    const ObjectHandle mapSettings = fixture.ActorAt(mapLevel, 0);
    REQUIRE(world.ReserveMainLevel(mapLevel));
    CHECK(world.WorldSettingsActor() == mapSettings);
    CHECK(events.count == 1 && events.current == mapSettings);
    CHECK(world.ReserveMainLevel(other.Value().Handle()).Error() == ErrorCode::AlreadyExists);

    // 해제 → 되돌아옴.
    world.ReleaseMainLevelReservation();
    CHECK(world.WorldSettingsActor() == persistentSettings);
    CHECK(events.count == 2 && events.current == persistentSettings);
    world.ReleaseMainLevelReservation();
    CHECK(events.count == 2);

    // 예약 중 다른 Level의 주 편입은 AlreadyExists(예약은 남는다).
    REQUIRE(world.ReserveMainLevel(mapLevel));
    CHECK(events.count == 3);
    CHECK(world.AdoptLevel(Move(other.Value()), SettingsFixture::Main()).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(world.WorldSettingsActor() == mapSettings);

    // 예약한 Level의 주 편입이 예약을 푼다(유효가 같아 이벤트 없음).
    REQUIRE(world.AdoptLevel(Move(map.Value()), SettingsFixture::Main()));
    CHECK(world.MainLevel() == mapLevel);
    CHECK(world.WorldSettingsActor() == mapSettings);
    CHECK(events.count == 3);
    auto again = fixture.Build({ObjectTypeIdOf<WorldSettings>()});
    REQUIRE(again);
    CHECK(world.ReserveMainLevel(again.Value().Handle()).Error() == ErrorCode::AlreadyExists);
    // 편입하지 않은 Level root를 놓아야 registry를 닫을 수 있다.
    none.Value().Reset();
    twice.Value().Reset();
    other.Value().Reset();
    again.Value().Reset();
    REQUIRE(world.Shutdown());
}

// 예약한 Level의 편입이 실패하면 예약이 풀리고 유효가 되돌아온다(이벤트).
TEST(WorldSettings_ReservationReleasedOnAdoptionFailure) {
    SettingsFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    SettingsEvents events;
    REQUIRE(world.AddWorldSettingsListener(&SettingsEvents::Record, &events));
    const ObjectHandle persistentSettings = world.WorldSettingsActor();
    auto map = fixture.Build({ObjectTypeIdOf<WorldSettings>()});
    REQUIRE(map);
    REQUIRE(world.ReserveMainLevel(map.Value().Handle()));
    CHECK(events.count == 1);
    // 예약한 Level을 주 아닌 편입으로 넣으면 거부된다.
    CHECK(world.AdoptLevel(Move(map.Value())).Error() == ErrorCode::InvalidArgument);
    CHECK(world.WorldSettingsActor() == persistentSettings);
    CHECK(events.count == 2 && events.current == persistentSettings);
    CHECK(world.MainLevel().IsNull());
    REQUIRE(world.Shutdown());
}

// 실행 취소로 기록하는 에디터 버튼 호출은 Level을 편입하지 못한다(Docs/Design/ScriptRuntime/
// 55-EI13.ko.md 13b-D10). 다른 실패와 같이 예약이 풀린다.
TEST(WorldSettings_EditorButtonAdoptionReleasesReservation) {
    class Observer final : public EditorWriteObserver {
    public:
        Result<void> OnBeforeWrite(ObjectHandle, EditorWriteCertainty) noexcept override {
            return Result<void>::Success();
        }
    };

    SettingsFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle persistentSettings = world.WorldSettingsActor();
    auto map = fixture.Build({ObjectTypeIdOf<WorldSettings>()});
    REQUIRE(map);
    REQUIRE(world.ReserveMainLevel(map.Value().Handle()));
    CHECK(world.WorldSettingsActor() != persistentSettings);
    Observer observer;
    {
        EditorScriptScope scope(world.Objects(), observer);
        CHECK(world.AdoptLevel(Move(map.Value()), SettingsFixture::Main()).Error() ==
              ErrorCode::Unsupported);
        CHECK(EditorScriptScope::Failure(world.Objects()) == ErrorCode::Unsupported);
    }

    CHECK(world.ReservedMainLevel().IsNull());
    CHECK(world.WorldSettingsActor() == persistentSettings);
    CHECK(world.MainLevel().IsNull());
    REQUIRE(world.Shutdown());
}

// 편집 수리 넷: 없음(만듦·새 Guid·label), 여럿(첫 것만), 0번 아님(옮김), 클래스 다름(FieldId로
// 값을 옮기고 Guid·label 이어받음·버린 필드 수). 고칠 때마다 Warning이고 지운 것은 레코드·
// FinishSpawning을 받지 않는다.
TEST(WorldSettings_RepairLevel) {
    SettingsLogCapture capture;
    REQUIRE(capture.started);
    LogInstallScope installed(capture.logs);
    SettingsFixture fixture(WorldKind::Editor, ObjectTypeIdOf<ArenaWorldSettings>());
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    uint32 warnings = capture.Warnings();

    // 없음.
    {
        const ObjectHandle source = fixture.Author(Span<const TypeId>(), 1);
        REQUIRE(!source.IsNull());
        Result<LevelWorldSettingsRepair> repair =
            Result<LevelWorldSettingsRepair>::Failure(ErrorCode::None);
        auto loaded = fixture.Transfer(source, &repair);
        REQUIRE(loaded && repair);
        CHECK(repair.Value().created && repair.Value().Changed());
        CHECK(!repair.Value().replacedClass && !repair.Value().movedToFront);
        CHECK(repair.Value().removed == 0);
        const ObjectHandle level = loaded.Value().Handle();
        const ObjectHandle made = fixture.ActorAt(level, 0);
        CHECK(fixture.Is<ArenaWorldSettings>(made));
        CHECK(fixture.ActorCount(level) == 3);
        auto guid =
            world.With<Actor>(made, [](Actor& value) noexcept { return value.GetEntityGuid(); });
        CHECK(guid && !(guid.Value() == Guid{}));
#if ROCKS_WITH_EDITOR_DATA
        auto label = world.With<Actor>(made, [](Actor& value) noexcept {
            return value.Label() == StringView("WorldSettings");
        });
        CHECK(label && label.Value());
#endif
        CHECK(capture.Warnings() == warnings + 1);
        warnings = capture.Warnings();
        auto adopted = world.AdoptLevel(Move(loaded.Value()), SettingsFixture::Main());
        REQUIRE(adopted);
        CHECK(world.WorldSettingsActor() == made);
        CHECK(world.DestroyLevel(level));
    }

    // 여럿 — 첫 것만 남는다. 지운 것은 레코드가 없다.
    {
        const TypeId two[] = {ObjectTypeIdOf<ArenaWorldSettings>(),
                              ObjectTypeIdOf<ArenaWorldSettings>()};
        const ObjectHandle source = fixture.Author(Span<const TypeId>(two, 2));
        REQUIRE(!source.IsNull());
        Result<LevelWorldSettingsRepair> repair =
            Result<LevelWorldSettingsRepair>::Failure(ErrorCode::None);
        auto loaded = fixture.Transfer(source, &repair);
        REQUIRE(loaded && repair);
        CHECK(repair.Value().removed == 1 && !repair.Value().created);
        CHECK(!repair.Value().movedToFront && !repair.Value().replacedClass);
        const ObjectHandle level = loaded.Value().Handle();
        CHECK(fixture.ActorCount(level) == 2);
        const ObjectHandle kept = fixture.ActorAt(level, 0);
        CHECK(capture.Warnings() == warnings + 1);
        warnings = capture.Warnings();
        auto adopted = world.AdoptLevel(Move(loaded.Value()));
        REQUIRE(adopted);
        CHECK(adopted.Value().actors == 2);
        CHECK(world.LevelWorldSettings(level) == kept);
        CHECK(world.GetActorState(kept).Value() == ActorState::Initialized);
    }

    // 0번 아님 — 옮기기만 한다.
    {
        const TypeId one[] = {ObjectTypeIdOf<ArenaWorldSettings>()};
        const ObjectHandle source = fixture.Author(Span<const TypeId>(one, 1), 2);
        REQUIRE(!source.IsNull());
        Result<LevelWorldSettingsRepair> repair =
            Result<LevelWorldSettingsRepair>::Failure(ErrorCode::None);
        auto loaded = fixture.Transfer(source, &repair);
        REQUIRE(loaded && repair);
        CHECK(repair.Value().movedToFront && repair.Value().Changed());
        CHECK(!repair.Value().created && !repair.Value().replacedClass);
        CHECK(repair.Value().removed == 0);
        const ObjectHandle level = loaded.Value().Handle();
        CHECK(fixture.Is<ArenaWorldSettings>(fixture.ActorAt(level, 0)));
        CHECK(fixture.ActorCount(level) == 4);
        CHECK(capture.Warnings() == warnings);
    }

    // 클래스 다름 — rounds는 옮기고 moonlight는 버린다. Guid·label을 이어받는다.
    {
        auto source = fixture.author->CreateLevel("Night");
        REQUIRE(source);
        SpawnParams params;
        params.level = source.Value();
        auto night = fixture.author->SpawnActor<ArenaNightWorldSettings>(params);
        REQUIRE(night);
        const auto fillSettings = [](ArenaNightWorldSettings& value) noexcept {
            value.rounds = 7;
            value.moonlight = 0.5f;
#if ROCKS_WITH_EDITOR_DATA
            return value.SetLabel("Night Settings");
#else
            return Result<void>::Success();
#endif
        };
        REQUIRE(fixture.author->With<ArenaNightWorldSettings>(night.Value(), fillSettings));
        const Guid guid =
            fixture.author
                ->With<Actor>(night.Value(),
                              [](Actor& value) noexcept { return value.GetEntityGuid(); })
                .Value();
        Result<LevelWorldSettingsRepair> repair =
            Result<LevelWorldSettingsRepair>::Failure(ErrorCode::None);
        auto loaded = fixture.Transfer(source.Value(), &repair);
        REQUIRE(loaded && repair);
#if ROCKS_WITH_EDITOR_DATA
        CHECK(repair.Value().replacedClass && repair.Value().droppedFields == 1);
        const ObjectHandle level = loaded.Value().Handle();
        const ObjectHandle replaced = fixture.ActorAt(level, 0);
        CHECK(fixture.Is<ArenaWorldSettings>(replaced));
        CHECK(!fixture.Is<ArenaNightWorldSettings>(replaced));
        auto carried =
            world.With<ArenaWorldSettings>(replaced, [&](ArenaWorldSettings& value) noexcept {
                return value.rounds == 7 && value.GetEntityGuid() == guid &&
                       value.Label() == StringView("Night Settings");
            });
        CHECK(carried && carried.Value());
        CHECK(capture.Warnings() == warnings + 1);
        CHECK(capture.counter.replaced == 1);
        warnings = capture.Warnings();
#else
        CHECK(repair.Error() == ErrorCode::Unsupported);
        (void)guid;
#endif
    }

    // 고칠 것이 없으면 Changed가 거짓이고 Warning이 없다.
    {
        const TypeId one[] = {ObjectTypeIdOf<ArenaWorldSettings>()};
        const ObjectHandle source = fixture.Author(Span<const TypeId>(one, 1));
        REQUIRE(!source.IsNull());
        warnings = capture.Warnings();
        Result<LevelWorldSettingsRepair> repair =
            Result<LevelWorldSettingsRepair>::Failure(ErrorCode::None);
        auto loaded = fixture.Transfer(source, &repair);
        REQUIRE(loaded && repair);
        CHECK(!repair.Value().Changed());
        CHECK(capture.Warnings() == warnings);
    }

    REQUIRE(world.Shutdown());
}

// 수리 거부: 게임 World·장부에 있는 Level·다른 World의 허가.
TEST(WorldSettings_RepairRefusals) {
    SettingsFixture game;
    REQUIRE(game.ready);
    REQUIRE(game.world->Initialize());
    {
        auto loaded = game.Build({});
        REQUIRE(loaded);
        auto permit = game.world->BeginExternalCreation();
        REQUIRE(permit);
        CHECK(
            game.world->RepairLevelWorldSettings(loaded.Value().Handle(), permit.Value()).Error() ==
            ErrorCode::InvalidArgument);
    }
    REQUIRE(game.world->Shutdown());

    SettingsFixture editor(WorldKind::Editor);
    REQUIRE(editor.ready);
    REQUIRE(editor.world->Initialize());
    {
        auto loaded = editor.Build({});
        REQUIRE(loaded);
        auto permit = editor.world->BeginExternalCreation();
        REQUIRE(permit);
        CHECK(
            editor.world->RepairLevelWorldSettings(editor.world->PersistentLevel(), permit.Value())
                .Error() == ErrorCode::InvalidArgument);
        auto foreign = editor.author->BeginExternalCreation();
        REQUIRE(foreign);
        CHECK(editor.world->RepairLevelWorldSettings(loaded.Value().Handle(), foreign.Value())
                  .Error() == ErrorCode::WrongContext);
    }
    REQUIRE(editor.world->Shutdown());
}

// 파괴 경로: DestroyActor·DestroyActor(hold)는 거부, 편집 CreateLevel의 것은 DestroyLevel이 함께
// 정리한다.
TEST(WorldSettings_DestroyPaths) {
    SettingsFixture fixture(WorldKind::Editor);
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle settings = world.WorldSettingsActor();
    CHECK(world.DestroyActor(settings).Error() == ErrorCode::InvalidArgument);
    ObjectSlotHold hold;
    CHECK(world.DestroyActor(settings, hold).Error() == ErrorCode::InvalidArgument);
    REQUIRE(world.Settle());
    CHECK(world.WorldSettingsActor() == settings);
    CHECK(world.GetActorState(settings).Value() == ActorState::Initialized);

    // 편집 CreateLevel은 0번에 하나를 두고, DestroyLevel이 함께 정리한다.
    auto level = world.CreateLevel("Sub");
    REQUIRE(level);
    const ObjectHandle subSettings = world.LevelWorldSettings(level.Value());
    REQUIRE(!subSettings.IsNull());
    CHECK(fixture.ActorAt(level.Value(), 0) == subSettings);
    CHECK(fixture.Is<WorldSettings>(subSettings));
    CHECK(world.DestroyActor(subSettings).Error() == ErrorCode::InvalidArgument);
    REQUIRE(world.DestroyLevel(level.Value()));
    REQUIRE(world.Settle());
    CHECK(!world.GetActorState(subSettings));
    REQUIRE(world.Shutdown());
}

// 전체 정리(EndPlay)는 다른 Actor → 주 Level의 WorldSettings → persistent 것 순서다: 배치 Actor의
// OnDestroy는 맵의 것을, 맵 WorldSettings의 OnDestroy는 persistent 것을 본다. 정리 중에는 알리지
// 않고, 끝나면 유효 것은 null이다.
TEST(WorldSettings_TeardownOrder) {
    SettingsFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    const ObjectHandle persistentSettings = world.WorldSettingsActor();
    auto map = fixture.Build({ObjectTypeIdOf<SettingsProbeWorldSettings>()});
    REQUIRE(map);
    const ObjectHandle mapLevel = map.Value().Handle();
    const ObjectHandle mapSettings = fixture.ActorAt(mapLevel, 0);
    const ObjectHandle probe = fixture.Probe(mapLevel);
    REQUIRE(world.AdoptLevel(Move(map.Value()), SettingsFixture::Main()));
    REQUIRE(world.WorldSettingsActor() == mapSettings);
    ObjectHandle probeSaw;
    ObjectHandle settingsSaw;
    REQUIRE(world.With<SettingsProbeActor>(
        probe, [&probeSaw](SettingsProbeActor& value) noexcept { value.destroySink = &probeSaw; }));
    REQUIRE(world.With<SettingsProbeWorldSettings>(
        mapSettings, [&settingsSaw](SettingsProbeWorldSettings& value) noexcept {
            value.destroySink = &settingsSaw;
        }));
    SettingsEvents events;
    REQUIRE(world.AddWorldSettingsListener(&SettingsEvents::Record, &events));
    REQUIRE(world.EndPlay(EndPlayReason::Quit));
    CHECK(probeSaw == mapSettings);
    CHECK(settingsSaw == persistentSettings);
    CHECK(world.WorldSettingsActor().IsNull());
    CHECK(events.count == 0);
    REQUIRE(world.Shutdown());
}

// 알리는 도중 listener가 유효 것을 또 바꾸면 바깥 알림이 끝난 뒤 바뀐 것을 한 번 더 알린다.
// listener는 hook 범위라 그 안의 Shutdown과 listener 추가는 Busy다.
TEST(WorldSettings_NestedChangeNotifiesAgain) {
    SettingsFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle persistentSettings = world.WorldSettingsActor();
    auto map = fixture.Build({ObjectTypeIdOf<WorldSettings>()});
    REQUIRE(map);
    const ObjectHandle mapSettings = fixture.ActorAt(map.Value().Handle(), 0);
    NestedEvents events;
    REQUIRE(world.AddWorldSettingsListener(&NestedEvents::Record, &events));
    REQUIRE(world.ReserveMainLevel(map.Value().Handle()));
    CHECK(events.count == 2);
    CHECK(events.first == mapSettings);
    CHECK(events.previous == mapSettings && events.current == persistentSettings);
    CHECK(events.shutdownBusy);
    CHECK(events.addBusy);
    CHECK(world.WorldSettingsActor() == persistentSettings);
    CHECK(world.State() == WorldState::Initialized);
    map.Value().Reset();
    REQUIRE(world.Shutdown());
}

// 게임 World의 CreateLevel은 WorldSettings를 두지 않는다.
TEST(WorldSettings_GameCreateLevelHasNone) {
    SettingsFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Sub");
    REQUIRE(level);
    CHECK(world.LevelWorldSettings(level.Value()).IsNull());
    CHECK(fixture.ActorCount(level.Value()) == 0);
    REQUIRE(world.Shutdown());
}

// 재생성: 끝낸 WorldSettings 자리를 새 Actor가 채우면 Level 레코드 handle이 새 것이고 0번이며
// 이벤트는 한 번이다. 다른 클래스(WorldSettings 파생 아님)로는 채울 수 없고, 채우지 못하고 놓으면
// 유효가 다음 순위로 바뀐다(이벤트).
TEST(WorldSettings_RegenerationKeepsLevelHandle) {
    for (const WorldKind kind : {WorldKind::Game, WorldKind::Editor}) {
        SettingsFixture fixture(kind);
        REQUIRE(fixture.ready);
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        const ObjectHandle persistent = world.PersistentLevel();
        REQUIRE(world.SpawnActor<Actor>());
        SettingsEvents events;
        REQUIRE(world.AddWorldSettingsListener(&SettingsEvents::Record, &events));
        const ObjectHandle old = world.WorldSettingsActor();
        ActorRegenerationRecord record(fixture.allocator);
        REQUIRE(world.CaptureActorRegeneration(old, record));
        REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(&old, 1)));
        CHECK(world.LevelWorldSettings(persistent).IsNull());
        CHECK(world.SpawnActorForRegeneration(ObjectTypeIdOf<Actor>(), record).Error() ==
              ErrorCode::InvalidArgument);
        auto fresh = world.SpawnActorForRegeneration(ObjectTypeIdOf<ArenaWorldSettings>(), record);
        REQUIRE(fresh);
        CHECK(world.LevelWorldSettings(persistent) == fresh.Value());
        CHECK(fixture.ActorAt(persistent, 0) == fresh.Value());
        RegenerationPair pair{old, fresh.Value()};
        REQUIRE(world.RestoreActorRegeneration(fresh.Value(), record, &RegenerationPair::Map, &pair,
                                               nullptr));
        REQUIRE(world.FinishSpawning(fresh.Value()));
        REQUIRE(world.RemapRegeneratedHandles(&RegenerationPair::Map, &pair));
        world.ReleaseRegenerationSlot(old);
        CHECK(world.WorldSettingsActor() == fresh.Value());
        CHECK(events.count == 1);
        CHECK(events.previous == old && events.current == fresh.Value());
        CHECK(world.DestroyActor(fresh.Value()).Error() == ErrorCode::InvalidArgument);
        REQUIRE(world.Shutdown());
    }

    // 주 Level의 것을 다시 만들지 못하면 persistent 것으로 돌아온다.
    SettingsFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto map = fixture.Build({ObjectTypeIdOf<WorldSettings>()});
    REQUIRE(map);
    const ObjectHandle mapLevel = map.Value().Handle();
    REQUIRE(world.AdoptLevel(Move(map.Value()), SettingsFixture::Main()));
    SettingsEvents events;
    REQUIRE(world.AddWorldSettingsListener(&SettingsEvents::Record, &events));
    const ObjectHandle lost = world.WorldSettingsActor();
    REQUIRE(lost == world.LevelWorldSettings(mapLevel));
    REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(&lost, 1)));
    world.ReleaseRegenerationSlot(lost);
    CHECK(world.LevelWorldSettings(mapLevel).IsNull());
    CHECK(world.WorldSettingsActor() == world.LevelWorldSettings(world.PersistentLevel()));
    CHECK(events.count == 1 && events.previous == lost);
    REQUIRE(world.Shutdown());
}

// 새 레벨 본문의 WorldSettings(Docs/Design/WorldSettings 4.1절 — WT2): 편입 전 Level의 actors 0번에
// 설정 클래스(비면 WorldSettings)의 것을 Entity Guid·label과 함께 둔다. 이미 있으면 AlreadyExists,
// 설정 클래스가 아니면(파생 아님·추상) InvalidArgument, Level 아닌 handle·장부에 든 Level도
// InvalidArgument다.
TEST(LevelPackage_WorldSettingsAddToNewLevel) {
    SettingsFixture fixture(WorldKind::Editor, ObjectTypeIdOf<ArenaWorldSettings>());
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    TypeRegistry& types = fixture.types;
    CHECK(world.WorldSettingsType() == ObjectTypeIdOf<ArenaWorldSettings>());
    CHECK(!World::IsWorldSettingsClass(types, TypeId{}));
    CHECK(World::IsWorldSettingsClass(types, ObjectTypeIdOf<WorldSettings>()));
    CHECK(World::IsWorldSettingsClass(types, ObjectTypeIdOf<ArenaNightWorldSettings>()));
    CHECK(!World::IsWorldSettingsClass(types, ObjectTypeIdOf<AbstractWorldSettings>()));
    CHECK(!World::IsWorldSettingsClass(types, ObjectTypeIdOf<Actor>()));
    CHECK(!World::IsWorldSettingsClass(types, ObjectTypeIdOf<Level>()));

    // 정책 없는 임시 Registry의 빈 Level이다(NewLevelAsset과 같은 자리).
    ObjectRegistry temporary(fixture.allocator, types, {0x57534e4cull, 1});
    {
        const ObjectAccessContext access = temporary.OwnerAccess();
        auto plain = temporary.NewObject<Level>(access, ObjectTypeIdOf<Level>());
        auto arena = temporary.NewObject<Level>(access, ObjectTypeIdOf<Level>());
        REQUIRE(plain && arena);
        const ObjectHandle plainLevel = plain.Value().Handle();
        const ObjectHandle arenaLevel = arena.Value().Handle();
        for (const TypeId wrong : {ObjectTypeIdOf<Actor>(), ObjectTypeIdOf<AbstractWorldSettings>(),
                                   ObjectTypeIdOf<Level>()}) {
            CHECK(World::AddNewLevelWorldSettings(temporary, access, plainLevel, wrong).Error() ==
                  ErrorCode::InvalidArgument);
        }

        auto made = World::AddNewLevelWorldSettings(temporary, access, plainLevel, TypeId{});
        auto custom = World::AddNewLevelWorldSettings(temporary, access, arenaLevel,
                                                      ObjectTypeIdOf<ArenaWorldSettings>());
        REQUIRE(made && custom);
        CHECK(World::AddNewLevelWorldSettings(temporary, access, plainLevel, TypeId{}).Error() ==
              ErrorCode::AlreadyExists);
        CHECK(World::AddNewLevelWorldSettings(temporary, access, made.Value(), TypeId{}).Error() ==
              ErrorCode::InvalidArgument);
        const auto onlyActor = [&](ObjectHandle level) noexcept {
            auto borrowed = temporary.Resolve<Level>(access, level);
            if (!borrowed) {
                return ObjectHandle{};
            }

            auto owner = borrowed.Value().Get();
            return owner && owner.Value()->Actors().Size() == 1 ? owner.Value()->Actors()[0]
                                                                : ObjectHandle{};
        };
        CHECK(onlyActor(plainLevel) == made.Value());
        CHECK(onlyActor(arenaLevel) == custom.Value());
        auto plainType = temporary.AcquireType(access, made.Value());
        auto arenaType = temporary.AcquireType(access, custom.Value());
        REQUIRE(plainType && arenaType);
        CHECK(plainType.Value().IsA(ObjectTypeIdOf<WorldSettings>()) &&
              !plainType.Value().IsA(ObjectTypeIdOf<ArenaWorldSettings>()));
        CHECK(arenaType.Value().IsA(ObjectTypeIdOf<ArenaWorldSettings>()));
        auto actor = temporary.Resolve<ArenaWorldSettings>(access, custom.Value());
        REQUIRE(actor);
        auto value = actor.Value().Get();
        REQUIRE(value);
        CHECK(!(value.Value()->GetEntityGuid() == Guid{}));
        CHECK(value.Value()->rounds == 3);
#if ROCKS_WITH_EDITOR_DATA
        CHECK(value.Value()->Label() == StringView("WorldSettings"));
#endif
    }

    CHECK(temporary.Shutdown(temporary.OwnerAccess()));
    // 장부에 든 Level은 World가 지킨다(CreateLevel·편입·수리) — 거부한다.
    CHECK(World::AddNewLevelWorldSettings(world.Objects(), world.Access(), world.PersistentLevel(),
                                          TypeId{})
              .Error() == ErrorCode::InvalidArgument);
    REQUIRE(world.Shutdown());
}

// 저장 검증의 WorldSettings 규칙(레벨 패키지 6.4절 — WT2): 없으면 MissingWorldSettings(object =
// Level, 경로 actors), 둘이면 둘째에 DuplicateWorldSettings, 0번이 아니면
// WorldSettingsNotFirst(경로 actors[i]) — 편집기 저장·쿠킹·쿠킹 본문 로드 모두 InvalidArgument다.
// 파생 클래스 하나가 0번이면 통과한다.
TEST(LevelPackage_WorldSettingsSaveRule) {
    SettingsFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const TypeId one[] = {ObjectTypeIdOf<ArenaWorldSettings>()};
    const TypeId two[] = {ObjectTypeIdOf<WorldSettings>(), ObjectTypeIdOf<ArenaWorldSettings>()};
    struct Shape {
        Span<const TypeId> settings;
        uint32 leading;
        bool valid;
        LevelDiagnosticCode code;
        usize index;
        const char* path;
    };
    const Shape shapes[] = {
        {Span<const TypeId>(), 0, false, LevelDiagnosticCode::MissingWorldSettings, 0, "actors"},
        {Span<const TypeId>(two, 2), 0, false, LevelDiagnosticCode::DuplicateWorldSettings, 1,
         "actors[1]"},
        {Span<const TypeId>(one, 1), 1, false, LevelDiagnosticCode::WorldSettingsNotFirst, 1,
         "actors[1]"},
        {Span<const TypeId>(one, 1), 0, true, LevelDiagnosticCode::MissingWorldSettings, 0, ""},
    };
    for (const Shape& shape : shapes) {
        const ObjectHandle source = fixture.Author(shape.settings, shape.leading);
        REQUIRE(!source.IsNull());
        auto loaded = fixture.Transfer(source);
        REQUIRE(loaded);
        const ObjectHandle level = loaded.Value().Handle();
        for (const LevelCheckPoint point :
             {LevelCheckPoint::EditorSave, LevelCheckPoint::Cook, LevelCheckPoint::CookedLoad}) {
            Array<LevelDiagnostic> found(fixture.allocator);
            auto checked = ValidateLevelForSave(world.Objects(), fixture.types, world.Access(),
                                                level, point, found);
            if (shape.valid) {
                CHECK(checked);
                CHECK(found.IsEmpty());
                continue;
            }

            CHECK(checked.Error() == ErrorCode::InvalidArgument);
            REQUIRE(found.Size() == 1);
            CHECK(found[0].code == shape.code);
            const ObjectHandle expected = shape.code == LevelDiagnosticCode::MissingWorldSettings
                                              ? level
                                              : fixture.ActorAt(level, shape.index);
            CHECK(found[0].object == expected);
            CHECK(found[0].fieldPath.View() == StringView(shape.path));
        }
    }

    CHECK(LevelDiagnosticCodeName(LevelDiagnosticCode::MissingWorldSettings) ==
          StringView("MissingWorldSettings"));
    CHECK(LevelDiagnosticCodeName(LevelDiagnosticCode::DuplicateWorldSettings) ==
          StringView("DuplicateWorldSettings"));
    CHECK(LevelDiagnosticCodeName(LevelDiagnosticCode::WorldSettingsNotFirst) ==
          StringView("WorldSettingsNotFirst"));
    REQUIRE(world.Shutdown());
}

// WorldSettings 3.4.2절: World가 맡는 값은 기본값에서 시작해 persistent 것을 읽고, 필드 쓰기는
// RefreshWorldSettingsValues·다음 Tick 시작에 들어온다(Tick 안의 쓰기는 N+1). 주 편입·예약·해제·
// 주 Level 파괴 요청마다 새 값이고 listener가 새 값을 본다. EndPlay·Shutdown 뒤 기본값이다.
TEST(WorldSettingsValues_RefreshPoints) {
    SettingsFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    const WorldSettingsValues defaults;
    CHECK(world.SettingsValues().killZ == DefaultKillZ);
    CHECK(world.GravityZ() == DefaultGravityZ);
    REQUIRE(world.Initialize());
    const WorldSettingsValues& values = world.SettingsValues();
    CHECK(values.enableWorldBoundsChecks == defaults.enableWorldBoundsChecks);
    CHECK(values.killZ == DefaultKillZ);
    CHECK(values.minGlobalTimeDilation == DefaultMinGlobalTimeDilation);
    CHECK(values.maxGlobalTimeDilation == DefaultMaxGlobalTimeDilation);
    CHECK(values.minUndilatedFrameTime == DefaultMinUndilatedFrameTime);
    CHECK(values.maxUndilatedFrameTime == DefaultMaxUndilatedFrameTime);
    // 물리 장면이 없으면 override 없이 −980, override면 그 값이다.
    CHECK(values.gravityZ == DefaultGravityZ);

    REQUIRE(WriteSettings(world, [](WorldSettings& settings) noexcept {
        settings.killZ = -500.0;
        settings.enableWorldBoundsChecks = false;
        settings.overrideWorldGravity = true;
        settings.globalGravityZ = -300.0;
        settings.minGlobalTimeDilation = 0.5;
        settings.maxGlobalTimeDilation = 4.0;
        settings.minUndilatedFrameTime = 0.01;
        settings.maxUndilatedFrameTime = 0.2;
    }));
    CHECK(values.killZ == DefaultKillZ);
    world.RefreshWorldSettingsValues();
    CHECK(values.killZ == -500.0 && !values.enableWorldBoundsChecks);
    CHECK(values.gravityZ == -300.0 && world.GravityZ() == -300.0);
    CHECK(values.minGlobalTimeDilation == 0.5 && values.maxGlobalTimeDilation == 4.0);
    CHECK(values.minUndilatedFrameTime == 0.01 && values.maxUndilatedFrameTime == 0.2);

    // Tick 중이 아닐 때 쓴 값은 다음 Tick 시작에 들어온다.
    REQUIRE(world.BeginPlay());
    REQUIRE(
        WriteSettings(world, [](WorldSettings& settings) noexcept { settings.killZ = -600.0; }));
    CHECK(values.killZ == -500.0);
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(values.killZ == -600.0);
    // Tick N 안에서 쓴 값은 그 Tick 동안과 끝난 뒤에도 옛 값이고 N+1 시작에 들어온다.
    TickWrite tickWrite;
    tickWrite.killZ = -650.0;
    REQUIRE(world.SetEngineStage(EngineStage::ScriptInput, &WriteKillZInTick, &tickWrite));
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(tickWrite.wrote && tickWrite.seen == -600.0 && values.killZ == -600.0);
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(tickWrite.seen == -650.0 && values.killZ == -650.0);
    world.ClearEngineStage(EngineStage::ScriptInput);
    REQUIRE(
        WriteSettings(world, [](WorldSettings& settings) noexcept { settings.killZ = -600.0; }));
    world.RefreshWorldSettingsValues();
    CHECK(values.killZ == -600.0);

    KillZEvents events;
    REQUIRE(world.AddWorldSettingsListener(&KillZEvents::Record, &events));
    // author Level의 actors 0번이 WorldSettings다(Author가 앞 Actor 없이 짓는다).
    auto setKillZ = [&](ObjectHandle level, double killZ) noexcept {
        auto first = fixture.author->With<Level>(
            level, [](Level& value) noexcept { return value.Actors()[0]; });
        return first && fixture.author
                            ->With<WorldSettings>(first.Value(),
                                                  [killZ](WorldSettings& settings) noexcept {
                                                      settings.killZ = killZ;
                                                  })
                            .IsOk();
    };
    const TypeId arena[] = {ObjectTypeIdOf<ArenaWorldSettings>()};
    const ObjectHandle mapSource = fixture.Author(Span<const TypeId>(arena, 1));
    const ObjectHandle otherSource = fixture.Author(Span<const TypeId>(arena, 1));
    REQUIRE(!mapSource.IsNull() && !otherSource.IsNull());
    REQUIRE(setKillZ(mapSource, -700.0));
    REQUIRE(setKillZ(otherSource, -800.0));
    auto map = fixture.Transfer(mapSource);
    auto other = fixture.Transfer(otherSource);
    REQUIRE(map && other);
    const ObjectHandle mapLevel = map.Value().Handle();

    // 예약 → 해제.
    REQUIRE(world.ReserveMainLevel(other.Value().Handle()));
    CHECK(events.count == 1 && events.seen == -800.0 && values.killZ == -800.0);
    world.ReleaseMainLevelReservation();
    CHECK(events.count == 2 && events.seen == -600.0 && values.killZ == -600.0);

    // 주 편입 → 주 Level 파괴 요청.
    REQUIRE(world.AdoptLevel(Move(map.Value()), SettingsFixture::Main()));
    CHECK(events.count == 3 && events.seen == -700.0 && values.killZ == -700.0);
    // 새 주 Level의 것에는 override가 없다(프로젝트 기본 −980).
    CHECK(values.gravityZ == DefaultGravityZ);
    REQUIRE(world.DestroyLevel(mapLevel));
    CHECK(events.count == 4 && events.seen == -600.0 && values.killZ == -600.0);
    CHECK(values.gravityZ == -300.0);

    // EndPlay의 전체 정리 뒤에는 유효 것이 없어 기본값이다(listener에는 알리지 않는다 — 2.7절).
    REQUIRE(world.EndPlay(EndPlayReason::Quit));
    CHECK(world.WorldSettingsActor().IsNull());
    CHECK(events.count == 4);
    CHECK(values.killZ == DefaultKillZ && values.gravityZ == DefaultGravityZ);
    CHECK(values.minUndilatedFrameTime == DefaultMinUndilatedFrameTime);
    other.Value().Reset();
    REQUIRE(world.RemoveWorldSettingsListener(&KillZEvents::Record, &events));
    REQUIRE(world.Shutdown());
    CHECK(values.killZ == DefaultKillZ && values.gravityZ == DefaultGravityZ);
    CHECK(values.enableWorldBoundsChecks);
}

// AI 스위치(3.5절 WT6)는 게임 World에서 플레이를 시작하면 고정된다. 시작 직전에 쓴 값까지 들어가고,
// 그 뒤에는 유효 WorldSettings가 다른 것으로 바뀔 때만 다시 읽는다. 편집 World는 다시 읽을 때마다
// 따른다.
TEST(WorldSettingsValues_AiSwitchLatchesWhilePlaying) {
    const auto disable = [](WorldSettings& settings) noexcept { settings.enableAiSystem = false; };
    const auto enable = [](WorldSettings& settings) noexcept { settings.enableAiSystem = true; };
    SettingsFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    CHECK(world.SettingsValues().enableAiSystem);
    REQUIRE(world.Initialize());
    // 다시 읽기를 부르지 않아도 BeginPlay가 읽는다.
    REQUIRE(WriteSettings(world, disable));
    CHECK(world.SettingsValues().enableAiSystem);
    REQUIRE(world.BeginPlay());
    CHECK(!world.SettingsValues().enableAiSystem);

    REQUIRE(WriteSettings(world, enable));
    world.RefreshWorldSettingsValues();
    CHECK(!world.SettingsValues().enableAiSystem);
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(!world.SettingsValues().enableAiSystem);

    // 맵을 편입하면 그 맵의 값이다(고정한 값과 반대). 맵을 내리면 persistent 설정의 지금 값이다.
    auto map = fixture.Build({ObjectTypeIdOf<WorldSettings>()});
    REQUIRE(map);
    const ObjectHandle level = map.Value().Handle();
    REQUIRE(world.With<WorldSettings>(fixture.ActorAt(level, 0), enable));
    REQUIRE(WriteSettings(world, disable));
    REQUIRE(world.AdoptLevel(Move(map.Value()), SettingsFixture::Main()));
    CHECK(world.SettingsValues().enableAiSystem);
    REQUIRE(world.DestroyLevel(level));
    CHECK(!world.SettingsValues().enableAiSystem);

    // 편집 World는 플레이하지 않는다.
    SettingsFixture editor(WorldKind::Editor);
    REQUIRE(editor.ready);
    REQUIRE(editor.world->Initialize());
    REQUIRE(WriteSettings(*editor.world, disable));
    editor.world->RefreshWorldSettingsValues();
    CHECK(!editor.world->SettingsValues().enableAiSystem);
    REQUIRE(WriteSettings(*editor.world, enable));
    REQUIRE(editor.world->Tick(FrameSeconds));
    CHECK(editor.world->SettingsValues().enableAiSystem);
}

// WorldSettings 3.4.2절 비정상 값: 비유한 값은 필드 기본(Warning 한 번 — 같은 값이 이어지는 동안),
// 음수 시간 값은 0, globalGravityZ는 override가 켜졌을 때만 보고, maxUndilatedFrameTime은 NaN만
// 기본이고 +∞는 정상, −∞는 음수라 0이다.
TEST(WorldSettingsValues_InvalidValues) {
    SettingsLogCapture capture;
    REQUIRE(capture.started);
    LogInstallScope installed(capture.logs);
    SettingsFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const WorldSettingsValues& values = world.SettingsValues();
    const double nan = NAN;
    const double infinity = HUGE_VAL;
    uint32 warnings = capture.Warnings();
    auto write = [&](auto&& change) noexcept {
        CHECK(WriteSettings(world, change));
        world.RefreshWorldSettingsValues();
    };

    // killZ: NaN → 기본(한 번), 다시 읽어도 같은 값이면 없음, +∞는 다른 값이라 한 번 더.
    write([nan](WorldSettings& settings) noexcept { settings.killZ = nan; });
    CHECK(values.killZ == DefaultKillZ);
    CHECK(capture.Warnings() == warnings + 1);
    world.RefreshWorldSettingsValues();
    CHECK(capture.Warnings() == warnings + 1);
    write([infinity](WorldSettings& settings) noexcept { settings.killZ = infinity; });
    CHECK(values.killZ == DefaultKillZ);
    CHECK(capture.Warnings() == warnings + 2);
    write([](WorldSettings& settings) noexcept { settings.killZ = -10.0; });
    CHECK(values.killZ == -10.0);
    write([nan](WorldSettings& settings) noexcept { settings.killZ = nan; });
    CHECK(capture.Warnings() == warnings + 3);
    write([](WorldSettings& settings) noexcept { settings.killZ = -10.0; });
    warnings = capture.Warnings();

    // globalGravityZ: override가 꺼져 있으면 읽지 않는다. 켜면 표 기본 0이다.
    write([nan](WorldSettings& settings) noexcept { settings.globalGravityZ = nan; });
    CHECK(capture.Warnings() == warnings);
    CHECK(values.gravityZ == DefaultGravityZ);
    write([](WorldSettings& settings) noexcept { settings.overrideWorldGravity = true; });
    CHECK(capture.Warnings() == warnings + 1);
    CHECK(values.gravityZ == 0.0);
    write([](WorldSettings& settings) noexcept { settings.overrideWorldGravity = false; });
    warnings = capture.Warnings();

    // 시간 값: 음수 → 0, 비유한 → 기본, max 프레임 시간 +∞ 정상, NaN → 기본, −∞ → 0.
    write([](WorldSettings& settings) noexcept {
        settings.minGlobalTimeDilation = -1.0;
        settings.maxGlobalTimeDilation = -2.0;
        settings.minUndilatedFrameTime = -0.1;
        settings.maxUndilatedFrameTime = -0.2;
    });
    CHECK(values.minGlobalTimeDilation == 0.0 && values.maxGlobalTimeDilation == 0.0);
    CHECK(values.minUndilatedFrameTime == 0.0 && values.maxUndilatedFrameTime == 0.0);
    CHECK(capture.Warnings() == warnings + 4);
    write([infinity](WorldSettings& settings) noexcept {
        settings.minGlobalTimeDilation = infinity;
        settings.maxGlobalTimeDilation = 2.0;
        settings.minUndilatedFrameTime = infinity;
        settings.maxUndilatedFrameTime = infinity;
    });
    CHECK(values.minGlobalTimeDilation == DefaultMinGlobalTimeDilation);
    CHECK(values.maxGlobalTimeDilation == 2.0);
    CHECK(values.minUndilatedFrameTime == DefaultMinUndilatedFrameTime);
    CHECK(values.maxUndilatedFrameTime == infinity);
    CHECK(capture.Warnings() == warnings + 6);
    write([nan](WorldSettings& settings) noexcept { settings.maxUndilatedFrameTime = nan; });
    CHECK(values.maxUndilatedFrameTime == DefaultMaxUndilatedFrameTime);
    CHECK(capture.Warnings() == warnings + 7);
    write([infinity](WorldSettings& settings) noexcept {
        settings.maxUndilatedFrameTime = -infinity;
    });
    CHECK(values.maxUndilatedFrameTime == 0.0);
    CHECK(capture.Warnings() == warnings + 8);
    // 최소 프레임 시간이 게임 시계 상한(60초)을 넘으면 60이고 Warning 한 번이다(3.4.2절).
    write([](WorldSettings& settings) noexcept { settings.minUndilatedFrameTime = 100.0; });
    CHECK(values.minUndilatedFrameTime == GameClock::MaxGameFrameMinSeconds);
    CHECK(world.Clock().MinGameFrameSeconds() == GameClock::MaxGameFrameMinSeconds);
    CHECK(capture.Warnings() == warnings + 9);
    world.RefreshWorldSettingsValues();
    CHECK(capture.Warnings() == warnings + 9);
    write([](WorldSettings& settings) noexcept {
        settings.minUndilatedFrameTime = GameClock::MaxGameFrameMinSeconds;
    });
    CHECK(values.minUndilatedFrameTime == GameClock::MaxGameFrameMinSeconds);
    CHECK(capture.Warnings() == warnings + 9);
    REQUIRE(world.Shutdown());
}

// 3.4.5절 배율 setter: 유효 [minGlobalTimeDilation, maxGlobalTimeDilation]로 자르고(min > max는 UE
// Clamp 규칙) MaxTimeScale로 자른다. NaN은 거부하고 배율을 그대로 둔다. 유효 설정이 바뀌어도 지금
// 배율은 다시 자르지 않는다.
TEST(WorldTime_SetTimeDilationClamps) {
    SettingsFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto dilate = [&world](double dilation) noexcept {
        auto applied = world.SetTimeDilation(dilation);
        return applied ? applied.Value() : -1.0;
    };
    CHECK(dilate(0.5) == 0.5 && world.Clock().TimeScale() == 0.5);
    CHECK(dilate(50.0) == DefaultMaxGlobalTimeDilation);
    CHECK(dilate(0.0) == DefaultMinGlobalTimeDilation);
    CHECK(world.Clock().TimeScale() == DefaultMinGlobalTimeDilation);
    CHECK(world.SetTimeDilation(NAN).Error() == ErrorCode::InvalidArgument);
    CHECK(world.Clock().TimeScale() == DefaultMinGlobalTimeDilation);
    auto write = [&](auto&& change) noexcept {
        CHECK(WriteSettings(world, change));
        world.RefreshWorldSettingsValues();
    };

    write([](WorldSettings& settings) noexcept {
        settings.minGlobalTimeDilation = 0.0;
        settings.maxGlobalTimeDilation = 5000.0;
    });
    CHECK(dilate(1500.0) == GameClock::MaxTimeScale);
    CHECK(dilate(0.0) == 0.0);
    write([](WorldSettings& settings) noexcept {
        settings.minGlobalTimeDilation = 5.0;
        settings.maxGlobalTimeDilation = 2.0;
    });
    // min > max: UE 5.8 FMath::Clamp = Max(Min(x, max), min)이라 늘 min이다.
    for (const double dilation : {1.0, 3.0, 5.0, 10.0}) {
        CHECK(dilate(dilation) == 5.0);
    }
    write([](WorldSettings& settings) noexcept {
        settings.minGlobalTimeDilation = 0.1;
        settings.maxGlobalTimeDilation = 1.0;
    });
    CHECK(world.Clock().TimeScale() == 5.0);
    // Tick(프레임 시작 다시 읽기)도 지금 배율을 다시 자르지 않는다.
    REQUIRE(world.BeginPlay());
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(world.Clock().TimeScale() == 5.0);
    REQUIRE(world.Shutdown());
}

// 3.4.5절 프레임 시간 범위: World는 다시 읽을 때마다 유효 min/maxUndilatedFrameTime을 시계에 넣는다
// (기본 0.0005·0.4 — 만든 때부터). Tick은 프레임 시작에 다시 읽은 범위로 자른 게임 delta를 쓴다(0
// delta도 min × 배율). 전체 정리(EndPlay·Shutdown) 뒤에는 기본 범위다.
TEST(WorldTime_FrameTimeRangeFollowsSettings) {
    SettingsFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    const GameClock& clock = world.Clock();
    // 만든 때부터 맡은 기본값과 시계 범위가 같다.
    CHECK(clock.MinGameFrameSeconds() == DefaultMinUndilatedFrameTime);
    CHECK(clock.MaxGameFrameSeconds() == DefaultMaxUndilatedFrameTime);
    REQUIRE(world.Initialize());
    CHECK(clock.MinGameFrameSeconds() == DefaultMinUndilatedFrameTime);
    CHECK(clock.MaxGameFrameSeconds() == DefaultMaxUndilatedFrameTime);
    REQUIRE(world.BeginPlay());
    // 게임 시간 증가가 expected인지 본다(합의 반올림만 허용).
    auto advanced = [&clock](double before, double expected) noexcept {
        return fabs(clock.GameTimeSeconds() - before - expected) < 1.0e-12;
    };
    double before = clock.GameTimeSeconds();
    REQUIRE(world.Tick(0.0));
    CHECK(advanced(before, DefaultMinUndilatedFrameTime));

    // Tick 밖에서 쓴 범위는 다음 Tick 시작에 들어온다.
    REQUIRE(WriteSettings(world, [](WorldSettings& settings) noexcept {
        settings.minUndilatedFrameTime = 0.1;
        settings.maxUndilatedFrameTime = 0.2;
    }));
    CHECK(clock.MinGameFrameSeconds() == DefaultMinUndilatedFrameTime);
    REQUIRE(world.Clock().SetTimeScale(2.0));
    before = clock.GameTimeSeconds();
    REQUIRE(world.Tick(0.0));
    CHECK(clock.MinGameFrameSeconds() == 0.1 && clock.MaxGameFrameSeconds() == 0.2);
    CHECK(advanced(before, 0.2));
    before = clock.GameTimeSeconds();
    const double unscaledBefore = clock.UnscaledTimeSeconds();
    // unscaled delta는 정책 상한 0.25로 잘리고, 범위 max 0.2로 다시 잘린 뒤 배율 2다.
    REQUIRE(world.Tick(1.0));
    CHECK(advanced(before, 0.4));
    CHECK(fabs(clock.UnscaledTimeSeconds() - unscaledBefore - 0.25) < 1.0e-12);

    // 명시 다시 읽기는 바로 넣는다. 전체 정리 뒤에는 기본 범위다.
    REQUIRE(WriteSettings(world, [](WorldSettings& settings) noexcept {
        settings.maxUndilatedFrameTime = HUGE_VAL;
    }));
    world.RefreshWorldSettingsValues();
    CHECK(clock.MaxGameFrameSeconds() == HUGE_VAL);
    // EndPlay의 전체 정리 뒤에도 기본 범위다.
    REQUIRE(world.EndPlay(EndPlayReason::LevelTransition));
    CHECK(clock.MinGameFrameSeconds() == DefaultMinUndilatedFrameTime);
    CHECK(clock.MaxGameFrameSeconds() == DefaultMaxUndilatedFrameTime);
    REQUIRE(world.Shutdown());
    CHECK(clock.MinGameFrameSeconds() == DefaultMinUndilatedFrameTime);
    CHECK(clock.MaxGameFrameSeconds() == DefaultMaxUndilatedFrameTime);
}

} // namespace world_settings_tests_file
