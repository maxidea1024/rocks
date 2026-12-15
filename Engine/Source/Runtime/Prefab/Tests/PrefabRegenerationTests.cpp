#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabSpawn.h>
#include <Serialization/Record.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 스크립트 재생성의 Prefab 장부 시험이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.79절
// EI6c6b): PrefabWorld 재생성 listener가 추적 항목의 handle을 새 객체로 옮기고, 새 revision이 지운
// 선언 부분·다시 만들지 못한 Actor의 노드를 잃은 노드로 남기며 그 override를 고아(unapplied)로
// 보존한다. 할당이 실패하면 항목에 표시가 남고, PrefabWorld를 없애면 listener도 사라진다.
using namespace rocks;
using world_fixture::SubobjectActor;
using world_fixture::SubobjectLogicComponent;
using world_fixture::SubobjectSceneComponent;

namespace prefab_regeneration_tests_file {

namespace {

constexpr uint64 RegenerationContextKind = 0x50524547ull;
constexpr AssetId RegenerationAsset{Guid{0x50524541, 1}};
constexpr Guid FirstInstance{0x50524547, 1};
constexpr Guid SecondInstance{0x50524547, 2};
constexpr uint32 MaxPairs = 8;
constexpr int32 OverrideValue = 40;
constexpr uint32 I64Wire = static_cast<uint32>(WireType::I64);
// SubobjectActor 노드 수다(Actor·root·part·logic).
constexpr usize SubobjectActorNodes = 4;

// 고아 Warning과 Error 수다(Manual LogSystem에 붙인다).
class RegenerationLogCount final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level >= LogLevel::Error) {
            ++errors;
        } else if (event.level == LogLevel::Warning &&
                   event.message.Find(StringView("PrefabOverrideOrphaned"),
                                      StringComparison::CaseSensitive) != StringView::NotFound) {
            ++orphaned;
        }

        return Result<void>::Success();
    }

    uint32 errors = 0;
    uint32 orphaned = 0;
};

struct RegenerationLogs {
    RegenerationLogs() noexcept : logs(allocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(sink).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Errors() noexcept {
        (void)logs.Pump();
        return sink.errors;
    }

    uint32 Orphaned() noexcept {
        (void)logs.Pump();
        return sink.orphaned;
    }

    RegenerationLogCount sink;
    SystemAllocator allocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

// 원형을 만드는 World(source)와 spawn 대상 World(target), 편집기 구성 PrefabWorld다. PrefabWorld는
// failing allocator를 쓴다(할당 실패 시험이 켠다).
struct RegenerationScene {
    explicit RegenerationScene(uint64 context) noexcept
        : types(allocator), modules(types, allocator), cache(allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && RegisterPrefabTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        source = MakeWorld("RegenerationSource", context * 2);
        target = MakeWorld("RegenerationTarget", context * 2 + 1);
    }

    ~RegenerationScene() {
        prefabs.Reset();
        if (target.Get() != nullptr && targetReady) {
            CHECK(target->Shutdown());
        }

        if (source.Get() != nullptr && sourceReady) {
            CHECK(source->Shutdown());
        }

        target.Reset();
        source.Reset();
        cache.Clear();
        CHECK(modules.Unregister().IsOk());
    }

    UniquePtr<World> MakeWorld(const char* name, uint64 context) noexcept {
        WorldDesc desc;
        desc.name = name;
        desc.context = {RegenerationContextKind, context};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        return made ? Move(made.Value()) : UniquePtr<World>();
    }

    bool Ready() noexcept {
        if (!registered || source.Get() == nullptr || target.Get() == nullptr) {
            return false;
        }

        sourceReady = source->Initialize().IsOk();
        targetReady = target->Initialize().IsOk();
        auto level = sourceReady ? source->CreateLevel("Source")
                                 : Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
        if (!targetReady || !level) {
            return false;
        }

        sourceLevel = level.Value();
        return Bind();
    }

    // target World에 PrefabWorld를 (다시) 만든다.
    bool Bind() noexcept {
        PrefabWorldDesc desc;
        desc.world = target.Get();
        desc.cache = &cache;
        desc.configuration = ClassDefaultsConfiguration::Editor;
        auto made = PrefabWorld::Create(failing, desc);
        if (!made) {
            return false;
        }

        prefabs = Move(made.Value());
        return true;
    }

    template <class T>
    ObjectHandle Author() noexcept {
        SpawnParams params;
        params.level = sourceLevel;
        auto actor = source->SpawnActor<T>(params);
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    }

    SharedPtr<const PrefabArchetype> Make(Span<const ObjectHandle> roots) noexcept {
        PrefabBodyEncodeResult encoded(allocator);
        if (!EncodePrefabBody(allocator, source->Objects(), types, source->Access(), roots, {},
                              encoded)) {
            return {};
        }

        PrefabArchetypeInput input(allocator);
        input.asset = RegenerationAsset;
        input.contentRevision =
            ComputePrefabContentRevision(encoded.bytes.View(), encoded.nodeInfo.View());
        input.objectCount = encoded.description.objectCount;
        if (!input.body.TryAppend(encoded.bytes.View()) ||
            !input.nodeInfo.TryAppend(encoded.nodeInfo.View()) ||
            !input.bodyTypes.TryAppend(encoded.description.types.View()) ||
            !input.bodySubobjects.TryAppend(encoded.description.subobjects.View())) {
            return {};
        }

        auto key = ComputePrefabResolvedRevision(
            allocator, types, ClassDefaultsConfiguration::Editor,
            PrefabResolveKeyInput{input.contentRevision, input.objectCount, input.bodyTypes.View(),
                                  input.bodySubobjects.View()});
        if (!key) {
            return {};
        }

        input.resolvedRevision = key.Value();
        auto made = ResolvePrefabArchetype(allocator, types, ClassDefaultsConfiguration::Editor,
                                           Move(input));
        return made ? Move(made.Value()) : SharedPtr<const PrefabArchetype>();
    }

    SpawnPrefabParams Tracked(Guid instance) noexcept {
        SpawnPrefabParams params;
        params.level = target->PersistentLevel();
        params.instanceGuid = instance;
        params.tracked = true;
        return params;
    }

    SystemAllocator allocator;
    test::NFailAllocator failing{allocator};
    TypeRegistry types;
    ModuleRegistration modules;
    PrefabArchetypeCache cache;
    bool registered = false;
    bool sourceReady = false;
    bool targetReady = false;
    UniquePtr<World> source;
    UniquePtr<World> target;
    UniquePtr<PrefabWorld> prefabs;
    ObjectHandle sourceLevel;
};

// SubobjectActor 하나의 객체다(Actor·선언 부분 셋).
struct SubobjectParts {
    ObjectHandle actor;
    ObjectHandle root;
    ObjectHandle part;
    ObjectHandle logic;
};

SubobjectParts PartsOf(World& world, ObjectHandle actor) noexcept {
    SubobjectParts parts;
    parts.actor = actor;
    auto read = world.With<SubobjectActor>(actor, [&](SubobjectActor& value) noexcept {
        parts.root = value.Root();
        parts.part = value.Part();
        parts.logic = value.Logic();
    });
    CHECK(read);
    return parts;
}

// 추적 항목의 노드 번호다(없으면 노드 수 — 뒤 단언이 실패한다).
usize IndexOf(const PrefabInstanceRecord& record, ObjectHandle handle) noexcept {
    for (usize index = 0; index < record.nodes.Size(); ++index) {
        if (record.nodes[index] == handle) {
            return index;
        }
    }

    CHECK(false);
    return record.nodes.Size();
}

// 실효 이름이 name인 필드 ID다.
template <class T>
Guid FieldOf(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
        const Span<const char> effective = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(effective.Data(), effective.Size()) == name) {
            return field.id;
        }
    }

    CHECK(false);
    return Guid{};
}

template <class T>
PrefabTypeVersion VersionOf() noexcept {
    return PrefabTypeVersion{GeneratedType<T>::Id(),
                             static_cast<uint32>(GeneratedType<T>::Schema().version)};
}

// 원형 노드 주소 전부를 둔 집합에 int 값 override를 address 오름차순으로 더한다.
bool BuildSet(const PrefabArchetype& archetype, Span<const uint32> addresses,
              Span<const Guid> fields, PrefabOverrideSet& set) noexcept {
    for (const PrefabNodeInfo& info : archetype.NodeInfo()) {
        PrefabNodeAddress address(set.addresses.GetAllocator());
        address.node = info.node;
        if (!set.addresses.TryPushBack(Move(address))) {
            return false;
        }
    }

    set.archetypeNodes = static_cast<uint32>(set.addresses.Size());
    for (usize index = 0; index < addresses.Size(); ++index) {
        PrefabValueOverride value(set.values.GetAllocator());
        value.address = addresses[index];
        value.wireType = I64Wire;
        const uint64 bits = static_cast<uint64>(static_cast<int64>(OverrideValue));
        for (uint32 shift = 0; shift < 64; shift += 8) {
            if (!value.payload.TryPushBack(static_cast<uint8>(bits >> shift))) {
                return false;
            }
        }

        if (!value.path.TryPushBack(fields[index]) || !set.values.TryPushBack(Move(value))) {
            return false;
        }
    }

    set.values.Sort([](const PrefabValueOverride& left, const PrefabValueOverride& right) noexcept {
        return left.address < right.address;
    });
    if (!set.typeVersions.TryPushBack(VersionOf<SubobjectSceneComponent>()) ||
        !set.typeVersions.TryPushBack(VersionOf<SubobjectLogicComponent>())) {
        return false;
    }

    set.typeVersions.Sort(
        [](const PrefabTypeVersion& left, const PrefabTypeVersion& right) noexcept {
            return GuidLess(left.type, right.type);
        });
    return true;
}

// 재생성 묶음의 옛 → 새 짝이다.
struct RegenerationPairs {
    ObjectHandle olds[MaxPairs];
    ObjectHandle news[MaxPairs];
    usize count = 0;

    void Add(ObjectHandle old, ObjectHandle fresh) noexcept {
        if (count < MaxPairs) {
            olds[count] = old;
            news[count] = fresh;
            ++count;
        }
    }
};

ObjectHandle PairRemap(void* user, ObjectHandle old) noexcept {
    const auto* pairs = static_cast<const RegenerationPairs*>(user);
    for (usize index = 0; index < pairs->count; ++index) {
        if (pairs->olds[index] == old) {
            return pairs->news[index];
        }
    }

    return old;
}

// 재생성 시도의 선택이다.
struct RegenerationPlan {
    // 새 Actor를 만든다(아니면 그 Actor를 잃는다).
    bool make = true;
    // 옛 part를 새 part와 짝짓는다(아니면 새 revision이 part를 지운 것처럼 잃는다).
    bool keepPart = true;
    // 참조 교체 동안 PrefabWorld 할당을 모두 실패시킨다.
    test::NFailAllocator* failRemap = nullptr;
};

// SubobjectActor actor를 처리기 순서(Capture → End → Spawn → Restore → 참조 교체 → Finish → 자리
// 놓기)로 다시 만들고 새 Actor 객체를 made에 담는다(만들지 않으면 빈 값). 단계가 실패하면 거짓이다.
bool Regenerate(RegenerationScene& scene, ObjectHandle actor, const RegenerationPlan& plan,
                SubobjectParts& made) noexcept {
    World& world = *scene.target;
    const SubobjectParts old = PartsOf(world, actor);
    made = SubobjectParts{};
    ActorRegenerationRecord record(scene.allocator);
    const ObjectHandle batch[] = {actor};
    if (!world.CaptureActorRegeneration(actor, record) || !world.EndActorsForRegeneration(batch)) {
        return false;
    }

    RegenerationPairs pairs;
    if (plan.make) {
        auto spawned = world.SpawnActorForRegeneration(record.type, record);
        if (!spawned) {
            return false;
        }

        made = PartsOf(world, spawned.Value());
        pairs.Add(old.actor, made.actor);
        pairs.Add(old.root, made.root);
        pairs.Add(old.logic, made.logic);
        if (plan.keepPart) {
            pairs.Add(old.part, made.part);
        }

        if (!world.RestoreActorRegeneration(made.actor, record, &PairRemap, &pairs)) {
            return false;
        }
    }

    if (plan.failRemap != nullptr) {
        plan.failRemap->FailFromAttempt(1);
    }

    const Result<uint32> remapped = world.RemapRegeneratedHandles(&PairRemap, &pairs);
    if (plan.failRemap != nullptr) {
        plan.failRemap->DisableFailure();
    }

    if (!remapped || (plan.make && !world.FinishSpawning(made.actor))) {
        return false;
    }

    world.ReleaseRegenerationSlot(actor);
    return true;
}

bool HoldsEntry(Span<const PrefabOverrideEntryRef> entries, PrefabOverrideEntryKind kind,
                uint32 entry) noexcept {
    for (const PrefabOverrideEntryRef& held : entries) {
        if (held.kind == kind && held.entry == entry) {
            return true;
        }
    }

    return false;
}

// SubobjectActor 하나 원형의 추적 인스턴스(part.setting·logic.level override)다.
struct TrackedSubobject {
    SharedPtr<const PrefabArchetype> archetype;
    PrefabInstanceId id;
    SubobjectParts parts;
    usize actorIndex = 0;
    usize partIndex = 0;
    usize logicIndex = 0;
    // part·logic 값 항목의 위치다.
    uint32 partEntry = 0;
    uint32 logicEntry = 0;
};

bool SpawnTracked(RegenerationScene& scene, TrackedSubobject& out) noexcept {
    const ObjectHandle roots[] = {scene.Author<SubobjectActor>()};
    out.archetype = scene.Make(roots);
    if (!out.archetype) {
        return false;
    }

    // 노드 번호는 override 없는 탐색 인스턴스로 읽는다.
    auto probe = SpawnPrefabArchetype(*scene.prefabs, out.archetype, scene.Tracked(SecondInstance));
    if (!probe || probe.Value().actors.Size() != 1) {
        return false;
    }

    const PrefabInstanceRecord* probed = scene.prefabs->FindInstance(probe.Value().instance);
    const SubobjectParts probeParts = PartsOf(*scene.target, probe.Value().actors[0]);
    out.actorIndex = IndexOf(*probed, probeParts.actor);
    out.partIndex = IndexOf(*probed, probeParts.part);
    out.logicIndex = IndexOf(*probed, probeParts.logic);
    PrefabOverrideSet set(scene.allocator);
    const uint32 addresses[] = {static_cast<uint32>(out.partIndex + 1),
                                static_cast<uint32>(out.logicIndex + 1)};
    const Guid fields[] = {FieldOf<SubobjectSceneComponent>("setting"),
                           FieldOf<SubobjectLogicComponent>("level")};
    if (!BuildSet(*out.archetype, addresses, fields, set)) {
        return false;
    }

    out.partEntry = set.values[0].address == addresses[0] ? 0 : 1;
    out.logicEntry = 1 - out.partEntry;
    SpawnPrefabParams params = scene.Tracked(FirstInstance);
    params.overrides = &set;
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, out.archetype, params);
    if (!spawned || spawned.Value().actors.Size() != 1) {
        return false;
    }

    out.id = spawned.Value().instance;
    out.parts = PartsOf(*scene.target, spawned.Value().actors[0]);
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(out.id);
    return record != nullptr && record->unapplied.IsEmpty() && record->lostNodes.IsEmpty();
}

} // namespace

// 선언 부분 하나를 짝 없이 잃는 재생성(32.79절 c6b-D2·D3): Actor·root·logic 노드는 새 객체, part는
// NotFound다. 장부 칸·liveActors는 그대로이고, part가 잃은 노드이며 그 값 override만 unapplied에
// 남는다(Warning 하나). 다른 인스턴스는 그대로다.
TEST(PrefabRegeneration_ListenerMovesNodes) {
    RegenerationLogs logs;
    REQUIRE(logs.started);
    RegenerationScene scene(1);
    REQUIRE(scene.Ready());
    TrackedSubobject tracked;
    REQUIRE(SpawnTracked(scene, tracked));
    const ObjectHandle probeActor =
        scene.prefabs->FindInstance(scene.prefabs->FindInstanceByGuid(SecondInstance))->actors[0];

    RegenerationPlan plan;
    plan.keepPart = false;
    SubobjectParts made;
    REQUIRE(Regenerate(scene, tracked.parts.actor, plan, made));
    const PrefabArchetype& archetype = *tracked.archetype;
    const auto find = [&](usize index) noexcept {
        return FindPrefabNode(*scene.prefabs, tracked.id, archetype.NodeInfo()[index].node);
    };

    auto actor = find(tracked.actorIndex);
    CHECK(actor && actor.Value() == made.actor);
    auto logic = find(tracked.logicIndex);
    CHECK(logic && logic.Value() == made.logic);
    CHECK(find(tracked.partIndex).Error() == ErrorCode::NotFound);
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(tracked.id);
    REQUIRE(record != nullptr);
    REQUIRE(record->actors.Size() == 1);
    CHECK(record->actors[0] == made.actor);
    CHECK(record->liveActors == 1);
    CHECK(scene.target->GetActorLedgerInstance(made.actor) == tracked.id.slot);
    REQUIRE(record->lostNodes.Size() == 1);
    CHECK(record->lostNodes[0] == tracked.partIndex);
    REQUIRE(record->unapplied.Size() == 1);
    CHECK(HoldsEntry(record->unapplied.View(), PrefabOverrideEntryKind::Value, tracked.partEntry));
    CHECK(!record->unappliedIncomplete);
    CHECK(logs.Orphaned() == 1);
    CHECK(logs.Errors() == 0);

    // 다른 인스턴스는 그대로다.
    const PrefabInstanceRecord* probe =
        scene.prefabs->FindInstance(scene.prefabs->FindInstanceByGuid(SecondInstance));
    REQUIRE(probe != nullptr);
    CHECK(probe->actors[0] == probeActor);
    CHECK(probe->lostNodes.IsEmpty());

    // 모두 짝지으면 잃는 노드가 없고 Warning도 없다.
    SubobjectParts again;
    REQUIRE(Regenerate(scene, made.actor, RegenerationPlan{}, again));
    auto moved = find(tracked.actorIndex);
    CHECK(moved && moved.Value() == again.actor);
    CHECK(record->lostNodes.Size() == 1);
    CHECK(record->unapplied.Size() == 1);
    CHECK(logs.Orphaned() == 1);
    CHECK(logs.Errors() == 0);
}

// 두 Actor 인스턴스에서 하나를 다시 만들지 못하면(32.79절 c6b-D2·D3) 그 Actor가 actors에서
// 빠지고 liveActors 1이며, 그 Actor의 노드 넷이 잃은 노드이고 그 노드의 override가 unapplied다.
TEST(PrefabRegeneration_LostActorKeepsOverrides) {
    RegenerationLogs logs;
    REQUIRE(logs.started);
    RegenerationScene scene(2);
    REQUIRE(scene.Ready());
    const ObjectHandle roots[] = {scene.Author<SubobjectActor>(), scene.Author<SubobjectActor>()};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    auto probe = SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Tracked(SecondInstance));
    REQUIRE(probe);
    REQUIRE(probe.Value().actors.Size() == 2);
    const PrefabInstanceRecord* probed = scene.prefabs->FindInstance(probe.Value().instance);
    REQUIRE(probed != nullptr);
    const SubobjectParts second = PartsOf(*scene.target, probe.Value().actors[1]);
    const usize logicIndex = IndexOf(*probed, second.logic);
    PrefabOverrideSet set(scene.allocator);
    const uint32 addresses[] = {static_cast<uint32>(logicIndex + 1)};
    const Guid fields[] = {FieldOf<SubobjectLogicComponent>("level")};
    REQUIRE(BuildSet(*archetype, addresses, fields, set));
    SpawnPrefabParams params = scene.Tracked(FirstInstance);
    params.overrides = &set;
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, params);
    REQUIRE(spawned);
    REQUIRE(spawned.Value().actors.Size() == 2);
    const PrefabInstanceId id = spawned.Value().instance;
    const SubobjectParts lost = PartsOf(*scene.target, spawned.Value().actors[1]);
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(id);
    REQUIRE(record != nullptr);
    usize expected[SubobjectActorNodes] = {IndexOf(*record, lost.actor),
                                           IndexOf(*record, lost.root), IndexOf(*record, lost.part),
                                           IndexOf(*record, lost.logic)};

    RegenerationPlan plan;
    plan.make = false;
    SubobjectParts none;
    REQUIRE(Regenerate(scene, lost.actor, plan, none));
    record = scene.prefabs->FindInstance(id);
    REQUIRE(record != nullptr);
    REQUIRE(record->actors.Size() == 1);
    CHECK(record->actors[0] == spawned.Value().actors[0]);
    CHECK(record->liveActors == 1);
    REQUIRE(record->lostNodes.Size() == SubobjectActorNodes);
    for (const usize index : expected) {
        bool found = false;
        for (const uint32 node : record->lostNodes) {
            found = found || node == index;
        }

        CHECK(found);
        CHECK(record->nodes[index].IsNull());
    }

    REQUIRE(record->unapplied.Size() == 1);
    CHECK(HoldsEntry(record->unapplied.View(), PrefabOverrideEntryKind::Value, 0));
    CHECK(logs.Orphaned() == 1);
    CHECK(logs.Errors() == 0);
}

// PrefabWorld를 없애면 listener도 지운다(32.79절 c6b-D2): 같은 World에 다시 만들 수 있고, 새
// PrefabWorld의 추적 항목만 옮긴다.
TEST(PrefabRegeneration_ListenerRemovedWithWorld) {
    RegenerationLogs logs;
    REQUIRE(logs.started);
    RegenerationScene scene(3);
    REQUIRE(scene.Ready());
    scene.prefabs.Reset();
    // 없앤 PrefabWorld가 남긴 listener가 없으면 재생성 참조 교체가 그것을 부르지 않는다.
    SpawnParams params;
    params.level = scene.target->PersistentLevel();
    auto plain = scene.target->SpawnActor<SubobjectActor>(params);
    REQUIRE(plain);
    SubobjectParts plainMade;
    REQUIRE(Regenerate(scene, plain.Value(), RegenerationPlan{}, plainMade));
    REQUIRE(scene.Bind());
    TrackedSubobject tracked;
    REQUIRE(SpawnTracked(scene, tracked));
    SubobjectParts made;
    REQUIRE(Regenerate(scene, tracked.parts.actor, RegenerationPlan{}, made));
    auto actor = FindPrefabNode(*scene.prefabs, tracked.id,
                                tracked.archetype->NodeInfo()[tracked.actorIndex].node);
    CHECK(actor && actor.Value() == made.actor);
    CHECK(logs.Errors() == 0);
}

// 고아 override를 남기다 할당이 실패하면(32.79절 c6b-D3) handle은 옮기고 항목에
// unappliedIncomplete를 표시한다(Error 로그 하나 — 조용히 잃지 않는다).
TEST(PrefabRegeneration_AllocationFailureMarksIncomplete) {
    RegenerationLogs logs;
    REQUIRE(logs.started);
    RegenerationScene scene(4);
    REQUIRE(scene.Ready());
    TrackedSubobject tracked;
    REQUIRE(SpawnTracked(scene, tracked));
    RegenerationPlan plan;
    plan.keepPart = false;
    plan.failRemap = &scene.failing;
    SubobjectParts made;
    REQUIRE(Regenerate(scene, tracked.parts.actor, plan, made));
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(tracked.id);
    REQUIRE(record != nullptr);
    CHECK(record->unappliedIncomplete);
    CHECK(record->nodes[tracked.actorIndex] == made.actor);
    CHECK(record->nodes[tracked.partIndex].IsNull());
    CHECK(logs.Errors() == 1);
    CHECK(logs.Orphaned() == 0);
}

} // namespace prefab_regeneration_tests_file
