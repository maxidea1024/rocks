#include "ExchangeRigRules.h"

#include <ControlRigTools/ControlRigNodeKeys.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>

#include "ExchangeJsonRead.h"
#include "ExchangeRigNodeTraits.h"
#include "ExchangeRigTableWriter.h"

namespace rocks::exchange_detail {

namespace exchange_rig_rules {

using Problem = ExchangeRigNodeProblem;

Result<void> WriteGetter(ExchangeRigAssembly& assembly, Span<const Name> names,
                         Span<const ExchangeRigTypeRef> cells, bool isRig) noexcept {
    Array<uint32> values(assembly.GetAllocator());
    for (uint32 cell = 0; cell < cells.Size(); ++cell) {
        const auto node = assembly.Variables().AddNode(
            assembly.Draft(), ControlRigGetVariableNodeKey, names[cell],
            assembly.Expressions().PinTypeOf(cells[cell]), isRig);
        const auto value = node ? assembly.Value(node.Value(), "Value", cells[cell], true)
                                : Result<uint32>::Failure(node.Error());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        if (auto kept = values.TryPushBack(value.Value()); !kept) {
            return kept;
        }
    }

    return assembly.Output("Value", values.View());
}

// UE의 변수 하나는 칸마다 Rocks의 변수 names다. UE는 구조를 통째로 만든 뒤에 적으므로, 그 값이
// 변수 자신을 읽으면 모든 칸을 먼저 셈한다.
Result<void> WriteSetter(ExchangeRigAssembly& assembly, Span<const Name> names,
                         Span<const ExchangeRigTypeRef> cells, bool isRig) noexcept {
    const uint32 pin = assembly.FindPin("Value");
    const auto readsItself =
        cells.Size() > 1 ? assembly.ReadsItsVariable(pin) : Result<bool>::Success(false);
    if (!readsItself) {
        return Result<void>::Failure(readsItself.Error());
    }

    Array<uint32> made(assembly.GetAllocator());
    auto done = assembly.SetVariables(pin, names, cells, readsItself.Value(), made, isRig);
    return done ? assembly.Chain(made.View()) : Move(done);
}

Result<void> WriteVariable(ExchangeRigAssembly& assembly) noexcept {
    const ExchangeRigSourceNode& node = assembly.Node();
    const uint32 value = assembly.FindPin("Value");
    if (!node.json.IsValid() && (value == ExchangeRigNone || !assembly.IsRead(value))) {
        // 펴면서 더한 바깥 변수를 아무도 읽지 않는다.
        return Result<void>::Success();
    }

    const auto name = assembly.Draft().Catalog().Names().TryIntern(node.variable);
    if (!name && name.Error() != ErrorCode::InvalidArgument) {
        return Result<void>::Failure(name.Error());
    }

    const uint32 function = assembly.Source().VariableFunctionOf(assembly.NodeIndex());
    const Span<const ControlRigVariable> variables =
        name && (node.scope == ExchangeRigVariableScope::Rig || function != ExchangeRigNone) &&
                node.scope != ExchangeRigVariableScope::Argument
            ? assembly.Variables().Find(function, name.Value()).cells
            : Span<const ControlRigVariable>();
    if (variables.IsEmpty()) {
        return assembly.Fail(Problem::Type, "its variable is not imported");
    }

    Allocator& allocator = assembly.GetAllocator();
    Array<ExchangeRigTypeRef> cells(allocator);
    const auto isKnown = assembly.CellsOf("Value", cells);
    if (!isKnown || !isKnown.Value()) {
        return isKnown ? Result<void>::Success() : Result<void>::Failure(isKnown.Error());
    }

    if (cells.Size() != variables.Size()) {
        return assembly.Fail(Problem::Type, "its type differs from the type of its variable");
    }

    // 숨은 변수를 더하면 variables가 무효이므로 이름을 베낀다.
    Array<Name> names(allocator);
    for (uint32 cell = 0; cell < cells.Size(); ++cell) {
        if (assembly.Expressions().PinTypeOf(cells[cell]) !=
            RigPinTypeOf(variables[cell].type, variables[cell].isArray)) {
            return assembly.Fail(Problem::Type, "its type differs from the type of its variable");
        }

        if (auto kept = names.TryPushBack(variables[cell].name); !kept) {
            return kept;
        }
    }

    const bool isRig = function == ExchangeRigNone;
    return node.isGetter ? WriteGetter(assembly, names.View(), cells.View(), isRig)
                         : WriteSetter(assembly, names.View(), cells.View(), isRig);
}

const ExchangeRigRule* FindRule(StringView type) noexcept {
    const Span<const ExchangeRigRule> groups[] = {ExchangeRigFlowRules(), ExchangeRigArrayRules(),
                                                  ExchangeRigValueRules()};
    for (const Span<const ExchangeRigRule> rules : groups) {
        for (const ExchangeRigRule& rule : rules) {
            if (rule.type == type) {
                return &rule;
            }
        }
    }

    return nullptr;
}

} // namespace exchange_rig_rules

Result<void> AppendExchangeRigEventName(StringView name, StringBuilderBase& out) noexcept {
    auto written = Result<void>::Success();
    for (usize index = 0; index < name.ByteCount() && written; ++index) {
        const StringView letter = name.SliceBytes(index, 1);
        written = out.TryAppend(letter == "/" ? StringView("_") : letter);
    }

    return written;
}

Result<void> WriteExchangeRigNode(ExchangeRigAssembly& assembly) noexcept {
    using namespace exchange_rig_rules;

    const ExchangeRigSourceNode& node = assembly.Node();
    const StringView type = ExchangeRigTypeName(node);
    switch (node.kind) {
    case ExchangeRigNodeKind::Reroute:
    case ExchangeRigNodeKind::Comment:
    case ExchangeRigNodeKind::Enum:
    case ExchangeRigNodeKind::Boundary:
        return Result<void>::Success();
    case ExchangeRigNodeKind::Variable:
        return WriteVariable(assembly);
    case ExchangeRigNodeKind::FunctionReference:
        return WriteExchangeRigFunctionCall(assembly);
    case ExchangeRigNodeKind::FunctionEntry:
        return WriteExchangeRigFunctionEntry(assembly);
    case ExchangeRigNodeKind::FunctionReturn:
        return WriteExchangeRigFunctionReturn(assembly);
    case ExchangeRigNodeKind::Collapse:
        return assembly.Fail(Problem::NoMatch, "its collapsed graph is missing");
    case ExchangeRigNodeKind::Unit:
    case ExchangeRigNodeKind::Dispatch:
    case ExchangeRigNodeKind::Aggregate:
    case ExchangeRigNodeKind::InvokeEntry:
    case ExchangeRigNodeKind::Unknown:
        break;
    }

    const ExchangeRigRule* const rule =
        FindRule(node.kind == ExchangeRigNodeKind::InvokeEntry ? StringView("InvokeEntry") : type);
    // 여러 값 노드를 합친 것은 사슬로 풀어야 한다. 갈래를 늘린 것은 같은 노드다.
    if (rule != nullptr &&
        (node.kind != ExchangeRigNodeKind::Aggregate || type == "RigVMFunction_Sequence")) {
        return rule->write(assembly);
    }

    if (assembly.IsExpression()) {
        return Result<void>::Success();
    }

    if (const StringView block = assembly.Table().Find(type); !block.IsEmpty()) {
        ExchangeRigTableWriter writer(assembly);
        return writer.Write(block);
    }

    bool isDeprecated = false;
    (void)ReadBool(Member(node.json, "isDeprecated"), isDeprecated);
    return isDeprecated
               ? assembly.Fail(Problem::Deprecated, "it is an old Unreal node without a match")
               : assembly.Fail(Problem::NoMatch, "Rocks has no node that does the same");
}

} // namespace rocks::exchange_detail
