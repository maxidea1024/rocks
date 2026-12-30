#include <Core/Containers/HashMap.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Launch/EntryPoint.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Object/ModuleTypeRegistrations.h>
#include <Object/TypeRegistry.h>
#include <Platform/Clock.h>
#include <Platform/Memory.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabSpawn.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <stdio.h>

// 프리팹 spawn 비용 측정 도구다(Docs/Design/Prefab/09-Pf3Spawn.ko.md 12.9절 PF3e, 목표는
// 04-StoragePropagationRuntime.ko.md 3.9절). 원형은 엔진 Actor 하나와 SceneComponent(노드 수 -
// 1)이고, 같은 그래프를 두 길로 만든다:
// - direct: SpawnActor<Actor> + AddComponent<SceneComponent>(노드 수 - 1)
// - prefab: 단건 SpawnPrefabArchetype(lease 없는 편집기 형태 PrefabWorld·Editor 구성 — 원형
//   해석은 측정 밖. 묶음 SpawnPrefabBatch는 lease가 있는 게임 형태라 재지 않는다)
// 길마다 spawn 시간(인스턴스당), 늘어난 살아 있는 할당 byte(Actor당), spawn 뒤 증분 GC 한
// cycle(기본 예산 slice)의 표식 시간과 다룬 객체 수를 잰다. 경우마다 repeat번 돌리며 길 순서를
// 번갈아(heap 데움 편향을 나눈다) 시간은 중앙값을 찍는다.
//
// 사용: PrefabBench [--instances N] [--wide-nodes N] [--gc-objects N] [--repeat N]
//   --instances: 작은 원형(SmallNodes 노드) spawn 수(기본 10000)
//   --wide-nodes: 넓은 원형의 노드 수(기본 4096 — 한 번 spawn)
//   --gc-objects: GC 측정 때 쌓을 객체 수(기본 1000000 — 작은 원형 spawn 수 = 이 값 / SmallNodes)
//   --repeat: 경우마다 반복 수(기본 3, 최대 MaxRepeats)
namespace {

using namespace rocks;

class BenchAllocator final : public Allocator {
public:
    Result<void*> Allocate(usize bytes, usize alignment, uint32) noexcept override {
        if (bytes == 0) {
            return Result<void*>::Success(nullptr);
        }

        // 앞자리에 크기와 앞자리 폭을 둔다.
        const usize header = 2 * sizeof(usize);
        const usize prefix = alignment > header ? alignment : header;
        void* base = platform::AlignedAllocate(bytes + prefix, prefix);
        if (base == nullptr) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        uint8* user = static_cast<uint8*>(base) + prefix;
        reinterpret_cast<usize*>(user)[-1] = prefix;
        reinterpret_cast<usize*>(user)[-2] = bytes;
        ++allocations_;
        live_ += bytes;
        return Result<void*>::Success(user);
    }

    Result<void> Deallocate(void* address) noexcept override {
        if (address == nullptr) {
            return Result<void>::Success();
        }

        uint8* user = static_cast<uint8*>(address);
        const usize prefix = reinterpret_cast<usize*>(user)[-1];
        live_ -= reinterpret_cast<usize*>(user)[-2];
        --allocations_;
        platform::AlignedFree(user - prefix);
        return Result<void>::Success();
    }

    uint64 Allocations() const noexcept {
        return allocations_;
    }

    uint64 Live() const noexcept {
        return live_;
    }

private:
    // 측정은 한 스레드다(World·spawn 모두 이 스레드 — worker 없음).
    uint64 allocations_ = 0;
    uint64 live_ = 0;
};

constexpr double FrameSeconds = 1.0 / 60.0;
// 작은 원형의 노드 수다(3.9절 — Actor 하나 + Component 15).
constexpr uint32 SmallNodes = 16;
constexpr uint32 DefaultInstances = 10000;
constexpr uint32 DefaultWideNodes = 4096;
constexpr uint32 DefaultGcObjects = 1000000;
constexpr uint32 DefaultRepeats = 3;
constexpr uint32 MaxRepeats = 15;

// 종료 상태다(0 성공).
enum class BenchStatus : int {
    Ok = 0,
    Usage = 1,
    ModuleLoad = 2,
    Leak = 3,
    Archetype = 10,
    DirectWorld = 20,
    DirectSpawn = 21,
    DirectGc = 22,
    DirectShutdown = 23,
    PrefabWorldInit = 30,
    PrefabCreate = 31,
    PrefabSpawn = 32,
    PrefabGc = 33,
    PrefabShutdown = 34
};

// 실패 원인을 찍고 status를 돌려준다(조용한 실패 금지).
BenchStatus Fail(BenchStatus status, const char* what, ErrorCode error = ErrorCode::None) noexcept {
    if (error == ErrorCode::None) {
        printf("PrefabBench: %s\n", what);
    } else {
        printf("PrefabBench: %s: %s\n", what, ErrorCodeName(error));
    }

    fflush(stdout);
    return status;
}
// World context 종류 표지와 원형 자산 id다.
constexpr uint64 BenchContextKind = 0x5052464250454e43ull;
constexpr AssetId BenchAsset{Guid{0x5052464250454e43ull, 1}};
// 원형 Component NodeGuid의 앞 절반이다(뒤 절반은 1부터 차례로).
constexpr uint64 BenchNodeHigh = 0x50524642004e4f44ull;

double Microseconds(uint64 nanoseconds, uint64 count) noexcept {
    return count != 0 ? static_cast<double>(nanoseconds) * 1e-3 / static_cast<double>(count) : 0.0;
}

double Ratio(uint64 numerator, uint64 denominator) noexcept {
    return denominator != 0 ? static_cast<double>(numerator) / static_cast<double>(denominator)
                            : 0.0;
}

UniquePtr<World> MakeWorld(Allocator& memory, TypeRegistry& types, StringView name,
                           uint64 salt) noexcept {
    WorldDesc desc;
    desc.name = name;
    desc.context = {BenchContextKind, salt};
    desc.timeStep = {FrameSeconds, 0.25, 8};
    auto created = UniquePtr<World>::TryMake(memory, memory, types, desc);
    return created ? Move(created.Value()) : UniquePtr<World>();
}

// Component 노드마다 차례 NodeGuid를 주는 콜백이다(같은 노드에는 같은 값 — PrefabNodeGuids 계약).
struct SequentialGuids {
    explicit SequentialGuids(Allocator& allocator) noexcept : issued(allocator) {
    }

    static Result<Guid> Lookup(ObjectHandle node, void* user) noexcept {
        auto* self = static_cast<SequentialGuids*>(user);
        if (const Guid* found = self->issued.Find(node)) {
            return Result<Guid>::Success(*found);
        }

        const Guid guid{BenchNodeHigh, self->next++};
        if (auto inserted = self->issued.Insert(node, guid); !inserted) {
            return Result<Guid>::Failure(inserted.Error());
        }

        return Result<Guid>::Success(guid);
    }

    HashMap<ObjectHandle, Guid> issued;
    uint64 next = 1;
};

// level에 Actor 하나와 SceneComponent(nodes - 1)을 만든다(직접 길과 원형 원본이 함께 쓴다).
Result<ObjectHandle> SpawnDirect(World& world, ObjectHandle level, uint32 nodes) noexcept {
    SpawnParams params;
    params.level = level;
    auto actor = world.SpawnActor<Actor>(params);
    if (!actor) {
        return actor;
    }

    for (uint32 index = 1; index < nodes; ++index) {
        if (auto component = world.AddComponent<SceneComponent>(actor.Value()); !component) {
            return Result<ObjectHandle>::Failure(component.Error());
        }
    }

    return actor;
}

// nodes 노드 원형을 원본 World에서 인코딩해 Editor 구성으로 해석한다(원본 World는 닫는다).
// 실패하면 원인을 찍고 빈 값을 돌려준다.
SharedPtr<const PrefabArchetype> BuildArchetype(Allocator& memory, TypeRegistry& types,
                                                uint32 nodes) noexcept {
    UniquePtr<World> source = MakeWorld(memory, types, "PrefabBenchSource", 1);
    if (source.Get() == nullptr) {
        (void)Fail(BenchStatus::Archetype, "source world allocation failed");
        return {};
    }

    if (auto ready = source->Initialize(); !ready) {
        (void)Fail(BenchStatus::Archetype, "source world initialize failed", ready.Error());
        return {};
    }

    SharedPtr<const PrefabArchetype> made;
    auto level = source->CreateLevel("Source");
    auto actor = level ? SpawnDirect(*source, level.Value(), nodes)
                       : Result<ObjectHandle>::Failure(level.Error());
    if (!actor) {
        (void)Fail(BenchStatus::Archetype, "source graph failed", actor.Error());
    } else {
        SequentialGuids guids(memory);
        PrefabBodyEncodeResult encoded(memory);
        const ObjectHandle roots[] = {actor.Value()};
        if (auto done =
                EncodePrefabBody(memory, source->Objects(), types, source->Access(), roots,
                                 PrefabNodeGuids{&SequentialGuids::Lookup, &guids}, encoded);
            !done) {
            (void)Fail(BenchStatus::Archetype, "encode failed", done.Error());
        } else {
            PrefabArchetypeInput input(memory);
            input.asset = BenchAsset;
            input.contentRevision =
                ComputePrefabContentRevision(encoded.bytes.View(), encoded.nodeInfo.View());
            input.objectCount = encoded.description.objectCount;
            const bool copied =
                input.body.TryAppend(encoded.bytes.View()) &&
                input.nodeInfo.TryAppend(encoded.nodeInfo.View()) &&
                input.bodyTypes.TryAppend(encoded.description.types.View()) &&
                input.bodySubobjects.TryAppend(encoded.description.subobjects.View());
            auto key = copied ? ComputePrefabResolvedRevision(
                                    memory, types, ClassDefaultsConfiguration::Editor,
                                    PrefabResolveKeyInput{input.contentRevision, input.objectCount,
                                                          input.bodyTypes.View(),
                                                          input.bodySubobjects.View()})
                              : Result<ContentHash>::Failure(ErrorCode::OutOfMemory);
            if (!key) {
                (void)Fail(BenchStatus::Archetype, "resolve key failed", key.Error());
            } else {
                input.resolvedRevision = key.Value();
                auto resolved = ResolvePrefabArchetype(
                    memory, types, ClassDefaultsConfiguration::Editor, Move(input));
                if (resolved) {
                    made = Move(resolved.Value());
                } else {
                    (void)Fail(BenchStatus::Archetype, "resolve failed", resolved.Error());
                }
            }
        }
    }

    // 원형은 원본 World와 무관하지만 닫기 실패는 측정 환경 오류라 경우 전체를 실패로 둔다.
    if (auto closed = source->Shutdown(); !closed) {
        (void)Fail(BenchStatus::Archetype, "source world shutdown failed", closed.Error());
        return {};
    }

    return made;
}

// 한 길·한 번의 측정 값이다.
struct PathSample {
    uint64 spawnNanoseconds = 0;
    // spawn 동안 늘어난 살아 있는 할당 byte다.
    uint64 liveBytes = 0;
    GcReport gc;
    // 증분 cycle의 slice 수다.
    uint32 slices = 0;
};

// 증분 GC 한 cycle을 기본 예산 slice로 끝까지 돌린다(3.9절 — Tick 밖, 소유 스레드 safepoint).
Result<void> CollectIncremental(World& world, PathSample& out) noexcept {
    ObjectRegistry& objects = world.Objects();
    if (auto begun = objects.BeginCollection(world.Access()); !begun) {
        return begun;
    }

    for (;;) {
        auto step = objects.StepCollection(world.Access());
        if (!step) {
            return Result<void>::Failure(step.Error());
        }

        ++out.slices;
        if (step.Value().IsComplete()) {
            break;
        }
    }

    out.gc = objects.LastGcReport();
    return Result<void>::Success();
}

// 직접 길: 새 World에 instances번 SpawnDirect를 부르고 잰다.
BenchStatus MeasureDirect(BenchAllocator& memory, TypeRegistry& types, uint32 nodes,
                          uint32 instances, PathSample& out) noexcept {
    UniquePtr<World> world = MakeWorld(memory, types, "PrefabBenchDirect", 2);
    if (world.Get() == nullptr) {
        return Fail(BenchStatus::DirectWorld, "direct world allocation failed");
    }

    if (auto ready = world->Initialize(); !ready) {
        return Fail(BenchStatus::DirectWorld, "direct world initialize failed", ready.Error());
    }

    const ObjectHandle level = world->PersistentLevel();
    const uint64 before = memory.Live();
    const uint64 started = platform::MonotonicNanoseconds();
    for (uint32 index = 0; index < instances; ++index) {
        if (auto actor = SpawnDirect(*world, level, nodes); !actor) {
            return Fail(BenchStatus::DirectSpawn, "direct spawn failed", actor.Error());
        }
    }

    out.spawnNanoseconds = platform::MonotonicNanoseconds() - started;
    out.liveBytes = memory.Live() - before;
    if (auto collected = CollectIncremental(*world, out); !collected) {
        return Fail(BenchStatus::DirectGc, "direct gc cycle failed", collected.Error());
    }

    if (auto closed = world->Shutdown(); !closed) {
        return Fail(BenchStatus::DirectShutdown, "direct world shutdown failed", closed.Error());
    }

    return BenchStatus::Ok;
}

// prefab 길: 새 World의 편집기 형태 PrefabWorld로 instances번 SpawnPrefabArchetype을 부르고 잰다.
BenchStatus MeasurePrefab(BenchAllocator& memory, TypeRegistry& types,
                          const SharedPtr<const PrefabArchetype>& archetype, uint32 instances,
                          PathSample& out) noexcept {
    UniquePtr<World> world = MakeWorld(memory, types, "PrefabBenchPrefab", 3);
    if (world.Get() == nullptr) {
        return Fail(BenchStatus::PrefabWorldInit, "prefab world allocation failed");
    }

    if (auto ready = world->Initialize(); !ready) {
        return Fail(BenchStatus::PrefabWorldInit, "prefab world initialize failed", ready.Error());
    }

    BenchStatus status = BenchStatus::Ok;
    PrefabArchetypeCache cache(memory);
    {
        PrefabWorldDesc desc;
        desc.world = world.Get();
        desc.cache = &cache;
        desc.configuration = ClassDefaultsConfiguration::Editor;
        auto prefabs = PrefabWorld::Create(memory, desc);
        if (!prefabs) {
            return Fail(BenchStatus::PrefabCreate, "prefab world create failed", prefabs.Error());
        }

        SpawnPrefabParams params;
        params.level = world->PersistentLevel();
        const uint64 before = memory.Live();
        const uint64 started = platform::MonotonicNanoseconds();
        for (uint32 index = 0; index < instances && status == BenchStatus::Ok; ++index) {
            auto spawned = SpawnPrefabArchetype(*prefabs.Value(), archetype, params);
            if (!spawned) {
                status = Fail(BenchStatus::PrefabSpawn, "prefab spawn failed", spawned.Error());
            } else if (spawned.Value().actors.Size() != 1) {
                status = Fail(BenchStatus::PrefabSpawn, "prefab spawn left an empty instance");
            }
        }

        out.spawnNanoseconds = platform::MonotonicNanoseconds() - started;
        out.liveBytes = memory.Live() - before;
        if (status == BenchStatus::Ok) {
            if (auto collected = CollectIncremental(*world, out); !collected) {
                status = Fail(BenchStatus::PrefabGc, "prefab gc cycle failed", collected.Error());
            }
        }
    }

    if (auto closed = world->Shutdown(); !closed && status == BenchStatus::Ok) {
        status = Fail(BenchStatus::PrefabShutdown, "prefab world shutdown failed", closed.Error());
    }

    world.Reset();
    cache.Clear();
    return status;
}

// 값들의 중앙값이다(짝수 개면 아래 쪽 — 정렬은 제자리 삽입).
uint64 Median(uint64* values, uint32 count) noexcept {
    for (uint32 index = 1; index < count; ++index) {
        const uint64 value = values[index];
        uint32 at = index;
        while (at > 0 && values[at - 1] > value) {
            values[at] = values[at - 1];
            --at;
        }

        values[at] = value;
    }

    return count != 0 ? values[(count - 1) / 2] : 0;
}

// nodes 노드 원형을 instances번 두 길로 repeat번 만들고 결과를 찍는다.
BenchStatus MeasureCase(BenchAllocator& memory, TypeRegistry& types, const char* label,
                        uint32 nodes, uint32 instances, uint32 repeats) noexcept {
    SharedPtr<const PrefabArchetype> archetype = BuildArchetype(memory, types, nodes);
    if (!archetype) {
        return BenchStatus::Archetype;
    }

    PathSample direct[MaxRepeats];
    PathSample prefab[MaxRepeats];
    for (uint32 round = 0; round < repeats; ++round) {
        // 길 순서를 번갈아 앞 길이 데운 heap의 이득을 두 길에 나눈다.
        const bool directFirst = round % 2 == 0;
        for (uint32 turn = 0; turn < 2; ++turn) {
            const bool runDirect = (turn == 0) == directFirst;
            const BenchStatus status =
                runDirect ? MeasureDirect(memory, types, nodes, instances, direct[round])
                          : MeasurePrefab(memory, types, archetype, instances, prefab[round]);
            if (status != BenchStatus::Ok) {
                return status;
            }
        }
    }

    uint64 directSpawn[MaxRepeats];
    uint64 prefabSpawn[MaxRepeats];
    uint64 directMark[MaxRepeats];
    uint64 prefabMark[MaxRepeats];
    printf("%s: nodes=%u instances=%u objects=%llu repeats=%u\n", label, nodes, instances,
           static_cast<unsigned long long>(static_cast<uint64>(nodes) * instances), repeats);
    printf("  spawn us/instance (direct/prefab per round):");
    for (uint32 round = 0; round < repeats; ++round) {
        directSpawn[round] = direct[round].spawnNanoseconds;
        prefabSpawn[round] = prefab[round].spawnNanoseconds;
        directMark[round] = direct[round].gc.markNanoseconds;
        prefabMark[round] = prefab[round].gc.markNanoseconds;
        printf(" %.2f/%.2f", Microseconds(directSpawn[round], instances),
               Microseconds(prefabSpawn[round], instances));
    }

    printf("\n");
    const uint64 directMedian = Median(directSpawn, repeats);
    const uint64 prefabMedian = Median(prefabSpawn, repeats);
    printf("  spawn median: direct=%.2fus prefab=%.2fus prefab/direct=%.2f\n",
           Microseconds(directMedian, instances), Microseconds(prefabMedian, instances),
           Ratio(prefabMedian, directMedian));
    // 작은 원형·넓은 원형 모두 인스턴스당 Actor 하나다(byte는 실행마다 같다 — 첫 번째).
    printf("  live bytes/actor: direct=%.1f prefab=%.1f prefab-direct=%.1f\n",
           static_cast<double>(direct[0].liveBytes) / instances,
           static_cast<double>(prefab[0].liveBytes) / instances,
           (static_cast<double>(prefab[0].liveBytes) - static_cast<double>(direct[0].liveBytes)) /
               instances);
    // 증분 cycle 하나다. 표식은 Level 클러스터 단위라 짧다 — examined·marked가 다룬 객체 수이고,
    // 그 수에 비해 짧은 cycle 시간이 객체마다 trace하지 않았음을 보인다(작업 계수 work는
    // countGcWork 정지형 직렬 수집만 세므로 여기서는 0이다).
    const GcReport& directGc = direct[0].gc;
    const GcReport& prefabGc = prefab[0].gc;
    printf("  gc mark median: direct=%.1fus prefab=%.1fus\n",
           Microseconds(Median(directMark, repeats), 1),
           Microseconds(Median(prefabMark, repeats), 1));
    printf("  gc cycle: direct cycle=%.1fus (begin %.1f sweep %.1f) slices=%u examined=%u "
           "marked=%u retired=%u | prefab cycle=%.1fus (begin %.1f sweep %.1f) slices=%u "
           "examined=%u marked=%u retired=%u\n",
           Microseconds(directGc.durationNanoseconds, 1),
           Microseconds(directGc.beginNanoseconds, 1), Microseconds(directGc.sweepNanoseconds, 1),
           direct[0].slices, directGc.examined, directGc.marked, directGc.retired,
           Microseconds(prefabGc.durationNanoseconds, 1),
           Microseconds(prefabGc.beginNanoseconds, 1), Microseconds(prefabGc.sweepNanoseconds, 1),
           prefab[0].slices, prefabGc.examined, prefabGc.marked, prefabGc.retired);
    fflush(stdout);
    return BenchStatus::Ok;
}

BenchStatus Measure(ModuleLoader& modules, uint32 instances, uint32 wideNodes, uint32 gcObjects,
                    uint32 repeats) noexcept {
    BenchAllocator memory;
    BenchStatus status = BenchStatus::Ok;
    {
        // Prefab(World 포함 의존 폐포)의 리플렉션 타입은 모듈 로더가 등록한다(ModuleLoader 3.11절).
        // 등록기는 레지스트리보다 먼저 뗀다.
        if (auto loaded = modules.Load("Prefab"); !loaded.IsOk()) {
            return Fail(BenchStatus::ModuleLoad, "Prefab module load failed", loaded.error);
        }

        TypeRegistry types(memory);
        ModuleTypeRegistrations registrations(types, memory);
        if (auto attached = modules.AttachTypeRegistrar(registrations); !attached.IsOk()) {
            return Fail(BenchStatus::ModuleLoad, "type registrar attach failed", attached.error);
        }

        struct DetachTypes {
            ModuleLoader& loader;
            ModuleTypeRegistrations& registrations;

            ~DetachTypes() noexcept {
                loader.DetachTypeRegistrar(registrations);
            }
        } detach{modules, registrations};

        status = MeasureCase(memory, types, "small", SmallNodes, instances, repeats);
        if (status == BenchStatus::Ok) {
            status = MeasureCase(memory, types, "wide", wideNodes, 1, repeats);
        }

        if (status == BenchStatus::Ok) {
            status = MeasureCase(memory, types, "gc", SmallNodes, gcObjects / SmallNodes, repeats);
        }
    }

    if (status == BenchStatus::Ok && memory.Allocations() != 0) {
        printf("PrefabBench: leaked %llu allocations (%llu bytes)\n",
               static_cast<unsigned long long>(memory.Allocations()),
               static_cast<unsigned long long>(memory.Live()));
        return BenchStatus::Leak;
    }

    return status;
}

// value를 10진 u32로 읽는다(숫자 아닌 글자·빈 값·넘침은 실패).
bool ParseCount(StringView text, uint32& value) noexcept {
    if (text.IsEmpty()) {
        return false;
    }

    uint64 parsed = 0;
    for (const char digit : text) {
        if (digit < '0' || digit > '9') {
            return false;
        }

        parsed = parsed * 10 + static_cast<uint64>(digit - '0');
        if (parsed > NumericLimits<uint32>::Max()) {
            return false;
        }
    }

    value = static_cast<uint32>(parsed);
    return true;
}

// 실행 본문이다(Launch 공통 실행 계층이 크래시 수집·명령줄 캡처 뒤 부른다).
int RunMain(launch::ApplicationContext& context) noexcept {
    const Span<const StringView> arguments = context.Arguments();
    uint32 instances = DefaultInstances;
    uint32 wideNodes = DefaultWideNodes;
    uint32 gcObjects = DefaultGcObjects;
    uint32 repeats = DefaultRepeats;
    // 인자에 실행 파일은 없다.
    // 인자는 (옵션, 값) 쌍이다.
    for (usize index = 0; index < arguments.Size(); index += 2) {
        uint32* target = nullptr;
        if (arguments[index] == StringView("--instances")) {
            target = &instances;
        } else if (arguments[index] == StringView("--wide-nodes")) {
            target = &wideNodes;
        } else if (arguments[index] == StringView("--gc-objects")) {
            target = &gcObjects;
        } else if (arguments[index] == StringView("--repeat")) {
            target = &repeats;
        } else {
            return static_cast<int>(Fail(BenchStatus::Usage, "unknown argument"));
        }

        if (index + 1 == arguments.Size() || !ParseCount(arguments[index + 1], *target)) {
            return static_cast<int>(
                Fail(BenchStatus::Usage, "option needs a decimal count below 2^32"));
        }
    }

    if (instances == 0 || wideNodes == 0 || gcObjects < SmallNodes || repeats == 0 ||
        repeats > MaxRepeats) {
        printf("PrefabBench: counts must be positive (gc objects at least %u, repeat at most %u)\n",
               SmallNodes, MaxRepeats);
        return static_cast<int>(BenchStatus::Usage);
    }

    const BenchStatus status = Measure(context.Modules(), instances, wideNodes, gcObjects, repeats);
    if (status != BenchStatus::Ok) {
        printf("PrefabBench failed with status %d\n", static_cast<int>(status));
    }

    return static_cast<int>(status);
}

// 무인 측정 도구다. 실패가 대화상자에서 멈추지 않게 OS·CRT 오류 대화상자를 끈다.
const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription Description{
        .name = "PrefabBench",
        .kind = launch::ApplicationKind::Tool,
        .settings = {.suppressSystemErrorDialogs = true},
        .run = &RunMain};
    return Description;
}

} // namespace

ROCKS_IMPLEMENT_APPLICATION(Describe)
