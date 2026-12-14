#include "PrefabExpandTestScene.h"

// override 집합 펼치기 시험이다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B6 —
// ExpandPrefabOverrideSet): 기준 원형 E 위에 집합 S를 적용한 원형이 E + S 추적 spawn과 같은 노드
// 값을 내고 기준 표지(Asset·ResolvedRevision·VariantBase)를 지닌다. Cooked 기준의 고아 항목,
// nested 원형 없는 NestedInstance 추가 노드, 층 원형 기준·이름 pool 없음은 오류다(층 있는 펼치기는
// PrefabLayeredCookedTests.cpp).
using namespace rocks;
using world_fixture::SaveActor;

namespace prefab_expand_set_tests_file {

using namespace rocks::prefab_expand_test_support;

// 펼치기 시험의 기준 prefab이다.
constexpr AssetId ExpandSetBase{Guid{0x4558534554420000ull, 1}};
// 기준에 없는 노드다(고아 항목).
constexpr Guid ExpandSetVanishedNode{0x4558534554560000ull, 1};
// 펼친 원형·집합 spawn의 instanceGuid다.
constexpr Guid ExpandedInstance{0x4558534554490000ull, 1};
constexpr Guid TrackedInstance{0x4558534554490000ull, 2};
// 시험 장면 문맥 번호다(다른 시험 장면과 겹치지 않는다).
constexpr uint64 ExpandSetContext = 41;
constexpr uint64 ExpandSetCookedContext = 42;
// 노드 배열 크기다(기준 노드 둘).
constexpr usize ExpandSetNodes = 2;

// roots 본문 asset의 평범한 원형이다(실패는 빈 원형).
SharedPtr<const PrefabArchetype> PlainOf(ExpandScene& scene, Span<const ObjectHandle> roots,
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

Result<SharedPtr<const PrefabArchetype>> ExpandSet(ExpandScene& scene,
                                                   const SharedPtr<const PrefabArchetype>& base,
                                                   const PrefabOverrideSet& set,
                                                   AssetDiagnostic& failure) noexcept {
    return ExpandPrefabOverrideSet(scene.allocator, scene.types, &scene.names, base, set, {},
                                   &failure);
}

Result<PrefabSpawnResult> SpawnInto(ExpandScene& scene,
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

} // namespace prefab_expand_set_tests_file

using namespace prefab_expand_set_tests_file;

// E + S: 펼친 원형을 집합 없이 spawn한 값이 E를 S로 추적 spawn한 값과 같다(노드 순서·score). 결과는
// E의 Asset·ResolvedRevision을 지니고 VariantBase()가 E 에셋이다. 이름 pool이 없거나 nested 원형
// 없는 NestedInstance 추가 노드가 있거나 기준이 층 원형이면 오류다.
TEST(PrefabExpand_OverrideSetMatchesSpawn) {
    ExpandScene scene(ExpandSetContext);
    REQUIRE(scene.Ready());
    const ObjectHandle kept = scene.Scored(BaseScore);
    const ObjectHandle other = scene.Scored(MiddleScore);
    const Guid keptNode = scene.NodeOf(kept);
    const ObjectHandle roots[] = {kept, other};
    auto base = PlainOf(scene, roots, ExpandSetBase, ClassDefaultsConfiguration::Editor);
    REQUIRE(base.Get() != nullptr);
    REQUIRE(base->NodeCount() == ExpandSetNodes);

    auto topRecord = scene.Record(scene.Scored(TopScore));
    REQUIRE(topRecord);
    SetBuilder builder(scene.allocator);
    const uint32 keptAddress = builder.Archetype(keptNode);
    builder.ValueFrom(topRecord.Value().View(), keptAddress, FieldOf<SaveActor>("score"));
    builder.Version(VersionOf<SaveActor>());
    builder.Sort();
    REQUIRE(ValidatePrefabOverrideSet(scene.allocator, builder.set, PrefabOverrideSource::Caller));

    AssetDiagnostic failure;
    auto expanded = ExpandSet(scene, base, builder.set, failure);
    REQUIRE(expanded);
    CHECK(failure.code == AssetDiagnosticCode::None);
    const PrefabArchetype& archetype = *expanded.Value();
    CHECK(archetype.Asset() == ExpandSetBase);
    CHECK(archetype.ResolvedRevision() == base->ResolvedRevision());
    CHECK(archetype.VariantBase() == ExpandSetBase);
    CHECK(archetype.Configuration() == ClassDefaultsConfiguration::Editor);
    REQUIRE(archetype.NodeCount() == ExpandSetNodes);

    ObjectHandle expandedNodes[ExpandSetNodes] = {};
    ObjectHandle trackedNodes[ExpandSetNodes] = {};
    REQUIRE(SpawnInto(scene, expanded.Value(), nullptr, expandedNodes, ExpandedInstance));
    REQUIRE(SpawnInto(scene, base, &builder.set, trackedNodes, TrackedInstance));
    for (uint32 index = 0; index < ExpandSetNodes; ++index) {
        CHECK(archetype.NodeEntity(index) == base->NodeEntity(index));
        CHECK(scene.ScoreOf(expandedNodes[index]) == scene.ScoreOf(trackedNodes[index]));
    }

    // 노드 순서는 뿌리 순서가 아니다(본문 노드 정렬) — kept 노드 번호로 고른다.
    auto keptIndex = archetype.FindNode(keptNode);
    REQUIRE(keptIndex);
    const uint32 otherIndex = keptIndex.Value() == 0 ? 1 : 0;
    CHECK(scene.ScoreOf(expandedNodes[keptIndex.Value()]) == TopScore);
    CHECK(scene.ScoreOf(expandedNodes[otherIndex]) == MiddleScore);

    // 이름 pool 없음은 InvalidArgument다.
    auto nameless = ExpandPrefabOverrideSet(scene.allocator, scene.types, nullptr, base,
                                            builder.set, {}, &failure);
    CHECK(!nameless && nameless.Error() == ErrorCode::InvalidArgument);

    // nested 원형 없는 NestedInstance 추가 노드는 계약 위반 InvalidArgument다(16.37.3절 B9 5).
    SetBuilder nestedBuilder(scene.allocator);
    REQUIRE(nestedBuilder.AddNested(AddedNestedOuter, InnerAsset) != 0);
    auto nested = ExpandSet(scene, base, nestedBuilder.set, failure);
    CHECK(!nested && nested.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.asset == ExpandSetBase);

    // 층 원형 기준은 InvalidArgument다(층 원형은 MakePrefabLayeredArchetype이 만든다).
    const ObjectHandle leaf = scene.Scored(AddedScore);
    const ObjectHandle innerRoots[] = {leaf};
    auto inner = PlainOf(scene, innerRoots, InnerAsset, ClassDefaultsConfiguration::Editor);
    REQUIRE(inner.Get() != nullptr);
    const SharedPtr<const PrefabArchetype> layers[] = {inner};
    auto layered = MakePrefabLayeredArchetype(scene.allocator, scene.types, &scene.names, base,
                                              nestedBuilder.set, layers, nullptr, &failure);
    REQUIRE(layered);
    auto onLayered = ExpandSet(scene, layered.Value(), builder.set, failure);
    CHECK(!onLayered && onLayered.Error() == ErrorCode::InvalidArgument);
}

// Cooked 기준의 고아 항목: 기준에 없는 노드를 가리키는 값 항목은 Cooked 적용이 거부한다(실패 —
// PrefabOverrideOrphaned, 귀속은 기준 에셋 — 가상 뿌리 id가 아니다).
TEST(PrefabExpand_OverrideSetCookedOrphanFails) {
    ExpandScene scene(ExpandSetCookedContext);
    REQUIRE(scene.Ready(ClassDefaultsConfiguration::Cooked));
    const ObjectHandle kept = scene.Scored(BaseScore);
    const ObjectHandle roots[] = {kept};
    auto base = PlainOf(scene, roots, ExpandSetBase, ClassDefaultsConfiguration::Cooked);
    REQUIRE(base.Get() != nullptr);
    REQUIRE(base->Configuration() == ClassDefaultsConfiguration::Cooked);

    auto topRecord = scene.Record(scene.Scored(TopScore));
    REQUIRE(topRecord);
    SetBuilder builder(scene.allocator);
    const uint32 vanished = builder.Archetype(ExpandSetVanishedNode);
    builder.ValueFrom(topRecord.Value().View(), vanished, FieldOf<SaveActor>("score"));
    builder.Version(VersionOf<SaveActor>());
    builder.Sort();

    AssetDiagnostic failure;
    auto expanded = ExpandSet(scene, base, builder.set, failure);
    CHECK(!expanded);
    CHECK(failure.code == AssetDiagnosticCode::PrefabOverrideOrphaned);
    CHECK(failure.asset == ExpandSetBase);
}
