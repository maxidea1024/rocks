#include <Prefab/PrefabResolve.h>
#include <PrefabEditor/PrefabOverrideRevert.h>
#include <TestSupport/Test.h>
#include "PrefabOverrideTestScene.h"

// 중첩 노드의 수집·되돌리기 시험이다(Docs/Design/Prefab/12-Pf6NestingVariant.ko.md 15.27절 PF6d1):
// 펼친 원형의 SoftEntityId 값은 주소 Entity frame이라 수집 되돌림 표·지운 Actor 집합·되돌리기
// 색인이 NodeEntity로 맞고, 수집 주소는 중첩 경로를 지닌다(같은 잎을 두 번 중첩해도 갈린다).
namespace rocks::prefab_override_test::nesting_collect_file {

namespace {

// 시험 prefab 에셋이다(Inner를 Outer가 두 번 중첩한다).
constexpr AssetId NestingInnerAsset{Guid{0x4e434f49, 1}};
constexpr AssetId NestingOuterAsset{Guid{0x4e434f4f, 2}};
// 중첩 인스턴스 Guid다.
constexpr Guid NestingFirst{0x4e434631, 1};
constexpr Guid NestingSecond{0x4e434632, 2};

// roots 본문의 평범한 해석 입력이다(asset·키를 담는다).
UniquePtr<PrefabArchetypeInput> InputOf(CollectScene& scene, Span<const ObjectHandle> roots,
                                        AssetId asset) noexcept {
    auto made = UniquePtr<PrefabArchetypeInput>::TryMake(scene.allocator, scene.allocator);
    PrefabBodyEncodeResult encoded(scene.allocator);
    if (!made || !EncodePrefabBody(scene.allocator, scene.source->Objects(), scene.types,
                                   scene.source->Access(), roots, {}, encoded)) {
        CHECK(false);
        return {};
    }

    PrefabArchetypeInput& input = *made.Value();
    input.asset = asset;
    input.contentRevision =
        ComputePrefabContentRevision(encoded.bytes.View(), encoded.nodeInfo.View());
    input.objectCount = encoded.description.objectCount;
    input.body = Move(encoded.bytes);
    input.nodeInfo = Move(encoded.nodeInfo);
    input.bodyTypes = Move(encoded.description.types);
    input.bodySubobjects = Move(encoded.description.subobjects);
    auto key = ComputePrefabResolvedRevision(
        scene.allocator, scene.types, ClassDefaultsConfiguration::Editor,
        PrefabResolveKeyInput{input.contentRevision, input.objectCount, input.bodyTypes.View(),
                              input.bodySubobjects.View()});
    if (!key) {
        CHECK(false);
        return {};
    }

    input.resolvedRevision = key.Value();
    return Move(made.Value());
}

void AddEntry(PrefabResolveInput& input, UniquePtr<PrefabArchetypeInput> entry) noexcept {
    REQUIRE(entry.Get() != nullptr);
    PrefabResolveEntry made;
    made.asset = entry->asset;
    made.key = entry->resolvedRevision;
    made.input = Move(entry);
    REQUIRE(input.entries.TryPushBack(Move(made)));
}

// Inner(innerRoots)를 NestingFirst·NestingSecond로 두 번 중첩하고 본문 bodyRoots를 가진 Outer의
// 펼친 원형이다(중첩 transform은 항등 — PF6d2 전).
SharedPtr<const PrefabArchetype> ResolveTwice(CollectScene& scene,
                                              Span<const ObjectHandle> innerRoots,
                                              Span<const ObjectHandle> bodyRoots) noexcept {
    auto outer = InputOf(scene, bodyRoots, NestingOuterAsset);
    auto inner = InputOf(scene, innerRoots, NestingInnerAsset);
    if (outer.Get() == nullptr || inner.Get() == nullptr) {
        CHECK(false);
        return {};
    }

    const Guid instances[] = {NestingFirst, NestingSecond};
    for (const Guid& instance : instances) {
        PrefabPlacement placement(scene.allocator);
        placement.instanceGuid = instance;
        if (!placement.prefab.TryAssign(NestingInnerAsset, "") ||
            !outer->nested.TryPushBack(Move(placement))) {
            CHECK(false);
            return {};
        }
    }

    PrefabResolveInput input(scene.allocator);
    input.root = NestingOuterAsset;
    input.names = &scene.names;
    AddEntry(input, Move(outer));
    AddEntry(input, Move(inner));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    auto resolved =
        ResolvePrefabResolveInput(scene.allocator, scene.types, ClassDefaultsConfiguration::Editor,
                                  Move(input), out, &failure);
    CHECK(resolved);
    return resolved ? out.root : SharedPtr<const PrefabArchetype>();
}

// 경로 [step] 아래 node의 원형 노드 번호다(없으면 CHECK 실패 + 0).
uint32 NodeAt(const PrefabArchetype& archetype, const Guid& step, const Guid& node) noexcept {
    const Guid path[] = {step};
    auto found = archetype.FindNode(Span<const Guid>(path, 1), node);
    CHECK(found);
    return found ? found.Value() : 0;
}

Guid TargetOf(World& world, ObjectHandle actor) noexcept {
    auto entity = world.With<world_fixture::SaveActor>(
        actor, [](world_fixture::SaveActor& value) noexcept { return value.target.entity; });
    CHECK(entity);
    return entity ? entity.Value() : Guid{};
}

void SetTarget(World& world, ObjectHandle actor, const Guid& entity) noexcept {
    REQUIRE(world.With<world_fixture::SaveActor>(
        actor, [&](world_fixture::SaveActor& value) noexcept { value.target.entity = entity; }));
}

// set에 address 번호의 값 항목이 있는지다.
bool HasValueAt(const PrefabOverrideSet& set, uint32 address) noexcept {
    for (const PrefabValueOverride& value : set.values) {
        if (value.address == address) {
            return true;
        }
    }

    return false;
}

} // namespace

// Inner = pointer(target → pointee). 펼친 원형의 pointer 값은 같은 사본 pointee의 주소 Entity다.
// spawn한 인스턴스를 그대로 수집하면 항목 없음(주소 표는 경로를 지닌다). [N1] pointer를 [N2]
// pointee로 바꾸면 경로 [N1] 주소의 값 항목이고, 그 집합으로 spawn한 새 인스턴스도 같은 곳을
// 가리킨다. 되돌리면 Derive(I, [N1] pointee 주소 Entity)로 돌아온다. [N2] pointee를 지우고(spawn이
// 하듯) [N2] pointer를 비우면 그 값은 항목이 아니다(지운 Actor 집합이 주소 Entity frame).
TEST(PrefabNesting_CollectRevertOnNestedNode) {
    CollectScene scene(305);
    REQUIRE(scene.ready);
    const ObjectHandle pointer = scene.Author<world_fixture::SaveActor>();
    const ObjectHandle pointee = scene.Author<world_fixture::SaveActor>();
    const Guid pointerNode = scene.NodeOf(pointer);
    const Guid pointeeNode = scene.NodeOf(pointee);
    SetTarget(*scene.source, pointer, pointeeNode);
    const ObjectHandle body = scene.Author<world_fixture::SaveActor>();
    const ObjectHandle innerRoots[] = {pointer, pointee};
    const ObjectHandle bodyRoots[] = {body};
    const SharedPtr<const PrefabArchetype> archetype = ResolveTwice(scene, innerRoots, bodyRoots);
    REQUIRE(archetype.Get() != nullptr);
    REQUIRE(archetype->NodeCount() == 5);
    const uint32 firstPointer = NodeAt(*archetype, NestingFirst, pointerNode);
    const uint32 firstPointee = NodeAt(*archetype, NestingFirst, pointeeNode);
    const uint32 secondPointer = NodeAt(*archetype, NestingSecond, pointerNode);
    const uint32 secondPointee = NodeAt(*archetype, NestingSecond, pointeeNode);

    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const Guid instance = spawned.Value().instanceGuid;
    CHECK(TargetOf(*scene.target, nodes[firstPointer]) ==
          DerivePrefabEntityId(instance, archetype->NodeEntity(firstPointee)));

    // 그대로 수집: 항목 없음, 주소 표는 원형 노드마다 경로를 지닌다.
    PrefabOverrideSet same(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), same));
    ExpectEmpty(same, *archetype);
    REQUIRE(same.addresses.Size() == 5);
    for (uint32 node = 0; node < 5; ++node) {
        const PrefabArchetypePath& path = archetype->Paths()[archetype->NodePaths()[node]];
        CHECK(SameGuids(same.addresses[node].instancePath, path.path.View()));
        CHECK(same.addresses[node].node == archetype->NodeInfo()[node].node);
    }

    // [N1] pointer → [N2] pointee: 경로 [N1] 주소의 값 항목.
    SetTarget(*scene.target, nodes[firstPointer],
              DerivePrefabEntityId(instance, archetype->NodeEntity(secondPointee)));
    PrefabOverrideSet changed(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), changed));
    REQUIRE(changed.values.Size() == 1);
    CHECK(changed.values[0].address == firstPointer + 1);
    const Guid firstStep[] = {NestingFirst};
    CHECK(SameGuids(changed.addresses[firstPointer].instancePath, Span<const Guid>(firstStep, 1)));

    // 그 집합으로 spawn한 새 인스턴스도 [N2] pointee를 가리킨다(주소 경로로 노드를 찾는다).
    Array<ObjectHandle> copies(scene.allocator);
    auto copied = scene.Spawn(archetype, copies, &changed);
    REQUIRE(copied);
    CHECK(TargetOf(*scene.target, copies[firstPointer]) ==
          DerivePrefabEntityId(copied.Value().instanceGuid, archetype->NodeEntity(secondPointee)));
    CHECK(TargetOf(*scene.target, copies[secondPointer]) ==
          DerivePrefabEntityId(copied.Value().instanceGuid, archetype->NodeEntity(secondPointee)));

    // 되돌리기: [N1] pointee의 파생 ID로 돌아오고 다시 수집하면 항목 없음.
    PrefabCollectInput input;
    input.instanceGuid = instance;
    input.nodes = nodes.View();
    const PathStep targetSteps[] = {{FieldOf<world_fixture::SaveActor>("target")}};
    AssetDiagnostic failure;
    REQUIRE(RevertPrefabOverride(*scene.prefabs, *archetype, input, nodes[firstPointer],
                                 PropertyPath{targetSteps, {}}, nullptr, &failure));
    CHECK(TargetOf(*scene.target, nodes[firstPointer]) ==
          DerivePrefabEntityId(instance, archetype->NodeEntity(firstPointee)));
    PrefabOverrideSet reverted(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), reverted));
    ExpectEmpty(reverted, *archetype);

    // [N2] pointee 지움 + [N2] pointer 비움(spawn이 지운 Actor 대상 값을 비우는 것과 같다): 지운
    // 항목만 있고 [N2] pointer 값 항목은 없다.
    REQUIRE(scene.target->DestroyActor(nodes[secondPointee]));
    REQUIRE(scene.target->Tick(FrameSeconds));
    SetTarget(*scene.target, nodes[secondPointer], Guid{});
    nodes[secondPointee] = ObjectHandle{};
    PrefabOverrideSet removed(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), removed));
    CHECK(!HasValueAt(removed, secondPointer + 1));
    CHECK(removed.values.IsEmpty());
    REQUIRE(removed.removed.Size() == 1);
    CHECK(removed.removed[0] == secondPointee + 1);
}

// 추가 노드 NodeGuid 겹침 검사는 적용(15.17절)과 같다: 중첩 층 노드(pointer)와 같은 NodeGuid의
// 추가 Actor는 주소가 갈려 수집되고 그 집합으로 spawn도 된다. 경로 머리(N1)나 빈 경로 원형
// 노드(body)와 같으면 PrefabDuplicateNodeGuid다.
TEST(PrefabNesting_AddedNodeGuidAgainstNestedNodes) {
    CollectScene scene(306);
    REQUIRE(scene.ready);
    const ObjectHandle pointer = scene.Author<world_fixture::SaveActor>();
    const ObjectHandle pointee = scene.Author<world_fixture::SaveActor>();
    const Guid pointerNode = scene.NodeOf(pointer);
    const ObjectHandle body = scene.Author<world_fixture::SaveActor>();
    const Guid bodyNode = scene.NodeOf(body);
    const ObjectHandle innerRoots[] = {pointer, pointee};
    const ObjectHandle bodyRoots[] = {body};
    const SharedPtr<const PrefabArchetype> archetype = ResolveTwice(scene, innerRoots, bodyRoots);
    REQUIRE(archetype.Get() != nullptr);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const ObjectHandle extra = scene.Outside<world_fixture::SaveActor>();
    const ObjectHandle addedRoots[] = {extra};

    // 중첩 층 NodeGuid와 같음: 수집되고 그 집합으로 spawn된다.
    {
        AddedGuids guids;
        guids.Add(extra, pointerNode);
        PrefabCollectInput input;
        input.instanceGuid = spawned.Value().instanceGuid;
        input.nodes = nodes.View();
        input.addedRoots = addedRoots;
        input.guids = guids.Guids();
        PrefabOverrideSet set(scene.allocator);
        REQUIRE(CollectPrefabOverrides(*scene.prefabs, *archetype, input, set, &scene.issues));
        REQUIRE(!set.added.IsEmpty());
        CHECK(set.added[0].kind == PrefabAddedNodeKind::Object);
        CHECK(set.addresses[set.archetypeNodes].node == pointerNode);
        CHECK(set.addresses[set.archetypeNodes].instancePath.IsEmpty());
        Array<ObjectHandle> copies(scene.allocator);
        CHECK(scene.Spawn(archetype, copies, &set));
    }

    // 경로 머리·빈 경로 원형 노드와 같음: PrefabDuplicateNodeGuid.
    const Guid clashes[] = {NestingFirst, bodyNode};
    for (const Guid& clash : clashes) {
        AddedGuids guids;
        guids.Add(extra, clash);
        PrefabCollectInput input;
        input.instanceGuid = spawned.Value().instanceGuid;
        input.nodes = nodes.View();
        input.addedRoots = addedRoots;
        input.guids = guids.Guids();
        PrefabOverrideSet set(scene.allocator);
        AssetDiagnostic failure;
        auto collected =
            CollectPrefabOverrides(*scene.prefabs, *archetype, input, set, &scene.issues, &failure);
        REQUIRE(!collected);
        CHECK(collected.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.code == AssetDiagnosticCode::PrefabDuplicateNodeGuid);
    }
}

} // namespace rocks::prefab_override_test::nesting_collect_file
