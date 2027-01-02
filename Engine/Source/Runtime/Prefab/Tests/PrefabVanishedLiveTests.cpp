#include "PrefabRemovedTestSupport.h"
#include "PrefabVanishedTestSupport.h"

#include <Base/InitializerList.h>
#include <Prefab/PrefabInstance.h>
#include <TestSupport/NFailAllocator.h>

// 이미 펼친 추적 인스턴스가 있는 채로 클래스의 선언이 바뀌는 시험이다(Docs/Design/Prefab/
// 39-VanishedSubobjects.ko.md 16.46.6절). 스크립트를 다시 올리는 것처럼 Actor를 끝내고, 같은 타입의
// 새 revision을 등록하고, 새로 만든 뒤 PrefabWorld::RefreshVanishedInstances를 부른다.
using namespace rocks;
using namespace rocks::prefab_vanished_test;
namespace prefab_vanished_live_tests_file {

namespace {

constexpr Guid LiveFirst{0x4c495645, 1};
constexpr Guid LiveSecond{0x4c495645, 2};
constexpr usize MaxLivePairs = 16;

struct LivePairs {
    ObjectHandle olds[MaxLivePairs];
    ObjectHandle news[MaxLivePairs];
    usize count = 0;

    // 어느 한쪽이 없으면 사라졌거나 새로 생긴 부분이라 짝이 없다.
    void Add(ObjectHandle old, ObjectHandle fresh) noexcept {
        if (old.IsNull() || fresh.IsNull()) {
            return;
        }

        REQUIRE(count < MaxLivePairs);
        olds[count] = old;
        news[count] = fresh;
        ++count;
    }
};

ObjectHandle LiveRemap(void* user, ObjectHandle old) noexcept {
    const auto* pairs = static_cast<const LivePairs*>(user);
    for (usize index = 0; index < pairs->count; ++index) {
        if (pairs->olds[index] == old) {
            return pairs->news[index];
        }
    }

    return old;
}

// PlacedActor인 actors를 next 클래스로 다시 만든다. made[i]는 actors[i]의 새 Actor다.
bool Reload(ChangedSide& side, Span<const ObjectHandle> actors, const ClassWithoutSubobject& next,
            Array<ObjectHandle>& made) noexcept {
    World& world = *side.world;
    Array<ActorRegenerationRecord> records(side.allocator);
    Array<Parts> parts(side.allocator);
    if (!records.TryReserve(actors.Size()) || !parts.TryReserve(actors.Size()) ||
        !made.TryReserve(actors.Size())) {
        return false;
    }

    for (const ObjectHandle actor : actors) {
        auto record = records.TryEmplaceBack(side.allocator);
        if (!record || !world.CaptureActorRegeneration(actor, *record.Value()) ||
            !parts.TryPushBack(PartsOf(world, actor))) {
            return false;
        }
    }

    if (!world.EndActorsForRegeneration(actors)) {
        return false;
    }

    auto revised = side.types.RegisterRevision(side.token, next.Schema(), next.Ops());
    if (!revised) {
        return false;
    }

    side.token = revised.Value();
    LivePairs pairs;
    for (usize index = 0; index < actors.Size(); ++index) {
        auto spawned = world.SpawnActorForRegeneration(records[index].type, records[index]);
        if (!spawned || !made.TryPushBack(spawned.Value())) {
            return false;
        }

        const Parts fresh = PartsOf(world, spawned.Value());
        pairs.Add(actors[index], spawned.Value());
        pairs.Add(parts[index].base, fresh.base);
        pairs.Add(parts[index].arm, fresh.arm);
        pairs.Add(parts[index].mount, fresh.mount);
    }

    for (usize index = 0; index < actors.Size(); ++index) {
        if (!world.RestoreActorRegeneration(made[index], records[index], &LiveRemap, &pairs)) {
            return false;
        }
    }

    if (!world.RemapRegeneratedHandles(&LiveRemap, &pairs)) {
        return false;
    }

    for (usize index = 0; index < actors.Size(); ++index) {
        if (!world.FinishSpawning(made[index])) {
            return false;
        }

        world.ReleaseRegenerationSlot(actors[index]);
    }

    return true;
}

// archetype을 추적 인스턴스로 놓는다(실패면 null).
const PrefabInstanceRecord* SpawnTracked(ChangedSide& side,
                                         const SharedPtr<const PrefabArchetype>& archetype,
                                         Guid instance,
                                         const PrefabOverrideSet* overrides = nullptr) noexcept {
    SpawnPrefabParams params;
    params.level = side.world->PersistentLevel();
    params.instanceGuid = instance;
    params.tracked = true;
    params.overrides = overrides;
    auto spawned = SpawnPrefabArchetype(*side.prefabs, archetype, params);
    return spawned ? side.prefabs->FindInstance(spawned.Value().instance) : nullptr;
}

ObjectHandle NodeOfRecord(const PrefabInstanceRecord& record, Span<const Guid> path,
                          const Guid& node) noexcept {
    auto found = record.archetype->FindNode(path, node);
    return found ? record.nodes[found.Value()] : ObjectHandle{};
}

bool HoldsValue(const PrefabInstanceRecord& record, uint32 entry) noexcept {
    const PrefabOverrideEntryRef wanted{PrefabOverrideEntryKind::Value, entry};
    for (const PrefabOverrideEntryRef& held : record.unapplied) {
        if (held == wanted) {
            return true;
        }
    }

    return false;
}

// 원래 PlacedActor로 시작한 쪽과 그 prefab이다.
struct LiveScene {
    explicit LiveScene(uint64 context) noexcept
        : author(context), original(author.allocator), side(1000 + context) {
        ready = author.Ready() && original.Begin<PlacedActor>() && side.Start(original);
        if (!ready) {
            return;
        }

        actor = AuthorPlaced(author);
        const ObjectHandle roots[] = {actor};
        UniquePtr<PrefabArchetypeInput> entries[] = {author.PlainInput(roots, AssetA)};
        auto made = side.Resolve(Span<UniquePtr<PrefabArchetypeInput>>(entries, 1));
        ready = made.IsOk();
        if (ready) {
            archetype = Move(made.Value());
        }
    }

    Guid Part(StringView name) noexcept {
        return PartNode(author, actor, name);
    }

    ExpandScene author;
    ClassWithoutSubobject original;
    ChangedSide side;
    ObjectHandle actor;
    SharedPtr<const PrefabArchetype> archetype;
    bool ready = false;
};

} // namespace

// 사라진 부분의 노드가 기록에서 빠지고 그 부분의 override만 고아로 남는다. 같은 원형을 쓰는 두
// 인스턴스는 정리한 원형도 함께 쓴다. 재생성이 없으면 다시 불러도 아무것도 하지 않는다.
TEST(PrefabVanishedLive_RecordDropsPart) {
    LiveScene scene(90);
    REQUIRE(scene.ready);
    ChangedSide& side = scene.side;
    const Parts authored = PartsOf(*scene.author.source, scene.actor);
    SetBuilder set(scene.author.allocator);
    AddMoved(scene.author, set, set.Archetype(scene.Part("arm")), authored.base,
             Vec3d(1.0, 2.0, 3.0));
    AddMoved(scene.author, set, set.Archetype(scene.Part("mount")), authored.base,
             Vec3d(4.0, 5.0, 6.0));
    set.Version(VersionOf<PlacedArm>());
    set.Version(VersionOf<PlacedMount>());
    set.Sort();
    const PrefabInstanceRecord* first = SpawnTracked(side, scene.archetype, LiveFirst, &set.set);
    const PrefabInstanceRecord* second = SpawnTracked(side, scene.archetype, LiveSecond);
    REQUIRE(first != nullptr && second != nullptr);
    REQUIRE(first->unapplied.IsEmpty());
    CHECK(side.prefabs->RefreshVanishedInstances() == 0);

    ClassWithoutSubobject next(side.allocator);
    REQUIRE(next.Begin<PlacedActor>() && next.Remove("arm"));
    next.DropDefaultsHook();
    const ObjectHandle actors[] = {first->actors[0], second->actors[0]};
    Array<ObjectHandle> made(side.allocator);
    REQUIRE(Reload(side, actors, next, made));
    // 적용하는 도중에는 표시만 한다.
    CHECK(first->archetype.Get() == scene.archetype.Get());
    REQUIRE(first->lostNodes.Size() == 1);
    REQUIRE(side.prefabs->RefreshVanishedInstances() == 2);

    CHECK(first->archetype.Get() != scene.archetype.Get());
    CHECK(first->archetype.Get() == second->archetype.Get());
    CHECK(first->archetype->ResolvedRevision() == scene.archetype->ResolvedRevision());
    CHECK(first->archetype->Asset() == scene.archetype->Asset());
    CHECK(first->archetype->NodeCount() == 3);
    for (const PrefabInstanceRecord* record : {first, second}) {
        REQUIRE(record->nodes.Size() == 3);
        CHECK(record->lostNodes.IsEmpty());
        const Parts parts = PartsOf(*side.world, record->actors[0]);
        CHECK(NodeOfRecord(*record, {}, scene.author.NodeOf(scene.actor)) == record->actors[0]);
        CHECK(NodeOfRecord(*record, {}, scene.Part("base")) == parts.base);
        CHECK(NodeOfRecord(*record, {}, scene.Part("mount")) == parts.mount);
        CHECK(NodeOfRecord(*record, {}, scene.Part("arm")).IsNull());
    }

    REQUIRE(first->unapplied.Size() == 1);
    CHECK(HoldsValue(*first, 0));
    CHECK(first->overrides.values.Size() == 2);
    CHECK(second->unapplied.IsEmpty());
    CHECK(side.prefabs->RefreshVanishedInstances() == 0);
}

// root가 사라지면 살아 있는 새 root가 자리를 이어받으므로 옛 root의 자리 override는 고아가 아니다.
TEST(PrefabVanishedLive_RootReplaced) {
    LiveScene scene(91);
    REQUIRE(scene.ready);
    ChangedSide& side = scene.side;
    const Parts authored = PartsOf(*scene.author.source, scene.actor);
    SetBuilder set(scene.author.allocator);
    AddMoved(scene.author, set, set.Archetype(scene.Part("base")), authored.base,
             Vec3d(70.0, 80.0, 90.0));
    set.Version(VersionOf<PlacedRoot>());
    set.Sort();
    const PrefabInstanceRecord* record = SpawnTracked(side, scene.archetype, LiveFirst, &set.set);
    REQUIRE(record != nullptr);
    const Transform before = WorldOf(*side.world, PartsOf(*side.world, record->actors[0]).base);

    ClassWithoutSubobject next(side.allocator);
    REQUIRE(next.Begin<PlacedActor>() && next.Remove("base") && next.MakeRoot("arm"));
    next.DropDefaultsHook();
    const ObjectHandle actors[] = {record->actors[0]};
    Array<ObjectHandle> made(side.allocator);
    REQUIRE(Reload(side, actors, next, made));
    REQUIRE(side.prefabs->RefreshVanishedInstances() == 1);
    const Span<const PrefabReplacedRoot> rows = record->archetype->ReplacedRoots();
    REQUIRE(rows.Size() == 1);
    CHECK(rows[0].from.node == scene.Part("base"));
    CHECK(rows[0].to.node == scene.Part("arm"));
    CHECK(record->unapplied.IsEmpty());
    CHECK(record->lostNodes.IsEmpty());
    const ObjectHandle arm = PartsOf(*side.world, record->actors[0]).arm;
    CHECK(NodeOfRecord(*record, {}, scene.Part("arm")) == arm);
    CHECK(IsNear(WorldOf(*side.world, arm).translation, before.translation));
}

// 사라졌던 root를 일반 부분으로 다시 선언하면 그 주소를 새 root로 옮기던 행이 없어진다.
TEST(PrefabVanishedLive_ReturnedRootKeepsItsAddress) {
    LiveScene scene(95);
    REQUIRE(scene.ready);
    ChangedSide& side = scene.side;
    const PrefabInstanceRecord* record = SpawnTracked(side, scene.archetype, LiveFirst);
    REQUIRE(record != nullptr);
    ClassWithoutSubobject first(side.allocator);
    REQUIRE(first.Begin<PlacedActor>() && first.Remove("base") && first.MakeRoot("arm"));
    first.DropDefaultsHook();
    const ObjectHandle before[] = {record->actors[0]};
    Array<ObjectHandle> made(side.allocator);
    REQUIRE(Reload(side, before, first, made));
    REQUIRE(side.prefabs->RefreshVanishedInstances() == 1);
    REQUIRE(record->archetype->ReplacedRoots().Size() == 1);

    // base가 돌아오고 mount가 사라진다.
    ClassWithoutSubobject second(side.allocator);
    REQUIRE(second.Begin<PlacedActor>() && second.Remove("mount"));
    second.DropDefaultsHook();
    const ObjectHandle after[] = {record->actors[0]};
    Array<ObjectHandle> remade(side.allocator);
    REQUIRE(Reload(side, after, second, remade));
    REQUIRE(side.prefabs->RefreshVanishedInstances() == 1);
    CHECK(record->archetype->ReplacedRoots().IsEmpty());
    CHECK(!NodeOfRecord(*record, {}, scene.Part("base")).IsNull());
    CHECK(NodeOfRecord(*record, {}, scene.Part("mount")).IsNull());
}

// 같은 reload에서 새로 생긴 선언 부분은 노드가 되고 살아 있는 객체를 가리킨다.
TEST(PrefabVanishedLive_NewPartJoins) {
    ExpandScene author(92);
    REQUIRE(author.Ready());
    const ObjectHandle actor = AuthorPlaced(author);
    const ObjectHandle roots[] = {actor};
    ClassWithoutSubobject first(author.allocator);
    REQUIRE(first.Begin<PlacedActor>() && first.Remove("mount"));
    first.DropDefaultsHook();
    ChangedSide side(1092);
    REQUIRE(side.Start(first));
    UniquePtr<PrefabArchetypeInput> entries[] = {author.PlainInput(roots, AssetA)};
    auto archetype = side.Resolve(Span<UniquePtr<PrefabArchetypeInput>>(entries, 1));
    REQUIRE(archetype);
    const PrefabInstanceRecord* record = SpawnTracked(side, archetype.Value(), LiveFirst);
    REQUIRE(record != nullptr);

    ClassWithoutSubobject next(side.allocator);
    REQUIRE(next.Begin<PlacedActor>() && next.Remove("arm"));
    next.DropDefaultsHook();
    const ObjectHandle actors[] = {record->actors[0]};
    Array<ObjectHandle> made(side.allocator);
    REQUIRE(Reload(side, actors, next, made));
    REQUIRE(side.prefabs->RefreshVanishedInstances() == 1);
    CHECK(record->archetype->NodeCount() == 3);
    CHECK(record->lostNodes.IsEmpty());
    const ObjectHandle mount = PartsOf(*side.world, record->actors[0]).mount;
    REQUIRE(!mount.IsNull());
    CHECK(NodeOfRecord(*record, {}, PartNode(author, actor, "mount")) == mount);
}

// 지운 사이에 클래스가 부분을 잃었으면 되살린 인스턴스의 원형도 정리된다. root를 잃은 경우에는 새
// root가 그 자리에 선다.
TEST(PrefabVanishedLive_RestoredInstanceRefreshes) {
    for (const bool root : {false, true}) {
        LiveScene scene(root ? 97 : 96);
        REQUIRE(scene.ready);
        ChangedSide& side = scene.side;
        const PrefabInstanceRecord* record = SpawnTracked(side, scene.archetype, LiveFirst);
        REQUIRE(record != nullptr);
        const ObjectHandle actor = record->actors[0];
        const Vec3d before = WorldOf(*side.world, PartsOf(*side.world, actor).base).translation;
        prefab_removed_test::RemovedScene removed(side.allocator, *side.world, *side.prefabs,
                                                  side.types);
        REQUIRE(removed.Remove(side.prefabs->FindInstanceByGuid(LiveFirst)));

        ClassWithoutSubobject next(side.allocator);
        REQUIRE(next.Begin<PlacedActor>());
        REQUIRE(root ? next.Remove("base") && next.MakeRoot("arm") : next.Remove("arm"));
        next.DropDefaultsHook();
        Array<ObjectHandle> none(side.allocator);
        REQUIRE(Reload(side, {}, next, none));
        CHECK(side.prefabs->RefreshVanishedInstances() == 0);

        Array<RootRef<Object>> held(side.allocator);
        REQUIRE(removed.Revive(held));
        auto restored = side.prefabs->RestoreInstance(removed.state, held.View());
        REQUIRE(restored);
        record = side.prefabs->FindInstance(restored.Value());
        REQUIRE(record != nullptr);
        CHECK(record->actors[0] == actor);
        CHECK(record->archetype->NodeCount() == 3);
        CHECK(record->nodes.Size() == 3);
        CHECK(record->lostNodes.IsEmpty());
        const Parts parts = PartsOf(*side.world, actor);
        const ObjectHandle place = root ? parts.arm : parts.base;
        CHECK(IsNear(WorldOf(*side.world, place).translation, before));
    }
}

// 추가 중첩을 가진 인스턴스는 층 재료도 함께 정리한다.
TEST(PrefabVanishedLive_LayeredInstance) {
    LiveScene scene(93);
    REQUIRE(scene.ready);
    ChangedSide& side = scene.side;
    const ObjectHandle inner = AuthorPlaced(scene.author);
    const ObjectHandle innerRoots[] = {inner};
    UniquePtr<PrefabArchetypeInput> entries[] = {scene.author.PlainInput(innerRoots, InnerAsset)};
    auto nested = side.Resolve(Span<UniquePtr<PrefabArchetypeInput>>(entries, 1));
    REQUIRE(nested);
    SetBuilder set(side.allocator);
    REQUIRE(set.AddNested(AddedNestedOuter, InnerAsset) != 0);
    const SharedPtr<const PrefabArchetype> layers[] = {nested.Value()};
    AssetDiagnostic failure;
    auto layered = MakePrefabLayeredArchetype(side.allocator, side.types, &side.names,
                                              scene.archetype, set.set, layers, nullptr, &failure);
    REQUIRE(layered);
    const PrefabInstanceRecord* record = SpawnTracked(side, layered.Value(), LiveFirst, &set.set);
    REQUIRE(record != nullptr);
    REQUIRE(record->actors.Size() == 2);

    ClassWithoutSubobject next(side.allocator);
    REQUIRE(next.Begin<PlacedActor>() && next.Remove("arm"));
    next.DropDefaultsHook();
    const ObjectHandle actors[] = {record->actors[0], record->actors[1]};
    Array<ObjectHandle> made(side.allocator);
    REQUIRE(Reload(side, actors, next, made));
    REQUIRE(side.prefabs->RefreshVanishedInstances() == 1);
    const PrefabArchetype& fresh = *record->archetype;
    CHECK(fresh.NodeCount() == layered.Value()->NodeCount() - 2);
    REQUIRE(fresh.LayeredBase().Get() != nullptr);
    CHECK(fresh.LayeredBase()->NodeCount() == 3);
    REQUIRE(fresh.LayeredNested().Size() == 1);
    CHECK(fresh.LayeredNested()[0].node == AddedNestedOuter);
    REQUIRE(fresh.LayeredNested()[0].archetype.Get() != nullptr);
    CHECK(fresh.LayeredNested()[0].archetype->NodeCount() == 3);
    CHECK(record->lostNodes.IsEmpty());
    const Guid path[] = {AddedNestedOuter};
    const ObjectHandle innerActor =
        NodeOfRecord(*record, Span<const Guid>(path, 1), scene.author.NodeOf(inner));
    REQUIRE(!innerActor.IsNull());
    CHECK(
        NodeOfRecord(*record, Span<const Guid>(path, 1), PartNode(scene.author, inner, "mount")) ==
        PartsOf(*side.world, innerActor).mount);
}

// 정리하는 동안 어느 할당이 실패해도 기록은 통째로 옛것이거나 새것이다.
TEST(PrefabVanishedLive_FailureKeepsRecord) {
    bool finished = false;
    for (usize attempt = 1; !finished; ++attempt) {
        REQUIRE(attempt < 5000);
        ExpandScene author(94);
        REQUIRE(author.Ready());
        ClassWithoutSubobject original(author.allocator);
        REQUIRE(original.Begin<PlacedActor>());
        test::NFailAllocator failing{author.allocator};
        ChangedSide side(1094);
        REQUIRE(side.Start(original));
        // 실패하는 allocator를 쓰는 PrefabWorld로 바꾼다.
        side.prefabs.Reset();
        PrefabWorldDesc desc;
        desc.world = side.world.Get();
        desc.cache = &side.cache;
        desc.configuration = ClassDefaultsConfiguration::Editor;
        auto prefabs = PrefabWorld::Create(failing, desc);
        REQUIRE(prefabs);
        side.prefabs = Move(prefabs.Value());
        const ObjectHandle roots[] = {AuthorPlaced(author)};
        UniquePtr<PrefabArchetypeInput> entries[] = {author.PlainInput(roots, AssetA)};
        auto archetype = side.Resolve(Span<UniquePtr<PrefabArchetypeInput>>(entries, 1));
        REQUIRE(archetype);
        const PrefabInstanceRecord* record = SpawnTracked(side, archetype.Value(), LiveFirst);
        REQUIRE(record != nullptr);
        ClassWithoutSubobject next(side.allocator);
        REQUIRE(next.Begin<PlacedActor>() && next.Remove("arm"));
        next.DropDefaultsHook();
        const ObjectHandle actors[] = {record->actors[0]};
        Array<ObjectHandle> made(side.allocator);
        REQUIRE(Reload(side, actors, next, made));
        failing.FailFromAttempt(attempt);
        finished = side.prefabs->RefreshVanishedInstances() == 1;
        failing.DisableFailure();
        CHECK(record->nodes.Size() == record->archetype->NodeCount());
        CHECK(record->lostNodes.Size() == (finished ? 0u : 1u));
        if (!finished) {
            CHECK(record->archetype.Get() == archetype.Value().Get());
        }
    }
}

} // namespace prefab_vanished_live_tests_file
