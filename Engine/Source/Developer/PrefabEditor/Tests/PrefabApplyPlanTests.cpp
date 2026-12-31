#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Memory/SystemAllocator.h>
#include <PrefabEditor/PrefabApplyLayers.h>
#include <PrefabEditor/PrefabApplyPlan.h>
#include <TestSupport/Test.h>
#include <WorldTestFixtures/CommandFixture.generated.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include "PrefabOverrideTestScene.h"

// Apply 준비 분류·고르기 닫힘 시험이다(Docs/Design/Prefab/18-Pf7c1Plan.ko.md 16.29.10절 PF7c1):
// 추적 인스턴스의 항목을 InstanceScope·Placement·Carried·External·Applicable로 가르고, 고른 항목을
// 추가 노드 부분 트리·조상·참조까지 닫는다. 교차 층 분류는 PrefabApplyLayerTests.cpp다.
namespace rocks::prefab_override_test::apply_plan_file {

using world_fixture::CommandProbeComponent;
using world_fixture::PrefabEventComponent;
using world_fixture::PrefabOverrideActor;
using world_fixture::SaveActor;
using world_fixture::SubobjectActor;

namespace {

using Kind = PrefabOverrideEntryKind;

// 시험 값이다.
constexpr int32 EditedValue = 6;
constexpr int32 InstanceOnlyValue = 5;
constexpr double TickInterval = 0.5;
constexpr double MovedHeight = 70.0;
// 추적 spawn 인스턴스 Guid다.
constexpr Guid FirstInstance{0x41504c49ull, 1};
constexpr Guid SecondInstance{0x41504c49ull, 2};
// 원형 노드 NodeGuid다(GuidLess 순).
constexpr Guid LowNode{0x41504c4eull, 1};
constexpr Guid HighNode{0x41504c4eull, 2};
constexpr Guid ProbeNode{0x41504c4eull, 3};
// 추가 노드 NodeGuid다.
constexpr Guid ExtraNode{0x41504c41ull, 1};
constexpr Guid ExtraChildNode{0x41504c41ull, 2};
// 범위 밖 항목 위치다.
constexpr uint32 OutOfRange = 99;

ObjectHandle AuthorAt(CollectScene& scene, Guid node) noexcept {
    SpawnParams params;
    params.level = scene.sourceLevel;
    params.entityGuid = node;
    auto actor = scene.source->SpawnActor<PrefabOverrideActor>(params);
    CHECK(actor);
    return actor ? actor.Value() : ObjectHandle{};
}

Result<PrefabInstanceId> Track(CollectScene& scene,
                               const SharedPtr<const PrefabArchetype>& archetype,
                               Array<ObjectHandle>& nodes, Guid instance,
                               const PrefabOverrideSet* set = nullptr,
                               ObjectHandle attachParent = {}) noexcept {
    if (auto sized = nodes.TryResize(archetype->NodeInfo().Size()); !sized) {
        return Result<PrefabInstanceId>::Failure(sized.Error());
    }

    SpawnPrefabParams params;
    params.level = scene.target->PersistentLevel();
    params.transform.translation = Vec3d(SpawnX, SpawnY, 0.0);
    params.overrides = set;
    params.issues = &scene.spawnIssues;
    params.tracked = true;
    params.instanceGuid = instance;
    params.attachParent = attachParent;
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, params, nodes.View());
    if (!spawned) {
        return Result<PrefabInstanceId>::Failure(spawned.Error());
    }

    return Result<PrefabInstanceId>::Success(spawned.Value().instance);
}

// node의 T 값을 edit(bool 반환)로 고친다.
template <typename T, typename Edit>
bool EditNode(World& world, ObjectHandle node, Edit edit) noexcept {
    auto edited = world.With<T>(node, [&](T& value) noexcept { return edit(value); });
    return edited && edited.Value();
}

Guid EntityOf(World& world, ObjectHandle actor) noexcept {
    auto entity =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.GetEntityGuid(); });
    CHECK(entity);
    return entity ? entity.Value() : Guid{};
}

usize CountClass(const PrefabApplyPlan& plan, PrefabApplyClass wanted) noexcept {
    usize count = 0;
    const Array<PrefabApplyClass>* tables[] = {&plan.values, &plan.keys, &plan.added,
                                               &plan.removed};
    for (const Array<PrefabApplyClass>* table : tables) {
        for (const PrefabApplyClass value : *table) {
            count += value == wanted ? 1 : 0;
        }
    }

    return count;
}

// set에서 주소가 address이고 최상위 필드가 field인 값 항목 위치다(없으면 set.values.Size()).
usize ValueAt(const PrefabOverrideSet& set, uint32 address, const Guid& field) noexcept {
    for (usize index = 0; index < set.values.Size(); ++index) {
        if (set.values[index].address == address && set.values[index].path[0] == field) {
            return index;
        }
    }

    return set.values.Size();
}

// set에서 NodeGuid가 node인 추가 항목 위치다(없으면 set.added.Size()).
usize AddedAt(const PrefabOverrideSet& set, const Guid& node) noexcept {
    for (usize index = 0; index < set.added.Size(); ++index) {
        if (set.addresses[set.archetypeNodes + index].node == node) {
            return index;
        }
    }

    return set.added.Size();
}

bool HasRef(Span<const PrefabOverrideEntryRef> refs, Kind kind, usize entry) noexcept {
    for (const PrefabOverrideEntryRef& ref : refs) {
        if (ref.kind == kind && ref.entry == entry) {
            return true;
        }
    }

    return false;
}

usize SkippedIssues(Span<const PrefabOverrideIssue> issues, Kind kind, usize entry) noexcept {
    usize count = 0;
    for (const PrefabOverrideIssue& issue : issues) {
        if (issue.code == AssetDiagnosticCode::PrefabApplySkipped && issue.kind == kind &&
            issue.entry == entry) {
            ++count;
        }
    }

    return count;
}

// 닫힘 시험 장면이다: 원형 holder(PrefabOverrideActor) 하나, 인스턴스에서 추가 루트
// extra(SaveActor)와 그 아래 추가 Component를 더하고 holder.partner = extra, holder.value를 고친다.
struct ClosureScene {
    explicit ClosureScene(uint64 context) noexcept : scene(context) {
    }

    bool Build(bool externalExtra) noexcept {
        if (!scene.ready) {
            return false;
        }

        holder = AuthorAt(scene, LowNode);
        const ObjectHandle roots[] = {holder};
        archetype = scene.Make(roots);
        if (!archetype) {
            return false;
        }

        holderAddress = CollectScene::AddressOf(*archetype, LowNode);
        if (holderAddress == 0) {
            return false;
        }

        auto id = Track(scene, archetype, nodes, FirstInstance);
        if (!id) {
            return false;
        }

        instance = id.Value();
        extra = scene.Outside<SaveActor>();
        auto child = scene.target->AddComponent<PrefabEventComponent>(extra);
        if (!child) {
            return false;
        }

        guids.Add(extra, ExtraNode);
        guids.Add(child.Value(), ExtraChildNode);
        const ObjectHandle instanceHolder = nodes[holderAddress - 1];
        World& world = *scene.target;
        if (!EditNode<PrefabOverrideActor>(
                world, instanceHolder, [&](PrefabOverrideActor& value) noexcept {
                    value.value = EditedValue;
                    return world.Objects()
                        .SetReference(world.Access(), instanceHolder, value.partner, extra)
                        .IsOk();
                })) {
            return false;
        }

        // External: extra의 SoftEntityId가 인스턴스 밖 Actor를 가리킨다.
        if (externalExtra) {
            const Guid entity = EntityOf(world, scene.Outside<SaveActor>());
            if (!EditNode<SaveActor>(world, extra, [&](SaveActor& value) noexcept {
                    value.target.entity = entity;
                    return true;
                })) {
                return false;
            }
        }

        addedRoots[0] = extra;
        PrefabApplyPlanInput input;
        input.capture.addedRoots = Span<const ObjectHandle>(addedRoots, 1);
        input.capture.guids = guids.Guids();
        return PlanPrefabApply(*scene.prefabs, instance, input, plan, &scene.issues).IsOk();
    }

    CollectScene scene;
    ObjectHandle holder;
    ObjectHandle extra;
    ObjectHandle addedRoots[1];
    uint32 holderAddress = 0;
    SharedPtr<const PrefabArchetype> archetype;
    Array<ObjectHandle> nodes{scene.allocator};
    PrefabInstanceId instance;
    AddedGuids guids;
    PrefabApplyPlan plan{scene.allocator};
};

} // namespace

// 분류: Instance 범위 필드(CommandProbeComponent instanceOnly)는 InstanceScope, 앵커 있는 빈 경로
// 최상위 root의 relativeTransform은 Placement, Archetype 범위 필드(tickSettings)·평범한 값·원형
// 노드를 가리키는 SoftEntityId는 Applicable, 인스턴스 밖 Actor를 가리키는 SoftEntityId는
// External이다. 층은 모두 본문, 경로 번호는 0이다.
TEST(PrefabApply_ClassifyEntries) {
    CollectScene scene(760);
    REQUIRE(scene.ready);
    const ObjectHandle owner = scene.Author<SubobjectActor>();
    const ObjectHandle holder = AuthorAt(scene, LowNode);
    auto probe = scene.source->AddComponent<CommandProbeComponent>(holder);
    REQUIRE(probe);
    SpawnParams params;
    params.level = scene.sourceLevel;
    params.entityGuid = HighNode;
    auto saver = scene.source->SpawnActor<SaveActor>(params);
    REQUIRE(saver);
    const GuidTable table{{probe.Value(), {}}, {ProbeNode, {}}};
    const ObjectHandle roots[] = {owner, holder, saver.Value()};
    auto archetype = scene.Make(roots, table.Guids());
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto id = Track(scene, archetype, nodes, FirstInstance);
    REQUIRE(id);

    World& world = *scene.target;
    const uint32 ownerAddress = CollectScene::AddressOf(*archetype, scene.NodeOf(owner));
    const uint32 holderAddress = CollectScene::AddressOf(*archetype, LowNode);
    const uint32 probeAddress = CollectScene::AddressOf(*archetype, ProbeNode);
    const uint32 saverAddress = CollectScene::AddressOf(*archetype, HighNode);
    REQUIRE(ownerAddress != 0);
    REQUIRE(holderAddress != 0);
    REQUIRE(probeAddress != 0);
    REQUIRE(saverAddress != 0);
    const ObjectHandle root = scene.RootOf(world, nodes[ownerAddress - 1]);
    REQUIRE(!root.IsNull());
    REQUIRE(world.GetComponentAnchor(root));
    REQUIRE(EditNode<SceneComponent>(world, root, [](SceneComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(0.0, 0.0, MovedHeight)).IsOk();
    }));
    REQUIRE(EditNode<PrefabOverrideActor>(world, nodes[holderAddress - 1],
                                          [](PrefabOverrideActor& value) noexcept {
                                              value.value = EditedValue;
                                              return true;
                                          }));
    REQUIRE(world.SetTickInterval(nodes[holderAddress - 1], TickInterval));
    REQUIRE(EditNode<CommandProbeComponent>(world, nodes[probeAddress - 1],
                                            [](CommandProbeComponent& value) noexcept {
                                                value.instanceOnly = InstanceOnlyValue;
                                                return true;
                                            }));
    const Guid outsiderEntity = EntityOf(world, scene.Outside<SaveActor>());
    REQUIRE(EditNode<SaveActor>(world, nodes[saverAddress - 1], [&](SaveActor& value) noexcept {
        value.target.entity = outsiderEntity;
        return true;
    }));

    PrefabApplyPlan plan(scene.allocator);
    PrefabApplyPlanInput input;
    REQUIRE(PlanPrefabApply(*scene.prefabs, id.Value(), input, plan, &scene.issues));
    const PrefabOverrideSet& set = plan.set;
    REQUIRE(plan.values.Size() == set.values.Size());
    CHECK(plan.instanceGuid == FirstInstance);
    CHECK(plan.asset == CollectAsset);
    CHECK(plan.resolvedRevision == archetype->ResolvedRevision());
    CHECK(plan.carried.IsEmpty());
    CHECK(plan.skippedStates.IsEmpty());
    REQUIRE(plan.layers.Size() == set.addresses.Size());
    for (usize index = 0; index < set.addresses.Size(); ++index) {
        CHECK(plan.layers[index] == Guid{});
        CHECK(plan.paths[index] == 0);
    }

    usize rootEntry = set.values.Size();
    for (usize index = 0; index < set.values.Size(); ++index) {
        if (set.values[index].path[0] == FieldOf<SceneComponent>("relativeTransform")) {
            rootEntry = index;
        }
    }

    const usize valueEntry = ValueAt(set, holderAddress, FieldOf<PrefabOverrideActor>("value"));
    const usize tickEntry = ValueAt(set, holderAddress, FieldOf<Actor>("tickSettings"));
    const usize scopeEntry =
        ValueAt(set, probeAddress, FieldOf<CommandProbeComponent>("instanceOnly"));
    const usize targetEntry = ValueAt(set, saverAddress, FieldOf<SaveActor>("target"));
    REQUIRE(rootEntry < set.values.Size());
    REQUIRE(valueEntry < set.values.Size());
    REQUIRE(tickEntry < set.values.Size());
    REQUIRE(scopeEntry < set.values.Size());
    REQUIRE(targetEntry < set.values.Size());
    CHECK(plan.values[rootEntry] == PrefabApplyClass::Placement);
    CHECK(plan.values[valueEntry] == PrefabApplyClass::Applicable);
    CHECK(plan.values[tickEntry] == PrefabApplyClass::Applicable);
    CHECK(plan.values[scopeEntry] == PrefabApplyClass::InstanceScope);
    CHECK(plan.values[targetEntry] == PrefabApplyClass::External);

    // SoftEntityId가 인스턴스 노드(holder — 수집이 주소 Entity로 정규화한다)를 가리키면
    // Applicable이다.
    const Guid holderEntity = EntityOf(world, nodes[holderAddress - 1]);
    REQUIRE(EditNode<SaveActor>(world, nodes[saverAddress - 1], [&](SaveActor& value) noexcept {
        value.target.entity = holderEntity;
        return true;
    }));
    PrefabApplyPlan again(scene.allocator);
    REQUIRE(PlanPrefabApply(*scene.prefabs, id.Value(), input, again, &scene.issues));
    const usize inside = ValueAt(again.set, saverAddress, FieldOf<SaveActor>("target"));
    REQUIRE(inside < again.set.values.Size());
    CHECK(again.values[inside] == PrefabApplyClass::Applicable);

    // 낡은 id는 StaleHandle, 추적하지 않은 id는 Unsupported이고 plan은 빈다.
    CHECK(PlanPrefabApply(*scene.prefabs, PrefabInstanceId{}, input, again).Error() ==
          ErrorCode::Unsupported);
    CHECK(again.set.values.IsEmpty() && again.values.IsEmpty() && again.layers.IsEmpty());
}

// 옮긴 고아 항목은 Carried다: 두 노드를 고쳐 모은 집합으로 한 노드만 남은 원형을 추적 spawn하면
// 없는 노드 항목이 unapplied로 남고, 준비는 그 항목을 Carried로 둔다(carried 표와 같다).
TEST(PrefabApply_CarriedEntriesClassified) {
    CollectScene scene(761);
    REQUIRE(scene.ready);
    const ObjectHandle low = AuthorAt(scene, LowNode);
    const ObjectHandle high = AuthorAt(scene, HighNode);
    const ObjectHandle both[] = {low, high};
    auto wide = scene.Make(both);
    REQUIRE(wide);
    Array<ObjectHandle> wideNodes(scene.allocator);
    auto spawned = scene.Spawn(wide, wideNodes);
    REQUIRE(spawned);
    for (const ObjectHandle node : wideNodes) {
        REQUIRE(EditNode<PrefabOverrideActor>(*scene.target, node,
                                              [](PrefabOverrideActor& value) noexcept {
                                                  value.value = EditedValue;
                                                  return true;
                                              }));
    }

    PrefabOverrideSet edited(scene.allocator);
    REQUIRE(scene.Collect(*wide, spawned.Value(), wideNodes.View(), edited));
    REQUIRE(edited.values.Size() == 2);

    const ObjectHandle one[] = {low};
    auto narrow = scene.Make(one);
    REQUIRE(narrow);
    Array<ObjectHandle> nodes(scene.allocator);
    auto id = Track(scene, narrow, nodes, SecondInstance, &edited);
    REQUIRE(id);
    PrefabApplyPlan plan(scene.allocator);
    REQUIRE(PlanPrefabApply(*scene.prefabs, id.Value(), {}, plan, &scene.issues));
    REQUIRE(plan.set.values.Size() == 2);
    REQUIRE(plan.carried.Size() == 1);
    CHECK(plan.carried[0].kind == Kind::Value);
    for (usize index = 0; index < plan.set.values.Size(); ++index) {
        const bool orphan = plan.set.addresses[plan.set.values[index].address - 1].node == HighNode;
        CHECK(plan.values[index] ==
              (orphan ? PrefabApplyClass::Carried : PrefabApplyClass::Applicable));
        CHECK((plan.carried[0].entry == index) == orphan);
    }

    // 원형에 없는 주소의 경로 번호는 PrefabIssueNoPath다.
    for (usize index = 0; index < plan.set.archetypeNodes; ++index) {
        const bool orphan = plan.set.addresses[index].node == HighNode;
        CHECK(plan.paths[index] == (orphan ? PrefabIssueNoPath : 0u));
    }
}

// 부착 인스턴스도 준비한다(CapturePrefabPlacement는 거부한다). 수집이 기록하지 못한 상태(Event
// 바인딩 차이)는 skippedStates에 원래 코드로 남고 S에 없다.
TEST(PrefabApply_AttachedInstanceAndSkippedStates) {
    CollectScene scene(762);
    REQUIRE(scene.ready);
    const ObjectHandle owner = scene.Author<SubobjectActor>();
    auto publisher = scene.source->AddComponent<PrefabEventComponent>(owner);
    REQUIRE(publisher);
    const GuidTable table{{publisher.Value(), {}}, {ProbeNode, {}}};
    const ObjectHandle roots[] = {owner};
    auto archetype = scene.Make(roots, table.Guids());
    REQUIRE(archetype);
    const ObjectHandle parent = scene.Outside<SubobjectActor>();
    const ObjectHandle parentRoot = scene.RootOf(*scene.target, parent);
    REQUIRE(!parentRoot.IsNull());
    Array<ObjectHandle> nodes(scene.allocator);
    auto id = Track(scene, archetype, nodes, FirstInstance, nullptr, parentRoot);
    REQUIRE(id);
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(id.Value());
    REQUIRE(record != nullptr);
    CHECK(!record->attachParent.IsNull());

    const uint32 address = CollectScene::AddressOf(*archetype, ProbeNode);
    REQUIRE(address != 0);
    const ObjectHandle component = nodes[address - 1];
    auto add = scene.types.FindFunctionByName(GeneratedType<PrefabEventComponent>::Id(), "Add");
    REQUIRE(add);
    const Guid function = add.Value().Schema().id;
    REQUIRE(EditNode<PrefabEventComponent>(
        *scene.target, component, [&](PrefabEventComponent& value) noexcept {
            return value.fired
                .TryBind(scene.target->Objects(), scene.target->Access(), component, function)
                .IsOk();
        }));

    PrefabPlacement captured(scene.allocator);
    CHECK(CapturePrefabPlacement(*scene.prefabs, id.Value(), {}, captured).Error() ==
          ErrorCode::InvalidArgument);
    PrefabApplyPlan plan(scene.allocator);
    Array<PrefabOverrideIssue> issues(scene.allocator);
    REQUIRE(PlanPrefabApply(*scene.prefabs, id.Value(), {}, plan, &issues));
    CHECK(plan.set.values.IsEmpty());
    REQUIRE(plan.skippedStates.Size() == 1);
    CHECK(plan.skippedStates[0].code == AssetDiagnosticCode::PrefabOverridePathInvalid);
    CHECK(plan.skippedStates[0].entry == PrefabOverrideBodyEntry);
    CHECK(plan.skippedStates[0].node == ProbeNode);
    // 수집 진단은 issues에도 그대로 간다.
    CHECK(issues.Size() == 1);
}

// 고른 값 항목이 가리키는 추가 노드는 그 부분 트리와 함께 따라온다(참조 닫힘).
TEST(PrefabApply_SelectionPullsReferencedAdded) {
    ClosureScene closure(763);
    REQUIRE(closure.Build(false));
    const PrefabApplyPlan& plan = closure.plan;
    const PrefabOverrideSet& set = plan.set;
    const usize partner =
        ValueAt(set, closure.holderAddress, FieldOf<PrefabOverrideActor>("partner"));
    const usize extra = AddedAt(set, ExtraNode);
    const usize child = AddedAt(set, ExtraChildNode);
    REQUIRE(partner < set.values.Size());
    REQUIRE(extra < set.added.Size());
    REQUIRE(child < set.added.Size());
    CHECK(plan.added[extra] == PrefabApplyClass::Applicable);
    REQUIRE(!plan.links.IsEmpty());

    const PrefabOverrideEntryRef picked[] = {{Kind::Value, static_cast<uint32>(partner)}};
    Array<PrefabOverrideEntryRef> closed(closure.scene.allocator);
    REQUIRE(ClosePrefabApplySelection(plan, Span<const PrefabOverrideEntryRef>(picked), closed));
    CHECK(closed.Size() == 3);
    CHECK(HasRef(closed.View(), Kind::Value, partner));
    CHECK(HasRef(closed.View(), Kind::Added, extra));
    CHECK(HasRef(closed.View(), Kind::Added, child));
    for (usize index = 1; index < closed.Size(); ++index) {
        CHECK(closed[index - 1] < closed[index]);
    }
}

// 추가 노드를 고르면 자손이, 자손을 고르면 조상이 따라온다. 빈 고르기는 올릴 수 있는 항목 전부다.
TEST(PrefabApply_SelectionClosesAddedSubtreeAndAncestors) {
    ClosureScene closure(764);
    REQUIRE(closure.Build(false));
    const PrefabApplyPlan& plan = closure.plan;
    const PrefabOverrideSet& set = plan.set;
    const usize extra = AddedAt(set, ExtraNode);
    const usize child = AddedAt(set, ExtraChildNode);
    REQUIRE(extra < set.added.Size());
    REQUIRE(child < set.added.Size());
    Allocator& allocator = closure.scene.allocator;

    const PrefabOverrideEntryRef top[] = {{Kind::Added, static_cast<uint32>(extra)}};
    Array<PrefabOverrideEntryRef> closed(allocator);
    REQUIRE(ClosePrefabApplySelection(plan, Span<const PrefabOverrideEntryRef>(top), closed));
    CHECK(closed.Size() == 2);
    CHECK(HasRef(closed.View(), Kind::Added, child));

    const PrefabOverrideEntryRef leaf[] = {{Kind::Added, static_cast<uint32>(child)},
                                           {Kind::Added, static_cast<uint32>(child)}};
    REQUIRE(ClosePrefabApplySelection(plan, Span<const PrefabOverrideEntryRef>(leaf), closed));
    CHECK(closed.Size() == 2);
    CHECK(HasRef(closed.View(), Kind::Added, extra));

    REQUIRE(ClosePrefabApplySelection(plan, {}, closed));
    CHECK(closed.Size() == CountClass(plan, PrefabApplyClass::Applicable));
    CHECK(closed.Size() >= 4);

    // 범위 밖 위치는 InvalidArgument이고 closed는 빈다.
    const PrefabOverrideEntryRef bad[] = {{Kind::Value, OutOfRange}};
    CHECK(
        ClosePrefabApplySelection(plan, Span<const PrefabOverrideEntryRef>(bad), closed).Error() ==
        ErrorCode::InvalidArgument);
    CHECK(closed.IsEmpty());
    const PrefabOverrideEntryRef row[] = {{Kind::CrossReference, 0}};
    CHECK(
        ClosePrefabApplySelection(plan, Span<const PrefabOverrideEntryRef>(row), closed).Error() ==
        ErrorCode::InvalidArgument);
}

// 비올림 추가 노드(External): 직접 고르면 빼고 PrefabApplySkipped 진단, 값 항목이 그 노드를
// 끌어오면 고르기 전체 실패(빈 고르기도 같다).
TEST(PrefabApply_SelectionRejectsSkippedInClosure) {
    ClosureScene closure(765);
    REQUIRE(closure.Build(true));
    const PrefabApplyPlan& plan = closure.plan;
    const PrefabOverrideSet& set = plan.set;
    const usize partner =
        ValueAt(set, closure.holderAddress, FieldOf<PrefabOverrideActor>("partner"));
    const usize value = ValueAt(set, closure.holderAddress, FieldOf<PrefabOverrideActor>("value"));
    const usize extra = AddedAt(set, ExtraNode);
    REQUIRE(partner < set.values.Size());
    REQUIRE(value < set.values.Size());
    REQUIRE(extra < set.added.Size());
    CHECK(plan.added[extra] == PrefabApplyClass::External);
    Allocator& allocator = closure.scene.allocator;

    Array<PrefabOverrideEntryRef> closed(allocator);
    Array<PrefabOverrideIssue> issues(allocator);
    const PrefabOverrideEntryRef direct[] = {{Kind::Value, static_cast<uint32>(value)},
                                             {Kind::Added, static_cast<uint32>(extra)}};
    REQUIRE(ClosePrefabApplySelection(plan, Span<const PrefabOverrideEntryRef>(direct), closed,
                                      &issues));
    CHECK(closed.Size() == 1);
    CHECK(HasRef(closed.View(), Kind::Value, value));
    CHECK(SkippedIssues(issues.View(), Kind::Added, extra) == 1);
    REQUIRE(!issues.IsEmpty());
    CHECK(issues[0].node == ExtraNode);

    issues.Clear();
    const PrefabOverrideEntryRef pulling[] = {{Kind::Value, static_cast<uint32>(partner)}};
    CHECK(ClosePrefabApplySelection(plan, Span<const PrefabOverrideEntryRef>(pulling), closed,
                                    &issues)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(closed.IsEmpty());
    CHECK(SkippedIssues(issues.View(), Kind::Added, extra) == 1);

    issues.Clear();
    CHECK(ClosePrefabApplySelection(plan, {}, closed, &issues).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(SkippedIssues(issues.View(), Kind::Added, extra) == 1);

    // 직접 고른 비올림 항목을 닫힘이 다시 끌어와도 진단은 하나다.
    issues.Clear();
    const PrefabOverrideEntryRef both[] = {{Kind::Value, static_cast<uint32>(partner)},
                                           {Kind::Added, static_cast<uint32>(extra)}};
    CHECK(ClosePrefabApplySelection(plan, Span<const PrefabOverrideEntryRef>(both), closed, &issues)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(SkippedIssues(issues.View(), Kind::Added, extra) == 1);
}

// SoftEntityId가 추가 Actor를 가리키면(수집이 NodeGuid로 정규화) 그 값 항목에서 추가 항목으로
// 링크가 있고 고르기가 그 추가 노드를 끌어온다.
TEST(PrefabApply_SoftEntityLinksAdded) {
    CollectScene scene(766);
    REQUIRE(scene.ready);
    SpawnParams params;
    params.level = scene.sourceLevel;
    params.entityGuid = HighNode;
    auto saver = scene.source->SpawnActor<SaveActor>(params);
    REQUIRE(saver);
    const ObjectHandle roots[] = {saver.Value()};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    const uint32 saverAddress = CollectScene::AddressOf(*archetype, HighNode);
    REQUIRE(saverAddress != 0);
    Array<ObjectHandle> nodes(scene.allocator);
    auto id = Track(scene, archetype, nodes, FirstInstance);
    REQUIRE(id);

    World& world = *scene.target;
    const ObjectHandle extra = scene.Outside<SaveActor>();
    const Guid extraEntity = EntityOf(world, extra);
    REQUIRE(EditNode<SaveActor>(world, nodes[saverAddress - 1], [&](SaveActor& value) noexcept {
        value.target.entity = extraEntity;
        return true;
    }));
    AddedGuids guids;
    guids.Add(extra, ExtraNode);
    const ObjectHandle added[] = {extra};
    PrefabApplyPlanInput input;
    input.capture.addedRoots = Span<const ObjectHandle>(added, 1);
    input.capture.guids = guids.Guids();
    PrefabApplyPlan plan(scene.allocator);
    REQUIRE(PlanPrefabApply(*scene.prefabs, id.Value(), input, plan, &scene.issues));
    const PrefabOverrideSet& set = plan.set;
    const usize target = ValueAt(set, saverAddress, FieldOf<SaveActor>("target"));
    const usize node = AddedAt(set, ExtraNode);
    REQUIRE(target < set.values.Size());
    REQUIRE(node < set.added.Size());
    CHECK(plan.values[target] == PrefabApplyClass::Applicable);
    CHECK(plan.added[node] == PrefabApplyClass::Applicable);
    REQUIRE(plan.links.Size() == 1);
    CHECK(plan.links[0].from.kind == Kind::Value);
    CHECK(plan.links[0].from.entry == target);
    CHECK(plan.links[0].added == node);

    const PrefabOverrideEntryRef picked[] = {{Kind::Value, static_cast<uint32>(target)}};
    Array<PrefabOverrideEntryRef> closed(scene.allocator);
    REQUIRE(ClosePrefabApplySelection(plan, Span<const PrefabOverrideEntryRef>(picked), closed));
    CHECK(closed.Size() == 2);
    CHECK(HasRef(closed.View(), Kind::Added, node));
}

// 고아 칸은 어느 층에도 없다(16.29.11절): 옮긴 고아 항목(Carried)은 고를 수 없고, 층 원형 칸은 고른
// 항목이 쓰는 칸만이라 원형에 없는 HighNode 주소가 층 집합에 남지 않는다(병합 입력 계약).
TEST(PrefabApplySplit_SkipsOrphanSlots) {
    CollectScene scene(767);
    REQUIRE(scene.ready);
    const ObjectHandle low = AuthorAt(scene, LowNode);
    const ObjectHandle high = AuthorAt(scene, HighNode);
    const ObjectHandle both[] = {low, high};
    auto wide = scene.Make(both);
    REQUIRE(wide);
    Array<ObjectHandle> wideNodes(scene.allocator);
    auto spawned = scene.Spawn(wide, wideNodes);
    REQUIRE(spawned);
    for (const ObjectHandle node : wideNodes) {
        REQUIRE(EditNode<PrefabOverrideActor>(*scene.target, node,
                                              [](PrefabOverrideActor& value) noexcept {
                                                  value.value = EditedValue;
                                                  return true;
                                              }));
    }

    PrefabOverrideSet edited(scene.allocator);
    REQUIRE(scene.Collect(*wide, spawned.Value(), wideNodes.View(), edited));
    const ObjectHandle one[] = {low};
    auto narrow = scene.Make(one);
    REQUIRE(narrow);
    Array<ObjectHandle> nodes(scene.allocator);
    auto id = Track(scene, narrow, nodes, SecondInstance, &edited);
    REQUIRE(id);
    PrefabApplyPlan plan(scene.allocator);
    REQUIRE(PlanPrefabApply(*scene.prefabs, id.Value(), {}, plan, &scene.issues));
    REQUIRE(plan.carried.Size() == 1);
    bool orphanInSet = false;
    for (usize index = 0; index < plan.set.archetypeNodes; ++index) {
        orphanInSet = orphanInSet || plan.set.addresses[index].node == HighNode;
    }

    REQUIRE(orphanInSet);
    Array<PrefabOverrideEntryRef> closed(scene.allocator);
    REQUIRE(ClosePrefabApplySelection(plan, {}, closed));
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(id.Value());
    REQUIRE(record != nullptr);
    PrefabApplyLayers layers(scene.allocator);
    REQUIRE(SplitPrefabApplyLayers(scene.types, *record->archetype, plan, closed.View(), layers));
    REQUIRE(layers.layers.Size() == 1);
    const PrefabOverrideSet& body = layers.layers[0].set;
    REQUIRE(body.archetypeNodes == 1);
    CHECK(body.addresses[0].node == LowNode);
    REQUIRE(body.values.Size() == 1);
    CHECK(body.values[0].address == 1);
}

namespace {

// 합성 plan에 주소를 더한다(path가 있으면 그 층 경로).
void HoldAddress(PrefabOverrideSet& set, const Guid& node, const Guid* head = nullptr) noexcept {
    PrefabNodeAddress address(set.addresses.GetAllocator());
    address.node = node;
    if (head != nullptr) {
        REQUIRE(address.instancePath.TryPushBack(*head));
    }

    REQUIRE(set.addresses.TryPushBack(Move(address)));
}

void HoldValue(PrefabOverrideSet& set, uint32 address, const Guid& field) noexcept {
    PrefabValueOverride value(set.values.GetAllocator());
    value.address = address;
    REQUIRE(value.path.TryPushBack(field));
    REQUIRE(set.values.TryPushBack(Move(value)));
}

void HoldAdded(PrefabOverrideSet& set, PrefabAddedNodeKind kind, uint32 parent) noexcept {
    PrefabAddedNode added(set.added.GetAllocator());
    added.kind = kind;
    added.parent = parent;
    REQUIRE(set.added.TryPushBack(Move(added)));
}

} // namespace

// Make variant 닫힘(21-Pf7dMakeVariant.ko.md 16.30.1절 D2): 합성 plan에서 External 값에 묶인 추가
// X·X 아래 C·X를 가리키는 값이 남고, External 추가 중첩 G가 남으면 G 층 값·삭제도 남는다. 나머지
// (원형 값·추가 Y와 그 값)는 옮긴다. 붙잡힌 Applicable 항목마다 Skipped 진단이 하나다. 모두
// 비올림이면 옮길 목록이 빈다.
TEST(PrefabApplyPlan_VariantSelectionHoldsBack) {
    SystemAllocator allocator;
    const Guid keeperNode{0x48424b4eull, 1};
    const Guid layerHead{0x48424b4eull, 2};
    const Guid layerNode{0x48424b4eull, 3};
    const Guid xNode{0x48424b4eull, 4};
    const Guid cNode{0x48424b4eull, 5};
    const Guid yNode{0x48424b4eull, 6};
    const Guid field{0x48424649ull, 1};
    const Guid linkField{0x48424649ull, 2};
    PrefabApplyPlan plan(allocator);
    PrefabOverrideSet& set = plan.set;
    // 주소: 1 keeper, 2 [G] layer, 3 X, 4 C(부모 X), 5 G, 6 Y.
    set.archetypeNodes = 2;
    HoldAddress(set, keeperNode);
    HoldAddress(set, layerNode, &layerHead);
    HoldAddress(set, xNode);
    HoldAddress(set, cNode);
    HoldAddress(set, layerHead);
    HoldAddress(set, yNode);
    HoldAdded(set, PrefabAddedNodeKind::Object, 0);
    HoldAdded(set, PrefabAddedNodeKind::Object, 3);
    HoldAdded(set, PrefabAddedNodeKind::NestedInstance, 0);
    HoldAdded(set, PrefabAddedNodeKind::Object, 0);
    // 값: 0 keeper.value, 1 keeper.partner(→ X), 2 X.target(External), 3 [G] layer, 4 Y.
    HoldValue(set, 1, field);
    HoldValue(set, 1, linkField);
    HoldValue(set, 3, field);
    HoldValue(set, 2, field);
    HoldValue(set, 6, field);
    REQUIRE(set.removed.TryPushBack(2u));
    const PrefabApplyClass A = PrefabApplyClass::Applicable;
    const PrefabApplyClass E = PrefabApplyClass::External;
    const PrefabApplyClass values[] = {A, A, E, A, A};
    const PrefabApplyClass added[] = {A, A, E, A};
    REQUIRE(plan.values.TryAppend(Span<const PrefabApplyClass>(values)));
    REQUIRE(plan.added.TryAppend(Span<const PrefabApplyClass>(added)));
    REQUIRE(plan.removed.TryPushBack(A));
    REQUIRE(plan.paths.TryResize(set.addresses.Size()));
    REQUIRE(plan.layers.TryResize(set.addresses.Size()));
    REQUIRE(plan.links.TryPushBack(PrefabApplyLink{{Kind::Value, 1}, 0}));

    Array<PrefabOverrideEntryRef> moved(allocator);
    Array<PrefabOverrideIssue> issues(allocator);
    REQUIRE(ClosePrefabVariantSelection(plan, moved, &issues));
    REQUIRE(moved.Size() == 3);
    CHECK(HasRef(moved.View(), Kind::Value, 0));
    CHECK(HasRef(moved.View(), Kind::Value, 4));
    CHECK(HasRef(moved.View(), Kind::Added, 3));
    CHECK(issues.Size() == 5);
    CHECK(SkippedIssues(issues.View(), Kind::Added, 0) == 1);
    CHECK(SkippedIssues(issues.View(), Kind::Added, 1) == 1);
    CHECK(SkippedIssues(issues.View(), Kind::Value, 1) == 1);
    CHECK(SkippedIssues(issues.View(), Kind::Value, 3) == 1);
    CHECK(SkippedIssues(issues.View(), Kind::Removed, 0) == 1);
    CHECK(SkippedIssues(issues.View(), Kind::Value, 2) == 0);
    CHECK(SkippedIssues(issues.View(), Kind::Added, 2) == 0);

    // 모두 비올림이면 옮길 목록이 비고 진단이 없다.
    for (PrefabApplyClass& value : plan.values) {
        value = E;
    }

    for (PrefabApplyClass& value : plan.added) {
        value = E;
    }

    plan.removed[0] = PrefabApplyClass::InstanceScope;
    issues.Clear();
    REQUIRE(ClosePrefabVariantSelection(plan, moved, &issues));
    CHECK(moved.IsEmpty());
    CHECK(issues.IsEmpty());

    // 표 길이가 집합과 다르면 InvalidArgument다.
    REQUIRE(plan.values.TryPopBack());
    CHECK(!ClosePrefabVariantSelection(plan, moved, &issues));
}

} // namespace rocks::prefab_override_test::apply_plan_file
