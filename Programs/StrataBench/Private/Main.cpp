#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Launch/EntryPoint.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Object/EditObjects.h>
#include <Object/FieldCodecHooks.h>
#include <Object/ModuleTypeRegistrations.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectSlotHold.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/Memory.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <stdio.h>

// 구조 편집 비용 측정 도구다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절 ST4c3d).
// 객체가 많은 편집 World에서 Actor 하나의 기록 삭제·undo·redo 전체 시간과, 그것을 이루는 구간을
// 따로 잰다.
// - recorded delete: TransactionScope 안 DestroyActorsRecorded와 End(회수 포함)
// - undo·redo: TransactionHistory::Undo·Redo
// - 구간: CollectSubtree, CollectStrongReferrers(Registry 전체 훑기), SaveObjectGraphSet(스냅샷),
//   DestroyActor(hold), Settle, 동기 Collect, RestoreActor
// Actor마다 루트 SceneComponent와 그 아래 자식 SceneComponent를 둔다(객체 수 = Actor 수 x
// (1 + Component 수) + Level 등). 할당자는 해제가 O(1)인 벤치 전용이다.
//
// 사용: StrataBench [--actors N] [--components K]
namespace rocks::strata_bench {

namespace {

class BenchAllocator final : public Allocator {
public:
    Result<void*> Allocate(usize bytes, usize alignment, uint32) noexcept override {
        if (bytes == 0) {
            return Result<void*>::Success(nullptr);
        }

        const usize prefix = alignment > sizeof(usize) ? alignment : sizeof(usize);
        void* base = platform::AlignedAllocate(bytes + prefix, prefix);
        if (base == nullptr) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        uint8* user = static_cast<uint8*>(base) + prefix;
        reinterpret_cast<usize*>(user)[-1] = prefix;
        platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&allocations_, 1);
        return Result<void*>::Success(user);
    }

    Result<void> Deallocate(void* address) noexcept override {
        if (address == nullptr) {
            return Result<void>::Success();
        }

        uint8* user = static_cast<uint8*>(address);
        const usize prefix = reinterpret_cast<usize*>(user)[-1];
        platform::AtomicFetchSub<platform::MemoryOrder::Relaxed>(&allocations_, 1);
        platform::AlignedFree(user - prefix);
        return Result<void>::Success();
    }

    uint64 Allocations() const noexcept {
        return platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&allocations_);
    }

private:
    uint64 allocations_ = 0;
};

// 삭제 기록의 스냅샷과 같은 설정이다(바깥 참조는 모두 import).
struct ImportAllExternals final : FieldCodecHooks {
    Result<ExternalAdmission>
    AdmitExternalReference(const ExternalReferenceInfo&) noexcept override {
        return Result<ExternalAdmission>::Success(ExternalAdmission::Import);
    }
};

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr uint32 Rounds = 5;
constexpr uint32 DefaultActors = 200000;
constexpr uint32 DefaultComponents = 4;
// 측정이 지우는 Actor 수(구간·기록·가득 찬 기록부 측정)보다 많아야 한다.
constexpr uint32 MinimumActors = static_cast<uint32>(Rounds * 3 + editor::DefaultMaxTransactions);

// 구간 하나의 최소·최대(나노초)다.
struct TimeRange {
    uint64 best = NumericLimits<uint64>::Max();
    uint64 worst = 0;

    void Add(uint64 nanoseconds) noexcept {
        best = nanoseconds < best ? nanoseconds : best;
        worst = nanoseconds > worst ? nanoseconds : worst;
    }
};

double Milliseconds(uint64 nanoseconds) noexcept {
    return static_cast<double>(nanoseconds) * 1e-6;
}

void Print(const char* name, const TimeRange& span) noexcept {
    printf("  %-26s %9.3f ms (worst %9.3f ms)\n", name, Milliseconds(span.best),
           Milliseconds(span.worst));
}

// Actor와 루트 SceneComponent, 그 아래 자식 (components - 1)개를 만든다.
bool SpawnScene(World& world, uint32 components) noexcept {
    auto actor = world.SpawnActor<Actor>();
    if (!actor) {
        return false;
    }

    auto root = world.AddComponent<SceneComponent>(actor.Value());
    if (!root) {
        return false;
    }

    auto rooted = world.With<Actor>(
        actor.Value(), [&](Actor& value) noexcept { return value.SetRootComponent(root.Value()); });
    if (!rooted) {
        return false;
    }

    for (uint32 index = 1; index < components; ++index) {
        auto child = world.AddComponent<SceneComponent>(actor.Value());
        if (!child) {
            return false;
        }

        auto attached =
            world.With<SceneComponent>(child.Value(), [&](SceneComponent& scene) noexcept {
                return scene.AttachTo(root.Value());
            });
        if (!attached) {
            return false;
        }
    }

    return true;
}

// 영구 Level의 actor 색인이다(없으면 false).
bool PositionOf(World& world, ObjectHandle actor, uint32& out) noexcept {
    auto found = world.With<Level>(world.PersistentLevel(), [&](Level& level) noexcept {
        const Span<const ObjectHandle> actors = level.Actors();
        for (usize index = 0; index < actors.Size(); ++index) {
            if (actors[index] == actor) {
                out = static_cast<uint32>(index);
                return true;
            }
        }

        return false;
    });
    return found && found.Value();
}

// 영구 Level의 끝에서 back번째 Actor다.
ObjectHandle ActorFromEnd(World& world, uint32 back) noexcept {
    auto found = world.With<Level>(world.PersistentLevel(), [&](Level& level) noexcept {
        const Span<const ObjectHandle> actors = level.Actors();
        return back < actors.Size() ? actors[actors.Size() - 1 - back] : ObjectHandle{};
    });
    return found ? found.Value() : ObjectHandle{};
}

int MeasureRecorded(World& world, editor::RegistryEditing& editing, uint32 components) noexcept {
    editor::TransactionHistory& history = editing.History();
    TimeRange deleted;
    TimeRange undone;
    TimeRange redone;
    for (uint32 round = 0; round < Rounds; ++round) {
        // 라운드마다 다른 Actor다(redo 뒤 지운 채로 둔다 — 앞 라운드 것은 이미 Level에 없다).
        const ObjectHandle victim = ActorFromEnd(world, 0);
        if (victim.IsNull()) {
            return 30;
        }

        const uint64 started = platform::MonotonicNanoseconds();
        {
            editor::TransactionScope scope(history, "Delete");
            const ObjectHandle roots[] = {victim};
            if (!editor::DestroyActorsRecorded(history, world, roots)) {
                return 31;
            }
        }

        const uint64 afterDelete = platform::MonotonicNanoseconds();
        if (!history.Undo()) {
            return 32;
        }

        const uint64 afterUndo = platform::MonotonicNanoseconds();
        if (!history.Redo()) {
            return 33;
        }

        const uint64 afterRedo = platform::MonotonicNanoseconds();
        deleted.Add(afterDelete - started);
        undone.Add(afterUndo - afterDelete);
        redone.Add(afterRedo - afterUndo);
    }

    printf(" recorded (1 actor, %u components, %u rounds):\n", components, Rounds);
    Print("delete (scope end)", deleted);
    Print("undo", undone);
    Print("redo", redone);
    return 0;
}

// 기록부가 가득 찬 뒤의 기록 삭제다(가장 오래된 구조 Transaction을 버리며 기록부 전체 고정을 다시
// 구한다 — RefreshAllPins). 먼저 한도만큼 채운 뒤 잰다.
int MeasureEviction(World& world, editor::RegistryEditing& editing) noexcept {
    editor::TransactionHistory& history = editing.History();
    TimeRange evicting;
    for (uint32 round = 0; round < editor::DefaultMaxTransactions + Rounds; ++round) {
        const ObjectHandle victim = ActorFromEnd(world, 0);
        if (victim.IsNull()) {
            return 50;
        }

        const uint64 started = platform::MonotonicNanoseconds();
        {
            editor::TransactionScope scope(history, "Delete");
            const ObjectHandle roots[] = {victim};
            if (!editor::DestroyActorsRecorded(history, world, roots)) {
                return 51;
            }
        }

        if (round >= editor::DefaultMaxTransactions) {
            evicting.Add(platform::MonotonicNanoseconds() - started);
        }
    }

    printf(" history full (%zu transactions, %u rounds):\n",
           static_cast<size_t>(editor::DefaultMaxTransactions), Rounds);
    Print("delete evicting oldest", evicting);
    return 0;
}

int MeasureSegments(BenchAllocator& memory, World& world) noexcept {
    TimeRange subtree;
    TimeRange referrers;
    TimeRange snapshot;
    TimeRange destroy;
    TimeRange settle;
    TimeRange collect;
    TimeRange restore;
    ObjectRegistry& objects = world.Objects();
    uint32 nodeCount = 0;
    usize snapshotBytes = 0;
    // 마지막 동기 Collect의 보고다(GC 클러스터가 표식 비용을 줄이는지 본다).
    uint32 examined = 0;
    uint32 marked = 0;
    for (uint32 round = 0; round < Rounds; ++round) {
        const ObjectHandle victim = ActorFromEnd(world, round);
        uint32 position = 0;
        if (victim.IsNull() || !PositionOf(world, victim, position)) {
            return 40;
        }

        Array<ObjectHandle> nodes(memory);
        uint64 started = platform::MonotonicNanoseconds();
        if (!world.CollectSubtree(victim, nodes)) {
            return 41;
        }

        subtree.Add(platform::MonotonicNanoseconds() - started);
        nodeCount = static_cast<uint32>(nodes.Size());

        Array<StrongReferenceField> found(memory);
        started = platform::MonotonicNanoseconds();
        if (!CollectStrongReferrers(objects, world.Access(), nodes.View(), found)) {
            return 42;
        }

        referrers.Add(platform::MonotonicNanoseconds() - started);

        ImportAllExternals hooks;
        ObjectGraphSaveOptions options;
        options.externals = GraphExternalPolicy::Admit;
        options.weakExternals = GraphWeakExternalPolicy::Import;
        options.writeNodeTable = true;
        options.unsaveable = UnsaveablePolicy::Keep;
        options.hooks = &hooks;
        started = platform::MonotonicNanoseconds();
        auto saved = SaveObjectGraphSet(memory, objects, world.Access(), nodes.View(), options);
        if (!saved) {
            return 43;
        }

        snapshot.Add(platform::MonotonicNanoseconds() - started);
        Array<ObjectHandle> imports(memory);
        for (const GraphExternal& external : saved.Value().Externals()) {
            if (!imports.TryPushBack(external.target)) {
                return 44;
            }
        }

        Array<uint8> bytes = saved.Value().TakeBytes();
        snapshotBytes = bytes.Size();

        ObjectSlotHold hold;
        started = platform::MonotonicNanoseconds();
        if (!world.DestroyActor(victim, hold)) {
            return 45;
        }

        destroy.Add(platform::MonotonicNanoseconds() - started);
        started = platform::MonotonicNanoseconds();
        if (!world.Settle()) {
            return 46;
        }

        settle.Add(platform::MonotonicNanoseconds() - started);
        started = platform::MonotonicNanoseconds();
        auto collected = objects.Collect(world.Access());
        if (!collected) {
            return 47;
        }

        collect.Add(platform::MonotonicNanoseconds() - started);
        examined = collected.Value().examined;
        marked = collected.Value().marked;
        started = platform::MonotonicNanoseconds();
        if (!world.RestoreActor(world.PersistentLevel(), bytes.View(), imports.View(), hold,
                                position)) {
            return 48;
        }

        restore.Add(platform::MonotonicNanoseconds() - started);
        hold.Release();
    }

    printf(" segments (1 actor, %u nodes, snapshot %zu bytes, %u rounds):\n", nodeCount,
           static_cast<size_t>(snapshotBytes), Rounds);
    Print("CollectSubtree", subtree);
    Print("CollectStrongReferrers", referrers);
    Print("SaveObjectGraphSet", snapshot);
    Print("DestroyActor(hold)", destroy);
    Print("Settle", settle);
    Print("Collect (sync)", collect);
    printf("  %-26s examined %u, marked %u\n", "", examined, marked);
    Print("RestoreActor", restore);
    return 0;
}

int Measure(ModuleLoader& modules, uint32 actors, uint32 components) noexcept {
    BenchAllocator memory;
    int status = 0;
    {
        // World 리플렉션 타입은 모듈 로더가 등록한다(Docs/Design/ModuleLoader 3.11절). 등록기는
        // 레지스트리보다 먼저 뗀다(detach).
        if (!modules.Load("World").IsOk()) {
            return 2;
        }

        TypeRegistry types(memory);
        ModuleTypeRegistrations registrations(types, memory);
        if (!modules.AttachTypeRegistrar(registrations).IsOk()) {
            return 2;
        }

        struct DetachTypes {
            ModuleLoader& loader;
            ModuleTypeRegistrations& registrations;

            ~DetachTypes() noexcept {
                loader.DetachTypeRegistrar(registrations);
            }
        } detach{modules, registrations};

        WorldDesc desc;
        desc.name = "StrataBench";
        desc.context = {0x53545242ull, actors};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(memory, memory, types, desc);
        if (!created) {
            return 3;
        }

        World& world = *created.Value();
        if (!world.Initialize()) {
            return 4;
        }

        const uint64 spawnStarted = platform::MonotonicNanoseconds();
        for (uint32 index = 0; index < actors; ++index) {
            if (!SpawnScene(world, components)) {
                return 5;
            }
        }

        const uint64 spawned = platform::MonotonicNanoseconds();
        if (!world.Settle() || !world.Objects().Collect(world.Access())) {
            return 6;
        }

        {
            auto editing = UniquePtr<editor::RegistryEditing>::TryMake(
                memory, memory, world.Objects(), world.Access(), editor::TransactionLimits{});
            if (!editing || !editing.Value()->Start()) {
                return 7;
            }

            printf("actors %u x components %u: live objects %u (spawn %.1f s)\n", actors,
                   components, world.Objects().Stats().liveObjects,
                   Milliseconds(spawned - spawnStarted) * 1e-3);
            fflush(stdout);
            if (const int segments = MeasureSegments(memory, world); segments != 0) {
                return segments;
            }

            fflush(stdout);
            if (const int recorded = MeasureRecorded(world, *editing.Value(), components);
                recorded != 0) {
                return recorded;
            }

            fflush(stdout);
            if (const int evicted = MeasureEviction(world, *editing.Value()); evicted != 0) {
                return evicted;
            }

            fflush(stdout);
        }

        created.Value().Reset();
    }

    return memory.Allocations() == 0 ? status : 19;
}

uint32 ParseCount(StringView text) noexcept {
    uint32 value = 0;
    for (const char* digit = text.Data(); *digit >= '0' && *digit <= '9'; ++digit) {
        value = value * 10 + static_cast<uint32>(*digit - '0');
    }

    return value;
}

// 실행 본문이다(Launch 공통 실행 계층이 크래시 수집·명령줄 캡처 뒤 부른다).
int RunMain(launch::ApplicationContext& context) noexcept {
    const Span<const StringView> arguments = context.Arguments();
    uint32 actors = DefaultActors;
    uint32 components = DefaultComponents;
    for (usize index = 0; index + 1 < arguments.Size(); ++index) {
        if (arguments[index] == StringView("--actors")) {
            actors = ParseCount(arguments[index + 1]);
        } else if (arguments[index] == StringView("--components")) {
            components = ParseCount(arguments[index + 1]);
        }
    }

    if (actors <= MinimumActors || components == 0) {
        printf("StrataBench needs --actors > %u and --components > 0\n", MinimumActors);
        return 1;
    }

    if (const int status = Measure(context.Modules(), actors, components); status != 0) {
        printf("StrataBench failed with status %d\n", status);
        return status;
    }

    return 0;
}

// 무인 측정 도구다. 실패가 대화상자에서 멈추지 않게 OS·CRT 오류 대화상자를 끈다.
const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription Description{
        .name = "StrataBench",
        .kind = launch::ApplicationKind::Tool,
        .settings = {.suppressSystemErrorDialogs = true},
        .run = &RunMain};
    return Description;
}

} // namespace

} // namespace rocks::strata_bench

ROCKS_IMPLEMENT_APPLICATION(rocks::strata_bench::Describe)
