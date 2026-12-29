#include <ControlRigTools/ControlRigNodeKeys.h>
#include <Core/Move.h>

#include "ExchangeRigNodeTraits.h"
#include "ExchangeRigRules.h"

namespace rocks::exchange_detail {

namespace exchange_rig_array_rules {

using Problem = ExchangeRigNodeProblem;

constexpr StringView ArrayPin = "Array";
constexpr StringView ValuesPin = "Values";
constexpr StringView ComparedStructs = "Rocks does not compare the items of a struct array";

// UE 핀 하나와 Rocks 핀의 짝이다. 비어 있으면 없는 것이다.
struct PinPair {
    StringView from;
    StringView to;
    // 구조의 배열이면 칸마다 다른 값을 놓는다. 아니면 모든 칸이 같은 값을 쓴다.
    bool isPerCell = false;
};

struct ArrayNode {
    StringView type;
    StringView key;
    PinPair inputs[2];
    // 첫 칸의 노드가 내는 값이다. from이 Rocks의 핀이고 to가 UE의 핀이다.
    PinPair outputs[2];
};

// 배열을 그 자리에서 고치는 노드다.
constexpr ArrayNode Edits[] = {
    {"RigVMDispatch_ArrayReset", "Rig.Array.Clear", {}, {}},
    {"RigVMDispatch_ArrayReverse", "Rig.Array.Reverse", {}, {}},
    {"RigVMDispatch_ArraySetNum", "Rig.Array.SetLength", {{"Num", "Length"}}, {}},
    {"RigVMDispatch_ArrayInit",
     "Rig.Array.Fill",
     {{"Num", "Length"}, {"Element", "Value", true}},
     {}},
    {"RigVMDispatch_ArraySetAtIndex",
     "Rig.Array.SetAtIndex",
     {{"Index", "Index"}, {"Element", "Value", true}},
     {}},
    {"RigVMDispatch_ArrayInsert",
     "Rig.Array.Insert",
     {{"Index", "Index"}, {"Element", "Value", true}},
     {}},
    {"RigVMDispatch_ArrayAdd", "Rig.Array.Add", {{"Element", "Value", true}}, {{"Index", "Index"}}},
    {"RigVMDispatch_ArrayRemove", "Rig.Array.Remove", {{"Index", "Index"}}, {}},
    {"RigVMDispatch_ArrayAppend", "Rig.Array.Append", {{"Other", "Items", true}}, {}},
};

// 배열을 읽기만 하는 노드다. 원소를 견주는 것은 구조의 배열을 받지 못한다.
constexpr ArrayNode Reads[] = {
    {"RigVMDispatch_ArrayGetNum", "Rig.Array.Length", {}, {{"Length", "Num"}}},
    {"RigVMDispatch_ArrayIsEmpty", "Rig.Array.IsEmpty", {}, {{"Result", "IsEmpty"}}},
    {"RigVMDispatch_ArrayFind",
     "Rig.Array.Find",
     {{"Element", "Value", true}},
     {{"Index", "Index"}, {"Found", "Success"}}},
};

Result<void> Failed(ErrorCode error) noexcept {
    return Result<void>::Failure(error);
}

const ArrayNode* Find(Span<const ArrayNode> nodes, StringView type) noexcept {
    for (const ArrayNode& node : nodes) {
        if (node.type == type) {
            return &node;
        }
    }

    return nullptr;
}

Result<void> PlaceInputs(ExchangeRigAssembly& assembly, const ArrayNode& node, uint32 made,
                         uint32 cell) noexcept {
    auto done = Result<void>::Success();
    for (const PinPair& pair : node.inputs) {
        if (done && !pair.from.IsEmpty()) {
            done = assembly.Input(pair.from, made, pair.to, pair.isPerCell ? cell : 0);
        }
    }

    return done;
}

Result<void> ReadOutputs(ExchangeRigAssembly& assembly, const ArrayNode& node,
                         uint32 made) noexcept {
    for (const PinPair& pair : node.outputs) {
        ExchangeRigTypeRef type;
        const uint32 pin =
            pair.to.IsEmpty() ? static_cast<uint32>(ExchangeRigNone) : assembly.FindPin(pair.to);
        if (pin == ExchangeRigNone ||
            !ExchangeRigTypeRef::Read(assembly.Source().Pins()[pin].json, type)) {
            continue;
        }

        const auto value = assembly.Value(made, pair.from, type);
        if (!value) {
            return Failed(value.Error());
        }

        const uint32 cell = value.Value();
        if (auto kept = assembly.Output(pair.to, Span<const uint32>(&cell, 1)); !kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

Result<void> WriteEdit(ExchangeRigAssembly& assembly) noexcept {
    const ArrayNode& node = *Find(Edits, ExchangeRigTypeName(assembly.Node()));
    Array<ExchangeRigTypeRef> cells(assembly.GetAllocator());
    const auto isKnown = assembly.CellsOf(ArrayPin, cells);
    if (!isKnown || !isKnown.Value()) {
        return isKnown ? Result<void>::Success() : Failed(isKnown.Error());
    }

    Array<uint32> made(assembly.GetAllocator());
    Array<uint32> values(assembly.GetAllocator());
    for (uint32 cell = 0; cell < cells.Size(); ++cell) {
        const auto added = assembly.Add(node.key);
        if (!added) {
            return Failed(added.Error());
        }

        auto done = made.TryPushBack(added.Value());
        done = done ? assembly.Input(ArrayPin, added.Value(), ValuesPin, cell) : Move(done);
        done = done ? PlaceInputs(assembly, node, added.Value(), cell) : Move(done);
        const auto value = assembly.Value(added.Value(), "Values.Out", cells[cell]);
        if (!value) {
            return Failed(value.Error());
        }

        done = done ? values.TryPushBack(value.Value()) : Move(done);
        if (!done) {
            return done;
        }
    }

    auto done = assembly.Chain(made.View());
    done = done ? assembly.Output(ArrayPin, values.View()) : Move(done);
    return done ? ReadOutputs(assembly, node, made[0]) : Move(done);
}

Result<void> WriteRead(ExchangeRigAssembly& assembly) noexcept {
    const ArrayNode& node = *Find(Reads, ExchangeRigTypeName(assembly.Node()));
    Array<ExchangeRigTypeRef> cells(assembly.GetAllocator());
    const auto isKnown = assembly.CellsOf(ArrayPin, cells);
    if (!isKnown || !isKnown.Value()) {
        return isKnown ? Result<void>::Success() : Failed(isKnown.Error());
    }

    if (cells.Size() > 1 && !node.inputs[0].from.IsEmpty()) {
        return assembly.Fail(Problem::Type, ComparedStructs);
    }

    const auto made = assembly.Add(node.key);
    if (!made) {
        return Failed(made.Error());
    }

    auto done = assembly.Input(ArrayPin, made.Value(), ValuesPin);
    done = done ? PlaceInputs(assembly, node, made.Value(), 0) : Move(done);
    return done ? ReadOutputs(assembly, node, made.Value()) : Move(done);
}

Result<void> WriteGetAtIndex(ExchangeRigAssembly& assembly) noexcept {
    Array<ExchangeRigTypeRef> cells(assembly.GetAllocator());
    const auto isKnown = assembly.CellsOf("Element", cells);
    if (!isKnown || !isKnown.Value()) {
        return isKnown ? Result<void>::Success() : Failed(isKnown.Error());
    }

    Array<uint32> values(assembly.GetAllocator());
    for (uint32 cell = 0; cell < cells.Size(); ++cell) {
        const auto made = assembly.Add("Rig.Array.GetAtIndex");
        const auto value = made ? assembly.Value(made.Value(), "Result", cells[cell])
                                : Result<uint32>::Failure(made.Error());
        if (!value) {
            return Failed(value.Error());
        }

        auto done = values.TryPushBack(value.Value());
        done = done ? assembly.Input(ArrayPin, made.Value(), ValuesPin, cell) : Move(done);
        done = done ? assembly.Input("Index", made.Value(), "Index") : Move(done);
        if (!done) {
            return done;
        }
    }

    return assembly.Output("Element", values.View());
}

// 이어진 원소가 있으면 놓을 때 Make 노드가 끼워진다.
Result<void> WriteMake(ExchangeRigAssembly& assembly) noexcept {
    Array<ExchangeRigTypeRef> cells(assembly.GetAllocator());
    const auto isKnown = assembly.CellsOf(ArrayPin, cells);
    if (!isKnown || !isKnown.Value()) {
        return isKnown ? Result<void>::Success() : Failed(isKnown.Error());
    }

    Array<uint32> values(assembly.GetAllocator());
    for (uint32 cell = 0; cell < cells.Size(); ++cell) {
        const auto made =
            assembly.Expressions().AddConstantNode(assembly.Expressions().PinTypeOf(cells[cell]));
        const auto value = made ? assembly.Value(made.Value().node, "Result", cells[cell])
                                : Result<uint32>::Failure(made.Error());
        if (!value) {
            return Failed(value.Error());
        }

        auto done = values.TryPushBack(value.Value());
        done = done ? assembly.Input(ValuesPin, made.Value().node, "Value", cell) : Move(done);
        if (!done) {
            return done;
        }
    }

    return assembly.Output(ArrayPin, values.View());
}

// 두 배열을 받아 새 배열을 내는 노드 key다. 구조의 배열이면 옮기지 못한다.
Result<uint32> AddPair(ExchangeRigAssembly& assembly, StringView key,
                       Array<ExchangeRigTypeRef>& cells) noexcept {
    const auto isKnown = assembly.CellsOf(ArrayPin, cells);
    if (!isKnown) {
        return Result<uint32>::Failure(isKnown.Error());
    }

    auto done = Result<void>::Success();
    if (isKnown.Value() && cells.Size() > 1) {
        done = assembly.Fail(Problem::Type, ComparedStructs);
    }

    if (!done || cells.Size() != 1) {
        return done ? Result<uint32>::Success(uint32(ExchangeRigNone))
                    : Result<uint32>::Failure(done.Error());
    }

    auto made = assembly.Add(key);
    if (!made) {
        return made;
    }

    done = assembly.Input(ArrayPin, made.Value(), "A");
    done = done ? assembly.Input("Other", made.Value(), "B") : Move(done);
    return done ? Move(made) : Result<uint32>::Failure(done.Error());
}

Result<void> WritePairResult(ExchangeRigAssembly& assembly, StringView key) noexcept {
    Array<ExchangeRigTypeRef> cells(assembly.GetAllocator());
    const auto made = AddPair(assembly, key, cells);
    if (!made || made.Value() == ExchangeRigNone) {
        return made ? Result<void>::Success() : Failed(made.Error());
    }

    const auto value = assembly.Value(made.Value(), "Results", cells[0]);
    const uint32 cell = value ? value.Value() : 0;
    return value ? assembly.Output("Result", Span<const uint32>(&cell, 1)) : Failed(value.Error());
}

Result<void> WriteIntersection(ExchangeRigAssembly& assembly) noexcept {
    return WritePairResult(assembly, "Rig.Array.Intersection");
}

Result<void> WriteDifference(ExchangeRigAssembly& assembly) noexcept {
    return WritePairResult(assembly, "Rig.Array.Difference");
}

// UE는 배열에 다른 배열을 더하고 같은 원소를 없앤다. 다른 배열이 비면 그대로 둔다. 값 노드로 셈해
// 되적는다.
Result<void> WriteUnion(ExchangeRigAssembly& assembly) noexcept {
    Array<ExchangeRigTypeRef> cells(assembly.GetAllocator());
    const auto joined = AddPair(assembly, "Rig.Array.Join", cells);
    if (!joined || joined.Value() == ExchangeRigNone) {
        return joined ? Result<void>::Success() : Failed(joined.Error());
    }

    const auto unique = assembly.Add("Rig.Array.Unique");
    if (!unique) {
        return Failed(unique.Error());
    }

    const auto isEmpty = assembly.Add("Rig.Array.IsEmpty");
    const auto chosen =
        isEmpty ? assembly.Add(ControlRigIfNodeKey) : Result<uint32>::Failure(isEmpty.Error());
    if (!chosen) {
        return Failed(chosen.Error());
    }

    ExchangeRigDraft& draft = assembly.Draft();
    auto done = draft.Connect(joined.Value(), "Results", unique.Value(), ValuesPin);
    done = done ? assembly.Input("Other", isEmpty.Value(), ValuesPin) : Move(done);
    done =
        done ? draft.Connect(isEmpty.Value(), "Result", chosen.Value(), "Condition") : Move(done);
    done = done ? assembly.Input(ArrayPin, chosen.Value(), "True") : Move(done);
    done = done ? draft.Connect(unique.Value(), "Results", chosen.Value(), "False") : Move(done);
    if (!done) {
        return done;
    }

    const auto value = assembly.Value(chosen.Value(), "Result", cells[0]);
    const uint32 cell = value ? value.Value() : 0;
    return value ? assembly.WriteBack(ArrayPin, Span<const uint32>(&cell, 1))
                 : Failed(value.Error());
}

constexpr ExchangeRigRule Rules[] = {
    {"RigVMDispatch_ArrayMake", &WriteMake},
    {"RigVMDispatch_ArrayReset", &WriteEdit},
    {"RigVMDispatch_ArrayReverse", &WriteEdit},
    {"RigVMDispatch_ArraySetNum", &WriteEdit},
    {"RigVMDispatch_ArrayInit", &WriteEdit},
    {"RigVMDispatch_ArraySetAtIndex", &WriteEdit},
    {"RigVMDispatch_ArrayInsert", &WriteEdit},
    {"RigVMDispatch_ArrayAdd", &WriteEdit},
    {"RigVMDispatch_ArrayRemove", &WriteEdit},
    {"RigVMDispatch_ArrayAppend", &WriteEdit},
    {"RigVMDispatch_ArrayGetNum", &WriteRead},
    {"RigVMDispatch_ArrayIsEmpty", &WriteRead},
    {"RigVMDispatch_ArrayFind", &WriteRead},
    {"RigVMDispatch_ArrayGetAtIndex", &WriteGetAtIndex},
    {"RigVMDispatch_ArrayIntersection", &WriteIntersection},
    {"RigVMDispatch_ArrayDifference", &WriteDifference},
    {"RigVMDispatch_ArrayUnion", &WriteUnion},
};

} // namespace exchange_rig_array_rules

Span<const ExchangeRigRule> ExchangeRigArrayRules() noexcept {
    return exchange_rig_array_rules::Rules;
}

} // namespace rocks::exchange_detail
