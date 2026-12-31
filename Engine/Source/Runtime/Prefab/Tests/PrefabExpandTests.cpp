#include "PrefabExpandTestScene.h"

#include <AssetRuntime/AssetDiagnosticCode.h>

// 펼치기 시험이다(Docs/Design/Prefab/12-Pf6NestingVariant.ko.md 15.16·15.17·15.20·15.21절
// PF6c2a): variant 사슬(기준 먼저), variant 추가 노드와 그 선언 subobject, 중첩의 안쪽·바깥
// override, 두 단 중첩과 중첩 기준 variant, 경로 transform과 spawn 거부, 끝 검사, 펼친 노드 한도,
// 중첩 추가 Actor·payload Entity 접두, 지운 중첩 노드 SoftEntityId 비움과 진단 귀속, 펼친 뒤
// Required null, frame 겹침, 기본값 변경 전파, 계약 위반 거부, 같은 prefab의 주 층·추가 층 지우기
// 구분과 경로를 가진 원형의 추가 중첩(15.23절). 공용 장면은 PrefabExpandTestScene.h다.
using namespace rocks;
using world_fixture::NeedyActor;
using world_fixture::NeedyComponent;
using world_fixture::PrefabCacheActor;
using world_fixture::PrefabOverrideActor;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;
using world_fixture::SubobjectActor;

namespace prefab_expand_tests_file {

using namespace rocks::prefab_expand_test_support;

// variant 사슬은 기준부터 적용한다(15.6절): C(score 3) → B(score 2·caption) → A(score 1). 결과는
// 노드 하나·빈 경로이고 새로 해석한 원형 셋이 자식 먼저 담긴다.
TEST(PrefabVariant_ChainAppliesBaseFirst) {
    ExpandScene scene(1);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Scored(BaseScore);
    const Guid node = scene.NodeOf(actor);
    const ObjectHandle roots[] = {actor};
    const ObjectHandle middle = scene.Scored(MiddleScore);
    REQUIRE(scene.source->With<SaveActor>(
        middle, [](SaveActor& value) noexcept { return value.caption.TryAssign("middle"); }));
    const ObjectHandle top = scene.Scored(TopScore);
    auto middleRecord = scene.Record(middle);
    auto topRecord = scene.Record(top);
    REQUIRE(middleRecord && topRecord);

    SetBuilder b(scene.allocator);
    const uint32 bNode = b.Archetype(node);
    b.ValueFrom(middleRecord.Value().View(), bNode, FieldOf<SaveActor>("score"));
    b.ValueFrom(middleRecord.Value().View(), bNode, FieldOf<SaveActor>("caption"));
    b.Version(VersionOf<SaveActor>());
    b.Sort();
    SetBuilder c(scene.allocator);
    const uint32 cNode = c.Archetype(node);
    c.ValueFrom(topRecord.Value().View(), cNode, FieldOf<SaveActor>("score"));
    c.Version(VersionOf<SaveActor>());
    c.Sort();

    auto bInput = scene.Composite(AssetB, 2);
    bInput->base = AssetA;
    bInput->overrides = Move(b.set);
    auto cInput = scene.Composite(AssetC, 3);
    cInput->base = AssetB;
    cInput->overrides = Move(c.set);
    const ContentHash cKey = cInput->resolvedRevision;
    InputBuilder builder(scene, AssetC);
    builder.Add(Move(cInput));
    builder.Add(Move(bInput));
    builder.Add(scene.PlainInput(roots, AssetA));

    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    REQUIRE(out.root.Get() != nullptr);
    REQUIRE(out.resolved.Size() == 3);
    CHECK(out.resolved[0]->Asset() == AssetA);
    CHECK(out.resolved[1]->Asset() == AssetB);
    CHECK(out.resolved[2].Get() == out.root.Get());
    const PrefabArchetype& root = *out.root;
    CHECK(root.Asset() == AssetC);
    CHECK(root.ResolvedRevision() == cKey);
    CHECK(root.NodeCount() == 1);
    CHECK(root.Paths().Size() == 1);
    CHECK(root.NodeEntity(0) == node);
    CHECK(root.ResolveIssues().IsEmpty());
    CHECK(!root.ChangedDefaults());
    CHECK(root.Graphs()[0].judged.changedDefaults.IsEmpty());
    CHECK(root.MaxNestingHeight() == 0);

    ObjectHandle spawned[1];
    auto made = scene.Spawn(out.root, Span<ObjectHandle>(spawned, 1));
    REQUIRE(made);
    CHECK(scene.ScoreOf(spawned[0]) == TopScore);
    auto caption = scene.target->With<SaveActor>(spawned[0], [](SaveActor& value) noexcept {
        return value.caption.View() == StringView("middle");
    });
    CHECK(caption && caption.Value());
}

// 추가 노드는 variant overrides에만 있다(15.3절): 추가 루트 SubobjectActor와 그 선언 subobject
// (항목 없이 만든 것도 노드 — 15.17절 필수 1), 기준 Actor 아래 추가 Component. 노드 정보는 추가
// NodeGuid·파생 선언 subobject NodeGuid이고 spawn하면 루트 둘이다.
TEST(PrefabVariant_AddedNodesOnlyInOverrides) {
    ExpandScene scene(2);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Scored(BaseScore);
    const Guid node = scene.NodeOf(actor);
    const ObjectHandle roots[] = {actor};
    SetBuilder b(scene.allocator);
    const uint32 base = b.Archetype(node);
    REQUIRE(b.Add(PrefabAddedNodeKind::Object, 0, GeneratedType<SubobjectActor>::Id(), Name{},
                  AddedActor, GeneratedType<SubobjectActor>::Schema().version) != 0);
    REQUIRE(b.Add(PrefabAddedNodeKind::Object, base, GeneratedType<SaveComponent>::Id(),
                  scene.Intern("Extra"), AddedComponent,
                  GeneratedType<SaveComponent>::Schema().version) != 0);
    auto bInput = scene.Composite(AssetB, 2);
    bInput->base = AssetA;
    bInput->overrides = Move(b.set);
    InputBuilder builder(scene, AssetB);
    builder.Add(Move(bInput));
    builder.Add(scene.PlainInput(roots, AssetA));

    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const PrefabArchetype& root = *out.root;
    const Span<const SubobjectSchema> declared = GeneratedType<SubobjectActor>::Schema().subobjects;
    REQUIRE(!declared.IsEmpty());
    REQUIRE(root.NodeCount() == 1 + 1 + declared.Size() + 1);
    const Span<const PrefabNodeInfo> info = root.NodeInfo();
    CHECK(info[0].node == node);
    CHECK(info[1].node == AddedActor && info[1].kind == PrefabNodeKind::Object);
    for (usize slot = 0; slot < declared.Size(); ++slot) {
        CHECK(info[2 + slot].kind == PrefabNodeKind::ClassSubobject);
        CHECK(info[2 + slot].subobject == declared[slot].id);
        CHECK(info[2 + slot].node == PrefabSubobjectNodeGuid(AddedActor, declared[slot].id));
    }

    CHECK(info[2 + declared.Size()].node == AddedComponent);
    auto found = root.FindNode(Span<const Guid>{}, AddedActor);
    CHECK(found && found.Value() == 1);
    CHECK(root.Roots().Size() == 2);
    CHECK(root.ResolveIssues().IsEmpty());

    Array<ObjectHandle> spawned(scene.allocator);
    REQUIRE(spawned.TryResize(root.NodeCount()));
    auto made = scene.Spawn(out.root, spawned.View());
    REQUIRE(made);
    CHECK(made.Value().actors.Size() == 2);
    CHECK(scene.target->GetEntityId(spawned[1]) ==
          DerivePrefabEntityId(made.Value().instanceGuid, AddedActor));
    // 선언 subobject 노드도 spawn 노드 대응에 handle로 나온다.
    for (usize slot = 0; slot < declared.Size(); ++slot) {
        CHECK(!spawned[2 + slot].IsNull());
    }
}

// 중첩: 안쪽 variant(score 3)가 먼저, 바깥 override(score 5)가 이긴다. override 없는 두 번째 중첩은
// 안쪽 값이다. 중첩 노드는 경로 [N]을 갖고 주소 Entity는 Derive(N, NodeGuid)다(같은 prefab 중첩
// 둘을 spawn해도 Entity가 겹치지 않는다).
TEST(PrefabNesting_OuterOverrideBeatsInner) {
    ExpandScene scene(3);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Scored(BaseScore);
    const Guid node = scene.NodeOf(actor);
    const ObjectHandle innerRoots[] = {actor};
    const ObjectHandle body = scene.Scored(0);
    const ObjectHandle bodyRoots[] = {body};
    const ObjectHandle top = scene.Scored(TopScore);
    const ObjectHandle outer = scene.Scored(OuterScore);
    auto topRecord = scene.Record(top);
    auto outerRecord = scene.Record(outer);
    REQUIRE(topRecord && outerRecord);

    // Inner = A의 variant(score 3).
    SetBuilder inner(scene.allocator);
    inner.ValueFrom(topRecord.Value().View(), inner.Archetype(node), FieldOf<SaveActor>("score"));
    inner.Version(VersionOf<SaveActor>());
    auto innerInput = scene.Composite(InnerAsset, 4);
    innerInput->base = AssetA;
    innerInput->overrides = Move(inner.set);

    // Outer = 본문 Actor 하나 + Inner 중첩 둘(첫째만 score 5).
    SetBuilder first(scene.allocator);
    first.ValueFrom(outerRecord.Value().View(), first.Archetype(node), FieldOf<SaveActor>("score"));
    first.Version(VersionOf<SaveActor>());
    auto outerInput = scene.PlainInput(bodyRoots, OuterAsset);
    PrefabPlacement firstPlacement = scene.Nested(NestedFirst, InnerAsset);
    firstPlacement.overrides = Move(first.set);
    REQUIRE(outerInput->nested.TryPushBack(Move(firstPlacement)));
    REQUIRE(outerInput->nested.TryPushBack(scene.Nested(NestedSecond, InnerAsset)));
    const Guid bodyNode = scene.NodeOf(body);

    InputBuilder builder(scene, OuterAsset);
    builder.Add(Move(outerInput));
    builder.Add(Move(innerInput));
    builder.Add(scene.PlainInput(innerRoots, AssetA));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    REQUIRE(out.resolved.Size() == 3);
    const PrefabArchetype& root = *out.root;
    REQUIRE(root.NodeCount() == 3);
    CHECK(root.NodeInfo()[0].node == bodyNode);
    CHECK(root.NodePaths()[0] == 0);
    REQUIRE(root.Paths().Size() == 3);
    const PrefabArchetypePath& firstPath = root.Paths()[root.NodePaths()[1]];
    REQUIRE(firstPath.path.Size() == 1);
    CHECK(firstPath.path[0] == NestedFirst);
    CHECK(root.NodeEntity(1) == DerivePrefabEntityId(NestedFirst, node));
    CHECK(root.NodeEntity(2) == DerivePrefabEntityId(NestedSecond, node));
    const Guid firstStep[] = {NestedFirst};
    auto found = root.FindNode(Span<const Guid>(firstStep, 1), node);
    CHECK(found && found.Value() == 1);
    CHECK(root.MaxNestingHeight() == 1);

    ObjectHandle spawned[3];
    auto made = scene.Spawn(out.root, Span<ObjectHandle>(spawned, 3));
    REQUIRE(made);
    CHECK(scene.ScoreOf(spawned[1]) == OuterScore);
    CHECK(scene.ScoreOf(spawned[2]) == TopScore);
    CHECK(scene.target->GetEntityId(spawned[1]) ==
          DerivePrefabEntityId(made.Value().instanceGuid, DerivePrefabEntityId(NestedFirst, node)));
}

// 두 단 중첩(Outer → Mid [N] → Inner [N, M])과 중첩을 가진 prefab을 기준으로 둔 variant다. 안쪽
// 경로 행은 접두를 이어 [N, M]이 되고 주소 Entity는 DerivePrefabAddressEntity([N, M], NodeGuid)다.
// Outer 집합은 [M] 주소로, variant 집합은 [N, M]·[N] 주소로 노드를 찾는다(variant가 이긴다).
TEST(PrefabNesting_TwoLevelsAndVariantOfNested) {
    ExpandScene scene(11);
    REQUIRE(scene.Ready());
    const ObjectHandle leaf = scene.Scored(BaseScore);
    const Guid leafNode = scene.NodeOf(leaf);
    const ObjectHandle innerRoots[] = {leaf};
    const ObjectHandle mid = scene.Scored(0);
    const Guid midNode = scene.NodeOf(mid);
    const ObjectHandle midRoots[] = {mid};
    auto outerRecord = scene.Record(scene.Scored(OuterScore));
    auto topRecord = scene.Record(scene.Scored(TopScore));
    auto middleRecord = scene.Record(scene.Scored(MiddleScore));
    REQUIRE(outerRecord && topRecord && middleRecord);

    // Mid = 본문 mid + Inner 중첩 M.
    auto midInput = scene.PlainInput(midRoots, MidAsset);
    REQUIRE(midInput->nested.TryPushBack(scene.Nested(NestedInner, InnerAsset)));
    // Outer = Mid 중첩 N(집합이 [M] leaf의 score를 바꾼다).
    const Guid innerStep[] = {NestedInner};
    SetBuilder outerSet(scene.allocator);
    outerSet.ValueFrom(outerRecord.Value().View(),
                       outerSet.ArchetypeAt(Span<const Guid>(innerStep, 1), leafNode),
                       FieldOf<SaveActor>("score"));
    outerSet.Version(VersionOf<SaveActor>());
    auto outerInput = scene.Composite(OuterAsset, 5);
    PrefabPlacement placement = scene.Nested(NestedFirst, MidAsset);
    placement.overrides = Move(outerSet.set);
    REQUIRE(outerInput->nested.TryPushBack(Move(placement)));
    // B = Outer의 variant([N, M] leaf는 score 3, [N] mid는 score 2).
    const Guid deepPath[] = {NestedFirst, NestedInner};
    const Guid midPath[] = {NestedFirst};
    SetBuilder variant(scene.allocator);
    const uint32 deepAddress = variant.ArchetypeAt(Span<const Guid>(deepPath, 2), leafNode);
    const uint32 midAddress = variant.ArchetypeAt(Span<const Guid>(midPath, 1), midNode);
    variant.ValueFrom(topRecord.Value().View(), deepAddress, FieldOf<SaveActor>("score"));
    variant.ValueFrom(middleRecord.Value().View(), midAddress, FieldOf<SaveActor>("score"));
    variant.Version(VersionOf<SaveActor>());
    variant.Sort();
    auto variantInput = scene.Composite(AssetB, 2);
    variantInput->base = OuterAsset;
    variantInput->overrides = Move(variant.set);

    InputBuilder builder(scene, AssetB);
    builder.Add(Move(variantInput));
    builder.Add(Move(outerInput));
    builder.Add(Move(midInput));
    builder.Add(scene.PlainInput(innerRoots, InnerAsset));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    REQUIRE(out.resolved.Size() == 4);
    CHECK(out.resolved[0]->Asset() == InnerAsset);
    CHECK(out.resolved[1]->Asset() == MidAsset);
    CHECK(out.resolved[2]->Asset() == OuterAsset);
    const PrefabArchetype& root = *out.root;
    REQUIRE(root.NodeCount() == 2);
    CHECK(root.NodeInfo()[0].node == midNode);
    CHECK(root.NodeInfo()[1].node == leafNode);
    CHECK(root.NodeEntity(0) == DerivePrefabEntityId(NestedFirst, midNode));
    CHECK(root.NodeEntity(1) == DerivePrefabAddressEntity(Span<const Guid>(deepPath, 2), leafNode));
    CHECK(root.NodeEntity(1) ==
          DerivePrefabEntityId(NestedFirst, DerivePrefabEntityId(NestedInner, leafNode)));
    const PrefabArchetypePath& row = root.Paths()[root.NodePaths()[1]];
    REQUIRE(row.path.Size() == 2);
    CHECK(row.path[0] == NestedFirst && row.path[1] == NestedInner);
    CHECK(row.transforms.Size() == 2);
    auto deep = root.FindNode(Span<const Guid>(deepPath, 2), leafNode);
    CHECK(deep && deep.Value() == 1);
    auto shallow = root.FindNode(Span<const Guid>(midPath, 1), midNode);
    CHECK(shallow && shallow.Value() == 0);
    CHECK(root.MaxNestingHeight() == 2);
    CHECK(root.ResolveIssues().IsEmpty());

    ObjectHandle spawned[2];
    auto made = scene.Spawn(out.root, Span<ObjectHandle>(spawned, 2));
    REQUIRE(made);
    CHECK(scene.ScoreOf(spawned[0]) == MiddleScore);
    CHECK(scene.ScoreOf(spawned[1]) == TopScore);
    // 기준 Outer 자신은 Outer 집합 값이다.
    ObjectHandle based[2];
    auto plain = scene.Spawn(out.resolved[2], Span<ObjectHandle>(based, 2));
    REQUIRE(plain);
    CHECK(scene.ScoreOf(based[0]) == 0);
    CHECK(scene.ScoreOf(based[1]) == OuterScore);
}

// 중첩 transform은 경로 행에 접두부터 이어 담긴다(Outer [N] 100 → Mid [M] 10). 추적하지 않는
// spawn은 그 합성을 relative에 굽는다(15.27절 PF6d2 — 15.21절의 거부를 대신한다).
TEST(PrefabResolve_NestedTransformsAndSpawnGuard) {
    ExpandScene scene(12);
    REQUIRE(scene.Ready());
    const ObjectHandle leaf = scene.Scored(BaseScore);
    const ObjectHandle innerRoots[] = {leaf};
    auto midInput = scene.Composite(MidAsset, 6);
    REQUIRE(midInput->nested.TryPushBack(scene.Nested(NestedInner, InnerAsset, InnerOffset)));
    auto outerInput = scene.Composite(OuterAsset, 5);
    REQUIRE(outerInput->nested.TryPushBack(scene.Nested(NestedFirst, MidAsset, NestedOffset)));
    InputBuilder builder(scene, OuterAsset);
    builder.Add(Move(outerInput));
    builder.Add(Move(midInput));
    builder.Add(scene.PlainInput(innerRoots, InnerAsset));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const PrefabArchetype& root = *out.root;
    REQUIRE(root.NodeCount() == 1);
    const PrefabArchetypePath& row = root.Paths()[root.NodePaths()[0]];
    REQUIRE(row.transforms.Size() == 2);
    CHECK(row.transforms[0].translation.x == NestedOffset);
    CHECK(row.transforms[1].translation.x == InnerOffset);
    const PrefabArchetype& middle = *out.resolved[1];
    const PrefabArchetypePath& midRow = middle.Paths()[middle.NodePaths()[0]];
    REQUIRE(midRow.transforms.Size() == 1);
    CHECK(midRow.transforms[0].translation.x == InnerOffset);

    // 경로 transform이 있는 원형도 spawn된다(15.27절 PF6d2 — 구운 위치는
    // PrefabNesting_AnchorsComposeNestedTransform이 본다).
    ObjectHandle spawned[1];
    auto made = scene.Spawn(out.root, Span<ObjectHandle>(spawned, 1));
    REQUIRE(made);
    CHECK(scene.SpawnedCount() == 1);

    // 추가 중첩 층의 transform도 경로 행에 담긴다(variant가 Inner를 G로 더 둔다 — 15.22절).
    SetBuilder set(scene.allocator);
    (void)set.Archetype(scene.NodeOf(leaf));
    REQUIRE(set.AddNested(AddedNestedOuter, InnerAsset, NestedOffset) != 0);
    auto variant = scene.Composite(AssetB, 2);
    variant->base = InnerAsset;
    variant->overrides = Move(set.set);
    InputBuilder layered(scene, AssetB);
    layered.Add(Move(variant));
    layered.Add(scene.PlainInput(innerRoots, InnerAsset));
    PrefabResolveOutput added(scene.allocator);
    AssetDiagnostic addedFailure;
    REQUIRE(Resolve(scene, layered, added, addedFailure));
    REQUIRE(added.root->NodeCount() == 2);
    const PrefabArchetypePath& addedRow = added.root->Paths()[added.root->NodePaths()[1]];
    REQUIRE(addedRow.path.Size() == 1 && addedRow.transforms.Size() == 1);
    CHECK(addedRow.path[0] == AddedNestedOuter);
    CHECK(addedRow.transforms[0].translation.x == NestedOffset);
}

// 끝 검사(15.16절 5): 바깥 본문 Actor를 가리키는 중첩 값(P6-D9)은 남고, 펼친 Actor가 아닌
// Entity를 가리키는 중첩 값은 비며 진단 {PrefabReferenceToRemovedNode, Removed, 본문 항목}의
// path는 그 노드의 펼친 경로다(묶음 둘의 path가 갈린다).
TEST(PrefabResolve_FinalCheckClearsUnmatched) {
    ExpandScene scene(13);
    REQUIRE(scene.Ready());
    const ObjectHandle leaf = scene.Scored(BaseScore);
    const Guid leafNode = scene.NodeOf(leaf);
    const ObjectHandle innerRoots[] = {leaf};
    const ObjectHandle body = scene.Scored(0);
    const Guid bodyNode = scene.NodeOf(body);
    const ObjectHandle bodyRoots[] = {body};
    const ObjectHandle keepDonor = scene.Scored(0);
    REQUIRE(scene.source->With<SaveActor>(
        keepDonor, [&](SaveActor& value) noexcept { value.target.entity = bodyNode; }));
    const ObjectHandle goneDonor = scene.Scored(0);
    REQUIRE(scene.source->With<SaveActor>(
        goneDonor, [&](SaveActor& value) noexcept { value.target.entity = VanishedNode; }));
    auto keepRecord = scene.Record(keepDonor);
    auto goneRecord = scene.Record(goneDonor);
    REQUIRE(keepRecord && goneRecord);

    SetBuilder keep(scene.allocator);
    keep.TargetFrom(keepRecord.Value().View(), keep.Archetype(leafNode));
    keep.Version(VersionOf<SaveActor>());
    SetBuilder gone(scene.allocator);
    gone.TargetFrom(goneRecord.Value().View(), gone.Archetype(leafNode));
    gone.Version(VersionOf<SaveActor>());
    auto outerInput = scene.PlainInput(bodyRoots, OuterAsset);
    PrefabPlacement first = scene.Nested(NestedFirst, InnerAsset);
    first.overrides = Move(keep.set);
    PrefabPlacement second = scene.Nested(NestedSecond, InnerAsset);
    second.overrides = Move(gone.set);
    REQUIRE(outerInput->nested.TryPushBack(Move(first)));
    REQUIRE(outerInput->nested.TryPushBack(Move(second)));

    InputBuilder builder(scene, OuterAsset);
    builder.Add(Move(outerInput));
    builder.Add(scene.PlainInput(innerRoots, InnerAsset));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const PrefabArchetype& root = *out.root;
    REQUIRE(root.NodeCount() == 3);
    CHECK(root.NodePaths()[1] != root.NodePaths()[2]);
    const Span<const PrefabArchetypeIssue> issues = root.ResolveIssues();
    REQUIRE(issues.Size() == 1);
    CHECK(HasResolveIssue(issues, OuterAsset, AssetDiagnosticCode::PrefabReferenceToRemovedNode,
                          PrefabOverrideEntryKind::Removed, PrefabOverrideBodyEntry,
                          root.NodePaths()[2]));
    CHECK(issues[0].issue.node == leafNode);

    ObjectHandle spawned[3];
    auto made = scene.Spawn(out.root, Span<ObjectHandle>(spawned, 3));
    REQUIRE(made);
    CHECK(scene.TargetOf(spawned[1]) == DerivePrefabEntityId(made.Value().instanceGuid, bodyNode));
    CHECK(scene.TargetOf(spawned[2]) == Guid{});
}

// 추가 중첩 층(15.22절): nested 집합이 같은 Inner를 G2로 더 두고 variant 집합이 Inner를 G1로 더
// 둔다. 층 안 노드 주소는 [G] 경로이고 주소 Entity는 접두를 잇는다(Derive(N, Derive(G2, g))). 같은
// prefab이 주 층과 추가 층에 있어도 frame 겹침이 아니다. variant의 추가 Component는 parent가 G1 층
// 노드여도 집합 층(빈 경로)에 속한다.
TEST(PrefabResolve_EntriesInsideAddedNestedInstance) {
    ExpandScene scene(14);
    REQUIRE(scene.Ready());
    const ObjectHandle leaf = scene.Scored(BaseScore);
    const Guid leafNode = scene.NodeOf(leaf);
    const ObjectHandle innerRoots[] = {leaf};
    const ObjectHandle body = scene.Scored(0);
    const Guid bodyNode = scene.NodeOf(body);
    const ObjectHandle bodyRoots[] = {body};
    auto outerRecord = scene.Record(scene.Scored(OuterScore));
    auto topRecord = scene.Record(scene.Scored(TopScore));
    auto middleRecord = scene.Record(scene.Scored(MiddleScore));
    REQUIRE(outerRecord && topRecord && middleRecord);

    // Outer = 본문 body + Inner 중첩 N(집합: 주 층 g는 5, 추가 G2 층 [G2] g는 3).
    const Guid innerStep[] = {AddedNestedInner};
    SetBuilder nestedSet(scene.allocator);
    const uint32 mainLeaf = nestedSet.Address(leafNode);
    const uint32 addedLeaf = nestedSet.ArchetypeAt(Span<const Guid>(innerStep, 1), leafNode);
    REQUIRE(nestedSet.AddNested(AddedNestedInner, InnerAsset) != 0);
    nestedSet.ValueFrom(outerRecord.Value().View(), mainLeaf, FieldOf<SaveActor>("score"));
    nestedSet.ValueFrom(topRecord.Value().View(), addedLeaf, FieldOf<SaveActor>("score"));
    nestedSet.Version(VersionOf<SaveActor>());
    auto outerInput = scene.PlainInput(bodyRoots, OuterAsset);
    PrefabPlacement placement = scene.Nested(NestedFirst, InnerAsset);
    placement.overrides = Move(nestedSet.set);
    REQUIRE(outerInput->nested.TryPushBack(Move(placement)));
    // B = Outer의 variant(추가 G1 층 [G1] g는 2, 그 g 아래 추가 Component).
    const Guid outerStep[] = {AddedNestedOuter};
    SetBuilder variantSet(scene.allocator);
    const uint32 variantLeaf = variantSet.ArchetypeAt(Span<const Guid>(outerStep, 1), leafNode);
    REQUIRE(variantSet.AddNested(AddedNestedOuter, InnerAsset) != 0);
    REQUIRE(variantSet.Add(PrefabAddedNodeKind::Object, variantLeaf,
                           GeneratedType<SaveComponent>::Id(), scene.Intern("Extra"),
                           AddedComponent, GeneratedType<SaveComponent>::Schema().version) != 0);
    variantSet.ValueFrom(middleRecord.Value().View(), variantLeaf, FieldOf<SaveActor>("score"));
    variantSet.Version(VersionOf<SaveActor>());
    auto variantInput = scene.Composite(AssetB, 2);
    variantInput->base = OuterAsset;
    variantInput->overrides = Move(variantSet.set);

    InputBuilder builder(scene, AssetB);
    builder.Add(Move(variantInput));
    builder.Add(Move(outerInput));
    builder.Add(scene.PlainInput(innerRoots, InnerAsset));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const PrefabArchetype& root = *out.root;
    // 본문 → [N] g → [N, G2] g → [G1] g → 추가 Component.
    REQUIRE(root.NodeCount() == 5);
    CHECK(root.NodeEntity(0) == bodyNode);
    CHECK(root.NodeEntity(1) == DerivePrefabEntityId(NestedFirst, leafNode));
    CHECK(root.NodeEntity(2) ==
          DerivePrefabEntityId(NestedFirst, DerivePrefabEntityId(AddedNestedInner, leafNode)));
    CHECK(root.NodeEntity(3) == DerivePrefabEntityId(AddedNestedOuter, leafNode));
    CHECK(root.NodeInfo()[4].node == AddedComponent);
    CHECK(root.NodePaths()[4] == 0);
    const PrefabArchetypePath& row = root.Paths()[root.NodePaths()[2]];
    REQUIRE(row.path.Size() == 2);
    CHECK(row.path[0] == NestedFirst && row.path[1] == AddedNestedInner);
    CHECK(row.transforms.Size() == 2);
    const Guid deepPath[] = {NestedFirst, AddedNestedInner};
    auto deep = root.FindNode(Span<const Guid>(deepPath, 2), leafNode);
    CHECK(deep && deep.Value() == 2);
    auto added = root.FindNode(Span<const Guid>(outerStep, 1), leafNode);
    CHECK(added && added.Value() == 3);
    CHECK(root.MaxNestingHeight() == 2);
    CHECK(root.ResolveIssues().IsEmpty());

    ObjectHandle spawned[5];
    auto made = scene.Spawn(out.root, Span<ObjectHandle>(spawned, 5));
    REQUIRE(made);
    CHECK(scene.ScoreOf(spawned[1]) == OuterScore);
    CHECK(scene.ScoreOf(spawned[2]) == TopScore);
    CHECK(scene.ScoreOf(spawned[3]) == MiddleScore);
    CHECK(!spawned[4].IsNull());
}

// 추가 중첩 층에서 지운 Actor(15.22절): 층 안 값(남긴 Actor → 지운 Actor)과 집합 payload 값(주 층
// g → Derive(G, 지운 Actor))이 N 다시 매기기에서 비고, 진단은 그 값을 담은 노드의 펼친 경로다.
TEST(PrefabResolve_AddedNestedRemovedActorCleared) {
    ExpandScene scene(15);
    REQUIRE(scene.Ready());
    const ObjectHandle leaf = scene.Scored(BaseScore);
    const Guid leafNode = scene.NodeOf(leaf);
    const ObjectHandle innerRoots[] = {leaf};
    const ObjectHandle kept = scene.Scored(BaseScore);
    const ObjectHandle removed = scene.Scored(MiddleScore);
    const Guid removedNode = scene.NodeOf(removed);
    REQUIRE(scene.source->With<SaveActor>(
        kept, [&](SaveActor& value) noexcept { value.target.entity = removedNode; }));
    const ObjectHandle pairRoots[] = {kept, removed};
    const ObjectHandle donor = scene.Scored(0);
    REQUIRE(scene.source->With<SaveActor>(donor, [&](SaveActor& value) noexcept {
        value.target.entity = DerivePrefabEntityId(AddedNestedInner, removedNode);
    }));
    auto record = scene.Record(donor);
    REQUIRE(record);

    const Guid layerStep[] = {AddedNestedInner};
    SetBuilder set(scene.allocator);
    const uint32 mainLeaf = set.Address(leafNode);
    const uint32 gone = set.ArchetypeAt(Span<const Guid>(layerStep, 1), removedNode);
    REQUIRE(set.set.removed.TryPushBack(gone));
    REQUIRE(set.AddNested(AddedNestedInner, PairAsset) != 0);
    set.TargetFrom(record.Value().View(), mainLeaf);
    set.Version(VersionOf<SaveActor>());
    auto outerInput = scene.Composite(OuterAsset, 5);
    PrefabPlacement placement = scene.Nested(NestedFirst, InnerAsset);
    placement.overrides = Move(set.set);
    REQUIRE(outerInput->nested.TryPushBack(Move(placement)));

    InputBuilder builder(scene, OuterAsset);
    builder.Add(Move(outerInput));
    builder.Add(scene.PlainInput(innerRoots, InnerAsset));
    builder.Add(scene.PlainInput(pairRoots, PairAsset));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const PrefabArchetype& root = *out.root;
    REQUIRE(root.NodeCount() == 2);
    CHECK(root.NodeInfo()[1].node == scene.NodeOf(kept));
    CHECK(root.NodePaths()[0] != root.NodePaths()[1]);
    const Span<const PrefabArchetypeIssue> issues = root.ResolveIssues();
    CHECK(issues.Size() == 2);
    CHECK(HasResolveIssue(issues, OuterAsset, AssetDiagnosticCode::PrefabReferenceToRemovedNode,
                          PrefabOverrideEntryKind::Removed, PrefabOverrideBodyEntry,
                          root.NodePaths()[0]));
    CHECK(HasResolveIssue(issues, OuterAsset, AssetDiagnosticCode::PrefabReferenceToRemovedNode,
                          PrefabOverrideEntryKind::Removed, PrefabOverrideBodyEntry,
                          root.NodePaths()[1]));

    ObjectHandle spawned[2];
    auto made = scene.Spawn(out.root, Span<ObjectHandle>(spawned, 2));
    REQUIRE(made);
    CHECK(scene.TargetOf(spawned[0]) == Guid{});
    CHECK(scene.TargetOf(spawned[1]) == Guid{});
}

// 같은 prefab이 주 층과 추가 중첩 층에 함께 있을 때(15.23절): G 사본의 Actor를 지우면 G 층의 남은
// Actor 값은 주 층의 같은 Actor로 묶이지 않고 빈다 — G 다시 매기기가 지운 노드를 Derive(G, ·)
// frame으로 옮기기 때문이다. nested 묶음은 N 다시 매기기가, variant 묶음은 끝 검사가 SoftEntityId를
// 비운다. 객체 참조(partner)는 G 층 본문 참조 진단(층 번호 1)이 남는다. 진단 path는 G 층 노드의
// 펼친 경로다.
TEST(PrefabResolve_SamePrefabMainAndAddedLayerRemoval) {
    ExpandScene scene(17);
    REQUIRE(scene.Ready());
    const ObjectHandle kept = scene.Scored(BaseScore);
    const ObjectHandle removed = scene.Scored(MiddleScore);
    const ObjectHandle linked = scene.Author<PrefabOverrideActor>();
    const Guid keptNode = scene.NodeOf(kept);
    const Guid removedNode = scene.NodeOf(removed);
    const Guid linkedNode = scene.NodeOf(linked);
    REQUIRE(scene.source->With<SaveActor>(
        kept, [&](SaveActor& value) noexcept { value.target.entity = removedNode; }));
    REQUIRE(
        scene.source->With<PrefabOverrideActor>(linked, [&](PrefabOverrideActor& value) noexcept {
            return scene.source->Objects().SetReference(scene.source->Access(), linked,
                                                        value.partner, removed);
        }));
    const ObjectHandle pairRoots[] = {kept, removed, linked};
    const Guid layerStep[] = {AddedNestedInner};
    // Pair 사본을 G 층으로 더 두고 그 사본의 removed만 지우는 집합이다.
    auto layerSet = [&]() noexcept {
        SetBuilder set(scene.allocator);
        CHECK(set.set.removed.TryPushBack(
            set.ArchetypeAt(Span<const Guid>(layerStep, 1), removedNode)));
        CHECK(set.AddNested(AddedNestedInner, PairAsset) != 0);
        return Move(set.set);
    };
    auto partnerOf = [&](ObjectHandle actor) noexcept {
        auto partner = scene.target->With<PrefabOverrideActor>(
            actor, [](PrefabOverrideActor& value) noexcept { return value.partner.Handle(); });
        CHECK(partner);
        return partner ? partner.Value() : ObjectHandle{};
    };

    // nested 묶음: Outer = Pair 중첩 N(집합이 G 층을 둔다).
    {
        auto outerInput = scene.Composite(OuterAsset, 5);
        PrefabPlacement placement = scene.Nested(NestedFirst, PairAsset);
        placement.overrides = layerSet();
        REQUIRE(outerInput->nested.TryPushBack(Move(placement)));
        InputBuilder builder(scene, OuterAsset);
        builder.Add(Move(outerInput));
        builder.Add(scene.PlainInput(pairRoots, PairAsset));
        PrefabResolveOutput out(scene.allocator);
        AssetDiagnostic failure;
        REQUIRE(Resolve(scene, builder, out, failure));
        const PrefabArchetype& root = *out.root;
        REQUIRE(root.NodeCount() == 5);
        const Guid mainPath[] = {NestedFirst};
        const Guid layerPath[] = {NestedFirst, AddedNestedInner};
        const Span<const Guid> prefix(mainPath, 1);
        const Span<const Guid> layer(layerPath, 2);
        auto mainKept = root.FindNode(prefix, keptNode);
        auto mainRemoved = root.FindNode(prefix, removedNode);
        auto mainLinked = root.FindNode(prefix, linkedNode);
        auto layerKept = root.FindNode(layer, keptNode);
        auto layerLinked = root.FindNode(layer, linkedNode);
        REQUIRE(mainKept && mainRemoved && mainLinked && layerKept && layerLinked);
        CHECK(!root.FindNode(layer, removedNode));
        CHECK(root.NodeEntity(layerKept.Value()) ==
              DerivePrefabEntityId(NestedFirst, DerivePrefabEntityId(AddedNestedInner, keptNode)));
        const uint32 layerRow = root.NodePaths()[layerKept.Value()];
        CHECK(root.NodePaths()[layerLinked.Value()] == layerRow);
        CHECK(root.NodePaths()[mainKept.Value()] != layerRow);
        const Span<const PrefabArchetypeIssue> issues = root.ResolveIssues();
        CHECK(issues.Size() == 2);
        CHECK(HasRemovedReference(issues, OuterAsset, layerRow, keptNode));
        CHECK(HasRemovedReference(issues, OuterAsset, layerRow, linkedNode));

        ObjectHandle spawned[5];
        auto made = scene.Spawn(out.root, Span<ObjectHandle>(spawned, 5));
        REQUIRE(made);
        const Guid instance = made.Value().instanceGuid;
        CHECK(scene.TargetOf(spawned[mainKept.Value()]) ==
              DerivePrefabEntityId(instance, DerivePrefabEntityId(NestedFirst, removedNode)));
        CHECK(partnerOf(spawned[mainLinked.Value()]) == spawned[mainRemoved.Value()]);
        CHECK(scene.TargetOf(spawned[layerKept.Value()]) == Guid{});
        CHECK(partnerOf(spawned[layerLinked.Value()]).IsNull());
    }

    // variant 묶음: B = Pair의 variant(집합이 G 층을 둔다).
    {
        auto variantInput = scene.Composite(AssetB, 2);
        variantInput->base = PairAsset;
        variantInput->overrides = layerSet();
        InputBuilder builder(scene, AssetB);
        builder.Add(Move(variantInput));
        builder.Add(scene.PlainInput(pairRoots, PairAsset));
        PrefabResolveOutput out(scene.allocator);
        AssetDiagnostic failure;
        REQUIRE(Resolve(scene, builder, out, failure));
        const PrefabArchetype& root = *out.root;
        REQUIRE(root.NodeCount() == 5);
        const Span<const Guid> layer(layerStep, 1);
        auto mainKept = root.FindNode(keptNode);
        auto mainRemoved = root.FindNode(removedNode);
        auto mainLinked = root.FindNode(linkedNode);
        auto layerKept = root.FindNode(layer, keptNode);
        auto layerLinked = root.FindNode(layer, linkedNode);
        REQUIRE(mainKept && mainRemoved && mainLinked && layerKept && layerLinked);
        CHECK(!root.FindNode(layer, removedNode));
        const uint32 layerRow = root.NodePaths()[layerKept.Value()];
        CHECK(layerRow != 0);
        const Span<const PrefabArchetypeIssue> issues = root.ResolveIssues();
        CHECK(issues.Size() == 2);
        CHECK(HasRemovedReference(issues, AssetB, layerRow, keptNode));
        CHECK(HasRemovedReference(issues, AssetB, layerRow, linkedNode));

        ObjectHandle spawned[5];
        auto made = scene.Spawn(out.root, Span<ObjectHandle>(spawned, 5));
        REQUIRE(made);
        CHECK(scene.TargetOf(spawned[mainKept.Value()]) ==
              DerivePrefabEntityId(made.Value().instanceGuid, removedNode));
        CHECK(partnerOf(spawned[mainLinked.Value()]) == spawned[mainRemoved.Value()]);
        CHECK(scene.TargetOf(spawned[layerKept.Value()]) == Guid{});
        CHECK(partnerOf(spawned[layerLinked.Value()]).IsNull());
    }
}

// 경로를 가진 원형의 추가 중첩(15.23절): Outer의 nested 집합이 Mid(Inner를 M으로 중첩)를 G로 더
// 둔다. 층 노드 주소는 [N, G, M]이고 주소 Entity는 접두를 끝까지 잇는다. 그 안 값 항목이 적용되고,
// [G] 층에 없는 노드를 겨눈 값 항목은 고아이며 묶음 주 층 경로로 귀속한다.
TEST(PrefabResolve_AddedNestedLayerWithInnerPath) {
    ExpandScene scene(18);
    REQUIRE(scene.Ready());
    const ObjectHandle leaf = scene.Scored(BaseScore);
    const Guid leafNode = scene.NodeOf(leaf);
    const ObjectHandle innerRoots[] = {leaf};
    auto record = scene.Record(scene.Scored(TopScore));
    REQUIRE(record);

    auto midInput = scene.Composite(MidAsset, 6);
    REQUIRE(midInput->nested.TryPushBack(scene.Nested(NestedInner, InnerAsset)));
    const Guid deepStep[] = {AddedNestedInner, NestedInner};
    const Guid layerStep[] = {AddedNestedInner};
    SetBuilder set(scene.allocator);
    const uint32 deep = set.ArchetypeAt(Span<const Guid>(deepStep, 2), leafNode);
    const uint32 vanished = set.ArchetypeAt(Span<const Guid>(layerStep, 1), VanishedNode);
    REQUIRE(set.AddNested(AddedNestedInner, MidAsset) != 0);
    set.ValueFrom(record.Value().View(), deep, FieldOf<SaveActor>("score"));
    set.ValueFrom(record.Value().View(), vanished, FieldOf<SaveActor>("score"));
    set.Version(VersionOf<SaveActor>());
    set.Sort();
    auto outerInput = scene.Composite(OuterAsset, 5);
    PrefabPlacement placement = scene.Nested(NestedFirst, InnerAsset);
    placement.overrides = Move(set.set);
    REQUIRE(outerInput->nested.TryPushBack(Move(placement)));

    InputBuilder builder(scene, OuterAsset);
    builder.Add(Move(outerInput));
    builder.Add(Move(midInput));
    builder.Add(scene.PlainInput(innerRoots, InnerAsset));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const PrefabArchetype& root = *out.root;
    REQUIRE(root.NodeCount() == 2);
    const Guid fullPath[] = {NestedFirst, AddedNestedInner, NestedInner};
    const Span<const Guid> full(fullPath, 3);
    CHECK(root.NodeEntity(0) == DerivePrefabEntityId(NestedFirst, leafNode));
    CHECK(root.NodeEntity(1) == DerivePrefabAddressEntity(full, leafNode));
    CHECK(root.NodeEntity(1) ==
          DerivePrefabEntityId(
              NestedFirst,
              DerivePrefabEntityId(AddedNestedInner, DerivePrefabEntityId(NestedInner, leafNode))));
    auto found = root.FindNode(full, leafNode);
    CHECK(found && found.Value() == 1);
    const PrefabArchetypePath& row = root.Paths()[root.NodePaths()[1]];
    REQUIRE(row.path.Size() == 3);
    CHECK(row.path[0] == NestedFirst && row.path[1] == AddedNestedInner &&
          row.path[2] == NestedInner);
    CHECK(row.transforms.Size() == 3);
    CHECK(root.MaxNestingHeight() == 3);
    const Span<const PrefabArchetypeIssue> issues = root.ResolveIssues();
    REQUIRE(issues.Size() == 1);
    CHECK(HasResolveIssue(issues, OuterAsset, AssetDiagnosticCode::PrefabOverrideOrphaned,
                          PrefabOverrideEntryKind::Value, 1, root.NodePaths()[0]));
    CHECK(issues[0].issue.node == VanishedNode);

    ObjectHandle spawned[2];
    auto made = scene.Spawn(out.root, Span<ObjectHandle>(spawned, 2));
    REQUIRE(made);
    CHECK(scene.ScoreOf(spawned[0]) == BaseScore);
    CHECK(scene.ScoreOf(spawned[1]) == TopScore);
}

// Cooked 펼치기: Cooked 해석 입력으로 펼쳐 Cooked PrefabWorld에 spawn한 값이 바깥 override다.
// Cooked의 고아 값 항목은 해석 실패 InvalidArgument다(13.6.4절).
TEST(PrefabResolve_CookedExpansion) {
    ExpandScene scene(16);
    REQUIRE(scene.Ready(ClassDefaultsConfiguration::Cooked));
    const ObjectHandle leaf = scene.Scored(BaseScore);
    const Guid leafNode = scene.NodeOf(leaf);
    const ObjectHandle innerRoots[] = {leaf};
    auto record = scene.Record(scene.Scored(OuterScore));
    REQUIRE(record);

    auto resolveWith = [&](Guid address, PrefabResolveOutput& out, AssetDiagnostic& failure) {
        SetBuilder set(scene.allocator);
        set.ValueFrom(record.Value().View(), set.Archetype(address), FieldOf<SaveActor>("score"));
        set.Version(VersionOf<SaveActor>());
        auto outerInput = scene.Composite(OuterAsset, 5);
        PrefabPlacement placement = scene.Nested(NestedFirst, InnerAsset);
        placement.overrides = Move(set.set);
        CHECK(outerInput->nested.TryPushBack(Move(placement)));
        InputBuilder builder(scene, OuterAsset);
        builder.Add(Move(outerInput));
        builder.Add(scene.PlainInput(innerRoots, InnerAsset));
        return Resolve(scene, builder, out, failure, ClassDefaultsConfiguration::Cooked);
    };

    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(resolveWith(leafNode, out, failure));
    REQUIRE(out.root->NodeCount() == 1);
    CHECK(out.root->NodeEntity(0) == DerivePrefabEntityId(NestedFirst, leafNode));
    ObjectHandle spawned[1];
    auto made = scene.Spawn(out.root, Span<ObjectHandle>(spawned, 1));
    REQUIRE(made);
    CHECK(scene.ScoreOf(spawned[0]) == OuterScore);

    PrefabResolveOutput orphan(scene.allocator);
    AssetDiagnostic orphanFailure;
    auto rejected = resolveWith(VanishedNode, orphan, orphanFailure);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(orphanFailure.asset == OuterAsset);
    CHECK(orphanFailure.code == AssetDiagnosticCode::PrefabOverrideOrphaned);
}

// 펼친 노드 합이 MaxPrefabInstanceNodes를 넘으면(MaxPrefabNodes 노드 prefab 17개 중첩) Stage 전에
// CapacityExceeded·PrefabNodeLimit다(진단 asset은 펼친 prefab — Docs/Design/Prefab/
// 30-Pf8cPartialGraphs.ko.md 16.38.1절 E2 합 한도).
TEST(PrefabResolve_NodeLimitAfterExpansion) {
    ExpandScene scene(4);
    REQUIRE(scene.Ready());
    Array<ObjectHandle> innerRoots(scene.allocator);
    for (uint32 index = 0; index < MaxPrefabNodes; ++index) {
        REQUIRE(innerRoots.TryPushBack(scene.Scored(static_cast<int32>(index))));
    }

    auto outerInput = scene.Composite(OuterAsset, 5);
    for (uint32 index = 0; index < LimitPlacements; ++index) {
        REQUIRE(outerInput->nested.TryPushBack(
            scene.Nested(Guid{0x4c494d4954000000ull, index + 1}, InnerAsset)));
    }

    InputBuilder builder(scene, OuterAsset);
    builder.Add(Move(outerInput));
    builder.Add(scene.PlainInput(innerRoots.View(), InnerAsset));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    auto made = Resolve(scene, builder, out, failure);
    REQUIRE(!made);
    CHECK(made.Error() == ErrorCode::CapacityExceeded);
    CHECK(failure.code == AssetDiagnosticCode::PrefabNodeLimit);
    CHECK(failure.asset == OuterAsset);
    CHECK(out.root.Get() == nullptr);
}

// 중첩 집합의 추가 Actor와 payload Entity는 N 다시 매기기에서 함께 접두를 받는다(15.6절 2): 추가
// Actor의 target(안쪽 노드)과 안쪽 Actor target 값 항목(추가 Actor)이 모두 Derive(N, ·)가 된다.
TEST(PrefabResolve_NestedAddedActorAndPayloadEntityPrefixed) {
    ExpandScene scene(5);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Scored(BaseScore);
    const Guid node = scene.NodeOf(actor);
    const ObjectHandle innerRoots[] = {actor};
    const ObjectHandle addedDonor = scene.Scored(AddedScore);
    REQUIRE(scene.source->With<SaveActor>(
        addedDonor, [&](SaveActor& value) noexcept { value.target.entity = node; }));
    const ObjectHandle valueDonor = scene.Scored(BaseScore);
    REQUIRE(scene.source->With<SaveActor>(
        valueDonor, [&](SaveActor& value) noexcept { value.target.entity = AddedActor; }));
    auto addedRecord = scene.Record(addedDonor);
    auto valueRecord = scene.Record(valueDonor);
    REQUIRE(addedRecord && valueRecord);

    SetBuilder set(scene.allocator);
    const uint32 inner = set.Archetype(node);
    // 추가 Actor는 빈 record로 만들고 값은 그 주소의 값 항목으로 준다.
    const uint32 added = set.Add(PrefabAddedNodeKind::Object, 0, GeneratedType<SaveActor>::Id(),
                                 Name{}, AddedActor, GeneratedType<SaveActor>::Schema().version);
    REQUIRE(added != 0);
    set.TargetFrom(valueRecord.Value().View(), inner);
    set.ValueFrom(addedRecord.Value().View(), added, FieldOf<SaveActor>("score"));
    set.TargetFrom(addedRecord.Value().View(), added);
    set.Version(VersionOf<SaveActor>());
    set.Sort();
    auto outerInput = scene.Composite(OuterAsset, 5);
    PrefabPlacement placement = scene.Nested(NestedFirst, InnerAsset);
    placement.overrides = Move(set.set);
    REQUIRE(outerInput->nested.TryPushBack(Move(placement)));

    InputBuilder builder(scene, OuterAsset);
    builder.Add(Move(outerInput));
    builder.Add(scene.PlainInput(innerRoots, InnerAsset));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const PrefabArchetype& root = *out.root;
    REQUIRE(root.NodeCount() == 2);
    CHECK(root.NodeInfo()[1].node == AddedActor);
    CHECK(root.NodePaths()[0] == root.NodePaths()[1]);
    CHECK(root.NodeEntity(1) == DerivePrefabEntityId(NestedFirst, AddedActor));
    CHECK(root.HoldsSoftEntityIds());

    ObjectHandle spawned[2];
    auto made = scene.Spawn(out.root, Span<ObjectHandle>(spawned, 2));
    REQUIRE(made);
    const Guid instance = made.Value().instanceGuid;
    CHECK(scene.TargetOf(spawned[0]) ==
          DerivePrefabEntityId(instance, DerivePrefabEntityId(NestedFirst, AddedActor)));
    CHECK(scene.TargetOf(spawned[1]) ==
          DerivePrefabEntityId(instance, DerivePrefabEntityId(NestedFirst, node)));
    CHECK(scene.ScoreOf(spawned[1]) == AddedScore);

    // 펼친 원형의 spawn 집합이 중첩 노드를 지우면 그 노드를 가리키던 값(주소 Entity
    // Derive(N, NodeGuid))이 빈다 — spawn의 지우기 대응은 원형 NodeEntity다.
    SetBuilder removal(scene.allocator);
    PrefabNodeAddress address(scene.allocator);
    REQUIRE(address.instancePath.TryPushBack(NestedFirst));
    address.node = node;
    REQUIRE(removal.set.addresses.TryPushBack(Move(address)));
    removal.set.archetypeNodes = 1;
    REQUIRE(removal.set.removed.TryPushBack(1));
    ObjectHandle trimmed[2];
    auto again = scene.Spawn(out.root, Span<ObjectHandle>(trimmed, 2), &removal.set);
    REQUIRE(again);
    CHECK(trimmed[0].IsNull());
    CHECK(scene.TargetOf(trimmed[1]) == Guid{});
    CHECK(scene.target->GetEntityId(trimmed[1]) ==
          DerivePrefabEntityId(again.Value().instanceGuid,
                               DerivePrefabEntityId(NestedFirst, AddedActor)));
}

// 중첩 집합이 지운 노드를 가리키던 SoftEntityId는 비고, 진단은 {PrefabReferenceToRemovedNode,
// Removed, 본문 항목} — 귀속은 펼친 prefab·그 노드의 경로 번호다(15.20절). 사라진 노드를 겨눈 값
// 항목은 고아이고 묶음 주 층 경로로 귀속한다.
TEST(PrefabResolve_RemovedNestedNodeSoftEntityCleared) {
    ExpandScene scene(6);
    REQUIRE(scene.Ready());
    const ObjectHandle kept = scene.Scored(BaseScore);
    const ObjectHandle removed = scene.Scored(MiddleScore);
    const Guid keptNode = scene.NodeOf(kept);
    const Guid removedNode = scene.NodeOf(removed);
    REQUIRE(scene.source->With<SaveActor>(
        kept, [&](SaveActor& value) noexcept { value.target.entity = removedNode; }));
    const ObjectHandle innerRoots[] = {kept, removed};
    const ObjectHandle donor = scene.Scored(OuterScore);
    auto record = scene.Record(donor);
    REQUIRE(record);

    SetBuilder set(scene.allocator);
    // 원형 주소는 원형 노드 순서(NodeGuid 순)와 무관하게 둔다(주소 번호는 집합 안 번호다).
    const uint32 keptAddress = set.Address(keptNode);
    const uint32 removedAddress = set.Address(removedNode);
    const uint32 vanished = set.Archetype(VanishedNode);
    REQUIRE(set.set.removed.TryPushBack(removedAddress));
    set.ValueFrom(record.Value().View(), vanished, FieldOf<SaveActor>("score"));
    set.Version(VersionOf<SaveActor>());
    (void)keptAddress;
    auto outerInput = scene.Composite(OuterAsset, 5);
    PrefabPlacement placement = scene.Nested(NestedFirst, InnerAsset);
    placement.overrides = Move(set.set);
    REQUIRE(outerInput->nested.TryPushBack(Move(placement)));

    InputBuilder builder(scene, OuterAsset);
    builder.Add(Move(outerInput));
    builder.Add(scene.PlainInput(innerRoots, InnerAsset));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const PrefabArchetype& root = *out.root;
    REQUIRE(root.NodeCount() == 1);
    CHECK(root.NodeInfo()[0].node == keptNode);
    const uint32 nestedPath = root.NodePaths()[0];
    CHECK(nestedPath != 0);
    const Span<const PrefabArchetypeIssue> issues = root.ResolveIssues();
    CHECK(HasResolveIssue(issues, OuterAsset, AssetDiagnosticCode::PrefabReferenceToRemovedNode,
                          PrefabOverrideEntryKind::Removed, PrefabOverrideBodyEntry, nestedPath));
    CHECK(HasResolveIssue(issues, OuterAsset, AssetDiagnosticCode::PrefabOverrideOrphaned,
                          PrefabOverrideEntryKind::Value, 0, nestedPath));
    CHECK(issues.Size() == 2);

    ObjectHandle spawned[1];
    auto made = scene.Spawn(out.root, Span<ObjectHandle>(spawned, 1));
    REQUIRE(made);
    CHECK(scene.TargetOf(spawned[0]) == Guid{});
}

// 펼친 뒤 Required가 비면(지운 노드를 가리킴) 끝 인코딩이 InvalidArgument로 해석을 실패시킨다.
TEST(PrefabResolve_RequiredMissingAfterExpansion) {
    ExpandScene scene(7);
    REQUIRE(scene.Ready());
    const ObjectHandle needy = scene.Author<NeedyActor>();
    const ObjectHandle needed = scene.Scored(BaseScore);
    auto component = scene.source->With<NeedyActor>(
        needy, [](NeedyActor& value) noexcept { return value.needy.Handle(); });
    REQUIRE(component);
    REQUIRE(
        scene.source->With<NeedyComponent>(component.Value(), [&](NeedyComponent& value) noexcept {
            return scene.source->Objects().SetReference(scene.source->Access(), component.Value(),
                                                        value.needed, needed);
        }));
    const ObjectHandle innerRoots[] = {needy, needed};
    SetBuilder set(scene.allocator);
    REQUIRE(set.set.removed.TryPushBack(set.Archetype(scene.NodeOf(needed))));
    auto outerInput = scene.Composite(OuterAsset, 5);
    PrefabPlacement placement = scene.Nested(NestedFirst, InnerAsset);
    placement.overrides = Move(set.set);
    REQUIRE(outerInput->nested.TryPushBack(Move(placement)));

    InputBuilder builder(scene, OuterAsset);
    builder.Add(Move(outerInput));
    builder.Add(scene.PlainInput(innerRoots, InnerAsset));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    auto made = Resolve(scene, builder, out, failure);
    REQUIRE(!made);
    CHECK(made.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.asset == OuterAsset);
    CHECK(out.root.Get() == nullptr);
}

// frame 겹침(15.17절): 바깥 본문과 중첩 prefab이 같은 NodeGuid를 가지면(복제) SoftEntityId를 담을
// 수 있는 타입에 값 항목이 있을 때만 Unsupported·PrefabDuplicateNodeGuid다. 항목이 없거나
// SoftEntityId를 담을 수 없는 타입이면 성공한다.
TEST(PrefabResolve_FrameCollisionRejected) {
    ExpandScene scene(8);
    REQUIRE(scene.Ready());
    const ObjectHandle shared = scene.Scored(BaseScore);
    const Guid node = scene.NodeOf(shared);
    const ObjectHandle roots[] = {shared};
    const ObjectHandle donor = scene.Scored(OuterScore);
    auto record = scene.Record(donor);
    REQUIRE(record);

    auto resolveWith = [&](PrefabOverrideSet* overrides, AssetDiagnostic& failure) {
        auto outerInput = scene.PlainInput(roots, OuterAsset);
        PrefabPlacement placement = scene.Nested(NestedFirst, InnerAsset);
        if (overrides != nullptr) {
            placement.overrides = Move(*overrides);
        }

        CHECK(outerInput->nested.TryPushBack(Move(placement)));
        InputBuilder builder(scene, OuterAsset);
        builder.Add(Move(outerInput));
        builder.Add(scene.PlainInput(roots, InnerAsset));
        PrefabResolveOutput out(scene.allocator);
        return Resolve(scene, builder, out, failure);
    };

    SetBuilder set(scene.allocator);
    set.ValueFrom(record.Value().View(), set.Archetype(node), FieldOf<SaveActor>("score"));
    set.Version(VersionOf<SaveActor>());
    AssetDiagnostic failure;
    auto rejected = resolveWith(&set.set, failure);
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::Unsupported);
    CHECK(failure.code == AssetDiagnosticCode::PrefabDuplicateNodeGuid);
    CHECK(failure.asset == OuterAsset);

    AssetDiagnostic plain;
    CHECK(resolveWith(nullptr, plain));

    // SoftEntityId를 담을 수 있는 타입의 추가 노드만 있어도 거부한다.
    SetBuilder adds(scene.allocator);
    (void)adds.Archetype(node);
    REQUIRE(adds.Add(PrefabAddedNodeKind::Object, 0, GeneratedType<SaveActor>::Id(), Name{},
                     AddedActor, GeneratedType<SaveActor>::Schema().version) != 0);
    AssetDiagnostic addedFailure;
    auto addedRejected = resolveWith(&adds.set, addedFailure);
    CHECK(!addedRejected && addedRejected.Error() == ErrorCode::Unsupported);
    CHECK(addedFailure.code == AssetDiagnosticCode::PrefabDuplicateNodeGuid);

    // SoftEntityId를 담을 수 없는 타입(PrefabCacheActor)의 값 항목은 통과한다.
    const ObjectHandle cached = scene.Author<PrefabCacheActor>();
    const ObjectHandle cachedRoots[] = {cached};
    const ObjectHandle cachedDonor = scene.Author<PrefabCacheActor>();
    REQUIRE(scene.source->With<PrefabCacheActor>(
        cachedDonor, [](PrefabCacheActor& value) noexcept { value.kept = OuterScore; }));
    auto cachedRecord = scene.Record(cachedDonor);
    REQUIRE(cachedRecord);
    SetBuilder colorOnly(scene.allocator);
    colorOnly.ValueFrom(cachedRecord.Value().View(), colorOnly.Archetype(scene.NodeOf(cached)),
                        FieldOf<PrefabCacheActor>("kept"));
    colorOnly.Version(VersionOf<PrefabCacheActor>());
    auto outerInput = scene.PlainInput(cachedRoots, OuterAsset);
    PrefabPlacement placement = scene.Nested(NestedFirst, InnerAsset);
    placement.overrides = Move(colorOnly.set);
    REQUIRE(outerInput->nested.TryPushBack(Move(placement)));
    InputBuilder builder(scene, OuterAsset);
    builder.Add(Move(outerInput));
    builder.Add(scene.PlainInput(cachedRoots, InnerAsset));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic passed;
    CHECK(Resolve(scene, builder, out, passed));
}

// 추가 중첩 층을 거친 frame 겹침(15.23절 작은 빈틈, Docs/Design/Prefab/26-Pf7fDuplicate.ko.md
// 16.34.2절 D9): 바깥 본문 Actor NodeGuid가 Derive(G, x)이고 중첩 집합이 같은 안쪽 prefab을 G로
// 더하며 SoftEntityId를 담을 수 있는 노드 x에 값을 주면
// Unsupported·PrefabDuplicateNodeGuid다(편집기는 붙여넣기 때 Entity를 새로 매겨 이 꼴을 만들지
// 않으므로 해석 입력으로 만든다). 바깥 Actor NodeGuid가 다르면 같은 집합으로 성공한다.
TEST(PrefabResolve_FrameCollisionThroughAddedNested) {
    ExpandScene scene(39);
    REQUIRE(scene.Ready());
    const ObjectHandle inner = scene.Scored(BaseScore);
    const Guid node = scene.NodeOf(inner);
    const ObjectHandle innerRoots[] = {inner};
    const ObjectHandle donor = scene.Scored(OuterScore);
    auto record = scene.Record(donor);
    REQUIRE(record);

    auto resolveWith = [&](const Guid& outerNode, AssetDiagnostic& failure) {
        SpawnParams params;
        params.level = scene.sourceLevel;
        params.entityGuid = outerNode;
        auto outer = scene.source->SpawnActor<SaveActor>(params);
        CHECK(outer);
        const ObjectHandle outerRoots[] = {outer ? outer.Value() : ObjectHandle{}};
        SetBuilder set(scene.allocator);
        const uint32 address = set.Archetype(node);
        (void)set.AddNested(AddedNestedOuter, InnerAsset);
        set.ValueFrom(record.Value().View(), address, FieldOf<SaveActor>("score"));
        set.Version(VersionOf<SaveActor>());
        auto outerInput = scene.PlainInput(outerRoots, OuterAsset);
        PrefabPlacement placement = scene.Nested(NestedFirst, InnerAsset);
        placement.overrides = Move(set.set);
        CHECK(outerInput->nested.TryPushBack(Move(placement)));
        InputBuilder builder(scene, OuterAsset);
        builder.Add(Move(outerInput));
        builder.Add(scene.PlainInput(innerRoots, InnerAsset));
        PrefabResolveOutput out(scene.allocator);
        return Resolve(scene, builder, out, failure);
    };

    AssetDiagnostic failure;
    auto rejected = resolveWith(DerivePrefabEntityId(AddedNestedOuter, node), failure);
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::Unsupported);
    CHECK(failure.code == AssetDiagnosticCode::PrefabDuplicateNodeGuid);
    CHECK(failure.asset == OuterAsset);

    AssetDiagnostic passed;
    CHECK(resolveWith(AddedNestedInner, passed));
}

// 층 원형의 기본값 변경은 펼친 원형 ChangedDefaults로 전파되고 Judged()는 다시 인코딩한 표의
// 판정이라 비었다(15.17절).
TEST(PrefabResolve_ChangedDefaultsPropagate) {
    ExpandScene scene(9);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Scored(BaseScore);
    const ObjectHandle roots[] = {actor};
    auto inner = scene.PlainInput(roots, AssetA);
    // 저장 때 기본값 지문을 다르게 둔다(Editor는 Warning과 계속 — ChangedDefaults).
    REQUIRE(!inner->bodyTypes.IsEmpty());
    inner->bodyTypes[0].classDefaults = KeyOf(9);
    auto variant = scene.Composite(AssetB, 2);
    variant->base = AssetA;
    InputBuilder builder(scene, AssetB);
    builder.Add(Move(variant));
    builder.Add(Move(inner));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    REQUIRE(out.resolved.Size() == 2);
    CHECK(out.resolved[0]->ChangedDefaults());
    CHECK(out.root->ChangedDefaults());
    CHECK(out.root->Graphs()[0].judged.changedDefaults.IsEmpty());
}

// 계약 위반: 항목 0개·원형도 입력도 없는 항목·자식 항목 없음·캐시 원형 구성 다름·이름 pool
// 없음·입력 모양(15.21절)은 InvalidArgument다(참조 행 계약은 PrefabCrossReferenceTests.cpp). 캐시
// 자식과 추가 NestedInstance로는 성공한다.
TEST(PrefabResolve_ExpansionContractAndLaterStage) {
    ExpandScene scene(10);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Scored(BaseScore);
    const ObjectHandle roots[] = {actor};
    PrefabResolveOutput out(scene.allocator);

    {
        InputBuilder empty(scene, AssetA);
        AssetDiagnostic failure;
        auto made = Resolve(scene, empty, out, failure);
        CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
    }

    {
        // 원형도 입력도 없는 항목이다.
        InputBuilder hollow(scene, AssetA);
        PrefabResolveEntry entry;
        entry.asset = AssetA;
        REQUIRE(hollow.input.entries.TryPushBack(Move(entry)));
        AssetDiagnostic failure;
        auto made = Resolve(scene, hollow, out, failure);
        CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
    }

    {
        // 캐시 자식으로 성공한다(새로 해석한 원형은 variant 하나).
        auto cachedBase =
            ResolvePrefabArchetype(scene.allocator, scene.types, ClassDefaultsConfiguration::Editor,
                                   Move(*scene.PlainInput(roots, AssetA)));
        REQUIRE(cachedBase);
        auto variant = scene.Composite(AssetB, 2);
        variant->base = AssetA;
        InputBuilder cached(scene, AssetB);
        cached.Add(Move(variant));
        cached.Cached(cachedBase.Value());
        AssetDiagnostic failure;
        REQUIRE(Resolve(scene, cached, out, failure));
        CHECK(out.resolved.Size() == 1);
        CHECK(out.root->NodeCount() == 1);
        CHECK(out.root->NodeEntity(0) == scene.NodeOf(actor));
    }

    {
        // 입력 모양: 기준과 nested가 함께 있음, 기준 없이 overrides가 있음.
        auto variant = scene.Composite(AssetB, 2);
        variant->base = AssetA;
        REQUIRE(variant->nested.TryPushBack(scene.Nested(NestedFirst, InnerAsset)));
        InputBuilder mixed(scene, AssetB);
        mixed.Add(Move(variant));
        mixed.Add(scene.PlainInput(roots, AssetA));
        mixed.Add(scene.PlainInput(roots, InnerAsset));
        AssetDiagnostic failure;
        auto made = Resolve(scene, mixed, out, failure);
        CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.asset == AssetB);

        auto plain = scene.PlainInput(roots, AssetC);
        SetBuilder stray(scene.allocator);
        (void)stray.Archetype(scene.NodeOf(actor));
        plain->overrides = Move(stray.set);
        REQUIRE(plain->nested.TryPushBack(scene.Nested(NestedFirst, InnerAsset)));
        InputBuilder strayInput(scene, AssetC);
        strayInput.Add(Move(plain));
        strayInput.Add(scene.PlainInput(roots, InnerAsset));
        AssetDiagnostic strayFailure;
        auto strayMade = Resolve(scene, strayInput, out, strayFailure);
        CHECK(!strayMade && strayMade.Error() == ErrorCode::InvalidArgument);
        CHECK(strayFailure.asset == AssetC);
    }

    {
        auto variant = scene.Composite(AssetB, 2);
        variant->base = AssetA;
        InputBuilder orphan(scene, AssetB);
        orphan.Add(Move(variant));
        AssetDiagnostic failure;
        auto made = Resolve(scene, orphan, out, failure);
        CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.asset == AssetB);
    }

    {
        auto plain =
            ResolvePrefabArchetype(scene.allocator, scene.types, ClassDefaultsConfiguration::Editor,
                                   Move(*scene.PlainInput(roots, AssetA)));
        REQUIRE(plain);
        auto variant = scene.Composite(AssetB, 2);
        variant->base = AssetA;
        InputBuilder cooked(scene, AssetB);
        cooked.Add(Move(variant));
        cooked.Cached(plain.Value());
        AssetDiagnostic failure;
        auto made = Resolve(scene, cooked, out, failure, ClassDefaultsConfiguration::Cooked);
        CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.asset == AssetA);
    }

    {
        auto variant = scene.Composite(AssetB, 2);
        variant->base = AssetA;
        InputBuilder nameless(scene, AssetB);
        nameless.input.names = nullptr;
        nameless.Add(Move(variant));
        nameless.Add(scene.PlainInput(roots, AssetA));
        AssetDiagnostic failure;
        auto made = Resolve(scene, nameless, out, failure);
        CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
    }

    {
        // 추가 NestedInstance는 PF6c2b1부터 펼친다(같은 NodeGuid라도 G 층 주소 Entity가 다르다).
        SetBuilder set(scene.allocator);
        (void)set.Archetype(scene.NodeOf(actor));
        (void)set.AddNested(AddedActor, InnerAsset);
        auto variant = scene.Composite(AssetB, 2);
        variant->base = AssetA;
        variant->overrides = Move(set.set);
        InputBuilder nested(scene, AssetB);
        nested.Add(Move(variant));
        nested.Add(scene.PlainInput(roots, AssetA));
        nested.Add(scene.PlainInput(roots, InnerAsset));
        AssetDiagnostic failure;
        REQUIRE(Resolve(scene, nested, out, failure));
        REQUIRE(out.root->NodeCount() == 2);
        CHECK(out.root->NodeEntity(0) == scene.NodeOf(actor));
        CHECK(out.root->NodeEntity(1) == DerivePrefabEntityId(AddedActor, scene.NodeOf(actor)));
    }
}

// ---- 흡수(Docs/Design/Prefab/17-Pf7cApply.ko.md 16.28.7절·16.29.1절 F5) ----

namespace {

// 흡수 시험 값이다(원형 값 — Apply 뒤 원형이 지닌 값, 추가 Record 값과 다르다).
constexpr int32 ArchetypeTotal = 4;

// 노드 하나의 NodeGuid 표다(저장이 묻는 더한 노드 NodeGuid).
struct OneGuid {
    ObjectHandle handle;
    Guid guid;

    static Result<Guid> Lookup(ObjectHandle node, void* user) noexcept {
        const auto* self = static_cast<const OneGuid*>(user);
        return Result<Guid>::Success(node == self->handle ? self->guid : Guid{});
    }

    PrefabNodeGuids Guids() const noexcept {
        return PrefabNodeGuids{&OneGuid::Lookup, const_cast<OneGuid*>(this)};
    }
};

// source Actor actor에 total인 PrefabEventComponent를 더한다.
ObjectHandle AuthorEvent(ExpandScene& scene, ObjectHandle actor, int32 total) noexcept {
    auto component = scene.source->AddComponent<world_fixture::PrefabEventComponent>(actor);
    CHECK(component);
    if (!component) {
        return ObjectHandle{};
    }

    CHECK(scene.source->With<world_fixture::PrefabEventComponent>(
        component.Value(),
        [total](world_fixture::PrefabEventComponent& value) noexcept { value.total = total; }));
    return component.Value();
}

int32 TotalOf(World& world, ObjectHandle component) noexcept {
    auto total = world.With<world_fixture::PrefabEventComponent>(
        component, [](world_fixture::PrefabEventComponent& value) noexcept { return value.total; });
    CHECK(total);
    return total ? total.Value() : -1;
}

bool HasCode(Span<const PrefabArchetypeIssue> issues, AssetDiagnosticCode code) noexcept {
    for (const PrefabArchetypeIssue& issue : issues) {
        if (issue.issue.code == code) {
            return true;
        }
    }

    return false;
}

// 기증 Component(total = AddedScore — 원형 밖 Actor 아래)의 추가 Record다.
Array<uint8> AddedEventRecord(ExpandScene& scene) noexcept {
    const ObjectHandle holder = scene.Scored(0);
    auto record = scene.Record(AuthorEvent(scene, holder, AddedScore));
    CHECK(record);
    return record ? Move(record.Value()) : Array<uint8>(scene.allocator);
}

} // namespace

// variant B의 추가 Component X(기준 Actor 아래, NodeGuid AddedComponent)가 Apply로 기준 A에
// 들어가면(같은 NodeGuid·Outer·타입) 펼치기가 흡수한다: 노드는 하나이고 값은 추가 Record 값이며
// PrefabAddedNodeAbsorbed 진단이 B 층에 남는다(흡수는 spawn과 펼치기가 같이 쓰는 적용 부품이다).
TEST(PrefabResolve_VariantAddedNodeAbsorbedAfterApply) {
    ExpandScene scene(36);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Scored(BaseScore);
    const Guid node = scene.NodeOf(actor);
    const Array<uint8> record = AddedEventRecord(scene);
    const OneGuid guids{AuthorEvent(scene, actor, ArchetypeTotal), AddedComponent};
    const ObjectHandle roots[] = {actor};
    SetBuilder b(scene.allocator);
    const uint32 base = b.Archetype(node);
    REQUIRE(b.Add(PrefabAddedNodeKind::Object, base,
                  GeneratedType<world_fixture::PrefabEventComponent>::Id(), scene.Intern("Extra"),
                  AddedComponent,
                  GeneratedType<world_fixture::PrefabEventComponent>::Schema().version,
                  record.View()) != 0);
    auto bInput = scene.Composite(AssetB, 2);
    bInput->base = AssetA;
    bInput->overrides = Move(b.set);
    InputBuilder builder(scene, AssetB);
    builder.Add(Move(bInput));
    builder.Add(scene.PlainInput(roots, AssetA, guids.Guids()));

    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const PrefabArchetype& root = *out.root;
    REQUIRE(root.NodeCount() == 2);
    auto component = root.FindNode(Span<const Guid>{}, AddedComponent);
    REQUIRE(component);
    CHECK(HasResolveIssue(root.ResolveIssues(), AssetB,
                          AssetDiagnosticCode::PrefabAddedNodeAbsorbed,
                          PrefabOverrideEntryKind::Added, 0, 0));
    CHECK(!HasCode(root.ResolveIssues(), AssetDiagnosticCode::PrefabOverrideOrphaned));

    ObjectHandle spawned[2];
    auto made = scene.Spawn(out.root, Span<ObjectHandle>(spawned, 2));
    REQUIRE(made);
    CHECK(TotalOf(*scene.target, spawned[component.Value()]) == AddedScore);
}

// 바깥 prefab의 중첩 override(nested[i].overrides)가 더한 Component X가 Apply로 안쪽 prefab에
// 들어가면 펼치기가 흡수한다: 중첩 노드는 둘(Actor·X)이고 X 값은 추가 Record 값이다.
TEST(PrefabResolve_NestedOverrideAddedNodeAbsorbed) {
    ExpandScene scene(37);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Scored(BaseScore);
    const Guid node = scene.NodeOf(actor);
    const Array<uint8> record = AddedEventRecord(scene);
    const OneGuid guids{AuthorEvent(scene, actor, ArchetypeTotal), AddedComponent};
    const ObjectHandle innerRoots[] = {actor};
    const ObjectHandle body = scene.Scored(0);
    const ObjectHandle bodyRoots[] = {body};
    SetBuilder first(scene.allocator);
    const uint32 address = first.Archetype(node);
    REQUIRE(first.Add(PrefabAddedNodeKind::Object, address,
                      GeneratedType<world_fixture::PrefabEventComponent>::Id(),
                      scene.Intern("Extra"), AddedComponent,
                      GeneratedType<world_fixture::PrefabEventComponent>::Schema().version,
                      record.View()) != 0);
    auto outerInput = scene.PlainInput(bodyRoots, OuterAsset);
    PrefabPlacement placement = scene.Nested(NestedFirst, InnerAsset);
    placement.overrides = Move(first.set);
    REQUIRE(outerInput->nested.TryPushBack(Move(placement)));
    InputBuilder builder(scene, OuterAsset);
    builder.Add(Move(outerInput));
    builder.Add(scene.PlainInput(innerRoots, InnerAsset, guids.Guids()));

    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const PrefabArchetype& root = *out.root;
    REQUIRE(root.NodeCount() == 3);
    const Guid path[] = {NestedFirst};
    auto component = root.FindNode(Span<const Guid>(path, 1), AddedComponent);
    REQUIRE(component);
    CHECK(HasCode(root.ResolveIssues(), AssetDiagnosticCode::PrefabAddedNodeAbsorbed));
    CHECK(!HasCode(root.ResolveIssues(), AssetDiagnosticCode::PrefabOverrideOrphaned));
    // 집합의 주 층 빈 경로 노드로 흡수했다 — Entity가 그대로다.
    CHECK(!HasCode(root.ResolveIssues(), AssetDiagnosticCode::PrefabAddedNodeAddressChanged));

    ObjectHandle spawned[3];
    auto made = scene.Spawn(out.root, Span<ObjectHandle>(spawned, 3));
    REQUIRE(made);
    CHECK(TotalOf(*scene.target, spawned[component.Value()]) == AddedScore);
}

// 바깥 집합이 중첩 경로 [M]의 Actor 아래 더한 Component X가 Apply로 안쪽 prefab에 들어가면 흡수하되
// 노드 Entity가 바뀐다(AddressEntity([M], X) — 16.29.8절). 옛 Entity X를 가리키던 값은 매달리지
// 않고 빈다(만들지 않은 노드처럼). Component라 SoftEntityId 참조(소유 Actor·이름)는 바뀌지 않아
// PrefabAddedNodeAddressChanged는 없다(19-Pf7c2Apply PF7c2c2).
TEST(PrefabResolve_NestedPathAbsorbChangesEntity) {
    ExpandScene scene(38);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Scored(BaseScore);
    const Guid node = scene.NodeOf(actor);
    const Array<uint8> record = AddedEventRecord(scene);
    const ObjectHandle donor = scene.Scored(0);
    REQUIRE(scene.source->With<SaveActor>(
        donor, [](SaveActor& value) noexcept { value.target.entity = AddedComponent; }));
    auto pointing = scene.Record(donor);
    REQUIRE(pointing);
    const OneGuid guids{AuthorEvent(scene, actor, ArchetypeTotal), AddedComponent};
    const ObjectHandle innerRoots[] = {actor};

    // Mid = Inner 중첩 M, Outer = Mid 중첩 N(집합이 [M] Actor 아래 X를 더하고 그 Actor의
    // SoftEntityId가 X를 가리킨다).
    auto midInput = scene.Composite(MidAsset, 6);
    REQUIRE(midInput->nested.TryPushBack(scene.Nested(NestedInner, InnerAsset)));
    const Guid innerStep[] = {NestedInner};
    SetBuilder set(scene.allocator);
    const uint32 address = set.ArchetypeAt(Span<const Guid>(innerStep, 1), node);
    REQUIRE(set.Add(PrefabAddedNodeKind::Object, address,
                    GeneratedType<world_fixture::PrefabEventComponent>::Id(), scene.Intern("Extra"),
                    AddedComponent,
                    GeneratedType<world_fixture::PrefabEventComponent>::Schema().version,
                    record.View()) != 0);
    set.TargetFrom(pointing.Value().View(), address);
    set.Version(VersionOf<SaveActor>());
    auto outerInput = scene.Composite(OuterAsset, 5);
    PrefabPlacement placement = scene.Nested(NestedFirst, MidAsset);
    placement.overrides = Move(set.set);
    REQUIRE(outerInput->nested.TryPushBack(Move(placement)));
    InputBuilder builder(scene, OuterAsset);
    builder.Add(Move(outerInput));
    builder.Add(Move(midInput));
    builder.Add(scene.PlainInput(innerRoots, InnerAsset, guids.Guids()));

    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const PrefabArchetype& root = *out.root;
    REQUIRE(root.NodeCount() == 2);
    const Guid deepPath[] = {NestedFirst, NestedInner};
    auto component = root.FindNode(Span<const Guid>(deepPath, 2), AddedComponent);
    auto owner = root.FindNode(Span<const Guid>(deepPath, 2), node);
    REQUIRE(component);
    REQUIRE(owner);
    CHECK(HasCode(root.ResolveIssues(), AssetDiagnosticCode::PrefabAddedNodeAbsorbed));
    CHECK(!HasCode(root.ResolveIssues(), AssetDiagnosticCode::PrefabAddedNodeAddressChanged));
    CHECK(!HasCode(root.ResolveIssues(), AssetDiagnosticCode::PrefabOverrideOrphaned));

    ObjectHandle spawned[2];
    auto made = scene.Spawn(out.root, Span<ObjectHandle>(spawned, 2));
    REQUIRE(made);
    CHECK(TotalOf(*scene.target, spawned[component.Value()]) == AddedScore);
    CHECK(scene.TargetOf(spawned[owner.Value()]) == Guid{});
}

} // namespace prefab_expand_tests_file
