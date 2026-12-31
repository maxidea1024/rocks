#include "PrefabExpandTestScene.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Prefab/PrefabGraphStage.h>
#include <World/LevelExpandedReference.generated.h>

// 4096 노드를 넘는 펼침의 부분 그래프 시험이다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md
// 16.38.3절 PF8c2): 펼치기가 층 원형 그래프를 단위로 묶어 MaxPrefabNodes 이하 그래프 목록을 만들고,
// 그래프 사이 강한·weak 참조를 import로 쓰고, spawn이 모든 그래프를 한 트랜잭션에 올린다. 그래프
// 하나인 펼침은 지금 순서 그대로이고, 한 단위가 MaxPrefabNodes를 넘으면 PrefabNodeLimit다.
using namespace rocks;
using world_fixture::NeedyActor;
using world_fixture::NeedyComponent;
using world_fixture::PrefabLinkActor;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;

namespace prefab_partial_graph_tests_file {

using namespace rocks::prefab_expand_test_support;

namespace {

// 큰 장면 크기다: 안쪽 prefab(3000 노드)을 두 번 중첩하고, 바깥 본문은 첫 중첩과 합쳐 4096을 넘는
// 크기라 본문·첫 중첩·둘째 중첩이 각각 그래프가 된다.
constexpr uint32 InnerNodes = 3000;
constexpr uint32 BodyNodes = 1100;
// 안쪽 prefab에서 SaveActor가 아닌 노드 수다(link Actor 하나, NeedyActor와 그 선언 subobject).
constexpr uint32 InnerSpecialNodes = 3;
constexpr uint32 InnerSaved = InnerNodes - InnerSpecialNodes;
// 큰 장면의 그래프 수다(본문, 첫 중첩, 둘째 중첩).
constexpr usize LargeGraphs = 3;
// 안쪽 SaveActor 점수의 시작 값이다(바깥 본문 SaveActor는 0부터).
constexpr int32 InnerScoreBase = 10000;
// 경계 시험의 안쪽 노드 수다(두 번 중첩하면 정확히 MaxPrefabNodes).
constexpr uint32 HalfNodes = MaxPrefabNodes / 2;
// spawn 인스턴스 Guid다.
constexpr Guid SpawnInstance{0x5041525453000000ull, 1};
constexpr Guid SecondSpawnInstance{0x5041525453000000ull, 2};
constexpr Guid ThirdSpawnInstance{0x5041525453000000ull, 3};
constexpr uint32 U32Wire = static_cast<uint32>(WireType::U32);

// payload가 주소 번호 target인 참조 값 항목이다(0 = null).
void Reference(SetBuilder& builder, uint32 address, Guid field, uint32 target) noexcept {
    PrefabValueOverride value(builder.allocator);
    value.address = address;
    value.wireType = U32Wire;
    REQUIRE(value.path.TryPushBack(field));
    for (uint32 shift = 0; shift < 32; shift += 8) {
        REQUIRE(value.payload.TryPushBack(static_cast<uint8>(target >> shift)));
    }

    REQUIRE(builder.set.values.TryPushBack(Move(value)));
}

// 본문 노드에서 중첩 노드로 가는 참조 행 하나다(경로 단계 하나).
PrefabCrossReference Row(Allocator& allocator, uint32 referrer, Guid instance, Guid node,
                         Guid field) noexcept {
    PrefabCrossReference row(allocator);
    row.referrer = referrer;
    row.target.node = node;
    LevelExpandedReferenceStep step;
    step.field = field;
    CHECK(row.target.instancePath.TryPushBack(instance));
    CHECK(row.path.TryPushBack(step));
    return row;
}

// record 참조 자리의 번호를 out(Array<uint32>)에 모은다(VisitRecordReferenceSlots 콜백).
Result<void> PartialGraphSlotNumber(const ReferenceSlotInfo& slot, void* user) noexcept {
    return static_cast<Array<uint32>*>(user)->TryPushBack(slot.number);
}

// record의 모든 참조 번호다(걷지 못한 자리가 있으면 시험 실패).
Array<uint32> PartialGraphNumbers(Allocator& allocator, TypeRegistry& types,
                                  Span<const uint8> record) noexcept {
    Array<uint32> out(allocator);
    auto visited =
        VisitRecordReferenceSlots(allocator, types, record, &PartialGraphSlotNumber, &out);
    CHECK(visited);
    CHECK(visited && visited.Value().unknownMembers == 0);
    return out;
}

bool HasNumber(const Array<uint32>& numbers, uint32 value) noexcept {
    for (const uint32 number : numbers) {
        if (number == value) {
            return true;
        }
    }

    return false;
}

// 원형 노드 index의 경로다.
Span<const Guid> PathOf(const PrefabArchetype& archetype, uint32 index) noexcept {
    return archetype.Paths()[archetype.NodePaths()[index]].path.View();
}

// 그래프 목록 계약을 본다: 구간이 이어지고 합이 노드 수, 그래프마다 1..MaxPrefabNodes 노드, 이웃
// 두 그래프의 합은 MaxPrefabNodes를 넘음(탐욕 묶기), import는 원형 노드(자기 그래프 밖) 또는
// PrefabGraphImportNone, 그래프 안 Outer는 같은 그래프의 앞 노드다.
void CheckGraphList(Allocator& allocator, const PrefabArchetype& archetype) noexcept {
    const Span<const PrefabArchetypeGraph> graphs = archetype.Graphs();
    REQUIRE(graphs.Size() <= MaxPrefabGraphs);
    uint32 next = 0;
    for (usize index = 0; index < graphs.Size(); ++index) {
        const PrefabArchetypeGraph& graph = graphs[index];
        CHECK(graph.firstNode == next);
        CHECK(graph.nodeCount >= 1 && graph.nodeCount <= MaxPrefabNodes);
        CHECK(!graph.body.IsEmpty());
        CHECK(graph.imports.Size() == graph.importTypes.Size());
        if (index != 0) {
            CHECK(graphs[index - 1].nodeCount + graph.nodeCount > MaxPrefabNodes);
        }

        for (const uint32 import : graph.imports) {
            if (import == PrefabGraphImportNone) {
                continue;
            }

            CHECK(import < archetype.NodeCount());
            CHECK(import < graph.firstNode || import >= graph.firstNode + graph.nodeCount);
        }

        next += graph.nodeCount;
    }

    CHECK(next == archetype.NodeCount());
    Array<GraphNodeTableEntry> table(allocator);
    REQUIRE(ReadPrefabArchetypeNodes(allocator, archetype, table));
    REQUIRE(table.Size() == archetype.NodeCount());
    for (const PrefabArchetypeGraph& graph : graphs) {
        for (uint32 node = graph.firstNode; node < graph.firstNode + graph.nodeCount; ++node) {
            const uint32 outer = table[node].outer;
            if (outer != 0) {
                CHECK(outer - 1 >= graph.firstNode);
                CHECK(outer - 1 < node);
            }
        }
    }
}

// node를 담은 그래프 번호다.
usize GraphOf(const PrefabArchetype& archetype, uint32 node) noexcept {
    const Span<const PrefabArchetypeGraph> graphs = archetype.Graphs();
    for (usize index = 0; index < graphs.Size(); ++index) {
        if (node >= graphs[index].firstNode &&
            node < graphs[index].firstNode + graphs[index].nodeCount) {
            return index;
        }
    }

    CHECK(false);
    return graphs.Size();
}

// 큰 장면이다: Inner = link(PrefabLinkActor) + needy(NeedyActor, needed → link) + SaveActor
// InnerSaved개, Outer = 본문 link(PrefabLinkActor) + SaveActor BodyNodes − 1개 + Inner 중첩 N1·N2
// (본문 link.strong → [N1] beta, link.weak → [N2] beta 행), B = Outer의 variant(집합이 [N2]
// link.strong → [N1] gamma, [N2] link.weak → [N1] needy Component, [N2] needy.needed → [N1] beta).
// beta·gamma는 안쪽 첫·둘째 SaveActor다.
struct LargeScene {
    explicit LargeScene(uint64 context) noexcept
        : scene(context), innerSaved(scene.allocator), bodySaved(scene.allocator) {
    }

    bool Build() noexcept {
        if (!scene.Ready()) {
            return false;
        }

        // Inner를 저작한다.
        const ObjectHandle innerLinkActor = scene.Author<PrefabLinkActor>();
        const ObjectHandle needy = scene.Author<NeedyActor>();
        auto component = scene.source->With<NeedyActor>(
            needy, [](NeedyActor& value) noexcept { return value.needy.Handle(); });
        if (!component) {
            return false;
        }

        auto pointed = scene.source->With<NeedyComponent>(
            component.Value(), [&](NeedyComponent& value) noexcept {
                return scene.source->Objects().SetReference(
                    scene.source->Access(), component.Value(), value.needed, innerLinkActor);
            });
        if (!pointed) {
            return false;
        }

        Array<ObjectHandle> innerRoots(scene.allocator);
        if (!innerRoots.TryPushBack(innerLinkActor) || !innerRoots.TryPushBack(needy)) {
            return false;
        }

        for (uint32 index = 0; index < InnerSaved; ++index) {
            const ObjectHandle saved = scene.Scored(InnerScoreBase + static_cast<int32>(index));
            if (!innerRoots.TryPushBack(saved) || !innerSaved.TryPushBack(scene.NodeOf(saved))) {
                return false;
            }
        }

        innerLink = scene.NodeOf(innerLinkActor);
        needyActor = scene.NodeOf(needy);
        beta = innerSaved[0];
        gamma = innerSaved[1];

        // Outer 본문을 저작한다.
        const ObjectHandle linkActor = scene.Author<PrefabLinkActor>();
        Array<ObjectHandle> bodyRoots(scene.allocator);
        if (!bodyRoots.TryPushBack(linkActor)) {
            return false;
        }

        for (uint32 index = 1; index < BodyNodes; ++index) {
            const ObjectHandle saved = scene.Scored(static_cast<int32>(index));
            if (!bodyRoots.TryPushBack(saved) || !bodySaved.TryPushBack(scene.NodeOf(saved))) {
                return false;
            }
        }

        link = scene.NodeOf(linkActor);
        auto outerInput = scene.PlainInput(bodyRoots.View(), OuterAsset);
        if (outerInput.Get() == nullptr) {
            return false;
        }

        // 행 referrer는 저장 본문의 노드 번호다(저장 노드 순서는 roots 순서와 다를 수 있다).
        uint32 referrer = 0;
        while (referrer < outerInput->nodeInfo.Size() &&
               !(outerInput->nodeInfo[referrer].node == link)) {
            ++referrer;
        }

        if (referrer == outerInput->nodeInfo.Size() ||
            !outerInput->nested.TryPushBack(scene.Nested(NestedFirst, InnerAsset)) ||
            !outerInput->nested.TryPushBack(scene.Nested(NestedSecond, InnerAsset)) ||
            !outerInput->crossReferences.TryPushBack(Row(scene.allocator, referrer, NestedFirst,
                                                         beta,
                                                         FieldOf<PrefabLinkActor>("strong"))) ||
            !outerInput->crossReferences.TryPushBack(Row(scene.allocator, referrer, NestedSecond,
                                                         beta, FieldOf<PrefabLinkActor>("weak")))) {
            return false;
        }

        InputBuilder builder(scene, OuterAsset);
        builder.Add(Move(outerInput));
        builder.Add(scene.PlainInput(innerRoots.View(), InnerAsset));
        PrefabResolveOutput out(scene.allocator);
        AssetDiagnostic failure;
        if (!Resolve(scene, builder, out, failure) || out.resolved.Size() != 2) {
            return false;
        }

        outer = out.root;
        inner = out.resolved[0];
        // 선언 subobject 노드(needy Component)의 NodeGuid는 안쪽 원형에서 읽는다.
        const PrefabArchetype& inner = *out.resolved[0];
        for (const PrefabNodeInfo& info : inner.NodeInfo()) {
            if (!(info.subobject == Guid{})) {
                needyComponent = info.node;
            }
        }

        if (needyComponent == Guid{} || inner.NodeCount() != InnerNodes) {
            return false;
        }

        // B = Outer의 variant(중첩 노드 사이 강한 참조 override).
        const Guid first[] = {NestedFirst};
        const Guid second[] = {NestedSecond};
        SetBuilder set(scene.allocator);
        const uint32 secondLink = set.ArchetypeAt(Span<const Guid>(second, 1), innerLink);
        const uint32 secondNeedy = set.ArchetypeAt(Span<const Guid>(second, 1), needyComponent);
        const uint32 firstGamma = set.ArchetypeAt(Span<const Guid>(first, 1), gamma);
        const uint32 firstBeta = set.ArchetypeAt(Span<const Guid>(first, 1), beta);
        const uint32 firstNeedy = set.ArchetypeAt(Span<const Guid>(first, 1), needyComponent);
        Reference(set, secondLink, FieldOf<PrefabLinkActor>("strong"), firstGamma);
        Reference(set, secondLink, FieldOf<PrefabLinkActor>("weak"), firstNeedy);
        Reference(set, secondNeedy, FieldOf<NeedyComponent>("needed"), firstBeta);
        set.Version(VersionOf<PrefabLinkActor>());
        set.Version(VersionOf<NeedyComponent>());
        set.Sort();
        auto variantInput = scene.Composite(AssetB, 2);
        if (variantInput.Get() == nullptr) {
            return false;
        }

        variantInput->base = OuterAsset;
        variantInput->overrides = Move(set.set);
        InputBuilder variantBuilder(scene, AssetB);
        variantBuilder.Add(Move(variantInput));
        variantBuilder.Cached(outer);
        PrefabResolveOutput variantOut(scene.allocator);
        if (!Resolve(scene, variantBuilder, variantOut, failure)) {
            return false;
        }

        variant = variantOut.root;
        return true;
    }

    // 원형 노드 번호다(없으면 시험 실패 — 노드 수를 돌려 뒤 접근이 범위 검사에 걸린다).
    uint32 Node(const PrefabArchetype& archetype, Guid instance, Guid node) noexcept {
        auto found = instance == Guid{} ? archetype.FindNode(node)
                                        : archetype.FindNode(Span<const Guid>(&instance, 1), node);
        CHECK(found);
        return found ? found.Value() : archetype.NodeCount();
    }

    // B 원형 노드 주소를 집합에 둔다(경로 그대로).
    uint32 Address(SetBuilder& builder, uint32 node) noexcept {
        const PrefabArchetype& archetype = *variant;
        return builder.ArchetypeAt(PathOf(archetype, node), archetype.NodeInfo()[node].node);
    }

    Result<PrefabSpawnResult> Spawn(Span<ObjectHandle> nodes, const PrefabOverrideSet* overrides,
                                    Array<PrefabOverrideIssue>* issues,
                                    Array<PrefabSpawnedNode>* added, Guid instance) noexcept {
        SpawnPrefabParams params;
        params.level = scene.target->PersistentLevel();
        params.overrides = overrides;
        params.issues = issues;
        params.instanceGuid = instance;
        return SpawnPrefabArchetype(*scene.prefabs, variant, params, nodes, added, nullptr);
    }

    // target World 객체 object의 참조 값(read가 읽는다)이다.
    template <class T, class Read>
    ObjectHandle Value(ObjectHandle object, Read read) noexcept {
        auto value = scene.target->With<T>(object, read);
        CHECK(value);
        return value ? value.Value() : ObjectHandle{};
    }

    ExpandScene scene;
    Array<Guid> innerSaved;
    Array<Guid> bodySaved;
    Guid innerLink;
    Guid needyActor;
    Guid needyComponent;
    Guid beta;
    Guid gamma;
    Guid link;
    SharedPtr<const PrefabArchetype> inner;
    SharedPtr<const PrefabArchetype> outer;
    SharedPtr<const PrefabArchetype> variant;
};

// spawn 진단 목록에 node(path 번호)의 지운 노드 참조 본문 진단이 있는지다.
bool HasRemovedReferenceIssue(Span<const PrefabOverrideIssue> issues, Guid node,
                              uint32 path) noexcept {
    for (const PrefabOverrideIssue& issue : issues) {
        if (issue.code == AssetDiagnosticCode::PrefabReferenceToRemovedNode &&
            issue.kind == PrefabOverrideEntryKind::Removed &&
            issue.entry == PrefabOverrideBodyEntry && issue.node == node && issue.path == path) {
            return true;
        }
    }

    return false;
}

} // namespace

// 3000 노드 prefab을 두 번 중첩한 prefab을 펼치면 본문·첫 중첩·둘째 중첩이 각각 그래프다(16.38.1절
// E2). 그래프 목록 계약이 서고, 바깥 본문 → 중첩 강한·weak 참조와 variant override의 중첩 → 중첩
// 강한·weak(선언 subobject 대상) 참조가 import다. spawn한 값·참조 대상·Entity가 노드마다 맞고, 노드
// 주소 표(NodeEntity· NodeKey·FindNode)는 그래프와 무관하게 원형 번호다.
TEST(PrefabExpand_SplitsOver4096IntoGraphs) {
    LargeScene large(900);
    REQUIRE(large.Build());
    const usize total = BodyNodes + 2 * InnerNodes;
    for (const PrefabArchetype* archetype : {large.outer.Get(), large.variant.Get()}) {
        REQUIRE(archetype->NodeCount() == total);
        CHECK(archetype->ResolveIssues().IsEmpty());
        REQUIRE(archetype->Graphs().Size() == LargeGraphs);
        CHECK(archetype->Graphs()[0].nodeCount == BodyNodes);
        CHECK(archetype->Graphs()[1].nodeCount == InnerNodes);
        CHECK(archetype->Graphs()[2].nodeCount == InnerNodes);
        CheckGraphList(large.scene.allocator, *archetype);
        // 본문 그래프는 link의 강한·weak 참조 import 둘을 갖는다.
        CHECK(archetype->Graphs()[0].imports.Size() == 2);
        CHECK(archetype->Graphs()[1].imports.IsEmpty());
    }

    const PrefabArchetype& root = *large.variant;
    // 둘째 중첩 그래프는 첫 중첩 gamma·beta를 import로 가리킨다(variant override 값).
    const uint32 firstBeta = large.Node(root, NestedFirst, large.beta);
    const uint32 firstGamma = large.Node(root, NestedFirst, large.gamma);
    const uint32 secondBeta = large.Node(root, NestedSecond, large.beta);
    const uint32 secondLink = large.Node(root, NestedSecond, large.innerLink);
    const uint32 secondNeedy = large.Node(root, NestedSecond, large.needyComponent);
    const uint32 bodyLink = large.Node(root, Guid{}, large.link);
    CHECK(GraphOf(root, bodyLink) == 0);
    CHECK(GraphOf(root, firstBeta) == 1);
    CHECK(GraphOf(root, secondLink) == 2);
    const uint32 firstNeedyComponent = large.Node(root, NestedFirst, large.needyComponent);
    const PrefabArchetypeGraph& last = root.Graphs()[2];
    REQUIRE(last.imports.Size() == 3);
    for (const uint32 import : {firstBeta, firstGamma, firstNeedyComponent}) {
        CHECK(last.imports[0] == import || last.imports[1] == import || last.imports[2] == import);
    }
    // Outer 둘째 중첩 그래프는 import가 없다(override 전).
    CHECK(large.outer->Graphs()[2].imports.IsEmpty());

    // 주소 표는 원형 번호다.
    for (uint32 node = 0; node < root.NodeCount(); ++node) {
        const Guid guid = root.NodeInfo()[node].node;
        auto found = root.FindNode(PathOf(root, node), guid);
        REQUIRE(found);
        CHECK(found.Value() == node);
        CHECK(root.NodeKey(node) == DerivePrefabAddressEntity(PathOf(root, node), guid));
    }

    for (uint32 index = 0; index < InnerSaved; ++index) {
        const uint32 node = large.Node(root, NestedSecond, large.innerSaved[index]);
        CHECK(root.NodeEntity(node) == DerivePrefabEntityId(NestedSecond, large.innerSaved[index]));
    }

    Array<ObjectHandle> nodes(large.scene.allocator);
    REQUIRE(nodes.TryResize(root.NodeCount()));
    auto made = large.Spawn(nodes.View(), nullptr, nullptr, nullptr, SpawnInstance);
    REQUIRE(made);
    CHECK(made.Value().actors.Size() == total - 2);
    for (uint32 node = 0; node < root.NodeCount(); ++node) {
        REQUIRE(!nodes[node].IsNull());
        if (root.NodeInfo()[node].subobject == Guid{}) {
            CHECK(large.scene.target->GetEntityId(nodes[node]) ==
                  DerivePrefabEntityId(SpawnInstance, root.NodeEntity(node)));
        }
    }

    for (uint32 index = 0; index < InnerSaved; ++index) {
        const int32 want = InnerScoreBase + static_cast<int32>(index);
        CHECK(large.scene.ScoreOf(nodes[large.Node(root, NestedFirst, large.innerSaved[index])]) ==
              want);
        CHECK(large.scene.ScoreOf(nodes[large.Node(root, NestedSecond, large.innerSaved[index])]) ==
              want);
    }

    for (uint32 index = 0; index < large.bodySaved.Size(); ++index) {
        CHECK(large.scene.ScoreOf(nodes[large.Node(root, Guid{}, large.bodySaved[index])]) ==
              static_cast<int32>(index + 1));
    }

    // 그래프 사이 참조가 같은 인스턴스의 새 객체를 가리킨다.
    const ObjectHandle linkObject = nodes[bodyLink];
    CHECK(large.Value<PrefabLinkActor>(linkObject, [](PrefabLinkActor& value) noexcept {
        return value.strong.Handle();
    }) == nodes[firstBeta]);
    CHECK(large.Value<PrefabLinkActor>(linkObject, [](PrefabLinkActor& value) noexcept {
        return value.weak.Handle();
    }) == nodes[secondBeta]);
    CHECK(large.Value<PrefabLinkActor>(nodes[secondLink], [](PrefabLinkActor& value) noexcept {
        return value.strong.Handle();
    }) == nodes[firstGamma]);
    CHECK(large.Value<PrefabLinkActor>(nodes[secondLink], [](PrefabLinkActor& value) noexcept {
        return value.weak.Handle();
    }) == nodes[firstNeedyComponent]);
    CHECK(large.Value<NeedyComponent>(nodes[secondNeedy], [](NeedyComponent& value) noexcept {
        return value.needed.Handle();
    }) == nodes[firstBeta]);
    // 첫 중첩 needy는 그래프 안 참조 그대로다.
    const uint32 firstNeedy = large.Node(root, NestedFirst, large.needyComponent);
    const uint32 firstLink = large.Node(root, NestedFirst, large.innerLink);
    CHECK(large.Value<NeedyComponent>(nodes[firstNeedy], [](NeedyComponent& value) noexcept {
        return value.needed.Handle();
    }) == nodes[firstLink]);
}

// 4096 이하 펼침은 그래프 하나(firstNode 0, nodeCount = NodeCount(), import 없음)이고 노드 순서가
// 펼친 순서(본문 → N1 → N2) 그대로다. 정확히 MaxPrefabNodes인 펼침도 그래프 하나이고, 한 노드를
// 더하면 둘(본문 + N1, N2)이다.
TEST(PrefabExpand_SingleGraphUnchanged) {
    ExpandScene scene(901);
    REQUIRE(scene.Ready());
    const ObjectHandle innerRoots[] = {scene.Scored(1), scene.Scored(2)};
    const ObjectHandle bodyRoots[] = {scene.Scored(OuterScore)};
    {
        auto outerInput = scene.PlainInput(bodyRoots, OuterAsset);
        REQUIRE(outerInput->nested.TryPushBack(scene.Nested(NestedFirst, InnerAsset)));
        REQUIRE(outerInput->nested.TryPushBack(scene.Nested(NestedSecond, InnerAsset)));
        InputBuilder builder(scene, OuterAsset);
        builder.Add(Move(outerInput));
        builder.Add(scene.PlainInput(innerRoots, InnerAsset));
        PrefabResolveOutput out(scene.allocator);
        AssetDiagnostic failure;
        REQUIRE(Resolve(scene, builder, out, failure));
        const PrefabArchetype& root = *out.root;
        REQUIRE(root.NodeCount() == 5);
        REQUIRE(root.Graphs().Size() == 1);
        CHECK(root.Graphs()[0].firstNode == 0);
        CHECK(root.Graphs()[0].nodeCount == 5);
        CHECK(root.Graphs()[0].imports.IsEmpty());
        CHECK(root.Graphs()[0].importTypes.IsEmpty());
        CHECK(PathOf(root, 0).IsEmpty());
        for (uint32 node = 1; node < 5; ++node) {
            const Span<const Guid> path = PathOf(root, node);
            REQUIRE(path.Size() == 1);
            CHECK(path[0] == (node < 3 ? NestedFirst : NestedSecond));
        }
    }

    // 경계: 안쪽 HalfNodes 노드를 두 번 중첩하면 정확히 MaxPrefabNodes(그래프 하나), 본문 한
    // 노드를 더하면 그래프 둘이다.
    Array<ObjectHandle> half(scene.allocator);
    for (uint32 index = 0; index < HalfNodes; ++index) {
        REQUIRE(half.TryPushBack(scene.Scored(static_cast<int32>(index))));
    }

    for (const bool withBody : {false, true}) {
        auto outerInput =
            withBody ? scene.PlainInput(bodyRoots, OuterAsset) : scene.Composite(OuterAsset, 5);
        REQUIRE(outerInput->nested.TryPushBack(scene.Nested(NestedFirst, InnerAsset)));
        REQUIRE(outerInput->nested.TryPushBack(scene.Nested(NestedSecond, InnerAsset)));
        InputBuilder builder(scene, OuterAsset);
        builder.Add(Move(outerInput));
        builder.Add(scene.PlainInput(half.View(), InnerAsset));
        PrefabResolveOutput out(scene.allocator);
        AssetDiagnostic failure;
        REQUIRE(Resolve(scene, builder, out, failure));
        const PrefabArchetype& root = *out.root;
        CheckGraphList(scene.allocator, root);
        if (withBody) {
            REQUIRE(root.NodeCount() == MaxPrefabNodes + 1);
            REQUIRE(root.Graphs().Size() == 2);
            CHECK(root.Graphs()[0].nodeCount == HalfNodes + 1);
            CHECK(root.Graphs()[1].nodeCount == HalfNodes);
        } else {
            REQUIRE(root.NodeCount() == MaxPrefabNodes);
            REQUIRE(root.Graphs().Size() == 1);
        }
    }
}

// 한 단위가 MaxPrefabNodes를 넘으면(4096 노드 층 Actor에 추가 Component) CapacityExceeded·
// PrefabNodeLimit다(진단 asset은 펼친 prefab).
TEST(PrefabExpand_UnitOverLimitFails) {
    ExpandScene scene(902);
    REQUIRE(scene.Ready());
    Array<ObjectHandle> full(scene.allocator);
    for (uint32 index = 0; index < MaxPrefabNodes; ++index) {
        REQUIRE(full.TryPushBack(scene.Scored(static_cast<int32>(index))));
    }

    SetBuilder set(scene.allocator);
    const uint32 parent = set.Archetype(scene.NodeOf(full[0]));
    REQUIRE(set.Add(PrefabAddedNodeKind::Object, parent, GeneratedType<SaveComponent>::Id(),
                    scene.Intern("Extra"), AddedComponent,
                    GeneratedType<SaveComponent>::Schema().version) != 0);
    auto outerInput = scene.Composite(OuterAsset, 5);
    PrefabPlacement placement = scene.Nested(NestedFirst, InnerAsset);
    placement.overrides = Move(set.set);
    REQUIRE(outerInput->nested.TryPushBack(Move(placement)));
    InputBuilder builder(scene, OuterAsset);
    builder.Add(Move(outerInput));
    builder.Add(scene.PlainInput(full.View(), InnerAsset));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    auto made = Resolve(scene, builder, out, failure);
    REQUIRE(!made);
    CHECK(made.Error() == ErrorCode::CapacityExceeded);
    CHECK(failure.code == AssetDiagnosticCode::PrefabNodeLimit);
    CHECK(failure.asset == OuterAsset);
    CHECK(out.root.Get() == nullptr);
}

// 여러 그래프 원형에 override를 준다(16.38.1절 E5): 뒤 그래프 노드 값이 적용되고, 앞 그래프 노드를
// 지우면 뒤 그래프에서 그것을 가리키던 값이 null이고 삭제 참조 진단이 referrer 원형 노드(NodeGuid·
// 경로 번호)로 난다. 뒤 그래프 Actor에 추가 Component가 붙는다. 앞 그래프 Actor를 지우면 그 선언
// subobject(Outer 자손 — 직접 표지가 아님)를 가리키던 뒤 그래프 weak 값도 null이고 같은 진단이
// 난다. Required 강한 참조 대상(앞 그래프) 삭제는 지금처럼 InvalidArgument이고 아무것도 남지
// 않는다.
TEST(PrefabSpawn_MultiGraphOverrides) {
    LargeScene large(903);
    REQUIRE(large.Build());
    const PrefabArchetype& root = *large.variant;
    ExpandScene& scene = large.scene;
    const uint32 secondSaved = large.Node(root, NestedSecond, large.innerSaved[InnerSaved - 1]);
    const uint32 firstGamma = large.Node(root, NestedFirst, large.gamma);
    const uint32 firstBeta = large.Node(root, NestedFirst, large.beta);
    const uint32 secondLink = large.Node(root, NestedSecond, large.innerLink);
    REQUIRE(GraphOf(root, secondSaved) == 2);
    REQUIRE(GraphOf(root, firstGamma) == 1);

    auto donor = scene.Record(scene.Scored(TopScore));
    REQUIRE(donor);
    SetBuilder set(scene.allocator);
    const uint32 saved = large.Address(set, secondSaved);
    const uint32 removed = large.Address(set, firstGamma);
    set.ValueFrom(donor.Value().View(), saved, FieldOf<SaveActor>("score"));
    REQUIRE(set.set.removed.TryPushBack(removed));
    REQUIRE(set.Add(PrefabAddedNodeKind::Object, saved, GeneratedType<SaveComponent>::Id(),
                    scene.Intern("Extra"), AddedComponent,
                    GeneratedType<SaveComponent>::Schema().version) != 0);
    set.Version(VersionOf<SaveActor>());
    set.Sort();

    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryResize(root.NodeCount()));
    Array<PrefabOverrideIssue> issues(scene.allocator);
    Array<PrefabSpawnedNode> added(scene.allocator);
    auto made = large.Spawn(nodes.View(), &set.set, &issues, &added, SpawnInstance);
    REQUIRE(made);
    CHECK(scene.ScoreOf(nodes[secondSaved]) == TopScore);
    CHECK(nodes[firstGamma].IsNull());
    CHECK(large
              .Value<PrefabLinkActor>(
                  nodes[secondLink],
                  [](PrefabLinkActor& value) noexcept { return value.strong.Handle(); })
              .IsNull());
    CHECK(HasRemovedReferenceIssue(issues.View(), large.innerLink, root.NodePaths()[secondLink]));
    REQUIRE(added.Size() == 1);
    REQUIRE(!added[0].handle.IsNull());
    CHECK(added[0].node == AddedComponent);
    auto owner = scene.target->Objects().GetOuter(scene.target->Access(), added[0].handle);
    CHECK(owner && owner.Value() == nodes[secondSaved]);

    // 앞 그래프 needy Actor 삭제: 그 Component를 가리키던 뒤 그래프 link.weak가 null이고 진단이
    // 난다.
    const uint32 firstNeedyActor = large.Node(root, NestedFirst, large.needyActor);
    SetBuilder ownerSet(scene.allocator);
    REQUIRE(ownerSet.set.removed.TryPushBack(large.Address(ownerSet, firstNeedyActor)));
    Array<ObjectHandle> ownerNodes(scene.allocator);
    REQUIRE(ownerNodes.TryResize(root.NodeCount()));
    Array<PrefabOverrideIssue> ownerIssues(scene.allocator);
    REQUIRE(
        large.Spawn(ownerNodes.View(), &ownerSet.set, &ownerIssues, nullptr, ThirdSpawnInstance));
    const uint32 firstNeedy = large.Node(root, NestedFirst, large.needyComponent);
    CHECK(ownerNodes[firstNeedyActor].IsNull());
    CHECK(ownerNodes[firstNeedy].IsNull());
    CHECK(large
              .Value<PrefabLinkActor>(
                  ownerNodes[secondLink],
                  [](PrefabLinkActor& value) noexcept { return value.weak.Handle(); })
              .IsNull());
    CHECK(!large
               .Value<PrefabLinkActor>(
                   ownerNodes[secondLink],
                   [](PrefabLinkActor& value) noexcept { return value.strong.Handle(); })
               .IsNull());
    CHECK(HasRemovedReferenceIssue(ownerIssues.View(), large.innerLink,
                                   root.NodePaths()[secondLink]));
    const usize spawnedActors = scene.SpawnedCount();

    // Required 강한 참조 대상(앞 그래프 beta — 뒤 그래프 needy.needed가 가리킨다) 삭제는 거부다.
    SetBuilder required(scene.allocator);
    REQUIRE(required.set.removed.TryPushBack(large.Address(required, firstBeta)));
    Array<ObjectHandle> rejectedNodes(scene.allocator);
    REQUIRE(rejectedNodes.TryResize(root.NodeCount()));
    auto rejected =
        large.Spawn(rejectedNodes.View(), &required.set, nullptr, nullptr, SecondSpawnInstance);
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.SpawnedCount() == spawnedActors);
}

// 뒤 그래프 Required 검사가 실패하면(override가 needy.needed를 null로) 앞 그래프 객체도 공개되지
// 않는다(한 트랜잭션 Rollback — 16.38.1절 E5).
TEST(PrefabSpawn_MultiGraphAtomic) {
    LargeScene large(904);
    REQUIRE(large.Build());
    const PrefabArchetype& root = *large.variant;
    ExpandScene& scene = large.scene;
    const uint32 secondNeedy = large.Node(root, NestedSecond, large.needyComponent);
    REQUIRE(GraphOf(root, secondNeedy) == 2);
    SetBuilder set(scene.allocator);
    const uint32 needy = large.Address(set, secondNeedy);
    Reference(set, needy, FieldOf<NeedyComponent>("needed"), 0);
    set.Version(VersionOf<NeedyComponent>());
    set.Sort();
    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryResize(root.NodeCount()));
    auto made = large.Spawn(nodes.View(), &set.set, nullptr, nullptr, SpawnInstance);
    REQUIRE(!made);
    CHECK(made.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.SpawnedCount() == 0);
    CHECK(scene.prefabs->LiveActors(AssetB) == 0);
    CHECK(scene.prefabs->UsageCount() == 0);

    // 같은 원형은 override 없이 그대로 spawn된다(실패가 아무것도 남기지 않았다).
    auto again = large.Spawn(nodes.View(), nullptr, nullptr, nullptr, SpawnInstance);
    REQUIRE(again);
    CHECK(scene.SpawnedCount() == root.NodeCount() - 2);
}

// 원형 record 참조 읽기(16.38.1절 E8): ReadPrefabArchetypeRecords의 record에서 참조 자리는 원형
// 번호 + 1이다. 본문 → 중첩 import(강한·weak), 뒤 그래프 → 앞 그래프 import(강한·weak — 선언
// subobject 대상), 뒤 그래프 안 지역 참조(firstNode ≠ 0) 모두이고 번호는 1..NodeCount다. 노드 타입·
// Outer는 ReadPrefabArchetypeNodes와 같다. 그래프 하나 원형(Inner)은 storage가 비고 record가 원형
// byte 그대로다.
TEST(PrefabArchetype_ReadRecordsUsesArchetypeNumbers) {
    LargeScene large(905);
    REQUIRE(large.Build());
    const PrefabArchetype& root = *large.variant;
    ExpandScene& scene = large.scene;
    Array<GraphNodeTableEntry> plain(scene.allocator);
    REQUIRE(ReadPrefabArchetypeNodes(scene.allocator, root, plain));
    Array<GraphNodeTableEntry> table(scene.allocator);
    Array<uint8> storage(scene.allocator);
    REQUIRE(ReadPrefabArchetypeRecords(scene.allocator, scene.types, root, table, storage));
    REQUIRE(table.Size() == root.NodeCount());
    CHECK(!storage.IsEmpty());
    for (uint32 node = 0; node < root.NodeCount(); ++node) {
        CHECK(table[node].type == plain[node].type);
        CHECK(table[node].outer == plain[node].outer);
        CHECK(table[node].record.Size() == plain[node].record.Size());
        const Array<uint32> numbers =
            PartialGraphNumbers(scene.allocator, scene.types, table[node].record);
        for (const uint32 number : numbers) {
            CHECK(number >= 1 && number <= root.NodeCount());
        }
    }

    const uint32 bodyLink = large.Node(root, Guid{}, large.link);
    const uint32 firstBeta = large.Node(root, NestedFirst, large.beta);
    const uint32 firstGamma = large.Node(root, NestedFirst, large.gamma);
    const uint32 firstLink = large.Node(root, NestedFirst, large.innerLink);
    const uint32 firstNeedy = large.Node(root, NestedFirst, large.needyComponent);
    const uint32 secondBeta = large.Node(root, NestedSecond, large.beta);
    const uint32 secondLink = large.Node(root, NestedSecond, large.innerLink);
    const uint32 secondNeedy = large.Node(root, NestedSecond, large.needyComponent);
    REQUIRE(GraphOf(root, firstLink) == 1);
    REQUIRE(GraphOf(root, secondLink) == 2);
    const Array<uint32> body =
        PartialGraphNumbers(scene.allocator, scene.types, table[bodyLink].record);
    CHECK(HasNumber(body, firstBeta + 1));
    CHECK(HasNumber(body, secondBeta + 1));
    const Array<uint32> second =
        PartialGraphNumbers(scene.allocator, scene.types, table[secondLink].record);
    CHECK(HasNumber(second, firstGamma + 1));
    CHECK(HasNumber(second, firstNeedy + 1));
    CHECK(HasNumber(PartialGraphNumbers(scene.allocator, scene.types, table[secondNeedy].record),
                    firstBeta + 1));
    // 뒤 그래프 안 지역 참조: 첫 중첩 needy.needed → 첫 중첩 link(그래프 1 — firstNode ≠ 0).
    CHECK(HasNumber(PartialGraphNumbers(scene.allocator, scene.types, table[firstNeedy].record),
                    firstLink + 1));

    // 그래프 하나: 사본 없이 원형 byte.
    const PrefabArchetype& inner = *large.inner;
    REQUIRE(inner.Graphs().Size() == 1);
    Array<GraphNodeTableEntry> innerPlain(scene.allocator);
    REQUIRE(ReadPrefabArchetypeNodes(scene.allocator, inner, innerPlain));
    REQUIRE(ReadPrefabArchetypeRecords(scene.allocator, scene.types, inner, table, storage));
    CHECK(storage.IsEmpty());
    REQUIRE(table.Size() == innerPlain.Size());
    for (usize node = 0; node < table.Size(); ++node) {
        CHECK(table[node].record.Data() == innerPlain[node].record.Data());
    }
}

// 여러 그래프 원형 위 variant의 삭제(16.38.1절 E2·E5): B 위의 variant가 [N1] gamma를 지우면 펼친
// 원형이 여전히 여러 그래프이고, B의 [N2] link.strong → [N1] gamma 값이 비며 해석 진단
// PrefabReferenceToRemovedNode가 [N2] link 노드(NodeGuid·경로 [N2])로 난다. spawn한 [N2]
// link.strong은 null이고 link.weak는 [N1] needy Component 그대로다.
TEST(PrefabExpand_MultiGraphRemovedReferenceIssue) {
    LargeScene large(906);
    REQUIRE(large.Build());
    ExpandScene& scene = large.scene;
    const PrefabArchetype& base = *large.variant;
    SetBuilder set(scene.allocator);
    REQUIRE(set.set.removed.TryPushBack(
        large.Address(set, large.Node(base, NestedFirst, large.gamma))));
    set.Sort();
    auto input = scene.Composite(AssetC, 3);
    REQUIRE(input.Get() != nullptr);
    input->base = AssetB;
    input->overrides = Move(set.set);
    InputBuilder builder(scene, AssetC);
    builder.Add(Move(input));
    builder.Cached(large.variant);
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const PrefabArchetype& root = *out.root;
    REQUIRE(root.NodeCount() == base.NodeCount() - 1);
    CHECK(root.Graphs().Size() == LargeGraphs);
    CheckGraphList(scene.allocator, root);
    const uint32 secondLink = large.Node(root, NestedSecond, large.innerLink);
    REQUIRE(GraphOf(root, secondLink) == 2);
    bool reported = false;
    for (const PrefabArchetypeIssue& issue : root.ResolveIssues()) {
        reported =
            reported || (issue.issue.code == AssetDiagnosticCode::PrefabReferenceToRemovedNode &&
                         issue.issue.node == large.innerLink &&
                         issue.layer.path == root.NodePaths()[secondLink]);
    }

    CHECK(reported);
    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryResize(root.NodeCount()));
    SpawnPrefabParams params;
    params.level = scene.target->PersistentLevel();
    params.instanceGuid = SpawnInstance;
    REQUIRE(SpawnPrefabArchetype(*scene.prefabs, out.root, params, nodes.View(), nullptr, nullptr));
    const uint32 firstNeedy = large.Node(root, NestedFirst, large.needyComponent);
    CHECK(large
              .Value<PrefabLinkActor>(
                  nodes[secondLink],
                  [](PrefabLinkActor& value) noexcept { return value.strong.Handle(); })
              .IsNull());
    CHECK(large.Value<PrefabLinkActor>(nodes[secondLink], [](PrefabLinkActor& value) noexcept {
        return value.weak.Handle();
    }) == nodes[firstNeedy]);
}

// 루트 하나만 만들면 그 그래프만 연다(Docs/Design/GameNetworking 6.59절). 값은 전부 만든 것과 같고,
// 그래프를 넘는 참조는 비고, 고르지 않은 그래프의 Required는 보지 않는다.
TEST(PrefabSpawn_PartialOpensOneGraph) {
    LargeScene large(907);
    REQUIRE(large.Build());
    const PrefabArchetype& root = *large.variant;
    ExpandScene& scene = large.scene;
    World& world = *scene.target;
    CHECK(root.NodeRoot(root.NodeCount() - 1) == root.Roots().Size() - 1);
    // 객체 노드를 모두 뺀 그래프는 열지 않는다.
    Array<uint8> skip(scene.allocator);
    REQUIRE(skip.TryResize(root.NodeCount()));
    for (uint32 keep = 0; keep <= LargeGraphs; ++keep) {
        for (uint32 node = 0; node < root.NodeCount(); ++node) {
            const bool declared = root.NodeType(node).type == TypeId{};
            skip[node] =
                !declared && (keep == LargeGraphs || node != root.Graphs()[keep].firstNode) ? 1 : 0;
        }

        ObjectAccessScope scope(world.Access());
        PrefabGraphStage stage(scene.allocator);
        WorldBodyLoadOptions load;
        load.limits = MakePrefabGraphLimits();
        load.configuration = scene.configuration;
        REQUIRE(stage.Begin(world.Objects(), scene.types, world.Access(), root, load, skip.View()));
        CHECK(stage.GraphCount() == (keep == LargeGraphs ? 0u : 1u));
    }

    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryResize(root.NodeCount()));
    const uint32 picked[] = {
        large.Node(root, Guid{}, large.link),
        large.Node(root, NestedFirst, large.beta),
        large.Node(root, NestedSecond, large.innerLink),
        large.Node(root, NestedSecond, large.innerSaved[InnerSaved - 1]),
    };
    for (const uint32 node : picked) {
        const uint32 chosen = root.NodeRoot(node);
        PrefabPartialSpawn partial;
        partial.roots = Span<const uint32>(&chosen, 1);
        SpawnPrefabParams params;
        params.level = world.PersistentLevel();
        params.instanceGuid = SpawnInstance;
        params.partial = &partial;
        auto spawned = SpawnPrefabArchetype(*scene.prefabs, large.variant, params, nodes.View());
        REQUIRE(spawned && spawned.Value().actors.Size() == 1);
        for (uint32 other = 0; other < root.NodeCount(); ++other) {
            CHECK(nodes[other].IsNull() == (other != node));
        }

        CHECK(world.GetEntityId(nodes[node]) ==
              DerivePrefabEntityId(SpawnInstance, root.NodeEntity(node)));
    }

    CHECK(scene.SpawnedCount() == 4);
    CHECK(scene.ScoreOf(world.FindActorByEntityId(
              DerivePrefabEntityId(SpawnInstance, root.NodeEntity(picked[3])))) ==
          InnerScoreBase + static_cast<int32>(InnerSaved) - 1);
    // 본문의 link는 두 중첩을 가리켰다. 첫 중첩의 beta는 이제 있지만 이어 주는 것은 뒤 단계다.
    const ObjectHandle link =
        world.FindActorByEntityId(DerivePrefabEntityId(SpawnInstance, root.NodeEntity(picked[0])));
    CHECK(large
              .Value<PrefabLinkActor>(
                  link, [](PrefabLinkActor& value) noexcept { return value.strong.Handle(); })
              .IsNull());
    CHECK(large
              .Value<PrefabLinkActor>(
                  link, [](PrefabLinkActor& value) noexcept { return value.weak.Handle(); })
              .IsNull());
}

// 가리키는 것과 대상이 다른 그래프에 있어도 뒤에 온 것과 이어진다. 그래프마다 대상의 이름을 따로
// 찾는다. 다른 그래프의 Required는 이을 수 없어 빈 채로 만든다.
TEST(PrefabSpawn_PartialLinksAcrossGraphs) {
    LargeScene large(908);
    REQUIRE(large.Build());
    const PrefabArchetype& root = *large.variant;
    ExpandScene& scene = large.scene;
    World& world = *scene.target;
    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryResize(root.NodeCount()));
    const auto start = [&](Guid instance, Guid node) noexcept {
        const uint32 number = large.Node(root, instance, node);
        const uint32 chosen = root.NodeRoot(number);
        PrefabPartialSpawn partial;
        partial.roots = Span<const uint32>(&chosen, 1);
        SpawnPrefabParams params;
        params.level = world.PersistentLevel();
        params.instanceGuid = SpawnInstance;
        params.partial = &partial;
        auto spawned = SpawnPrefabArchetype(*scene.prefabs, large.variant, params, nodes.View());
        CHECK((spawned && spawned.Value().actors.Size() == 1));
        const ObjectHandle made = nodes[number];
        CHECK((spawned && world.FinishSpawning(spawned.Value().actors[0])));
        return made;
    };
    const auto weakOf = [&](ObjectHandle link) noexcept {
        return large.Value<PrefabLinkActor>(
            link, [](PrefabLinkActor& value) noexcept { return value.weak.Handle(); });
    };
    // 본문의 link는 둘째 중첩의 beta를, 둘째 중첩의 link는 첫 중첩의 needy component를 가리킨다.
    const ObjectHandle body = start(Guid{}, large.link);
    const ObjectHandle second = start(NestedSecond, large.innerLink);
    CHECK((world.EntityLinkCount() == 2 && weakOf(body).IsNull() && weakOf(second).IsNull()));
    const ObjectHandle beta = start(NestedSecond, large.beta);
    CHECK((weakOf(body) == beta && weakOf(second).IsNull()));
    const ObjectHandle needy = start(NestedFirst, large.needyActor);
    auto part = world.With<NeedyActor>(
        needy, [](NeedyActor& value) noexcept { return value.needy.Handle(); });
    REQUIRE((part && !part.Value().IsNull()));
    CHECK((weakOf(body) == beta && weakOf(second) == part.Value()));
    // 둘째 중첩의 needy가 가리켜야 할 것은 첫 중첩에 있다.
    const ObjectHandle other = start(NestedSecond, large.needyActor);
    CHECK((!other.IsNull() && world.EntityLinkCount() == 2));
}

} // namespace prefab_partial_graph_tests_file
