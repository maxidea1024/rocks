#include "PrefabExpandTestScene.h"

// Cooked 층 원형과 층 있는 집합 펼치기 시험이다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B9
// 2·5 PF8b2a): Cooked 기준·층으로 만든 층 원형의 모양과 추적 spawn, 기준·층 구성이 섞인 입력 거부,
// ExpandPrefabOverrideSet(E, S, [G])가 층 원형 + S 추적 spawn과 같은 값을 내는 것을 Editor·Cooked
// 두 구성에서 본다.
using namespace rocks;
using world_fixture::SaveActor;

namespace prefab_layered_cooked_tests_file {

using namespace rocks::prefab_expand_test_support;

// 시험의 기준 prefab이다.
constexpr AssetId CookedLayerBase{Guid{0x434c415942000000ull, 1}};
// 층 원형 추적 spawn의 instanceGuid다.
constexpr Guid CookedLayerInstance{0x434c415949000000ull, 1};
// 시험 장면 문맥 번호다(다른 시험 장면과 겹치지 않는다).
constexpr uint64 CookedLayerContext = 43;
constexpr uint64 ExpandNestedEditorContext = 44;
constexpr uint64 ExpandNestedCookedContext = 45;

// roots 본문 asset의 평범한 원형이다(실패는 빈 원형).
SharedPtr<const PrefabArchetype> PlainIn(ExpandScene& scene, Span<const ObjectHandle> roots,
                                         AssetId asset,
                                         ClassDefaultsConfiguration configuration) noexcept {
    InputBuilder builder(scene, asset);
    builder.Add(scene.PlainInput(roots, asset));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    if (!Resolve(scene, builder, out, failure, configuration)) {
        return {};
    }

    return out.root;
}

Result<SharedPtr<const PrefabArchetype>>
LayerOf(ExpandScene& scene, const SharedPtr<const PrefabArchetype>& base,
        const PrefabOverrideSet& set, Span<const SharedPtr<const PrefabArchetype>> nested,
        AssetDiagnostic* failure = nullptr) noexcept {
    return MakePrefabLayeredArchetype(scene.allocator, scene.types, &scene.names, base, set, nested,
                                      nullptr, failure);
}

// 원형을 추적 spawn한다(층 원형은 추적 spawn만 받는다).
Result<PrefabSpawnResult> TrackedSpawn(ExpandScene& scene,
                                       const SharedPtr<const PrefabArchetype>& archetype,
                                       const PrefabOverrideSet* set, Span<ObjectHandle> nodes,
                                       Guid instance) noexcept {
    SpawnPrefabParams params;
    params.level = scene.target->PersistentLevel();
    params.overrides = set;
    params.tracked = true;
    params.instanceGuid = instance;
    return SpawnPrefabArchetype(*scene.prefabs, archetype, params, nodes, nullptr, nullptr);
}

// target World Actor의 Entity ID다.
Guid EntityOf(ExpandScene& scene, ObjectHandle actor) noexcept {
    auto entity = scene.target->With<Actor>(
        actor, [](Actor& value) noexcept { return value.GetEntityGuid(); });
    return entity ? entity.Value() : Guid{};
}

// 원형 archetype의 (path, node) 노드 handle이다(없거나 만들지 않았으면 null).
ObjectHandle SpawnedNode(const PrefabArchetype& archetype, Span<const ObjectHandle> nodes,
                         Span<const Guid> path, Guid node) noexcept {
    auto found = archetype.FindNode(path, node);
    return found ? nodes[found.Value()] : ObjectHandle{};
}

// configuration 구성에서 E + S(층 G 하나, 주 층·층 노드 값)를 두 길로 spawn해 같은 값인지 본다.
void CheckExpandMatchesLayered(uint64 context, ClassDefaultsConfiguration configuration) noexcept {
    ExpandScene scene(context);
    REQUIRE(scene.Ready(configuration));
    const ObjectHandle kept = scene.Scored(BaseScore);
    const Guid keptNode = scene.NodeOf(kept);
    const ObjectHandle baseRoots[] = {kept};
    const ObjectHandle leaf = scene.Scored(MiddleScore);
    const Guid leafNode = scene.NodeOf(leaf);
    const ObjectHandle innerRoots[] = {leaf};
    auto base = PlainIn(scene, baseRoots, CookedLayerBase, configuration);
    auto inner = PlainIn(scene, innerRoots, InnerAsset, configuration);
    REQUIRE(base && inner);

    // S: 층 G(Inner) + 층 leaf score = Top, 주 층 kept score = Added.
    auto topRecord = scene.Record(scene.Scored(TopScore));
    auto addedRecord = scene.Record(scene.Scored(AddedScore));
    REQUIRE(topRecord && addedRecord);
    const Guid layerStep[] = {AddedNestedOuter};
    const Span<const Guid> layer(layerStep, 1);
    SetBuilder builder(scene.allocator);
    const uint32 mainKept = builder.Address(keptNode);
    const uint32 layerLeaf = builder.ArchetypeAt(layer, leafNode);
    REQUIRE(builder.AddNested(AddedNestedOuter, InnerAsset, NestedOffset) != 0);
    builder.ValueFrom(topRecord.Value().View(), layerLeaf, FieldOf<SaveActor>("score"));
    builder.ValueFrom(addedRecord.Value().View(), mainKept, FieldOf<SaveActor>("score"));
    builder.Version(VersionOf<SaveActor>());
    builder.Sort();
    REQUIRE(ValidatePrefabOverrideSet(scene.allocator, builder.set, PrefabOverrideSource::Caller));

    const SharedPtr<const PrefabArchetype> layers[] = {inner};
    AssetDiagnostic failure;
    auto expanded = ExpandPrefabOverrideSet(scene.allocator, scene.types, &scene.names, base,
                                            builder.set, layers, &failure);
    REQUIRE(expanded);
    CHECK(expanded.Value()->Configuration() == configuration);
    CHECK(expanded.Value()->Asset() == CookedLayerBase);
    auto layered = LayerOf(scene, base, builder.set, layers);
    REQUIRE(layered);
    CHECK(layered.Value()->Configuration() == configuration);

    Array<ObjectHandle> expandedNodes(scene.allocator);
    Array<ObjectHandle> layeredNodes(scene.allocator);
    REQUIRE(expandedNodes.TryResize(expanded.Value()->NodeInfo().Size()));
    REQUIRE(layeredNodes.TryResize(layered.Value()->NodeInfo().Size()));
    auto expandedMade = scene.Spawn(expanded.Value(), expandedNodes.View());
    REQUIRE(expandedMade);
    auto layeredMade = TrackedSpawn(scene, layered.Value(), &builder.set, layeredNodes.View(),
                                    CookedLayerInstance);
    REQUIRE(layeredMade);
    const Guid instances[] = {expandedMade.Value().instanceGuid, CookedLayerInstance};
    const PrefabArchetype* archetypes[] = {expanded.Value().Get(), layered.Value().Get()};
    const Span<const ObjectHandle> spawned[] = {expandedNodes.View(), layeredNodes.View()};
    for (usize index = 0; index < 2; ++index) {
        const ObjectHandle mainActor =
            SpawnedNode(*archetypes[index], spawned[index], {}, keptNode);
        const ObjectHandle layerActor =
            SpawnedNode(*archetypes[index], spawned[index], layer, leafNode);
        REQUIRE(!mainActor.IsNull() && !layerActor.IsNull());
        CHECK(scene.ScoreOf(mainActor) == AddedScore);
        CHECK(scene.ScoreOf(layerActor) == TopScore);
        CHECK(EntityOf(scene, mainActor) == DerivePrefabEntityId(instances[index], keptNode));
        CHECK(EntityOf(scene, layerActor) ==
              DerivePrefabEntityId(instances[index],
                                   DerivePrefabEntityId(AddedNestedOuter, leafNode)));
    }

    // nested 계약: 수 다름·층 원형 G는 InvalidArgument다.
    auto missing = ExpandPrefabOverrideSet(scene.allocator, scene.types, &scene.names, base,
                                           builder.set, {}, &failure);
    CHECK(!missing && missing.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.asset == CookedLayerBase);
    const SharedPtr<const PrefabArchetype> layeredLayers[] = {layered.Value()};
    auto layeredLayer = ExpandPrefabOverrideSet(scene.allocator, scene.types, &scene.names, base,
                                                builder.set, layeredLayers, &failure);
    CHECK(!layeredLayer && layeredLayer.Error() == ErrorCode::InvalidArgument);
}

} // namespace prefab_layered_cooked_tests_file

using namespace prefab_layered_cooked_tests_file;

// Cooked 층 원형(B9 2): Cooked 기준·층으로 만든 층 원형은 Cooked 구성이고 노드·경로·NodeEntity가
// Editor 층 원형과 같은 규칙이며(층 노드 = 경로 [G], Entity = Derive(G, X)) lease를 쥐지 않고
// (leases null), Cooked PrefabWorld에 추적 spawn된다. 기준과 구성이 다른 층은 InvalidArgument다.
TEST(PrefabLayered_CookedArchetype) {
    ExpandScene scene(CookedLayerContext);
    REQUIRE(scene.Ready(ClassDefaultsConfiguration::Cooked));
    const ObjectHandle kept = scene.Scored(BaseScore);
    const Guid keptNode = scene.NodeOf(kept);
    const ObjectHandle baseRoots[] = {kept};
    const ObjectHandle leaf = scene.Scored(MiddleScore);
    const Guid leafNode = scene.NodeOf(leaf);
    const ObjectHandle innerRoots[] = {leaf};
    auto base = PlainIn(scene, baseRoots, CookedLayerBase, ClassDefaultsConfiguration::Cooked);
    auto inner = PlainIn(scene, innerRoots, InnerAsset, ClassDefaultsConfiguration::Cooked);
    REQUIRE(base && inner);
    SetBuilder builder(scene.allocator);
    REQUIRE(builder.AddNested(AddedNestedOuter, InnerAsset, NestedOffset) != 0);
    const SharedPtr<const PrefabArchetype> layers[] = {inner};
    AssetDiagnostic failure;
    auto made = LayerOf(scene, base, builder.set, layers, &failure);
    REQUIRE(made);
    const PrefabArchetype& layered = *made.Value();
    CHECK(layered.Configuration() == ClassDefaultsConfiguration::Cooked);
    CHECK(layered.Asset() == CookedLayerBase);
    CHECK(layered.ResolvedRevision() == base->ResolvedRevision());
    CHECK(layered.HeldLeaseCount() == 0);
    REQUIRE(layered.LayeredNested().Size() == 1);
    REQUIRE(layered.NodeCount() == 2);
    CHECK(layered.NodeEntity(0) == keptNode);
    const Guid layerStep[] = {AddedNestedOuter};
    const Span<const Guid> layer(layerStep, 1);
    auto layerNode = layered.FindNode(layer, leafNode);
    REQUIRE(layerNode);
    CHECK(layered.NodeEntity(layerNode.Value()) ==
          DerivePrefabEntityId(AddedNestedOuter, leafNode));

    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryResize(layered.NodeInfo().Size()));
    auto spawned =
        TrackedSpawn(scene, made.Value(), &builder.set, nodes.View(), CookedLayerInstance);
    REQUIRE(spawned);
    const ObjectHandle layerActor = SpawnedNode(layered, nodes.View(), layer, leafNode);
    REQUIRE(!layerActor.IsNull());
    CHECK(scene.ScoreOf(layerActor) == MiddleScore);
    CHECK(EntityOf(scene, layerActor) ==
          DerivePrefabEntityId(CookedLayerInstance,
                               DerivePrefabEntityId(AddedNestedOuter, leafNode)));

    // 기준(Cooked)과 구성이 다른 층(Editor)은 계약 위반이다.
    auto editorInner = PlainIn(scene, innerRoots, InnerAsset, ClassDefaultsConfiguration::Editor);
    REQUIRE(editorInner);
    const SharedPtr<const PrefabArchetype> mixed[] = {editorInner};
    auto refused = LayerOf(scene, base, builder.set, mixed, &failure);
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.asset == CookedLayerBase);

    // 노드 0개 층(모든 노드가 EditorOnly인 G의 쿠킹 원형 — 16.37.3절 B9 6)도 받는다. 층에 노드가
    // 없고 추적 spawn은 기준 노드만 놓는다.
    PrefabArchetypeInput emptyInput(scene.allocator);
    emptyInput.asset = InnerAsset;
    emptyInput.resolvedRevision = inner->ResolvedRevision();
    auto empty = ResolvePrefabArchetype(scene.allocator, scene.types,
                                        ClassDefaultsConfiguration::Cooked, Move(emptyInput));
    REQUIRE(empty);
    REQUIRE(empty.Value()->NodeCount() == 0);
    const SharedPtr<const PrefabArchetype> emptyLayers[] = {empty.Value()};
    auto hollow = LayerOf(scene, base, builder.set, emptyLayers, &failure);
    REQUIRE(hollow);
    CHECK(hollow.Value()->LayeredNested().Size() == 1);
    REQUIRE(hollow.Value()->NodeCount() == 1);
    CHECK(hollow.Value()->NodeEntity(0) == keptNode);
    Array<ObjectHandle> hollowNodes(scene.allocator);
    REQUIRE(hollowNodes.TryResize(1));
    const Guid hollowInstance{CookedLayerInstance.high, CookedLayerInstance.low + 1};
    auto hollowSpawned =
        TrackedSpawn(scene, hollow.Value(), &builder.set, hollowNodes.View(), hollowInstance);
    REQUIRE(hollowSpawned);
    CHECK(!hollowNodes[0].IsNull());
}

// 층 있는 집합 펼치기(B9 5): ExpandPrefabOverrideSet(E, S, [G])를 집합 없이 spawn한 값이 층 원형
// (E, S, [G]) + S 추적 spawn과 같다(주 층·층 노드 값과 Entity). Editor·Cooked 두 구성에서 본다.
// nested 수가 다르거나 G가 층 원형이면 InvalidArgument다.
TEST(PrefabExpand_OverrideSetNestedMatchesLayeredSpawn) {
    CheckExpandMatchesLayered(ExpandNestedEditorContext, ClassDefaultsConfiguration::Editor);
    CheckExpandMatchesLayered(ExpandNestedCookedContext, ClassDefaultsConfiguration::Cooked);
}
