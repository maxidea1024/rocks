#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ClassRef.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectSlotHold.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/LevelScript.generated.h>
#include <World/LevelScript.h>
#include <World/Primitives/SphereComponent.generated.h>
#include <World/Primitives/SphereComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <World/WorldLog.h>
#include <World/Private/LevelGraphTestAccess.h>
#include <WorldTestFixtures/LevelScriptFixture.generated.h>
#include <WorldTestFixtures/LevelScriptFixture.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <string.h>

// 레벨 스크립트 시험이다(Docs/Design/LevelScript 11.11절 LS1): 타입·편집 잠금, SetLevelScript,
// spawn·파괴·충돌체 거부, 편입 순서·거부, 언로드·종료 순서, 우회 파괴 복구, 재생성 자리.
using namespace rocks;
namespace level_script_tests_file {

namespace {

using world_fixture::AbstractLevelScript;
using world_fixture::ColliderLevelScript;
using world_fixture::LevelScriptTrace;
using world_fixture::PlainLevelScript;
using world_fixture::TraceActor;
using world_fixture::TraceLevelScript;
using Event = LevelScriptTrace::Event;

constexpr double FrameSeconds = 1.0 / 60.0;

// 레벨 스크립트 진단 코드(와 RequestDestroyFailed)별로 Warning·Error를 센다(Manual 모드 LogSystem에
// 붙여 Pump로 받는다).
class CodeLogCounter final : public RuntimeLogSink {
public:
    static constexpr usize CodeCount = 6;

    Result<void> Write(const LogEvent& event) noexcept override {
        for (usize index = 0; index < CodeCount; ++index) {
            if (!Contains(event.message, Codes[index])) {
                continue;
            }

            if (event.level == LogLevel::Warning) {
                ++warnings[index];
            } else if (event.level == LogLevel::Error) {
                ++errors[index];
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

    // code의 칸이다(목록에 없으면 CodeCount).
    static usize IndexOf(const char* code) noexcept {
        for (usize index = 0; index < CodeCount; ++index) {
            if (strcmp(Codes[index], code) == 0) {
                return index;
            }
        }

        return CodeCount;
    }

    static constexpr const char* Codes[CodeCount] = {
        DiagLevelScriptSpawnRejected, DiagLevelScriptDestroyRejected, DiagLevelScriptCollider,
        DiagDuplicateLevelScript,     DiagLevelScriptNotInLevel,      DiagRequestDestroyFailed};
    uint32 warnings[CodeCount] = {};
    uint32 errors[CodeCount] = {};
};

// 진단을 받는 LogSystem이다(World보다 먼저 만들고 나중에 지운다). 시험이 LogInstallScope로
// 설치한다.
struct CodeLogCapture {
    CodeLogCapture() noexcept : logs(allocator, Config()) {
        started = logs.Start().IsOk() && logs.AddSink(counter).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    // 목록에 없는 code는 UINT32_MAX라 어떤 단언도 맞지 않는다.
    uint32 Warnings(const char* code) noexcept {
        (void)logs.Pump();
        const usize index = CodeLogCounter::IndexOf(code);
        return index < CodeLogCounter::CodeCount ? counter.warnings[index] : UnknownCode;
    }

    uint32 Errors(const char* code) noexcept {
        (void)logs.Pump();
        const usize index = CodeLogCounter::IndexOf(code);
        return index < CodeLogCounter::CodeCount ? counter.errors[index] : UnknownCode;
    }

    static constexpr uint32 UnknownCode = 0xFFFFFFFFu;
    CodeLogCounter counter;
    SystemAllocator allocator;
    LogSystem logs;
    bool started = false;
};

// 시험 World(world)와 레벨 그래프를 지을 편집 World(author)다. author에서 SetLevelScript로 지은
// Level을 저장해 world registry로 읽으면 world의 편입 전 본문 Level이 된다.
struct ScriptFixture {
    explicit ScriptFixture(WorldKind kind) noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        world = MakeWorld("Scripts", 1, kind);
        author = MakeWorld("Author", 2, WorldKind::Editor);
        ready = registered && world && author && author->Initialize().IsOk();
    }

    ~ScriptFixture() {
        world.Reset();
        if (author && author->State() != WorldState::Created) {
            CHECK(author->Shutdown().IsOk());
        }

        author.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    UniquePtr<World> MakeWorld(StringView name, uint64 context, WorldKind kind) noexcept {
        WorldDesc desc;
        desc.name = name;
        desc.context = {0x4C534354ull, context};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        return created ? Move(created.Value()) : UniquePtr<World>();
    }

    // author에 Level을 짓는다: WorldSettings(편집 CreateLevel이 0번에 둔다), TraceActor actors개,
    // script가 있으면 끝에 그 클래스의 레벨 스크립트.
    ObjectHandle Author(uint32 actors, TypeId script) noexcept {
        auto level = author->CreateLevel("Source");
        if (!level) {
            return {};
        }

        SpawnParams params;
        params.level = level.Value();
        for (uint32 index = 0; index < actors; ++index) {
            if (!author->SpawnActor<TraceActor>(params)) {
                return {};
            }
        }

        if (script != TypeId{} &&
            !author->SetLevelScript(level.Value(), ClassRef<LevelScript>(script))) {
            return {};
        }

        return level.Value();
    }

    // author Level을 저장해 world registry로 읽는다(편입 전 — 장부 밖).
    Result<RootRef<Object>> Transfer(ObjectHandle source) noexcept {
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
        return LoadObjectGraph(allocator, world->Objects(), types, world->Access(),
                               bytes.Value().View(), options);
    }

    Result<RootRef<Object>> Build(uint32 actors, TypeId script) noexcept {
        const ObjectHandle source = Author(actors, script);
        if (source.IsNull()) {
            return Result<RootRef<Object>>::Failure(ErrorCode::InvalidArgument);
        }

        return Transfer(source);
    }

    // world registry에 type Actor(선언 subobject 포함)를 바깥 생성 허가로 만든다(장부 밖).
    Result<RootRef<Object>> Create(TypeId type) noexcept {
        auto permit = world->BeginExternalCreation();
        if (!permit) {
            return Result<RootRef<Object>>::Failure(permit.Error());
        }

        auto context = permit.Value().CreateContext(allocator);
        if (!context) {
            return Result<RootRef<Object>>::Failure(context.Error());
        }

        auto actor = context.Value()->Create<Actor>(type);
        if (!actor) {
            return Result<RootRef<Object>>::Failure(actor.Error());
        }

        ObjectHandle subobjects[MaxClassSubobjects];
        auto made = context.Value()->CreateDeclaredSubobjects(
            actor.Value(), Span<ObjectHandle>(subobjects, MaxClassSubobjects));
        if (!made) {
            return Result<RootRef<Object>>::Failure(made.Error());
        }

        RootRef<Object> out[1];
        const ObjectHandle roots[] = {actor.Value()};
        if (auto committed = context.Value()->Commit(Span<const ObjectHandle>(roots, 1),
                                                     Span<RootRef<Object>>(out, 1));
            !committed) {
            return Result<RootRef<Object>>::Failure(committed.Error());
        }

        return Result<RootRef<Object>>::Success(Move(out[0]));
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

    // Level의 levelScript 필드다.
    ObjectHandle Field(ObjectHandle level) noexcept {
        auto found = world->With<Level>(
            level, [](Level& value) noexcept { return value.LevelScriptActor(); });
        return found ? found.Value() : ObjectHandle{};
    }

    // level actors의 TraceActor·TraceLevelScript에 trace를 건다(편입 전).
    void Wire(ObjectHandle level, LevelScriptTrace& trace) noexcept {
        const usize count = ActorCount(level);
        for (usize index = 0; index < count; ++index) {
            const ObjectHandle actor = ActorAt(level, index);
            (void)world->With<TraceActor>(
                actor, [&trace](TraceActor& value) noexcept { value.trace = &trace; });
            (void)world->With<TraceLevelScript>(
                actor, [&trace](TraceLevelScript& value) noexcept { value.trace = &trace; });
        }
    }

    // level actors의 TraceActor들이다(배열 순서).
    usize TraceActors(ObjectHandle level, ObjectHandle* out, usize capacity) noexcept {
        usize found = 0;
        const usize count = ActorCount(level);
        for (usize index = 0; index < count && found < capacity; ++index) {
            const ObjectHandle actor = ActorAt(level, index);
            if (world->With<TraceActor>(actor, [](TraceActor&) noexcept {})) {
                out[found++] = actor;
            }
        }

        return found;
    }

    template <class T>
    bool Is(ObjectHandle actor) noexcept {
        return world->With<T>(actor, [](T&) noexcept {}).IsOk();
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

template <class T>
ClassRef<LevelScript> ScriptClass() noexcept {
    return ClassRef<LevelScript>::Of<T>();
}

} // namespace

// 타입: LevelScript와 파생은 IsLevelScript가 참이고 Actor는 거짓이다. 만든 것은 root가 없고 label이
// "LevelScript"이며 사용자·도구 편집의 label만 잠긴다(undo는 연다).
TEST(LevelScript_TypeAndEditLock) {
    ScriptFixture fixture(WorldKind::Editor);
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle level = world.PersistentLevel();
    auto script = world.SetLevelScript(level, ScriptClass<TraceLevelScript>());
    REQUIRE(script);
    auto flags = world.With<Actor>(script.Value(), [](Actor& value) noexcept {
        return value.IsLevelScript() && value.RootComponent().IsNull();
    });
    CHECK(flags && flags.Value());
    auto plain = world.SpawnActor<Actor>();
    REQUIRE(plain);
    auto plainFlag = world.With<Actor>(plain.Value(),
                                       [](Actor& value) noexcept { return value.IsLevelScript(); });
    CHECK(plainFlag && !plainFlag.Value());
#if ROCKS_WITH_EDITOR_DATA
    Guid labelField{};
    for (const FieldSchema& schema : GeneratedType<Actor>::Schema().fields) {
        const Span<const char> name = EffectiveToolName(schema);
        if (StringView(name.Data(), name.Size()) == Actor::LabelFieldName) {
            labelField = schema.id;
        }
    }

    REQUIRE(labelField != Guid{});
    auto locked = world.With<LevelScript>(script.Value(), [&](LevelScript& value) noexcept {
        const bool user = value.CanEdit(EditQuery{labelField, PropertyPath{}, EditOrigin::User});
        const bool tool = value.CanEdit(EditQuery{labelField, PropertyPath{}, EditOrigin::Tool});
        const bool undo = value.CanEdit(EditQuery{labelField, PropertyPath{}, EditOrigin::Undo});
        const bool other =
            value.CanEdit(EditQuery{Guid{0x1234, 0x5678}, PropertyPath{}, EditOrigin::User});
        return !user && !tool && undo && other && value.Label() == StringView("LevelScript");
    });
    CHECK(locked && locked.Value());
#endif
    REQUIRE(world.Shutdown());
}

// SetLevelScript: 게임 World Unsupported, Initialize 전 InvalidArgument, 없는 Level StaleHandle,
// 추상·비파생·미등록·충돌체 클래스는 아무것도 바꾸지 않는다. 만들기는 actors 끝·필드·조회가
// 같고, 바꾸기·같은 클래스 다시·비우기는 옛 것을 파괴 대기로 두며 간선이 회수를 막지 않는다.
TEST(LevelScript_SetLevelScript) {
    {
        ScriptFixture game(WorldKind::Game);
        REQUIRE(game.ready);
        REQUIRE(game.world->Initialize());
        CHECK(game.world
                  ->SetLevelScript(game.world->PersistentLevel(), ScriptClass<PlainLevelScript>())
                  .Error() == ErrorCode::Unsupported);
        CHECK(game.world->GetLevelScript(game.world->PersistentLevel()).IsNull());
        REQUIRE(game.world->Shutdown());
    }

    CodeLogCapture logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    ScriptFixture fixture(WorldKind::Editor);
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    CHECK(world.SetLevelScript(ObjectHandle{}, ScriptClass<PlainLevelScript>()).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(world.Initialize());
    const ObjectHandle level = world.PersistentLevel();
    CHECK(world.SetLevelScript(ObjectHandle{}, ScriptClass<PlainLevelScript>()).Error() ==
          ErrorCode::StaleHandle);
    const usize before = fixture.ActorCount(level);
    for (const ClassRef<LevelScript>& bad :
         {ScriptClass<AbstractLevelScript>(), ClassRef<LevelScript>(ObjectTypeIdOf<Actor>()),
          ClassRef<LevelScript>(TypeId{0x4C53, 0xBAD}), ScriptClass<ColliderLevelScript>()}) {
        CHECK(world.SetLevelScript(level, bad).Error() == ErrorCode::InvalidArgument);
        REQUIRE(world.Settle());
        CHECK(world.GetLevelScript(level).IsNull());
        CHECK(fixture.Field(level).IsNull());
        CHECK(fixture.ActorCount(level) == before);
    }

    CHECK(logs.Errors(DiagLevelScriptCollider) == 1);

    // 만들기: 영속 actors 끝, Level 필드·레코드가 같다.
    auto first = world.SetLevelScript(level, ScriptClass<TraceLevelScript>());
    REQUIRE(first);
    CHECK(fixture.ActorCount(level) == before + 1);
    CHECK(fixture.ActorAt(level, before) == first.Value());
    CHECK(world.GetLevelScript(level) == first.Value());
    CHECK(fixture.Field(level) == first.Value());

    // 바꾸기: 새 것이 끝, 옛 것은 파괴 대기 뒤 회수된다.
    auto second = world.SetLevelScript(level, ScriptClass<PlainLevelScript>());
    REQUIRE(second);
    CHECK(second.Value() != first.Value());
    CHECK(world.GetActorState(first.Value()).Value() == ActorState::PendingDestroy);
    CHECK(world.GetLevelScript(level) == second.Value());
    CHECK(fixture.Field(level) == second.Value());
    REQUIRE(world.Settle());
    CHECK(!world.HasActor(first.Value()));
    CHECK(fixture.ActorCount(level) == before + 1);
    CHECK(fixture.Is<PlainLevelScript>(world.GetLevelScript(level)));

    // 같은 클래스도 새로 만든다.
    auto again = world.SetLevelScript(level, ScriptClass<PlainLevelScript>());
    REQUIRE(again);
    CHECK(again.Value() != second.Value());
    REQUIRE(world.Settle());
    CHECK(!world.HasActor(second.Value()));

    // 비우기.
    auto cleared = world.SetLevelScript(level, ClassRef<LevelScript>());
    REQUIRE(cleared);
    CHECK(cleared.Value().IsNull());
    CHECK(world.GetLevelScript(level).IsNull());
    CHECK(fixture.Field(level).IsNull());
    REQUIRE(world.Settle());
    CHECK(!world.HasActor(again.Value()));
    CHECK(fixture.ActorCount(level) == before);
    REQUIRE(world.Shutdown());
}

// 거부: SpawnActor·SpawnActorDeferred는 LevelScript 파생을 만들지 않는다. DestroyActor(두 overload·
// 스크립트 진입 안)는 InvalidArgument이고 Warning은 instance마다 한 번이다. 충돌체 Component
// 추가는 거부되고 SceneComponent는 받는다.
TEST(LevelScript_EditRejects) {
    CodeLogCapture logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    ScriptFixture fixture(WorldKind::Editor);
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle level = world.PersistentLevel();
    const usize before = fixture.ActorCount(level);
    CHECK(world.SpawnActor<TraceLevelScript>().Error() == ErrorCode::InvalidArgument);
    CHECK(world.SpawnActorDeferred(ObjectTypeIdOf<PlainLevelScript>()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(fixture.ActorCount(level) == before);
    CHECK(logs.Errors(DiagLevelScriptSpawnRejected) == 2);

    auto script = world.SetLevelScript(level, ScriptClass<TraceLevelScript>());
    REQUIRE(script);
    CHECK(world.DestroyActor(script.Value()).Error() == ErrorCode::InvalidArgument);
    CHECK(world.DestroyActor(script.Value()).Error() == ErrorCode::InvalidArgument);
    ObjectSlotHold hold;
    CHECK(world.DestroyActor(script.Value(), hold).Error() == ErrorCode::InvalidArgument);
    CHECK(hold.IsEmpty());
    world.BeginScriptEntry();
    CHECK(world.DestroyActor(script.Value()).Error() == ErrorCode::InvalidArgument);
    CHECK(world.DeferredChangeCount() == 0);
    world.EndScriptEntry();
    REQUIRE(world.Settle());
    CHECK(world.GetLevelScript(level) == script.Value());
    CHECK(world.GetActorState(script.Value()).Value() == ActorState::Initialized);
    CHECK(logs.Warnings(DiagLevelScriptDestroyRejected) == 1);

    // 새 instance는 다시 한 번 알린다.
    auto next = world.SetLevelScript(level, ScriptClass<PlainLevelScript>());
    REQUIRE(next);
    CHECK(world.DestroyActor(next.Value()).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Warnings(DiagLevelScriptDestroyRejected) == 2);

    CHECK(world.AddComponent<SphereComponent>(next.Value()).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Errors(DiagLevelScriptCollider) == 1);
    CHECK(world.AddComponent<SceneComponent>(next.Value()));
    // 일반 Actor에는 충돌체를 붙인다.
    auto plain = world.SpawnActor<Actor>();
    REQUIRE(plain);
    CHECK(world.AddComponent<SphereComponent>(plain.Value()));
    REQUIRE(world.Shutdown());
}

// 수명 만료로도 지워지지 않는다(게임 World — 허용 표지 밖 내부 경로).
TEST(LevelScript_LifeSpanDoesNotDestroy) {
    ScriptFixture fixture(WorldKind::Game);
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto map = fixture.Build(1, ObjectTypeIdOf<TraceLevelScript>());
    REQUIRE(map);
    const ObjectHandle level = map.Value().Handle();
    REQUIRE(world.AdoptLevel(Move(map.Value())));
    const ObjectHandle script = world.GetLevelScript(level);
    REQUIRE(!script.IsNull());
    REQUIRE(
        world.With<Actor>(script, [](Actor& value) noexcept { return value.SetLifeSpan(0.01); }));
    for (int frame = 0; frame < 4; ++frame) {
        REQUIRE(world.Tick(FrameSeconds));
    }

    CHECK(world.GetLevelScript(level) == script);
    CHECK(world.GetActorState(script).Value() != ActorState::PendingDestroy);
    REQUIRE(world.Shutdown());
}

// AdoptActors(prefab spawn·붙여넣기)는 레벨 스크립트를 받지 않는다(아무것도 바꾸지 않는다).
TEST(LevelScript_AdoptActorsRejects) {
    CodeLogCapture logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    ScriptFixture fixture(WorldKind::Game);
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto made = fixture.Create(ObjectTypeIdOf<PlainLevelScript>());
    REQUIRE(made);
    const ObjectHandle script = made.Value().Handle();
    RootRef<Object> held[1] = {Move(made.Value())};
    const Guid ids[] = {Guid{0x4C53, 1}};
    ActorAdoptGroup groups[1];
    groups[0].actorCount = 1;
    ActorAdoptOptions options;
    options.entityIds = ids;
    options.groups = groups;
    options.list = ActorAdoptList::Spawned;
    CHECK(world.AdoptActors(held, options).Error() == ErrorCode::InvalidArgument);
    CHECK(held[0].Handle().IsNull());
    CHECK(!world.HasActor(script));
    CHECK(logs.Errors(DiagLevelScriptSpawnRejected) == 1);
    REQUIRE(world.Shutdown());
}

// 편입 순서: WorldSettings → 배치 Actor(배열 순서) → 레벨 스크립트다. 레벨 스크립트 OnEnable은 같은
// Level 배치 Actor가 모두 켜진 뒤이고 Start도 마지막이다. deferLevelScript면 FinishLevelScript까지
// Constructed이고, 다시 부르면 아무것도 하지 않는다.
TEST(LevelScript_AdoptionOrder) {
    for (const bool defer : {false, true}) {
        ScriptFixture fixture(WorldKind::Game);
        REQUIRE(fixture.ready);
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        REQUIRE(world.BeginPlay());
        auto map = fixture.Build(2, ObjectTypeIdOf<TraceLevelScript>());
        REQUIRE(map);
        const ObjectHandle level = map.Value().Handle();
        LevelScriptTrace trace;
        fixture.Wire(level, trace);
        ObjectHandle actors[2];
        REQUIRE(fixture.TraceActors(level, actors, 2) == 2);
        const ObjectHandle script = fixture.Field(level);
        REQUIRE(!script.IsNull());
        CHECK(fixture.ActorAt(level, fixture.ActorCount(level) - 1) == script);
        LevelAdoptOptions options;
        options.deferLevelScript = defer;
        auto adopted = world.AdoptLevel(Move(map.Value()), Move(options));
        REQUIRE(adopted);
        CHECK(adopted.Value().failedActors == 0);
        CHECK(world.GetLevelScript(level) == script);
        if (defer) {
            CHECK(world.GetActorState(script).Value() == ActorState::Constructed);
            CHECK(trace.Find(script, Event::Awake) == LevelScriptTrace::NotFound);
            CHECK(trace.Find(actors[1], Event::Enable) != LevelScriptTrace::NotFound);
            REQUIRE(world.FinishLevelScript(level));
        }

        CHECK(world.FinishLevelScript(level));
        const usize scriptAwake = trace.Find(script, Event::Awake);
        REQUIRE(scriptAwake != LevelScriptTrace::NotFound);
        CHECK(trace.Find(actors[0], Event::Awake) < trace.Find(actors[1], Event::Awake));
        CHECK(trace.Find(actors[1], Event::Enable) < scriptAwake);
        auto seen = world.With<TraceLevelScript>(
            script, [](TraceLevelScript& value) noexcept { return value.enabledSeen; });
        CHECK(seen && seen.Value() == 2);

        REQUIRE(world.Tick(FrameSeconds));
        const usize scriptStart = trace.Find(script, Event::Start);
        REQUIRE(scriptStart != LevelScriptTrace::NotFound);
        CHECK(trace.Find(actors[0], Event::Start) < scriptStart);
        CHECK(trace.Find(actors[1], Event::Start) < scriptStart);
        CHECK(world.FinishLevelScript(ObjectHandle{}).Error() == ErrorCode::StaleHandle);
        REQUIRE(world.Shutdown());
    }
}

// 저장 때 꺼진 배치 Actor는 OnAwake만 받고 OnEnable은 없다. 레벨 스크립트 OnEnable은 그 Actor를
// 켜진 것으로 세지 않고, 켜진 Actor는 모두 레벨 스크립트보다 먼저 켜진다.
TEST(LevelScript_AdoptionDisabledActorAwakeOnly) {
    ScriptFixture fixture(WorldKind::Game);
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto map = fixture.Build(2, ObjectTypeIdOf<TraceLevelScript>());
    REQUIRE(map);
    const ObjectHandle level = map.Value().Handle();
    LevelScriptTrace trace;
    fixture.Wire(level, trace);
    ObjectHandle actors[2];
    REQUIRE(fixture.TraceActors(level, actors, 2) == 2);
    REQUIRE(detail::LevelGraphTestAccess::SetSavedEnabled(world, actors[1], false));
    const ObjectHandle script = fixture.Field(level);
    REQUIRE(!script.IsNull());
    auto adopted = world.AdoptLevel(Move(map.Value()));
    REQUIRE(adopted);
    CHECK(adopted.Value().failedActors == 0);
    const usize scriptAwake = trace.Find(script, Event::Awake);
    REQUIRE(scriptAwake != LevelScriptTrace::NotFound);
    CHECK(trace.Find(actors[1], Event::Awake) < scriptAwake);
    CHECK(trace.Find(actors[1], Event::Enable) == LevelScriptTrace::NotFound);
    CHECK(trace.Find(actors[0], Event::Enable) < scriptAwake);
    auto seen = world.With<TraceLevelScript>(
        script, [](TraceLevelScript& value) noexcept { return value.enabledSeen; });
    CHECK(seen && seen.Value() == 1);
    REQUIRE(world.Shutdown());
}

// 편입 거부(아무것도 바꾸지 않는다): 필드가 null인데 레벨 스크립트가 하나, 둘, 필드가 소속 밖의
// 것, 충돌체가 있는 것.
TEST(LevelScript_AdoptionRejects) {
    CodeLogCapture logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    ScriptFixture fixture(WorldKind::Game);
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());

    // 필드 null인데 하나.
    auto unnamed = fixture.Build(1, ObjectTypeIdOf<PlainLevelScript>());
    REQUIRE(unnamed);
    const ObjectHandle unnamedLevel = unnamed.Value().Handle();
    const ObjectHandle unnamedScript = fixture.Field(unnamedLevel);
    REQUIRE(detail::LevelGraphTestAccess::SetLevelScript(world, unnamedLevel, ObjectHandle{}));
    CHECK(world.AdoptLevel(Move(unnamed.Value())).Error() == ErrorCode::InvalidArgument);
    CHECK(!world.HasActor(unnamedScript));
    CHECK(world.GetLevelScript(unnamedLevel).IsNull());
    CHECK(logs.Errors(DiagDuplicateLevelScript) == 1);

    // 둘(다른 Level의 것을 actors에 더한다).
    auto first = fixture.Build(1, ObjectTypeIdOf<PlainLevelScript>());
    auto second = fixture.Build(0, ObjectTypeIdOf<PlainLevelScript>());
    REQUIRE(first && second);
    const ObjectHandle firstLevel = first.Value().Handle();
    const ObjectHandle secondScript = fixture.Field(second.Value().Handle());
    REQUIRE(detail::LevelGraphTestAccess::AppendActor(world, firstLevel, secondScript));
    CHECK(world.AdoptLevel(Move(first.Value())).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Errors(DiagDuplicateLevelScript) == 2);

    // 필드가 소속 밖의 것.
    auto bare = fixture.Build(1, TypeId{});
    auto other = fixture.Build(0, ObjectTypeIdOf<PlainLevelScript>());
    REQUIRE(bare && other);
    const ObjectHandle bareLevel = bare.Value().Handle();
    REQUIRE(detail::LevelGraphTestAccess::SetLevelScript(world, bareLevel,
                                                         fixture.Field(other.Value().Handle())));
    CHECK(world.AdoptLevel(Move(bare.Value())).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Errors(DiagLevelScriptNotInLevel) == 1);

    // 충돌체(편집 경로가 막으므로 장부 밖에서 직접 만든다 — 편입은 영속 Entity ID를 요구한다).
    auto host = fixture.Build(1, TypeId{});
    auto made = fixture.Create(ObjectTypeIdOf<ColliderLevelScript>());
    REQUIRE(host && made);
    const ObjectHandle hostLevel = host.Value().Handle();
    REQUIRE(
        detail::LevelGraphTestAccess::SetEntityGuid(world, made.Value().Handle(), Guid{0x4C53, 2}));
    REQUIRE(detail::LevelGraphTestAccess::AppendActor(world, hostLevel, made.Value().Handle()));
    REQUIRE(detail::LevelGraphTestAccess::SetLevelScript(world, hostLevel, made.Value().Handle()));
    CHECK(world.AdoptLevel(Move(host.Value())).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Errors(DiagLevelScriptCollider) == 1);
    CHECK(!world.HasActor(made.Value().Handle()));
    // 편입하지 않은 그래프를 놓아야 World가 끝난다.
    second.Value().Reset();
    other.Value().Reset();
    made.Value().Reset();
    REQUIRE(world.Shutdown());
}

// 레벨 스크립트 OnAwake가 실패하면 간선이 끊기고 Level은 레벨 스크립트 없이 돈다(나머지 편입은
// 그대로, 실패 하나).
TEST(LevelScript_AwakeFailureCutsEdge) {
    ScriptFixture fixture(WorldKind::Game);
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto map = fixture.Build(1, ObjectTypeIdOf<TraceLevelScript>());
    REQUIRE(map);
    const ObjectHandle level = map.Value().Handle();
    const ObjectHandle script = fixture.Field(level);
    REQUIRE(world.With<TraceLevelScript>(
        script, [](TraceLevelScript& value) noexcept { value.failAwake = true; }));
    ObjectHandle actors[1];
    REQUIRE(fixture.TraceActors(level, actors, 1) == 1);
    auto adopted = world.AdoptLevel(Move(map.Value()));
    REQUIRE(adopted);
    CHECK(adopted.Value().failedActors == 1);
    CHECK(world.GetLevelScript(level).IsNull());
    CHECK(fixture.Field(level).IsNull());
    CHECK(world.GetActorState(actors[0]).Value() == ActorState::Initialized);
    REQUIRE(world.Settle());
    CHECK(!world.HasActor(script));
    REQUIRE(world.Shutdown());
}

// 막는 분기: 스크립트 진입 안 SetLevelScript Busy, 파괴 대기 Level의
// SetLevelScript·FinishLevelScript Destroyed(아무것도 바뀌지 않는다).
TEST(LevelScript_SetLevelScriptGuards) {
    ScriptFixture fixture(WorldKind::Editor);
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle persistent = world.PersistentLevel();
    world.BeginScriptEntry();
    CHECK(world.SetLevelScript(persistent, ScriptClass<PlainLevelScript>()).Error() ==
          ErrorCode::Busy);
    world.EndScriptEntry();
    CHECK(world.GetLevelScript(persistent).IsNull());

    auto sub = world.CreateLevel("Sub");
    REQUIRE(sub);
    auto script = world.SetLevelScript(sub.Value(), ScriptClass<PlainLevelScript>());
    REQUIRE(script);
    REQUIRE(world.DestroyLevel(sub.Value()));
    CHECK(world.SetLevelScript(sub.Value(), ScriptClass<PlainLevelScript>()).Error() ==
          ErrorCode::Destroyed);
    CHECK(world.FinishLevelScript(sub.Value()).Error() == ErrorCode::Destroyed);
    CHECK(world.GetLevelScript(sub.Value()).IsNull());
    REQUIRE(world.Settle());
    CHECK(!world.HasActor(script.Value()));
    CHECK(world.FinishLevelScript(sub.Value()).Error() == ErrorCode::StaleHandle);
    REQUIRE(world.Shutdown());
}

// 미룬 창(deferLevelScript 편입 뒤 FinishLevelScript 전)에도 Level 레코드가 가리키는 Constructed
// 레벨 스크립트는 보호된다(거부·Warning 한 번). Actor::RequestDestroy는 World가 이미 알린 거부를
// 다시 알리지 않는다(RequestDestroyFailed 없음).
TEST(LevelScript_DeferredWindowProtected) {
    CodeLogCapture logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    ScriptFixture fixture(WorldKind::Game);
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto map = fixture.Build(1, ObjectTypeIdOf<PlainLevelScript>());
    REQUIRE(map);
    const ObjectHandle level = map.Value().Handle();
    LevelAdoptOptions options;
    options.deferLevelScript = true;
    REQUIRE(world.AdoptLevel(Move(map.Value()), Move(options)));
    const ObjectHandle script = world.GetLevelScript(level);
    REQUIRE(!script.IsNull());
    CHECK(world.GetActorState(script).Value() == ActorState::Constructed);
    CHECK(world.DestroyActor(script).Error() == ErrorCode::InvalidArgument);
    REQUIRE(world.Settle());
    CHECK(world.GetLevelScript(level) == script);
    CHECK(logs.Warnings(DiagLevelScriptDestroyRejected) == 1);

    REQUIRE(world.FinishLevelScript(level));
    CHECK(world.GetActorState(script).Value() == ActorState::Initialized);
    REQUIRE(world.With<Actor>(script, [](Actor& value) noexcept {
        value.RequestDestroy();
        value.RequestDestroy();
    }));
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(world.GetLevelScript(level) == script);
    CHECK(logs.Warnings(DiagLevelScriptDestroyRejected) == 1);
    CHECK(logs.Warnings(DiagRequestDestroyFailed) == 0);
    REQUIRE(world.Shutdown());
}

// EndPlay 없이 Shutdown해도 레벨 스크립트의 Disable·Destroy가 같은 Level 다른 Actor보다 먼저다.
TEST(LevelScript_ShutdownOrder) {
    ScriptFixture fixture(WorldKind::Game);
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto map = fixture.Build(1, ObjectTypeIdOf<TraceLevelScript>());
    REQUIRE(map);
    const ObjectHandle level = map.Value().Handle();
    LevelScriptTrace trace;
    fixture.Wire(level, trace);
    ObjectHandle actors[1];
    REQUIRE(fixture.TraceActors(level, actors, 1) == 1);
    const ObjectHandle script = fixture.Field(level);
    REQUIRE(world.AdoptLevel(Move(map.Value())));
    REQUIRE(world.Tick(FrameSeconds));
    REQUIRE(world.Shutdown());
    const usize scriptDestroy = trace.Find(script, Event::Destroy);
    REQUIRE(scriptDestroy != LevelScriptTrace::NotFound);
    CHECK(trace.Find(actors[0], Event::Destroy) != LevelScriptTrace::NotFound);
    CHECK(scriptDestroy < trace.Find(actors[0], Event::Destroy));
    CHECK(trace.Find(script, Event::Disable) < trace.Find(actors[0], Event::Disable));
}

// 언로드·종료: DestroyLevel과 EndPlay에서 레벨 스크립트의 Disable·Destroy가 같은 Level 다른 Actor
// 보다 먼저이고, DestroyLevel 뒤 회수된다(간선이 붙잡지 않는다).
TEST(LevelScript_UnloadAndTeardownOrder) {
    ScriptFixture fixture(WorldKind::Game);
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    LevelScriptTrace unload;
    LevelScriptTrace teardown;
    ObjectHandle levels[2];
    ObjectHandle scripts[2];
    ObjectHandle actors[2];
    LevelScriptTrace* traces[2] = {&unload, &teardown};
    for (usize index = 0; index < 2; ++index) {
        auto map = fixture.Build(1, ObjectTypeIdOf<TraceLevelScript>());
        REQUIRE(map);
        levels[index] = map.Value().Handle();
        scripts[index] = fixture.Field(levels[index]);
        REQUIRE(fixture.TraceActors(levels[index], &actors[index], 1) == 1);
        fixture.Wire(levels[index], *traces[index]);
        REQUIRE(world.AdoptLevel(Move(map.Value())));
    }

    REQUIRE(world.Tick(FrameSeconds));
    REQUIRE(world.DestroyLevel(levels[0]));
    CHECK(world.GetLevelScript(levels[0]).IsNull());
    REQUIRE(world.Settle());
    CHECK(unload.Find(scripts[0], Event::Disable) < unload.Find(actors[0], Event::Disable));
    CHECK(unload.Find(scripts[0], Event::Destroy) < unload.Find(actors[0], Event::Destroy));
    CHECK(unload.Find(actors[0], Event::Destroy) != LevelScriptTrace::NotFound);
    CHECK(!world.HasActor(scripts[0]));

    REQUIRE(world.EndPlay(EndPlayReason::Quit));
    CHECK(teardown.Find(scripts[1], Event::Destroy) != LevelScriptTrace::NotFound);
    CHECK(teardown.Find(scripts[1], Event::Destroy) < teardown.Find(actors[1], Event::Destroy));
    CHECK(teardown.Find(scripts[1], Event::Disable) < teardown.Find(actors[1], Event::Disable));
    REQUIRE(world.Shutdown());
}

// World API 밖 파괴 복구: Error(LevelScriptDestroyRejected) 뒤 간선을 끊고 정리한다.
TEST(LevelScript_BypassedDestroyCutsEdge) {
    CodeLogCapture logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    ScriptFixture fixture(WorldKind::Game);
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto map = fixture.Build(1, ObjectTypeIdOf<PlainLevelScript>());
    REQUIRE(map);
    const ObjectHandle level = map.Value().Handle();
    REQUIRE(world.AdoptLevel(Move(map.Value())));
    const ObjectHandle script = world.GetLevelScript(level);
    REQUIRE(!script.IsNull());
    REQUIRE(world.Tick(FrameSeconds));
    REQUIRE(world.Objects().RequestDestroy(world.Access(), script));
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(!world.HasActor(script));
    CHECK(world.GetLevelScript(level).IsNull());
    CHECK(fixture.Field(level).IsNull());
    CHECK(logs.Errors(DiagLevelScriptDestroyRejected) == 1);
    REQUIRE(world.Shutdown());
}

// 재생성: 레벨 스크립트 자리는 LevelScript 파생만 채우고(간선·레코드를 새 Actor로 잇는다), 일반
// Actor 자리는 LevelScript 파생으로 채울 수 없다.
TEST(LevelScript_RegenerationSlot) {
    ScriptFixture fixture(WorldKind::Editor);
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle level = world.PersistentLevel();
    auto script = world.SetLevelScript(level, ScriptClass<TraceLevelScript>());
    REQUIRE(script);
    const ObjectHandle old = script.Value();
    ActorRegenerationRecord record(fixture.allocator);
    REQUIRE(world.CaptureActorRegeneration(old, record));
    REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(&old, 1)));
    CHECK(world.GetLevelScript(level).IsNull());
    CHECK(fixture.Field(level).IsNull());
    CHECK(world.SpawnActorForRegeneration(ObjectTypeIdOf<Actor>(), record).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(world.SpawnActorForRegeneration(ObjectTypeIdOf<ColliderLevelScript>(), record).Error() ==
          ErrorCode::InvalidArgument);
    auto fresh = world.SpawnActorForRegeneration(ObjectTypeIdOf<PlainLevelScript>(), record);
    REQUIRE(fresh);
    CHECK(world.GetLevelScript(level) == fresh.Value());
    CHECK(fixture.Field(level) == fresh.Value());
    RegenerationPair pair{old, fresh.Value()};
    REQUIRE(world.RestoreActorRegeneration(fresh.Value(), record, &RegenerationPair::Map, &pair,
                                           nullptr));
    REQUIRE(world.FinishSpawning(fresh.Value()));
    REQUIRE(world.RemapRegeneratedHandles(&RegenerationPair::Map, &pair));
    world.ReleaseRegenerationSlot(old);
    CHECK(world.DestroyActor(fresh.Value()).Error() == ErrorCode::InvalidArgument);

    // 일반 Actor 자리.
    auto plain = world.SpawnActor<Actor>();
    REQUIRE(plain);
    ActorRegenerationRecord plainRecord(fixture.allocator);
    REQUIRE(world.CaptureActorRegeneration(plain.Value(), plainRecord));
    const ObjectHandle plainOld = plain.Value();
    REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(&plainOld, 1)));
    CHECK(
        world.SpawnActorForRegeneration(ObjectTypeIdOf<PlainLevelScript>(), plainRecord).Error() ==
        ErrorCode::InvalidArgument);
    world.ReleaseRegenerationSlot(plainOld);
    CHECK(world.GetLevelScript(level) == fresh.Value());
    REQUIRE(world.Shutdown());
}

} // namespace level_script_tests_file
