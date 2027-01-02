#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectSlotHold.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <World/WorldLog.h>
#include <World/WorldSaveSource.h>
#include <World/WorldTypes.h>
#include <stdio.h>
#include <string.h>

// 외부 instance 수명 통로 시험이다(Docs/Design/ScriptRuntime/11-EI3-Plan.ko.md 14절 EI3b1a): 손으로
// 채운 수명 칸을 가진 파생 타입(native C++ 시험 타입 위 — Sparks 클래스와 같은 모양)으로 hook 순서·
// Tick 등록·pause·짝·경로별 실패·편집 World·Start 보류·끝 이유·계약 위반을 본다.
using namespace rocks;
namespace world_external_lifecycle_tests_file {

namespace {

// 실행 기록은 "<표지><종류>" 두 글자다. C++ hook은 소문자(a = OnAwake, e = OnEnable, s = OnStart,
// u = OnTick, f = OnFixedTick, l = OnLateTick, x = OnDisable, d = OnDestroy), 수명 통로는 같은
// 글자의 대문자다.
constexpr uint32 MaxLog = 96;
char logText[MaxLog * 2 + 1] = {};
uint32 logCount = 0;

void Record(char tag, char kind) noexcept {
    if (logCount < MaxLog) {
        logText[logCount * 2] = tag;
        logText[logCount * 2 + 1] = kind;
        ++logCount;
        logText[logCount * 2] = '\0';
    }
}

void ResetLog() noexcept {
    logCount = 0;
    logText[0] = '\0';
}

bool LogIs(const char* expected) noexcept {
    const bool same = strcmp(logText, expected) == 0;
    if (!same) {
        printf("  log = \"%s\", expected \"%s\"\n", logText, expected);
    }

    return same;
}

// 기록에 두 글자 항목이 있는지 본다.
bool Logged(char tag, char kind) noexcept {
    for (uint32 index = 0; index < logCount; ++index) {
        if (logText[index * 2] == tag && logText[index * 2 + 1] == kind) {
            return true;
        }
    }

    return false;
}

// 대문자(통로) 항목이 하나라도 있는지 본다.
bool AnyPathLogged() noexcept {
    for (uint32 index = 0; index < logCount; ++index) {
        const char kind = logText[index * 2 + 1];
        if (kind >= 'A' && kind <= 'Z') {
            return true;
        }
    }

    return false;
}

constexpr double Frame = 1.0 / 60.0;

// 다음에 만드는 시험 객체의 표지다(생성자가 가져간다 — 편입은 Awake 전에 값을 넣을 수 없다).
char nextTag = 'a';

// 시험마다 바꾸는 동작이다(표지 '\0'이면 없음).
struct Control {
    World* world = nullptr;
    // 통로 동작.
    char faultAwake = '\0';
    char errorAwake = '\0';
    char faultEnable = '\0';
    char errorEnable = '\0';
    char faultConstruct = '\0';
    char pendStart = '\0';
    // 통로가 Start를 받아 놓고 아직 부르지 않는다(pause에 붙잡힌 스크립트의 Start).
    char heldStart = '\0';
    char errorTick = '\0';
    char pendTick = '\0';
    // C++ hook 동작.
    char disableInEnable = '\0';
    char destroyInEnable = '\0';
    char destroyInTick = '\0';
    // C++ OnTick이 이 객체의 Start 보류를 푼다(같은 프레임 다음 단계 시험).
    char completeInTick = '\0';
    // 이 Component가 OnRegisterTickFunctions에서 보조 Tick 항목 0(PrePhysics)을 등록한다(15.6절).
    char tickFunctionTag = '\0';
    ObjectHandle completeTarget = {};
    Result<void> completeResult = Result<void>::Success();
    // 마지막 통로 호출의 인자다.
    bool lastAwakeFresh = false;
    bool lastAwakeSpawning = false;
    bool lastEnableSpawning = false;
    bool lastConstructFresh = false;
    bool lastConstructSpawning = false;
    ExternalEndReason lastEndReason = ExternalEndReason::Quit;
    double lastTickDelta = 0.0;
    // 마지막 Start·Tick 호출의 프레임 인자다.
    ExternalLifecycleCall lastStart;
    // 통로가 Start를 받았을 때와 BeginExternalStart 바로 뒤의 WaitsForStartHook이다.
    bool waitedInStart = false;
    bool waitedAfterBegin = true;
    ExternalLifecycleCall lastTick;
    // 참이면 C++ 생성자가 무효한 interval을 둔다(클래스 Tick 기본값의 무효 결과 시험).
    bool invalidCtorInterval = false;
    // 통로 Tick 안에서 자기 외부 Tick을 멈춘다(스크립트 bridge가 진입 끝에 부르는 자리)와 그 결과.
    char stopInTick = '\0';
    Result<void> stopResult = Result<void>::Success();
};

Control control;

class LifeActor final : public Actor {
    ROCKS_NATIVE_TYPE(LifeActor, Actor, 0x3c81e5a07d29b4f6ull, 0x9a4f0d2c71e6b358ull)

public:
    explicit LifeActor(Allocator& allocator) noexcept : Actor(allocator), tag(nextTag) {
        if (control.invalidCtorInterval) {
            PrimaryTick().intervalSeconds = -1.0;
        }
    }

    Result<void> OnAwake() noexcept override {
        Record(tag, 'a');
        return Result<void>::Success();
    }

    void OnEnable() noexcept override {
        Record(tag, 'e');
        if (control.disableInEnable == tag) {
            CHECK(SetEnabled(false).IsOk());
        }

        if (control.destroyInEnable == tag) {
            CHECK(GetWorld().DestroyActor(Handle()).IsOk());
        }
    }

    void OnStart() noexcept override {
        Record(tag, 's');
    }

    void OnTick(const TickContext&) noexcept override {
        Record(tag, 'u');
        if (control.destroyInTick == tag) {
            CHECK(GetWorld().DestroyActor(Handle()).IsOk());
        }

        if (control.completeInTick == tag) {
            control.completeResult = GetWorld().CompleteExternalStart(control.completeTarget);
        }
    }

    void OnFixedTick(const TickContext&) noexcept override {
        Record(tag, 'f');
    }

    void OnLateTick(const TickContext&) noexcept override {
        Record(tag, 'l');
    }

    void OnDisable() noexcept override {
        Record(tag, 'x');
    }

    void OnDestroy(EndPlayReason) noexcept override {
        Record(tag, 'd');
    }

    TickSettings& Ticks() noexcept {
        return PrimaryTick();
    }

    char tag;
};

class LifeComponent final : public Component {
    ROCKS_NATIVE_TYPE(LifeComponent, Component, 0xe2057a9b3c4d1f68ull, 0x41b8c6f0a3d97e25ull)

public:
    explicit LifeComponent(Allocator& allocator) noexcept : Component(allocator), tag(nextTag) {
        DeclareTickFunction(0);
    }

    void OnRegisterTickFunctions() noexcept override {
        if (control.tickFunctionTag == tag) {
            CHECK(GetWorld().RegisterTickFunction(Handle(), 0, TickFunctionSettings{}).IsOk());
        }
    }

    void OnTickFunction(uint8, const TickContext&) noexcept override {
        Record(tag, '0');
    }

    Result<void> OnAwake() noexcept override {
        Record(tag, 'a');
        return Result<void>::Success();
    }

    void OnEnable() noexcept override {
        Record(tag, 'e');
        if (control.disableInEnable == tag) {
            CHECK(SetEnabled(false).IsOk());
        }

        if (control.destroyInEnable == tag) {
            CHECK(GetWorld().DestroyComponent(Handle()).IsOk());
        }
    }

    void OnStart() noexcept override {
        Record(tag, 's');
    }

    void OnTick(const TickContext&) noexcept override {
        Record(tag, 'u');
    }

    void OnDisable() noexcept override {
        Record(tag, 'x');
    }

    void OnDestroy(EndPlayReason) noexcept override {
        Record(tag, 'd');
    }

    TickSettings& Ticks() noexcept {
        return PrimaryTick();
    }

    char tag;
};

char TagOf(ObjectHandle handle) noexcept {
    auto actor =
        control.world->With<LifeActor>(handle, [](LifeActor& value) noexcept { return value.tag; });
    if (actor) {
        return actor.Value();
    }

    auto component = control.world->With<LifeComponent>(
        handle, [](LifeComponent& value) noexcept { return value.tag; });
    return component ? component.Value() : '?';
}

Result<void> Attach(const RuntimeExternalInstanceOps&, ObjectHandle, Object&) noexcept {
    return Result<void>::Success();
}

void Release(const RuntimeExternalInstanceOps&, ObjectHandle) noexcept {
}

// 손으로 채운 수명 통로다: 기록하고 Control에 따라 Faulted·Pending·오류를 돌려준다.
Result<ExternalLifecycleOutcome> Lifecycle(const RuntimeExternalInstanceOps&, ObjectHandle handle,
                                           const ExternalLifecycleCall& call) noexcept {
    const char tag = TagOf(handle);
    using Outcome = ExternalLifecycleOutcome;
    switch (call.hook) {
    case ExternalLifecycleHook::Awake:
        Record(tag, 'A');
        control.lastAwakeFresh = call.fresh;
        control.lastAwakeSpawning = call.spawning;
        if (control.errorAwake == tag) {
            return Result<Outcome>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<Outcome>::Success(control.faultAwake == tag ? Outcome::Faulted
                                                                  : Outcome::Done);
    case ExternalLifecycleHook::Enable:
        Record(tag, 'E');
        control.lastEnableSpawning = call.spawning;
        if (control.errorEnable == tag) {
            return Result<Outcome>::Failure(ErrorCode::WrongContext);
        }

        return Result<Outcome>::Success(control.faultEnable == tag ? Outcome::Faulted
                                                                   : Outcome::Done);
    case ExternalLifecycleHook::Start:
        Record(tag, 'S');
        control.lastStart = call;
        control.waitedInStart = control.world->WaitsForStartHook(handle);
        if (control.heldStart == tag) {
            return Result<Outcome>::Success(Outcome::Pending);
        }

        control.world->BeginExternalStart(handle);
        control.waitedAfterBegin = control.world->WaitsForStartHook(handle);
        return Result<Outcome>::Success(control.pendStart == tag ? Outcome::Pending
                                                                 : Outcome::Done);
    case ExternalLifecycleHook::Tick:
        Record(tag, 'U');
        control.lastTickDelta = call.deltaSeconds;
        control.lastTick = call;
        if (control.stopInTick == tag) {
            control.stopResult = control.world->StopExternalTicks(handle);
        }

        if (control.errorTick == tag) {
            return Result<Outcome>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<Outcome>::Success(control.pendTick == tag ? Outcome::Pending : Outcome::Done);
    case ExternalLifecycleHook::FixedTick:
        Record(tag, 'F');
        return Result<Outcome>::Success(Outcome::Done);
    case ExternalLifecycleHook::LateTick:
        Record(tag, 'L');
        return Result<Outcome>::Success(Outcome::Done);
    case ExternalLifecycleHook::Disable:
        Record(tag, 'X');
        return Result<Outcome>::Success(Outcome::Done);
    case ExternalLifecycleHook::Destroy:
        Record(tag, 'D');
        control.lastEndReason = call.endReason;
        return Result<Outcome>::Success(Outcome::Done);
    case ExternalLifecycleHook::Construct:
        Record(tag, 'C');
        control.lastConstructFresh = call.fresh;
        control.lastConstructSpawning = call.spawning;
        return Result<Outcome>::Success(control.faultConstruct == tag ? Outcome::Faulted
                                                                      : Outcome::Done);
    case ExternalLifecycleHook::Count:
        break;
    }

    return Result<Outcome>::Failure(ErrorCode::InvalidArgument);
}

constexpr uint32 Bit(ExternalLifecycleHook hook) noexcept {
    return ExternalLifecycleHookBit(hook);
}

// 생성·정리 hook(Tick 계열 없음)이다.
constexpr uint32 SetupHooks =
    Bit(ExternalLifecycleHook::Awake) | Bit(ExternalLifecycleHook::Enable) |
    Bit(ExternalLifecycleHook::Start) | Bit(ExternalLifecycleHook::Disable) |
    Bit(ExternalLifecycleHook::Destroy);

// 시험 파생 타입(통로 비트 조합마다 하나)의 ID다.
enum class Kind : uint8 {
    ActorSetup,         // 생성·정리 hook
    ActorTick,          // + Tick
    ActorLate,          // + LateTick
    ActorAll,           // 모든 hook
    ComponentSetup,     // 생성·정리 hook
    ComponentTick,      // + Tick
    ActorDefaults,      // + Tick, 클래스 Tick 기본값(PostPhysics·0.5초·7)
    ActorPriority,      // + Tick, 클래스 Tick 기본값(Priority 4만)
    ComponentDefaults,  // + Tick, 클래스 Tick 기본값(PreRender·-2)
    ActorConstruct,     // + Construct(편집 World 생성 초기화)
    ComponentConstruct, // + Construct
    Count
};

constexpr uint32 KindCount = static_cast<uint32>(Kind::Count);

TypeId KindId(Kind kind) noexcept {
    return TypeId{0x45585446c0de0000ull + static_cast<uint64>(kind), 0x4c49464543594331ull};
}

// 기록·경고를 센다(Manual 모드 LogSystem에 붙여 Pump로 받는다).
class LifecycleLogCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning &&
            Contains(event.message, DiagExternalLifecycleFailed)) {
            ++failures;
        } else if (event.level == LogLevel::Warning &&
                   Contains(event.message, DiagExternalTickDefaultsInvalid)) {
            ++tickDefaults;
        } else if (event.level == LogLevel::Error &&
                   Contains(event.message, DiagExternalLifecycleContract)) {
            ++contracts;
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

    uint32 failures = 0;
    uint32 contracts = 0;
    uint32 tickDefaults = 0;
};

// 클래스 Tick 기본값(EI3b1d)이다.
constexpr ExternalTickDefaults ActorTickDefaults{ExternalTickAllSet, ExternalTickPhase::PostPhysics,
                                                 0.5, 7};
constexpr ExternalTickDefaults PriorityTickDefaults{ExternalTickPrioritySet,
                                                    ExternalTickPhase::PrePhysics, 0.0, 4};
constexpr ExternalTickDefaults ComponentTickDefaults{ExternalTickPhaseSet | ExternalTickPrioritySet,
                                                     ExternalTickPhase::PreRender, 0.0, -2};

// 게임이 파괴했다는 알림만 센다.
class DestroyCounter final : public WorldSaveSource {
public:
    Result<void> OnMainLevelPreparing(World&, AssetId) noexcept override {
        return Result<void>::Success();
    }

    bool HasSavedValues() const noexcept override {
        return false;
    }

    bool IsRespawning() const noexcept override {
        return false;
    }

    Result<void> ApplySavedValues(ConstructionContext&,
                                  Span<const StagedSavedActor>) noexcept override {
        return Result<void>::Success();
    }

    SavedActorArrival OnActorArriving(World&, ObjectHandle, const Guid&) noexcept override {
        return {};
    }

    void OnLevelReady(World&, ObjectHandle) noexcept override {
    }

    void OnPrefabSpawned(World&, const SpawnedPrefabInstance&) noexcept override {
    }

    void OnActorDestroyed(World&, ObjectHandle, const Guid& entity, bool) noexcept override {
        ++count;
        last = entity;
    }

    Result<void> ApplySavedChildValues(ConstructionContext&,
                                       const SavedChildActor&) noexcept override {
        return Result<void>::Success();
    }

    void OnChildActorArriving(World&, const SavedChildActor&) noexcept override {
    }

    void OnChildActorEnded(const Guid&, bool) noexcept override {
    }

    uint32 count = 0;
    Guid last;
};

struct Fixture {
    explicit Fixture(WorldKind kind = WorldKind::Game) noexcept
        : types(allocator), modules(types, allocator) {
        control = {};
        nextTag = 'a';
        ResetLog();
        registered =
            RegisterWorldTypes(modules).IsOk() && RegisterNative<LifeActor>() &&
            RegisterNative<LifeComponent>() &&
            Derive(Kind::ActorSetup, ObjectTypeIdOf<LifeActor>(), SetupHooks) &&
            Derive(Kind::ActorTick, ObjectTypeIdOf<LifeActor>(),
                   SetupHooks | Bit(ExternalLifecycleHook::Tick)) &&
            Derive(Kind::ActorLate, ObjectTypeIdOf<LifeActor>(),
                   SetupHooks | Bit(ExternalLifecycleHook::LateTick)) &&
            Derive(Kind::ActorAll, ObjectTypeIdOf<LifeActor>(), ExternalLifecycleAllHooks) &&
            Derive(Kind::ComponentSetup, ObjectTypeIdOf<LifeComponent>(), SetupHooks) &&
            Derive(Kind::ComponentTick, ObjectTypeIdOf<LifeComponent>(),
                   SetupHooks | Bit(ExternalLifecycleHook::Tick)) &&
            Derive(Kind::ActorDefaults, ObjectTypeIdOf<LifeActor>(),
                   SetupHooks | Bit(ExternalLifecycleHook::Tick), ActorTickDefaults) &&
            Derive(Kind::ActorPriority, ObjectTypeIdOf<LifeActor>(),
                   SetupHooks | Bit(ExternalLifecycleHook::Tick), PriorityTickDefaults) &&
            Derive(Kind::ComponentDefaults, ObjectTypeIdOf<LifeComponent>(),
                   SetupHooks | Bit(ExternalLifecycleHook::Tick), ComponentTickDefaults) &&
            Derive(Kind::ActorConstruct, ObjectTypeIdOf<LifeActor>(),
                   SetupHooks | Bit(ExternalLifecycleHook::Construct)) &&
            Derive(Kind::ComponentConstruct, ObjectTypeIdOf<LifeComponent>(),
                   SetupHooks | Bit(ExternalLifecycleHook::Construct));
        WorldDesc desc;
        desc.name = "ExternalLifecycle";
        desc.context = {0x4558544cull, 1};
        desc.timeStep = {Frame, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
            control.world = world.Get();
        }
    }

    ~Fixture() {
        world.Reset();
        control.world = nullptr;
        while (tokenCount != 0) {
            CHECK(types.Unregister(tokens[--tokenCount]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    template <class T>
    bool RegisterNative() noexcept {
        auto token = RegisterNativeClass<T>(types);
        return token && Keep(token.Value());
    }

    bool Keep(TypeRegistrationToken token) noexcept {
        if (tokenCount == MaxTokens) {
            return false;
        }

        tokens[tokenCount++] = token;
        return true;
    }

    // native 기반 위에 수명 칸을 채운 파생 타입을 등록한다(ScriptRuntime의 Sparks 클래스 등록과
    // 같은 모양 — 같은 C++ 객체, 기반 필드·subobject 표, 바뀐 instance hook).
    // revise면 그 kind의 새 revision으로 등록한다(Sparks R2 reload의 모양 — ScriptRuntime 28장
    // 32.9절).
    bool Derive(Kind kind, TypeId base, uint32 hooks, const ExternalTickDefaults& tickDefaults = {},
                bool revise = false) noexcept {
        auto lease = types.Acquire(base);
        if (!lease) {
            return false;
        }

        const TypeSchema& baseSchema = lease.Value().Schema();
        const RuntimeTypeOps& baseOps = lease.Value().Ops();
        const uint32 index = static_cast<uint32>(kind);
        snprintf(names[index], sizeof(names[index]), "ExternalLife%u", index);
        TypeSchema schema = baseSchema;
        schema.id = KindId(kind);
        schema.version = 1;
        schema.name = Span<const char>(names[index], strlen(names[index]));
        schema.baseType = base;
        schema.flags = baseSchema.flags & ~static_cast<uint32>(TypeFlags::Abstract);
        schema.toolName = {};
        schema.functions = {};
        RuntimeTypeOps ops;
        ops.size = baseOps.size;
        ops.alignment = baseOps.alignment;
        ops.nativeType = baseOps.nativeType;
        ops.construct = baseOps.construct;
        ops.destroy = baseOps.destroy;
        ops.trace = baseOps.trace;
        ops.fields = baseOps.fields;
        ops.nativeBaseType = baseOps.nativeType;
        ops.parallelTraceSafe = baseOps.parallelTraceSafe;
        ops.referenceSlotCount = baseOps.referenceSlotCount;
        ops.hasStrongReferences = baseOps.hasStrongReferences;
        ops.completeFieldLayout = baseOps.completeFieldLayout;
        ops.ancestorFieldLayout = baseOps.ancestorFieldLayout;
        ops.generatedFieldCodecs = baseOps.generatedFieldCodecs;
        ops.referenceLayout = baseOps.referenceLayout;
        ops.events = baseOps.events;
        ops.subobjects = baseOps.subobjects;
        ops.subobjectListAccess = baseOps.subobjectListAccess;
        ops.subobjectRootAccess = baseOps.subobjectRootAccess;
        ops.subobjectAttachAccess = baseOps.subobjectAttachAccess;
        ops.editHooks = baseOps.editHooks;
        ops.externalInstance.attach = &Attach;
        ops.externalInstance.release = &Release;
        ops.externalInstance.lifecycleHooks = hooks;
        ops.externalInstance.lifecycle = &Lifecycle;
        ops.externalInstance.tickDefaults = tickDefaults;
        if (revise) {
            auto next = types.RegisterRevision(tokens[kindTokens[index]], schema, Move(ops));
            if (next) {
                tokens[kindTokens[index]] = next.Value();
            }

            return static_cast<bool>(next);
        }

        kindTokens[index] = tokenCount;
        auto token = types.Register(schema, Move(ops));
        return token && Keep(token.Value());
    }

    // object를 kind의 지금 revision으로 바꾸고 World 통로 상태를 맞춘다(previous는 옛 revision의
    // Tick 기본값 — 스크립트 bridge가 하는 일).
    Result<void> Replace(ObjectHandle object, Kind kind,
                         const ExternalTickDefaults& previous) noexcept {
        auto lease = types.Acquire(KindId(kind));
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        if (auto replaced =
                world->Objects().ReplaceRevision(world->Access(), object, lease.Value());
            !replaced) {
            return Result<void>::Failure(replaced.Error());
        }

        return world->ApplyExternalRevision(object, previous);
    }

    bool Start() noexcept {
        return world->Initialize().IsOk() && world->BeginPlay().IsOk();
    }

    // AdoptActors로 넣을 Actor를 만든다.
    bool Build(char tag, RootRef<Object>& out) noexcept {
        auto permit = world->BeginExternalCreation();
        if (!permit) {
            return false;
        }

        auto context = permit.Value().CreateContext(allocator);
        if (!context) {
            return false;
        }

        nextTag = tag;
        auto actor = context.Value()->Create<Actor>(KindId(Kind::ActorSetup));
        if (!actor) {
            return false;
        }

        const ObjectHandle roots[] = {actor.Value()};
        return context.Value()
            ->Commit(Span<const ObjectHandle>(roots, 1), Span<RootRef<Object>>(&out, 1))
            .IsOk();
    }

    bool Tick() noexcept {
        return world->Tick(Frame).IsOk();
    }

    // kind 타입 Actor를 표지 tag로 만든다. configure는 FinishSpawning 전에 C++ Tick 설정을 고친다.
    template <class Configure>
    Result<ObjectHandle> SpawnWith(Kind kind, char tag, Configure&& configure,
                                   const SpawnParams& params = {}) noexcept {
        nextTag = tag;
        auto actor = world->SpawnActorDeferred(KindId(kind), params);
        if (!actor) {
            return actor;
        }

        auto configured = world->With<LifeActor>(
            actor.Value(), [&](LifeActor& value) noexcept { configure(value.Ticks()); });
        if (!configured) {
            return Result<ObjectHandle>::Failure(configured.Error());
        }

        if (auto finished = world->FinishSpawning(actor.Value()); !finished) {
            return Result<ObjectHandle>::Failure(finished.Error());
        }

        return actor;
    }

    Result<ObjectHandle> Spawn(Kind kind, char tag) noexcept {
        return SpawnWith(kind, tag, [](TickSettings&) noexcept {});
    }

    Result<ObjectHandle> AddComponent(ObjectHandle actor, Kind kind, char tag) noexcept {
        nextTag = tag;
        return world->AddComponent(actor, KindId(kind));
    }

    bool SetEnabled(ObjectHandle object, bool enabled) noexcept {
        if (world->GetActorState(object)) {
            return world
                ->With<Actor>(
                    object, [enabled](Actor& value) noexcept { return value.SetEnabled(enabled); })
                .IsOk();
        }

        return world
            ->With<Component>(
                object, [enabled](Component& value) noexcept { return value.SetEnabled(enabled); })
            .IsOk();
    }

    static constexpr uint32 MaxTokens = 2 + KindCount;
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[MaxTokens];
    uint32 tokenCount = 0;
    // kind마다 tokens 안 자리다.
    uint32 kindTokens[KindCount] = {};
    char names[KindCount][24] = {};
    bool registered = false;
    UniquePtr<World> world;
};

void WantTick(TickSettings& settings) noexcept {
    settings.tick = true;
}

} // namespace

// 순서: 준비 hook(Awake·Enable·Start·Tick)은 C++ 뒤 통로, 정리 hook(Disable·Destroy)은 통로 뒤
// C++다. Component는 Actor의 Awake 뒤 깨고, 켜기·시작·정리 순서는 기존 World 규칙(Component →
// Actor 시작, 정리는 Component 역순 → Actor)을 따른다.
TEST(ExternalLifecycle_HookOrder) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    nextTag = 'a';
    auto actor = world.SpawnActorDeferred(KindId(Kind::ActorTick));
    REQUIRE(actor);
    REQUIRE(world.With<LifeActor>(actor.Value(),
                                  [](LifeActor& value) noexcept { WantTick(value.Ticks()); }));
    REQUIRE(fixture.AddComponent(actor.Value(), Kind::ComponentSetup, 'c'));
    REQUIRE(world.FinishSpawning(actor.Value()));
    CHECK(LogIs("aaaAcacAaeaEcecE"));
    CHECK(control.lastAwakeFresh && control.lastAwakeSpawning && control.lastEnableSpawning);
    ResetLog();
    REQUIRE(world.BeginPlay());
    CHECK(LogIs("cscSasaS"));
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(LogIs("auaU"));
    CHECK(control.lastTickDelta == Frame);
    ResetLog();
    REQUIRE(world.DestroyActor(actor.Value()));
    REQUIRE(fixture.Tick());
    CHECK(LogIs("cXcxaXaxcDcdaDad"));
    CHECK(control.lastEndReason == ExternalEndReason::Destroyed);
    REQUIRE(world.Shutdown());
}

// Level unload·종료(EndPlay)의 정리도 같은 순서이고 끝 이유를 옮긴다(RemovedFromWorld·Quit).
TEST(ExternalLifecycle_UnloadAndShutdownOrder) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    auto level = world.CreateLevel("Streamed");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto actor = fixture.SpawnWith(Kind::ActorSetup, 'a', [](TickSettings&) noexcept {}, params);
    REQUIRE(actor);
    REQUIRE(fixture.AddComponent(actor.Value(), Kind::ComponentSetup, 'c'));
    REQUIRE(fixture.Tick());
    ResetLog();
    REQUIRE(world.DestroyLevel(level.Value()));
    REQUIRE(fixture.Tick());
    CHECK(LogIs("cXcxaXaxcDcdaDad"));
    CHECK(control.lastEndReason == ExternalEndReason::RemovedFromWorld);

    REQUIRE(fixture.Spawn(Kind::ActorSetup, 'b'));
    REQUIRE(fixture.Tick());
    ResetLog();
    REQUIRE(world.Shutdown());
    CHECK(LogIs("bXbxbDbd"));
    CHECK(control.lastEndReason == ExternalEndReason::Quit);
}

// Tick 등록: 선언하지 않은 Tick 계열은 등록하지 않는다. C++ 설정만 있는 hook은 통로를, 비트만 있는
// hook은 C++ 가상 함수를 부르지 않는다. 둘 다 있는 hook은 등록 하나를 같이 쓰고 C++ interval을
// 따른다.
TEST(ExternalLifecycle_TickRegistration) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    const uint32 base = world.Stats().ticks.registered;

    // 비트도 C++ 설정도 없다 — 등록 0.
    REQUIRE(fixture.Spawn(Kind::ActorSetup, 'a'));
    REQUIRE(fixture.Tick());
    CHECK(world.Stats().ticks.registered == base);

    // C++ OnTick만 — 통로 Tick 없음.
    REQUIRE(fixture.SpawnWith(Kind::ActorSetup, 'b', WantTick));
    // LateTick 비트만 — C++ OnLateTick 없음.
    REQUIRE(fixture.Spawn(Kind::ActorLate, 'c'));
    REQUIRE(fixture.Tick());
    CHECK(world.Stats().ticks.registered == base + 2);
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(LogIs("bucL"));

    // 둘 다: 등록 하나, C++ interval(프레임보다 길다 — 매 프레임은 아니다)을 같이 따른다.
    REQUIRE(fixture.SpawnWith(Kind::ActorTick, 'd', [](TickSettings& settings) noexcept {
        settings.tick = true;
        settings.intervalSeconds = Frame * 1.5;
    }));
    REQUIRE(fixture.Tick());
    CHECK(world.Stats().ticks.registered == base + 3);
    uint32 both = 0;
    uint32 cppOnly = 0;
    uint32 pathOnly = 0;
    for (uint32 frame = 0; frame < 6; ++frame) {
        ResetLog();
        REQUIRE(fixture.Tick());
        const bool cpp = Logged('d', 'u');
        const bool path = Logged('d', 'U');
        both += cpp && path ? 1u : 0u;
        cppOnly += cpp && !path ? 1u : 0u;
        pathOnly += path && !cpp ? 1u : 0u;
    }

    CHECK(both > 0 && both < 6 && cppOnly == 0 && pathOnly == 0);
    REQUIRE(world.Shutdown());
}

// pause 중 통로 Tick은 없다(C++가 tickWhenPaused여도). 비트만 있는 등록은 pause 중 돌지 않는다.
TEST(ExternalLifecycle_NoPathTickWhilePaused) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.SpawnWith(Kind::ActorTick, 'a', [](TickSettings& settings) noexcept {
        settings.tick = true;
        settings.tickWhenPaused = true;
    }));
    REQUIRE(fixture.Spawn(Kind::ActorLate, 'b'));
    REQUIRE(fixture.Tick());
    world.SetPaused(true);
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(LogIs("au"));
    world.SetPaused(false);
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(LogIs("auaUbL"));
    REQUIRE(world.Shutdown());
}

// 짝: C++ OnEnable 안 자기 비활성화면 통로 Enable·Disable이 둘 다 없다. C++ OnTick 안 자기 파괴면
// 통로 Tick이 없다.
TEST(ExternalLifecycle_PairsAfterCppHooks) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    auto owner = fixture.Spawn(Kind::ActorSetup, 'a');
    REQUIRE(owner);
    REQUIRE(fixture.Tick());
    control.disableInEnable = 'c';
    ResetLog();
    auto component = fixture.AddComponent(owner.Value(), Kind::ComponentSetup, 'c');
    REQUIRE(component);
    CHECK(LogIs("cacAcecx"));
    control.disableInEnable = '\0';

    control.destroyInTick = 'b';
    auto doomed = fixture.SpawnWith(Kind::ActorTick, 'b', WantTick);
    REQUIRE(doomed);
    ResetLog();
    // 다음 프레임 시작에 시작하고 같은 프레임에 Tick한다 — 그 C++ OnTick이 파괴를 요청한다.
    REQUIRE(fixture.Tick());
    CHECK(Logged('b', 'u') && !Logged('b', 'U'));
    // 파괴 정리는 통로 Disable·Destroy를 받는다(통로 Enable·Awake가 Done이었다).
    CHECK(Logged('b', 'X') && Logged('b', 'D'));
    REQUIRE(world.Shutdown());
}

// Spawn 경로: 통로 Awake Faulted는 Spawn 실패이고 정리에서 C++ OnDestroy만 돈다. spawning Enable
// Faulted도 Spawn 실패이고 통로 Disable 없이 Destroy만 받는다.
TEST(ExternalLifecycle_SpawnFaults) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    control.faultAwake = 'a';
    auto awake = fixture.Spawn(Kind::ActorSetup, 'a');
    REQUIRE(!awake);
    CHECK(awake.Error() == ErrorCode::DependencyFailed);
    REQUIRE(fixture.Tick());
    CHECK(LogIs("aaaAad"));

    control.faultEnable = 'b';
    ResetLog();
    auto enable = fixture.Spawn(Kind::ActorSetup, 'b');
    REQUIRE(!enable);
    CHECK(enable.Error() == ErrorCode::DependencyFailed);
    REQUIRE(fixture.Tick());
    CHECK(LogIs("babAbebEbxbDbd"));
    // persistent Level의 WorldSettings만 남는다.
    CHECK(world.Stats().actors == 1);
    REQUIRE(world.Shutdown());
}

// spawn 묶음 안 Component(Spawn 전 추가)의 통로 Awake·spawning Enable fault는 Spawn 실패다(SL 5.1절
// SD43 — 묶음 graph 전체). 통로 Enable이 끝난 Actor는 정리에서 통로 Disable을 받는다.
TEST(ExternalLifecycle_SpawnBundleComponentFaults) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    auto spawnWithComponent = [&](char actorTag, char componentTag) noexcept {
        nextTag = actorTag;
        auto actor = world.SpawnActorDeferred(KindId(Kind::ActorSetup));
        if (!actor || !fixture.AddComponent(actor.Value(), Kind::ComponentSetup, componentTag)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return world.FinishSpawning(actor.Value());
    };

    control.faultAwake = 'c';
    auto awake = spawnWithComponent('a', 'c');
    REQUIRE(!awake);
    CHECK(awake.Error() == ErrorCode::DependencyFailed);
    REQUIRE(fixture.Tick());
    CHECK(Logged('c', 'A') && Logged('c', 'd') && !Logged('c', 'D'));
    CHECK(!Logged('a', 'e') && Logged('a', 'D') && Logged('a', 'd'));
    // persistent Level의 WorldSettings만 남는다.
    CHECK(world.Stats().actors == 1);

    control.faultEnable = 'e';
    ResetLog();
    auto enable = spawnWithComponent('b', 'e');
    REQUIRE(!enable);
    CHECK(enable.Error() == ErrorCode::DependencyFailed);
    REQUIRE(fixture.Tick());
    CHECK(Logged('e', 'E') && Logged('e', 'd') && !Logged('e', 'X'));
    CHECK(Logged('b', 'E') && Logged('b', 'X') && Logged('b', 'D'));
    CHECK(world.Stats().actors == 1);
    REQUIRE(world.Shutdown());
}

// 생성 hook의 기반 오류(Result 실패)는 세고 나서 Spawn 실패다.
TEST(ExternalLifecycle_CreationErrorCounts) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    const uint32 before = world.Stats().externalLifecycleFailures;
    control.errorAwake = 'a';
    auto spawned = fixture.Spawn(Kind::ActorSetup, 'a');
    REQUIRE(!spawned);
    CHECK(spawned.Error() == ErrorCode::DependencyFailed);
    CHECK(world.Stats().externalLifecycleFailures == before + 1);
    REQUIRE(fixture.Tick());
    CHECK(LogIs("aaaAad"));
    REQUIRE(world.Shutdown());
}

// Tick 의존 선언도 실효 설정으로 판정한다: 비트만 있는 LateTick에도 의존을 걸 수 있고, 어느 쪽도
// 원하지 않는 hook은 InvalidArgument다.
TEST(ExternalLifecycle_PrerequisiteUsesEffectiveSettings) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    auto late = fixture.Spawn(Kind::ActorLate, 'a');
    REQUIRE(late);
    auto cppLate = fixture.SpawnWith(
        Kind::ActorSetup, 'b', [](TickSettings& settings) noexcept { settings.lateTick = true; });
    REQUIRE(cppLate);
    auto none = fixture.Spawn(Kind::ActorSetup, 'c');
    REQUIRE(none);
    CHECK(
        world.AddTickPrerequisite({late.Value(), TickHook::Late}, {cppLate.Value(), TickHook::Late})
            .IsOk());
    CHECK(world.AddTickPrerequisite({none.Value(), TickHook::Late}, {late.Value(), TickHook::Late})
              .Error() == ErrorCode::InvalidArgument);
    REQUIRE(fixture.Tick());
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(LogIs("blaL"));
    REQUIRE(world.Shutdown());
}

// 통로 Enable이 오류면 Enable이 전달되지 않았다: 뒤의 비활성화는 통로 Disable을 부르지 않는다
// (ScriptRuntime 11장 14절 EI3b1b — 짝).
TEST(ExternalLifecycle_EnableErrorIsNotDelivered) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    auto actor = fixture.Spawn(Kind::ActorSetup, 'a');
    REQUIRE(actor);
    auto component = fixture.AddComponent(actor.Value(), Kind::ComponentSetup, 'c');
    REQUIRE(component);
    REQUIRE(fixture.SetEnabled(actor.Value(), false));
    control.errorEnable = 'a';
    ResetLog();
    REQUIRE(fixture.SetEnabled(actor.Value(), true));
    CHECK(LogIs("aeaEcecE"));
    ResetLog();
    REQUIRE(fixture.SetEnabled(actor.Value(), false));
    CHECK(LogIs("cXcxax"));
    control.errorEnable = '\0';
    REQUIRE(world.Shutdown());
}

// 호출 인자의 프레임 번호·단계·pause: Tick은 Tick 문맥, Start는 시작 처리의 프레임(디버그 단일 스텝
// 프레임은 pause가 아니다).
TEST(ExternalLifecycle_CallCarriesFrame) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.SpawnWith(Kind::ActorTick, 'a', [](TickSettings& settings) noexcept {
        settings.tick = true;
        settings.phase = TickPhase::PostPhysics;
    }));
    REQUIRE(fixture.Tick());
    CHECK(control.lastStart.frameIndex == world.LastStep().frameIndex);
    CHECK(!control.lastStart.paused);
    CHECK(control.lastTick.frameIndex == world.LastStep().frameIndex);
    CHECK(control.lastTick.phase == static_cast<uint8>(TickPhase::PostPhysics));
    CHECK(!control.lastTick.paused);

    world.SetPaused(true);
    REQUIRE(fixture.Spawn(Kind::ActorTick, 'b'));
    REQUIRE(fixture.Tick());
    CHECK(control.lastStart.paused);
    REQUIRE(world.Clock().RequestSingleStep());
    REQUIRE(fixture.Spawn(Kind::ActorTick, 'c'));
    REQUIRE(fixture.Tick());
    CHECK(!control.lastStart.paused);
    CHECK(control.lastStart.frameIndex == world.LastStep().frameIndex);
    REQUIRE(world.Shutdown());
}

// 실행 중 AddComponent의 통로 Awake·spawning Enable Faulted는 그 Component 제거다(C++ OnAwake
// 실패와 같다).
TEST(ExternalLifecycle_AddComponentFaults) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    auto owner = fixture.Spawn(Kind::ActorSetup, 'a');
    REQUIRE(owner);
    REQUIRE(fixture.Tick());
    control.faultAwake = 'c';
    ResetLog();
    auto awake = fixture.AddComponent(owner.Value(), Kind::ComponentSetup, 'c');
    REQUIRE(!awake);
    CHECK(awake.Error() == ErrorCode::DependencyFailed);
    REQUIRE(fixture.Tick());
    CHECK(LogIs("cacAcd"));
    CHECK(control.lastAwakeFresh);

    control.faultEnable = 'e';
    ResetLog();
    auto enable = fixture.AddComponent(owner.Value(), Kind::ComponentSetup, 'e');
    REQUIRE(!enable);
    CHECK(enable.Error() == ErrorCode::DependencyFailed);
    REQUIRE(fixture.Tick());
    CHECK(LogIs("eaeAeeeEexeDed"));
    // 소유 Actor는 그대로다.
    CHECK(world.GetActorState(owner.Value()).Value() == ActorState::Playing);
    REQUIRE(world.Shutdown());
}

// 재활성화의 Enable은 spawning 거짓이고, 그 실패(Faulted로 돌려도)는 생성 실패가 아니다(계약 위반 —
// Done으로 다룬다).
TEST(ExternalLifecycle_ReenableIsNotSpawning) {
    LifecycleLogCounter counter;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(counter));
    LogInstallScope installed(logs);
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    auto actor = fixture.Spawn(Kind::ActorSetup, 'a');
    REQUIRE(actor);
    CHECK(control.lastEnableSpawning);
    REQUIRE(fixture.SetEnabled(actor.Value(), false));
    control.faultEnable = 'a';
    ResetLog();
    REQUIRE(fixture.SetEnabled(actor.Value(), true));
    CHECK(LogIs("aeaE"));
    CHECK(!control.lastEnableSpawning);
    (void)logs.Pump();
    CHECK(counter.contracts == 1);
    // Done으로 다뤘으므로 다음 비활성화는 통로 Disable을 받는다.
    ResetLog();
    REQUIRE(fixture.SetEnabled(actor.Value(), false));
    CHECK(LogIs("aXax"));
    CHECK(world.GetActorState(actor.Value()).Value() != ActorState::PendingDestroy);
    REQUIRE(world.Shutdown());
}

// 파괴 대기 객체에는 통로 Enable이 없다(ScriptRuntime 12장 15절 b2-D7): 다시 켤 때 C++ OnEnable이
// 자기 Actor·Component를 즉시 파괴하면(스크립트 진입 밖) 통로 Enable을 부르지 않는다. 정리는 통로
// Destroy만 받는다(통로 Enable이 없었으므로 Disable도 없다).
TEST(ExternalLifecycle_NoPathEnableWhenPendingDestroy) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    auto actor = fixture.Spawn(Kind::ActorSetup, 'a');
    REQUIRE(actor);
    auto owner = fixture.Spawn(Kind::ActorSetup, 'b');
    REQUIRE(owner);
    auto component = fixture.AddComponent(owner.Value(), Kind::ComponentSetup, 'c');
    REQUIRE(component);
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.SetEnabled(actor.Value(), false));
    REQUIRE(fixture.SetEnabled(component.Value(), false));
    control.destroyInEnable = 'a';
    ResetLog();
    REQUIRE(fixture.SetEnabled(actor.Value(), true));
    CHECK(LogIs("ae"));
    CHECK(world.IsPendingDestroy(actor.Value()));
    control.destroyInEnable = 'c';
    ResetLog();
    REQUIRE(fixture.SetEnabled(component.Value(), true));
    CHECK(LogIs("ce"));
    CHECK(world.IsPendingDestroy(component.Value()));
    control.destroyInEnable = '\0';
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(Logged('a', 'D') && !Logged('a', 'X') && !Logged('a', 'E'));
    CHECK(Logged('c', 'D') && !Logged('c', 'X') && !Logged('c', 'E'));
    REQUIRE(world.Shutdown());
}

// Actor 편입(prefab instantiate 포함)은 값을 decode한 객체라 fresh 거짓이고, spawning Enable
// Faulted는 그 묶음 실패다.
TEST(ExternalLifecycle_AdoptActors) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    RootRef<Object> held[1];
    REQUIRE(fixture.Build('a', held[0]));
    const Guid ids[] = {Guid{0xE1, 1}};
    ActorAdoptGroup group;
    group.actorCount = 1;
    const ActorAdoptGroup groups[] = {group};
    ActorAdoptOptions options;
    options.entityIds = ids;
    options.groups = groups;
    ResetLog();
    auto adopted = world.AdoptActors(held, options);
    REQUIRE(adopted);
    CHECK(adopted.Value().failedGroups == 0);
    CHECK(LogIs("aaaAaeaE"));
    CHECK(!control.lastAwakeFresh && control.lastAwakeSpawning && control.lastEnableSpawning);
    REQUIRE(fixture.Tick());

    RootRef<Object> failing[1];
    REQUIRE(fixture.Build('b', failing[0]));
    const Guid failingIds[] = {Guid{0xE1, 2}};
    options.entityIds = failingIds;
    control.faultEnable = 'b';
    ResetLog();
    auto failed = world.AdoptActors(failing, options);
    REQUIRE(failed);
    CHECK(failed.Value().failedGroups == 1);
    REQUIRE(fixture.Tick());
    CHECK(LogIs("babAbebEbxbDbd"));
    REQUIRE(world.Shutdown());
}

// 켜다가 실패한 묶음의 Actor는 게임이 지운 것이 아니다. 먼저 켜진 형제도 그렇다. 그래야 레벨이 다시
// 올라올 때 새로 만든다(Docs/Design/SaveGame.ko.md 7.1절 SV-D28).
TEST(ExternalLifecycle_EnableFaultIsNotAGameDestroy) {
    DestroyCounter source;
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize() && world.SetSaveSource(&source) && world.BeginPlay());
    RootRef<Object> held[2];
    REQUIRE(fixture.Build('a', held[0]) && fixture.Build('b', held[1]));
    const Guid ids[] = {Guid{0xE2, 1}, Guid{0xE2, 2}};
    ActorAdoptGroup group;
    group.actorCount = 2;
    ActorAdoptOptions options;
    options.entityIds = ids;
    options.groups = Span<const ActorAdoptGroup>(&group, 1);
    options.fromLevel = true;
    control.faultEnable = 'b';
    auto failed = world.AdoptActors(held, options);
    REQUIRE(failed && failed.Value().failedGroups == 1);
    CHECK(Logged('a', 'E'));
    REQUIRE(fixture.Tick());
    CHECK(source.count == 0);

    control.faultEnable = 0;
    RootRef<Object> kept[1];
    REQUIRE(fixture.Build('c', kept[0]));
    const Guid keptIds[] = {Guid{0xE2, 3}};
    group.actorCount = 1;
    options.entityIds = keptIds;
    REQUIRE(world.AdoptActors(kept, options));
    REQUIRE(world.DestroyActor(world.FindActorByEntityId(keptIds[0])));
    CHECK(source.count == 1 && source.last == keptIds[0]);
    REQUIRE(fixture.Tick() && world.Shutdown());
    CHECK(source.count == 1);
}

// 편집 World는 C++ 게임 hook과 같이 통로도 부르지 않는다.
TEST(ExternalLifecycle_EditorWorldSkipsPath) {
    Fixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = fixture.Spawn(Kind::ActorTick, 'a');
    REQUIRE(actor);
    REQUIRE(fixture.AddComponent(actor.Value(), Kind::ComponentSetup, 'c'));
    REQUIRE(world.DestroyActor(actor.Value()));
    REQUIRE(fixture.Tick());
    CHECK(!AnyPathLogged());
    REQUIRE(world.Shutdown());
    CHECK(!AnyPathLogged());
}

// 편집 World의 생성 초기화(ScriptRuntime 35장 32.110절 f3c-D2): 새 Actor·Component에 통로
// Construct만 한 번(fresh·spawning) 부르고 게임 hook은 없다. Spawn 묶음은 Actor 뒤 Component다.
// 게임 World는 Construct를 부르지 않는다.
TEST(ExternalLifecycle_EditorWorldConstructs) {
    {
        Fixture fixture(WorldKind::Editor);
        REQUIRE(fixture.registered && fixture.world);
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        auto actor = fixture.Spawn(Kind::ActorConstruct, 'a');
        REQUIRE(actor);
        CHECK(LogIs("aC"));
        CHECK(control.lastConstructFresh && control.lastConstructSpawning);
        ResetLog();
        REQUIRE(fixture.AddComponent(actor.Value(), Kind::ComponentConstruct, 'c'));
        CHECK(LogIs("cC"));

        // Spawn 묶음: FinishSpawning 전에 더한 Component는 Actor Construct 뒤에 한 번이다.
        ResetLog();
        nextTag = 'b';
        auto deferred = world.SpawnActorDeferred(KindId(Kind::ActorConstruct), {});
        REQUIRE(deferred);
        REQUIRE(fixture.AddComponent(deferred.Value(), Kind::ComponentConstruct, 'd'));
        REQUIRE(world.FinishSpawning(deferred.Value()));
        CHECK(LogIs("bCdC"));

        // 편입(decode)한 Actor에는 Construct가 없고, 편입 뒤 그 Actor에 붙인 Component는 한 번
        // 받는다(32.111절 리뷰 S1 — 레벨 읽기의 편입 묶음).
        ResetLog();
        RootRef<Object> held[1];
        {
            auto permit = world.BeginExternalCreation();
            REQUIRE(permit);
            auto context = permit.Value().CreateContext(fixture.allocator);
            REQUIRE(context);
            nextTag = 'f';
            auto made = context.Value()->Create<Actor>(KindId(Kind::ActorConstruct));
            REQUIRE(made);
            const ObjectHandle roots[] = {made.Value()};
            REQUIRE(context.Value()->Commit(Span<const ObjectHandle>(roots, 1),
                                            Span<RootRef<Object>>(held, 1)));
        }

        // 편입은 RootRef를 넘겨받아 비운다 — handle을 먼저 둔다.
        const ObjectHandle adoptedActor = held[0].Handle();
        const Guid ids[] = {Guid{0xE3, 1}};
        ActorAdoptGroup group;
        group.actorCount = 1;
        const ActorAdoptGroup groups[] = {group};
        ActorAdoptOptions options;
        options.entityIds = ids;
        options.groups = groups;
        auto adopted = world.AdoptActors(held, options);
        REQUIRE(adopted);
        CHECK(adopted.Value().failedGroups == 0);
        CHECK(!AnyPathLogged());
        REQUIRE(fixture.AddComponent(adoptedActor, Kind::ComponentConstruct, 'g'));
        CHECK(LogIs("gC"));

        // Construct 비트가 없는 타입은 부르지 않는다.
        ResetLog();
        REQUIRE(fixture.Spawn(Kind::ActorSetup, 'e'));
        CHECK(!AnyPathLogged());
        REQUIRE(world.DestroyActor(actor.Value()));
        REQUIRE(world.DestroyActor(deferred.Value()));
        REQUIRE(fixture.Tick());
        REQUIRE(world.Shutdown());
        CHECK(!AnyPathLogged());
    }

    Fixture game;
    REQUIRE(game.registered && game.world);
    REQUIRE(game.Start());
    auto actor = game.Spawn(Kind::ActorConstruct, 'a');
    REQUIRE(actor);
    REQUIRE(game.AddComponent(actor.Value(), Kind::ComponentConstruct, 'c'));
    CHECK(!Logged('a', 'C') && !Logged('c', 'C'));
    CHECK(Logged('a', 'A') && Logged('c', 'A'));
    REQUIRE(game.world->Shutdown());
}

// 값을 읽어 만든 Component는 생성 초기화를 받지 않는다: 바깥에서 만들어 넣은 것(Docs/Design/
// RocksStrata/62-ComponentDuplicate.ko.md 62.3절)과 스냅샷에서 되살린 것이다. 클래스 Tick 기본값도
// 다시 쓰지 않는다.
TEST(ExternalLifecycle_ReadComponentsAreNotConstructed) {
    Fixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = fixture.Spawn(Kind::ActorSetup, 'a');
    REQUIRE(actor);
    ResetLog();

    RootRef<Object> held[2];
    {
        auto permit = world.BeginExternalCreation();
        REQUIRE(permit);
        auto context = permit.Value().CreateContext(fixture.allocator);
        REQUIRE(context);
        nextTag = 'c';
        auto first = context.Value()->Create<Component>(KindId(Kind::ComponentConstruct),
                                                        actor.Value(), "Read_0");
        auto second = context.Value()->Create<Component>(KindId(Kind::ComponentDefaults),
                                                         actor.Value(), "Read_1");
        REQUIRE(first && second);
        const ObjectHandle roots[] = {first.Value(), second.Value()};
        REQUIRE(context.Value()->Commit(roots, held));
    }

    const ObjectHandle adopted[] = {held[0].Handle(), held[1].Handle()};
    REQUIRE(world.AdoptComponents(actor.Value(), held));
    REQUIRE(world.FinishAddingComponent(adopted[0]));
    REQUIRE(world.FinishAddingComponent(adopted[1]));
    CHECK(!AnyPathLogged());
    auto priority = world.With<LifeComponent>(
        adopted[1], [](LifeComponent& value) noexcept { return value.Ticks().priority; });
    CHECK(priority && priority.Value() == 0);
    auto added = fixture.AddComponent(actor.Value(), Kind::ComponentDefaults, 'd');
    REQUIRE(added);
    priority = world.With<LifeComponent>(
        added.Value(), [](LifeComponent& value) noexcept { return value.Ticks().priority; });
    CHECK(priority && priority.Value() == -2);

    // 삭제와 undo다.
    Array<uint8> snapshot(fixture.allocator);
    {
        ObjectGraphSaveOptions options;
        options.writeNodeTable = true;
        options.unsaveable = UnsaveablePolicy::Keep;
        const ObjectHandle nodes[] = {adopted[0]};
        auto saved =
            SaveObjectGraphSet(fixture.allocator, world.Objects(), world.Access(), nodes, options);
        REQUIRE(saved && snapshot.TryAppend(saved.Value().Bytes()));
    }

    ObjectSlotHold hold;
    REQUIRE(world.DestroyComponent(adopted[0], hold));
    REQUIRE(world.Settle());
    REQUIRE(world.Objects().Collect(world.Access()));
    ResetLog();
    auto restored = world.RestoreComponent(actor.Value(), snapshot.View(), {}, hold, 0);
    REQUIRE(restored);
    CHECK(restored.Value() == adopted[0]);
    CHECK(!AnyPathLogged());
    hold.Release();
    REQUIRE(world.Shutdown());
}

// 편집 World Construct의 Faulted는 그 만들기의 실패다(DependencyFailed): Spawn은 Actor가 없어지고,
// Spawn 묶음 Component의 Faulted도 Spawn 실패이며, 나중 AddComponent는 그 Component만 제거한다.
TEST(ExternalLifecycle_EditorWorldConstructFaults) {
    Fixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    control.faultConstruct = 'a';
    auto failed = fixture.Spawn(Kind::ActorConstruct, 'a');
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::DependencyFailed);
    CHECK(LogIs("aC"));

    ResetLog();
    control.faultConstruct = 'd';
    nextTag = 'b';
    auto deferred = world.SpawnActorDeferred(KindId(Kind::ActorConstruct), {});
    REQUIRE(deferred);
    REQUIRE(fixture.AddComponent(deferred.Value(), Kind::ComponentConstruct, 'd'));
    auto bundle = world.FinishSpawning(deferred.Value());
    REQUIRE(!bundle);
    CHECK(bundle.Error() == ErrorCode::DependencyFailed);
    CHECK(LogIs("bCdC"));
    CHECK(!world.GetActorState(deferred.Value()) ||
          world.GetActorState(deferred.Value()).Value() == ActorState::PendingDestroy);

    ResetLog();
    control.faultConstruct = 'c';
    auto actor = fixture.Spawn(Kind::ActorConstruct, 'e');
    REQUIRE(actor);
    auto component = fixture.AddComponent(actor.Value(), Kind::ComponentConstruct, 'c');
    REQUIRE(!component);
    CHECK(component.Error() == ErrorCode::DependencyFailed);
    CHECK(LogIs("eCcC"));
    REQUIRE(fixture.Tick());
    CHECK(world.GetActorState(actor.Value()).IsOk());
    REQUIRE(world.Shutdown());
}

// Start 보류: 통로 Start가 Pending이면 Tick(C++·통로 모두 — 등록 하나)을 켜지 않는다. 활성 전환·
// SetTickEnabled(true)를 거쳐도 보류이고, CompleteExternalStart 뒤 다음 Tick부터 돈다. 표지 없는
// 객체·중복 완료는 InvalidArgument다.
TEST(ExternalLifecycle_StartHoldActor) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    control.pendStart = 'a';
    auto actor = fixture.SpawnWith(Kind::ActorTick, 'a', WantTick);
    REQUIRE(actor);
    auto plain = fixture.Spawn(Kind::ActorSetup, 'b');
    REQUIRE(plain);
    REQUIRE(fixture.Tick());
    CHECK(Logged('a', 'S') && !Logged('a', 'u') && !Logged('a', 'U'));
    CHECK((world.WaitsToStart(actor.Value()) && !world.WaitsToStart(plain.Value())));

    auto tickOn = world.With<Actor>(
        actor.Value(), [](Actor& value) noexcept { return value.SetTickEnabled(true); });
    REQUIRE(tickOn);
    // Tick 설정 다시 맞추기(편집 효과 — RefreshTicks)도 보류를 지킨다.
    REQUIRE(world.SetTickPhase(actor.Value(), TickPhase::PostPhysics));
    REQUIRE(fixture.SetEnabled(actor.Value(), false));
    CHECK(!world.WaitsToStart(actor.Value())); // 꺼진 것은 기다리지 않는다
    REQUIRE(fixture.SetEnabled(actor.Value(), true));
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(!Logged('a', 'u') && !Logged('a', 'U'));
    CHECK(world.WaitsToStart(actor.Value()));

    CHECK(world.CompleteExternalStart(plain.Value()).Error() == ErrorCode::InvalidArgument);
    REQUIRE(world.CompleteExternalStart(actor.Value()));
    CHECK(!world.WaitsToStart(actor.Value()));
    CHECK(world.CompleteExternalStart(actor.Value()).Error() == ErrorCode::InvalidArgument);
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(LogIs("auaU"));
    REQUIRE(world.Shutdown());
}

// WaitsForStartHook은 시작 함수를 부르기 시작했으면 거짓이다. 시작이 끝나지 않아 WaitsToStart가
// 참인 동안에도 그렇다. 통로가 아직 부르지 않았으면 참이고, BeginExternalStart가 알린 때부터
// 거짓이다. 통로의 시작 함수가 없으면 World가 OnStart 앞에서 알린다.
TEST(ExternalLifecycle_WaitsForStartHook) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    control.pendStart = 'a';
    control.heldStart = 'h';
    auto running = fixture.SpawnWith(Kind::ActorTick, 'a', WantTick);
    REQUIRE(running);
    CHECK(world.WaitsForStartHook(running.Value()));
    REQUIRE(fixture.Tick());
    CHECK((control.waitedInStart && !control.waitedAfterBegin));
    CHECK((world.WaitsToStart(running.Value()) && !world.WaitsForStartHook(running.Value())));

    auto held = fixture.SpawnWith(Kind::ActorTick, 'h', WantTick);
    REQUIRE(held);
    REQUIRE(fixture.Tick());
    CHECK(Logged('h', 'S'));
    CHECK((world.WaitsToStart(held.Value()) && world.WaitsForStartHook(held.Value())));
    world.BeginExternalStart(held.Value());
    CHECK((world.WaitsToStart(held.Value()) && !world.WaitsForStartHook(held.Value())));
    world.BeginExternalStart(held.Value()); // 다시 알려도 된다
    REQUIRE(world.CompleteExternalStart(held.Value()));
    CHECK(!world.WaitsForStartHook(held.Value()));

    // Component의 답은 소유 Actor와 따로다.
    control.heldStart = 'c';
    auto component = fixture.AddComponent(running.Value(), Kind::ComponentTick, 'c');
    REQUIRE(component);
    REQUIRE(fixture.Tick());
    CHECK(
        (world.WaitsForStartHook(component.Value()) && !world.WaitsForStartHook(running.Value())));
    world.BeginExternalStart(component.Value());
    CHECK(!world.WaitsForStartHook(component.Value()));

    // 끝나는 것은 기다리지 않는다. 없는 객체는 알려도 할 일이 없다.
    control.heldStart = 'd';
    auto doomed = fixture.SpawnWith(Kind::ActorTick, 'd', WantTick);
    REQUIRE(doomed);
    REQUIRE(fixture.Tick());
    CHECK(world.WaitsForStartHook(doomed.Value()));
    REQUIRE(world.DestroyActor(doomed.Value()));
    CHECK(!world.WaitsForStartHook(doomed.Value()));
    REQUIRE(fixture.Tick());
    world.BeginExternalStart(doomed.Value());
    world.BeginExternalStart({});
    CHECK(!world.WaitsForStartHook(doomed.Value()));
    REQUIRE(world.Shutdown());
}

// 완료는 같은 프레임의 다음 해당 단계부터 돈다(PrePhysics에서 풀면 그 프레임 LateTick).
TEST(ExternalLifecycle_StartHoldCompletesSameFrame) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    control.pendStart = 'a';
    auto held = fixture.Spawn(Kind::ActorLate, 'a');
    REQUIRE(held);
    auto helper = fixture.SpawnWith(Kind::ActorSetup, 'b', WantTick);
    REQUIRE(helper);
    REQUIRE(fixture.Tick());
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(LogIs("bu"));
    control.completeInTick = 'b';
    control.completeTarget = held.Value();
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(control.completeResult.IsOk());
    CHECK(LogIs("buaL"));
    control.completeInTick = '\0';
    REQUIRE(world.Shutdown());
}

// Component의 Start 보류: SetTickEnabled(true)로도 켜지 않고 완료 뒤 돈다. 보류 중 파괴 뒤 완료는
// 할 일 없는 성공이다(정리 전·회수 뒤 모두).
TEST(ExternalLifecycle_StartHoldComponentAndDestroy) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    auto owner = fixture.Spawn(Kind::ActorSetup, 'a');
    REQUIRE(owner);
    REQUIRE(fixture.Tick());
    control.pendStart = 'c';
    auto component = fixture.AddComponent(owner.Value(), Kind::ComponentTick, 'c');
    REQUIRE(component);
    REQUIRE(world.With<LifeComponent>(
        component.Value(), [](LifeComponent& value) noexcept { WantTick(value.Ticks()); }));
    REQUIRE(fixture.Tick());
    CHECK(Logged('c', 'S'));
    auto tickOn = world.With<Component>(
        component.Value(), [](Component& value) noexcept { return value.SetTickEnabled(true); });
    REQUIRE(tickOn);
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(!Logged('c', 'u') && !Logged('c', 'U'));
    CHECK((world.WaitsToStart(component.Value()) && !world.WaitsToStart(owner.Value())));
    REQUIRE(world.CompleteExternalStart(component.Value()));
    CHECK(!world.WaitsToStart(component.Value()));
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(LogIs("cucU"));

    // 보류 중 파괴.
    control.pendStart = 'h';
    auto doomed = fixture.Spawn(Kind::ActorSetup, 'h');
    REQUIRE(doomed);
    REQUIRE(fixture.Tick());
    REQUIRE(world.DestroyActor(doomed.Value()));
    CHECK(world.CompleteExternalStart(doomed.Value()).IsOk());
    REQUIRE(fixture.Tick());
    CHECK(world.CompleteExternalStart(doomed.Value()).IsOk());
    REQUIRE(world.Shutdown());
}

// 보조 Tick 항목(15.6절 ERD148)도 Start 보류 동안 멈추고 CompleteExternalStart 뒤 돈다(등록은
// 시작 처리의 OnRegisterTickFunctions — 보류 중에도 등록은 된다).
TEST(ExternalLifecycle_StartHoldPausesTickFunctions) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    auto owner = fixture.Spawn(Kind::ActorSetup, 'a');
    REQUIRE(owner);
    REQUIRE(fixture.Tick());
    control.pendStart = 'c';
    control.tickFunctionTag = 'c';
    auto component = fixture.AddComponent(owner.Value(), Kind::ComponentTick, 'c');
    REQUIRE(component);
    REQUIRE(fixture.Tick());
    CHECK(world.IsTickFunctionRegistered(component.Value(), 0));
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(!Logged('c', '0'));
    // 보류 중 Disable → Enable도 계속 멈춘다(켜짐 = 활성 ∧ 보류 끝).
    auto setEnabled = [&](bool enabled) noexcept {
        auto changed =
            world.With<Component>(component.Value(), [enabled](Component& value) noexcept {
                return value.SetEnabled(enabled);
            });
        CHECK(changed.IsOk());
    };
    setEnabled(false);
    setEnabled(true);
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(!Logged('c', '0'));
    REQUIRE(world.CompleteExternalStart(component.Value()));
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(Logged('c', '0'));
    control.tickFunctionTag = '\0';
    control.pendStart = '\0';
    REQUIRE(world.Shutdown());
}

// 계약 위반과 실패: Start 밖의 Pending은 Error 로그와 Done이다. 통로 오류(Awake·spawning Enable
// 밖)는 Warning과 WorldStats::externalLifecycleFailures다.
TEST(ExternalLifecycle_ContractAndFailures) {
    LifecycleLogCounter counter;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(counter));
    LogInstallScope installed(logs);
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    control.pendTick = 'a';
    control.errorTick = 'b';
    REQUIRE(fixture.SpawnWith(Kind::ActorTick, 'a', WantTick));
    REQUIRE(fixture.SpawnWith(Kind::ActorTick, 'b', WantTick));
    REQUIRE(fixture.Tick());
    const uint32 before = world.Stats().externalLifecycleFailures;
    ResetLog();
    REQUIRE(fixture.Tick());
    (void)logs.Pump();
    CHECK(Logged('a', 'U') && Logged('b', 'U'));
    CHECK(counter.contracts >= 1 && counter.failures >= 1);
    CHECK(world.Stats().externalLifecycleFailures == before + 1);
    // 계속 돈다(Done으로 다뤘다).
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(Logged('a', 'U') && Logged('b', 'U'));
    REQUIRE(world.Shutdown());
}

// 저장된 Tick 설정 값이다(Borrow 안에서 복사).
TickSettings StoredTicks(World& world, ObjectHandle object) noexcept {
    TickSettings out;
    auto actor =
        world.With<LifeActor>(object, [&](LifeActor& value) noexcept { out = value.Ticks(); });
    if (!actor) {
        auto component = world.With<LifeComponent>(
            object, [&](LifeComponent& value) noexcept { out = value.Ticks(); });
        CHECK(component.IsOk());
    }

    return out;
}

// 클래스 Tick 기본값(EI3b1d): Spawn은 공개 직후(호출자 configure 앞) 쓰고, 덮은 단계가 등록·실효
// 단계다. AddComponent도 같다. 실행 중 SetTick*과 다시 등록은 값을 바꾸지 않는다.
TEST(ExternalLifecycle_TickDefaultsApplied) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    TickSettings seen;
    auto actor = fixture.SpawnWith(Kind::ActorDefaults, 'a', [&](TickSettings& settings) noexcept {
        seen = settings;
        settings.tick = true;
    });
    REQUIRE(actor);
    CHECK(seen.phase == TickPhase::PostPhysics);
    CHECK(seen.intervalSeconds == 0.5);
    CHECK(seen.priority == 7);
    REQUIRE(fixture.Tick()); // Tick 등록은 Start 뒤다
    auto phase = world.GetTickEffectivePhase(TickPoint{actor.Value(), TickHook::Update});
    REQUIRE(phase);
    CHECK(phase.Value() == TickPhase::PostPhysics);

    auto component = fixture.AddComponent(actor.Value(), Kind::ComponentDefaults, 'b');
    REQUIRE(component);
    const TickSettings parts = StoredTicks(world, component.Value());
    CHECK(parts.phase == TickPhase::PreRender);
    CHECK(parts.intervalSeconds == 0.0);
    CHECK(parts.priority == -2);

    // 실행 중 변경이 이기고 Tick 다시 등록에도 남는다.
    REQUIRE(world.SetTickPriority(actor.Value(), 9));
    REQUIRE(fixture.Tick());
    CHECK(StoredTicks(world, actor.Value()).priority == 9);
    CHECK(StoredTicks(world, actor.Value()).phase == TickPhase::PostPhysics);

    // 기본값이 없는 타입은 C++ 값 그대로다.
    auto plain = fixture.SpawnWith(Kind::ActorTick, 'c', WantTick);
    REQUIRE(plain);
    CHECK(StoredTicks(world, plain.Value()).phase == TickPhase::PrePhysics);
    CHECK(StoredTicks(world, plain.Value()).priority == 0);
    REQUIRE(world.Shutdown());
}

// 지연 Spawn 중 호출자 변경이 기본값을 이긴다(기본값은 호출자 앞에 쓴다).
TEST(ExternalLifecycle_TickDefaultsCallerWins) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    auto actor = fixture.SpawnWith(Kind::ActorDefaults, 'a', [](TickSettings& settings) noexcept {
        settings.tick = true;
        settings.priority = 1;
        settings.phase = TickPhase::PreRender;
    });
    REQUIRE(actor);
    const TickSettings stored = StoredTicks(world, actor.Value());
    CHECK(stored.priority == 1);
    CHECK(stored.phase == TickPhase::PreRender);
    CHECK(stored.intervalSeconds == 0.5);
    REQUIRE(world.Shutdown());
}

// 무효 결과(C++ 값의 무효 interval을 기본값이 덮지 않음)는 쓰지 않고 Warning이다. decode로 만든
// 객체(편입)는 기본값을 쓰지 않는다 — 저장 값이 이긴다.
TEST(ExternalLifecycle_TickDefaultsInvalidAndAdopt) {
    LifecycleLogCounter counter;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(counter));
    LogInstallScope installed(logs);
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    control.invalidCtorInterval = true;
    int32 priority = -1;
    auto actor = fixture.SpawnWith(Kind::ActorPriority, 'a', [&](TickSettings& settings) noexcept {
        priority = settings.priority;
        settings.intervalSeconds = 0.0;
    });
    control.invalidCtorInterval = false;
    REQUIRE(actor);
    // 같은 타입의 두 번째 생성은 다시 알리지 않는다(타입마다 한 번).
    control.invalidCtorInterval = true;
    auto second = fixture.SpawnWith(Kind::ActorPriority, 'c', [](TickSettings& settings) noexcept {
        settings.intervalSeconds = 0.0;
    });
    control.invalidCtorInterval = false;
    REQUIRE(second);
    (void)logs.Pump();
    CHECK(priority == 0);
    CHECK(counter.tickDefaults == 1);

    // 편입 묶음(외부 생성 허가·문맥은 Commit 뒤 놓는다 — AdoptActors 시험과 같다).
    RootRef<Object> held[1];
    {
        auto permit = world.BeginExternalCreation();
        REQUIRE(permit);
        auto context = permit.Value().CreateContext(fixture.allocator);
        REQUIRE(context);
        nextTag = 'b';
        auto made = context.Value()->Create<Actor>(KindId(Kind::ActorDefaults));
        REQUIRE(made);
        const ObjectHandle roots[] = {made.Value()};
        REQUIRE(context.Value()->Commit(Span<const ObjectHandle>(roots, 1),
                                        Span<RootRef<Object>>(held, 1)));
    }

    const ObjectHandle adoptedHandle = held[0].Handle();
    const Guid ids[] = {Guid{0xE2, 1}};
    ActorAdoptGroup group;
    group.actorCount = 1;
    const ActorAdoptGroup groups[] = {group};
    ActorAdoptOptions options;
    options.entityIds = ids;
    options.groups = groups;
    auto adopted = world.AdoptActors(held, options);
    REQUIRE(adopted);
    CHECK(adopted.Value().failedGroups == 0);
    const TickSettings stored = StoredTicks(world, adoptedHandle);
    CHECK(stored.phase == TickPhase::PrePhysics);
    CHECK(stored.priority == 0);
    CHECK(stored.intervalSeconds == 0.0);
    REQUIRE(world.Shutdown());
}

// 외부 Tick 중지(EI3b2 D5): 통로 Tick만 원한 등록은 빠지고 C++ Tick 등록은 남아 C++ hook만 돈다.
// Tick 켜고 끄기·phase 바꾸기·비활성화 → 활성화가 통로 Tick을 되살리지 않는다. 저장된 Tick 설정은
// 그대로다. 시작 전에 멈춘 객체는 시작 등록이 표지를 본다.
TEST(ExternalLifecycle_StopExternalTicks) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    const uint32 base = world.Stats().ticks.registered;
    auto both = fixture.SpawnWith(Kind::ActorTick, 'a', WantTick);
    auto pathOnly = fixture.Spawn(Kind::ActorTick, 'b');
    REQUIRE(both && pathOnly);
    auto part = fixture.AddComponent(pathOnly.Value(), Kind::ComponentTick, 'c');
    REQUIRE(part);
    REQUIRE(fixture.Tick());
    CHECK(world.Stats().ticks.registered == base + 3);
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(LogIs("auaUbUcU"));

    REQUIRE(world.StopExternalTicks(both.Value()));
    REQUIRE(world.StopExternalTicks(pathOnly.Value()));
    REQUIRE(world.StopExternalTicks(part.Value()));
    REQUIRE(world.StopExternalTicks(part.Value())); // 이미 멈췄다 — 성공
    CHECK(world.Stats().ticks.registered == base + 1);
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(LogIs("au"));

    // Tick 재등록 경로가 되살리지 않는다.
    REQUIRE(world.With<Actor>(pathOnly.Value(), [](Actor& value) noexcept {
        CHECK(value.SetTickEnabled(false).IsOk());
        CHECK(value.SetTickEnabled(true).IsOk());
    }));
    REQUIRE(world.SetTickPhase(pathOnly.Value(), TickPhase::PostPhysics));
    REQUIRE(world.SetTickPhase(part.Value(), TickPhase::PreRender));
    REQUIRE(fixture.SetEnabled(part.Value(), false));
    REQUIRE(fixture.SetEnabled(pathOnly.Value(), false));
    REQUIRE(fixture.SetEnabled(pathOnly.Value(), true));
    REQUIRE(fixture.SetEnabled(part.Value(), true));
    REQUIRE(fixture.SetEnabled(both.Value(), false));
    REQUIRE(fixture.SetEnabled(both.Value(), true));
    REQUIRE(fixture.Tick());
    CHECK(world.Stats().ticks.registered == base + 1);
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(LogIs("au"));
    const TickSettings stored = StoredTicks(world, pathOnly.Value());
    CHECK(stored.phase == TickPhase::PostPhysics && !stored.tick);

    // 시작 전에 멈춘 Actor는 통로 Tick을 등록하지 않는다.
    nextTag = 'd';
    auto early = world.SpawnActorDeferred(KindId(Kind::ActorTick));
    REQUIRE(early);
    REQUIRE(world.StopExternalTicks(early.Value()));
    REQUIRE(world.FinishSpawning(early.Value()));
    REQUIRE(fixture.Tick());
    CHECK(world.Stats().ticks.registered == base + 1);
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(LogIs("au"));

    // 회수된 객체·World 밖 handle.
    REQUIRE(world.DestroyActor(early.Value()));
    REQUIRE(fixture.Tick());
    const ErrorCode gone = world.StopExternalTicks(early.Value()).Error();
    CHECK(gone == ErrorCode::StaleHandle || gone == ErrorCode::Destroyed);
    CHECK(world.StopExternalTicks(ObjectHandle{}).Error() == ErrorCode::StaleHandle);
    REQUIRE(world.Shutdown());
}

// 통로 Tick 안에서 자기 외부 Tick을 멈춰도(Tick dispatch 중 재등록) C++ Tick은 그 프레임과 뒤
// 프레임마다 한 번이다. 파괴 대기 객체를 멈추는 것은 성공이고 등록을 다시 만들지 않는다. 통로만
// 원한 Tick 객체의 SetTickPriority는 저장된 hook 비트·tickWhenPaused를 바꾸지 않는다(b2d 정정).
TEST(ExternalLifecycle_StopExternalTicksInsideTick) {
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    auto both = fixture.SpawnWith(Kind::ActorTick, 'a', WantTick);
    REQUIRE(both);
    REQUIRE(fixture.Tick());
    control.stopInTick = 'a';
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(LogIs("auaU"));
    CHECK(control.stopResult.IsOk());
    control.stopInTick = '\0';
    for (uint32 frame = 0; frame < 3; ++frame) {
        ResetLog();
        REQUIRE(fixture.Tick());
        CHECK(LogIs("au"));
    }

    auto doomed = fixture.Spawn(Kind::ActorTick, 'b');
    REQUIRE(doomed);
    REQUIRE(fixture.Tick());
    const uint32 registered = world.Stats().ticks.registered;
    REQUIRE(world.DestroyActor(doomed.Value()));
    CHECK(world.StopExternalTicks(doomed.Value()).IsOk());
    CHECK(world.Stats().ticks.registered <= registered);
    REQUIRE(fixture.Tick());
    CHECK(!world.HasActor(doomed.Value()));

    auto pathOnly = fixture.Spawn(Kind::ActorTick, 'c');
    REQUIRE(pathOnly);
    REQUIRE(fixture.Tick());
    REQUIRE(world.SetTickPriority(pathOnly.Value(), 5));
    REQUIRE(world.SetTickInterval(pathOnly.Value(), Frame));
    const TickSettings stored = StoredTicks(world, pathOnly.Value());
    CHECK(!stored.tick && !stored.fixedTick && !stored.lateTick && !stored.tickWhenPaused);
    CHECK(stored.priority == 5 && stored.intervalSeconds == Frame);
    REQUIRE(world.Shutdown());
}

// 타입 revision 교체(ScriptRuntime 29장 32.9절 EI6b2 — ApplyExternalRevision): Tick hook을 지우면
// 통로 Tick 등록이 빠지고 되살리면 다시 등록된다. 클래스 Tick 기본값은 값마다 저장 값이 옛
// 실효값이면 새 실효값을 따르고 실행 중 바꾼 값은 둔다(유효하지 않은 지정은 TypeRegistry가 등록에서
// 거부한다 — Warning 갈래는 방어다). Component도 같다. 회수된 객체·World 밖 handle은 거부한다.
TEST(ExternalLifecycle_RevisionHooksAndDefaults) {
    LifecycleLogCounter counter;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(counter));
    LogInstallScope installed(logs);
    Fixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(fixture.Start());
    const uint32 base = world.Stats().ticks.registered;
    auto actor = fixture.Spawn(Kind::ActorTick, 'a');
    REQUIRE(actor);
    const ObjectHandle a = actor.Value();
    REQUIRE(fixture.Tick());
    CHECK(world.Stats().ticks.registered == base + 1);

    // Tick 삭제 → 등록이 빠진다.
    const TypeId actorBase = ObjectTypeIdOf<LifeActor>();
    REQUIRE(fixture.Derive(Kind::ActorTick, actorBase, SetupHooks, {}, true));
    REQUIRE(fixture.Replace(a, Kind::ActorTick, {}));
    CHECK(world.Stats().ticks.registered == base);
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(!Logged('a', 'U'));

    // Tick과 기본값(PostPhysics·0.5초·7) 추가 → 저장 값(기본값)이 새 지정을 따르고 다시 등록된다.
    REQUIRE(fixture.Derive(Kind::ActorTick, actorBase,
                           SetupHooks | Bit(ExternalLifecycleHook::Tick), ActorTickDefaults, true));
    REQUIRE(fixture.Replace(a, Kind::ActorTick, {}));
    CHECK(world.Stats().ticks.registered == base + 1);
    TickSettings stored = StoredTicks(world, a);
    CHECK(stored.phase == TickPhase::PostPhysics);
    CHECK(stored.intervalSeconds == 0.5);
    CHECK(stored.priority == 7);
    auto phase = world.GetTickEffectivePhase(TickPoint{a, TickHook::Update});
    REQUIRE(phase);
    CHECK(phase.Value() == TickPhase::PostPhysics);

    // 실행 중 바꾼 priority는 둔다. 지정이 빠진 phase·interval은 기본값으로 돌아간다.
    REQUIRE(world.SetTickPriority(a, 9));
    REQUIRE(fixture.Derive(Kind::ActorTick, actorBase,
                           SetupHooks | Bit(ExternalLifecycleHook::Tick), PriorityTickDefaults,
                           true));
    REQUIRE(fixture.Replace(a, Kind::ActorTick, ActorTickDefaults));
    stored = StoredTicks(world, a);
    CHECK(stored.phase == TickPhase::PrePhysics);
    CHECK(stored.intervalSeconds == 0.0);
    CHECK(stored.priority == 9);
    REQUIRE(fixture.Tick()); // 등록의 phase 변경은 다음 프레임 경계에 보인다
    phase = world.GetTickEffectivePhase(TickPoint{a, TickHook::Update});
    REQUIRE(phase);
    CHECK(phase.Value() == TickPhase::PrePhysics);

    CHECK(world.Stats().ticks.registered == base + 1);
    (void)logs.Pump();
    CHECK(counter.tickDefaults == 0);

    // Component: Tick 삭제 → 등록이 빠진다.
    auto part = fixture.AddComponent(a, Kind::ComponentTick, 'c');
    REQUIRE(part);
    REQUIRE(fixture.Tick());
    CHECK(world.Stats().ticks.registered == base + 2);
    REQUIRE(
        fixture.Derive(Kind::ComponentTick, ObjectTypeIdOf<LifeComponent>(), SetupHooks, {}, true));
    REQUIRE(fixture.Replace(part.Value(), Kind::ComponentTick, {}));
    CHECK(world.Stats().ticks.registered == base + 1);
    ResetLog();
    REQUIRE(fixture.Tick());
    CHECK(Logged('a', 'U'));
    CHECK(!Logged('c', 'U'));

    // 회수된 객체·World 밖 handle.
    REQUIRE(world.DestroyActor(a));
    REQUIRE(fixture.Tick());
    const ErrorCode gone = world.ApplyExternalRevision(a, {}).Error();
    CHECK(gone == ErrorCode::StaleHandle || gone == ErrorCode::Destroyed);
    CHECK(world.ApplyExternalRevision(ObjectHandle{}, {}).Error() == ErrorCode::StaleHandle);
    REQUIRE(world.Shutdown());
}

} // namespace world_external_lifecycle_tests_file
