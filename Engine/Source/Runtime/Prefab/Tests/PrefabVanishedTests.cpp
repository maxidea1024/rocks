#include "PrefabExpandTestScene.h"

#include <Base/InitializerList.h>
#include <Prefab/PrefabVanished.h>
#include <ReflectionTestFixtures/ClassWithoutSubobject.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>

// 클래스에서 선언이 사라진 부분을 가진 prefab의 해석 시험이다(Docs/Design/Prefab/
// 39-VanishedSubobjects.ko.md 16.46.6절). 원래 클래스로 본문을 만들고, 선언을 뺀 클래스를 등록한
// 다른 World에서 해석하고 spawn한다.
using namespace rocks;
using namespace rocks::prefab_expand_test_support;
using reflection_fixture::ClassWithoutSubobject;
using world_fixture::PlacedActor;
using world_fixture::PlacedArm;
using world_fixture::PlacedMount;
using world_fixture::PlacedRoot;
namespace prefab_vanished_tests_file {

namespace {

constexpr double PlaceError = 1.0e-6;
constexpr Guid SeatNode{0x5345415400000000ull, 1};
constexpr Guid OldNode{0x4f4c444e00000000ull, 1};

bool IsNear(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).Length() <= PlaceError * math::Max(1.0, right.Length());
}

Transform Place(double x, double y, double z, double degrees, double scale) noexcept {
    return Transform(
        Quatd::TryFromAxisAngle(Vec3d::UnitZ(), math::DegreesToRadians(degrees)).Value(),
        Vec3d(x, y, z), Vec3d(scale, scale, scale));
}

Transform WorldOf(World& world, ObjectHandle component) noexcept {
    Transform out;
    const auto read = world.With<SceneComponent>(component, [&out](SceneComponent& scene) noexcept {
        auto placed = scene.TryWorldTransform();
        CHECK(placed);
        if (placed) {
            out = placed.Value();
        }
    });
    CHECK(read);
    return out;
}

bool IsSamePlace(const Transform& left, const Transform& right) noexcept {
    return IsNear(left.translation, right.translation) && IsNear(left.scale, right.scale) &&
           IsNear(left.rotation.RotateVector(Vec3d::UnitX()),
                  right.rotation.RotateVector(Vec3d::UnitX()));
}

ObjectHandle ParentOf(World& world, ObjectHandle component) noexcept {
    auto parent = world.With<SceneComponent>(
        component, [](SceneComponent& scene) noexcept { return scene.Parent(); });
    return parent ? parent.Value() : ObjectHandle{};
}

struct Parts {
    ObjectHandle base;
    ObjectHandle arm;
    ObjectHandle mount;
};

Parts PartsOf(World& world, ObjectHandle actor) noexcept {
    Parts parts;
    const auto read = world.With<PlacedActor>(actor, [&parts](PlacedActor& value) noexcept {
        parts = Parts{value.base.Handle(), value.arm.Handle(), value.mount.Handle()};
    });
    CHECK(read);
    return parts;
}

// 선언을 뺀 클래스를 등록하고 prefab을 해석·spawn하는 쪽이다. 저장하는 쪽은 ExpandScene의 source다.
struct ChangedSide {
    explicit ChangedSide(uint64 context) noexcept
        : types(allocator), modules(types, allocator), names(allocator), cache(allocator),
          context(context) {
    }

    ~ChangedSide() {
        prefabs.Reset();
        if (world.Get() != nullptr && ready) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        cache.Clear();
        CHECK(modules.Unregister().IsOk());
        CHECK(names.Shutdown().IsOk());
    }

    template <class T>
    bool Add() noexcept {
        return modules.RegisterIfAbsent(GeneratedType<T>::Schema(), GeneratedType<T>::Ops()).IsOk();
    }

    // mount가 거짓이면 PlacedMount 타입을 등록하지 않는다(그 부분과 함께 지운 클래스).
    bool Start(const ClassWithoutSubobject& changed, bool mount = true) noexcept {
        if (!names.Initialize() || !RegisterWorldTypes(modules) || !RegisterPrefabTypes(modules) ||
            !Add<PlacedRoot>() || !Add<PlacedArm>() || (mount && !Add<PlacedMount>()) ||
            !Add<NeedyComponent>() || !Add<NeedyActor>() ||
            !modules.RegisterIfAbsent(changed.Schema(), changed.Ops())) {
            return false;
        }

        WorldDesc desc;
        desc.name = "PrefabVanished";
        desc.context = {ExpandContextKind, context};
        desc.objects.names = &names;
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!made) {
            return false;
        }

        world = Move(made.Value());
        ready = world->Initialize().IsOk();
        PrefabWorldDesc prefabDesc;
        prefabDesc.world = world.Get();
        prefabDesc.cache = &cache;
        prefabDesc.configuration = ClassDefaultsConfiguration::Editor;
        auto prefab = ready ? PrefabWorld::Create(allocator, prefabDesc)
                            : Result<UniquePtr<PrefabWorld>>::Failure(ErrorCode::InvalidArgument);
        if (!prefab) {
            return false;
        }

        prefabs = Move(prefab.Value());
        return true;
    }

    // entries를 지금 클래스로 해석한다(키도 지금 등록으로 다시 센다). 첫 항목이 뿌리다.
    Result<SharedPtr<const PrefabArchetype>>
    Resolve(Span<UniquePtr<PrefabArchetypeInput>> entries) noexcept {
        PrefabResolveInput input(allocator);
        input.root = entries[0]->asset;
        input.names = &names;
        for (UniquePtr<PrefabArchetypeInput>& source : entries) {
            auto key = ComputePrefabResolvedRevision(
                allocator, types, ClassDefaultsConfiguration::Editor,
                PrefabResolveKeyInput{source->contentRevision, source->objectCount,
                                      source->bodyTypes.View(), source->bodySubobjects.View()});
            if (!key) {
                return Result<SharedPtr<const PrefabArchetype>>::Failure(key.Error());
            }

            PrefabResolveEntry entry;
            entry.asset = source->asset;
            source->resolvedRevision = key.Value();
            entry.key = key.Value();
            entry.input = Move(source);
            CHECK(input.entries.TryPushBack(Move(entry)));
        }

        PrefabResolveOutput out(allocator);
        failure = AssetDiagnostic{};
        if (auto done = ResolvePrefabResolveInput(
                allocator, types, ClassDefaultsConfiguration::Editor, Move(input), out, &failure);
            !done) {
            return Result<SharedPtr<const PrefabArchetype>>::Failure(done.Error());
        }

        return Result<SharedPtr<const PrefabArchetype>>::Success(Move(out.root));
    }

    bool Spawn(const SharedPtr<const PrefabArchetype>& archetype, Array<ObjectHandle>& nodes,
               const PrefabOverrideSet* overrides = nullptr) noexcept {
        SpawnPrefabParams params;
        params.level = world->PersistentLevel();
        params.overrides = overrides;
        return nodes.TryResize(archetype->NodeCount()) &&
               SpawnPrefabArchetype(*prefabs, archetype, params, nodes.View(), nullptr, nullptr)
                   .IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    PrefabArchetypeCache cache;
    uint64 context = 0;
    bool ready = false;
    UniquePtr<World> world;
    UniquePtr<PrefabWorld> prefabs;
    AssetDiagnostic failure;
};

// 부분 셋을 저마다 다른 자리에 둔 PlacedActor를 원래 클래스로 만든다.
ObjectHandle AuthorPlaced(ExpandScene& scene) noexcept {
    const ObjectHandle actor = scene.Author<PlacedActor>();
    const Parts parts = PartsOf(*scene.source, actor);
    const auto put = [&](ObjectHandle component, const Transform& relative) noexcept {
        auto placed =
            scene.source->With<SceneComponent>(component, [&](SceneComponent& value) noexcept {
                return value.SetRelativeTransform(relative).IsOk();
            });
        CHECK(placed && placed.Value());
    };
    put(parts.base, Place(300.0, -40.0, 20.0, 30.0, 2.0));
    put(parts.arm, Place(15.0, 25.0, 35.0, 90.0, 0.5));
    put(parts.mount, Place(-60.0, 5.0, 7.0, -45.0, 3.0));
    return actor;
}

Guid PartNode(ExpandScene& scene, ObjectHandle actor, StringView name) noexcept {
    return PrefabSubobjectNodeGuid(scene.NodeOf(actor), FieldOf<PlacedActor>(name));
}

// 더한 Component 하나의 NodeGuid를 답한다.
Result<Guid> AnswerSeat(ObjectHandle, void*) noexcept {
    return Result<Guid>::Success(SeatNode);
}

// path의 node가 archetype에 있으면 spawn한 handle이다.
ObjectHandle NodeIn(const PrefabArchetype& archetype, const Array<ObjectHandle>& nodes,
                    Span<const Guid> path, const Guid& node) noexcept {
    auto found = archetype.FindNode(path, node);
    return found ? nodes[found.Value()] : ObjectHandle{};
}

Span<const Guid> RootPlacePath() noexcept {
    static const Guid path[] = {FieldOf<SceneComponent>("relativeTransform"),
                                FieldOf<Transform>("translation")};
    return Span<const Guid>(path, 2);
}

// donor(SceneComponent)의 상대 위치를 address의 값 항목으로 둔다.
void AddPlace(ExpandScene& scene, SetBuilder& set, uint32 address, ObjectHandle donor) noexcept {
    auto record = scene.Record(donor);
    REQUIRE(record);
    set.ValueAt(record.Value().View(), address, RootPlacePath());
}

// component의 상대 위치를 바꾼 뒤 그 값을 address의 항목으로 둔다.
void AddMoved(ExpandScene& scene, SetBuilder& set, uint32 address, ObjectHandle component,
              const Vec3d& translation) noexcept {
    auto moved = scene.source->With<SceneComponent>(component, [&](SceneComponent& value) noexcept {
        Transform relative = value.RelativeTransform();
        relative.translation = translation;
        return value.SetRelativeTransform(relative).IsOk();
    });
    REQUIRE(moved && moved.Value());
    AddPlace(scene, set, address, component);
}

} // namespace

// 사라진 부분은 원형에 없고, 거기 붙어 있던 더한 Component는 월드 자리를 지키며 root에 붙는다.
TEST(PrefabVanished_ArchetypeDropsPart) {
    ExpandScene scene(80);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = AuthorPlaced(scene);
    const Parts before = PartsOf(*scene.source, actor);
    auto seat = scene.source->AddComponent<PlacedArm>(actor);
    REQUIRE(seat);
    auto attached =
        scene.source->With<SceneComponent>(seat.Value(), [&](SceneComponent& value) noexcept {
            return value.AttachTo(before.arm, AttachmentRules::KeepRelativeTransform()).IsOk() &&
                   value.SetRelativeTransform(Place(1.0, 2.0, 3.0, 15.0, 1.5)).IsOk();
        });
    REQUIRE(attached && attached.Value());
    const ObjectHandle roots[] = {actor};
    PrefabNodeGuids guids;
    guids.nodeGuid = &AnswerSeat;
    UniquePtr<PrefabArchetypeInput> entries[] = {scene.PlainInput(roots, AssetA, guids)};
    REQUIRE(entries[0].Get() != nullptr);
    REQUIRE(entries[0]->objectCount == 5);

    ClassWithoutSubobject changed(scene.allocator);
    REQUIRE(changed.Begin<PlacedActor>() && changed.Remove("arm"));
    changed.DropDefaultsHook();
    ChangedSide side(1000);
    REQUIRE(side.Start(changed));
    auto archetype = side.Resolve(Span<UniquePtr<PrefabArchetypeInput>>(entries, 1));
    REQUIRE(archetype);
    CHECK(archetype.Value()->NodeCount() == 4);
    CHECK(!archetype.Value()->FindNode(PartNode(scene, actor, "arm")));
    CHECK(!archetype.Value()->EmptiedRequired());
    CHECK(archetype.Value()->ReplacedRoots().IsEmpty());
    for (const PrefabArchetypeGraph& graph : archetype.Value()->Graphs()) {
        CHECK(graph.judged.vanished.IsEmpty());
    }

    Array<ObjectHandle> nodes(side.allocator);
    REQUIRE(side.Spawn(archetype.Value(), nodes));
    const ObjectHandle base = NodeIn(*archetype.Value(), nodes, {}, PartNode(scene, actor, "base"));
    const ObjectHandle mount =
        NodeIn(*archetype.Value(), nodes, {}, PartNode(scene, actor, "mount"));
    const ObjectHandle newSeat = NodeIn(*archetype.Value(), nodes, {}, SeatNode);
    REQUIRE(!base.IsNull() && !mount.IsNull() && !newSeat.IsNull());
    CHECK(ParentOf(*side.world, newSeat) == base);
    CHECK(IsSamePlace(WorldOf(*side.world, base), WorldOf(*scene.source, before.base)));
    CHECK(IsSamePlace(WorldOf(*side.world, mount), WorldOf(*scene.source, before.mount)));
    CHECK(IsSamePlace(WorldOf(*side.world, newSeat), WorldOf(*scene.source, seat.Value())));
}

// root가 사라지면 새 root가 그 자리를 이어받고, 옛 root의 자리를 고친 배치의 항목은 새 root로 간다.
// 중첩이면 그 경로의 주소로 옮긴다.
TEST(PrefabVanished_RootOverrideMovesToNewRoot) {
    for (const bool nested : {false, true}) {
        ExpandScene scene(nested ? 82 : 81);
        REQUIRE(scene.Ready());
        const ObjectHandle actor = AuthorPlaced(scene);
        const Parts before = PartsOf(*scene.source, actor);
        const Transform oldRoot = WorldOf(*scene.source, before.base);
        const Guid base = PartNode(scene, actor, "base");
        const Guid arm = PartNode(scene, actor, "arm");
        const ObjectHandle roots[] = {actor};
        auto inner = scene.PlainInput(roots, InnerAsset);
        const Vec3d wanted(7.0, 8.0, 9.0);
        SetBuilder set(scene.allocator);
        AddMoved(scene, set, set.Archetype(base), before.base, wanted);
        set.Version(VersionOf<PlacedRoot>());
        set.Sort();

        ClassWithoutSubobject changed(scene.allocator);
        REQUIRE(changed.Begin<PlacedActor>() && changed.Remove("base") && changed.MakeRoot("arm"));
        changed.DropDefaultsHook();
        ChangedSide side(1001);
        REQUIRE(side.Start(changed));
        const Guid path[] = {NestedFirst};
        const Span<const Guid> at = nested ? Span<const Guid>(path, 1) : Span<const Guid>();
        Array<ObjectHandle> nodes(side.allocator);
        if (nested) {
            auto outer = scene.Composite(OuterAsset, 1);
            PrefabPlacement placement = scene.Nested(NestedFirst, InnerAsset);
            placement.overrides = Move(set.set);
            REQUIRE(outer->nested.TryPushBack(Move(placement)));
            UniquePtr<PrefabArchetypeInput> entries[] = {Move(outer), Move(inner)};
            auto archetype = side.Resolve(Span<UniquePtr<PrefabArchetypeInput>>(entries, 2));
            REQUIRE(archetype);
            REQUIRE(archetype.Value()->ReplacedRoots().Size() == 1);
            const PrefabReplacedRoot& row = archetype.Value()->ReplacedRoots()[0];
            REQUIRE(row.from.instancePath.Size() == 1 && row.to.instancePath.Size() == 1);
            CHECK(row.from.instancePath[0] == NestedFirst && row.to.instancePath[0] == NestedFirst);
            CHECK(row.from.node == base && row.to.node == arm);
            CHECK(archetype.Value()->ResolveIssues().IsEmpty());
            REQUIRE(side.Spawn(archetype.Value(), nodes));
            CHECK(
                IsNear(WorldOf(*side.world, NodeIn(*archetype.Value(), nodes, at, arm)).translation,
                       wanted));
            continue;
        }

        UniquePtr<PrefabArchetypeInput> entries[] = {Move(inner)};
        auto archetype = side.Resolve(Span<UniquePtr<PrefabArchetypeInput>>(entries, 1));
        REQUIRE(archetype);
        REQUIRE(archetype.Value()->ReplacedRoots().Size() == 1);
        CHECK(archetype.Value()->ReplacedRoots()[0].from.node == base);
        CHECK(archetype.Value()->ReplacedRoots()[0].to.node == arm);
        REQUIRE(side.Spawn(archetype.Value(), nodes));
        CHECK(
            IsSamePlace(WorldOf(*side.world, NodeIn(*archetype.Value(), nodes, at, arm)), oldRoot));
        REQUIRE(side.Spawn(archetype.Value(), nodes, &set.set));
        CHECK(IsNear(WorldOf(*side.world, NodeIn(*archetype.Value(), nodes, at, arm)).translation,
                     wanted));
    }
}

// 옮기기의 세 경우다: 옛 root에 남을 것이 없으면 주소만 바뀌고, 남을 것이 있으면 새 주소가 끼어
// 추가 노드의 번호가 밀리며, 새 root에 같은 항목이 있으면 그것이 이긴다.
TEST(PrefabVanished_MoveKeepsTheRest) {
    ExpandScene scene(83);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = AuthorPlaced(scene);
    const Parts before = PartsOf(*scene.source, actor);
    const Guid base = PartNode(scene, actor, "base");
    const Guid arm = PartNode(scene, actor, "arm");
    const ObjectHandle roots[] = {actor};
    UniquePtr<PrefabArchetypeInput> entries[] = {scene.PlainInput(roots, AssetA)};
    ClassWithoutSubobject changed(scene.allocator);
    REQUIRE(changed.Begin<PlacedActor>() && changed.Remove("base") && changed.MakeRoot("arm"));
    changed.DropDefaultsHook();
    ChangedSide side(1002);
    REQUIRE(side.Start(changed));
    auto archetype = side.Resolve(Span<UniquePtr<PrefabArchetypeInput>>(entries, 1));
    REQUIRE(archetype);
    const auto migrate = [&](const PrefabOverrideSet& set, PrefabOverrideSet& out) noexcept {
        auto done = MigratePrefabOverrideSet(side.allocator, *archetype.Value(), side.types, set,
                                             false, out);
        return done && done.Value();
    };
    // 옛 root의 자리 밖 항목이다(사라진 부분의 값 — 고아로 남아야 한다).
    const auto addOther = [&](SetBuilder& set, uint32 address) noexcept {
        PrefabValueOverride other(scene.allocator);
        other.address = address;
        other.wireType = static_cast<uint32>(WireType::F64);
        const uint8 payload[8] = {};
        REQUIRE(other.path.TryPushBack(OldNode));
        REQUIRE(other.payload.TryAppend(Span<const uint8>(payload, 8)));
        REQUIRE(set.set.values.TryPushBack(Move(other)));
    };

    SetBuilder only(scene.allocator);
    AddPlace(scene, only, only.Archetype(base), before.base);
    only.Version(VersionOf<PlacedRoot>());
    only.Sort();
    PrefabOverrideSet replaced(side.allocator);
    REQUIRE(migrate(only.set, replaced));
    REQUIRE(replaced.addresses.Size() == 1 && replaced.values.Size() == 1);
    CHECK(replaced.addresses[0].node == arm);

    SetBuilder mixed(scene.allocator);
    const uint32 old = mixed.Archetype(base);
    const uint32 owner = mixed.Archetype(scene.NodeOf(actor));
    AddPlace(scene, mixed, old, before.base);
    addOther(mixed, old);
    auto seatRecord = scene.Record(before.base);
    REQUIRE(seatRecord);
    const uint32 added = mixed.Add(PrefabAddedNodeKind::Object, owner,
                                   GeneratedType<PlacedArm>::Id(), scene.Intern("Extra"),
                                   AddedComponent, GeneratedType<PlacedArm>::Schema().version);
    REQUIRE(added == 3);
    mixed.Version(VersionOf<PlacedRoot>());
    mixed.Sort();
    PrefabOverrideSet inserted(side.allocator);
    REQUIRE(migrate(mixed.set, inserted));
    REQUIRE(inserted.archetypeNodes == 3 && inserted.addresses.Size() == 4);
    CHECK(inserted.addresses[0].node == base);
    CHECK(inserted.addresses[2].node == arm);
    CHECK(inserted.addresses[3].node == AddedComponent);
    REQUIRE(inserted.added.Size() == 1);
    CHECK(inserted.added[0].parent == owner);
    REQUIRE(inserted.values.Size() == 2);
    CHECK(inserted.values[0].address == 1);
    CHECK(inserted.values[0].path[0] == OldNode);
    CHECK(inserted.values[1].address == 3);

    SetBuilder both(scene.allocator);
    const uint32 from = both.Archetype(base);
    const uint32 to = both.Archetype(arm);
    AddPlace(scene, both, from, before.base);
    const Vec3d kept(1.0, 2.0, 3.0);
    AddMoved(scene, both, to, before.base, kept);
    both.Version(VersionOf<PlacedRoot>());
    both.Version(VersionOf<PlacedArm>());
    both.Sort();
    PrefabOverrideSet won(side.allocator);
    REQUIRE(migrate(both.set, won));
    REQUIRE(won.values.Size() == 1);
    CHECK(won.values[0].address == to);
    Array<ObjectHandle> nodes(side.allocator);
    REQUIRE(side.Spawn(archetype.Value(), nodes, &both.set));
    CHECK(
        IsNear(WorldOf(*side.world, NodeIn(*archetype.Value(), nodes, {}, arm)).translation, kept));
}

// 노드가 빠지면 뒤쪽 노드의 번호가 당겨진다. 본문에서 중첩을 가리키는 행은 그 번호를 따라가고,
// 가리키던 쪽이 사라진 행은 버린다. 대상이 사라진 별칭도 버린다.
TEST(PrefabVanished_RowsAndAliasesFollow) {
    ExpandScene scene(84);
    REQUIRE(scene.Ready());
    const ObjectHandle first = AuthorPlaced(scene);
    const ObjectHandle second = AuthorPlaced(scene);
    const ObjectHandle target = scene.Author<Actor>();
    const ObjectHandle bodyRoots[] = {first, second};
    const ObjectHandle innerRoots[] = {target};
    auto outer = scene.PlainInput(bodyRoots, OuterAsset);
    REQUIRE(outer.Get() != nullptr);
    REQUIRE(outer->nested.TryPushBack(scene.Nested(NestedFirst, InnerAsset)));
    const Guid goneNode = PartNode(scene, first, "arm");
    const auto addRow = [&](uint32 referrer) noexcept {
        PrefabCrossReference row(scene.allocator);
        row.referrer = referrer;
        row.target.node = scene.NodeOf(target);
        LevelExpandedReferenceStep step;
        step.field = FieldOf<PlacedActor>("door");
        REQUIRE(row.target.instancePath.TryPushBack(NestedFirst));
        REQUIRE(row.path.TryPushBack(step));
        REQUIRE(outer->crossReferences.TryPushBack(Move(row)));
    };
    for (uint32 node = 0; node < outer->nodeInfo.Size(); ++node) {
        const Guid guid = outer->nodeInfo[node].node;
        if (guid == scene.NodeOf(first) || guid == scene.NodeOf(second) || guid == goneNode) {
            addRow(node);
        }
    }

    REQUIRE(outer->crossReferences.Size() == 3);
    for (const Guid& alive : {goneNode, PartNode(scene, first, "mount")}) {
        PrefabNodeAlias alias(scene.allocator);
        REQUIRE(alias.from.instancePath.TryPushBack(NestedSecond));
        alias.from.node = alive;
        alias.to = alive;
        REQUIRE(outer->aliases.TryPushBack(Move(alias)));
    }

    ClassWithoutSubobject changed(scene.allocator);
    REQUIRE(changed.Begin<PlacedActor>() && changed.Remove("arm"));
    changed.DropDefaultsHook();
    ChangedSide side(1003);
    REQUIRE(side.Start(changed));
    // 정리는 두 번째부터 아무것도 하지 않는다.
    AssetDiagnostic failure;
    for (const usize pass : {usize{0}, usize{1}}) {
        REQUIRE(RefreshVanishedPrefabInput(side.allocator, side.types,
                                           ClassDefaultsConfiguration::Editor, &side.names, *outer,
                                           &failure));
        CHECK(outer->objectCount == 6);
        CHECK(outer->crossReferences.Size() == 2);
        CHECK(outer->aliases.Size() == 1);
        CHECK(pass < 2);
    }

    UniquePtr<PrefabArchetypeInput> entries[] = {Move(outer),
                                                 scene.PlainInput(innerRoots, InnerAsset)};
    auto archetype = side.Resolve(Span<UniquePtr<PrefabArchetypeInput>>(entries, 2));
    REQUIRE(archetype);
    CHECK(archetype.Value()->ResolveIssues().IsEmpty());
    Array<ObjectHandle> nodes(side.allocator);
    REQUIRE(side.Spawn(archetype.Value(), nodes));
    const Guid path[] = {NestedFirst};
    const ObjectHandle door =
        NodeIn(*archetype.Value(), nodes, Span<const Guid>(path, 1), scene.NodeOf(target));
    REQUIRE(!door.IsNull());
    for (const ObjectHandle source : {first, second}) {
        const ObjectHandle spawned = NodeIn(*archetype.Value(), nodes, {}, scene.NodeOf(source));
        auto same = side.world->With<PlacedActor>(
            spawned, [&](PlacedActor& value) noexcept { return value.door.Handle() == door; });
        CHECK(same && same.Value());
    }
}

// 필수 필드가 사라진 부분을 가리켰으면 해석하고 놓을 수 있다. 중첩으로 펼쳐도 같다.
TEST(PrefabVanished_EmptiedRequiredStillPlaces) {
    ExpandScene scene(85);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = AuthorPlaced(scene);
    const ObjectHandle needy = scene.Author<NeedyActor>();
    const Parts before = PartsOf(*scene.source, actor);
    auto component = scene.source->With<NeedyActor>(
        needy, [](NeedyActor& value) noexcept { return value.needy.Handle(); });
    REQUIRE(component);
    REQUIRE(
        scene.source->With<NeedyComponent>(component.Value(), [&](NeedyComponent& value) noexcept {
            CHECK(scene.source->Objects().SetReference(scene.source->Access(), component.Value(),
                                                       value.needed, before.arm));
        }));
    const ObjectHandle roots[] = {actor, needy};
    auto outer = scene.Composite(OuterAsset, 2);
    REQUIRE(outer->nested.TryPushBack(scene.Nested(NestedFirst, InnerAsset)));
    UniquePtr<PrefabArchetypeInput> entries[] = {Move(outer), scene.PlainInput(roots, InnerAsset)};

    ClassWithoutSubobject changed(scene.allocator);
    REQUIRE(changed.Begin<PlacedActor>() && changed.Remove("arm"));
    changed.DropDefaultsHook();
    ChangedSide side(1004);
    REQUIRE(side.Start(changed));
    auto archetype = side.Resolve(Span<UniquePtr<PrefabArchetypeInput>>(entries, 2));
    REQUIRE(archetype);
    CHECK(archetype.Value()->EmptiedRequired());
    Array<ObjectHandle> nodes(side.allocator);
    REQUIRE(side.Spawn(archetype.Value(), nodes));
}

// 사라진 부분의 타입이 등록되지 않아도 연다. 살아 있는 노드가 그 타입을 쓰면 NotFound다. 이름
// pool이 없으면 계약 위반으로 끝난다.
TEST(PrefabVanished_UnregisteredType) {
    for (const bool used : {false, true}) {
        ExpandScene scene(used ? 87 : 86);
        REQUIRE(scene.Ready());
        const ObjectHandle actor = AuthorPlaced(scene);
        PrefabNodeGuids guids;
        guids.nodeGuid = &AnswerSeat;
        if (used) {
            REQUIRE(scene.source->AddComponent<PlacedMount>(actor));
        }

        const ObjectHandle roots[] = {actor};
        UniquePtr<PrefabArchetypeInput> entries[] = {scene.PlainInput(roots, AssetA, guids)};
        ClassWithoutSubobject changed(scene.allocator);
        REQUIRE(changed.Begin<PlacedActor>() && changed.Remove("mount"));
        changed.DropDefaultsHook();
        ChangedSide side(1005);
        REQUIRE(side.Start(changed, false));
        auto refused = RefreshVanishedPrefabInput(side.allocator, side.types,
                                                  ClassDefaultsConfiguration::Editor, nullptr,
                                                  *entries[0], nullptr);
        CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
        auto archetype = side.Resolve(Span<UniquePtr<PrefabArchetypeInput>>(entries, 1));
        if (used) {
            CHECK(!archetype && archetype.Error() == ErrorCode::NotFound);
        } else {
            REQUIRE(archetype);
            CHECK(archetype.Value()->NodeCount() == 3);
        }
    }
}

} // namespace prefab_vanished_tests_file
