#include <PrefabEditor/PrefabPlacementSync.h>

#include "PrefabUnpackOneLevelTestScene.h"

// 스크립트 재생성이 잃은 노드의 한 층 풀기 시험이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md
// 32.81절 EI6c6c2): 풀기가 만드는 남는 인스턴스 J가 잃은 원형 노드(lostNodes)·잃은 추가 노드와 그
// override(unapplied)를 옮겨, J의 저장이 잃은 노드를 사용자 삭제로 적지 않고 값을 옛 주소째 지닌다.
namespace rocks::prefab_placement_test::regeneration_unpack_file {

using namespace layered_test;
using namespace one_level_test;

namespace {

ObjectHandle RegenerationUnpackKeep(void*, ObjectHandle old) noexcept {
    return old;
}

// actor를 스크립트 재생성으로 끝내고 다시 만들지 못한다(Capture → End → 참조 교체 → 자리 놓기).
bool RegenerationUnpackLose(World& world, Allocator& allocator, ObjectHandle actor) noexcept {
    ActorRegenerationRecord record(allocator);
    const ObjectHandle batch[] = {actor};
    if (!world.CaptureActorRegeneration(actor, record) || !world.EndActorsForRegeneration(batch) ||
        !world.RemapRegeneratedHandles(&RegenerationUnpackKeep, nullptr)) {
        return false;
    }

    world.ReleaseRegenerationSlot(actor);
    return true;
}

// 중첩 배치 O가 더한 최상위 Actor의 NodeGuid다.
constexpr Guid RegenerationUnpackAddedActor{0x52454741ull, 0x32};

// 중첩 배치에 더한 최상위 Actor 하나와 그 NodeGuid를 주는 저장 입력 fill이다.
struct RegenerationUnpackAddedFill {
    PrefabInstanceId instance;
    ObjectHandle roots[1];

    static Result<Guid> Lookup(ObjectHandle asked, void* user) noexcept {
        const auto* self = static_cast<const RegenerationUnpackAddedFill*>(user);
        return Result<Guid>::Success(asked == self->roots[0] ? RegenerationUnpackAddedActor
                                                             : Guid{});
    }

    static Result<void> Fill(PrefabInstanceId id, const PrefabInstanceRecord&,
                             PrefabPlacementCaptureInput& input, void* user) noexcept {
        auto* self = static_cast<RegenerationUnpackAddedFill*>(user);
        if (id == self->instance) {
            input.addedRoots = Span<const ObjectHandle>(self->roots, 1);
            input.guids = PrefabNodeGuids{&RegenerationUnpackAddedFill::Lookup, self};
        }

        return Result<void>::Success();
    }
};

// record 원형에서 빈 경로 node의 번호다(없으면 NoNode).
constexpr uint32 RegenerationUnpackNoNode = 0xffffffffu;

uint32 RegenerationUnpackNodeOf(const PrefabInstanceRecord& record, const Guid& node) noexcept {
    auto found = record.archetype->FindNode(Span<const Guid>(), node);
    return found ? found.Value() : RegenerationUnpackNoNode;
}

bool RegenerationUnpackHasLost(const PrefabInstanceRecord& record, uint32 node) noexcept {
    for (const uint32 lost : record.lostNodes) {
        if (lost == node) {
            return true;
        }
    }

    return false;
}

// set에 node(빈 경로)를 가리키는 값 항목이 있는지다.
bool RegenerationUnpackHasValue(const PrefabOverrideSet& set, const Guid& node) noexcept {
    for (const PrefabValueOverride& value : set.values) {
        const PrefabNodeAddress& address = set.addresses[value.address - 1];
        if (address.instancePath.IsEmpty() && address.node == node) {
            return true;
        }
    }

    return false;
}

// Outer(withPart면 중첩 leafRoot 아래 O 추가 SaveComponent)를 저작하고 I를 놓는다.
bool RegenerationUnpackBuild(OneLevelScene& scene, bool withPart) noexcept {
    if (!scene.save.ready || !OneLevelAuthorOuter(scene.save, scene.nodes, withPart)) {
        return false;
    }

    auto placed =
        scene.save.Place(OneLevelFirst, OuterId, Yawed(NestedYawRadians, At(0.0, SecondY, 0.0)));
    if (!placed) {
        return false;
    }

    scene.id = placed.Value();
    const PrefabInstanceRecord* record = scene.save.side.prefabs->FindInstance(scene.id);
    if (record == nullptr) {
        return false;
    }

    scene.layer = OneLevelLayerOf(*record->archetype);
    return scene.layer != Guid{};
}

} // namespace

// 중첩 층 leafA(저작 O score)를 재생성으로 잃은 뒤 한 층 풀면 J가 leafA를 잃은 노드로 지니고 그
// score 값을 unapplied로 둔다. J 저장은 removed가 비었고 leafA 값을 지닌다.
TEST(PrefabRegeneration_UnpackOneLevelKeepsLostNode) {
    OneLevelScene scene("prefab-regeneration-unpack-lost");
    REQUIRE(RegenerationUnpackBuild(scene, false));
    SaveScene& save = scene.save;
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    const ObjectHandle leafA = OneLevelNodeOf(prefabs, scene.id, scene.layer, scene.nodes.leafA);
    REQUIRE(!leafA.IsNull());
    REQUIRE(RegenerationUnpackLose(world, allocator, leafA));
    const PrefabInstanceRecord* record = prefabs.FindInstance(scene.id);
    REQUIRE(record != nullptr);
    REQUIRE(record->lostNodes.Size() == 1);

    PrefabUnpackResult result(allocator);
    REQUIRE(UnpackPrefabInstance(*save.side.placements, {}, scene.id, result, nullptr,
                                 OneLevelOptions(save)));
    REQUIRE(result.remaining.Size() == 1);
    const PrefabInstanceRecord* remaining = prefabs.FindInstance(result.remaining[0]);
    REQUIRE(remaining != nullptr);
    CHECK(remaining->actors.Size() == 3);
    const uint32 lostNode = RegenerationUnpackNodeOf(*remaining, scene.nodes.leafA);
    REQUIRE(lostNode != RegenerationUnpackNoNode);
    REQUIRE(remaining->lostNodes.Size() == 1);
    CHECK(remaining->lostNodes[0] == lostNode);
    CHECK(remaining->nodes[lostNode].IsNull());
    REQUIRE(remaining->unapplied.Size() == 1);
    CHECK(remaining->unapplied[0].kind == PrefabOverrideEntryKind::Value);
    CHECK(!remaining->unappliedIncomplete);

    PrefabPlacement placement(allocator);
    Array<PrefabOverrideIssue> issues(allocator);
    REQUIRE(CapturePrefabPlacement(prefabs, result.remaining[0], {}, placement, &issues));
    CHECK(placement.overrides.removed.IsEmpty());
    CHECK(RegenerationUnpackHasValue(placement.overrides, scene.nodes.leafA));
}

// 중첩 leafRoot(그 아래 O 추가 SaveComponent)를 재생성으로 잃은 뒤 한 층 풀면 J가 leafRoot를 잃은
// 노드로, 그 추가 Component를 unapplied(Added)로 지닌다. J 저장은 removed가 비었고 그 추가 노드를
// 지닌다.
TEST(PrefabRegeneration_UnpackOneLevelKeepsLostAdded) {
    OneLevelScene scene("prefab-regeneration-unpack-lost-added");
    REQUIRE(RegenerationUnpackBuild(scene, true));
    SaveScene& save = scene.save;
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    const ObjectHandle leafRoot =
        OneLevelNodeOf(prefabs, scene.id, scene.layer, scene.nodes.leafRoot);
    REQUIRE(!leafRoot.IsNull());
    REQUIRE(RegenerationUnpackLose(world, allocator, leafRoot));

    PrefabUnpackResult result(allocator);
    REQUIRE(UnpackPrefabInstance(*save.side.placements, {}, scene.id, result, nullptr,
                                 OneLevelOptions(save)));
    REQUIRE(result.remaining.Size() == 1);
    const PrefabInstanceRecord* remaining = prefabs.FindInstance(result.remaining[0]);
    REQUIRE(remaining != nullptr);
    const uint32 rootNode = RegenerationUnpackNodeOf(*remaining, scene.nodes.leafRoot);
    REQUIRE(rootNode != RegenerationUnpackNoNode);
    CHECK(RegenerationUnpackHasLost(*remaining, rootNode));
    uint32 lostAdded = 0;
    for (const PrefabOverrideEntryRef& entry : remaining->unapplied) {
        if (entry.kind != PrefabOverrideEntryKind::Added) {
            continue;
        }

        ++lostAdded;
        const PrefabOverrideSet& set = remaining->overrides;
        CHECK(set.addresses[set.archetypeNodes + entry.entry].node == OneLevelOuterPartNode);
    }

    CHECK(lostAdded == 1);

    PrefabPlacement placement(allocator);
    Array<PrefabOverrideIssue> issues(allocator);
    REQUIRE(CapturePrefabPlacement(prefabs, result.remaining[0], {}, placement, &issues));
    CHECK(placement.overrides.removed.IsEmpty());
    bool partKept = false;
    const PrefabOverrideSet& saved = placement.overrides;
    for (usize index = 0; index < saved.added.Size(); ++index) {
        partKept =
            partKept || saved.addresses[saved.archetypeNodes + index].node == OneLevelOuterPartNode;
    }

    CHECK(partKept);
}

// 중첩 배치가 더한 최상위 Actor X를 Outer에 저작하면 X는 인스턴스 원형 노드이고 J에서는 추가
// 항목이다(넘겨받기 경로 — 32장 32.82절). X를 재생성으로 잃은 뒤 한 층 풀면 J가 X의 추가 항목을
// unapplied(Added)로 지닌다. J 저장은 removed가 비었고 X 추가 노드를 지닌다.
TEST(PrefabRegeneration_UnpackOneLevelKeepsLostAdoptedAdded) {
    SaveScene save("prefab-regeneration-unpack-lost-adopted");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    auto nested =
        save.Place(OneLevelNested, OneLevelLeafId, Yawed(NestedYawRadians, At(FirstX, 0.0, 0.0)));
    REQUIRE(nested);
    const ObjectHandle added = save.Spawn<SaveActor>();
    REQUIRE(!added.IsNull());
    RegenerationUnpackAddedFill fill{nested.Value(), {added}};
    const PrefabInstanceId ids[] = {nested.Value()};
    PrefabSaveInput input = save.Input(ids);
    input.inputs = PrefabPlacementInputs{&RegenerationUnpackAddedFill::Fill, &fill};
    REQUIRE(save.Save(input, OuterId));
    REQUIRE(OneLevelDestroyInstance(save, nested.Value()));
    REQUIRE(world.DestroyActor(added));
    REQUIRE(world.Settle());

    auto placed = save.Place(OneLevelFirst, OuterId, At(0.0, SecondY, 0.0));
    REQUIRE(placed);
    const PrefabInstanceRecord* record = prefabs.FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    const Guid layer = OneLevelLayerOf(*record->archetype);
    const ObjectHandle x =
        OneLevelNodeOf(prefabs, placed.Value(), layer, RegenerationUnpackAddedActor);
    REQUIRE(!x.IsNull());
    REQUIRE(RegenerationUnpackLose(world, allocator, x));
    record = prefabs.FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    REQUIRE(record->lostNodes.Size() == 1);

    PrefabUnpackResult result(allocator);
    REQUIRE(UnpackPrefabInstance(*save.side.placements, {}, placed.Value(), result, nullptr,
                                 OneLevelOptions(save)));
    REQUIRE(result.remaining.Size() == 1);
    const PrefabInstanceRecord* remaining = prefabs.FindInstance(result.remaining[0]);
    REQUIRE(remaining != nullptr);
    CHECK(remaining->lostNodes.IsEmpty());
    uint32 lostAdded = 0;
    for (const PrefabOverrideEntryRef& entry : remaining->unapplied) {
        if (entry.kind != PrefabOverrideEntryKind::Added) {
            continue;
        }

        ++lostAdded;
        const PrefabOverrideSet& set = remaining->overrides;
        CHECK(set.addresses[set.archetypeNodes + entry.entry].node == RegenerationUnpackAddedActor);
    }

    CHECK(lostAdded == 1);

    PrefabPlacement placement(allocator);
    Array<PrefabOverrideIssue> issues(allocator);
    REQUIRE(CapturePrefabPlacement(prefabs, result.remaining[0], {}, placement, &issues));
    CHECK(placement.overrides.removed.IsEmpty());
    bool kept = false;
    const PrefabOverrideSet& saved = placement.overrides;
    for (usize index = 0; index < saved.added.Size(); ++index) {
        kept = kept ||
               saved.addresses[saved.archetypeNodes + index].node == RegenerationUnpackAddedActor;
    }

    CHECK(kept);
}

} // namespace rocks::prefab_placement_test::regeneration_unpack_file
