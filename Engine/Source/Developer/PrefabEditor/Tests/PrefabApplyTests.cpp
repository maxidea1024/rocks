#include <Object/PathKey.h>
#include <Prefab/PrefabOverride.generated.h>
#include <PrefabEditor/PrefabApply.h>
#include <PrefabEditor/PrefabApplyPlan.h>
#include <WorldTestFixtures/CommandFixture.generated.h>
#include <WorldTestFixtures/PrefabOverrideFixture.generated.h>
#include "PrefabLayeredTestScene.h"

// Apply to source 마무리 시험이다(Docs/Design/Prefab/19-Pf7c2Apply.ko.md 16.29.12절 PF7c2c):
// 인스턴스 I에서 고른 항목을 ApplyPrefabInstance로 원형 P에 올리면 P가 저장되고 원 World의 I·I2가
// 새 원형으로 전파되며 올린 항목의 명시 표지가 지워진다. 입력이 어긋나거나 열기·저장이 실패하면
// P·I는 그대로다.
namespace rocks::prefab_placement_test::apply_finish_file {

using namespace layered_test;
using world_fixture::CommandProbeComponent;
using world_fixture::PrefabOverrideActor;

namespace {

using Kind = PrefabOverrideEntryKind;

// 시험 값이다.
constexpr int32 EditedValue = 23;
constexpr int32 SecondValue = 29;
constexpr int32 NestedScore = 37;
constexpr int32 BodyScore = 31;
constexpr int32 VariantScore = 41;
constexpr int32 InstanceOnlyValue = 5;
// keeper markers에 더하는 key다(올리는 것과 남기는 것).
constexpr uint32 AppliedMarker = 7;
constexpr uint32 KeptMarker = 9;
// keeper(PrefabOverrideActor)의 CommandProbeComponent NodeGuid다.
constexpr Guid ProbeNode{0x41505052ull, 1};
// 저장 중첩 N holder에 저장 전에 더한 SaveComponent의 NodeGuid다(O_N 추가 노드).
constexpr Guid NestedPartNode{0x4150584eull, 1};
// P(Outer)를 중첩으로 품은 prefab Q와 그 중첩 NodeGuid다.
constexpr uint64 HolderId = 5746;
constexpr const char* HolderPath = "/Game/Prefabs/Holder";
constexpr Guid HolderNested{0x41504851ull, 1};
// 같은 층 G를 같은 transform·다른 transform으로 가진 인스턴스다(추가 중첩 흡수 시험).
constexpr Guid SameLayerInstance{0x4150414cull, 1};
constexpr Guid MovedLayerInstance{0x4150414cull, 2};
// 같은 층 G를 다른 prefab(Pair)으로 가진 인스턴스다.
constexpr Guid OtherPrefabLayerInstance{0x4150414cull, 3};
// 흡수하지 않고 남는 둘째 층 G2다(일부 흡수 시험).
constexpr Guid KeptLayerNode{0x4150414cull, 0x10};
// 적용 전용 World와 Tryout World의 salt다.
constexpr uint64 ScratchSalt = 3;
constexpr uint64 TryoutSalt = 5;

// 원 World sync의 fill이다: instanceGuid 추적 항목에 더한 최상위 Actor와 명시 표지를 준다.
struct AppliedFill {
    Guid instanceGuid;
    ObjectHandle roots[1];
    usize rootCount = 0;
    const PrefabExplicitOverrides* marks = nullptr;

    static Result<void> Fill(PrefabInstanceId, const PrefabInstanceRecord& record,
                             PrefabPlacementCaptureInput& input, void* user) noexcept {
        const auto* self = static_cast<const AppliedFill*>(user);
        if (record.instanceGuid == self->instanceGuid) {
            input.addedRoots = Span<const ObjectHandle>(self->roots, self->rootCount);
            input.explicitOverrides = self->marks;
        }

        return Result<void>::Success();
    }
};

// 세션 입력 fill이 늘 실패한다(전파 원소 실패 시험).
Result<void> AppliedFailingSessionFill(PrefabEditSession&, PrefabInstanceId,
                                       PrefabPlacementCaptureInput&, void*) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

// 추적 인스턴스 id의 Actor와 roots를 파괴하고 Settle한다.
bool AppliedDestroy(World& world, PrefabWorld& prefabs, PrefabInstanceId id,
                    Span<const ObjectHandle> roots = {}) noexcept {
    Array<ObjectHandle> actors(prefabs.GetAllocator());
    const PrefabInstanceRecord* record = id.IsValid() ? prefabs.FindInstance(id) : nullptr;
    if (record != nullptr && !actors.TryAppend(record->actors.View())) {
        return false;
    }

    if (!actors.TryAppend(roots)) {
        return false;
    }

    for (const ObjectHandle actor : actors) {
        if (!world.DestroyActor(actor)) {
            return false;
        }
    }

    return world.Settle().IsOk();
}

// key 정규형 byte다(UInt32).
Array<uint8> AppliedKey(Allocator& allocator, uint32 number) noexcept {
    Array<uint8> wire(allocator);
    PathKeyValue key;
    key.kind = ValueKind::UInt32;
    key.unsignedInteger = number;
    CHECK(AppendPathKey(key, wire));
    return wire;
}

// 전파 결과에서 old의 지금 id다(없으면 old).
PrefabInstanceId AppliedCurrent(const PrefabApplyResult& result, PrefabInstanceId old) noexcept {
    for (const PrefabRebaseResult& rebased : result.rebased) {
        if (rebased.old == old) {
            return rebased.current;
        }
    }

    return old;
}

// 전파 결과에서 old의 원소다(없으면 null).
const PrefabRebaseResult* AppliedElement(const PrefabApplyResult& result,
                                         PrefabInstanceId old) noexcept {
    for (const PrefabRebaseResult& rebased : result.rebased) {
        if (rebased.old == old) {
            return &rebased;
        }
    }

    return nullptr;
}

bool AppliedHasIssue(Span<const PrefabOverrideIssue> issues, AssetDiagnosticCode code) noexcept {
    for (const PrefabOverrideIssue& issue : issues) {
        if (issue.code == code) {
            return true;
        }
    }

    return false;
}

int32 AppliedValueOf(World& world, ObjectHandle actor) noexcept {
    auto value = world.With<PrefabOverrideActor>(
        actor, [](PrefabOverrideActor& keeper) noexcept { return keeper.value; });
    CHECK(value);
    return value ? value.Value() : -1;
}

bool AppliedSetValue(World& world, ObjectHandle actor, int32 value) noexcept {
    return world
        .With<PrefabOverrideActor>(
            actor, [&](PrefabOverrideActor& keeper) noexcept { keeper.value = value; })
        .IsOk();
}

bool AppliedAddMarker(World& world, ObjectHandle actor, uint32 marker) noexcept {
    auto added = world.With<PrefabOverrideActor>(actor, [&](PrefabOverrideActor& keeper) noexcept {
        return keeper.markers.Add(marker).IsOk();
    });
    return added && added.Value();
}

bool AppliedHasMarker(World& world, ObjectHandle actor, uint32 marker) noexcept {
    auto found = world.With<PrefabOverrideActor>(actor, [&](PrefabOverrideActor& keeper) noexcept {
        return keeper.markers.Contains(marker);
    });
    CHECK(found);
    return found && found.Value();
}

// actor의 첫 T Component다(없으면 null).
template <typename T>
ObjectHandle AppliedComponentOf(Allocator& allocator, World& world, ObjectHandle actor) noexcept {
    Array<ObjectHandle> all(allocator);
    auto read = world.With<Actor>(
        actor, [&](Actor& owner) noexcept { return all.TryAppend(owner.Components()).IsOk(); });
    CHECK(read && read.Value());
    for (const ObjectHandle component : all) {
        if (world.With<T>(component, [](T&) noexcept {})) {
            return component;
        }
    }

    return ObjectHandle{};
}

// component의 sibling을 target으로 쓴다.
bool AppliedLink(World& world, ObjectHandle component, ObjectHandle target) noexcept {
    return world
        .With<SaveComponent>(component,
                             [&](SaveComponent& value) noexcept {
                                 return world.Objects().SetReference(world.Access(), component,
                                                                     value.sibling, target);
                             })
        .IsOk();
}

int32 AppliedInstanceOnlyOf(World& world, ObjectHandle probe) noexcept {
    auto value = world.With<CommandProbeComponent>(
        probe, [](CommandProbeComponent& value) noexcept { return value.instanceOnly; });
    CHECK(value);
    return value ? value.Value() : -1;
}

// set에서 주소 노드가 node이고 최상위 필드가 field인 값 항목 위치다(없으면 values 수).
usize AppliedValueAt(const PrefabOverrideSet& set, const Guid& node, const Guid& field) noexcept {
    for (usize index = 0; index < set.values.Size(); ++index) {
        const PrefabValueOverride& value = set.values[index];
        if (set.addresses[value.address - 1].node == node && value.path[0] == field) {
            return index;
        }
    }

    return set.values.Size();
}

// set에서 key byte가 key인 key 항목 위치다(없으면 keys 수).
usize AppliedKeyAt(const PrefabOverrideSet& set, Span<const uint8> key) noexcept {
    for (usize index = 0; index < set.keys.Size(); ++index) {
        const Span<const uint8> held = set.keys[index].key.View();
        if (held.Size() == key.Size() && memcmp(held.Data(), key.Data(), key.Size()) == 0) {
            return index;
        }
    }

    return set.keys.Size();
}

// set에서 NodeGuid가 node인 추가 항목 위치다(없으면 added 수).
usize AppliedAddedAt(const PrefabOverrideSet& set, const Guid& node) noexcept {
    for (usize index = 0; index < set.added.Size(); ++index) {
        if (set.addresses[set.archetypeNodes + index].node == node) {
            return index;
        }
    }

    return set.added.Size();
}

usize AppliedNestedCount(const PrefabOverrideSet& set) noexcept {
    usize count = 0;
    for (const PrefabAddedNode& node : set.added) {
        count += node.kind == PrefabAddedNodeKind::NestedInstance ? 1 : 0;
    }

    return count;
}

// P(Outer) = 본문 keeper(PrefabOverrideActor + CommandProbeComponent ProbeNode)·doomed(SaveActor) +
// 저장 중첩 Pair N(FirstInstance — holder에 SaveComponent NestedPartNode, O_N 추가 노드). 저작
// Actor·중첩은 저장 뒤 치운다. 원 World에 I(SecondInstance — layered면 층 G = Duo)와
// I2(ThirdInstance)를 놓고, 원 World sync는 I에 더한 최상위 Actor와 명시 표지를 주는 fill로 다시
// 둔다. 적용 전용 World는 따로 연다.
struct AppliedScene {
    explicit AppliedScene(const char* name) noexcept : save(name), scratch(save.scene) {
    }

    bool Build(bool layered = false) noexcept {
        if (!save.ready || !AuthorPairAndDuo(save, nodes) || !AuthorOuter()) {
            return false;
        }

        auto placed = layered ? PlaceLayered(save, SecondInstance, OuterId, At(0.0, SecondY, 0.0))
                              : save.Place(SecondInstance, OuterId, At(0.0, SecondY, 0.0));
        auto other = save.Place(ThirdInstance, OuterId, At(0.0, -SecondY, 0.0));
        if (!placed || !other) {
            return false;
        }

        instance = placed.Value();
        second = other.Value();
        return StartScratch();
    }

    // P 저작·치우기와 원 World sync 다시 두기다.
    bool AuthorOuter() noexcept {
        World& world = *save.side.world;
        PrefabWorld& prefabs = *save.side.prefabs;
        Allocator& allocator = save.scene.env.allocator;
        auto nested = save.Place(FirstInstance, PairId, At(FirstX, 0.0, 0.0));
        if (!nested) {
            return false;
        }

        auto nestedHolder = FindPrefabNode(prefabs, nested.Value(), nodes.holder);
        if (!nestedHolder) {
            return false;
        }

        auto part = world.AddComponent<SaveComponent>(nestedHolder.Value());
        const ObjectHandle keeperActor = save.Spawn<PrefabOverrideActor>();
        const ObjectHandle doomedActor = save.Spawn<SaveActor>();
        if (!part || keeperActor.IsNull() || doomedActor.IsNull()) {
            return false;
        }

        auto probe = world.AddComponent<CommandProbeComponent>(keeperActor);
        if (!probe) {
            return false;
        }

        GuidFill nestedGuids{nested.Value(), part.Value(), NestedPartNode};
        GuidFill bodyGuids{PrefabInstanceId{}, probe.Value(), ProbeNode};
        const PrefabInstanceId ids[] = {nested.Value()};
        const ObjectHandle roots[] = {keeperActor, doomedActor};
        PrefabSaveInput input = save.Input(ids, roots);
        input.inputs = nestedGuids.Inputs();
        input.guids = PrefabNodeGuids{&GuidFill::Lookup, &bodyGuids};
        if (!save.Save(input)) {
            return false;
        }

        keeper = EntityOf(world, keeperActor);
        doomed = EntityOf(world, doomedActor);
        if (!AppliedDestroy(world, prefabs, nested.Value(), roots)) {
            return false;
        }

        return ResetSync(allocator);
    }

    // 원 World sync를 AppliedFill로 다시 둔다.
    bool ResetSync(Allocator& allocator) noexcept {
        save.side.sync.Reset();
        fill.instanceGuid = SecondInstance;
        fill.marks = &marks;
        auto synced = PrefabPlacementSync::Create(allocator, *save.side.placements,
                                                  PrefabPlacementInputs{&AppliedFill::Fill, &fill});
        if (!synced) {
            return false;
        }

        save.side.sync = Move(synced.Value());
        return true;
    }

    bool StartScratch() noexcept {
        return scratch.Start(ScratchSalt) && scratch.Open().IsOk();
    }

    // P를 품은 Q(HolderId — 중첩 HolderNested 하나, 본문 없음)를 저작하고 치운다.
    bool AuthorHolder() noexcept {
        if (!save.NewPrefab(HolderId, HolderPath)) {
            return false;
        }

        auto nested = save.Place(HolderNested, OuterId, Transform{});
        if (!nested) {
            return false;
        }

        const PrefabInstanceId ids[] = {nested.Value()};
        return save.Save(save.Input(ids), HolderId) &&
               AppliedDestroy(*save.side.world, *save.side.prefabs, nested.Value());
    }

    ObjectHandle Node(PrefabInstanceId id, const Guid& node) noexcept {
        auto found = FindPrefabNode(*save.side.prefabs, id, node);
        CHECK(found);
        return found ? found.Value() : ObjectHandle{};
    }

    // 중첩 N(FirstInstance) 안 노드다.
    ObjectHandle NestedNode(PrefabInstanceId id, const Guid& node) noexcept {
        const Guid path[] = {FirstInstance};
        auto found = FindPrefabNode(*save.side.prefabs, id, Span<const Guid>(path), node);
        CHECK(found);
        return found ? found.Value() : ObjectHandle{};
    }

    // 준비 입력을 sync fill로 채워 I를 모은다.
    bool Plan(bool variant = false) noexcept {
        const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(instance);
        if (record == nullptr) {
            return false;
        }

        prepare = PrefabApplyPlanInput{};
        prepare.variant = variant;
        return save.side.sync->FillCaptureInput(instance, *record, prepare.capture) &&
               PlanPrefabApply(*save.side.prefabs, instance, prepare, plan, &planIssues);
    }

    PrefabApplyInput Input(Span<const PrefabOverrideEntryRef> selection = {}) noexcept {
        PrefabApplyInput input;
        input.source = save.side.placements.Get();
        input.sync = save.side.sync.Get();
        input.instance = instance;
        input.prepare = &prepare;
        input.plan = &plan;
        input.selection = selection;
        input.scratch = scratch.placements.Get();
        input.scratchLevel = scratch.level;
        input.set = save.scene.set.Get();
        input.lock = &save.scene.lock;
        input.explicitOverrides = &marks;
        input.rebase.issues = true;
        input.rebase.before = true;
        return input;
    }

    // 모으고 올린다(selection이 비면 Applicable 전부).
    Result<void> Apply(PrefabApplyResult& result, Span<const PrefabOverrideEntryRef> selection = {},
                       bool variant = false, AssetDiagnostic* failure = nullptr) noexcept {
        if (!Plan(variant)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return ApplyPrefabInstance(save.scene.env.allocator, Input(selection), result, failure);
    }

    // id의 다음 수집 집합이다(sync fill 입력).
    bool Capture(PrefabInstanceId id, PrefabPlacement& out) noexcept {
        const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(id);
        PrefabPlacementCaptureInput input;
        return record != nullptr && save.side.sync->FillCaptureInput(id, *record, input) &&
               CapturePrefabPlacement(*save.side.prefabs, id, input, out);
    }

    // 지금 P의 contentRevision이다.
    ContentHash Revision(uint64 asset = OuterId) noexcept {
        const PrefabAsset* value = save.Asset(asset);
        CHECK(value != nullptr);
        return value != nullptr ? value->contentRevision : ContentHash{};
    }

    SaveScene save;
    EditorSide scratch;
    Authored nodes;
    Guid keeper;
    Guid doomed;
    PrefabInstanceId instance;
    PrefabInstanceId second;
    AppliedFill fill{};
    PrefabExplicitOverrides marks{save.scene.env.allocator};
    PrefabApplyPlanInput prepare;
    PrefabApplyPlan plan{save.scene.env.allocator};
    Array<PrefabOverrideIssue> planIssues{save.scene.env.allocator};
};

// P가 바뀌지 않았고 I가 그대로 살아 있는지 본다.
void CheckAppliedUnchanged(AppliedScene& scene, const Snapshot& before,
                           const PrefabApplyResult& result) noexcept {
    CHECK(scene.save.Take(OuterId) == before);
    CHECK(!result.saved);
    CHECK(!result.written);
    CHECK(result.rebased.IsEmpty());
    CHECK(scene.save.side.prefabs->FindInstance(scene.instance) != nullptr);
}

} // namespace

// 본문 값: keeper.value가 P' 원형 값이 되어 I2에 전파되고, I의 Instance 범위 값(probe
// instanceOnly)은 I에 남는다(I2는 원형 값 0).
TEST(PrefabApply_BodyValue) {
    AppliedScene scene("prefab-apply-body-value");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), EditedValue));
    const ObjectHandle probe = AppliedComponentOf<CommandProbeComponent>(
        scene.save.scene.env.allocator, world, scene.Node(scene.instance, scene.keeper));
    REQUIRE(world.With<CommandProbeComponent>(probe, [](CommandProbeComponent& value) noexcept {
        value.instanceOnly = InstanceOnlyValue;
    }));
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    CHECK(result.saved);
    CHECK(result.written);
    const PrefabInstanceId first = AppliedCurrent(result, scene.instance);
    const PrefabInstanceId other = AppliedCurrent(result, scene.second);
    CHECK(first == result.current);
    CHECK(AppliedValueOf(world, scene.Node(other, scene.keeper)) == EditedValue);
    CHECK(AppliedValueOf(world, scene.Node(first, scene.keeper)) == EditedValue);
    CHECK(AppliedInstanceOnlyOf(world, AppliedComponentOf<CommandProbeComponent>(
                                           scene.save.scene.env.allocator, world,
                                           scene.Node(first, scene.keeper))) == InstanceOnlyValue);
    CHECK(AppliedInstanceOnlyOf(world, AppliedComponentOf<CommandProbeComponent>(
                                           scene.save.scene.env.allocator, world,
                                           scene.Node(other, scene.keeper))) == 0);
}

// 본문 key: I keeper markers에 더한 key가 P'에 들어가 I2에 보인다.
TEST(PrefabApply_BodyKeys) {
    AppliedScene scene("prefab-apply-body-keys");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    REQUIRE(AppliedAddMarker(world, scene.Node(scene.instance, scene.keeper), AppliedMarker));
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    const PrefabInstanceId other = AppliedCurrent(result, scene.second);
    CHECK(AppliedHasMarker(world, scene.Node(other, scene.keeper), AppliedMarker));
}

// 본문 추가 Component: 같은 NodeGuid의 P' 노드가 되고, I는 흡수해 다음 수집에 추가 항목이 없다.
TEST(PrefabApply_BodyAddedComponentKeepsNodeGuid) {
    AppliedScene scene("prefab-apply-body-added-component");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    auto added = world.AddComponent<SaveComponent>(scene.Node(scene.instance, scene.keeper));
    REQUIRE(added);
    auto node = scene.save.side.sync->NodeGuid(added.Value());
    REQUIRE(node);
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    auto resolved = scene.save.Archetype(OuterId);
    REQUIRE(resolved);
    CHECK(resolved.Value().archetype->FindNode(node.Value()));
    const PrefabInstanceId other = AppliedCurrent(result, scene.second);
    CHECK(!AppliedComponentOf<SaveComponent>(scene.save.scene.env.allocator, world,
                                             scene.Node(other, scene.keeper))
               .IsNull());
    PrefabPlacement next(scene.save.scene.env.allocator);
    REQUIRE(scene.Capture(result.current, next));
    CHECK(next.overrides.added.IsEmpty());
}

// 본문 추가 Actor: 최상위 추가 Actor가 P' root가 되고 I·I2 모두 그 root를 가진다.
TEST(PrefabApply_BodyAddedActor) {
    AppliedScene scene("prefab-apply-body-added-actor");
    REQUIRE(scene.Build());
    scene.fill.roots[0] = scene.save.Spawn<SaveActor>();
    scene.fill.rootCount = 1;
    auto node = scene.save.side.sync->NodeGuid(scene.fill.roots[0]);
    REQUIRE(node);
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    scene.fill.rootCount = 0;
    auto resolved = scene.save.Archetype(OuterId);
    REQUIRE(resolved);
    CHECK(resolved.Value().archetype->FindNode(node.Value()));
    CHECK(!scene.Node(result.current, node.Value()).IsNull());
    CHECK(!scene.Node(AppliedCurrent(result, scene.second), node.Value()).IsNull());
    PrefabPlacement next(scene.save.scene.env.allocator);
    REQUIRE(scene.Capture(result.current, next));
    CHECK(next.overrides.added.IsEmpty());
}

// 본문 삭제: 지운 노드가 P'에서 빠지고 I의 삭제 항목이 다음 수집에서 빠진다(3.7절 목적 달성).
TEST(PrefabApply_BodyRemovedNode) {
    AppliedScene scene("prefab-apply-body-removed");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    REQUIRE(world.DestroyActor(scene.Node(scene.instance, scene.doomed)));
    REQUIRE(world.Settle());
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    auto resolved = scene.save.Archetype(OuterId);
    REQUIRE(resolved);
    CHECK(!resolved.Value().archetype->FindNode(scene.doomed));
    const PrefabInstanceId other = AppliedCurrent(result, scene.second);
    CHECK(!FindPrefabNode(*scene.save.side.prefabs, other, scene.doomed));
    PrefabPlacement next(scene.save.scene.env.allocator);
    REQUIRE(scene.Capture(result.current, next));
    CHECK(next.overrides.removed.IsEmpty());
}

// 고른 항목만: keeper.value만 고르면 삭제는 I에 남고 P'에는 doomed가 그대로다.
TEST(PrefabApply_SelectedEntriesOnly) {
    AppliedScene scene("prefab-apply-selected-only");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), EditedValue));
    REQUIRE(world.DestroyActor(scene.Node(scene.instance, scene.doomed)));
    REQUIRE(world.Settle());
    REQUIRE(scene.Plan());
    const usize value =
        AppliedValueAt(scene.plan.set, scene.keeper, FieldOf<PrefabOverrideActor>("value"));
    REQUIRE(value < scene.plan.set.values.Size());
    REQUIRE(!scene.plan.set.removed.IsEmpty());
    const PrefabOverrideEntryRef picked[] = {{Kind::Value, static_cast<uint32>(value)}};
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result, picked));
    const PrefabInstanceId other = AppliedCurrent(result, scene.second);
    CHECK(AppliedValueOf(world, scene.Node(other, scene.keeper)) == EditedValue);
    CHECK(FindPrefabNode(*scene.save.side.prefabs, other, scene.doomed));
    PrefabPlacement next(scene.save.scene.env.allocator);
    REQUIRE(scene.Capture(result.current, next));
    CHECK(next.overrides.removed.Size() == 1);
    CHECK(next.overrides.values.IsEmpty());
}

// 중첩 노드 값: N holder score가 P' nested[0].overrides에 들어가 I2 중첩 holder에 보인다.
TEST(PrefabApply_NestedNodeValueGoesToNestedOverrides) {
    AppliedScene scene("prefab-apply-nested-value");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    REQUIRE(SetScore(world, scene.NestedNode(scene.instance, scene.nodes.holder), NestedScore));
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    const PrefabAsset* asset = scene.save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    REQUIRE(asset->nested.Size() == 1);
    CHECK(!asset->nested[0].overrides.values.IsEmpty());
    const PrefabInstanceId other = AppliedCurrent(result, scene.second);
    CHECK(ScoreOf(world, scene.NestedNode(other, scene.nodes.holder)) == NestedScore);
}

// 본문 → 중첩 참조: 본문 추가 Component의 N 노드(O_N의 추가 part) 참조가 P' 행이 되고 I2에서도
// 그 노드를 가리킨다.
TEST(PrefabApply_BodyToNestedReference) {
    AppliedScene scene("prefab-apply-body-to-nested");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    auto added = world.AddComponent<SaveComponent>(scene.Node(scene.instance, scene.keeper));
    REQUIRE(added);
    const ObjectHandle part = scene.NestedNode(scene.instance, NestedPartNode);
    REQUIRE(AppliedLink(world, added.Value(), part));
    const usize rowsBefore = scene.save.Take(OuterId).crossReferences;
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    CHECK(scene.save.Take(OuterId).crossReferences == rowsBefore + 1);
    const PrefabInstanceId other = AppliedCurrent(result, scene.second);
    const ObjectHandle component = AppliedComponentOf<SaveComponent>(
        scene.save.scene.env.allocator, world, scene.Node(other, scene.keeper));
    REQUIRE(!component.IsNull());
    auto sibling = world.With<SaveComponent>(
        component, [](SaveComponent& value) noexcept { return value.sibling.Handle(); });
    REQUIRE(sibling);
    CHECK(sibling.Value() == scene.NestedNode(other, NestedPartNode));
}

// 새 중첩 배치: I가 더한 중첩 G가 P'의 새 중첩 배치가 되고 I는 G를 흡수한다(다음 수집에
// NestedInstance가 없다). I2에도 G가 있다.
TEST(PrefabApply_SessionNestedAddedNested) {
    AppliedScene scene("prefab-apply-added-nested");
    REQUIRE(scene.Build(true));
    World& world = *scene.save.side.world;
    auto extra = LayerNodeOf(*scene.save.side.prefabs, scene.instance, scene.nodes.extra);
    REQUIRE(extra);
    REQUIRE(SetScore(world, extra.Value(), LayerScore));
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    const PrefabAsset* asset = scene.save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    CHECK(asset->nested.Size() == 2);
    const PrefabInstanceId other = AppliedCurrent(result, scene.second);
    auto otherExtra = LayerNodeOf(*scene.save.side.prefabs, other, scene.nodes.extra);
    REQUIRE(otherExtra);
    CHECK(ScoreOf(world, otherExtra.Value()) == LayerScore);
    PrefabPlacement next(scene.save.scene.env.allocator);
    REQUIRE(scene.Capture(result.current, next));
    CHECK(AppliedNestedCount(next.overrides) == 0);
}

// 추가 중첩 흡수(19-Pf7c2Apply): 같은 층 G를 같은 transform으로 가진 다른 인스턴스도 흡수해 다음
// 수집에 NestedInstance가 없다. transform이 다르면 흡수하지 않아 전파가 InvalidArgument로 실패하고
// Apply가 그 오류를 돌려준다(저장은 끝났다).
TEST(PrefabApply_NestedAbsorbNeedsSamePlacement) {
    AppliedScene scene("prefab-apply-absorb-placement");
    REQUIRE(scene.Build(true));
    Allocator& allocator = scene.save.scene.env.allocator;
    auto same = PlaceLayered(scene.save, SameLayerInstance, OuterId, At(0.0, 0.0, SecondY));
    PrefabOverrideSet moved(allocator);
    Transform shifted = LayerAt();
    shifted.translation.x += FirstX;
    AddNestedNode(moved, LayerNode, DuoId, shifted);
    auto other = scene.save.Place(MovedLayerInstance, OuterId, At(0.0, 0.0, -SecondY), &moved);
    PrefabOverrideSet swapped(allocator);
    AddNestedNode(swapped, LayerNode, PairId, LayerAt());
    auto foreign =
        scene.save.Place(OtherPrefabLayerInstance, OuterId, At(SecondY, 0.0, 0.0), &swapped);
    REQUIRE(same && other && foreign);
    PrefabApplyResult result(allocator);
    CHECK(ErrorOf(scene.Apply(result)) == ErrorCode::InvalidArgument);
    CHECK(result.saved);
    const PrefabAsset* asset = scene.save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    CHECK(asset->nested.Size() == 2);
    const PrefabRebaseResult* own = AppliedElement(result, scene.instance);
    const PrefabRebaseResult* absorbed = AppliedElement(result, same.Value());
    const PrefabRebaseResult* rejected = AppliedElement(result, other.Value());
    const PrefabRebaseResult* mismatched = AppliedElement(result, foreign.Value());
    REQUIRE(own != nullptr && absorbed != nullptr && rejected != nullptr && mismatched != nullptr);
    CHECK(own->rebased);
    CHECK(absorbed->rebased);
    CHECK(!absorbed->inPlace);
    CHECK(rejected->error == ErrorCode::InvalidArgument);
    CHECK(mismatched->error == ErrorCode::InvalidArgument);
    // 바꾸기 전 상태는 G를 담은 S와 옛 층 원형이다(undo가 층 인스턴스로 되살린다).
    CHECK(AppliedNestedCount(absorbed->before.placement.overrides) == 1);
    REQUIRE(absorbed->before.archetype.Get() != nullptr);
    CHECK(absorbed->before.archetype->LayeredNested().Size() == 1);
    PrefabPlacement next(allocator);
    REQUIRE(scene.Capture(absorbed->current, next));
    CHECK(AppliedNestedCount(next.overrides) == 0);
    REQUIRE(scene.Capture(own->current, next));
    CHECK(AppliedNestedCount(next.overrides) == 0);
}

// 흡수 인스턴스의 층 노드 아래 추가 Component는 전파 뒤에도 같은 NodeGuid로 P' 중첩 노드 아래에
// 있고, 흡수하지 않은 둘째 층 G2는 남는다(일부 흡수 — 다음 수집은 G2 NestedInstance 하나다).
TEST(PrefabApply_NestedAbsorbKeepsLayerNodes) {
    AppliedScene scene("prefab-apply-absorb-layer-nodes");
    REQUIRE(scene.Build(true));
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    PrefabOverrideSet layers(allocator);
    AddNestedNode(layers, LayerNode, DuoId, LayerAt());
    AddNestedNode(layers, KeptLayerNode, DuoId, At(-FirstX, SecondY, 0.0));
    auto placed = scene.save.Place(SameLayerInstance, OuterId, At(0.0, 0.0, SecondY), &layers);
    REQUIRE(placed);
    auto extra = LayerNodeOf(*scene.save.side.prefabs, placed.Value(), scene.nodes.extra);
    REQUIRE(extra);
    REQUIRE(world.AddComponent<SaveComponent>(extra.Value()));
    // 추가 Component의 NodeGuid다(부모가 층 [G] extra인 추가 Object).
    auto addedUnderLayer = [&](const PrefabOverrideSet& set) noexcept {
        for (usize index = 0; index < set.added.Size(); ++index) {
            const PrefabAddedNode& node = set.added[index];
            if (node.kind != PrefabAddedNodeKind::Object || node.parent == 0) {
                continue;
            }

            const PrefabNodeAddress& parent = set.addresses[node.parent - 1];
            if (parent.instancePath.Size() == 1 && parent.instancePath[0] == LayerNode &&
                parent.node == scene.nodes.extra) {
                return set.addresses[set.archetypeNodes + index].node;
            }
        }

        return Guid{};
    };
    PrefabPlacement before(allocator);
    REQUIRE(scene.Capture(placed.Value(), before));
    const Guid component = addedUnderLayer(before.overrides);
    REQUIRE(!(component == Guid{}));
    CHECK(AppliedNestedCount(before.overrides) == 2);

    PrefabApplyResult result(allocator);
    REQUIRE(scene.Apply(result));
    const PrefabRebaseResult* absorbed = AppliedElement(result, placed.Value());
    REQUIRE(absorbed != nullptr);
    CHECK(absorbed->rebased);
    PrefabPlacement next(allocator);
    REQUIRE(scene.Capture(absorbed->current, next));
    CHECK(addedUnderLayer(next.overrides) == component);
    REQUIRE(AppliedNestedCount(next.overrides) == 1);
    for (usize index = 0; index < next.overrides.added.Size(); ++index) {
        if (next.overrides.added[index].kind == PrefabAddedNodeKind::NestedInstance) {
            CHECK(next.overrides.addresses[next.overrides.archetypeNodes + index].node ==
                  KeptLayerNode);
        }
    }

    const PrefabInstanceRecord* record = scene.save.side.prefabs->FindInstance(absorbed->current);
    REQUIRE(record != nullptr);
    REQUIRE(record->archetype->LayeredNested().Size() == 1);
    CHECK(record->archetype->LayeredNested()[0].node == KeptLayerNode);
    // 층 [G] 노드는 이제 P' 중첩 노드다(같은 주소로 찾는다).
    CHECK(LayerNodeOf(*scene.save.side.prefabs, absorbed->current, scene.nodes.extra));
}

// 명시 표지: 올린 값·key의 표지가 지워지고, 고르지 않은 key 표지와 Instance 범위 표지는 남는다.
TEST(PrefabApply_ExplicitMarksCleared) {
    AppliedScene scene("prefab-apply-marks");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    const ObjectHandle keeper = scene.Node(scene.instance, scene.keeper);
    REQUIRE(AppliedSetValue(world, keeper, EditedValue));
    REQUIRE(AppliedAddMarker(world, keeper, AppliedMarker));
    REQUIRE(AppliedAddMarker(world, keeper, KeptMarker));
    const ObjectHandle probe =
        AppliedComponentOf<CommandProbeComponent>(scene.save.scene.env.allocator, world, keeper);
    REQUIRE(world.With<CommandProbeComponent>(probe, [](CommandProbeComponent& value) noexcept {
        value.instanceOnly = InstanceOnlyValue;
    }));

    auto lease = scene.save.scene.env.types.Acquire(GeneratedType<PrefabOverrideActor>::Id());
    auto probeLease =
        scene.save.scene.env.types.Acquire(GeneratedType<CommandProbeComponent>::Id());
    REQUIRE(lease);
    REQUIRE(probeLease);
    const Guid valueField = FieldOf<PrefabOverrideActor>("value");
    const Guid markersField = FieldOf<PrefabOverrideActor>("markers");
    const Guid scopeField = FieldOf<CommandProbeComponent>("instanceOnly");
    const PathStep valuePath[] = {{valueField, 0, PathSelector::None}};
    const PathStep scopePath[] = {{scopeField, 0, PathSelector::None}};
    const Array<uint8> applied = AppliedKey(allocator, AppliedMarker);
    const Array<uint8> kept = AppliedKey(allocator, KeptMarker);
    REQUIRE(scene.marks.Add(PrefabNodeRef(scene.keeper), lease.Value(), valuePath));
    REQUIRE(scene.marks.AddKey(PrefabNodeRef(scene.keeper), lease.Value(), markersField,
                               PathKey{ValueKind::UInt32, applied.View()}));
    REQUIRE(scene.marks.AddKey(PrefabNodeRef(scene.keeper), lease.Value(), markersField,
                               PathKey{ValueKind::UInt32, kept.View()}));
    REQUIRE(scene.marks.Add(PrefabNodeRef(ProbeNode), probeLease.Value(), scopePath));

    REQUIRE(scene.Plan());
    const usize value = AppliedValueAt(scene.plan.set, scene.keeper, valueField);
    const usize key = AppliedKeyAt(scene.plan.set, applied.View());
    REQUIRE(value < scene.plan.set.values.Size());
    REQUIRE(key < scene.plan.set.keys.Size());
    const PrefabOverrideEntryRef picked[] = {{Kind::Value, static_cast<uint32>(value)},
                                             {Kind::Key, static_cast<uint32>(key)}};
    PrefabApplyResult result(allocator);
    REQUIRE(scene.Apply(result, picked));

    const Guid valueUnit[] = {valueField};
    const Guid scopeUnit[] = {scopeField};
    const OverrideSet* units = scene.marks.Units(PrefabNodeRef(scene.keeper));
    CHECK((units == nullptr || !units->Contains(Span<const Guid>(valueUnit))));
    const Span<const PrefabExplicitKey> keys = scene.marks.Keys(PrefabNodeRef(scene.keeper));
    REQUIRE(keys.Size() == 1);
    CHECK(keys[0].key.Size() == kept.Size());
    CHECK(memcmp(keys[0].key.Data(), kept.Data(), kept.Size()) == 0);
    const OverrideSet* scope = scene.marks.Units(PrefabNodeRef(ProbeNode));
    REQUIRE(scope != nullptr);
    CHECK(scope->Contains(Span<const Guid>(scopeUnit)));
}

// 모두 올린 뒤 I의 다음 수집은 Instance 범위 항목만 담는다.
TEST(PrefabApply_SourceInstanceCollectsEmpty) {
    AppliedScene scene("prefab-apply-collects-empty");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    const ObjectHandle keeper = scene.Node(scene.instance, scene.keeper);
    REQUIRE(AppliedSetValue(world, keeper, EditedValue));
    REQUIRE(AppliedAddMarker(world, keeper, AppliedMarker));
    REQUIRE(world.AddComponent<SaveComponent>(keeper));
    REQUIRE(world.With<CommandProbeComponent>(
        AppliedComponentOf<CommandProbeComponent>(scene.save.scene.env.allocator, world, keeper),
        [](CommandProbeComponent& value) noexcept { value.instanceOnly = InstanceOnlyValue; }));
    REQUIRE(world.DestroyActor(scene.Node(scene.instance, scene.doomed)));
    REQUIRE(world.Settle());
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    PrefabPlacement next(scene.save.scene.env.allocator);
    REQUIRE(scene.Capture(result.current, next));
    REQUIRE(next.overrides.values.Size() == 1);
    CHECK(next.overrides.values[0].path[0] == FieldOf<CommandProbeComponent>("instanceOnly"));
    CHECK(next.overrides.keys.IsEmpty());
    CHECK(next.overrides.added.IsEmpty());
    CHECK(next.overrides.removed.IsEmpty());
}

// 올릴 것 없음: Instance 범위 값만 있으면 성공이고 P byte가 그대로다.
TEST(PrefabApply_NothingToApply) {
    AppliedScene scene("prefab-apply-nothing");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    REQUIRE(world.With<CommandProbeComponent>(
        AppliedComponentOf<CommandProbeComponent>(scene.save.scene.env.allocator, world,
                                                  scene.Node(scene.instance, scene.keeper)),
        [](CommandProbeComponent& value) noexcept { value.instanceOnly = InstanceOnlyValue; }));
    const Snapshot before = scene.save.Take(OuterId);
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    CheckAppliedUnchanged(scene, before, result);
    CHECK(result.current == scene.instance);
}

// 열린 편집기: openAssets에 P가 있거나 원 World 세션이 P를 열었으면 Unsupported이고 P·I 그대로다.
TEST(PrefabApply_OpenSessionRejected) {
    AppliedScene scene("prefab-apply-open-session");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), EditedValue));
    REQUIRE(scene.Plan());
    const Snapshot before = scene.save.Take(OuterId);
    const AssetId open[] = {FixedId(OuterId)};
    PrefabApplyInput input = scene.Input();
    input.openAssets = open;
    PrefabApplyResult result(allocator);
    CHECK(ErrorOf(ApplyPrefabInstance(allocator, input, result)) == ErrorCode::Unsupported);
    CheckAppliedUnchanged(scene, before, result);

    PrefabEditSession session(allocator);
    PrefabEditOpenInput opening;
    opening.set = scene.save.scene.set.Get();
    opening.placements = scene.save.side.placements.Get();
    opening.asset = FixedId(OuterId);
    opening.level = scene.save.side.level;
    REQUIRE(OpenPrefabAssetForEditing(opening, session));
    PrefabEditSession* sessions[] = {&session};
    input = scene.Input();
    input.sessions = sessions;
    CHECK(ErrorOf(ApplyPrefabInstance(allocator, input, result)) == ErrorCode::Unsupported);
    CheckAppliedUnchanged(scene, before, result);
}

// plan 불일치: plan 뒤 I 값을 바꾸면 InvalidArgument, I를 지우면 실패이고 P는 그대로다.
TEST(PrefabApply_PlanMismatchRejected) {
    AppliedScene scene("prefab-apply-plan-mismatch");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    const ObjectHandle keeper = scene.Node(scene.instance, scene.keeper);
    REQUIRE(AppliedSetValue(world, keeper, EditedValue));
    REQUIRE(scene.Plan());
    REQUIRE(AppliedSetValue(world, keeper, SecondValue));
    const Snapshot before = scene.save.Take(OuterId);
    PrefabApplyResult result(allocator);
    CHECK(ErrorOf(ApplyPrefabInstance(allocator, scene.Input(), result)) ==
          ErrorCode::InvalidArgument);
    CheckAppliedUnchanged(scene, before, result);

    REQUIRE(scene.Plan());
    REQUIRE(AppliedDestroy(world, *scene.save.side.prefabs, scene.instance));
    CHECK(ErrorOf(ApplyPrefabInstance(allocator, scene.Input(), result)) != ErrorCode::None);
    CHECK(scene.save.Take(OuterId) == before);
    CHECK(!result.written);
}

// 입력 검사: 분기마다 InvalidArgument이고 P·I 그대로다.
TEST(PrefabApply_InputRejected) {
    AppliedScene scene("prefab-apply-input");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), EditedValue));
    REQUIRE(scene.Plan());
    const Snapshot before = scene.save.Take(OuterId);
    PrefabApplyResult result(allocator);
    auto rejected = [&](const PrefabApplyInput& input, const char* label) noexcept {
        const ErrorCode error = ErrorOf(ApplyPrefabInstance(allocator, input, result));
        CHECK(error == ErrorCode::InvalidArgument);
        CheckAppliedUnchanged(scene, before, result);
        (void)label;
    };

    PrefabApplyInput input = scene.Input();
    input.plan = nullptr;
    rejected(input, "null plan");
    input = scene.Input();
    input.scratch = scene.save.side.placements.Get();
    rejected(input, "scratch is source");
    input = scene.Input();
    input.sync = scene.scratch.sync.Get();
    rejected(input, "sync of another world");
    PrefabEditSession* nullSessions[] = {nullptr};
    input = scene.Input();
    input.sessions = nullSessions;
    rejected(input, "null session");
    PrefabExplicitOverrides otherMarks(allocator);
    input = scene.Input();
    input.explicitOverrides = &otherMarks;
    rejected(input, "marks differ");
    input = scene.Input();
    input.sync = nullptr;
    rejected(input, "instance not rebased");
    EditorSide tryout(scene.save.scene);
    REQUIRE(tryout.Start(TryoutSalt, false, WorldKind::Tryout));
    input = scene.Input();
    input.scratch = tryout.placements.Get();
    rejected(input, "scratch not an editor world");
}

// 열기 실패: 적용 World에 P 편집 세션이 이미 있으면 열기가 AlreadyExists이고 P·I 그대로다.
TEST(PrefabApply_FailureLeavesAssetAndInstance) {
    AppliedScene scene("prefab-apply-open-failure");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), EditedValue));
    PrefabEditSession occupied(allocator);
    PrefabEditOpenInput opening;
    opening.set = scene.save.scene.set.Get();
    opening.placements = scene.scratch.placements.Get();
    opening.asset = FixedId(OuterId);
    opening.level = scene.scratch.level;
    REQUIRE(OpenPrefabAssetForEditing(opening, occupied));
    const Snapshot before = scene.save.Take(OuterId);
    PrefabApplyResult result(allocator);
    CHECK(ErrorOf(scene.Apply(result)) == ErrorCode::AlreadyExists);
    CheckAppliedUnchanged(scene, before, result);
    CHECK(AppliedValueOf(world, scene.Node(scene.instance, scene.keeper)) == EditedValue);
}

// 저장 뒤 전파 실패: 원 World 세션 인스턴스의 fill이 실패하면 저장은 남고(saved) 그 원소 오류를
// 돌려준다. I는 전파된다.
TEST(PrefabApply_SaveThenRebaseFailureReported) {
    AppliedScene scene("prefab-apply-rebase-failure");
    REQUIRE(scene.Build());
    REQUIRE(scene.AuthorHolder());
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    PrefabEditSession holder(allocator);
    PrefabEditOpenInput opening;
    opening.set = scene.save.scene.set.Get();
    opening.placements = scene.save.side.placements.Get();
    opening.asset = FixedId(HolderId);
    opening.level = scene.save.side.level;
    REQUIRE(OpenPrefabAssetForEditing(opening, holder));
    REQUIRE(holder.Nested().Size() == 1);
    const PrefabInstanceId held = holder.Nested()[0];
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), EditedValue));
    REQUIRE(scene.Plan());
    PrefabEditSession* sessions[] = {&holder};
    PrefabApplyInput input = scene.Input();
    input.sessions = sessions;
    input.sessionInputs.fill = &AppliedFailingSessionFill;
    PrefabApplyResult result(allocator);
    CHECK(ErrorOf(ApplyPrefabInstance(allocator, input, result)) == ErrorCode::Unsupported);
    CHECK(result.saved);
    CHECK(result.written);
    const PrefabRebaseResult* failed = AppliedElement(result, held);
    REQUIRE(failed != nullptr);
    CHECK(failed->error == ErrorCode::Unsupported);
    const PrefabRebaseResult* own = AppliedElement(result, scene.instance);
    REQUIRE(own != nullptr);
    CHECK(own->rebased);
    CHECK(AppliedValueOf(world, scene.Node(AppliedCurrent(result, scene.second), scene.keeper)) ==
          EditedValue);
}

// 순환: P를 품은 Q를 G로 더해 올리면 저장이 PrefabCycle로 거부하고 P·I가 그대로다.
TEST(PrefabApply_NestedCycleRejected) {
    AppliedScene scene("prefab-apply-cycle");
    REQUIRE(scene.save.ready && AuthorPairAndDuo(scene.save, scene.nodes) && scene.AuthorOuter());
    REQUIRE(scene.AuthorHolder());
    PrefabOverrideSet set(scene.save.scene.env.allocator);
    AddNestedNode(set, LayerNode, HolderId, LayerAt());
    auto placed = scene.save.Place(SecondInstance, OuterId, At(0.0, SecondY, 0.0), &set);
    REQUIRE(placed);
    scene.instance = placed.Value();
    REQUIRE(scene.StartScratch());
    const Snapshot before = scene.save.Take(OuterId);
    PrefabApplyResult result(scene.save.scene.env.allocator);
    AssetDiagnostic failure;
    CHECK(ErrorOf(scene.Apply(result, {}, false, &failure)) == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::PrefabCycle);
    CheckAppliedUnchanged(scene, before, result);
    // 적용 World는 비었다(같은 적용 World로 다시 열 수 있다).
    PrefabEditSession again(scene.save.scene.env.allocator);
    PrefabEditOpenInput opening;
    opening.set = scene.save.scene.set.Get();
    opening.placements = scene.scratch.placements.Get();
    opening.asset = FixedId(OuterId);
    opening.level = scene.scratch.level;
    CHECK(OpenPrefabAssetForEditing(opening, again));
}

// 같은 적용 World로 Apply를 두 번 한다.
TEST(PrefabApply_ScratchReusable) {
    AppliedScene scene("prefab-apply-scratch-reuse");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), EditedValue));
    PrefabApplyResult first(allocator);
    REQUIRE(scene.Apply(first));
    scene.instance = first.current;
    scene.second = AppliedCurrent(first, scene.second);
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), SecondValue));
    PrefabApplyResult again(allocator);
    REQUIRE(scene.Apply(again));
    CHECK(AppliedValueOf(world, scene.Node(AppliedCurrent(again, scene.second), scene.keeper)) ==
          SecondValue);
}

// 세션 인스턴스: sync 없이 원 World 세션 Q의 중첩 Outer 인스턴스에서 올린다.
TEST(PrefabApply_SessionInstance) {
    AppliedScene scene("prefab-apply-session-instance");
    REQUIRE(scene.Build());
    REQUIRE(scene.AuthorHolder());
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    PrefabEditSession holder(allocator);
    PrefabEditOpenInput opening;
    opening.set = scene.save.scene.set.Get();
    opening.placements = scene.save.side.placements.Get();
    opening.asset = FixedId(HolderId);
    opening.level = scene.save.side.level;
    REQUIRE(OpenPrefabAssetForEditing(opening, holder));
    REQUIRE(holder.Nested().Size() == 1);
    scene.instance = holder.Nested()[0];
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), EditedValue));
    scene.prepare = PrefabApplyPlanInput{};
    scene.prepare.capture.guids = holder.Guids();
    REQUIRE(PlanPrefabApply(*scene.save.side.prefabs, scene.instance, scene.prepare, scene.plan));
    PrefabEditSession* sessions[] = {&holder};
    PrefabApplyInput input = scene.Input();
    input.sync = nullptr;
    input.sessions = sessions;
    input.explicitOverrides = nullptr;
    PrefabApplyResult result(allocator);
    REQUIRE(ApplyPrefabInstance(allocator, input, result));
    CHECK(result.saved);
    REQUIRE(holder.Nested().Size() == 1);
    CHECK(holder.Nested()[0] == result.current);
    CHECK(AppliedValueOf(world, scene.Node(result.current, scene.keeper)) == EditedValue);
    PrefabPlacement next(allocator);
    PrefabPlacementCaptureInput capture;
    capture.guids = holder.Guids();
    REQUIRE(CapturePrefabPlacement(*scene.save.side.prefabs, result.current, capture, next));
    CHECK(next.overrides.values.IsEmpty());
}

// undo 재료: previousRevision이 옛 contentRevision이고, before 선택이면 I 원소 before가 차며,
// current가 그 원소의 current다.
TEST(PrefabApply_UndoMaterial) {
    AppliedScene scene("prefab-apply-undo");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), EditedValue));
    const ContentHash old = scene.Revision();
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result));
    REQUIRE(result.saves.Size() == 1);
    CHECK(result.saves[0].asset == FixedId(OuterId));
    CHECK(result.saves[0].previousRevision == old);
    CHECK(result.saves[0].saved && result.saves[0].written);
    CHECK(scene.Revision() != old);
    const PrefabRebaseResult* own = AppliedElement(result, scene.instance);
    REQUIRE(own != nullptr);
    CHECK(own->current == result.current);
    CHECK(own->before.archetype.Get() != nullptr);
    CHECK(own->before.archetype.Get() != nullptr &&
          own->before.archetype->ResolvedRevision() == scene.plan.resolvedRevision);
}

// 중첩 층으로 간 추가 Component(19-Pf7c2Apply PF7c2c2): 레벨 Actor의 SoftEntityId(소유 Actor
// Entity·이름)가 가리키면 전파 뒤에도 다시 spawn한 그 Component로 풀린다. 전파 진단은 흡수이고
// 주소 바뀜은 없다(비Actor). 그 노드의 옛 명시 표지가 지워진다.
TEST(PrefabApply_NestedAddedKeepsSoftReference) {
    AppliedScene scene("prefab-apply-nested-added");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    const ObjectHandle level = scene.save.side.level;
    auto added =
        world.AddComponent<SaveComponent>(scene.NestedNode(scene.instance, scene.nodes.holder));
    REQUIRE(added);
    auto node = scene.save.side.sync->NodeGuid(added.Value());
    REQUIRE(node);
    auto lease = scene.save.scene.env.types.Acquire(GeneratedType<SaveComponent>::Id());
    REQUIRE(lease);
    const PathStep valuesPath[] = {{FieldOf<SaveComponent>("values"), 0, PathSelector::None}};
    REQUIRE(scene.marks.Add(PrefabNodeRef(node.Value()), lease.Value(), valuesPath));
    const ObjectHandle referrer = scene.save.Spawn<SaveActor>();
    REQUIRE(!referrer.IsNull());
    auto ref = world.MakeEntityRef(allocator, added.Value(), level);
    REQUIRE(ref);
    CHECK(!ref.Value().subPath.IsEmpty());
    REQUIRE(world.With<SaveActor>(
        referrer, [&](SaveActor& value) noexcept { CHECK(value.target.Assign(ref.Value())); }));
    CHECK(world.Resolve(ref.Value(), level) == added.Value());

    PrefabApplyResult result(allocator);
    REQUIRE(scene.Apply(result));
    const PrefabAsset* asset = scene.save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    REQUIRE(asset->nested.Size() == 1);
    CHECK(AppliedAddedAt(asset->nested[0].overrides, node.Value()) <
          asset->nested[0].overrides.added.Size());
    const PrefabRebaseResult* own = AppliedElement(result, scene.instance);
    REQUIRE(own != nullptr);
    CHECK(own->rebased);
    CHECK(AppliedHasIssue(own->issues.View(), AssetDiagnosticCode::PrefabAddedNodeAbsorbed));
    CHECK(!AppliedHasIssue(own->issues.View(), AssetDiagnosticCode::PrefabAddedNodeAddressChanged));
    CHECK(scene.marks.Units(PrefabNodeRef(node.Value())) == nullptr);

    // 저장한 참조 값은 그대로이고, 다시 spawn한 Component(원형 노드 ([N], X))로 풀린다.
    const Guid path[] = {FirstInstance};
    auto moved = FindPrefabNode(*scene.save.side.prefabs, own->current, Span<const Guid>(path),
                                node.Value());
    REQUIRE(moved);
    EntityRef held(allocator);
    REQUIRE(world.With<SaveActor>(referrer, [&](SaveActor& value) noexcept {
        held.entity = value.target.entity;
        CHECK(held.subPath.TryAssign(value.target.subPath.View()));
    }));
    CHECK(held.entity == ref.Value().entity);
    CHECK(world.Resolve(held, level) == moved.Value());
}

// 고르기 오류: 고른 추가 Component가 External 추가 Actor를 끌어오면 그 오류이고 P·I 그대로다.
TEST(PrefabApply_SelectionErrorKeepsState) {
    AppliedScene scene("prefab-apply-selection-error");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    const ObjectHandle outsider = scene.save.Spawn<SaveActor>();
    const ObjectHandle root = scene.save.Spawn<SaveActor>();
    REQUIRE(world.With<SaveActor>(
        root, [&](SaveActor& value) noexcept { value.target.entity = EntityOf(world, outsider); }));
    auto child = world.AddComponent<SaveComponent>(root);
    REQUIRE(child);
    scene.fill.roots[0] = root;
    scene.fill.rootCount = 1;
    auto node = scene.save.side.sync->NodeGuid(child.Value());
    REQUIRE(node);
    REQUIRE(scene.Plan());
    const usize entry = AppliedAddedAt(scene.plan.set, node.Value());
    REQUIRE(entry < scene.plan.set.added.Size());
    const PrefabOverrideEntryRef picked[] = {{Kind::Added, static_cast<uint32>(entry)}};
    const Snapshot before = scene.save.Take(OuterId);
    PrefabApplyResult result(scene.save.scene.env.allocator);
    CHECK(ErrorOf(ApplyPrefabInstance(scene.save.scene.env.allocator, scene.Input(picked),
                                      result)) == ErrorCode::InvalidArgument);
    CheckAppliedUnchanged(scene, before, result);
    CHECK(AppliedHasIssue(result.issues.View(), AssetDiagnosticCode::PrefabApplySkipped));
}

// 디스크 저장만 실패: 메모리 P는 바뀌어(written) I2가 새 원형으로 전파되고 저장 오류를 돌려준다.
TEST(PrefabApply_DiskFailureStillRebases) {
    AppliedScene scene("prefab-apply-disk-failure");
    REQUIRE(scene.Build());
    World& world = *scene.save.side.world;
    REQUIRE(AppliedSetValue(world, scene.Node(scene.instance, scene.keeper), EditedValue));
    auto& files = scene.save.scene.project.files;
    REQUIRE(scene.Plan());
    files.faults.failWriteCall = files.WriteCalls() + 1;
    PrefabApplyResult result(scene.save.scene.env.allocator);
    const ErrorCode error =
        ErrorOf(ApplyPrefabInstance(scene.save.scene.env.allocator, scene.Input(), result));
    files.faults.failWriteCall = 0;
    CHECK(error != ErrorCode::None);
    CHECK(!result.saved);
    CHECK(result.written);
    const PrefabRebaseResult* own = AppliedElement(result, scene.instance);
    REQUIRE(own != nullptr);
    CHECK(own->rebased);
    CHECK(AppliedValueOf(world, scene.Node(AppliedCurrent(result, scene.second), scene.keeper)) ==
          EditedValue);
}

namespace {

// variant V(Pair 기준 — holder score)와 그 인스턴스 I·I2다.
bool AppliedBuildVariant(AppliedScene& scene) noexcept {
    SaveScene& save = scene.save;
    if (!save.ready || !AuthorPairAndDuo(save, scene.nodes) ||
        !save.NewPrefab(VariantId, VariantPath)) {
        return false;
    }

    World& world = *save.side.world;
    auto edit = save.Place(PrefabVariantEditGuid(FixedId(VariantId)), PairId, Transform{});
    if (!edit) {
        return false;
    }

    auto holder = FindPrefabNode(*save.side.prefabs, edit.Value(), scene.nodes.holder);
    if (!holder || !SetScore(world, holder.Value(), VariantScore) ||
        !save.Save(VariantInput(save, edit.Value()), VariantId) ||
        !AppliedDestroy(world, *save.side.prefabs, edit.Value()) ||
        !scene.ResetSync(save.scene.env.allocator)) {
        return false;
    }

    auto placed = save.Place(SecondInstance, VariantId, At(0.0, SecondY, 0.0));
    auto other = save.Place(ThirdInstance, VariantId, At(0.0, -SecondY, 0.0));
    if (!placed || !other) {
        return false;
    }

    scene.instance = placed.Value();
    scene.second = other.Value();
    return scene.StartScratch();
}

} // namespace

// variant: V 인스턴스의 target score가 V overrides에 병합되어 I2에 보이고 V의 holder score가
// 남는다.
TEST(PrefabApply_VariantMerges) {
    AppliedScene scene("prefab-apply-variant");
    REQUIRE(AppliedBuildVariant(scene));
    World& world = *scene.save.side.world;
    REQUIRE(SetScore(world, scene.Node(scene.instance, scene.nodes.target), BodyScore));
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result, {}, true));
    CHECK(result.saved);
    const PrefabAsset* asset = scene.save.Asset(VariantId);
    REQUIRE(asset != nullptr);
    CHECK(asset->overrides.values.Size() == 2);
    const PrefabInstanceId other = AppliedCurrent(result, scene.second);
    CHECK(ScoreOf(world, scene.Node(other, scene.nodes.target)) == BodyScore);
    CHECK(ScoreOf(world, scene.Node(other, scene.nodes.holder)) == VariantScore);
}

// variant: 올릴 것 없음은 성공·P 그대로이고, plan 뒤 I가 바뀌면 거부한다.
TEST(PrefabApply_VariantNothingOrChanged) {
    AppliedScene scene("prefab-apply-variant-nothing");
    REQUIRE(AppliedBuildVariant(scene));
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    const Snapshot before = scene.save.Take(VariantId);
    PrefabApplyResult result(allocator);
    REQUIRE(scene.Apply(result, {}, true));
    CHECK(scene.save.Take(VariantId) == before);
    CHECK(!result.written);

    REQUIRE(SetScore(world, scene.Node(scene.instance, scene.nodes.target), BodyScore));
    REQUIRE(scene.Plan(true));
    REQUIRE(SetScore(world, scene.Node(scene.instance, scene.nodes.target), NestedScore));
    CHECK(ErrorOf(ApplyPrefabInstance(allocator, scene.Input(), result)) ==
          ErrorCode::InvalidArgument);
    CHECK(scene.save.Take(VariantId) == before);
    CHECK(!result.written);
}

} // namespace rocks::prefab_placement_test::apply_finish_file
