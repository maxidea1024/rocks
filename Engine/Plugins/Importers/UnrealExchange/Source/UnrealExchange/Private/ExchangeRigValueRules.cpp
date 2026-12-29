#include <ControlRig/RigPinCountProperties.generated.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyWriter.h>

#include "ExchangeJsonRead.h"
#include "ExchangeRigRules.h"

namespace rocks::exchange_detail {

namespace exchange_rig_value_rules {

using Problem = ExchangeRigNodeProblem;

constexpr usize MaxValues = 64;

Result<void> Failed(ErrorCode error) noexcept {
    return Result<void>::Failure(error);
}

Result<void> WriteIf(ExchangeRigAssembly& assembly) noexcept {
    Array<ExchangeRigTypeRef> cells(assembly.GetAllocator());
    const auto isKnown = assembly.CellsOf("Result", cells);
    if (!isKnown || !isKnown.Value()) {
        return isKnown ? Result<void>::Success() : Failed(isKnown.Error());
    }

    Array<uint32> values(assembly.GetAllocator());
    for (uint32 cell = 0; cell < cells.Size(); ++cell) {
        const auto made = assembly.Add(ControlRigIfNodeKey);
        const auto value = made ? assembly.Value(made.Value(), "Result", cells[cell])
                                : Result<uint32>::Failure(made.Error());
        if (!value) {
            return Failed(value.Error());
        }

        auto done = values.TryPushBack(value.Value());
        done = done ? assembly.Input("Condition", made.Value(), "Condition") : Move(done);
        done = done ? assembly.Input("True", made.Value(), "True", cell) : Move(done);
        done = done ? assembly.Input("False", made.Value(), "False", cell) : Move(done);
        if (!done) {
            return done;
        }
    }

    return assembly.Output("Result", values.View());
}

// Values의 원소의 수다. 통째로 이어져 있거나 하나도 없거나 너무 많으면 0이다.
uint32 CountValues(ExchangeRigAssembly& assembly) noexcept {
    const uint32 pin = assembly.FindPin("Values");
    if (pin == ExchangeRigNone) {
        return 0;
    }

    for (const uint32 link : assembly.Source().LinksInto(pin)) {
        if (assembly.Source().Link(link).to.path.IsEmpty()) {
            return 0;
        }
    }

    const JsonValue items = Member(assembly.Source().Pins()[pin].json, "value");
    return items.IsArray() && items.Size() <= MaxValues ? static_cast<uint32>(items.Size()) : 0;
}

Result<void> WriteSelect(ExchangeRigAssembly& assembly) noexcept {
    Array<ExchangeRigTypeRef> cells(assembly.GetAllocator());
    const auto isKnown = assembly.CellsOf("Result", cells);
    if (!isKnown || !isKnown.Value()) {
        return isKnown ? Result<void>::Success() : Failed(isKnown.Error());
    }

    const uint32 count = CountValues(assembly);
    if (count == 0) {
        return assembly.Fail(Problem::NoMatch, "it needs 1 to 64 values that are listed on it");
    }

    nodegraph::NodePropertyWriter writer(assembly.GetAllocator(),
                                         GeneratedType<RigPinCountProperties>::Schema());
    if (auto written = writer.WriteInteger("count", count); !written) {
        return written;
    }

    const auto properties = writer.Finish();
    if (!properties) {
        return Failed(properties.Error());
    }

    Array<uint32> values(assembly.GetAllocator());
    StringBuilder<32> name(assembly.GetAllocator());
    for (uint32 cell = 0; cell < cells.Size(); ++cell) {
        const auto made = assembly.Add(ControlRigSelectNodeKey, properties.Value().View());
        const auto value = made ? assembly.Value(made.Value(), "Result", cells[cell])
                                : Result<uint32>::Failure(made.Error());
        if (!value) {
            return Failed(value.Error());
        }

        auto done = values.TryPushBack(value.Value());
        done = done ? assembly.Input("Index", made.Value(), "Index") : Move(done);
        for (uint32 item = 0; item < count && done; ++item) {
            name.Clear();
            done = name.TryAppendFormat("Value{}", item);
            done =
                done ? assembly.Input("Values", made.Value(), name.View(), cell, item) : Move(done);
        }

        if (!done) {
            return done;
        }
    }

    return assembly.Output("Result", values.View());
}

// 칸마다 견주고(compareKey) 하나로 모은다(joinKey).
Result<void> WriteCompare(ExchangeRigAssembly& assembly, StringView compareKey,
                          StringView joinKey) noexcept {
    Array<ExchangeRigTypeRef> cells(assembly.GetAllocator());
    const auto isKnown = assembly.CellsOf("A", cells);
    if (!isKnown || !isKnown.Value()) {
        return isKnown ? Result<void>::Success() : Failed(isKnown.Error());
    }

    uint32 joined = ExchangeRigNone;
    for (uint32 cell = 0; cell < cells.Size(); ++cell) {
        if (IsRigArrayPinType(assembly.Expressions().PinTypeOf(cells[cell]))) {
            return assembly.Fail(Problem::Type, "Rocks does not compare arrays");
        }

        const auto made = assembly.Add(compareKey);
        if (!made) {
            return Failed(made.Error());
        }

        auto done = assembly.Input("A", made.Value(), "A", cell);
        done = done ? assembly.Input("B", made.Value(), "B", cell) : Move(done);
        uint32 result = made.Value();
        if (joined != ExchangeRigNone && done) {
            const auto join = assembly.Add(joinKey);
            if (!join) {
                return Failed(join.Error());
            }

            done = assembly.Draft().Connect(joined, "Result", join.Value(), "A");
            done = done ? assembly.Draft().Connect(made.Value(), "Result", join.Value(), "B")
                        : Move(done);
            result = join.Value();
        }

        if (!done) {
            return done;
        }

        joined = result;
    }

    const auto value = assembly.Value(joined, "Result", {"bool", StringView(), false});
    const uint32 cell = value ? value.Value() : 0;
    return value ? assembly.Output("Result", Span<const uint32>(&cell, 1)) : Failed(value.Error());
}

Result<void> WriteEqual(ExchangeRigAssembly& assembly) noexcept {
    return WriteCompare(assembly, "Rig.Logic.Equal", "Rig.Logic.And");
}

Result<void> WriteNotEqual(ExchangeRigAssembly& assembly) noexcept {
    return WriteCompare(assembly, "Rig.Logic.NotEqual", "Rig.Logic.Or");
}

constexpr ExchangeRigRule Rules[] = {
    {"RigVMDispatch_If", &WriteIf},
    {"RigVMDispatch_SelectInt32", &WriteSelect},
    {"RigVMDispatch_CoreEquals", &WriteEqual},
    {"RigVMDispatch_CoreNotEquals", &WriteNotEqual},
};

} // namespace exchange_rig_value_rules

Span<const ExchangeRigRule> ExchangeRigValueRules() noexcept {
    return exchange_rig_value_rules::Rules;
}

} // namespace rocks::exchange_detail
