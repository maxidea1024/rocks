#include "../Private/MaterialCallPins.h"
#include "MaterialGraphToolsTestBench.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// 부르는 함수에 맞춰 호출 노드의 핀을 고치는 시험이다(Docs/Design/MaterialEditor 15.1절 MED110).
#if ROCKS_WITH_EDITOR_DATA

namespace material_call_pins_tests_file {

using namespace material_graph_tools_test;
using editor::MaterialCallPins;

namespace {

constexpr StringView CallType = "Material.FunctionCall";
constexpr StringView StackType = "Material.LayerStack";
constexpr Guid NewInput{0x4e46, 1};

// 할당을 한 번 실패시킨다.
class FailingOnceAllocator final : public Allocator {
public:
    explicit FailingOnceAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag) noexcept override {
        if (failsNext) {
            failsNext = false;
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        return inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    bool failsNext = false;

private:
    Allocator& inner_;
};

struct CallPinsBench {
    CallPinsBench() noexcept
        : failing(tools.nodes.env.allocator), pins(failing, {.packages = *tools.nodes.set,
                                                             .assets = *tools.nodes.assets,
                                                             .applied = &tools.nodes.applied}) {
    }

    // Constant가 두 입력에 이어진, function을 부르는 노드를 더하고 연다.
    bool OpenCall(uint64 function, Guid first, Guid second) noexcept {
        NodeAssetsBench& nodes = tools.nodes;
        const Array<uint8> record = nodes.CallRecord(function);
        Array<GraphEdge>& edges = tools.document.graphs[0].edges;
        return tools.ok && tools.Add(0, ConstantNode, "Material.Constant") &&
               tools.Add(0, CallNode, nodes.Intern(CallType), record.View()) &&
               edges.TryPushBack(NodeAssetsBench::Edge(ConstantNode, nodes.Intern("Result"),
                                                       CallNode, nodes.Pin(first))) &&
               edges.TryPushBack(NodeAssetsBench::Edge(ConstantNode, nodes.Intern("Result"),
                                                       CallNode, nodes.Pin(second))) &&
               tools.Open();
    }

    // Constant가 stackInputs(저장된 입력) 모두에 이어진 Layer Stack을 더하고 연다.
    bool OpenStack(Span<const uint64> layers, Span<const uint64> blends,
                   Span<const StringView> stackInputs) noexcept {
        NodeAssetsBench& nodes = tools.nodes;
        const Array<uint8> record = nodes.StackRecord(layers, blends, stackInputs);
        if (!tools.ok || !tools.Add(0, ConstantNode, "Material.Constant") ||
            !tools.Add(0, CallNode, nodes.Intern(StackType), record.View())) {
            return false;
        }

        for (const StringView name : stackInputs) {
            String pin(nodes.env.allocator);
            if (!pin.TryAssign(name) || !pin.TryAppend(" (Vector3)") ||
                !tools.Wire(0, ConstantNode, "Result", CallNode, pin.View())) {
                return false;
            }
        }

        return tools.Open();
    }

    bool HasStackInputs(Span<const StringView> names) noexcept {
        return tools.nodes.HasStackInputs(tools.Stored(CallNode), names);
    }

    // 함수의 입력을 kept와 NewInput으로 바꾼다. 저장하지 않은 편집이다.
    bool ChangeFunction(uint64 function, Guid kept, StringView name, Guid output) noexcept {
        NodeAssetsBench& nodes = tools.nodes;
        return WithBorrow<MaterialFunction>(nodes.set->Registry(),
                                            RepresentativeOf(*nodes.set, function),
                                            [](MaterialFunction& value) noexcept {
                                                value.graph.graphs.Clear();
                                                return true;
                                            }) &&
               nodes.FillFunction(function, {{kept, name}, {NewInput, "New"}},
                                  {{output, "Result"}, {}}) &&
               nodes.set->MarkDirty(FixedId(function)).IsOk();
    }

    // 고친 노드의 수다(실패는 IndexNone).
    usize Update() noexcept {
        const Result<usize> fixed = pins.Update(*tools.model, revision);
        if (fixed && fixed.Value() != 0) {
            ++revision;
        }

        return fixed ? fixed.Value() : IndexNone;
    }

    bool Reaches(Guid pin) noexcept {
        for (const GraphEdge& edge : tools.document.graphs[0].edges) {
            if (edge.toNode == CallNode && edge.toPin == tools.nodes.Pin(pin)) {
                return true;
            }
        }

        return false;
    }

    // 호출 노드의 사본이 지금 함수로 새로 만든 호출과 같은지다.
    bool IsCurrent(uint64 function) noexcept {
        return SameRecord(tools.nodes.CallRecord(function), tools.Stored(CallNode));
    }

    static bool SameRecord(const Array<uint8>& left, Span<const uint8> right) noexcept {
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

    GraphToolsBench tools;
    FailingOnceAllocator failing;
    MaterialCallPins pins;
    uint64 revision = 1;
};

} // namespace

// 맞는 호출은 그대로 둔다. 연 것만으로는 편집이 생기지 않는다.
TEST(MaterialCallPins_LeavesCurrentCalls) {
    CallPinsBench bench;
    REQUIRE(bench.OpenCall(FirstFunctionId, FirstA, FirstB));
    CHECK(bench.pins.HasWork(bench.revision));
    CHECK(bench.Update() == 0 && !bench.tools.model->CanUndo());
    CHECK(!bench.pins.HasWork(bench.revision));

    // 문서만 바뀌면 부르는 함수를 다시 모을 뿐이다.
    ++bench.revision;
    CHECK(bench.pins.HasWork(bench.revision));
    CHECK(bench.Update() == 0 && !bench.pins.HasWork(bench.revision));

    // 핀이 그대로인 함수 편집도 아무것도 고치지 않는다.
    REQUIRE(bench.tools.nodes.set->MarkDirty(FixedId(FirstFunctionId)));
    CHECK(bench.pins.HasWork(bench.revision));
    CHECK(bench.Update() == 0 && !bench.tools.model->CanUndo());
    CHECK(!bench.pins.HasWork(bench.revision));
}

// 함수가 바뀌면 사본을 다시 쓴다. id가 같은 핀의 연결은 남고, 없어진 입력의 연결은 남은 핀에
// 붙는다. undo 하나이고, 되돌린 것을 다시 고치지 않는다.
TEST(MaterialCallPins_FollowsTheFunction) {
    CallPinsBench bench;
    REQUIRE(bench.OpenCall(FirstFunctionId, FirstA, FirstB));
    REQUIRE(bench.Update() == 0);
    REQUIRE(bench.ChangeFunction(FirstFunctionId, FirstA, "Renamed", FirstResult));
    CHECK(!bench.IsCurrent(FirstFunctionId));
    REQUIRE(bench.pins.HasWork(bench.revision));
    CHECK(bench.Update() == 1);
    CHECK(bench.IsCurrent(FirstFunctionId));
    CHECK(bench.Reaches(FirstA) && bench.Reaches(FirstB));
    const GraphNode* call = bench.tools.Find(CallNode);
    REQUIRE(call != nullptr && call->retainedPins.Size() == 1);
    CHECK(call->retainedPins[0].key == bench.tools.nodes.Pin(FirstB));
    CHECK(bench.Update() == 0 && !bench.pins.HasWork(bench.revision));

    REQUIRE(bench.tools.model->Undo().IsSuccess());
    ++bench.revision;
    CHECK(!bench.IsCurrent(FirstFunctionId) && !bench.tools.model->CanUndo());
    CHECK(bench.Update() == 0 && !bench.IsCurrent(FirstFunctionId));
}

// 이미 바뀐 함수를 부르는 그래프는 연 뒤 처음에 고친다. 함수 인스턴스는 부모를 따른다.
TEST(MaterialCallPins_FixesOnOpen) {
    CallPinsBench bench;
    REQUIRE(bench.OpenCall(FunctionInstanceId, SecondA, SecondC));
    REQUIRE(bench.ChangeFunction(SecondFunctionId, SecondA, "A", SecondResult));
    CHECK(bench.Update() == 1);
    CHECK(bench.IsCurrent(FunctionInstanceId));
    // 고친 것도 문서의 변경이라 한 번 더 본다.
    CHECK(bench.Update() == 0 && !bench.pins.HasWork(bench.revision));

    // 인스턴스의 부모가 바뀌어도 안다.
    REQUIRE(bench.ChangeFunction(SecondFunctionId, SecondC, "C", SecondResult));
    CHECK(bench.pins.HasWork(bench.revision));
    CHECK(bench.Update() == 1 && bench.IsCurrent(FunctionInstanceId));
}

// 다른 창에서 고치고 적용하지 않은 함수는 적용한 판에 맞춘다. 부모의 것도 그렇다.
TEST(MaterialCallPins_ReadsAppliedFunctions) {
    CallPinsBench bench;
    NodeAssetsBench& nodes = bench.tools.nodes;
    REQUIRE(bench.OpenCall(FunctionInstanceId, SecondA, SecondC));
    REQUIRE(bench.Update() == 0);
    const ObjectHandle applied = nodes.applied.Hold(*nodes.set, FixedId(SecondFunctionId),
                                                    GeneratedType<MaterialFunction>::Id());
    REQUIRE(!applied.IsNull());
    REQUIRE(nodes.FillFunction(applied, {{SecondA, "A"}, {SecondC, "C"}},
                               {{SecondExtra, "Extra"}, {SecondResult, "RESULT"}}));
    REQUIRE(bench.ChangeFunction(SecondFunctionId, SecondA, "A", SecondResult));
    CHECK(!bench.pins.HasWork(bench.revision));
    // 새 노드도 적용한 판의 핀을 갖는다.
    CHECK(bench.IsCurrent(FunctionInstanceId));
    ++bench.revision;
    CHECK(bench.Update() == 0 && bench.IsCurrent(FunctionInstanceId));

    nodes.applied.Release();
    CHECK(!bench.IsCurrent(FunctionInstanceId) && bench.pins.HasWork(bench.revision));
    CHECK(bench.Update() == 1 && bench.IsCurrent(FunctionInstanceId));
}

// 되돌린 편집은 함수를 저장해도 다시 하지 않는다. 입출력이 다시 바뀌면 한다.
TEST(MaterialCallPins_KeepsUndoneCallsWhenSaved) {
    CallPinsBench bench;
    NodeAssetsBench& nodes = bench.tools.nodes;
    REQUIRE(bench.OpenCall(FirstFunctionId, FirstA, FirstB));
    REQUIRE(bench.ChangeFunction(FirstFunctionId, FirstA, "Renamed", FirstResult));
    REQUIRE(bench.Update() == 1);
    REQUIRE(bench.tools.model->Undo().IsSuccess());
    ++bench.revision;
    REQUIRE(bench.Update() == 0);
    REQUIRE(nodes.set->Save(FixedId(FirstFunctionId), nodes.lock, EditorSaveOptions{}));
    CHECK(bench.pins.HasWork(bench.revision));
    CHECK(bench.Update() == 0 && !bench.IsCurrent(FirstFunctionId));
    CHECK(!bench.pins.HasWork(bench.revision));

    REQUIRE(bench.ChangeFunction(FirstFunctionId, FirstA, "Again", FirstResult));
    CHECK(bench.Update() == 1 && bench.IsCurrent(FirstFunctionId));
}

// 맞추다가 실패하면 문서와 함수가 그대로인 동안 되풀이하지 않는다. 함수가 바뀌면 다시 한다.
TEST(MaterialCallPins_RetriesWhenTheFunctionChanges) {
    CallPinsBench bench;
    REQUIRE(bench.OpenCall(FirstFunctionId, FirstA, FirstB));
    REQUIRE(bench.Update() == 0);
    ++bench.revision;
    bench.failing.failsNext = true;
    CHECK(bench.pins.Update(*bench.tools.model, bench.revision).Error() == ErrorCode::OutOfMemory);
    CHECK(!bench.failing.failsNext && !bench.pins.HasWork(bench.revision));
    REQUIRE(bench.ChangeFunction(FirstFunctionId, FirstA, "Renamed", FirstResult));
    CHECK(bench.pins.HasWork(bench.revision));
    CHECK(bench.Update() == 1 && bench.IsCurrent(FirstFunctionId));
}

// 이미 부르는 함수의 옛 사본을 붙여 넣으면 그 노드도 고친다.
TEST(MaterialCallPins_FixesPastedCalls) {
    CallPinsBench bench;
    NodeAssetsBench& nodes = bench.tools.nodes;
    const Array<uint8> old = nodes.CallRecord(FirstFunctionId);
    REQUIRE(bench.OpenCall(FirstFunctionId, FirstA, FirstB));
    REQUIRE(bench.ChangeFunction(FirstFunctionId, FirstA, "Renamed", FirstResult));
    REQUIRE(bench.Update() == 1);

    constexpr Guid pasted{0x4e46, 2};
    REQUIRE(bench.tools.Add(0, pasted, nodes.Intern(CallType), old.View()));
    ++bench.revision;
    CHECK(bench.pins.HasWork(bench.revision));
    CHECK(bench.Update() == 1);
    CHECK(CallPinsBench::SameRecord(nodes.CallRecord(FirstFunctionId), bench.tools.Stored(pasted)));
    CHECK(bench.IsCurrent(FirstFunctionId) && bench.Update() == 0);
}

// 읽지 못하는 함수의 호출은 그대로 두고, 함수가 바뀔 때까지 되풀이하지 않는다.
TEST(MaterialCallPins_KeepsUnreadableCalls) {
    for (const uint64 function : {BrokenFunctionId, AbsentAssetId, LooseInstanceId}) {
        CallPinsBench bench;
        REQUIRE(bench.tools.ok);
        const Array<uint8> first = bench.tools.nodes.CallRecord(FirstFunctionId);
        Array<uint8> changed(bench.tools.nodes.env.allocator);
        REQUIRE(bench.tools.nodes.WithReference(bench.tools.nodes.Intern(CallType), first.View(),
                                                "materialFunction", FixedId(function), changed));
        REQUIRE(bench.tools.Add(0, CallNode, bench.tools.nodes.Intern(CallType), changed.View()) &&
                bench.tools.Open());
        CHECK(bench.Update() == 0);
        CHECK(CallPinsBench::SameRecord(changed, bench.tools.Stored(CallNode)));
        CHECK(!bench.pins.HasWork(bench.revision));
    }
}

// Layer Stack의 입력을 쓸 수 있는 레이어와 혼합에 맞춘다. 없어진 입력의 연결은 함께 끊기고,
// 되돌리면 연결까지 돌아오며 다시 고치지 않는다.
TEST(MaterialCallPins_FillsLayerStacks) {
    CallPinsBench bench;
    const uint64 layers[] = {FirstFunctionId};
    const uint64 blends[] = {SecondFunctionId};
    const StringView stored[] = {"A", "Old"};
    const StringView filled[] = {"A", "B", "C"};
    REQUIRE(bench.OpenStack(layers, blends, stored));
    REQUIRE(bench.pins.HasWork(bench.revision));
    CHECK(bench.Update() == 1 && bench.HasStackInputs(filled));
    CHECK(bench.tools.HasWire(ConstantNode, "Result", CallNode, "A (Vector3)"));
    CHECK(!bench.tools.HasWire(ConstantNode, "Result", CallNode, "Old (Vector3)"));
    CHECK(bench.tools.Find(CallNode)->retainedPins.IsEmpty());
    CHECK(bench.Update() == 0 && !bench.pins.HasWork(bench.revision));

    REQUIRE(bench.tools.model->Undo().IsSuccess());
    ++bench.revision;
    CHECK(bench.HasStackInputs(stored) && !bench.tools.model->CanUndo());
    CHECK(bench.tools.HasWire(ConstantNode, "Result", CallNode, "Old (Vector3)"));
    CHECK(bench.Update() == 0 && bench.HasStackInputs(stored));
    CHECK(!bench.pins.HasWork(bench.revision));
}

// 쓸 수 있는 함수 가운데 하나만 바뀌어도 맞춘다. 맞는 입력의 차례만 다르면 그대로 둔다.
TEST(MaterialCallPins_LayerStacksFollowFunctions) {
    CallPinsBench bench;
    const uint64 layers[] = {FirstFunctionId, SecondFunctionId};
    const StringView stored[] = {"C", "B", "A"};
    const StringView changed[] = {"A", "C", "New", "Renamed"};
    REQUIRE(bench.OpenStack(layers, {}, stored));
    CHECK(bench.Update() == 0 && bench.HasStackInputs(stored));
    REQUIRE(bench.ChangeFunction(FirstFunctionId, FirstA, "Renamed", FirstResult));
    REQUIRE(bench.pins.HasWork(bench.revision));
    CHECK(bench.Update() == 1 && bench.HasStackInputs(changed));
    CHECK(bench.tools.HasWire(ConstantNode, "Result", CallNode, "C (Vector3)"));
    CHECK(!bench.tools.HasWire(ConstantNode, "Result", CallNode, "B (Vector3)"));
}

// 고른 함수가 없는 Layer Stack에 남은 입력은 비운다.
TEST(MaterialCallPins_ClearsEmptyLayerStacks) {
    CallPinsBench bench;
    const StringView stored[] = {"Old"};
    REQUIRE(bench.OpenStack({}, {}, stored));
    REQUIRE(bench.pins.HasWork(bench.revision));
    CHECK(bench.Update() == 1 && bench.HasStackInputs({}));
    CHECK(bench.tools.document.graphs[0].edges.IsEmpty());
    CHECK(bench.Update() == 0 && !bench.pins.HasWork(bench.revision));
}

// 하나라도 읽지 못하면 입력과 연결을 그대로 둔다.
TEST(MaterialCallPins_KeepsUnreadableLayerStacks) {
    CallPinsBench bench;
    const uint64 layers[] = {FirstFunctionId, BrokenFunctionId};
    const StringView stored[] = {"Old"};
    REQUIRE(bench.OpenStack(layers, {}, stored));
    CHECK(bench.Update() == 0 && bench.HasStackInputs(stored));
    CHECK(bench.tools.HasWire(ConstantNode, "Result", CallNode, "Old (Vector3)"));
    CHECK(!bench.pins.HasWork(bench.revision));
}

} // namespace material_call_pins_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
