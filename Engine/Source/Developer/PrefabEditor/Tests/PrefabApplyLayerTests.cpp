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

} // namespace rocks::prefab_placement_test::apply_layer_file
