#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Prefab/PrefabOverride.generated.h>
#include <PrefabEditor/PrefabApplyPlan.h>
#include <Serialization/Archive.h>
#include <WorldTestFixtures/PrefabOverrideFixture.generated.h>
#include "PrefabLayeredTestScene.h"

// Apply 목표 표·닿는 목표·목표 기준 plan 시험이다(Docs/Design/Prefab/20-Pf7c3Inner.ko.md 16.29.13절
// PF7c3a). 장면은 저장한 prefab 나무다: P(Outer) = 본문 keeper + 중첩 N([N1] = FirstInstance —
// Pair, Pair의 variant, 또는 Pair를 [M1]로 품은 Mid)이고, 인스턴스 I는 Duo를 층 G로 더한 P
// 인스턴스다. variant 뿌리 장면은 P가 Pair의 variant(V가 Duo를 G1으로 더함)다.
namespace rocks::prefab_placement_test::apply_target_file {

using namespace layered_test;
using world_fixture::PrefabLinkActor;
using world_fixture::PrefabOverrideActor;

namespace {

// 인스턴스에서 고친 score다.
constexpr int32 BodyScore = 31;
constexpr int32 NestedScore = 37;
constexpr int32 VariantScore = 41;
constexpr int32 RevisedScore = 47;
// variant가 더한 추가 중첩 G1의 NodeGuid다.
constexpr Guid VariantNestedNode{0x564e4553ull, 1};
// Mid가 품은 Pair 중첩 M1의 NodeGuid다.
constexpr Guid MidNestedNode{0x4d49444eull, 1};
// 인스턴스에서 더한 노드의 NodeGuid다: keeper Component, holder Component 둘(밖 → keeper
// Component, 안 — 대상 없음), target Component(→ 안 holder Component), 최상위 Actor 둘과 그
// Component.
constexpr Guid KeeperPartNode{0x54524754ull, 1};
constexpr Guid OuterPartNode{0x54524754ull, 2};
constexpr Guid InnerPartNode{0x54524754ull, 3};
constexpr Guid TargetPartNode{0x54524754ull, 4};
constexpr Guid LinkedActorNode{0x54524754ull, 5};
constexpr Guid LinkedPartNode{0x54524754ull, 6};
constexpr Guid PlainActorNode{0x54524754ull, 7};
constexpr Guid PlainPartNode{0x54524754ull, 8};
// 더한 노드 표 칸 수다.
constexpr usize TargetGuidCapacity = 8;
// 더한 최상위 Actor 칸 수다.
constexpr usize TargetRootCapacity = 2;
// Mid scorer에 쓴 scores key다.
constexpr uint32 TargetScoreKey = 4;
// 층 G sub root를 옮긴 x다.
constexpr double LayerMoveX = 7.0;

using Kind = PrefabOverrideEntryKind;
using Step = PrefabApplyTargetStep;

// 인스턴스에서 더한 노드의 NodeGuid 표다.
struct TargetGuids {
    ObjectHandle handles[TargetGuidCapacity];
    Guid guids[TargetGuidCapacity];
    usize count = 0;

    bool Add(ObjectHandle handle, const Guid& node) noexcept {
        if (handle.IsNull() || count == TargetGuidCapacity) {
            return false;
        }

        handles[count] = handle;
        guids[count] = node;
        ++count;
        return true;
    }

    static Result<Guid> Lookup(ObjectHandle node, void* user) noexcept {
        const auto* self = static_cast<const TargetGuids*>(user);
        for (usize index = 0; index < self->count; ++index) {
            if (!node.IsNull() && node == self->handles[index]) {
                return Result<Guid>::Success(self->guids[index]);
            }
        }

        return Result<Guid>::Success(Guid{});
    }

    PrefabNodeGuids Guids() const noexcept {
        return PrefabNodeGuids{&TargetGuids::Lookup, const_cast<TargetGuids*>(this)};
    }
};

// 중첩 N의 종류다.
enum class NestKind {
    Pair,
    Variant,
    Mid
};

bool TargetSamePath(Span<const Guid> left, Span<const Guid> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

// targets에서 (asset, 접두)인 목표 번호다(없으면 targets 수).
uint32 TargetIndexOf(const PrefabApplyPlan& plan, uint64 asset, Span<const Guid> prefix) noexcept {
    for (usize index = 0; index < plan.targets.Size(); ++index) {
        const PrefabApplyTarget& target = plan.targets[index];
        if (target.asset == FixedId(asset) && TargetSamePath(target.prefix.View(), prefix)) {
            return static_cast<uint32>(index);
        }
    }

    return static_cast<uint32>(plan.targets.Size());
}

// set에서 (path, node)인 원형 칸 주소 번호다(없으면 0).
uint32 TargetAddressOf(const PrefabOverrideSet& set, Span<const Guid> path,
                       const Guid& node) noexcept {
    for (usize index = 0; index < set.archetypeNodes; ++index) {
        const PrefabNodeAddress& address = set.addresses[index];
        if (address.node == node && TargetSamePath(address.instancePath.View(), path)) {
            return static_cast<uint32>(index + 1);
        }
    }

    return 0;
}

// set에서 address의 field 값 위치다(없으면 values 수).
usize TargetValueOf(const PrefabOverrideSet& set, uint32 address, const Guid& field) noexcept {
    for (usize index = 0; index < set.values.Size(); ++index) {
        const PrefabValueOverride& value = set.values[index];
        if (address != 0 && value.address == address && !value.path.IsEmpty() &&
            value.path[0] == field) {
            return index;
        }
    }

    return set.values.Size();
}

// set.added에서 NodeGuid가 node인 위치다(없으면 added 수).
usize TargetAddedOf(const PrefabOverrideSet& set, const Guid& node) noexcept {
    for (usize index = 0; index < set.added.Size(); ++index) {
        if (set.addresses[set.archetypeNodes + index].node == node) {
            return index;
        }
    }

    return set.added.Size();
}

// 경로 머리가 head(빈 Guid면 빈 경로)인 원형 칸 relativeTransform 값 위치다(없으면 values 수).
usize TargetRootMoveOf(const PrefabOverrideSet& set, const Guid& head) noexcept {
    const Guid field = FieldOf<SceneComponent>("relativeTransform");
    for (usize index = 0; index < set.values.Size(); ++index) {
        const PrefabValueOverride& value = set.values[index];
        if (value.address == 0 || value.address > set.archetypeNodes || value.path.IsEmpty() ||
            !(value.path[0] == field)) {
            continue;
        }

        const Span<const Guid> path = set.addresses[value.address - 1].instancePath.View();
        if (head == Guid{} ? path.IsEmpty() : (path.Size() == 1 && path[0] == head)) {
            return index;
        }
    }

    return set.values.Size();
}

// payload가 Guid value 하나의 wire byte인지다.
bool TargetPayloadIs(Allocator& allocator, Span<const uint8> payload, const Guid& value) noexcept {
    ArchiveWriter writer(allocator);
    if (!writer.WriteGuid(value)) {
        return false;
    }

    const Span<const uint8> expected = writer.View();
    if (payload.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < payload.Size(); ++index) {
        if (payload[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

// set.typeVersions에 type 행이 있는지다.
bool TargetHasType(const PrefabOverrideSet& set, const Guid& type) noexcept {
    for (const PrefabTypeVersion& row : set.typeVersions) {
        if (row.type == type) {
            return true;
        }
    }

    return false;
}

bool TargetSameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

bool TargetLink(World& world, ObjectHandle component, ObjectHandle sibling) noexcept {
    return world
        .With<SaveComponent>(component,
                             [&](SaveComponent& value) noexcept {
                                 return world.Objects().SetReference(world.Access(), component,
                                                                     value.sibling, sibling);
                             })
        .IsOk();
}

bool TargetHasLink(const PrefabApplyPlan& plan, PrefabOverrideEntryRef from, usize added) noexcept {
    for (const PrefabApplyLink& link : plan.links) {
        if (link.from == from && link.added == added) {
            return true;
        }
    }

    return false;
}

bool TargetHasSkipped(Span<const PrefabOverrideIssue> issues, Kind kind, usize entry) noexcept {
    for (const PrefabOverrideIssue& issue : issues) {
        if (issue.code == AssetDiagnosticCode::PrefabApplySkipped && issue.kind == kind &&
            issue.entry == entry) {
            return true;
        }
    }

    return false;
}

void CheckTarget(const PrefabApplyPlan& plan, uint32 index, uint32 parent, Step step,
                 bool variant) noexcept {
    REQUIRE(index < plan.targets.Size());
    CHECK(plan.targets[index].parent == parent);
    CHECK(plan.targets[index].step == step);
    CHECK(plan.targets[index].variant == variant);
}

// Apply 목표 장면이다.
struct TargetScene {
    explicit TargetScene(const char* name) noexcept : save(name) {
    }

    // P(Outer) = keeper + 중첩 N([N1])을 저장하고 I(층 G)를 둔다.
    bool Build(NestKind kind) noexcept {
        if (!save.ready || !AuthorPairAndDuo(save, nodes)) {
            return false;
        }

        World& world = *save.side.world;
        Allocator& allocator = save.scene.env.allocator;
        archetypes = MakePrefabPlacementArchetypes(save.side.source);
        uint64 nestedAsset = PairId;
        pairPath[0] = FirstInstance;
        pairDepth = 1;
        if (kind == NestKind::Variant) {
            if (!save.NewPrefab(VariantId, VariantPath)) {
                return false;
            }

            PrefabOverrideSet authoring(allocator);
            AddNestedNode(authoring, VariantNestedNode, DuoId, Transform{});
            auto edit = save.Place(PrefabVariantEditGuid(FixedId(VariantId)), PairId, Transform{},
                                   &authoring);
            if (!edit || !save.Save(VariantInput(save, edit.Value()), VariantId)) {
                return false;
            }

            nestedAsset = VariantId;
        } else if (kind == NestKind::Mid) {
            if (!save.NewPrefab(LinkId, LinkPath)) {
                return false;
            }

            auto inner = save.Place(MidNestedNode, PairId, At(FirstX, 0.0, 0.0));
            const ObjectHandle linkActor = save.Spawn<PrefabLinkActor>();
            const ObjectHandle scorerActor = save.Spawn<PrefabOverrideActor>();
            if (!inner || linkActor.IsNull() || scorerActor.IsNull()) {
                return false;
            }

            const PrefabInstanceId innerIds[] = {inner.Value()};
            const ObjectHandle midRoots[] = {linkActor, scorerActor};
            if (!save.Save(save.Input(innerIds, midRoots), LinkId)) {
                return false;
            }

            link = EntityOf(world, linkActor);
            scorer = EntityOf(world, scorerActor);
            nestedAsset = LinkId;
            pairPath[1] = MidNestedNode;
            pairDepth = 2;
        }

        auto nested = save.Place(FirstInstance, nestedAsset, At(FirstX, 0.0, 0.0));
        const ObjectHandle keeperActor = save.Spawn<SaveActor>();
        if (!nested || keeperActor.IsNull()) {
            return false;
        }

        const PrefabInstanceId ids[] = {nested.Value()};
        const ObjectHandle roots[] = {keeperActor};
        if (!save.Save(save.Input(ids, roots))) {
            return false;
        }

        keeper = EntityOf(world, keeperActor);
        auto placed = PlaceLayered(save, SecondInstance, OuterId, At(0.0, SecondY, 0.0));
        if (!placed) {
            return false;
        }

        instance = placed.Value();
        return Locate();
    }

    // P = Pair의 variant(V: holder score, 추가 중첩 G1)를 저장하고 I(층 G)를 둔다.
    bool BuildVariantRoot() noexcept {
        if (!save.ready || !AuthorPairAndDuo(save, nodes) ||
            !save.NewPrefab(VariantId, VariantPath)) {
            return false;
        }

        World& world = *save.side.world;
        PrefabWorld& prefabs = *save.side.prefabs;
        Allocator& allocator = save.scene.env.allocator;
        archetypes = MakePrefabPlacementArchetypes(save.side.source);
        PrefabOverrideSet authoring(allocator);
        AddNestedNode(authoring, VariantNestedNode, DuoId, Transform{});
        auto edit =
            save.Place(PrefabVariantEditGuid(FixedId(VariantId)), PairId, Transform{}, &authoring);
        if (!edit) {
            return false;
        }

        auto holder = FindPrefabNode(prefabs, edit.Value(), nodes.holder);
        if (!holder || !SetScore(world, holder.Value(), VariantScore) ||
            !save.Save(VariantInput(save, edit.Value()), VariantId)) {
            return false;
        }

        auto placed = PlaceLayered(save, SecondInstance, VariantId);
        if (!placed) {
            return false;
        }

        instance = placed.Value();
        variant = true;
        pairDepth = 0;
        return Locate();
    }

    // I 노드 handle을 찾는다(variant 뿌리면 keeper가 없다).
    bool Locate() noexcept {
        PrefabWorld& prefabs = *save.side.prefabs;
        const Span<const Guid> path(pairPath, pairDepth);
        auto holder = FindPrefabNode(prefabs, instance, path, nodes.holder);
        auto target = FindPrefabNode(prefabs, instance, path, nodes.target);
        auto extra = LayerNodeOf(prefabs, instance, nodes.extra);
        auto sub = LayerNodeOf(prefabs, instance, nodes.sub);
        if (!holder || !target || !extra || !sub) {
            return false;
        }

        iHolder = holder.Value();
        iTarget = target.Value();
        iExtra = extra.Value();
        iSub = sub.Value();
        if (!variant) {
            auto found = FindPrefabNode(prefabs, instance, keeper);
            if (!found) {
                return false;
            }

            iKeeper = found.Value();
        }

        return true;
    }

    // 공통 고침: keeper score(P), Pair target score(N 쪽), G extra score(G), holder.target →
    // keeper(P까지), target.target → holder(N 쪽 안).
    bool EditCommon() noexcept {
        World& world = *save.side.world;
        return SetScore(world, iKeeper, BodyScore) && SetScore(world, iTarget, NestedScore) &&
               SetScore(world, iExtra, LayerScore) &&
               SetSoftEntity(world, iHolder, EntityOf(world, iKeeper)) &&
               SetSoftEntity(world, iTarget, EntityOf(world, iHolder));
    }

    // 더한 Component 넷: keeper part, holder outer part(→ keeper part), holder inner part, target
    // part(→ inner part).
    bool AddParts() noexcept {
        World& world = *save.side.world;
        auto keeperPart = world.AddComponent<SaveComponent>(iKeeper);
        auto outerPart = world.AddComponent<SaveComponent>(iHolder);
        auto innerPart = world.AddComponent<SaveComponent>(iHolder);
        auto targetPart = world.AddComponent<SaveComponent>(iTarget);
        return keeperPart && outerPart && innerPart && targetPart &&
               TargetLink(world, outerPart.Value(), keeperPart.Value()) &&
               TargetLink(world, targetPart.Value(), innerPart.Value()) &&
               table.Add(keeperPart.Value(), KeeperPartNode) &&
               table.Add(outerPart.Value(), OuterPartNode) &&
               table.Add(innerPart.Value(), InnerPartNode) &&
               table.Add(targetPart.Value(), TargetPartNode);
    }

    // variant 뿌리 고침: target score(Q), G extra score(G), G1 extra score(G1), 최상위 Actor 둘
    // (linked.target → G extra, plain은 대상 없음)과 그 Component.
    bool EditVariantRoot() noexcept {
        World& world = *save.side.world;
        PrefabWorld& prefabs = *save.side.prefabs;
        auto first = LayerNodeOf(prefabs, instance, nodes.extra, VariantNestedNode);
        if (!first || !SetScore(world, iTarget, NestedScore) ||
            !SetScore(world, iExtra, LayerScore) || !SetScore(world, first.Value(), VariantScore)) {
            return false;
        }

        roots[0] = save.Spawn<SaveActor>();
        roots[1] = save.Spawn<SaveActor>();
        rootCount = TargetRootCapacity;
        if (roots[0].IsNull() || roots[1].IsNull() ||
            !SetSoftEntity(world, roots[0], EntityOf(world, iExtra))) {
            return false;
        }

        auto linkedPart = world.AddComponent<SaveComponent>(roots[0]);
        auto plainPart = world.AddComponent<SaveComponent>(roots[1]);
        return linkedPart && plainPart && table.Add(roots[0], LinkedActorNode) &&
               table.Add(linkedPart.Value(), LinkedPartNode) &&
               table.Add(roots[1], PlainActorNode) && table.Add(plainPart.Value(), PlainPartNode);
    }

    // target 기준 plan을 out에 만든다.
    Result<void> Plan(uint32 target, PrefabApplyPlan& out, bool withArchetypes = true) noexcept {
        if (auto settled = save.side.world->Settle(); !settled) {
            return Result<void>::Failure(settled.Error());
        }

        PrefabApplyPlanInput input;
        input.capture.addedRoots = Span<const ObjectHandle>(roots, rootCount);
        input.capture.guids = table.Guids();
        input.variant = variant;
        input.archetypes = withArchetypes ? &archetypes : nullptr;
        input.target = target;
        return PlanPrefabApply(*save.side.prefabs, instance, input, out, &issues);
    }

    Span<const Guid> PairPath() const noexcept {
        return Span<const Guid>(pairPath, pairDepth);
    }

    SaveScene save;
    Authored nodes;
    PrefabPlacementArchetypes archetypes;
    Guid keeper;
    Guid link;
    Guid scorer;
    Guid pairPath[2];
    usize pairDepth = 0;
    bool variant = false;
    PrefabInstanceId instance;
    ObjectHandle iKeeper;
    ObjectHandle iHolder;
    ObjectHandle iTarget;
    ObjectHandle iExtra;
    ObjectHandle iSub;
    TargetGuids table{};
    ObjectHandle roots[TargetRootCapacity];
    usize rootCount = 0;
    Array<PrefabOverrideIssue> issues{save.scene.env.allocator};
};

} // namespace

// VariantBase(16.29.13절 Runtime 변경): variant 펼친 원형은 기준 asset, 평범한·중첩 원형은 빈 id다.
// 층 인스턴스 원형도 기준을 잇는다. variant 기준만 다른 두 원형은 모양이 다르다.
TEST(PrefabArchetype_VariantBase) {
    TargetScene scene("prefab-apply-target-variant-base");
    REQUIRE(scene.Build(NestKind::Variant));
    auto variant = scene.save.Archetype(VariantId);
    auto pair = scene.save.Archetype(PairId);
    auto outer = scene.save.Archetype(OuterId);
    REQUIRE(variant && pair && outer);
    CHECK(variant.Value().archetype->VariantBase() == FixedId(PairId));
    CHECK(pair.Value().archetype->VariantBase().IsNull());
    CHECK(outer.Value().archetype->VariantBase().IsNull());
    const PrefabInstanceRecord* record = scene.save.side.prefabs->FindInstance(scene.instance);
    REQUIRE(record != nullptr);
    CHECK(record->archetype->VariantBase().IsNull());

    auto layered = PlaceLayered(scene.save, MidNestedNode, VariantId);
    REQUIRE(layered);
    const PrefabInstanceRecord* layeredRecord =
        scene.save.side.prefabs->FindInstance(layered.Value());
    REQUIRE(layeredRecord != nullptr);
    REQUIRE(!layeredRecord->archetype->LayeredNested().IsEmpty());
    CHECK(layeredRecord->archetype->VariantBase() == FixedId(PairId));

    // V 없는 variant는 기준과 노드 모양이 같고 기준만 다르다.
    REQUIRE(scene.save.NewPrefab(SecondVariantId, SecondVariantPath));
    auto empty = PlaceVariantEdit(scene.save, PairId, SecondVariantId);
    REQUIRE(empty);
    REQUIRE(scene.save.Save(VariantInput(scene.save, empty.Value()), SecondVariantId));
    auto plain = scene.save.Archetype(SecondVariantId);
    REQUIRE(plain);
    CHECK(plain.Value().archetype->VariantBase() == FixedId(PairId));
    Allocator& allocator = scene.save.scene.env.allocator;
    auto differs =
        SamePrefabArchetypeShape(allocator, *plain.Value().archetype, *pair.Value().archetype);
    REQUIRE(differs);
    CHECK(!differs.Value());
    auto same =
        SamePrefabArchetypeShape(allocator, *plain.Value().archetype, *plain.Value().archetype);
    REQUIRE(same);
    CHECK(same.Value());
}

// 목표 표(16.29.13절): 비variant P가 variant N을 [N1]로 품고 I가 G를 더하면 표는 P(Root), G
// (InstanceAdded), N(Nested), Q(Base — 접두 [N1]), G1(VariantAdded — [N1, G1])이다. 너비 우선,
// 같은 부모 아래 (접두, asset) 순이다. 항목은 가장 안쪽 목표에 닿고, revision은 공급 원형 값이다.
TEST(PrefabApplyPlan_TargetsTable) {
    TargetScene scene("prefab-apply-target-table");
    REQUIRE(scene.Build(NestKind::Variant));
    REQUIRE(scene.EditCommon());
    const Guid firstPath[] = {FirstInstance, VariantNestedNode};
    auto first = FindPrefabNode(*scene.save.side.prefabs, scene.instance,
                                Span<const Guid>(firstPath), scene.nodes.extra);
    REQUIRE(first);
    REQUIRE(SetScore(*scene.save.side.world, first.Value(), VariantScore));
    Allocator& allocator = scene.save.scene.env.allocator;
    PrefabApplyPlan plan(allocator);
    REQUIRE(scene.Plan(0, plan));
    REQUIRE(plan.targets.Size() == 5);
    CHECK(plan.target == 0);

    const Guid nPrefix[] = {FirstInstance};
    const Guid gPrefix[] = {LayerNode};
    const uint32 p = TargetIndexOf(plan, OuterId, {});
    const uint32 g = TargetIndexOf(plan, DuoId, Span<const Guid>(gPrefix));
    const uint32 n = TargetIndexOf(plan, VariantId, Span<const Guid>(nPrefix));
    const uint32 q = TargetIndexOf(plan, PairId, Span<const Guid>(nPrefix));
    const uint32 g1 = TargetIndexOf(plan, DuoId, Span<const Guid>(firstPath));
    CHECK(p == 0);
    CheckTarget(plan, p, 0, Step::Root, false);
    CheckTarget(plan, g, p, Step::InstanceAdded, false);
    CheckTarget(plan, n, p, Step::Nested, true);
    CheckTarget(plan, q, n, Step::Base, false);
    CheckTarget(plan, g1, n, Step::VariantAdded, false);
    // 너비 우선: P 자식(접두 순) 다음 N 자식(빈 rel의 Q가 앞).
    const bool layerFirst = GuidLess(LayerNode, FirstInstance);
    CHECK(g == (layerFirst ? 1u : 2u));
    CHECK(n == (layerFirst ? 2u : 1u));
    CHECK(q == 3);
    CHECK(g1 == 4);

    auto variantArchetype = scene.save.Archetype(VariantId);
    auto pairArchetype = scene.save.Archetype(PairId);
    REQUIRE(variantArchetype && pairArchetype);
    CHECK(plan.targets[n].revision == variantArchetype.Value().archetype->ResolvedRevision());
    CHECK(plan.targets[q].revision == pairArchetype.Value().archetype->ResolvedRevision());

    const PrefabOverrideSet& set = plan.set;
    REQUIRE(plan.valueTargets.Size() == set.values.Size());
    const Guid score = FieldOf<SaveActor>("score");
    const usize keeperScore = TargetValueOf(set, TargetAddressOf(set, {}, scene.keeper), score);
    const usize targetScore = TargetValueOf(
        set, TargetAddressOf(set, Span<const Guid>(nPrefix), scene.nodes.target), score);
    const usize layerScore = TargetValueOf(
        set, TargetAddressOf(set, Span<const Guid>(gPrefix), scene.nodes.extra), score);
    const usize firstScore = TargetValueOf(
        set, TargetAddressOf(set, Span<const Guid>(firstPath), scene.nodes.extra), score);
    REQUIRE(keeperScore < set.values.Size());
    REQUIRE(targetScore < set.values.Size());
    REQUIRE(layerScore < set.values.Size());
    REQUIRE(firstScore < set.values.Size());
    CHECK(plan.valueTargets[keeperScore] == p);
    CHECK(plan.valueTargets[targetScore] == q);
    CHECK(plan.valueTargets[layerScore] == g);
    CHECK(plan.valueTargets[firstScore] == g1);
    // 목표 0 plan의 origins는 항등이다.
    REQUIRE(plan.valueOrigins.Size() == set.values.Size());
    for (usize index = 0; index < plan.valueOrigins.Size(); ++index) {
        CHECK(plan.valueOrigins[index] == index);
    }
}

// 참조 제한(16.29.13절 닿는 목표): N 안 노드의 값·추가 노드가 N 밖(P 본문)을 가리키면 P까지만
// 닿는다(SoftEntityId·객체 참조 모두). N 안을 가리키면 N에 닿는다.
TEST(PrefabApplyPlan_ReachLimitedByReference) {
    TargetScene scene("prefab-apply-target-reach");
    REQUIRE(scene.Build(NestKind::Pair));
    REQUIRE(scene.EditCommon());
    REQUIRE(scene.AddParts());
    PrefabApplyPlan plan(scene.save.scene.env.allocator);
    REQUIRE(scene.Plan(0, plan));
    const uint32 n = TargetIndexOf(plan, PairId, scene.PairPath());
    REQUIRE(n < plan.targets.Size());
    CheckTarget(plan, n, 0, Step::Nested, false);

    const PrefabOverrideSet& set = plan.set;
    const Guid target = FieldOf<SaveActor>("target");
    const uint32 holderAddress = TargetAddressOf(set, scene.PairPath(), scene.nodes.holder);
    const uint32 targetAddress = TargetAddressOf(set, scene.PairPath(), scene.nodes.target);
    const usize outward = TargetValueOf(set, holderAddress, target);
    const usize inward = TargetValueOf(set, targetAddress, target);
    const usize score = TargetValueOf(set, targetAddress, FieldOf<SaveActor>("score"));
    REQUIRE(outward < set.values.Size());
    REQUIRE(inward < set.values.Size());
    REQUIRE(score < set.values.Size());
    CHECK(plan.valueTargets[outward] == 0);
    CHECK(plan.valueTargets[inward] == n);
    CHECK(plan.valueTargets[score] == n);

    const usize keeperPart = TargetAddedOf(set, KeeperPartNode);
    const usize outerPart = TargetAddedOf(set, OuterPartNode);
    const usize innerPart = TargetAddedOf(set, InnerPartNode);
    const usize targetPart = TargetAddedOf(set, TargetPartNode);
    REQUIRE(keeperPart < set.added.Size());
    REQUIRE(outerPart < set.added.Size());
    REQUIRE(innerPart < set.added.Size());
    REQUIRE(targetPart < set.added.Size());
    REQUIRE(plan.addedTargets.Size() == set.added.Size());
    CHECK(plan.addedTargets[keeperPart] == 0);
    CHECK(plan.addedTargets[outerPart] == 0);
    CHECK(plan.addedTargets[innerPart] == n);
    CHECK(plan.addedTargets[targetPart] == n);
}

// 묶음(16.29.13절 닿는 목표): variant P에서 I가 더한 최상위 Actor와 그 Component는 한 묶음이라
// 기준 Q까지 닿는다. 묶음의 한 원소(Actor의 SoftEntityId)가 층 G 노드를 가리키면 묶음 전체가
// P까지다. 층 머리 G 추가 항목은 G 아래 항목에 묶이지 않고 Q에 닿는다.
TEST(PrefabApplyPlan_ReachAddedGroup) {
    TargetScene scene("prefab-apply-target-group");
    REQUIRE(scene.BuildVariantRoot());
    REQUIRE(scene.EditVariantRoot());
    PrefabApplyPlan plan(scene.save.scene.env.allocator);
    REQUIRE(scene.Plan(0, plan));
    const Guid gPrefix[] = {LayerNode};
    const uint32 q = TargetIndexOf(plan, PairId, {});
    const uint32 g = TargetIndexOf(plan, DuoId, Span<const Guid>(gPrefix));
    REQUIRE(q < plan.targets.Size());
    REQUIRE(g < plan.targets.Size());

    const PrefabOverrideSet& set = plan.set;
    const usize linkedActor = TargetAddedOf(set, LinkedActorNode);
    const usize linkedPart = TargetAddedOf(set, LinkedPartNode);
    const usize plainActor = TargetAddedOf(set, PlainActorNode);
    const usize plainPart = TargetAddedOf(set, PlainPartNode);
    const usize layerHead = TargetAddedOf(set, LayerNode);
    REQUIRE(linkedActor < set.added.Size());
    REQUIRE(linkedPart < set.added.Size());
    REQUIRE(plainActor < set.added.Size());
    REQUIRE(plainPart < set.added.Size());
    REQUIRE(layerHead < set.added.Size());
    CHECK(plan.addedTargets[linkedActor] == 0);
    CHECK(plan.addedTargets[linkedPart] == 0);
    CHECK(plan.addedTargets[plainActor] == q);
    CHECK(plan.addedTargets[plainPart] == q);
    CHECK(plan.addedTargets[layerHead] == q);
    const usize layerScore =
        TargetValueOf(set, TargetAddressOf(set, Span<const Guid>(gPrefix), scene.nodes.extra),
                      FieldOf<SaveActor>("score"));
    REQUIRE(layerScore < set.values.Size());
    CHECK(plan.valueTargets[layerScore] == g);
}

// variant 뿌리 걸음(16.29.13절 걸음 가리기): variant P에서 표는 P(Root, variant), Q(Base), G
// (InstanceAdded), G1(VariantAdded)이다. I가 더한 G 아래 항목은 InstanceAdded 목표에 닿는다(Q에도
// [G]가 없어 VariantAdded로 가면 V에 엉뚱한 빼기가 걸린다).
TEST(PrefabApplyPlan_StepVariantInstanceAdded) {
    TargetScene scene("prefab-apply-target-variant-step");
    REQUIRE(scene.BuildVariantRoot());
    REQUIRE(scene.EditVariantRoot());
    PrefabApplyPlan plan(scene.save.scene.env.allocator);
    REQUIRE(scene.Plan(0, plan));
    REQUIRE(plan.targets.Size() == 4);
    const Guid gPrefix[] = {LayerNode};
    const Guid g1Prefix[] = {VariantNestedNode};
    const uint32 q = TargetIndexOf(plan, PairId, {});
    const uint32 g = TargetIndexOf(plan, DuoId, Span<const Guid>(gPrefix));
    const uint32 g1 = TargetIndexOf(plan, DuoId, Span<const Guid>(g1Prefix));
    CheckTarget(plan, 0, 0, Step::Root, true);
    CheckTarget(plan, q, 0, Step::Base, false);
    CheckTarget(plan, g, 0, Step::InstanceAdded, false);
    CheckTarget(plan, g1, 0, Step::VariantAdded, false);
    CHECK(q == 1);

    const PrefabOverrideSet& set = plan.set;
    const Guid score = FieldOf<SaveActor>("score");
    const usize targetScore =
        TargetValueOf(set, TargetAddressOf(set, {}, scene.nodes.target), score);
    const usize layerScore = TargetValueOf(
        set, TargetAddressOf(set, Span<const Guid>(gPrefix), scene.nodes.extra), score);
    const usize firstScore = TargetValueOf(
        set, TargetAddressOf(set, Span<const Guid>(g1Prefix), scene.nodes.extra), score);
    REQUIRE(targetScore < set.values.Size());
    REQUIRE(layerScore < set.values.Size());
    REQUIRE(firstScore < set.values.Size());
    CHECK(plan.valueTargets[targetScore] == q);
    CHECK(plan.valueTargets[layerScore] == g);
    CHECK(plan.valueTargets[firstScore] == g1);
}

// 목표 기준 plan(16.29.13절 2–6): N 목표 plan은 N에 닿는 항목만 접두를 벗겨 남기고 번호를 새로
// 매긴다. SoftEntityId는 N frame이고, origins는 P plan 번호다. 남은 추가 노드 사이 링크는 새
// 번호로 이어진다. 목표 표·instanceGuid·asset은 P plan 그대로다.
TEST(PrefabApplyPlan_TargetPlanStripsAndRemaps) {
    TargetScene scene("prefab-apply-target-strip");
    REQUIRE(scene.Build(NestKind::Pair));
    REQUIRE(scene.EditCommon());
    REQUIRE(scene.AddParts());
    Allocator& allocator = scene.save.scene.env.allocator;
    PrefabApplyPlan base(allocator);
    REQUIRE(scene.Plan(0, base));
    const uint32 n = TargetIndexOf(base, PairId, scene.PairPath());
    REQUIRE(n < base.targets.Size());
    PrefabApplyPlan plan(allocator);
    REQUIRE(scene.Plan(n, plan));
    CHECK(plan.target == n);
    CHECK(plan.targets.Size() == base.targets.Size());
    CHECK(plan.instanceGuid == base.instanceGuid);
    CHECK(plan.asset == base.asset);
    CHECK(!plan.variant);

    const PrefabOverrideSet& set = plan.set;
    for (usize index = 0; index < set.addresses.Size(); ++index) {
        CHECK(set.addresses[index].instancePath.IsEmpty());
    }

    const Guid target = FieldOf<SaveActor>("target");
    const Guid score = FieldOf<SaveActor>("score");
    const uint32 holderAddress = TargetAddressOf(set, {}, scene.nodes.holder);
    const uint32 targetAddress = TargetAddressOf(set, {}, scene.nodes.target);
    REQUIRE(targetAddress != 0);
    CHECK(TargetValueOf(set, holderAddress, target) == set.values.Size());
    CHECK(TargetValueOf(set, TargetAddressOf(set, {}, scene.keeper), score) == set.values.Size());
    REQUIRE(set.values.Size() == 2);
    const usize inward = TargetValueOf(set, targetAddress, target);
    const usize targetScore = TargetValueOf(set, targetAddress, score);
    REQUIRE(inward < set.values.Size());
    REQUIRE(targetScore < set.values.Size());
    CHECK(TargetPayloadIs(allocator, set.values[inward].payload.View(),
                          DerivePrefabAddressEntity({}, scene.nodes.holder)));
    CHECK(plan.values[inward] == PrefabApplyClass::Applicable);
    CHECK(plan.values[targetScore] == PrefabApplyClass::Applicable);

    // origins: P plan의 같은 항목이다(P plan 값은 A frame).
    const PrefabOverrideSet& baseSet = base.set;
    const uint32 baseTarget = TargetAddressOf(baseSet, scene.PairPath(), scene.nodes.target);
    const usize baseInward = TargetValueOf(baseSet, baseTarget, target);
    REQUIRE(baseInward < baseSet.values.Size());
    CHECK(TargetPayloadIs(allocator, baseSet.values[baseInward].payload.View(),
                          DerivePrefabAddressEntity(scene.PairPath(), scene.nodes.holder)));
    REQUIRE(plan.valueOrigins.Size() == set.values.Size());
    CHECK(plan.valueOrigins[inward] == baseInward);
    CHECK(plan.valueOrigins[targetScore] == TargetValueOf(baseSet, baseTarget, score));
    REQUIRE(plan.valueTargets.Size() == set.values.Size());
    CHECK(plan.valueTargets[inward] == n);

    // 추가 노드: N에 닿는 inner·target part만 남고 부모는 새 주소다.
    REQUIRE(set.added.Size() == 2);
    const usize innerPart = TargetAddedOf(set, InnerPartNode);
    const usize targetPart = TargetAddedOf(set, TargetPartNode);
    REQUIRE(innerPart < set.added.Size());
    REQUIRE(targetPart < set.added.Size());
    CHECK(set.added[innerPart].parent == holderAddress);
    CHECK(set.added[targetPart].parent == targetAddress);
    CHECK(TargetHasLink(plan, PrefabOverrideEntryRef{Kind::Added, static_cast<uint32>(targetPart)},
                        innerPart));
    REQUIRE(plan.addedOrigins.Size() == set.added.Size());
    CHECK(plan.addedOrigins[innerPart] == TargetAddedOf(baseSet, InnerPartNode));
    CHECK(plan.addedOrigins[targetPart] == TargetAddedOf(baseSet, TargetPartNode));
}

// 다시 분류(16.29.13절 5): Mid 목표 plan에서 Mid 중첩 [M1] 노드에 더한 Component가 Mid 본문
// Component를 가리키면 다른 층을 가리켜 CrossLayer이고(P plan에서는 둘 다 층 [N1]이라 Applicable),
// Mid 본문 link.strong → [M1] 노드는 행으로 담을 자리라 Applicable이다. 인스턴스 밖 Actor를
// 가리키는 SoftEntityId는 External이다. G 목표 plan에서 G root transform은 Placement다(P plan에서는
// Applicable).
TEST(PrefabApplyPlan_TargetPlanReclassifies) {
    TargetScene scene("prefab-apply-target-reclassify");
    REQUIRE(scene.Build(NestKind::Mid));
    World& world = *scene.save.side.world;
    PrefabWorld& prefabs = *scene.save.side.prefabs;
    Allocator& allocator = scene.save.scene.env.allocator;
    const Guid nPrefix[] = {FirstInstance};
    auto iLink = FindPrefabNode(prefabs, scene.instance, Span<const Guid>(nPrefix), scene.link);
    REQUIRE(iLink);
    const PathStep strongPath[] = {{FieldOf<PrefabLinkActor>("strong"), 0, PathSelector::None}};
    REQUIRE(WriteReference(allocator, world, iLink.Value(), strongPath, scene.iHolder,
                           ValueKind::ObjectReference));
    auto innerPart = world.AddComponent<SaveComponent>(scene.iHolder);
    auto outerPart = world.AddComponent<SaveComponent>(iLink.Value());
    REQUIRE(innerPart && outerPart);
    REQUIRE(TargetLink(world, innerPart.Value(), outerPart.Value()));
    REQUIRE(scene.table.Add(innerPart.Value(), InnerPartNode));
    REQUIRE(scene.table.Add(outerPart.Value(), OuterPartNode));
    const ObjectHandle outsider = scene.save.Spawn<SaveActor>();
    REQUIRE(!outsider.IsNull());
    REQUIRE(SetSoftEntity(world, scene.iHolder, EntityOf(world, outsider)));
    auto root =
        world.With<Actor>(scene.iSub, [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(root);
    REQUIRE(world
                .With<SceneComponent>(root.Value(),
                                      [](SceneComponent& value) noexcept {
                                          return value.SetRelativeLocation(
                                              Vec3d(LayerMoveX, 0.0, 0.0));
                                      })
                .IsOk());

    PrefabApplyPlan base(allocator);
    REQUIRE(scene.Plan(0, base));
    const Guid gPrefix[] = {LayerNode};
    const uint32 n = TargetIndexOf(base, LinkId, Span<const Guid>(nPrefix));
    const uint32 m = TargetIndexOf(base, PairId, scene.PairPath());
    const uint32 g = TargetIndexOf(base, DuoId, Span<const Guid>(gPrefix));
    REQUIRE(n < base.targets.Size());
    REQUIRE(m < base.targets.Size());
    REQUIRE(g < base.targets.Size());
    CheckTarget(base, m, n, Step::Nested, false);

    const Guid strong = FieldOf<PrefabLinkActor>("strong");
    const Guid target = FieldOf<SaveActor>("target");
    const PrefabOverrideSet& baseSet = base.set;
    const usize baseStrong = TargetValueOf(
        baseSet, TargetAddressOf(baseSet, Span<const Guid>(nPrefix), scene.link), strong);
    const usize baseOutside = TargetValueOf(
        baseSet, TargetAddressOf(baseSet, scene.PairPath(), scene.nodes.holder), target);
    const usize baseMove = TargetRootMoveOf(baseSet, LayerNode);
    REQUIRE(baseStrong < baseSet.values.Size());
    REQUIRE(baseOutside < baseSet.values.Size());
    REQUIRE(baseMove < baseSet.values.Size());
    CHECK(base.values[baseStrong] == PrefabApplyClass::Applicable);
    CHECK(base.values[baseOutside] == PrefabApplyClass::External);
    CHECK(base.values[baseMove] == PrefabApplyClass::Applicable);
    CHECK(base.valueTargets[baseStrong] == n);
    CHECK(base.valueTargets[baseOutside] == m);
    CHECK(base.valueTargets[baseMove] == g);
    const usize baseInner = TargetAddedOf(baseSet, InnerPartNode);
    REQUIRE(baseInner < baseSet.added.Size());
    CHECK(base.added[baseInner] == PrefabApplyClass::Applicable);
    CHECK(base.addedTargets[baseInner] == n);

    PrefabApplyPlan mid(allocator);
    REQUIRE(scene.Plan(n, mid));
    const Guid mPrefix[] = {MidNestedNode};
    const usize midStrong =
        TargetValueOf(mid.set, TargetAddressOf(mid.set, {}, scene.link), strong);
    const usize midOutside = TargetValueOf(
        mid.set, TargetAddressOf(mid.set, Span<const Guid>(mPrefix), scene.nodes.holder), target);
    REQUIRE(midStrong < mid.set.values.Size());
    REQUIRE(midOutside < mid.set.values.Size());
    CHECK(mid.values[midStrong] == PrefabApplyClass::Applicable);
    const usize midInner = TargetAddedOf(mid.set, InnerPartNode);
    REQUIRE(midInner < mid.set.added.Size());
    CHECK(mid.added[midInner] == PrefabApplyClass::CrossLayer);
    CHECK(mid.values[midOutside] == PrefabApplyClass::External);
    REQUIRE(mid.layers.Size() == mid.set.addresses.Size());
    CHECK(mid.layers[TargetAddressOf(mid.set, Span<const Guid>(mPrefix), scene.nodes.holder) - 1] ==
          MidNestedNode);

    PrefabApplyPlan layer(allocator);
    REQUIRE(scene.Plan(g, layer));
    const usize layerMove = TargetRootMoveOf(layer.set, Guid{});
    REQUIRE(layerMove < layer.set.values.Size());
    CHECK(layer.values[layerMove] == PrefabApplyClass::Placement);
}

// 입력 검사(16.29.13절): archetypes 없이 target이 0이 아니거나 target이 목표 표 밖이거나
// variant 표지가 원형과 다르면 InvalidArgument다. archetypes 없는 0 목표 plan은 표가 P 하나다.
TEST(PrefabApplyPlan_TargetRequiresArchetypes) {
    TargetScene scene("prefab-apply-target-input");
    REQUIRE(scene.Build(NestKind::Pair));
    REQUIRE(scene.EditCommon());
    Allocator& allocator = scene.save.scene.env.allocator;
    PrefabApplyPlan plan(allocator);
    REQUIRE(scene.Plan(0, plan));
    const uint32 count = static_cast<uint32>(plan.targets.Size());
    REQUIRE(count == 3);

    PrefabApplyPlan rejected(allocator);
    auto noArchetypes = scene.Plan(1, rejected, false);
    REQUIRE(!noArchetypes);
    CHECK(noArchetypes.Error() == ErrorCode::InvalidArgument);
    auto outside = scene.Plan(count, rejected);
    REQUIRE(!outside);
    CHECK(outside.Error() == ErrorCode::InvalidArgument);
    scene.variant = true;
    auto wrongVariant = scene.Plan(0, rejected);
    REQUIRE(!wrongVariant);
    CHECK(wrongVariant.Error() == ErrorCode::InvalidArgument);
    scene.variant = false;

    PrefabApplyPlan rootOnly(allocator);
    REQUIRE(scene.Plan(0, rootOnly, false));
    REQUIRE(rootOnly.targets.Size() == 1);
    CHECK(rootOnly.targets[0].asset == FixedId(OuterId));
    CHECK(rootOnly.targets[0].step == Step::Root);
    REQUIRE(rootOnly.valueTargets.Size() == rootOnly.set.values.Size());
    for (const uint32 reach : rootOnly.valueTargets) {
        CHECK(reach == 0);
    }
}

// 고른 항목 옮기기(16.29.13절): P plan 번호로 고른 항목 가운데 N에 닿는 항목은 N plan 번호로
// 옮기고, 닿지 않는 항목은 빼고 Skipped 진단을 낸다. 겹친 항목은 한 번이다.
TEST(PrefabApplyPlan_TranslateSelection) {
    TargetScene scene("prefab-apply-target-translate");
    REQUIRE(scene.Build(NestKind::Pair));
    REQUIRE(scene.EditCommon());
    Allocator& allocator = scene.save.scene.env.allocator;
    PrefabApplyPlan base(allocator);
    REQUIRE(scene.Plan(0, base));
    const uint32 n = TargetIndexOf(base, PairId, scene.PairPath());
    PrefabApplyPlan plan(allocator);
    REQUIRE(scene.Plan(n, plan));

    const Guid score = FieldOf<SaveActor>("score");
    const uint32 keeperScore = static_cast<uint32>(
        TargetValueOf(base.set, TargetAddressOf(base.set, {}, scene.keeper), score));
    const uint32 targetScore = static_cast<uint32>(TargetValueOf(
        base.set, TargetAddressOf(base.set, scene.PairPath(), scene.nodes.target), score));
    REQUIRE(keeperScore < base.set.values.Size());
    REQUIRE(targetScore < base.set.values.Size());
    const PrefabOverrideEntryRef picked[] = {
        {Kind::Value, targetScore}, {Kind::Value, keeperScore}, {Kind::Value, targetScore}};
    Array<PrefabOverrideEntryRef> out(allocator);
    Array<PrefabOverrideIssue> issues(allocator);
    REQUIRE(TranslatePrefabApplySelection(base, plan, picked, out, &issues));
    REQUIRE(out.Size() == 1);
    CHECK(out[0].kind == Kind::Value);
    CHECK(out[0].entry ==
          TargetValueOf(plan.set, TargetAddressOf(plan.set, {}, scene.nodes.target), score));
    CHECK(issues.Size() == 1);
    CHECK(TargetHasSkipped(issues.View(), Kind::Value, keeperScore));

    // base가 P plan이 아니거나 target이 목표 plan이 아니면 InvalidArgument다(범위 안 번호로 본다).
    const PrefabOverrideEntryRef first[] = {{Kind::Value, 0}};
    auto swapped = TranslatePrefabApplySelection(plan, base, first, out, nullptr);
    REQUIRE(!swapped);
    CHECK(swapped.Error() == ErrorCode::InvalidArgument);
    CHECK(out.IsEmpty());
    auto same = TranslatePrefabApplySelection(base, base, first, out, nullptr);
    REQUIRE(!same);
    CHECK(same.Error() == ErrorCode::InvalidArgument);
    PrefabApplyPlan other(allocator);
    REQUIRE(scene.Plan(n, other));
    other.targets[n].revision = ContentHash{};
    auto mismatched = TranslatePrefabApplySelection(base, other, first, out, nullptr);
    REQUIRE(!mismatched);
    CHECK(mismatched.Error() == ErrorCode::InvalidArgument);
    const PrefabOverrideEntryRef outside[] = {
        {Kind::Value, static_cast<uint32>(base.set.values.Size())}};
    auto bad = TranslatePrefabApplySelection(base, plan, outside, out, nullptr);
    REQUIRE(!bad);
    CHECK(bad.Error() == ErrorCode::InvalidArgument);
}

// 낡은 I 거부(16.29.13절 0): 중첩 N(Pair)을 다시 저장한 뒤 전파 전 I로 N 목표 plan을 만들면
// InvalidArgument다. 0 목표 plan은 그대로 된다.
TEST(PrefabApplyPlan_TargetRejectsStaleInstance) {
    TargetScene scene("prefab-apply-target-stale");
    REQUIRE(scene.Build(NestKind::Pair));
    REQUIRE(scene.EditCommon());
    Allocator& allocator = scene.save.scene.env.allocator;
    PrefabApplyPlan base(allocator);
    REQUIRE(scene.Plan(0, base));
    const uint32 n = TargetIndexOf(base, PairId, scene.PairPath());
    REQUIRE(n < base.targets.Size());

    World& world = *scene.save.side.world;
    const ObjectHandle pair[] = {world.FindActorByEntityId(scene.nodes.holder),
                                 world.FindActorByEntityId(scene.nodes.target)};
    REQUIRE(!pair[0].IsNull());
    REQUIRE(!pair[1].IsNull());
    REQUIRE(SetScore(world, pair[0], RevisedScore));
    REQUIRE(scene.save.Save(MakePrefabBodySaveInput(pair), PairId));

    PrefabApplyPlan stale(allocator);
    auto rejected = scene.Plan(n, stale);
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::InvalidArgument);
    PrefabApplyPlan again(allocator);
    REQUIRE(scene.Plan(0, again));
}

// key·삭제 항목(16.29.13절 2–6): Mid 본문 scorer의 scores key는 Mid에, [M1] target 삭제는 M(Pair)에
// 닿는다. Mid 목표 plan은 둘 다 남기고(삭제 주소는 [M1] 경로), M 목표 plan은 삭제만 남긴다(빈
// 경로). typeVersions는 남긴 값·key 노드 타입 행만 두고 origins·targets는 P plan 번호다. 고른
// 항목 옮기기도 key·삭제를 옮긴다.
TEST(PrefabApplyPlan_TargetPlanKeysAndRemoved) {
    TargetScene scene("prefab-apply-target-keys");
    REQUIRE(scene.Build(NestKind::Mid));
    World& world = *scene.save.side.world;
    PrefabWorld& prefabs = *scene.save.side.prefabs;
    Allocator& allocator = scene.save.scene.env.allocator;
    const Guid nPrefix[] = {FirstInstance};
    auto iScorer = FindPrefabNode(prefabs, scene.instance, Span<const Guid>(nPrefix), scene.scorer);
    REQUIRE(iScorer);
    REQUIRE(world
                .With<PrefabOverrideActor>(
                    iScorer.Value(),
                    [](PrefabOverrideActor& value) noexcept {
                        return value.scores.InsertOrAssign(TargetScoreKey, NestedScore).IsOk();
                    })
                .IsOk());
    REQUIRE(SetScore(world, scene.iExtra, LayerScore));
    REQUIRE(world.DestroyActor(scene.iTarget));

    PrefabApplyPlan base(allocator);
    REQUIRE(scene.Plan(0, base));
    const Guid gPrefix[] = {LayerNode};
    const uint32 n = TargetIndexOf(base, LinkId, Span<const Guid>(nPrefix));
    const uint32 m = TargetIndexOf(base, PairId, scene.PairPath());
    const uint32 g = TargetIndexOf(base, DuoId, Span<const Guid>(gPrefix));
    REQUIRE(n < base.targets.Size());
    REQUIRE(m < base.targets.Size());
    REQUIRE(g < base.targets.Size());
    const PrefabOverrideSet& baseSet = base.set;
    REQUIRE(baseSet.keys.Size() == 1);
    REQUIRE(baseSet.removed.Size() == 1);
    CHECK(baseSet.keys[0].address ==
          TargetAddressOf(baseSet, Span<const Guid>(nPrefix), scene.scorer));
    CHECK(baseSet.removed[0] == TargetAddressOf(baseSet, scene.PairPath(), scene.nodes.target));
    REQUIRE(base.keyTargets.Size() == 1);
    REQUIRE(base.removedTargets.Size() == 1);
    CHECK(base.keyTargets[0] == n);
    CHECK(base.removedTargets[0] == m);
    const Guid scorerType = GeneratedType<PrefabOverrideActor>::Id();
    const Guid saveType = GeneratedType<SaveActor>::Id();
    CHECK(TargetHasType(baseSet, scorerType));
    CHECK(TargetHasType(baseSet, saveType));

    PrefabApplyPlan mid(allocator);
    REQUIRE(scene.Plan(n, mid));
    const Guid mPrefix[] = {MidNestedNode};
    REQUIRE(mid.set.keys.Size() == 1);
    CHECK(mid.set.keys[0].address == TargetAddressOf(mid.set, {}, scene.scorer));
    CHECK(TargetSameBytes(mid.set.keys[0].key, baseSet.keys[0].key));
    CHECK(TargetSameBytes(mid.set.keys[0].value, baseSet.keys[0].value));
    REQUIRE(mid.set.removed.Size() == 1);
    CHECK(mid.set.removed[0] ==
          TargetAddressOf(mid.set, Span<const Guid>(mPrefix), scene.nodes.target));
    REQUIRE(mid.keyOrigins.Size() == 1);
    REQUIRE(mid.removedOrigins.Size() == 1);
    CHECK(mid.keyOrigins[0] == 0);
    CHECK(mid.removedOrigins[0] == 0);
    CHECK(mid.keyTargets[0] == n);
    CHECK(mid.removedTargets[0] == m);
    CHECK(mid.keys[0] == PrefabApplyClass::Applicable);
    CHECK(mid.removed[0] == PrefabApplyClass::Applicable);
    CHECK(TargetHasType(mid.set, scorerType));
    CHECK(!TargetHasType(mid.set, saveType));

    PrefabApplyPlan pair(allocator);
    REQUIRE(scene.Plan(m, pair));
    CHECK(pair.set.keys.IsEmpty());
    CHECK(pair.set.values.IsEmpty());
    REQUIRE(pair.set.removed.Size() == 1);
    CHECK(pair.set.removed[0] == TargetAddressOf(pair.set, {}, scene.nodes.target));
    CHECK(pair.set.typeVersions.IsEmpty());

    PrefabApplyPlan layer(allocator);
    REQUIRE(scene.Plan(g, layer));
    CHECK(TargetHasType(layer.set, saveType));
    CHECK(!TargetHasType(layer.set, scorerType));

    const PrefabOverrideEntryRef picked[] = {{Kind::Key, 0}, {Kind::Removed, 0}};
    Array<PrefabOverrideEntryRef> out(allocator);
    Array<PrefabOverrideIssue> issues(allocator);
    REQUIRE(TranslatePrefabApplySelection(base, mid, picked, out, &issues));
    REQUIRE(out.Size() == 2);
    CHECK(out[0] == (PrefabOverrideEntryRef{Kind::Key, 0}));
    CHECK(out[1] == (PrefabOverrideEntryRef{Kind::Removed, 0}));
    CHECK(issues.IsEmpty());
    REQUIRE(TranslatePrefabApplySelection(base, pair, picked, out, &issues));
    REQUIRE(out.Size() == 1);
    CHECK(out[0] == (PrefabOverrideEntryRef{Kind::Removed, 0}));
    CHECK(TargetHasSkipped(issues.View(), Kind::Key, 0));
}

} // namespace rocks::prefab_placement_test::apply_target_file
