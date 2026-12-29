#include <Base/InitializerList.h>
#include <ControlRig/RigPinCountProperties.generated.h>
#include <ControlRigTools/ControlRigEventProperties.generated.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <ControlRigTools/ControlRigSwitchProperties.generated.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyWriter.h>

#include "ExchangeJsonRead.h"
#include "ExchangeRigNodeTraits.h"
#include "ExchangeRigRules.h"

namespace rocks::exchange_detail {

namespace exchange_rig_flow_rules {

using Problem = ExchangeRigNodeProblem;

// Sequence와 Switch 하나가 갖는 출력의 한도다.
constexpr uint32 MaxOutputs = 64;

constexpr StringView CompletedPin = ExchangeRigCompletedPin;

Result<void> Failed(ErrorCode error) noexcept {
    return Result<void>::Failure(error);
}

// 정수 필드 count 하나만 있는 속성의 노드다.
Result<uint32> AddCounted(ExchangeRigAssembly& assembly, StringView key, const TypeSchema& schema,
                          uint32 count) noexcept {
    nodegraph::NodePropertyWriter writer(assembly.GetAllocator(), schema);
    if (auto written = writer.WriteInteger("count", count); !written) {
        return Result<uint32>::Failure(written.Error());
    }

    const auto properties = writer.Finish();
    return properties ? assembly.Add(key, properties.Value().View())
                      : Result<uint32>::Failure(properties.Error());
}

Result<void> ExitNumbered(ExchangeRigAssembly& assembly, uint32 pin, uint32 item, uint32 made,
                          StringView port, uint32 number) noexcept {
    StringBuilder<32> name(assembly.GetAllocator());
    auto written = name.TryAppendFormat("{}{}", port, number);
    return written ? assembly.Exit(pin, item, made, name.View()) : Move(written);
}

Result<uint32> AddNamedEvent(ExchangeRigAssembly& assembly, StringView key,
                             StringView name) noexcept {
    StringBuilder<64> text(assembly.GetAllocator());
    nodegraph::NodePropertyWriter writer(assembly.GetAllocator(),
                                         GeneratedType<ControlRigEventProperties>::Schema());
    auto written = AppendExchangeRigEventName(name, text);
    written = written ? writer.WriteText("name", text.View()) : Move(written);
    if (!written) {
        return Result<uint32>::Failure(written.Error());
    }

    const auto properties = writer.Finish();
    return properties ? assembly.Add(key, properties.Value().View())
                      : Result<uint32>::Failure(properties.Error());
}

Result<void> WriteEvent(ExchangeRigAssembly& assembly) noexcept {
    const auto made = assembly.Add(FindExchangeRigEvent(ExchangeRigTypeName(assembly.Node())));
    return made
               ? assembly.Exit(assembly.FindExecutePin(true), ExchangeRigNone, made.Value(), "Then")
               : Failed(made.Error());
}

// 이름 붙은 이벤트 노드의 이름이다. 상수가 아니면 거짓이다.
bool ReadEventName(const ExchangeRigGraphSource& source, const ExchangeRigSourceNode& node,
                   StringView& out) noexcept {
    const ExchangeRigSourcePin* const pin = source.FindPin(node, "EventName");
    return pin != nullptr &&
           source.LinksInto(static_cast<uint32>(pin - source.Pins().Data())).IsEmpty() &&
           ReadString(Member(pin->json, "value"), out) && !out.IsEmpty() && out != "None";
}

Result<void> WriteNamedEvent(ExchangeRigAssembly& assembly) noexcept {
    StringView name;
    if (!ReadEventName(assembly.Source(), assembly.Node(), name)) {
        return assembly.Fail(Problem::LinkedSetting, "the name of the event is not a constant");
    }

    const auto made = AddNamedEvent(assembly, ControlRigNamedEventNodeKey, name);
    return made
               ? assembly.Exit(assembly.FindExecutePin(true), ExchangeRigNone, made.Value(), "Then")
               : Failed(made.Error());
}

Result<void> WriteInvokeEntry(ExchangeRigAssembly& assembly) noexcept {
    StringView entry;
    (void)ReadString(Member(assembly.Node().json, "entry"), entry);
    bool isKnown = false;
    for (const ExchangeRigSourceNode& node : assembly.Source().Nodes()) {
        StringView name;
        isKnown = isKnown || (ExchangeRigTypeName(node) == "RigVMFunction_UserDefinedEvent" &&
                              ReadEventName(assembly.Source(), node, name) &&
                              name.ByteCount() == entry.ByteCount() &&
                              name.StartsWith(entry, StringComparison::IgnoreAsciiCase));
    }

    if (!isKnown) {
        return assembly.Fail(Problem::MissingFunction,
                             "it runs an event that is not a user defined event of this rig");
    }

    const auto made = AddNamedEvent(assembly, ControlRigCallEventNodeKey, entry);
    const uint32 node = made ? made.Value() : 0;
    return made ? assembly.Chain(Span<const uint32>(&node, 1)) : Failed(made.Error());
}

Result<void> WriteBranch(ExchangeRigAssembly& assembly) noexcept {
    const auto made = assembly.Add(ControlRigBranchNodeKey);
    if (!made) {
        return Failed(made.Error());
    }

    auto done = assembly.Enter(made.Value());
    done = done ? assembly.Input("Condition", made.Value(), "Condition") : Move(done);
    done = done ? assembly.Exit("True", made.Value(), "True") : Move(done);
    done = done ? assembly.Exit("False", made.Value(), "False") : Move(done);
    return done ? assembly.Exit(CompletedPin, made.Value(), CompletedPin) : Move(done);
}

Result<void> WriteSequence(ExchangeRigAssembly& assembly) noexcept {
    const ExchangeRigSourceNode& node = assembly.Node();
    Array<uint32> outputs(assembly.GetAllocator());
    for (uint32 pin = node.firstPin; pin < node.firstPin + node.pinCount; ++pin) {
        const ExchangeRigSourcePin& source = assembly.Source().Pins()[pin];
        if (source.isExecute && source.direction == ExchangeRigPinDirection::Output) {
            if (auto kept = outputs.TryPushBack(pin); !kept) {
                return kept;
            }
        }
    }

    // 한도를 넘으면 마지막 출력에 다음 Sequence를 잇는다.
    uint32 previous = ExchangeRigNone;
    uint32 next = 0;
    const uint32 total = static_cast<uint32>(outputs.Size());
    do {
        const uint32 left = total - next;
        const uint32 count = left > MaxOutputs ? MaxOutputs : (left == 0 ? 1 : left);
        const auto made = AddCounted(assembly, ControlRigSequenceNodeKey,
                                     GeneratedType<RigPinCountProperties>::Schema(), count);
        if (!made) {
            return Failed(made.Error());
        }

        auto done = previous == ExchangeRigNone
                        ? assembly.Enter(made.Value())
                        : assembly.Draft().Connect(previous, "Then63", made.Value(), "Execute");
        const uint32 used = left > MaxOutputs ? MaxOutputs - 1 : left;
        for (uint32 index = 0; index < used && done; ++index) {
            done = ExitNumbered(assembly, outputs[next + index], ExchangeRigNone, made.Value(),
                                "Then", index);
        }

        if (!done) {
            return done;
        }

        previous = made.Value();
        next += used;
    } while (next < total);

    return Result<void>::Success();
}

// 출력 name은 made의 port다. 칸이 하나인 타입이다. 없는 출력이면 그대로 둔다.
Result<void> OutputPin(ExchangeRigAssembly& assembly, StringView name, uint32 made,
                       StringView port) noexcept {
    const uint32 pin = assembly.FindPin(name);
    ExchangeRigTypeRef type;
    if (pin == ExchangeRigNone ||
        !ExchangeRigTypeRef::Read(assembly.Source().Pins()[pin].json, type)) {
        return Result<void>::Success();
    }

    const auto value = assembly.Value(made, port, type);
    const uint32 cell = value ? value.Value() : 0;
    return value ? assembly.Output(name, Span<const uint32>(&cell, 1)) : Failed(value.Error());
}

Result<void> WriteLoopEnds(ExchangeRigAssembly& assembly, uint32 made) noexcept {
    auto done = assembly.Enter(made);
    done = done ? assembly.Exit(assembly.FindExecutePin(true), ExchangeRigNone, made, "Body")
                : Move(done);
    done = done ? assembly.Exit(CompletedPin, made, CompletedPin) : Move(done);
    done = done ? OutputPin(assembly, "Index", made, "Index") : Move(done);
    return done ? OutputPin(assembly, "Ratio", made, "Ratio") : Move(done);
}

Result<void> WriteForLoop(ExchangeRigAssembly& assembly) noexcept {
    const auto made = assembly.Add(ControlRigForLoopNodeKey);
    if (!made) {
        return Failed(made.Error());
    }

    auto done = WriteLoopEnds(assembly, made.Value());
    return done ? assembly.Input("Count", made.Value(), "Count") : Move(done);
}

// 반복 made가 도는 배열 array의 길이를 출력 Count에 적는다. UE는 길이를 반복에 들어갈 때 잰다.
// 이어진 배열은 그 뒤에 바뀔 수 있다.
Result<void> WriteLoopCount(ExchangeRigAssembly& assembly, uint32 made, StringView array) noexcept {
    const uint32 count = assembly.FindPin("Count");
    if (count == ExchangeRigNone || !assembly.IsRead(count)) {
        return Result<void>::Success();
    }

    const ExchangeRigTypeRef number{"int32", StringView(), false};
    const auto entry = assembly.Draft().Port(made, "Execute");
    const auto length =
        entry ? assembly.Add("Rig.Array.Length") : Result<uint32>::Failure(entry.Error());
    auto value = length ? assembly.Value(length.Value(), "Length", number)
                        : Result<uint32>::Failure(length.Error());
    if (value && assembly.IsLinked(assembly.FindPin(array))) {
        value = assembly.Keep(value.Value(), "Count", number, entry.Value(), true);
    }

    if (!value) {
        return Failed(value.Error());
    }

    const uint32 cell = value.Value();
    auto done = assembly.Input(array, length.Value(), "Values");
    return done ? assembly.Output("Count", Span<const uint32>(&cell, 1)) : Move(done);
}

// 자세의 항목마다 돈다. 끝난 뒤에 읽는 값은 ExchangeRigLoopResults.cpp가 다룬다.
Result<void> WritePoseLoop(ExchangeRigAssembly& assembly) noexcept {
    const auto made = assembly.Add(ControlRigForEachNodeKey);
    const auto parts =
        made ? assembly.Add("Rig.BreakPoseItem") : Result<uint32>::Failure(made.Error());
    if (!parts) {
        return Failed(parts.Error());
    }

    auto done = WriteLoopEnds(assembly, made.Value());
    done = done ? assembly.Input("Pose", made.Value(), "Array") : Move(done);
    done = done ? assembly.Draft().Connect(made.Value(), "Element", parts.Value(), "PoseItem")
                : Move(done);
    done = done ? OutputPin(assembly, "Item", parts.Value(), "Item") : Move(done);
    done = done ? OutputPin(assembly, "GlobalTransform", parts.Value(), "Global") : Move(done);
    done = done ? OutputPin(assembly, "LocalTransform", parts.Value(), "Local") : Move(done);
    done = done ? OutputPin(assembly, "CurveValue", parts.Value(), "CurveValue") : Move(done);
    return done ? WriteLoopCount(assembly, made.Value(), "Pose") : Move(done);
}

// 처음 한 번만 Once로 간다.
Result<void> WriteRunOnce(ExchangeRigAssembly& assembly) noexcept {
    const auto made = assembly.Add(ControlRigBranchNodeKey);
    const auto once = made ? assembly.Add("Rig.Once") : Result<uint32>::Failure(made.Error());
    if (!once) {
        return Failed(once.Error());
    }

    auto done = assembly.Enter(made.Value());
    done = done ? assembly.Draft().Connect(once.Value(), "Result", made.Value(), "Condition")
                : Move(done);
    done = done ? assembly.Exit("Once", made.Value(), "True") : Move(done);
    return done ? assembly.Exit(CompletedPin, made.Value(), CompletedPin) : Move(done);
}

// UE처럼 JustStarted, IsRunning, JustFinished, Completed의 차례로 간다.
Result<void> WriteTimer(ExchangeRigAssembly& assembly) noexcept {
    const auto timer = assembly.Add("Rig.Timer");
    if (!timer) {
        return Failed(timer.Error());
    }

    auto done = Result<void>::Success();
    for (const StringView pin : {StringView("Duration"), StringView("Speed"), StringView("Repeats"),
                                 StringView("Reset")}) {
        done = done ? assembly.Input(pin, timer.Value(), pin) : Move(done);
    }

    uint32 previous = ExchangeRigNone;
    for (const StringView pin :
         {StringView("JustStarted"), StringView("IsRunning"), StringView("JustFinished")}) {
        const auto made =
            done ? assembly.Add(ControlRigBranchNodeKey) : Result<uint32>::Failure(done.Error());
        if (!made) {
            return Failed(made.Error());
        }

        done = previous == ExchangeRigNone
                   ? assembly.Enter(made.Value())
                   : assembly.Draft().Connect(previous, CompletedPin, made.Value(), "Execute");
        done = done ? assembly.Draft().Connect(timer.Value(), pin, made.Value(), "Condition")
                    : Move(done);
        done = done ? assembly.Exit(pin, made.Value(), "True") : Move(done);
        previous = made.Value();
    }

    done = done ? assembly.Exit(CompletedPin, previous, CompletedPin) : Move(done);
    done = done ? OutputPin(assembly, "Time", timer.Value(), "Time") : Move(done);
    return done ? OutputPin(assembly, "Ratio", timer.Value(), "Ratio") : Move(done);
}

Result<void> WriteForEach(ExchangeRigAssembly& assembly) noexcept {
    Array<ExchangeRigTypeRef> cells(assembly.GetAllocator());
    const auto isKnown = assembly.CellsOf("Element", cells);
    if (!isKnown || !isKnown.Value()) {
        return isKnown ? Result<void>::Success() : Failed(isKnown.Error());
    }

    const auto made = assembly.Add(ControlRigForEachNodeKey);
    if (!made) {
        return Failed(made.Error());
    }

    auto done = WriteLoopEnds(assembly, made.Value());
    done = done ? assembly.Input("Array", made.Value(), "Array") : Move(done);
    // 첫 칸은 반복 노드가 내고, 나머지 칸은 그 칸의 배열에서 번호로 꺼낸다. UE는 원소를 바퀴의
    // 첫머리에 통째로 베끼므로, 몸통이 배열을 고칠 수 있으면 나머지 칸도 거기서 담아 둔다.
    const bool keepsCells = cells.Size() > 1 && assembly.BodyChangesValues();
    const auto body = assembly.Draft().Port(made.Value(), "Body");
    if (!body) {
        return Failed(body.Error());
    }

    Array<uint32> values(assembly.GetAllocator());
    for (uint32 cell = 0; cell < cells.Size() && done; ++cell) {
        uint32 giver = made.Value();
        if (cell != 0) {
            const auto item = assembly.Add("Rig.Array.GetAtIndex");
            if (!item) {
                return Failed(item.Error());
            }

            giver = item.Value();
            done = assembly.Input("Array", giver, "Values", cell);
            done =
                done ? assembly.Draft().Connect(made.Value(), "Index", giver, "Index") : Move(done);
        }

        auto value = assembly.Value(giver, cell == 0 ? StringView("Element") : StringView("Result"),
                                    cells[cell]);
        if (value && cell != 0 && keepsCells) {
            value = assembly.Keep(value.Value(), "Element", cells[cell], body.Value(), false);
        }

        if (!value) {
            return Failed(value.Error());
        }

        done = done ? values.TryPushBack(value.Value()) : Move(done);
    }

    done = done ? assembly.Output("Element", values.View()) : Move(done);
    return done ? WriteLoopCount(assembly, made.Value(), "Array") : Move(done);
}

Result<void> WriteBreak(ExchangeRigAssembly& assembly) noexcept {
    const auto made = assembly.Add(ControlRigBreakNodeKey);
    return made ? assembly.Enter(made.Value()) : Failed(made.Error());
}

Result<void> WriteContinue(ExchangeRigAssembly& assembly) noexcept {
    const auto made = assembly.Add(ControlRigContinueNodeKey);
    return made ? assembly.Enter(made.Value()) : Failed(made.Error());
}

// 갈래 하나다. 값이 value면 UE의 Cases[item]으로 간다.
struct Case {
    uint32 item = 0;
    int32 value = 0;
};

// 값마다 견주어 가르는 사슬이다. 첫 Branch의 Completed가 전체의 끝이다.
Result<void> WriteCaseChain(ExchangeRigAssembly& assembly, uint32 pin,
                            Span<const Case> cases) noexcept {
    uint32 previous = ExchangeRigNone;
    for (const Case& item : cases) {
        const auto equal = assembly.Add("Rig.Logic.Equal");
        const auto branch =
            equal ? assembly.Add(ControlRigBranchNodeKey) : Result<uint32>::Failure(equal.Error());
        const auto constant =
            branch ? assembly.Expressions().AddConstantNode(RigPinTypeOf(RigValueType::Int, false))
                   : Result<ExchangeRigPort>::Failure(branch.Error());
        if (!constant) {
            return Failed(constant.Error());
        }

        ControlRigValue number(assembly.GetAllocator());
        auto done = number.numbers.TryPushBack(static_cast<double>(item.value));
        done = done ? assembly.Draft().SetValue(constant.Value(), number) : Move(done);
        done = done ? assembly.Draft().Connect(constant.Value().node, "Result", equal.Value(), "B")
                    : Move(done);
        done = done ? assembly.Input("Index", equal.Value(), "A") : Move(done);
        done = done ? assembly.Draft().Connect(equal.Value(), "Result", branch.Value(), "Condition")
                    : Move(done);
        if (done) {
            done = previous == ExchangeRigNone
                       ? assembly.Enter(branch.Value())
                       : assembly.Draft().Connect(previous, "False", branch.Value(), "Execute");
        }

        done = done && previous == ExchangeRigNone
                   ? assembly.Exit(CompletedPin, branch.Value(), CompletedPin)
                   : Move(done);
        done = done ? assembly.Exit(pin, item.item, branch.Value(), "True") : Move(done);
        if (!done) {
            return done;
        }

        previous = branch.Value();
    }

    return Result<void>::Success();
}

// 값 번호 하나의 스위치다. 이어지지 않은 값과 갈래가 없는 값은 아무것도 하지 않고 Completed로 간다.
Result<void> WriteCases(ExchangeRigAssembly& assembly, uint32 pin,
                        Span<const Case> cases) noexcept {
    int32 last = 0;
    bool fits = true;
    for (const Case& item : cases) {
        fits = fits && item.value >= 0 && item.value < static_cast<int32>(MaxOutputs);
        last = item.value > last ? item.value : last;
    }

    if (!fits) {
        return WriteCaseChain(assembly, pin, cases);
    }

    const auto made = AddCounted(assembly, ControlRigSwitchNodeKey,
                                 GeneratedType<ControlRigSwitchProperties>::Schema(),
                                 static_cast<uint32>(last) + 1);
    if (!made) {
        return Failed(made.Error());
    }

    auto done = assembly.Enter(made.Value());
    done = done ? assembly.Input("Index", made.Value(), "Value") : Move(done);
    for (const Case& item : cases) {
        done = done ? ExitNumbered(assembly, pin, item.item, made.Value(), "Case",
                                   static_cast<uint32>(item.value))
                    : Move(done);
    }

    return done ? assembly.Exit(CompletedPin, made.Value(), CompletedPin) : Move(done);
}

// enumValues가 배열이면 갈래의 번호는 열거자의 차례이고, 아니면 값 자체다.
Result<void> WriteSwitch(ExchangeRigAssembly& assembly, JsonValue enumValues) noexcept {
    const uint32 pin = assembly.FindPin("Cases");
    Array<Case> cases(assembly.GetAllocator());
    if (pin == ExchangeRigNone) {
        return assembly.Fail(Problem::NoMatch, "it does not have the pins of its type");
    }

    Array<uint32> items(assembly.GetAllocator());
    if (auto found = assembly.LinkedExits(pin, items); !found) {
        return found;
    }

    for (const uint32 item : items) {
        Case made{item, static_cast<int32>(item)};
        if (enumValues.IsArray()) {
            if (item >= enumValues.Size() ||
                !ReadInt32(Member(enumValues.At(item), "value"), made.value)) {
                continue;
            }

            // 값이 같은 열거자가 둘이면 UE는 앞의 것으로 간다.
            bool isRepeated = false;
            for (uint32 earlier = 0; earlier < item; ++earlier) {
                int32 value = 0;
                isRepeated =
                    isRepeated || (ReadInt32(Member(enumValues.At(earlier), "value"), value) &&
                                   value == made.value);
            }

            if (isRepeated) {
                continue;
            }
        }

        if (auto kept = cases.TryPushBack(made); !kept) {
            return kept;
        }
    }

    return WriteCases(assembly, pin, cases.View());
}

Result<void> WriteSwitchInt(ExchangeRigAssembly& assembly) noexcept {
    return WriteSwitch(assembly, JsonValue());
}

Result<void> WriteSwitchEnum(ExchangeRigAssembly& assembly) noexcept {
    const uint32 pin = assembly.FindPin("Index");
    ExchangeRigTypeRef type;
    const JsonValue values =
        pin != ExchangeRigNone && ExchangeRigTypeRef::Read(assembly.Source().Pins()[pin].json, type)
            ? assembly.Types().EnumValues(type)
            : JsonValue();
    return values.IsArray()
               ? WriteSwitch(assembly, values)
               : assembly.Fail(Problem::Type, "the values of its enum are not in the bundle");
}

constexpr ExchangeRigRule Rules[] = {
    {"RigUnit_BeginExecution", &WriteEvent},
    {"RigUnit_PreBeginExecution", &WriteEvent},
    {"RigUnit_PostBeginExecution", &WriteEvent},
    {"RigUnit_InteractionExecution", &WriteEvent},
    {"RigUnit_InverseExecution", &WriteEvent},
    {"RigUnit_PrepareForExecution", &WriteEvent},
    {"RigUnit_PostPrepareForExecution", &WriteEvent},
    {"RigUnit_ConnectorExecution", &WriteEvent},
    {"RigVMFunction_UserDefinedEvent", &WriteNamedEvent},
    {"InvokeEntry", &WriteInvokeEntry},
    {"RigVMFunction_ControlFlowBranch", &WriteBranch},
    {"RigVMFunction_Sequence", &WriteSequence},
    {"RigVMFunction_ForLoopCount", &WriteForLoop},
    {"RigVMDispatch_ArrayIterator", &WriteForEach},
    {"RigUnit_PoseLoop", &WritePoseLoop},
    {"RigVMFunction_ControlFlowRunOnce", &WriteRunOnce},
    {"RigVMFunction_ControlFlowTimer", &WriteTimer},
    {"RigVMFunction_BreakFromLoop", &WriteBreak},
    {"RigVMFunction_ContinueLoop", &WriteContinue},
    {"RigVMDispatch_SwitchInt32", &WriteSwitchInt},
    {"RigVMDispatch_SwitchEnum", &WriteSwitchEnum},
};

} // namespace exchange_rig_flow_rules

Span<const ExchangeRigRule> ExchangeRigFlowRules() noexcept {
    return exchange_rig_flow_rules::Rules;
}

} // namespace rocks::exchange_detail
