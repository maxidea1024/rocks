#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Object/EditObjects.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 준비 단계가 있는 기록 Spawn 시험이다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.15절 DS1 —
// 지형 TNR22): prepare가 만든 Component·Actor Outer 일반 하위 객체·필드·부가 byte가 생성 기록
// 하나로 undo·redo 왕복, prepare·FinishSpawning 실패의 정리, 준비 구간의 기록 진입 Busy와 값 편집
// 위반, null function, 열린 Transaction 밖, 준비 구간 이중 열기.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace spawn_prepare_tests_file {

using editor::AddComponentRecorded;
using editor::NewSubobjectRecorded;
using editor::RegistryEditing;
using editor::SpawnActorRecorded;
using editor::SpawnPrepare;
using editor::TransactionEvent;
using editor::TransactionEventKind;
using editor::TransactionHistory;
using editor::TransactionListener;
using editor::TransactionScope;
using world_fixture::NativePayloadObject;
using world_fixture::ReferenceProbeComponent;

namespace {

constexpr double PrepareFrameSeconds = 1.0 / 60.0;
// prepare가 하위 객체에 쓰는 필드 값이다.
constexpr int32 PreparedLevel = 7;
// prepare가 만드는 하위 객체 이름이다.
constexpr const char* PreparedLayerName = "Layer";

// prepare 대상 Actor다. 잘못된 Tick 설정(음수 간격)을 prepare가 쓸 수 있게 연다.
class PrepareHostActor final : public Actor {
    ROCKS_NATIVE_TYPE(PrepareHostActor, Actor, 0x7c31e9a45d02b6f8ull, 0x93d4a17be05c2f61ull)

public:
    explicit PrepareHostActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    void BreakTick() noexcept {
        PrimaryTick().tick = true;
        PrimaryTick().intervalSeconds = -1.0;
    }
};

template <class T>
ErrorCode PrepareErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 편집 World 하나와 그 Registry의 편집 기반이다(소멸: 편집 기반 → World → 등록). other는 prepare
// 밖의 Actor와 그 probe다(값 편집 위반의 대상).
struct PrepareFixture {
    PrepareFixture() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        auto token = RegisterNativeClass<PrepareHostActor>(types);
        registered = registered && token.IsOk();
        if (token) {
            actorToken = token.Value();
            hasToken = true;
        }

        WorldDesc desc;
        desc.name = "SpawnPrepare";
        desc.context = {0x53505245ull, 1u};
        desc.timeStep = {PrepareFrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        auto made = UniquePtr<RegistryEditing>::TryMake(allocator, allocator, world->Objects(),
                                                        world->Access());
        if (made) {
            editing = Move(made.Value());
        }
    }

    ~PrepareFixture() {
        editing.Reset();
        world.Reset();
        if (hasToken) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        if (!registered || !world || !editing || !world->Initialize() || !editing->Start()) {
            return false;
        }

        auto spawned = world->SpawnActor<PrepareHostActor>();
        if (!spawned) {
            return false;
        }

        other = spawned.Value();
        auto added = world->AddComponent<ReferenceProbeComponent>(other);
        if (!added) {
            return false;
        }

        otherProbe = added.Value();
        return true;
    }

    TransactionHistory& History() noexcept {
        return editing->History();
    }

    ObjectRegistry& Objects() noexcept {
        return world->Objects();
    }

    bool IsAlive(ObjectHandle handle) noexcept {
        auto state = Objects().InspectLifecycle(world->Access(), handle);
        return state && state.Value() == ObjectLifecycle::Alive;
    }

    // 파괴 요청을 정리하고 회수한다.
    bool SettleAndCollect() noexcept {
        return world->Settle().IsOk() && Objects().Collect(world->Access()).IsOk();
    }

    ObjectHandle Child(ObjectHandle outer, StringView name) noexcept {
        auto found = Objects().FindChild(world->Access(), outer, name);
        return found ? found.Value() : ObjectHandle{};
    }

    ObjectHandle OuterOf(ObjectHandle object) noexcept {
        auto outer = Objects().GetOuter(world->Access(), object);
        return outer ? outer.Value() : ObjectHandle{};
    }

    ObjectHandle Pointed(ObjectHandle owner) noexcept {
        auto read = world->With<ReferenceProbeComponent>(
            owner, [](ReferenceProbeComponent& value) noexcept { return value.strong.Handle(); });
        return read ? read.Value() : ObjectHandle{};
    }

    bool HasComponent(ObjectHandle actor, ObjectHandle component) noexcept {
        auto found = world->With<Actor>(actor, [&](Actor& value) noexcept {
            for (const ObjectHandle listed : value.Components()) {
                if (listed == component) {
                    return true;
                }
            }

            return false;
        });
        return found && found.Value();
    }

    bool PayloadIs(ObjectHandle object, int32 level, Span<const uint8> bytes) noexcept {
        auto same =
            world->With<NativePayloadObject>(object, [&](NativePayloadObject& value) noexcept {
                const Span<const uint8> payload = value.payload.View();
                if (value.level != level || payload.Size() != bytes.Size()) {
                    return false;
                }

                for (usize index = 0; index < bytes.Size(); ++index) {
                    if (payload[index] != bytes[index]) {
                        return false;
                    }
                }

                return true;
            });
        return same && same.Value();
    }

    // owner probe의 strong 참조를 기록되는 편집으로 target으로 바꾼다(관찰자가 받는 값 편집).
    bool EditPoint(ObjectHandle owner, ObjectHandle target) noexcept {
        auto lease = types.Acquire(TypeIdOf<ReferenceProbeComponent>());
        PropertyPathBuffer path;
        if (!lease || !ParsePropertyPath(lease.Value(), StringView("strong"), path)) {
            return false;
        }

        FieldValue field(allocator);
        field.kind = ValueKind::ObjectReference;
        field.reference = target;
        const ObjectHandle objects[] = {owner};
        auto edited = EditField(Objects(), world->Access(), objects, path.View(), field,
                                EditChangeKind::Committed, EditOrigin::User);
        return edited && edited.Value().written == 1;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken;
    bool hasToken = false;
    bool registered = false;
    UniquePtr<World> world;
    UniquePtr<RegistryEditing> editing;
    ObjectHandle other{};
    ObjectHandle otherProbe{};
};

// prepare의 입력과 결과다. fail이 None이 아니면 만든 뒤 그 오류로 실패한다.
struct PrepareState {
    PrepareFixture* fixture = nullptr;
    ErrorCode fail = ErrorCode::None;
    bool breakTick = false;
    bool editOutside = false;
    bool tryEntries = false;
    ObjectHandle component{};
    ObjectHandle layer{};
    // tryEntries일 때 준비 구간 안 기록 진입·명령의 결과다.
    ErrorCode spawnError = ErrorCode::None;
    ErrorCode addError = ErrorCode::None;
    ErrorCode subobjectError = ErrorCode::None;
    ErrorCode beginError = ErrorCode::None;
    ErrorCode commandError = ErrorCode::None;
    ErrorCode idleError = ErrorCode::None;
    ErrorCode undoError = ErrorCode::None;
    ErrorCode reopenError = ErrorCode::None;
};

// prepare가 쓰는 부가 byte다.
constexpr uint8 PreparedBytes[] = {4, 0, 2, 7};

// Component 하나·Actor Outer 하위 객체 하나를 만들고 필드·부가 byte·참조를 직접 쓴다.
Result<void> PrepareLayer(World& world, ObjectHandle actor, void* user) noexcept {
    PrepareState& state = *static_cast<PrepareState*>(user);
    PrepareFixture& fixture = *state.fixture;
    auto added = world.AddComponent<ReferenceProbeComponent>(actor);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    state.component = added.Value();
    RootRef<Object> layer;
    {
        ObjectAccessScope scope(world.Access());
        auto made = world.Objects().NewObject<Object>(
            world.Access(), TypeIdOf<NativePayloadObject>(), actor, PreparedLayerName);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        layer = Move(made.Value());
    }

    state.layer = layer.Handle();
    auto filled =
        world.With<NativePayloadObject>(state.layer, [](NativePayloadObject& value) noexcept {
            value.level = PreparedLevel;
            value.payload.Clear();
            return value.payload.TryAppend(Span<const uint8>(PreparedBytes));
        });
    if (!filled) {
        return Result<void>::Failure(filled.Error());
    }

    auto linked = world.With<ReferenceProbeComponent>(
        state.component, [&](ReferenceProbeComponent& value) noexcept {
            return world.Objects().SetReference(world.Access(), state.component, value.strong,
                                                state.layer);
        });
    if (!linked) {
        return Result<void>::Failure(linked.Error());
    }

    if (state.tryEntries) {
        TransactionHistory& history = fixture.History();
        state.spawnError = PrepareErrorOf(SpawnActorRecorded<PrepareHostActor>(history, world));
        state.addError =
            PrepareErrorOf(AddComponentRecorded<ReferenceProbeComponent>(history, world, actor));
        state.subobjectError = PrepareErrorOf(
            NewSubobjectRecorded<NativePayloadObject>(history, world, actor, "Nested"));
        state.beginError = PrepareErrorOf(history.Begin("Nested"));
        state.commandError = PrepareErrorOf(history.CheckCommandEntry());
        state.idleError = PrepareErrorOf(history.CheckIdle());
        state.undoError = PrepareErrorOf(history.Undo());
        state.reopenError = PrepareErrorOf(history.BeginSpawnPrepare());
    }

    if (state.breakTick) {
        auto broken = world.With<PrepareHostActor>(
            actor, [](PrepareHostActor& value) noexcept { value.BreakTick(); });
        if (!broken) {
            return Result<void>::Failure(broken.Error());
        }
    }

    if (state.editOutside && !fixture.EditPoint(fixture.otherProbe, fixture.other)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (state.fail != ErrorCode::None) {
        return Result<void>::Failure(state.fail);
    }

    return Result<void>::Success();
}

// 기록 없는 변경 통지 수를 센다.
class PrepareUnrecordedProbe final : public TransactionListener {
public:
    void OnTransactionEvent(const TransactionEvent& event) noexcept override {
        unrecorded += event.kind == TransactionEventKind::Unrecorded ? 1u : 0u;
    }

    uint32 unrecorded = 0;
};

// 준비 구간 값 편집 위반 Error 로그를 센다.
class PrepareViolationSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        violations += event.level == LogLevel::Error &&
                              event.messageTemplate ==
                                  StringView("A recorded edit ran inside a spawn prepare; prepare "
                                             "writes the new actor's fields directly")
                          ? 1u
                          : 0u;
        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 violations = 0;
};

// 위반 로그를 잡는 Manual LogSystem이다(시험 하나 동안 설치).
struct PrepareLogs {
    PrepareLogs() noexcept : logs(allocator, MakeConfig()) {
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Trace;
        return config;
    }

    bool Start() noexcept {
        return logs.AddSink(sink).IsOk() && logs.Start().IsOk();
    }

    SystemAllocator allocator;
    PrepareViolationSink sink;
    LogSystem logs;
};

} // namespace

// 생성 기록 하나가 prepare가 만든 Component·Actor Outer 하위 객체·필드·부가 byte·참조를 담는다:
// undo가 모두 없애고 redo가 같은 handle·이름·Outer·값으로 되살린다(여러 번).
TEST(SpawnPrepare_RecordsPreparedSubtree) {
    PrepareFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    PrepareState state;
    state.fixture = &fixture;
    ObjectHandle actor;
    {
        TransactionScope scope(history, "New Terrain");
        auto spawned = SpawnActorRecorded<PrepareHostActor>(history, world, {},
                                                            SpawnPrepare{&PrepareLayer, &state});
        REQUIRE(spawned);
        actor = spawned.Value();
    }

    REQUIRE(history.UndoCount() == 1);
    CHECK(!history.IsPreparingSpawn());
    CHECK(fixture.OuterOf(state.layer) == actor);
    CHECK(fixture.Pointed(state.component) == state.layer);
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = history.Undo();
        REQUIRE(undone);
        CHECK(undone.Value().structuralFailed == 0);
        REQUIRE(fixture.SettleAndCollect());
        CHECK(!fixture.IsAlive(actor));
        CHECK(!fixture.IsAlive(state.component));
        CHECK(!fixture.IsAlive(state.layer));
        auto redone = history.Redo();
        REQUIRE(redone);
        CHECK(redone.Value().structuralFailed == 0);
        CHECK(redone.Value().nativeDataFailed == 0);
        CHECK(fixture.IsAlive(actor));
        CHECK(fixture.IsAlive(state.component));
        CHECK(fixture.IsAlive(state.layer));
        CHECK(fixture.HasComponent(actor, state.component));
        CHECK(fixture.OuterOf(state.layer) == actor);
        CHECK(fixture.Child(actor, PreparedLayerName) == state.layer);
        CHECK(fixture.Pointed(state.component) == state.layer);
        CHECK(fixture.PayloadIs(state.layer, PreparedLevel, PreparedBytes));
    }
}

// prepare 실패: 오류를 돌려주고 Actor·Component·하위 객체가 끝나며 기록이 없고 바뀜을 알린다.
TEST(SpawnPrepare_PrepareFailureDeletesActor) {
    PrepareFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    PrepareUnrecordedProbe probe;
    REQUIRE(history.AddListener(probe));
    PrepareState state;
    state.fixture = &fixture;
    state.fail = ErrorCode::Unsupported;
    {
        TransactionScope scope(history, "New Terrain");
        auto spawned = SpawnActorRecorded<PrepareHostActor>(history, world, {},
                                                            SpawnPrepare{&PrepareLayer, &state});
        CHECK(PrepareErrorOf(spawned) == ErrorCode::Unsupported);
    }

    CHECK(history.UndoCount() == 0);
    CHECK(probe.unrecorded == 1);
    CHECK(!history.IsPreparingSpawn());
    REQUIRE(fixture.SettleAndCollect());
    CHECK(!state.component.IsNull() && !fixture.IsAlive(state.component));
    CHECK(!state.layer.IsNull() && !fixture.IsAlive(state.layer));
    CHECK(fixture.IsAlive(fixture.other));
    history.RemoveListener(probe);
}

// FinishSpawning 실패(잘못된 Tick 설정): 같은 정리 뒤 그 오류다.
TEST(SpawnPrepare_FinishSpawningFailureDeletesActor) {
    PrepareFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    PrepareUnrecordedProbe probe;
    REQUIRE(history.AddListener(probe));
    PrepareState state;
    state.fixture = &fixture;
    state.breakTick = true;
    {
        TransactionScope scope(history, "New Terrain");
        auto spawned = SpawnActorRecorded<PrepareHostActor>(history, world, {},
                                                            SpawnPrepare{&PrepareLayer, &state});
        CHECK(PrepareErrorOf(spawned) == ErrorCode::InvalidArgument);
    }

    CHECK(history.UndoCount() == 0);
    CHECK(probe.unrecorded == 1);
    REQUIRE(fixture.SettleAndCollect());
    CHECK(!fixture.IsAlive(state.component));
    CHECK(!fixture.IsAlive(state.layer));
    history.RemoveListener(probe);
}

// 준비 구간 안의 기록 진입점·Transaction 열기·명령·undo·이중 열기는 Busy다(열린 Transaction이
// 있을 때와 없을 때 모두). Spawn 자신은 성공한다.
TEST(SpawnPrepare_EntriesInsidePrepareAreBusy) {
    for (uint32 open = 0; open < 2; ++open) {
        PrepareFixture fixture;
        REQUIRE(fixture.Start());
        World& world = *fixture.world;
        TransactionHistory& history = fixture.History();
        PrepareState state;
        state.fixture = &fixture;
        state.tryEntries = true;
        UniquePtr<TransactionScope> scope;
        if (open == 1) {
            auto made = UniquePtr<TransactionScope>::TryMake(fixture.allocator, history, "Spawn");
            REQUIRE(made);
            scope = Move(made.Value());
        }

        auto spawned = SpawnActorRecorded<PrepareHostActor>(history, world, {},
                                                            SpawnPrepare{&PrepareLayer, &state});
        REQUIRE(spawned);
        scope.Reset();
        CHECK(state.spawnError == ErrorCode::Busy);
        CHECK(state.addError == ErrorCode::Busy);
        CHECK(state.subobjectError == ErrorCode::Busy);
        CHECK(state.beginError == ErrorCode::Busy);
        CHECK(state.commandError == ErrorCode::Busy);
        CHECK(state.idleError == ErrorCode::Busy);
        CHECK(state.undoError == ErrorCode::Busy);
        CHECK(state.reopenError == ErrorCode::Busy);
        CHECK(fixture.Child(spawned.Value(), "Nested").IsNull());
        CHECK(history.UndoCount() == open);
        CHECK(!history.IsPreparingSpawn());
    }
}

// prepare 안 값 편집은 기록되지 않고 Error로 알려지며 Spawn이 Busy로 실패해 정리된다.
TEST(SpawnPrepare_EditInsidePrepareFailsSpawn) {
    PrepareLogs capture;
    REQUIRE(capture.Start());
    LogInstallScope installed(capture.logs);

    PrepareFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    PrepareState state;
    state.fixture = &fixture;
    state.editOutside = true;
    {
        TransactionScope scope(history, "New Terrain");
        auto spawned = SpawnActorRecorded<PrepareHostActor>(history, world, {},
                                                            SpawnPrepare{&PrepareLayer, &state});
        CHECK(PrepareErrorOf(spawned) == ErrorCode::Busy);
    }

    capture.logs.Pump();
    CHECK(capture.sink.violations == 1);
    CHECK(history.UndoCount() == 0);
    CHECK(!history.IsPreparingSpawn());
    // 편집은 일어났지만 기록에 없다.
    CHECK(fixture.Pointed(fixture.otherProbe) == fixture.other);
    REQUIRE(fixture.SettleAndCollect());
    CHECK(!fixture.IsAlive(state.component));
    CHECK(!fixture.IsAlive(state.layer));
}

// null function은 InvalidArgument이고 아무것도 바꾸지 않는다.
TEST(SpawnPrepare_NullFunctionIsInvalid) {
    PrepareFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    usize before = 0;
    REQUIRE(world.With<Level>(world.PersistentLevel(),
                              [&](Level& level) noexcept { before = level.Actors().Size(); }));
    {
        TransactionScope scope(history, "New Terrain");
        CHECK(PrepareErrorOf(SpawnActorRecorded<PrepareHostActor>(
                  history, world, {}, SpawnPrepare{})) == ErrorCode::InvalidArgument);
    }

    usize after = 0;
    REQUIRE(world.With<Level>(world.PersistentLevel(),
                              [&](Level& level) noexcept { after = level.Actors().Size(); }));
    CHECK(after == before);
    CHECK(history.UndoCount() == 0);
}

// 열린 Transaction 밖: 같은 순서로 기록 없이 만들고 바뀜을 알린다.
TEST(SpawnPrepare_WithoutTransaction) {
    PrepareFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    PrepareUnrecordedProbe probe;
    REQUIRE(history.AddListener(probe));
    PrepareState state;
    state.fixture = &fixture;
    auto spawned = SpawnActorRecorded<PrepareHostActor>(history, world, {},
                                                        SpawnPrepare{&PrepareLayer, &state});
    REQUIRE(spawned);
    CHECK(history.UndoCount() == 0);
    CHECK(probe.unrecorded == 1);
    CHECK(fixture.HasComponent(spawned.Value(), state.component));
    CHECK(fixture.OuterOf(state.layer) == spawned.Value());
    CHECK(fixture.PayloadIs(state.layer, PreparedLevel, PreparedBytes));
    history.RemoveListener(probe);
}

// 준비 구간 직접 쓰기: 이중 열기 Busy, 위반 없는 닫기 성공, 위반 있는 닫기 Busy(구간은 닫힌다).
TEST(SpawnPrepare_SectionOpenClose) {
    PrepareLogs capture;
    REQUIRE(capture.Start());
    LogInstallScope installed(capture.logs);

    PrepareFixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    REQUIRE(history.BeginSpawnPrepare());
    CHECK(PrepareErrorOf(history.BeginSpawnPrepare()) == ErrorCode::Busy);
    CHECK(history.IsPreparingSpawn());
    CHECK(PrepareErrorOf(history.CheckStructuralEntry()) == ErrorCode::Busy);
    CHECK(PrepareErrorOf(history.PushUndoBarrier()) == ErrorCode::Busy);
    CHECK(PrepareErrorOf(history.Reset()) == ErrorCode::Busy);
    CHECK(PrepareErrorOf(history.BeginObjectReplace()) == ErrorCode::Busy);
    CHECK(history.EndSpawnPrepare().IsOk());
    CHECK(!history.IsPreparingSpawn());
    CHECK(PrepareErrorOf(history.CheckStructuralEntry()) == ErrorCode::NotFound);

    REQUIRE(history.BeginSpawnPrepare());
    CHECK(fixture.EditPoint(fixture.otherProbe, fixture.other));
    CHECK(PrepareErrorOf(history.EndSpawnPrepare()) == ErrorCode::Busy);
    CHECK(!history.IsPreparingSpawn());
    capture.logs.Pump();
    CHECK(capture.sink.violations == 1);
}

} // namespace spawn_prepare_tests_file

#endif
