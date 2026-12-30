#include "ExchangeRigVariableReader.h"

#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>

#include "ExchangeJsonRead.h"
#include "ExchangeRigValue.h"

namespace rocks::exchange_detail {

namespace exchange_rig_variable_reader {

using Row = ExchangeControlRigRow;

// 목록 하나의 상한이다. ControlRig::variables의 것과 같다.
constexpr usize MaxVariables = 4096;

} // namespace exchange_rig_variable_reader

Result<void> ExchangeRigVariableReader::Read(JsonValue items) noexcept {
    return ReadList(items, ExchangeRigNone, "data.variables", names_);
}

Result<void>
ExchangeRigVariableReader::ReadFunctions(const ExchangeRigGraphSource& source) noexcept {
    if (auto added = AddOuterVariables(source); !added) {
        return added;
    }

    for (uint32 graph = 0; graph < source.Graphs().Size(); ++graph) {
        const ExchangeRigSourceGraph& function = source.Graphs()[graph];
        if (function.role != ExchangeRigGraphRole::Function) {
            continue;
        }

        ExchangeRigNames names(context_.names, context_.allocator);
        for (const Name changed : changed_) {
            const auto text = context_.names.Acquire(changed);
            const auto taken = text
                                   ? names.Add({RigElementKind::Bone, changed}, text.Value().View())
                                   : Result<Name>::Failure(text.Error());
            if (!taken) {
                return Result<void>::Failure(taken.Error());
            }
        }

        auto done = variables_.AddFunction(graph);
        done = done ? ReadList(Member(Member(function.json, "function"), "variables"), graph,
                               function.path, names)
                    : Move(done);
        if (!done) {
            return done;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigVariableReader::ReadList(JsonValue items, uint32 function, StringView place,
                                                 ExchangeRigNames& names) noexcept {
    const auto read = [&](JsonValue item, usize) noexcept {
        return ReadVariable(item, function, place, names);
    };
    auto done = context_.ForEach(items, exchange_rig_variable_reader::Row::Variables, place, read);
    return done ? NameRenamed(function, names) : Move(done);
}

Result<void> ExchangeRigVariableReader::NameRenamed(uint32 function,
                                                    ExchangeRigNames& names) noexcept {
    for (const Renamed& renamed : renamed_) {
        ControlRigVariable& variable = variables_.List(function)[renamed.index];
        if (auto named = NameVariable(renamed.source, renamed.place.View(), names, variable);
            !named) {
            return named;
        }
    }

    renamed_.Clear();
    return Result<void>::Success();
}

Result<void> ExchangeRigVariableReader::ReadVariable(JsonValue item, uint32 function,
                                                     StringView place,
                                                     ExchangeRigNames& names) noexcept {
    using namespace exchange_rig_variable_reader;

    StringView text;
    ExchangeRigTypeRef type;
    if (!ReadString(Member(item, "name"), text) || text.IsEmpty()) {
        return context_.CorruptRow(Row::Variables, place);
    }

    Array<ExchangeRigCell> cells(context_.allocator);
    const auto isKnown = ExchangeRigTypeRef::Read(item, type) ? types_.Flatten(type, cells)
                                                              : Result<bool>::Success(false);
    if (!isKnown) {
        return Result<void>::Failure(isKnown.Error());
    }

    const usize first = variables_.List(function).Size();
    if (!isKnown.Value() || first + cells.Size() > MaxVariables) {
        return context_.WarnItem(
            Row::Variables, text,
            isKnown.Value()
                ? StringView("the rig has too many variables; it is not imported")
                : StringView("Rocks rigs have no variable of this type; it is not imported"));
    }

    for (const ExchangeRigCell& cell : cells) {
        if (auto added = AddVariable(item, text, cell, function, names); !added) {
            return added;
        }
    }

    const auto name = context_.names.TryIntern(text);
    return name ? variables_.Add(function, name.Value(), type, first, cells.Size())
                : Result<void>::Failure(name.Error());
}

Result<void> ExchangeRigVariableReader::AddVariable(JsonValue item, StringView text,
                                                    const ExchangeRigCell& cell, uint32 function,
                                                    ExchangeRigNames& names) noexcept {
    using namespace exchange_rig_variable_reader;

    StringBuilder<128> place(context_.allocator);
    auto placed = cell.path.IsEmpty() ? place.TryAppend(text)
                                      : place.TryAppendFormat("{}.{}", text, cell.path.View());
    if (!placed) {
        return placed;
    }

    const auto source = context_.names.TryIntern(place.View());
    if (!source) {
        return source.Error() == ErrorCode::InvalidArgument
                   ? context_.CorruptRow(Row::Variables, text)
                   : Result<void>::Failure(source.Error());
    }

    Array<ControlRigVariable>& list = variables_.List(function);
    ControlRigVariable variable(list.GetAllocator());
    // 바꿀 것이 없는 이름이 먼저 자리를 차지한다.
    if (ExchangeRigNames::NeedsChange(place.View())) {
        Renamed renamed(context_.allocator);
        renamed.index = list.Size();
        renamed.source = source.Value();
        auto kept = renamed.place.TryAssign(place.View());
        kept = kept ? renamed_.TryPushBack(Move(renamed)) : Move(kept);
        if (!kept) {
            return kept;
        }
    } else if (auto named = NameVariable(source.Value(), place.View(), names, variable); !named) {
        return named;
    }

    variable.type = ExchangeRigValueType(cell.leaf);
    variable.isArray = cell.isArray;
    StringView tooltip;
    if (!OptBool(Member(item, "isPublic"), variable.isPublic) ||
        !OptString(Member(item, "tooltip"), tooltip)) {
        return context_.CorruptRow(Row::Variables, text);
    }

    // 지역 변수에는 뜻이 없다.
    variable.isPublic = variable.isPublic && function == ExchangeRigNone;
    if (!tooltip.IsEmpty()) {
        variable.tooltip = Text::FromValue(tooltip);
        if (variable.tooltip.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    ExchangeRigValueReader values(context_.names, elementNames_);
    const auto isExact = values.Read(Member(item, "value"), cell, variable.defaultValue);
    if (!isExact) {
        return Result<void>::Failure(isExact.Error());
    }

    auto warned = Result<void>::Success();
    if (!isExact.Value()) {
        warned = context_.WarnItem(Row::Variables, text,
                                   "its default value cannot be kept as it is; the nearest or "
                                   "default value is used");
    }

    if (warned && values.HasOldName()) {
        warned = context_.WarnItem(Row::Variables, text, ExchangeRigOldNameReason);
    }

    return warned ? list.TryPushBack(Move(variable)) : Move(warned);
}

Result<void> ExchangeRigVariableReader::NameVariable(Name source, StringView place,
                                                     ExchangeRigNames& names,
                                                     ControlRigVariable& variable) noexcept {
    // 변수에는 종류가 없다. 이름만 견준다.
    const auto name = names.Add({RigElementKind::Bone, source}, place);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    variable.name = name.Value();
    if (variable.name == source) {
        return Result<void>::Success();
    }

    Log::Info(LogUnrealExchangeControlRig,
              "Unreal Control Rig {Asset}: the variable {Item} is renamed; its name is taken or "
              "has \"/\"",
              context_.asset, place);
    return &names == &names_ ? changed_.TryPushBack(variable.name) : Result<void>::Success();
}

Result<void>
ExchangeRigVariableReader::AddOuterVariables(const ExchangeRigGraphSource& source) noexcept {
    for (const ExchangeRigSourceNode& node : source.Nodes()) {
        if (node.kind != ExchangeRigNodeKind::FunctionEntry) {
            continue;
        }

        for (const ExchangeRigSourcePin& pin : source.PinsOf(node)) {
            const auto name = pin.isOuterVariable ? context_.names.TryIntern(pin.name)
                                                  : Result<Name>::Success(Name());
            if (!name) {
                return name.Error() == ErrorCode::InvalidArgument
                           ? context_.CorruptRow(exchange_rig_variable_reader::Row::Graphs,
                                                 pin.name)
                           : Result<void>::Failure(name.Error());
            }

            if (!pin.isOuterVariable ||
                !variables_.Find(ExchangeRigNone, name.Value()).cells.IsEmpty()) {
                continue;
            }

            if (auto added = ReadVariable(pin.json, ExchangeRigNone, node.name, names_); !added) {
                return added;
            }
        }
    }

    return NameRenamed(ExchangeRigNone, names_);
}

} // namespace rocks::exchange_detail
