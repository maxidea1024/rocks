#include <AssetRuntime/AssetDiagnosticCode.h>
#include <PrefabEditor/PrefabApplyLayers.h>
#include <PrefabEditor/PrefabApplyPlan.h>
#include "PrefabLayeredTestScene.h"

// Apply 준비의 교차 층 분류 시험이다(Docs/Design/Prefab/18-Pf7c1Plan.ko.md 16.29.10절 PF7c1): Pair
// 본문에 Duo를 층 G로 더 둔 층 인스턴스에서 중첩 층 항목이 다른 층을 가리키거나 본문 층 항목이 중첩
// 층을 행으로 담을 수 없는 자리(attachParent)로 가리키면 CrossLayer이고, variant면 층이 하나라
// CrossLayer가 없다. 평범한 분류·닫힘은 PrefabApplyPlanTests.cpp다.
namespace rocks::prefab_placement_test::apply_layer_file {

using namespace layered_test;

namespace {

using Kind = PrefabOverrideEntryKind;

// 인스턴스에 더한 Component의 NodeGuid다(c4 = 본문 target, c2 = 층 extra, c1 = 본문 holder).
constexpr Guid BodyAddedNode{0x41504c43ull, 4};
constexpr Guid LayerAddedNode{0x41504c43ull, 2};
constexpr Guid RiderAddedNode{0x41504c43ull, 1};
// 층 sub root를 옮길 높이(cm)다.
constexpr double LayerRootHeight = 40.0;

// 더한 Component 셋의 NodeGuid 표다.
struct ApplyLayerGuids {
    static constexpr usize Capacity = 3;
    ObjectHandle handles[Capacity];
    Guid guids[Capacity];

    static Result<Guid> Lookup(ObjectHandle node, void* user) noexcept {
        const auto* self = static_cast<const ApplyLayerGuids*>(user);
        for (usize index = 0; index < Capacity; ++index) {
            if (node == self->handles[index]) {
                return Result<Guid>::Success(self->guids[index]);
            }
        }

        return Result<Guid>::Success(Guid{});
    }

    PrefabNodeGuids Guids() const noexcept {
        return PrefabNodeGuids{&ApplyLayerGuids::Lookup, const_cast<ApplyLayerGuids*>(this)};
    }
};

bool LinkSibling(World& world, ObjectHandle component, ObjectHandle sibling) noexcept {
    return world
        .With<SaveComponent>(component,
                             [&](SaveComponent& value) noexcept {
                                 return world.Objects().SetReference(world.Access(), component,
                                                                     value.sibling, sibling);
                             })
        .IsOk();
}

// set에서 NodeGuid가 node인 추가 항목 위치다(없으면 set.added.Size()).
usize LayerAddedAt(const PrefabOverrideSet& set, const Guid& node) noexcept {
    for (usize index = 0; index < set.added.Size(); ++index) {
        if (set.addresses[set.archetypeNodes + index].node == node) {
            return index;
        }
    }

    return set.added.Size();
}

usize CrossLayerCount(const PrefabApplyPlan& plan) noexcept {
    usize count = 0;
    const Array<PrefabApplyClass>* tables[] = {&plan.values, &plan.keys, &plan.added,
                                               &plan.removed};
    for (const Array<PrefabApplyClass>* table : tables) {
        for (const PrefabApplyClass value : *table) {
            count += value == PrefabApplyClass::CrossLayer ? 1 : 0;
        }
    }

    return count;
}

bool HasLink(const PrefabApplyPlan& plan, Kind kind, usize entry, usize added) noexcept {
    for (const PrefabApplyLink& link : plan.links) {
        if (link.from.kind == kind && link.from.entry == entry && link.added == added) {
            return true;
        }
    }

    return false;
}

} // namespace

// 교차 층 분류: 본문 target에 더한 c4.sibling → 층 extra에 더한 c2는 행으로 담을 수 있는 자리라
// Applicable이고 링크가 있다. c2.sibling → c4는 중첩 층 항목이 다른 층을 가리켜 CrossLayer, 본문
// holder에 더한 c1을 층 sub root에 붙이면 attachParent라 CrossLayer다. 층 sub root(중첩 층 최상위
// root)의 relativeTransform은 Applicable이다. 층 표지는 c2·층 주소가 G, 본문 주소가 빈 Guid다.
// c4를 고르면 닫힘이 CrossLayer c2를 끌어와 실패한다. variant로 다시 준비하면 CrossLayer가 없다.
TEST(PrefabApply_CrossLayerClassified) {
    SaveScene save("prefab-apply-cross-layer");
    REQUIRE(save.ready);
    Authored nodes;
    REQUIRE(AuthorPairAndDuo(save, nodes));
    World& world = *save.side.world;
    PrefabWorld& prefabs = *save.side.prefabs;
    Allocator& allocator = save.scene.env.allocator;
    auto id = PlaceLayered(save, FirstInstance, PairId);
    REQUIRE(id);
    auto bodyTarget = FindPrefabNode(prefabs, id.Value(), nodes.target);
    auto bodyHolder = FindPrefabNode(prefabs, id.Value(), nodes.holder);
    auto layerExtra = LayerNodeOf(prefabs, id.Value(), nodes.extra);
    auto layerSub = LayerNodeOf(prefabs, id.Value(), nodes.sub);
    REQUIRE(bodyTarget && bodyHolder && layerExtra && layerSub);
    const ObjectHandle subRoot = RootOf(world, layerSub.Value());
    REQUIRE(!subRoot.IsNull());

    auto c4 = world.AddComponent<SaveComponent>(bodyTarget.Value());
    auto c2 = world.AddComponent<SaveComponent>(layerExtra.Value());
    auto c1 = world.AddComponent<SaveComponent>(bodyHolder.Value());
    REQUIRE(c4 && c2 && c1);
    REQUIRE(LinkSibling(world, c4.Value(), c2.Value()));
    REQUIRE(LinkSibling(world, c2.Value(), c4.Value()));
    REQUIRE(
        world
            .With<SceneComponent>(
                c1.Value(), [&](SceneComponent& value) noexcept { return value.AttachTo(subRoot); })
            .IsOk());
    REQUIRE(world
                .With<SceneComponent>(subRoot,
                                      [](SceneComponent& value) noexcept {
                                          return value.SetRelativeLocation(
                                              Vec3d(0.0, 0.0, LayerRootHeight));
                                      })
                .IsOk());
    const ApplyLayerGuids table{{c4.Value(), c2.Value(), c1.Value()},
                                {BodyAddedNode, LayerAddedNode, RiderAddedNode}};

    PrefabApplyPlanInput input;
    input.capture.guids = table.Guids();
    PrefabApplyPlan plan(allocator);
    Array<PrefabOverrideIssue> issues(allocator);
    REQUIRE(PlanPrefabApply(prefabs, id.Value(), input, plan, &issues));
    const PrefabOverrideSet& set = plan.set;
    const usize body = LayerAddedAt(set, BodyAddedNode);
    const usize layer = LayerAddedAt(set, LayerAddedNode);
    const usize rider = LayerAddedAt(set, RiderAddedNode);
    REQUIRE(body < set.added.Size());
    REQUIRE(layer < set.added.Size());
    REQUIRE(rider < set.added.Size());
    CHECK(plan.added[body] == PrefabApplyClass::Applicable);
    CHECK(plan.added[layer] == PrefabApplyClass::CrossLayer);
    CHECK(plan.added[rider] == PrefabApplyClass::CrossLayer);
    CHECK(HasLink(plan, Kind::Added, body, layer));
    CHECK(HasLink(plan, Kind::Added, layer, body));
    CHECK(plan.layers[set.archetypeNodes + body] == Guid{});
    CHECK(plan.layers[set.archetypeNodes + layer] == LayerNode);
    CHECK(plan.layers[set.archetypeNodes + rider] == Guid{});

    // 층 sub root의 relativeTransform 항목(경로 [G] 주소)은 Applicable이고 층 표지가 G다.
    const Guid relative = FieldOf<SceneComponent>("relativeTransform");
    usize moved = set.values.Size();
    for (usize index = 0; index < set.values.Size(); ++index) {
        const PrefabNodeAddress& address = set.addresses[set.values[index].address - 1];
        if (address.instancePath.Size() == 1 && address.instancePath[0] == LayerNode &&
            set.values[index].path[0] == relative) {
            moved = index;
        }
    }

    REQUIRE(moved < set.values.Size());
    CHECK(plan.values[moved] == PrefabApplyClass::Applicable);
    CHECK(plan.layers[set.values[moved].address - 1] == LayerNode);
    CHECK(plan.paths[set.values[moved].address - 1] != PrefabIssueNoPath);
    CHECK(plan.paths[set.values[moved].address - 1] != 0u);

    // c4를 고르면 닫힘이 CrossLayer c2를 끌어와 실패하고 c2 진단을 낸다.
    const PrefabOverrideEntryRef picked[] = {{Kind::Added, static_cast<uint32>(body)}};
    Array<PrefabOverrideEntryRef> closed(allocator);
    Array<PrefabOverrideIssue> closeIssues(allocator);
    CHECK(ClosePrefabApplySelection(plan, Span<const PrefabOverrideEntryRef>(picked), closed,
                                    &closeIssues)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(closed.IsEmpty());
    bool layerReported = false;
    for (const PrefabOverrideIssue& issue : closeIssues) {
        layerReported = layerReported || (issue.code == AssetDiagnosticCode::PrefabApplySkipped &&
                                          issue.kind == Kind::Added && issue.entry == layer &&
                                          issue.node == LayerAddedNode);
    }

    CHECK(layerReported);

    // variant면 층이 하나다: 층 표지가 모두 빈 Guid이고 CrossLayer가 없다.
    input.variant = true;
    PrefabApplyPlan single(allocator);
    REQUIRE(PlanPrefabApply(prefabs, id.Value(), input, single, &issues));
    CHECK(single.variant);
    CHECK(CrossLayerCount(single) == 0);
    for (const Guid& mark : single.layers) {
        CHECK(mark == Guid{});
    }

    REQUIRE(ClosePrefabApplySelection(single, Span<const PrefabOverrideEntryRef>(picked), closed));
    CHECK(closed.Size() >= 2);
}

namespace {

// 층 나누기 장면이다: Pair에 Duo를 층 G로 둔 추적 인스턴스에서 층 extra score와 본문 target score를
// 고치고, 본문 target에 c4, 층 extra에 c2를 더한 뒤 c4.sibling = c2(본문 → 층 행 자리)로 둔다.
struct SplitLayered {
    explicit SplitLayered(const char* name) noexcept : save(name) {
    }

    bool Build(bool variant) noexcept {
        if (!save.ready || !AuthorPairAndDuo(save, nodes)) {
            return false;
        }

        World& world = *save.side.world;
        PrefabWorld& prefabs = *save.side.prefabs;
        auto placed = PlaceLayered(save, FirstInstance, PairId);
        if (!placed) {
            return false;
        }

        id = placed.Value();
        auto bodyTarget = FindPrefabNode(prefabs, id, nodes.target);
        auto layerExtra = LayerNodeOf(prefabs, id, nodes.extra);
        if (!bodyTarget || !layerExtra || !SetScore(world, layerExtra.Value(), LayerScore) ||
            !SetScore(world, bodyTarget.Value(), LayerScore + 1)) {
            return false;
        }

        auto c4 = world.AddComponent<SaveComponent>(bodyTarget.Value());
        auto c2 = world.AddComponent<SaveComponent>(layerExtra.Value());
        if (!c4 || !c2 || !LinkSibling(world, c4.Value(), c2.Value())) {
            return false;
        }

        table = ApplyLayerGuids{{c4.Value(), c2.Value(), {}},
                                {BodyAddedNode, LayerAddedNode, RiderAddedNode}};
        const PrefabInstanceRecord* record = prefabs.FindInstance(id);
        if (record == nullptr) {
            return false;
        }

        archetype = record->archetype;
        PrefabApplyPlanInput input;
        input.capture.guids = table.Guids();
        input.variant = variant;
        return PlanPrefabApply(prefabs, id, input, plan, &issues).IsOk();
    }

    SaveScene save;
    Authored nodes;
    PrefabInstanceId id;
    ApplyLayerGuids table{};
    SharedPtr<const PrefabArchetype> archetype;
    PrefabApplyPlan plan{save.scene.env.allocator};
    Array<PrefabOverrideIssue> issues{save.scene.env.allocator};
};

// set에서 경로 path·NodeGuid node 주소 번호다(없으면 0).
uint32 SplitAddressOf(const PrefabOverrideSet& set, Span<const Guid> path,
                      const Guid& node) noexcept {
    for (usize index = 0; index < set.addresses.Size(); ++index) {
        const PrefabNodeAddress& address = set.addresses[index];
        if (address.node == node && address.instancePath.Size() == path.Size()) {
            bool same = true;
            for (usize step = 0; step < path.Size(); ++step) {
                same = same && address.instancePath[step] == path[step];
            }

            if (same) {
                return static_cast<uint32>(index + 1);
            }
        }
    }

    return 0;
}

bool SplitHasValue(const PrefabOverrideSet& set, uint32 address, const Guid& field) noexcept {
    for (const PrefabValueOverride& value : set.values) {
        if (value.address == address && value.path[0] == field) {
            return true;
        }
    }

    return false;
}

} // namespace

// 층 나누기(16.29.11절): 고를 수 있는 것 전부를 닫아 나누면 본문 층과 새 중첩 배치 층 G가 있다. G
// 층은 경로 머리를 벗긴 Duo 주소이고 층 extra score 값·c2(부모 = 층 extra 번호)를 담는다. 본문 층은
// target score·c4를 담고 NestedInstance를 담지 않는다. c4.sibling → c2는 0과 교차 고침 하나다.
TEST(PrefabApplySplit_NestedLayerStripsPath) {
    SplitLayered scene("prefab-apply-split-nested");
    REQUIRE(scene.Build(false));
    const PrefabApplyPlan& plan = scene.plan;
    Allocator& allocator = scene.save.scene.env.allocator;
    Array<PrefabOverrideEntryRef> closed(allocator);
    REQUIRE(ClosePrefabApplySelection(plan, {}, closed));
    PrefabApplyLayers layers(allocator);
    Array<PrefabOverrideIssue> issues(allocator);
    REQUIRE(SplitPrefabApplyLayers(scene.save.scene.env.types, *scene.archetype, plan,
                                   closed.View(), layers, &issues));
    CHECK(issues.IsEmpty());
    REQUIRE(layers.layers.Size() == 2);
    const PrefabApplyLayer& body = layers.layers[0];
    const PrefabApplyLayer& nested = layers.layers[1];
    CHECK(body.head == Guid{});
    CHECK(body.nestedAdded == 0);
    CHECK(nested.head == LayerNode);
    REQUIRE(nested.nestedAdded != 0);
    const PrefabAddedNode& placement = plan.set.added[nested.nestedAdded - 1];
    CHECK(placement.kind == PrefabAddedNodeKind::NestedInstance);
    CHECK(plan.set.addresses[plan.set.archetypeNodes + nested.nestedAdded - 1].node == LayerNode);

    // G 층: 경로 머리를 벗긴 Duo 주소, 층 extra score, c2의 부모는 층 extra 번호.
    const Guid score = FieldOf<SaveActor>("score");
    for (usize index = 0; index < nested.set.archetypeNodes; ++index) {
        CHECK(nested.set.addresses[index].instancePath.IsEmpty());
    }

    // 층 원형 칸은 그 층 항목이 쓰는 칸만이다(Duo 노드 전부가 아니다).
    CHECK(nested.set.archetypeNodes == 1);
    const uint32 extra = SplitAddressOf(nested.set, {}, scene.nodes.extra);
    REQUIRE(extra != 0);
    CHECK(extra <= nested.set.archetypeNodes);
    CHECK(SplitHasValue(nested.set, extra, score));
    const usize layered = LayerAddedAt(nested.set, LayerAddedNode);
    REQUIRE(layered < nested.set.added.Size());
    CHECK(nested.set.added[layered].parent == extra);

    // 본문 층: target score·c4, NestedInstance 없음.
    const uint32 target = SplitAddressOf(body.set, {}, scene.nodes.target);
    REQUIRE(target != 0);
    CHECK(SplitHasValue(body.set, target, score));
    const usize bodyAdded = LayerAddedAt(body.set, BodyAddedNode);
    REQUIRE(bodyAdded < body.set.added.Size());
    CHECK(LayerAddedAt(body.set, LayerAddedNode) == body.set.added.Size());
    for (const PrefabAddedNode& node : body.set.added) {
        CHECK(node.kind != PrefabAddedNodeKind::NestedInstance);
    }

    for (usize index = 0; index < body.set.archetypeNodes; ++index) {
        CHECK(body.set.addresses[index].instancePath.IsEmpty());
        CHECK(body.set.addresses[index].node != scene.nodes.extra);
    }

    // 교차 고침: c4.sibling → ([G], c2).
    REQUIRE(layers.crossFixes.Size() == 1);
    const PrefabApplyCrossFix& fix = layers.crossFixes[0];
    CHECK(fix.referrer == body.set.archetypeNodes + bodyAdded + 1);
    REQUIRE(fix.path.Size() == 1);
    CHECK(fix.path[0].field == FieldOf<SaveComponent>("sibling"));
    CHECK(!fix.path[0].indexed);
    CHECK(!fix.weak);
    CHECK(fix.target.node == LayerAddedNode);
    REQUIRE(fix.target.instancePath.Size() == 1);
    CHECK(fix.target.instancePath[0] == LayerNode);
}

// variant면 층이 하나다: 경로 그대로, NestedInstance는 V 추가 항목으로 남고 교차 고침이 없다.
TEST(PrefabApplySplit_VariantSingleLayer) {
    SplitLayered scene("prefab-apply-split-variant");
    REQUIRE(scene.Build(true));
    Allocator& allocator = scene.save.scene.env.allocator;
    Array<PrefabOverrideEntryRef> closed(allocator);
    REQUIRE(ClosePrefabApplySelection(scene.plan, {}, closed));
    PrefabApplyLayers layers(allocator);
    REQUIRE(SplitPrefabApplyLayers(scene.save.scene.env.types, *scene.archetype, scene.plan,
                                   closed.View(), layers));
    CHECK(layers.variant);
    CHECK(layers.crossFixes.IsEmpty());
    REQUIRE(layers.layers.Size() == 1);
    const PrefabOverrideSet& set = layers.layers[0].set;
    const Guid head[] = {LayerNode};
    const uint32 extra = SplitAddressOf(set, Span<const Guid>(head), scene.nodes.extra);
    REQUIRE(extra != 0);
    CHECK(SplitHasValue(set, extra, FieldOf<SaveActor>("score")));
    bool nestedKept = false;
    for (const PrefabAddedNode& node : set.added) {
        nestedKept = nestedKept || node.kind == PrefabAddedNodeKind::NestedInstance;
    }

    CHECK(nestedKept);
    CHECK(LayerAddedAt(set, LayerAddedNode) < set.added.Size());
    CHECK(LayerAddedAt(set, BodyAddedNode) < set.added.Size());
}

// 층 G 값 하나만 골라도 닫힘이 G 추가 항목(NestedInstance)을 끈다(G 층 노드는 G가 있어야 있다).
TEST(PrefabApply_SelectionPullsAddedNested) {
    SplitLayered scene("prefab-apply-pull-nested");
    REQUIRE(scene.Build(false));
    const PrefabOverrideSet& set = scene.plan.set;
    const Guid head[] = {LayerNode};
    const uint32 extra = SplitAddressOf(set, Span<const Guid>(head), scene.nodes.extra);
    REQUIRE(extra != 0);
    usize picked = set.values.Size();
    for (usize index = 0; index < set.values.Size(); ++index) {
        if (set.values[index].address == extra) {
            picked = index;
        }
    }

    REQUIRE(picked < set.values.Size());
    usize nested = set.added.Size();
    for (usize index = 0; index < set.added.Size(); ++index) {
        if (set.added[index].kind == PrefabAddedNodeKind::NestedInstance) {
            nested = index;
        }
    }

    REQUIRE(nested < set.added.Size());
    Allocator& allocator = scene.save.scene.env.allocator;
    const PrefabOverrideEntryRef only[] = {{Kind::Value, static_cast<uint32>(picked)}};
    Array<PrefabOverrideEntryRef> closed(allocator);
    REQUIRE(
        ClosePrefabApplySelection(scene.plan, Span<const PrefabOverrideEntryRef>(only), closed));
    CHECK(closed.Size() == 2);
    bool pulled = false;
    for (const PrefabOverrideEntryRef& ref : closed) {
        pulled = pulled || (ref.kind == Kind::Added && ref.entry == nested);
    }

    CHECK(pulled);
}

} // namespace rocks::prefab_placement_test::apply_layer_file
