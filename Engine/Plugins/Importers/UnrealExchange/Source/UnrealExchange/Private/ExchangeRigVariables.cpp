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

Result<void> ExchangeRigVariables::Add(Name name, usize first, usize count) noexcept {
    const auto inserted = known_.Insert(name, Range{first, count});
    return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
}

Span<const ControlRigVariable> ExchangeRigVariables::Find(Name name) const noexcept {
    const Range* const range = known_.Find(name);
    return range != nullptr ? variables_.View().Slice(range->first, range->count)
                            : Span<const ControlRigVariable>();
}

Result<void> ExchangeRigVariables::BeginAttempt() noexcept {
    if (!hasBase_) {
        baseCount_ = variables_.Size();
        hasBase_ = true;
    }

    while (variables_.Size() > baseCount_) {
        (void)variables_.TryPopBack();
    }

    used_.Clear();
    for (const ControlRigVariable& variable : variables_) {
        if (auto added = used_.Add(variable.name); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

Result<Name> ExchangeRigVariables::AddHidden(ExchangeRigDraft& draft, StringView node,
                                             StringView pin, nodegraph::PinTypeId type) noexcept {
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
    for (uint32 number = 1; name && used_.Contains(name.Value()); ++number) {
        text.Clear();
        if (written = text.TryAppendFormat("{}_{}", base.View(), number); !written) {
            return Result<Name>::Failure(written.Error());
        }

        name = draft.Catalog().Names().TryIntern(text.View());
    }

    if (!name) {
        return name;
    }

    if (auto added = used_.Add(name.Value()); !added) {
        return Result<Name>::Failure(added.Error());
    }

    ControlRigVariable variable(variables_.GetAllocator());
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

    auto added = variables_.TryPushBack(Move(variable));
    return added ? Move(name) : Result<Name>::Failure(added.Error());
}

Result<uint32> ExchangeRigVariables::AddNode(ExchangeRigDraft& draft, StringView key, Name name,
                                             nodegraph::PinTypeId type) noexcept {
    const auto text = draft.Catalog().Names().Acquire(name);
    if (!text) {
        return Result<uint32>::Failure(text.Error());
    }

    nodegraph::NodePropertyWriter writer(draft.GetAllocator(),
                                         GeneratedType<ControlRigVariableProperties>::Schema());
    auto written = writer.WriteText("name", text.Value().View());
    written =
        written ? WriteControlRigType(draft.Catalog().PinTypes(), type, writer) : Move(written);
    if (!written) {
        return Result<uint32>::Failure(written.Error());
    }

    const auto properties = writer.Finish();
    return properties ? draft.Add(key, properties.Value().View())
                      : Result<uint32>::Failure(properties.Error());
}

} // namespace rocks::exchange_detail
