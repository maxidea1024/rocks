#include "ExchangeRigVariables.h"

#include <ControlRigTools/ControlRigPinType.h>
#include <ControlRigTools/ControlRigTypeRecord.h>
#include <ControlRigTools/ControlRigVariableProperties.generated.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyWriter.h>

namespace rocks::exchange_detail {

Result<void> ExchangeRigVariables::AddFunction(uint32 function) noexcept {
    const uint32 index = static_cast<uint32>(functions_.Size());
    if (auto added = functions_.TryPushBack(Scope(allocator_)); !added) {
        return added;
    }

    const auto inserted = byFunction_.Insert(function, index);
    return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
}

Array<ControlRigVariable>& ExchangeRigVariables::List(uint32 function) noexcept {
    Scope* const scope = FindScope(function);
    return scope != nullptr ? scope->locals : variables_;
}

Span<const ControlRigVariable> ExchangeRigVariables::List(uint32 function) const noexcept {
    const Scope* const scope = FindScope(function);
    return scope != nullptr ? scope->locals.View() : variables_.View();
}

Result<void> ExchangeRigVariables::Add(uint32 function, Name name, const ExchangeRigTypeRef& type,
                                       usize first, usize count) noexcept {
    Scope* const scope = FindScope(function);
    const auto inserted =
        (scope != nullptr ? *scope : rig_).known.Insert(name, Range{type, first, count});
    return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
}

ExchangeRigVariableCells ExchangeRigVariables::Find(uint32 function, Name name) const noexcept {
    const Scope* const scope = FindScope(function);
    if (scope == nullptr && function != ExchangeRigNone) {
        return {};
    }

    const Range* const range = (scope != nullptr ? *scope : rig_).known.Find(name);
    return range != nullptr
               ? ExchangeRigVariableCells{range->type,
                                          List(function).Slice(range->first, range->count)}
               : ExchangeRigVariableCells{};
}

Result<void> ExchangeRigVariables::Begin(Array<ControlRigVariable>& list, Scope& scope,
                                         bool isFirst) noexcept {
    scope.baseCount = isFirst ? list.Size() : scope.baseCount;
    while (list.Size() > scope.baseCount) {
        (void)list.TryPopBack();
    }

    scope.used.Clear();
    for (const ControlRigVariable& variable : list) {
        if (auto added = scope.used.Add(variable.name); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigVariables::BeginAttempt() noexcept {
    auto done = Begin(variables_, rig_, !hasBase_);
    for (Scope& scope : functions_) {
        done = done ? Begin(scope.locals, scope, !hasBase_) : Move(done);
    }

    hasBase_ = true;
    return done;
}

bool ExchangeRigVariables::IsTaken(const Scope* scope, Name name) const noexcept {
    if (rig_.used.Contains(name) || scope != nullptr) {
        return rig_.used.Contains(name) || scope->used.Contains(name);
    }

    for (const Scope& function : functions_) {
        if (function.used.Contains(name)) {
            return true;
        }
    }

    return false;
}

Result<Name> ExchangeRigVariables::AddHidden(ExchangeRigDraft& draft, StringView node,
                                             StringView pin, nodegraph::PinTypeId type,
                                             bool isShared) noexcept {
    Scope* const scope = isShared ? nullptr : FindScope(draft.Owner().function);
    StringBuilder<128> base(allocator_);
    auto written = base.TryAppendFormat("{}_", node);
    for (usize index = 0; index < pin.ByteCount() && written; ++index) {
        const StringView letter = pin.SliceBytes(index, 1);
        written = base.TryAppend(letter == "." || letter == "/" ? StringView("_") : letter);
    }

    StringBuilder<128> text(allocator_);
    written = written ? text.TryAppend(base.View()) : Move(written);
    if (!written) {
        return Result<Name>::Failure(written.Error());
    }

    auto name = draft.Catalog().Names().TryIntern(text.View());
    for (uint32 number = 1; name && IsTaken(scope, name.Value()); ++number) {
        text.Clear();
        if (written = text.TryAppendFormat("{}_{}", base.View(), number); !written) {
            return Result<Name>::Failure(written.Error());
        }

        name = draft.Catalog().Names().TryIntern(text.View());
    }

    if (!name) {
        return name;
    }

    if (auto added = (scope != nullptr ? *scope : rig_).used.Add(name.Value()); !added) {
        return Result<Name>::Failure(added.Error());
    }

    Array<ControlRigVariable>& list = scope != nullptr ? scope->locals : variables_;
    ControlRigVariable variable(list.GetAllocator());
    variable.name = name.Value();
    variable.type = RigPinValueType(type);
    variable.isArray = IsRigArrayPinType(type);
    if (IsRigEnumPinType(type)) {
        const ControlRigEnum* const enumType = draft.Catalog().PinTypes().Enum(type);
        const auto enumName = draft.Catalog().Names().TryIntern(
            enumType != nullptr ? enumType->name.View() : StringView());
        if (!enumName) {
            return Result<Name>::Failure(enumName.Error());
        }

        variable.enumType = enumName.Value();
    }

    auto added = list.TryPushBack(Move(variable));
    return added ? Move(name) : Result<Name>::Failure(added.Error());
}

Result<uint32> ExchangeRigVariables::AddNode(ExchangeRigDraft& draft, StringView key, Name name,
                                             nodegraph::PinTypeId type, bool isRig) const noexcept {
    const auto text = draft.Catalog().Names().Acquire(name);
    if (!text) {
        return Result<uint32>::Failure(text.Error());
    }

    nodegraph::NodePropertyWriter writer(draft.GetAllocator(),
                                         GeneratedType<ControlRigVariableProperties>::Schema());
    auto written = writer.WriteText("name", text.Value().View());
    written =
        written ? WriteControlRigType(draft.Catalog().PinTypes(), type, writer) : Move(written);
    const Scope* const scope = FindScope(draft.Owner().function);
    if (!isRig && scope != nullptr && scope->used.Contains(name)) {
        written = written ? writer.WriteBool("isLocal", true) : Move(written);
    }

    if (!written) {
        return Result<uint32>::Failure(written.Error());
    }

    const auto properties = writer.Finish();
    return properties ? draft.Add(key, properties.Value().View())
                      : Result<uint32>::Failure(properties.Error());
}

} // namespace rocks::exchange_detail
