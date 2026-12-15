#include "PlumeNodePins.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Meta/GeneratedType.h>
#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeGraphPin.generated.h>
#include <PlumeSchema/PlumeOpNodeProperties.generated.h>
#include <PlumeSchema/PlumeOpTable.h>
#include <PlumeSchema/PlumePinListProperties.generated.h>
#include <PlumeSchema/PlumePinType.h>
#include <PlumeSchema/PlumeSelectNodeProperties.generated.h>
#include <PlumeSchema/PlumeStaticSwitchNodeProperties.generated.h>
#include <PlumeSchema/PlumeStaticSwitchType.h>

// 연산·분기 노드의 동적 핀 함수다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.11.3절). 경우
// 이름과 순서는 UE와 같다: 정적 분기 bool은 "true"·"false", Select·If bool은 "True"·"False",
// 단계 선택은 "Particle"·"Emitter"·"System", 대상 선택은 "CPU VM"·"GPU Shader".
namespace rocks::plume_schema_pins {

namespace {

constexpr StringView SwitchBoolCases[] = {"true", "false"};
constexpr StringView SelectBoolCases[] = {"True", "False"};
constexpr StringView UsageCases[] = {"Particle", "Emitter", "System"};
constexpr StringView TargetCases[] = {"CPU VM", "GPU Shader"};
constexpr StringView IntegerCaseNames[] = {
    "0",  "1",  "2",  "3",  "4",  "5",  "6",  "7",  "8",  "9",  "10", "11", "12", "13", "14", "15",
    "16", "17", "18", "19", "20", "21", "22", "23", "24", "25", "26", "27", "28", "29", "30", "31"};

// 정수 경우 수의 하한(UE 정수 분기·Select 최소 2)과 상한(이름 표 크기)이다.
constexpr int64 MinIntegerCases = 2;
constexpr int64 MaxIntegerCases = sizeof(IntegerCaseNames) / sizeof(IntegerCaseNames[0]);

ErrorCode SwitchReadError(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory : ErrorCode::InvalidArgument;
}

// 정수 경우 이름 count개다. 범위 밖이면 InvalidArgument다.
Result<Span<const StringView>> IntegerCases(int64 count) noexcept {
    if (count < MinIntegerCases || count > MaxIntegerCases) {
        return Result<Span<const StringView>>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<Span<const StringView>>::Success(
        Span<const StringView>(IntegerCaseNames, static_cast<usize>(count)));
}

// enum 값 이름을 out에 모은다(선언 순서, 숨긴 값 제외 — UE IsEnumIndexVisible). enum이 아니면
// InvalidArgument다.
Result<void> EnumCases(PlumeTypeId type, Array<StringView>& out) noexcept {
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (layout == nullptr || layout->typeClass != PlumeTypeClass::Enum) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const PlumeEnumValue& value : PlumeTypeRegistry::EnumValues(type)) {
        if (value.hidden) {
            continue;
        }

        if (auto added = out.TryPushBack(value.name); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AddFixedCasePins(const nodegraph::DynamicPinsInput& input,
                              Span<const StringView> cases, nodegraph::PinList& out) noexcept {
    SystemAllocator scratch;
    auto reader =
        OpenNodeProperties(input, scratch, GeneratedType<PlumePinListProperties>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    return AddCasePins(input, reader.Value(), "outputs", cases, out);
}

} // namespace

Result<void> OpNodePins(const nodegraph::DynamicPinsInput& input,
                        nodegraph::PinList& out) noexcept {
    SystemAllocator scratch;
    auto reader =
        OpenNodeProperties(input, scratch, GeneratedType<PlumeOpNodeProperties>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto name = reader.Value().ReadText("op");
    if (!name) {
        return Result<void>::Failure(SwitchReadError(name.Error()));
    }

    // 연산을 아직 고르지 않은 노드는 핀이 없다.
    if (name.Value().IsEmpty()) {
        return Result<void>::Success();
    }

    const PlumeOp* op = FindPlumeOp(name.Value());
    if (op == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const PlumeOpPin& pin : op->inputs) {
        if (auto added = AddPin(input, out, nodegraph::PinDirection::Input, pin.name,
                                PlumePinType(pin.type, pin.isStatic), pin.name);
            !added) {
            return added;
        }
    }

    // 더한 입력은 연산이 허용할 때만이다(UE AddedPins).
    auto added =
        reader.Value().OpenStructArray("addedInputs", GeneratedType<PlumeGraphPin>::Schema());
    if (!added) {
        return Result<void>::Failure(SwitchReadError(added.Error()));
    }

    if (added.Value().Count() > 0 && !op->supportsAddedInputs) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto inputs =
            AddListPins(input, reader.Value(), "addedInputs", nodegraph::PinDirection::Input, out);
        !inputs) {
        return inputs;
    }

    for (const PlumeOpPin& pin : op->outputs) {
        if (auto output = AddPin(input, out, nodegraph::PinDirection::Output, pin.name,
                                 PlumePinType(pin.type, pin.isStatic), pin.name);
            !output) {
            return output;
        }
    }

    return Result<void>::Success();
}

Result<void> StaticSwitchNodePins(const nodegraph::DynamicPinsInput& input,
                                  nodegraph::PinList& out) noexcept {
    SystemAllocator scratch;
    auto reader = OpenNodeProperties(input, scratch,
                                     GeneratedType<PlumeStaticSwitchNodeProperties>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto switchType =
        reader.Value().ReadInteger("switchType", static_cast<int64>(PlumeStaticSwitchType::Bool));
    auto caseCount = reader.Value().ReadInteger("caseCount", MinIntegerCases);
    auto enumName = reader.Value().ReadText("enumType");
    auto exposeAsPin = reader.Value().ReadBool("exposeAsPin", false);
    auto switchConstant = reader.Value().ReadText("switchConstant");
    if (!switchType || !caseCount || !enumName || !exposeAsPin || !switchConstant) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<StringView> enumCases(scratch);
    Span<const StringView> cases;
    PlumeTypeId selector;
    if (switchType.Value() == static_cast<int64>(PlumeStaticSwitchType::Bool)) {
        cases = Span<const StringView>(SwitchBoolCases);
        selector = PlumeTypes::Bool;
    } else if (switchType.Value() == static_cast<int64>(PlumeStaticSwitchType::Integer)) {
        auto integers = IntegerCases(caseCount.Value());
        if (!integers) {
            return Result<void>::Failure(integers.Error());
        }

        cases = integers.Value();
        selector = PlumeTypes::Int;
    } else if (switchType.Value() == static_cast<int64>(PlumeStaticSwitchType::Enum)) {
        auto type = PlumeTypeRegistry::Find(enumName.Value());
        if (!type) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto collected = EnumCases(type.Value(), enumCases); !collected) {
            return collected;
        }

        cases = enumCases.View();
        selector = type.Value();
    } else {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // UE 핀 순서: 경우 입력 → (노출한) 선택자 → 출력.
    if (auto inputs = AddCaseInputPins(input, reader.Value(), "outputs", cases, out); !inputs) {
        return inputs;
    }

    // 컴파일러가 정하는 switch는 선택자 핀이 없다(UE IsSetByPin).
    if (exposeAsPin.Value() && switchConstant.Value().IsEmpty()) {
        if (auto added = AddPin(input, out, nodegraph::PinDirection::Input, SelectorPinName,
                                PlumePinType(selector, true), SelectorPinName);
            !added) {
            return added;
        }
    }

    return AddListPins(input, reader.Value(), "outputs", nodegraph::PinDirection::Output, out);
}

Result<void> SelectNodePins(const nodegraph::DynamicPinsInput& input,
                            nodegraph::PinList& out) noexcept {
    SystemAllocator scratch;
    auto reader =
        OpenNodeProperties(input, scratch, GeneratedType<PlumeSelectNodeProperties>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto selectorName = reader.Value().ReadText("selectorType");
    auto caseCount = reader.Value().ReadInteger("caseCount", MinIntegerCases);
    if (!selectorName || !caseCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 선택자 타입이 비면 int다.
    PlumeTypeId selector = PlumeTypes::Int;
    if (!selectorName.Value().IsEmpty()) {
        auto type = PlumeTypeRegistry::Find(selectorName.Value());
        if (!type) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        selector = type.Value();
    }

    Array<StringView> enumCases(scratch);
    Span<const StringView> cases;
    if (selector == PlumeTypes::Bool) {
        cases = Span<const StringView>(SelectBoolCases);
    } else if (selector == PlumeTypes::Int) {
        auto integers = IntegerCases(caseCount.Value());
        if (!integers) {
            return Result<void>::Failure(integers.Error());
        }

        cases = integers.Value();
    } else {
        if (auto collected = EnumCases(selector, enumCases); !collected) {
            return collected;
        }

        cases = enumCases.View();
    }

    // UE 핀 순서: 경우 입력 → 선택자 → 출력.
    if (auto inputs = AddCaseInputPins(input, reader.Value(), "outputs", cases, out); !inputs) {
        return inputs;
    }

    if (auto added = AddPin(input, out, nodegraph::PinDirection::Input, SelectorPinName,
                            PlumePinType(selector, false), SelectorPinName);
        !added) {
        return added;
    }

    return AddListPins(input, reader.Value(), "outputs", nodegraph::PinDirection::Output, out);
}

Result<void> IfNodePins(const nodegraph::DynamicPinsInput& input,
                        nodegraph::PinList& out) noexcept {
    return AddFixedCasePins(input, Span<const StringView>(SelectBoolCases), out);
}

Result<void> UsageSelectNodePins(const nodegraph::DynamicPinsInput& input,
                                 nodegraph::PinList& out) noexcept {
    return AddFixedCasePins(input, Span<const StringView>(UsageCases), out);
}

Result<void> TargetSelectNodePins(const nodegraph::DynamicPinsInput& input,
                                  nodegraph::PinList& out) noexcept {
    return AddFixedCasePins(input, Span<const StringView>(TargetCases), out);
}

} // namespace rocks::plume_schema_pins
