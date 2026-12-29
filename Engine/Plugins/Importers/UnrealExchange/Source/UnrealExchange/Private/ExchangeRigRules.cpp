#include "ExchangeRigRules.h"

#include <ControlRigTools/ControlRigNodeKeys.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>

#include "ExchangeJsonRead.h"
#include "ExchangeRigNodeTraits.h"

namespace rocks::exchange_detail {

namespace exchange_rig_rules {

using Problem = ExchangeRigNodeProblem;

// 결과가 자세와 상관없어 옮기지 않아도 되는 노드다. 앞뒤를 이어 건너뛴다.
constexpr StringView SkippedTypes[] = {"RigVMDispatch_Print"};

Result<void> WriteGetter(ExchangeRigAssembly& assembly, Span<const Name> names,
                         Span<const ExchangeRigTypeRef> cells) noexcept {
    Array<uint32> values(assembly.GetAllocator());
    for (uint32 cell = 0; cell < cells.Size(); ++cell) {
        const auto node = ExchangeRigVariables::AddNode(
            assembly.Draft(), ControlRigGetVariableNodeKey, names[cell],
            assembly.Expressions().PinTypeOf(cells[cell]));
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

// UE의 변수 variable은 칸마다 Rocks의 변수 names다. UE는 구조를 통째로 만든 뒤에 적으므로, 그 값이
// 변수 자신을 읽으면 모든 칸을 먼저 셈한다.
Result<void> WriteSetter(ExchangeRigAssembly& assembly, Name variable, Span<const Name> names,
                         Span<const ExchangeRigTypeRef> cells) noexcept {
    const uint32 pin = assembly.FindPin("Value");
    const auto readsItself =
        cells.Size() > 1 ? assembly.ReadsVariable(pin, variable) : Result<bool>::Success(false);
    if (!readsItself) {
        return Result<void>::Failure(readsItself.Error());
    }

    Array<uint32> made(assembly.GetAllocator());
    auto done = assembly.SetVariables(pin, names, cells, readsItself.Value(), made);
    return done ? assembly.Chain(made.View()) : Move(done);
}

Result<void> WriteVariable(ExchangeRigAssembly& assembly) noexcept {
    const JsonValue json = assembly.Node().json;
    StringView text;
    StringView scope;
    bool isGetter = false;
    (void)ReadString(Member(json, "variable"), text);
    (void)ReadString(Member(json, "scope"), scope);
    (void)ReadBool(Member(json, "isGetter"), isGetter);
    const auto name = assembly.Draft().Catalog().Names().TryIntern(text);
    if (!name && name.Error() != ErrorCode::InvalidArgument) {
        return Result<void>::Failure(name.Error());
    }

    const Span<const ControlRigVariable> variables = name && scope == "Rig"
                                                         ? assembly.Variables().Find(name.Value())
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

    return isGetter ? WriteGetter(assembly, names.View(), cells.View())
                    : WriteSetter(assembly, name.Value(), names.View(), cells.View());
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
        return Result<void>::Success();
    case ExchangeRigNodeKind::Variable:
        return WriteVariable(assembly);
    case ExchangeRigNodeKind::FunctionReference:
        return assembly.Fail(Problem::MissingFunction, "functions are not imported");
    case ExchangeRigNodeKind::Collapse:
        return assembly.Fail(Problem::NoMatch, "collapsed graphs are not imported");
    case ExchangeRigNodeKind::Unit:
    case ExchangeRigNodeKind::Dispatch:
    case ExchangeRigNodeKind::Aggregate:
    case ExchangeRigNodeKind::InvokeEntry:
    case ExchangeRigNodeKind::FunctionEntry:
    case ExchangeRigNodeKind::FunctionReturn:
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

    for (const StringView skipped : SkippedTypes) {
        if (skipped == type) {
            return Result<void>::Success();
        }
    }

    bool isDeprecated = false;
    (void)ReadBool(Member(node.json, "isDeprecated"), isDeprecated);
    return isDeprecated
               ? assembly.Fail(Problem::Deprecated, "it is an old Unreal node without a match")
               : assembly.Fail(Problem::NoMatch, "Rocks has no node that does the same");
}

} // namespace rocks::exchange_detail
