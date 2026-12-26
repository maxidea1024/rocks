#include "../Private/Functions/MaterialCallGuard.h"
#include "../Private/GraphTools/MaterialPasteFragment.h"
#include "MaterialNodeAssetsTestBench.h"

#include <Base/Compiler.h>
#include <Core/Delegate.h>
#include <NodeGraphTools/GraphText.h>
#include <TestSupport/Test.h>

// 도는 함수 호출 막기의 시험이다(Docs/Design/MaterialEditor 15.2절 MED111): 자기·거쳐 부르기·
// 인스턴스, 다른 창이 적용하지 않은 판, 새 노드·고른 에셋·Details의 거절, 붙이기에서 빼기, 적용
// 전의 확인.
#if ROCKS_WITH_EDITOR_DATA

namespace material_call_guard_tests_file {

using namespace material_node_assets_test;
using editor::MaterialCallGuard;

namespace {

constexpr StringView CallType = "Material.FunctionCall";
constexpr Guid InnerCall{0x4347, 1};
constexpr Guid SecondInnerCall{0x4347, 2};
constexpr Guid FreeNode{0x4347, 3};

// MF_Second를 고치는 창의 확인이다.
struct GuardBench {
    GuardBench() noexcept
        : guard(nodes.env.allocator,
                MaterialNodeAssets::Sources{.packages = *nodes.set,
                                            .index = nodes.project.index,
                                            .catalog = nodes.catalog.Catalog(),
                                            .applied = &nodes.applied,
                                            .edited = FixedId(SecondFunctionId)},
                nodes.catalog.Registry()) {
    }

    // function이 target을 부르게 한다. 저장하지 않는다.
    bool AddCall(uint64 function, uint64 target, Guid id) noexcept {
        const Array<uint8> call = nodes.CallRecord(target);
        return WithBorrow<MaterialFunction>(
                   nodes.set->Registry(), RepresentativeOf(*nodes.set, function),
                   [&](MaterialFunction& value) noexcept {
                       GraphNode node(nodes.set->Registry().ObjectAllocator());
                       node.id = id;
                       node.type = nodes.Intern(CallType);
                       node.typeSchemaVersion = 1;
                       return node.properties.bytes.TryAppend(call.View()) &&
                              value.graph.graphs[0].nodes.TryPushBack(Move(node));
                   }) &&
               nodes.set->MarkDirty(FixedId(function));
    }

    bool CallsBack(uint64 candidate) noexcept {
        const auto back = guard.CallsBack(FixedId(candidate));
        CHECK(back);
        return back && back.Value();
    }

    // 조각에 type 노드를 더한다.
    bool AddTo(GraphFragment& fragment, Guid id, StringView type,
               const Array<uint8>& properties) noexcept {
        GraphFragmentNode entry(nodes.env.allocator);
        entry.node.id = id;
        entry.node.type = nodes.Intern(type);
        entry.node.typeSchemaVersion = 1;
        entry.layout.node = id;
        return entry.node.properties.bytes.TryAppend(properties.View()) &&
               fragment.nodes.TryPushBack(Move(entry));
    }

    NodeAssetsBench nodes;
    MaterialCallGuard guard;
};

} // namespace

// 고치는 함수와 그 인스턴스, 거쳐서 그 함수를 부르는 함수가 닿는다.
TEST(MaterialCallGuard_FollowsCalls) {
    GuardBench bench;
    REQUIRE(bench.nodes.ok);
    CHECK(bench.CallsBack(SecondFunctionId) && bench.CallsBack(FunctionInstanceId));
    CHECK(!bench.CallsBack(FirstFunctionId) && !bench.CallsBack(TwinFunctionId));
    const auto none = bench.guard.CallsBack(AssetId{});
    CHECK(none && !none.Value());
    // 읽지 못하는 함수는 더 따라가지 않는다.
    CHECK(!bench.CallsBack(BrokenFunctionId) && !bench.CallsBack(LooseInstanceId));

    // Twin → First → MFI_Second(부모가 Second)다. 저장하지 않은 그래프도 본다.
    REQUIRE(bench.AddCall(FirstFunctionId, FunctionInstanceId, InnerCall));
    CHECK(bench.CallsBack(FirstFunctionId));
    REQUIRE(bench.AddCall(TwinFunctionId, FirstFunctionId, InnerCall));
    CHECK(bench.CallsBack(TwinFunctionId));
}

// 고치는 함수에 닿지 않는 도는 호출이 있어도 끝난다.
TEST(MaterialCallGuard_EndsOnOtherCycles) {
    GuardBench bench;
    REQUIRE(bench.nodes.ok);
    REQUIRE(bench.AddCall(FirstFunctionId, TwinFunctionId, InnerCall));
    REQUIRE(bench.AddCall(TwinFunctionId, FirstFunctionId, InnerCall));
    CHECK(!bench.CallsBack(FirstFunctionId) && !bench.CallsBack(TwinFunctionId));
}

// 다른 창이 적용하지 않은 판을 본다. 적용한 판에 호출이 없어도 막는다.
TEST(MaterialCallGuard_ReadsUnappliedEdits) {
    GuardBench bench;
    REQUIRE(bench.nodes.ok);
    const ObjectHandle applied = bench.nodes.applied.Hold(
        *bench.nodes.set, FixedId(FirstFunctionId), GeneratedType<MaterialFunction>::Id());
    REQUIRE(bench.nodes.FillFunction(applied, {{FirstA, "A"}, {}}, {{FirstResult, "Result"}, {}}));
    REQUIRE(bench.AddCall(FirstFunctionId, SecondFunctionId, InnerCall));
    CHECK(bench.CallsBack(FirstFunctionId));
}

// 새 노드·고른 에셋·Details가 모두 막히고, 까닭은 한 번 읽힌다.
TEST(MaterialCallGuard_RefusesInNodes) {
    GuardBench bench;
    REQUIRE(bench.nodes.ok);
    NodeAssetsBench& nodes = bench.nodes;
    nodes.assets->SetCallGuard(&bench.guard);
    Array<uint8> properties = nodes.Record(CallType);
    CHECK(!nodes.FillNew(CallType, FixedId(SecondFunctionId), properties));
    CHECK(bench.guard.TakeRefusal() && !bench.guard.TakeRefusal());
    // 놓을 수 있는지 볼 때도 막히지만, 거절로 적지 않는다(나중 편집이 까닭을 잘못 알린다).
    properties = nodes.Record(CallType);
    NodeTypeDescriptor call;
    call.type = nodes.Intern(CallType);
    CHECK(
        nodes.assets
            ->FillNew({.type = call, .hostItem = FixedId(SecondFunctionId).value, .checking = true},
                      properties)
            .Error() == ErrorCode::DependencyFailed);
    CHECK(!bench.guard.TakeRefusal());
    properties = nodes.Record(CallType);
    CHECK(nodes.FillNew(CallType, FixedId(FirstFunctionId), properties));
    CHECK(nodes.PinCount(properties.View(), true) == 2 && !bench.guard.TakeRefusal());

    // 고른 것이 여럿이면 막힌 것을 건너뛰고 다음 것을 넣는다. 알리지 않는다.
    const Array<uint8> filled =
        nodes.Filled(CallType, {FixedId(SecondFunctionId), FixedId(FirstFunctionId)});
    CHECK(nodes.Look(CallType, "materialFunction", filled.View()).asset ==
          FixedId(FirstFunctionId));
    const Array<uint8> empty = nodes.Filled(CallType, {FixedId(SecondFunctionId), AssetId{}});
    CHECK(nodes.Look(CallType, "materialFunction", empty.View()).asset.IsNull());
    CHECK(!bench.guard.TakeRefusal());

    // Details에서 바꾸면 노드가 그대로다.
    const Guid changed[] = {CallNode};
    const usize edges = nodes.EdgeCount();
    CHECK(nodes.Change(changed, "materialFunction", FixedId(FunctionInstanceId)).Error() ==
          ErrorCode::DependencyFailed);
    CHECK(bench.guard.TakeRefusal() && nodes.EdgeCount() == edges);
    CHECK(nodes.Change(changed, "materialFunction", FixedId(TwinFunctionId)));
    CHECK(!bench.guard.TakeRefusal());

    // 떼면 막지 않는다.
    nodes.assets->SetCallGuard(nullptr);
    properties = nodes.Record(CallType);
    CHECK(nodes.FillNew(CallType, FixedId(SecondFunctionId), properties));
}

// 붙일 조각에서 도는 호출과 그 연결만 빠진다.
TEST(MaterialCallGuard_RemovesFromPaste) {
    GuardBench bench;
    REQUIRE(bench.nodes.ok);
    NodeAssetsBench& nodes = bench.nodes;
    const Name result = nodes.Intern("Result");
    GraphFragment fragment(nodes.env.allocator);
    REQUIRE(bench.AddTo(fragment, InnerCall, CallType, nodes.CallRecord(SecondFunctionId)));
    REQUIRE(bench.AddTo(fragment, SecondInnerCall, CallType, nodes.CallRecord(FirstFunctionId)));
    REQUIRE(
        bench.AddTo(fragment, FreeNode, "Material.Constant", nodes.Record("Material.Constant")));
    REQUIRE(fragment.edges.TryPushBack(
        NodeAssetsBench::Edge(FreeNode, result, InnerCall, nodes.Pin(SecondA))));
    REQUIRE(fragment.edges.TryPushBack(
        NodeAssetsBench::Edge(FreeNode, result, SecondInnerCall, nodes.Pin(FirstA))));
    REQUIRE(fragment.externalEdges.TryPushBack(
        NodeAssetsBench::Edge(InnerCall, nodes.Pin(SecondResult), SumNode, nodes.Intern("A"))));

    const auto removed = bench.guard.RemoveCycles(fragment);
    REQUIRE(removed && removed.Value() == 1);
    CHECK(bench.guard.TakeRefusal());
    REQUIRE(fragment.nodes.Size() == 2);
    CHECK(fragment.nodes[0].node.id == SecondInnerCall && fragment.nodes[1].node.id == FreeNode);
    REQUIRE(fragment.edges.Size() == 1);
    CHECK(fragment.edges[0].toNode == SecondInnerCall && fragment.externalEdges.IsEmpty());

    const auto again = bench.guard.RemoveCycles(fragment);
    CHECK(again && again.Value() == 0 && !bench.guard.TakeRefusal());
}

// 머티리얼에서 복사한 것을 함수에 붙이고 그 반대도 된다. 그 그래프에 없는 종류만 연결과 함께
// 빠진다.
TEST(MaterialPasteFragment_MovesBetweenMaterialAndFunction) {
    GuardBench bench;
    REQUIRE(bench.nodes.ok);
    NodeAssetsBench& nodes = bench.nodes;
    const NodeTypeRegistry& registry = nodes.catalog.Registry();
    const Name materialDomain = nodes.Intern("Material");
    const Name functionDomain = nodes.Intern("MaterialFunction");
    GraphFragment fragment(nodes.env.allocator);
    fragment.domain = functionDomain;
    REQUIRE(bench.AddTo(fragment, InnerCall, "Material.FunctionInput",
                        nodes.Record("Material.FunctionInput")));
    REQUIRE(bench.AddTo(fragment, SecondInnerCall, "Material.Add", nodes.Record("Material.Add")));
    REQUIRE(
        bench.AddTo(fragment, FreeNode, "Material.Constant", nodes.Record("Material.Constant")));
    const Name result = nodes.Intern("Result");
    REQUIRE(fragment.edges.TryPushBack(
        NodeAssetsBench::Edge(InnerCall, result, SecondInnerCall, nodes.Intern("A"))));
    REQUIRE(fragment.edges.TryPushBack(
        NodeAssetsBench::Edge(FreeNode, result, SecondInnerCall, nodes.Intern("B"))));

    auto left = editor::MoveFragmentToDomain(registry, functionDomain, fragment);
    CHECK(left && left.Value() == 0 && fragment.nodes.Size() == 3);
    left = editor::MoveFragmentToDomain(registry, materialDomain, fragment);
    REQUIRE(left && left.Value() == 1);
    CHECK(fragment.domain == materialDomain && fragment.nodes.Size() == 2);
    REQUIRE(fragment.edges.Size() == 1);
    CHECK(fragment.edges[0].fromNode == FreeNode);
    left = editor::MoveFragmentToDomain(registry, functionDomain, fragment);
    CHECK(left && left.Value() == 0 && fragment.domain == functionDomain);

    // 머티리얼 그래프가 아닌 조각과 모르는 종류는 붙이기가 다룬다.
    const Name other = nodes.Intern("SoundGraph");
    fragment.domain = other;
    left = editor::MoveFragmentToDomain(registry, materialDomain, fragment);
    CHECK(left && left.Value() == 0 && fragment.domain == other);
    fragment.domain = functionDomain;
    fragment.nodes[0].node.type = nodes.Intern("Material.NoSuchNode");
    left = editor::MoveFragmentToDomain(registry, materialDomain, fragment);
    CHECK(left && left.Value() == 0 && fragment.nodes.Size() == 2);
    CHECK(editor::RemoveFragmentNode(fragment, 2).Error() == ErrorCode::InvalidArgument);
}

// 적용하기 전에 그래프에서 도는 호출을 찾는다. 부르는 쪽이 나중에 바뀌어도 찾는다.
TEST(MaterialCallGuard_FindsCycleBeforeApply) {
    GuardBench bench;
    REQUIRE(bench.nodes.ok);
    const auto clear = bench.guard.FindCycle(bench.nodes.mutator->View());
    CHECK(clear && clear.Value().IsNull());
    // 시험 문서는 MF_First를 부른다.
    REQUIRE(bench.AddCall(FirstFunctionId, SecondFunctionId, InnerCall));
    const auto found = bench.guard.FindCycle(bench.nodes.mutator->View());
    CHECK(found && found.Value() == FixedId(FirstFunctionId));
}

} // namespace material_call_guard_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
