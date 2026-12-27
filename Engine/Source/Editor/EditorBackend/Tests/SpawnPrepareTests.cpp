#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/StructuralStep.h>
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
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

#include "PackageTrackerTestSupport.h"

// 준비 단계가 있는 기록 Spawn 시험이다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.15절 DS1 —
// 지형 TNR22): prepare가 만든 Component·Actor Outer 일반 하위 객체·필드·부가 byte가 생성 기록
// 하나로 undo·redo 왕복, prepare·FinishSpawning 실패의 정리, 준비 구간의 기록 진입 Busy와 값 편집
// 위반, null function, 열린 Transaction 밖, 준비 구간 이중 열기. ComponentPrepare_*는 준비 단계가
// 있는 기록 Component 추가다(Docs/Design/Terrain 7.9.3절 TNR24).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace spawn_prepare_tests_file {

using editor::ActorSpawn;
using editor::AddComponentRecorded;
using editor::AddComponentsRecorded;
using editor::ComponentAdd;
using editor::ComponentPrepare;
using editor::NewSubobjectRecorded;
using editor::ObjectRemapTable;
using editor::RegistryEditing;
using editor::SpawnActorRecorded;
using editor::SpawnActorsRecorded;
using editor::SpawnPrepare;
using editor::StructuralStep;
using editor::TransactionEvent;
using editor::TransactionEventKind;
using editor::TransactionHistory;
using editor::TransactionListener;
using editor::TransactionScope;
using editor::package_tracker_test::TestPackageId;
using editor::package_tracker_test::TestPackageTracker;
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

// prepare가 Component에 쓰는 부모 기준 위치(cm)다.
constexpr Vec3d PreparedLocation(100.0, 200.0, 300.0);

// PrepareHostComponent가 등록될 때 본 것이다.
struct PrepareRegisterWatch {
    uint32 count = 0;
    Vec3d location{};
};

PrepareRegisterWatch g_prepareRegister;

// Component 추가 준비의 대상이다. 등록 때 위치를 남기고 잘못된 Tick 설정을 prepare가 쓸 수 있게
// 연다.
class PrepareHostComponent final : public SceneComponent {
    ROCKS_NATIVE_TYPE(PrepareHostComponent, SceneComponent, 0x5a90c7e213fb4d68ull,
                      0xb1e84f6d2097ca35ull)

public:
    explicit PrepareHostComponent(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }

    Result<void> OnRegister() noexcept override {
        ++g_prepareRegister.count;
        g_prepareRegister.location = RelativeLocation();
        return SceneComponent::OnRegister();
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

        auto componentTypeToken = RegisterNativeClass<PrepareHostComponent>(types);
        registered = registered && componentTypeToken.IsOk();
        if (componentTypeToken) {
            componentToken = componentTypeToken.Value();
            hasComponentToken = true;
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
        if (hasComponentToken) {
            CHECK(types.Unregister(componentToken).IsOk());
        }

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

    usize ComponentCount(ObjectHandle actor) noexcept {
        auto count = world->With<Actor>(
            actor, [](Actor& value) noexcept { return value.Components().Size(); });
        return count ? count.Value() : 0;
    }

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        auto root =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    bool IsRegistered(ObjectHandle component) noexcept {
        auto read = world->With<Component>(
            component, [](Component& value) noexcept { return value.IsRegistered(); });
        return read && read.Value();
    }

    Vec3d LocationOf(ObjectHandle component) noexcept {
        auto read = world->With<SceneComponent>(
            component, [](SceneComponent& value) noexcept { return value.RelativeLocation(); });
        return read ? read.Value() : Vec3d(-1.0, -1.0, -1.0);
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

    // owner probe의 strong 참조를 기록되는 편집으로 target으로 바꾼다(관찰자가 받는 값 편집 —
    // origin이 Undo면 기록부 밖 코어 적용과 같은 출처다).
    bool EditPoint(ObjectHandle owner, ObjectHandle target,
                   EditOrigin origin = EditOrigin::User) noexcept {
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
                                EditChangeKind::Committed, origin);
        return edited && edited.Value().written == 1;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken;
    bool hasToken = false;
    TypeRegistrationToken componentToken;
    bool hasComponentToken = false;
    bool registered = false;
    UniquePtr<World> world;
    UniquePtr<RegistryEditing> editing;
    ObjectHandle other{};
    ObjectHandle otherProbe{};
};

// 아무것도 하지 않는 구조 단계다(준비 구간 안 RecordStructural이 Busy인지 본다).
class PrepareNoopStep final : public StructuralStep {
public:
    Result<void> CheckApply() const noexcept override {
        return Result<void>::Success();
    }

    Result<void> Apply(bool) noexcept override {
        return Result<void>::Success();
    }

    usize AppendChanged(Array<ObjectHandle>&, Array<ObjectHandle>&) const noexcept override {
        return 0;
    }

    bool Covers(ObjectHandle) const noexcept override {
        return false;
    }

    // World 객체 handle을 쥐지 않는다(15장 15.13절 4 — 명시적 무동작).
    Result<bool> RemapObjects(const ObjectRemapTable&) noexcept override {
        return Result<bool>::Success(false);
    }

    usize BoxCount() const noexcept override {
        return 0;
    }
};

// prepare의 입력과 결과다. fail이 None이 아니면 만든 뒤 그 오류로 실패한다.
struct PrepareState {
    PrepareFixture* fixture = nullptr;
    ErrorCode fail = ErrorCode::None;
    bool breakTick = false;
    bool editOutside = false;
    // editOutside 편집의 출처다(Undo면 기록부 밖 코어 적용).
    EditOrigin editOrigin = EditOrigin::User;
    bool tryEntries = false;
    // 참이면 준비 구간 안에서 비우기를 예약하고 그때 기록 수를 남긴다.
    bool requestReset = false;
    usize undoCountInside = 0;
    ObjectHandle actor{};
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
    ErrorCode recordError = ErrorCode::None;
};

// prepare가 쓰는 부가 byte다.
constexpr uint8 PreparedBytes[] = {4, 0, 2, 7};

// Component 하나·Actor Outer 하위 객체 하나를 만들고 필드·부가 byte·참조를 직접 쓴다.
Result<void> PrepareLayer(World& world, ObjectHandle actor, void* user) noexcept {
    PrepareState& state = *static_cast<PrepareState*>(user);
    PrepareFixture& fixture = *state.fixture;
    state.actor = actor;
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
        // 열린 Transaction이면 바깥 Spawn이 확보한 자리가 있다 — 그 자리를 쓰지 않는다.
        auto made = UniquePtr<PrepareNoopStep>::TryMake(fixture.allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        UniquePtr<StructuralStep> step = Move(made.Value());
        state.recordError = PrepareErrorOf(history.RecordStructural(step));
    }

    if (state.requestReset) {
        fixture.History().RequestReset();
        state.undoCountInside = fixture.History().UndoCount();
    }

    if (state.breakTick) {
        auto broken = world.With<PrepareHostActor>(
            actor, [](PrepareHostActor& value) noexcept { value.BreakTick(); });
        if (!broken) {
            return Result<void>::Failure(broken.Error());
        }
    }

    if (state.editOutside &&
        !fixture.EditPoint(fixture.otherProbe, fixture.other, state.editOrigin)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (state.fail != ErrorCode::None) {
        return Result<void>::Failure(state.fail);
    }

    return Result<void>::Success();
}

// Component 추가 준비의 입력과 결과다. fail이 None이 아니면 쓴 뒤 그 오류로 실패한다.
struct PrepareSceneState {
    PrepareFixture* fixture = nullptr;
    ErrorCode fail = ErrorCode::None;
    bool breakTick = false;
    bool editOutside = false;
    uint32 calls = 0;
    bool wasRegistered = false;
    ObjectHandle component{};
};

// 등록 전 Component에 위치를 직접 쓴다.
Result<void> PrepareScene(World& world, ObjectHandle component, void* user) noexcept {
    PrepareSceneState& state = *static_cast<PrepareSceneState*>(user);
    ++state.calls;
    state.component = component;
    state.wasRegistered = state.fixture->IsRegistered(component);
    auto placed =
        world.With<PrepareHostComponent>(component, [&](PrepareHostComponent& value) noexcept {
            if (state.breakTick) {
                value.BreakTick();
            }

            return value.SetRelativeLocation(PreparedLocation);
        });
    if (!placed) {
        return Result<void>::Failure(placed.Error());
    }

    if (state.editOutside &&
        !state.fixture->EditPoint(state.fixture->otherProbe, state.fixture->other)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return state.fail == ErrorCode::None ? Result<void>::Success()
                                         : Result<void>::Failure(state.fail);
}

// 기록 없는 변경 통지 수와 watched 패키지가 그 목록에 든 수를 센다. world·actor가 있으면
// HistoryChanged(비우기 통지) 때 actor가 FinishSpawning을 마쳤는지 본다.
class PrepareUnrecordedProbe final : public TransactionListener {
public:
    void OnTransactionEvent(const TransactionEvent& event) noexcept override {
        if (event.kind == TransactionEventKind::HistoryChanged && world != nullptr &&
            actor != nullptr && !actor->IsNull()) {
            auto read =
                world->With<Actor>(*actor, [](Actor& value) noexcept { return value.GetState(); });
            historySawFinished = read && read.Value() != ActorState::Constructed;
            ++historyChanges;
        }

        if (event.kind != TransactionEventKind::Unrecorded) {
            return;
        }

        ++unrecorded;
        for (const AssetId& package : event.packages) {
            watchedListed += package == watched ? 1u : 0u;
        }
    }

    uint32 unrecorded = 0;
    AssetId watched{};
    uint32 watchedListed = 0;
    // HistoryChanged 때 볼 World와 actor handle 자리다(둘 다 있어야 본다).
    World* world = nullptr;
    const ObjectHandle* actor = nullptr;
    uint32 historyChanges = 0;
    bool historySawFinished = false;
};

// 준비 구간 값 편집 위반 Error 로그와 Transaction 밖 Spawn Warning을 센다.
class PrepareViolationSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        violations += event.level == LogLevel::Error &&
                              event.messageTemplate ==
                                  StringView("A recorded edit ran inside a spawn prepare; prepare "
                                             "writes the new actor's fields directly")
                          ? 1u
                          : 0u;
        outsideSpawns += event.level == LogLevel::Warning &&
                                 event.messageTemplate ==
                                     StringView("{Count} actor(s) starting at #{Slot} were spawned "
                                                "outside a transaction; they cannot be undone")
                             ? 1u
                             : 0u;
        outsideAdds += event.level == LogLevel::Warning &&
                               event.messageTemplate ==
                                   StringView("Component #{Slot} was added outside a transaction; "
                                              "it cannot be undone")
                           ? 1u
                           : 0u;
        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 violations = 0;
    uint32 outsideSpawns = 0;
    uint32 outsideAdds = 0;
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
    CHECK(!state.actor.IsNull() && !fixture.IsAlive(state.actor));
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
    CHECK(!state.actor.IsNull() && !fixture.IsAlive(state.actor));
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
        CHECK(state.recordError == ErrorCode::Busy);
        CHECK(fixture.Child(spawned.Value(), "Nested").IsNull());
        CHECK(history.UndoCount() == open);
        CHECK(!history.IsPreparingSpawn());
    }
}

// prepare 안 값 편집은 기록되지 않고 Error로 알려지며 Spawn이 Busy로 실패해 정리된다(열린
// Transaction 안·밖, 출처 User·Undo 모두 — Undo 출처는 기록부 밖 코어 적용). 고친 객체가 다른
// 패키지면 그 패키지가 dirty이고 바뀜 알림 목록에 든다.
TEST(SpawnPrepare_EditInsidePrepareFailsSpawn) {
    constexpr EditOrigin Origins[] = {EditOrigin::User, EditOrigin::Undo};
    for (uint32 open = 0; open < 2; ++open) {
        for (const EditOrigin origin : Origins) {
            PrepareLogs capture;
            REQUIRE(capture.Start());
            LogInstallScope installed(capture.logs);

            TestPackageTracker tracker;
            PrepareFixture fixture;
            REQUIRE(fixture.Start());
            World& world = *fixture.world;
            TransactionHistory& history = fixture.History();
            const AssetId otherPackage = TestPackageId(1);
            REQUIRE(tracker.Open(otherPackage));
            REQUIRE(tracker.Assign(fixture.otherProbe, otherPackage));
            history.SetPackageTracker(&tracker);
            PrepareUnrecordedProbe probe;
            probe.watched = otherPackage;
            REQUIRE(history.AddListener(probe));
            PrepareState state;
            state.fixture = &fixture;
            state.editOutside = true;
            state.editOrigin = origin;
            UniquePtr<TransactionScope> scope;
            if (open == 1) {
                auto made =
                    UniquePtr<TransactionScope>::TryMake(fixture.allocator, history, "New Terrain");
                REQUIRE(made);
                scope = Move(made.Value());
            }

            auto spawned = SpawnActorRecorded<PrepareHostActor>(
                history, world, {}, SpawnPrepare{&PrepareLayer, &state});
            CHECK(PrepareErrorOf(spawned) == ErrorCode::Busy);
            scope.Reset();

            capture.logs.Pump();
            CHECK(capture.sink.violations == 1);
            CHECK(history.UndoCount() == 0);
            CHECK(!history.IsPreparingSpawn());
            CHECK(probe.unrecorded == 1);
            CHECK(probe.watchedListed == 1);
            CHECK(tracker.Dirty(otherPackage));
            // 편집은 일어났지만 기록에 없다.
            CHECK(fixture.Pointed(fixture.otherProbe) == fixture.other);
            REQUIRE(fixture.SettleAndCollect());
            CHECK(!state.actor.IsNull() && !fixture.IsAlive(state.actor));
            CHECK(!fixture.IsAlive(state.component));
            CHECK(!fixture.IsAlive(state.layer));
            history.RemoveListener(probe);
            history.SetPackageTracker(nullptr);
        }
    }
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

// 열린 Transaction 밖: 같은 순서로 기록 없이 만들고 Warning과 함께 바뀜을 알린다.
TEST(SpawnPrepare_WithoutTransaction) {
    PrepareLogs capture;
    REQUIRE(capture.Start());
    LogInstallScope installed(capture.logs);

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
    capture.logs.Pump();
    CHECK(capture.sink.outsideSpawns == 1);
    CHECK(history.UndoCount() == 0);
    CHECK(probe.unrecorded == 1);
    CHECK(fixture.HasComponent(spawned.Value(), state.component));
    CHECK(fixture.OuterOf(state.layer) == spawned.Value());
    CHECK(fixture.PayloadIs(state.layer, PreparedLevel, PreparedBytes));
    history.RemoveListener(probe);
}

// 준비 구간 안에서 예약한 비우기는 구간을 닫을 때가 아니라 Spawn이 끝난 뒤(FinishSpawning 뒤)
// 한다.
TEST(SpawnPrepare_DeferredResetAfterSpawn) {
    PrepareFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "Earlier Spawn");
        REQUIRE(SpawnActorRecorded<PrepareHostActor>(history, world));
    }

    REQUIRE(history.UndoCount() == 1);
    PrepareState state;
    state.fixture = &fixture;
    state.requestReset = true;
    PrepareUnrecordedProbe probe;
    probe.world = &world;
    probe.actor = &state.actor;
    REQUIRE(history.AddListener(probe));
    auto spawned = SpawnActorRecorded<PrepareHostActor>(history, world, {},
                                                        SpawnPrepare{&PrepareLayer, &state});
    REQUIRE(spawned);
    CHECK(state.undoCountInside == 1);
    // 기록 없는 Spawn은 HistoryChanged를 내지 않는다 — 이 통지는 비우기의 것이다.
    CHECK(probe.historyChanges == 1);
    CHECK(probe.historySawFinished);
    CHECK(history.UndoCount() == 0);
    CHECK(!history.ResetRequested());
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

// 준비 단계가 있는 Component 추가다(Docs/Design/Terrain 7.9.3절 TNR24): prepare는 등록 전에 돌고
// 등록 hook은 prepare가 쓴 값을 본다. undo가 없애고 redo가 prepare 없이 같은 handle·위치·값으로
// 되살린다.
TEST(ComponentPrepare_RegistersAfterPrepareAndRoundTrips) {
    PrepareFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    g_prepareRegister = PrepareRegisterWatch{};
    PrepareSceneState state;
    state.fixture = &fixture;
    ObjectHandle component;
    {
        TransactionScope scope(history, "Add Tile");
        auto added = AddComponentRecorded<PrepareHostComponent>(
            history, world, fixture.other, ComponentPrepare{&PrepareScene, &state});
        REQUIRE(added);
        component = added.Value();
        Array<ObjectHandle> created(fixture.allocator);
        REQUIRE(history.AppendCreated(created));
        CHECK(created.Contains(component) && !created.Contains(fixture.other));
    }

    Array<ObjectHandle> none(fixture.allocator);
    REQUIRE(history.AppendCreated(none));
    CHECK(none.IsEmpty());
    REQUIRE(history.UndoCount() == 1);
    CHECK(!history.IsPreparingSpawn());
    CHECK(component == state.component);
    CHECK(state.calls == 1 && !state.wasRegistered);
    CHECK(g_prepareRegister.count == 1 && g_prepareRegister.location == PreparedLocation);
    CHECK(fixture.HasComponent(fixture.other, component));
    CHECK(fixture.IsRegistered(component));
    // 루트 없던 Actor라 루트가 된다(준비 단계 없는 추가와 같다).
    CHECK(fixture.RootOf(fixture.other) == component);
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = history.Undo();
        REQUIRE(undone);
        CHECK(undone.Value().structuralFailed == 0);
        REQUIRE(fixture.SettleAndCollect());
        CHECK(!fixture.IsAlive(component));
        CHECK(fixture.RootOf(fixture.other).IsNull());
        auto redone = history.Redo();
        REQUIRE(redone);
        CHECK(redone.Value().structuralFailed == 0);
        CHECK(fixture.IsAlive(component) && fixture.IsRegistered(component));
        CHECK(fixture.HasComponent(fixture.other, component));
        CHECK(fixture.RootOf(fixture.other) == component);
        CHECK(fixture.LocationOf(component) == PreparedLocation);
        CHECK(state.calls == 1);
    }
}

// prepare 실패와 등록 실패(잘못된 Tick 설정): 그 오류를 돌려주고 Component가 끝나며 기록이 없고
// 바뀜을 한 번 알린다. Actor와 원래 Component는 남는다.
TEST(ComponentPrepare_FailureDeletesComponent) {
    for (uint32 round = 0; round < 2; ++round) {
        PrepareFixture fixture;
        REQUIRE(fixture.Start());
        World& world = *fixture.world;
        TransactionHistory& history = fixture.History();
        PrepareUnrecordedProbe probe;
        REQUIRE(history.AddListener(probe));
        g_prepareRegister = PrepareRegisterWatch{};
        PrepareSceneState state;
        state.fixture = &fixture;
        state.fail = round == 0 ? ErrorCode::Unsupported : ErrorCode::None;
        state.breakTick = round == 1;
        {
            TransactionScope scope(history, "Add Tile");
            auto added = AddComponentRecorded<PrepareHostComponent>(
                history, world, fixture.other, ComponentPrepare{&PrepareScene, &state});
            CHECK(PrepareErrorOf(added) ==
                  (round == 0 ? ErrorCode::Unsupported : ErrorCode::InvalidArgument));
        }

        CHECK(history.UndoCount() == 0);
        CHECK(probe.unrecorded == 1);
        CHECK(!history.IsPreparingSpawn());
        // prepare가 실패하면 등록하지 않는다.
        CHECK(g_prepareRegister.count == round);
        REQUIRE(fixture.SettleAndCollect());
        CHECK(!state.component.IsNull() && !fixture.IsAlive(state.component));
        CHECK(fixture.RootOf(fixture.other).IsNull());
        CHECK(fixture.IsAlive(fixture.other) && fixture.IsAlive(fixture.otherProbe));
        history.RemoveListener(probe);
    }
}

// prepare 안의 기록되는 값 편집은 Error로 알려지고 추가가 Busy로 실패해 정리된다.
TEST(ComponentPrepare_EditInsidePrepareFailsAdd) {
    PrepareLogs capture;
    REQUIRE(capture.Start());
    LogInstallScope installed(capture.logs);

    PrepareFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    PrepareSceneState state;
    state.fixture = &fixture;
    state.editOutside = true;
    {
        TransactionScope scope(history, "Add Tile");
        auto added = AddComponentRecorded<PrepareHostComponent>(
            history, world, fixture.other, ComponentPrepare{&PrepareScene, &state});
        CHECK(PrepareErrorOf(added) == ErrorCode::Busy);
    }

    capture.logs.Pump();
    CHECK(capture.sink.violations == 1);
    CHECK(history.UndoCount() == 0);
    CHECK(!history.IsPreparingSpawn());
    REQUIRE(fixture.SettleAndCollect());
    CHECK(!state.component.IsNull() && !fixture.IsAlive(state.component));
}

// null function은 InvalidArgument이고 아무것도 바꾸지 않는다. 열린 Transaction 밖에서는 같은
// 순서로 기록 없이 더하고 Warning과 함께 바뀜을 알린다.
TEST(ComponentPrepare_NullFunctionAndNoTransaction) {
    PrepareLogs capture;
    REQUIRE(capture.Start());
    LogInstallScope installed(capture.logs);

    PrepareFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    PrepareUnrecordedProbe probe;
    REQUIRE(history.AddListener(probe));
    const usize before = fixture.ComponentCount(fixture.other);
    {
        TransactionScope scope(history, "Add Tile");
        CHECK(PrepareErrorOf(AddComponentRecorded<PrepareHostComponent>(
                  history, world, fixture.other, ComponentPrepare{})) ==
              ErrorCode::InvalidArgument);
    }

    CHECK(fixture.ComponentCount(fixture.other) == before);
    CHECK(history.UndoCount() == 0 && probe.unrecorded == 0);

    g_prepareRegister = PrepareRegisterWatch{};
    PrepareSceneState state;
    state.fixture = &fixture;
    auto added = AddComponentRecorded<PrepareHostComponent>(
        history, world, fixture.other, ComponentPrepare{&PrepareScene, &state});
    REQUIRE(added);
    capture.logs.Pump();
    CHECK(capture.sink.outsideAdds == 1);
    CHECK(history.UndoCount() == 0 && probe.unrecorded == 1);
    CHECK(!state.wasRegistered && g_prepareRegister.count == 1);
    CHECK(fixture.IsRegistered(added.Value()));
    CHECK(fixture.LocationOf(added.Value()) == PreparedLocation);
    CHECK(fixture.RootOf(fixture.other) == added.Value());
    history.RemoveListener(probe);
}

// 여럿을 만들어도 단계는 하나다. undo와 redo가 모두를 함께 없애고 같은 handle로 되살린다. 하나라도
// 실패하면 앞에 만든 것도 없애고 기록하지 않는다(40.15절 8).
TEST(SpawnPrepare_ManyActorsRecordOneStep) {
    PrepareFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    PrepareState states[3];
    const SpawnParams params;
    Array<ActorSpawn> spawns(fixture.allocator);
    for (PrepareState& state : states) {
        state.fixture = &fixture;
        REQUIRE(spawns.TryPushBack(ActorSpawn{ObjectTypeIdOf<PrepareHostActor>(), &params,
                                              SpawnPrepare{&PrepareLayer, &state}}));
    }

    ObjectHandle spawned[3];
    {
        TransactionScope scope(history, "New Regions");
        REQUIRE(SpawnActorsRecorded(history, world, spawns.View(), spawned));
        // 이 Transaction이 만든 것은 Actor와 그 아래 객체까지 물을 수 있다.
        Array<ObjectHandle> created(fixture.allocator);
        REQUIRE(history.AppendCreated(created));
        for (usize index = 0; index < 3; ++index) {
            CHECK(created.Contains(spawned[index]));
            CHECK(created.Contains(states[index].component));
        }

        REQUIRE(history.LastOpenStep() != nullptr);
        CHECK(history.LastOpenStep()->Objects().Size() >= 3);
    }

    REQUIRE(history.UndoCount() == 1);
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = history.Undo();
        REQUIRE(undone && undone.Value().structuralFailed == 0);
        for (usize index = 0; index < 3; ++index) {
            CHECK(!fixture.IsAlive(spawned[index]) && !fixture.IsAlive(states[index].layer));
        }

        auto redone = history.Redo();
        REQUIRE(redone && redone.Value().structuralFailed == 0);
        for (usize index = 0; index < 3; ++index) {
            CHECK(fixture.IsAlive(spawned[index]));
            CHECK(fixture.HasComponent(spawned[index], states[index].component));
            CHECK(fixture.PayloadIs(states[index].layer, PreparedLevel, PreparedBytes));
        }
    }

    PrepareState failing[2];
    failing[0].fixture = &fixture;
    failing[1].fixture = &fixture;
    failing[1].fail = ErrorCode::Unsupported;
    const ActorSpawn refused[] = {
        {ObjectTypeIdOf<PrepareHostActor>(), &params, SpawnPrepare{&PrepareLayer, &failing[0]}},
        {ObjectTypeIdOf<PrepareHostActor>(), &params, SpawnPrepare{&PrepareLayer, &failing[1]}}};
    ObjectHandle none[2];
    {
        TransactionScope scope(history, "New Regions");
        CHECK(PrepareErrorOf(SpawnActorsRecorded(history, world, refused, none)) ==
              ErrorCode::Unsupported);
        // 크기가 다르거나 비면 아무것도 하지 않는다.
        CHECK(PrepareErrorOf(
                  SpawnActorsRecorded(history, world, refused, Span<ObjectHandle>(none, 1))) ==
              ErrorCode::InvalidArgument);
        CHECK(PrepareErrorOf(SpawnActorsRecorded(history, world, {}, {})) ==
              ErrorCode::InvalidArgument);
    }

    CHECK(history.UndoCount() == 1 && none[0].IsNull() && none[1].IsNull());
    REQUIRE(fixture.SettleAndCollect());
    CHECK(!failing[0].actor.IsNull() && !fixture.IsAlive(failing[0].actor));
    CHECK(!fixture.IsAlive(failing[1].actor));
}

// Component 여럿도 같다. 루트가 없는 Actor는 받지 않는다.
TEST(ComponentPrepare_ManyComponentsRecordOneStep) {
    PrepareFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    PrepareSceneState states[2];
    states[0].fixture = &fixture;
    states[1].fixture = &fixture;
    const ComponentAdd adds[] = {{fixture.other, ObjectTypeIdOf<PrepareHostComponent>(),
                                  ComponentPrepare{&PrepareScene, &states[0]}},
                                 {fixture.other, ObjectTypeIdOf<PrepareHostComponent>(),
                                  ComponentPrepare{&PrepareScene, &states[1]}}};
    const usize before = fixture.ComponentCount(fixture.other);
    ObjectHandle added[2];
    {
        TransactionScope scope(history, "Add Tiles");
        CHECK(PrepareErrorOf(AddComponentsRecorded(history, world, adds, added)) ==
              ErrorCode::InvalidArgument);
        CHECK(fixture.ComponentCount(fixture.other) == before);
        REQUIRE(AddComponentRecorded<SceneComponent>(history, world, fixture.other));
    }

    const usize undoBefore = history.UndoCount();
    {
        TransactionScope scope(history, "Add Tiles");
        REQUIRE(AddComponentsRecorded(history, world, adds, added));
    }

    REQUIRE(history.UndoCount() == undoBefore + 1);
    CHECK(added[0] != added[1] && fixture.ComponentCount(fixture.other) == before + 3);
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = history.Undo();
        REQUIRE(undone && undone.Value().structuralFailed == 0);
        CHECK(!fixture.IsAlive(added[0]) && !fixture.IsAlive(added[1]));
        CHECK(fixture.ComponentCount(fixture.other) == before + 1);
        auto redone = history.Redo();
        REQUIRE(redone && redone.Value().structuralFailed == 0);
        CHECK(fixture.IsRegistered(added[0]) && fixture.IsRegistered(added[1]));
        CHECK(fixture.LocationOf(added[1]) == PreparedLocation);
        CHECK(fixture.ComponentCount(fixture.other) == before + 3);
    }

    states[1].fail = ErrorCode::Unsupported;
    ObjectHandle none[2];
    {
        TransactionScope scope(history, "Add Tiles");
        CHECK(PrepareErrorOf(AddComponentsRecorded(history, world, adds, none)) ==
              ErrorCode::Unsupported);
    }

    CHECK(history.UndoCount() == undoBefore + 1 && none[0].IsNull() && none[1].IsNull());
    REQUIRE(fixture.SettleAndCollect());
    CHECK(fixture.ComponentCount(fixture.other) == before + 3);
}

} // namespace spawn_prepare_tests_file

#endif
