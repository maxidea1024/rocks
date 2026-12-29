#include "ControlRigCompilation.h"

#include <ControlRig/RigArray.h>
#include <ControlRig/RigElementKey.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRig/RigValueTraits.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <ControlRigTools/ControlRigValueRecord.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

// 핀과 변수에 적은 값을 프로그램의 상수로 만든다.
namespace rocks {

namespace {

bool HasName(RigValueType type) noexcept {
    return type == RigValueType::Name || type == RigValueType::Element;
}

} // namespace

Result<void> ControlRigCompilation::FillDefault(nodegraph::PinTypeId type,
                                                const RigPinDefault& preset,
                                                ControlRigValue& value) noexcept {
    if (IsRigArrayPinType(type) || !value.numbers.IsEmpty() || !value.names.IsEmpty()) {
        return Result<void>::Success();
    }

    const RigValueType valueType = RigPinValueType(type);
    const uint32 width = RigValueLayoutOf(valueType).numberCount - (HasName(valueType) ? 1 : 0);
    if (auto added = value.numbers.TryAppend(Span<const double>(preset.numbers, width)); !added) {
        return added;
    }

    if (const ControlRigEnum* const source = input_.catalog.PinTypes().Enum(type)) {
        // 0이 없는 열거형의 기본값은 첫 열거자다.
        bool isFound = source->entries.IsEmpty();
        for (const nodegraph::GraphPinEnumEntry& entry : source->entries) {
            isFound = isFound || static_cast<double>(entry.value) == value.numbers[0];
        }

        if (!isFound) {
            value.numbers[0] = static_cast<double>(source->entries[0].value);
        }
    }

    if (!HasName(valueType)) {
        return Result<void>::Success();
    }

    auto name =
        preset.name.IsEmpty() ? Result<Name>::Success(Name()) : names_.TryIntern(preset.name);
    return name ? value.names.TryPushBack(name.Value()) : Result<void>::Failure(name.Error());
}

Result<bool> ControlRigCompilation::IsValueOf(nodegraph::PinTypeId type,
                                              const ControlRigValue& value) noexcept {
    RigArray read(RigPinValueType(type), allocator_);
    if (auto checked =
            ReadControlRigValue(value, RigPinValueType(type), IsRigArrayPinType(type), read);
        !checked) {
        return checked.Error() == ErrorCode::InvalidArgument
                   ? Result<bool>::Success(false)
                   : Result<bool>::Failure(checked.Error());
    }

    const ControlRigEnum* const source = input_.catalog.PinTypes().Enum(type);
    if (source == nullptr || source->entries.IsEmpty()) {
        return Result<bool>::Success(true);
    }

    for (const int32 number : read.Values<int32>()) {
        bool isFound = false;
        for (const nodegraph::GraphPinEnumEntry& entry : source->entries) {
            isFound = isFound || entry.value == number;
        }

        if (!isFound) {
            return Result<bool>::Success(false);
        }
    }

    return Result<bool>::Success(true);
}

Result<bool> ControlRigCompilation::ReadPinValue(uint32 node, uint32 pin,
                                                 ControlRigValue& out) noexcept {
    const RigNodePin& source = PinsOf(node)[pin].pin;
    const nodegraph::PinTypeId type = TypeOf(node, pin);
    auto key = names_.TryIntern(source.key);
    if (!key) {
        return Result<bool>::Failure(key.Error());
    }

    // 문서에 빈 값을 적었으면 노드가 아니라 타입의 기본값이다.
    bool isWritten = false;
    for (const nodegraph::PinValueEntry& entry : nodes_[node].graph->inputDefaults) {
        if (entry.pin != key.Value()) {
            continue;
        }

        isWritten = true;
        if (auto read =
                ReadControlRigValueRecord(entry.value.bytes.View(), names_, allocator_, out);
            !read) {
            return IsControlRigDocumentError(read.Error()) ? Result<bool>::Success(false)
                                                           : Result<bool>::Failure(read.Error());
        }
    }

    // 함수의 핀은 배열의 기본값도 있어 함수가 적은 것을 그대로 읽는다.
    const RigValueType valueType = RigPinValueType(type);
    const bool isFunctionPin =
        IsFlow(node, Kind::CallFunction) || IsFlow(node, Kind::FunctionOutput);
    if (isFunctionPin && !isWritten) {
        if (auto read = ReadFunctionDefault(node, pin, out); !read) {
            return Result<bool>::Failure(read.Error());
        }
    }

    if (auto filled = FillDefault(type,
                                  isWritten || isFunctionPin ? RigPinDefault::Of(valueType)
                                                             : RigPinDefaultAs(source, valueType),
                                  out);
        !filled) {
        return Result<bool>::Failure(filled.Error());
    }

    return IsValueOf(type, out);
}

Result<RigOperand> ControlRigCompilation::PinConstant(uint32 node, uint32 pin) noexcept {
    const nodegraph::PinTypeId type = TypeOf(node, pin);
    ControlRigValue value(allocator_);
    auto isValid = ReadPinValue(node, pin, value);
    if (!isValid) {
        return Result<RigOperand>::Failure(isValid.Error());
    }

    auto key = names_.TryIntern(PinsOf(node)[pin].pin.key);
    if (!key) {
        return Result<RigOperand>::Failure(key.Error());
    }

    if (!isValid.Value()) {
        // 이어진 것에 Float가 없어 정수로 정해진 노드에 소수를 적은 것이다.
        const Span<const double> numbers = value.numbers.View();
        const bool isFraction = PinsOf(node)[pin].pin.kind == RigPinKind::Any &&
                                type == RigPinTypeOf(RigValueType::Int, false) &&
                                numbers.Size() == 1 && math::IsFinite(numbers[0]) &&
                                math::Trunc(numbers[0]) != numbers[0];
        auto reported =
            isFraction
                ? Report(Code::InvalidPinValue, node, key.Value(),
                         "The node computes with Int because no connection is Float. Connect an "
                         "input through To Float to use fractions, and connect the result to an "
                         "Int pin through Round To Int or a similar node")
                : ReportFormat(Code::InvalidPinValue, node, key.Value(),
                               "The value of the pin is not a valid {}", TypeName(type));
        return reported ? DefaultConstant(type) : Result<RigOperand>::Failure(reported.Error());
    }

    if (auto warned = WarnUnknownElements(node, key.Value(), type, value); !warned) {
        return Result<RigOperand>::Failure(warned.Error());
    }

    return AddConstant(type, value);
}

Result<RigOperand> ControlRigCompilation::DefaultConstant(nodegraph::PinTypeId type) noexcept {
    ControlRigValue value(allocator_);
    auto filled = FillDefault(type, RigPinDefault::Of(RigPinValueType(type)), value);
    return filled ? AddConstant(type, value) : Result<RigOperand>::Failure(filled.Error());
}

Result<double> ControlRigCompilation::AddConstantName(Name name) noexcept {
    auto added = nameIndices_.FindOrAdd(name, static_cast<uint32>(constantNames_.Size()));
    if (!added) {
        return Result<double>::Failure(added.Error());
    }

    if (added.Value().outcome == InsertOutcome::Inserted) {
        if (auto pushed = constantNames_.TryPushBack(name); !pushed) {
            return Result<double>::Failure(pushed.Error());
        }
    }

    return Result<double>::Success(static_cast<double>(*added.Value().value));
}

bool ControlRigCompilation::IsSameConstant(const RigProgramConstant& constant,
                                           nodegraph::PinTypeId type,
                                           Span<const double> numbers) const noexcept {
    const usize size =
        static_cast<usize>(constant.count) * RigValueLayoutOf(constant.type).numberCount;
    return constant.type == RigPinValueType(type) && constant.isArray == IsRigArrayPinType(type) &&
           size == numbers.Size() &&
           (size == 0 || platform::MemoryCompare(numbers_.Data() + constant.firstNumber,
                                                 numbers.Data(), size * sizeof(double)) == 0);
}

Result<RigOperand> ControlRigCompilation::AddConstant(nodegraph::PinTypeId type,
                                                      const ControlRigValue& value) noexcept {
    using Added = Result<RigOperand>;
    // 이름은 표의 번호로 적고, 원소마다 수의 뒤에 있다.
    const RigValueType valueType = RigPinValueType(type);
    const uint32 width = RigValueLayoutOf(valueType).numberCount;
    const uint32 plain = width - (HasName(valueType) ? 1 : 0);
    // 자세는 적을 수가 없다. 값 하나는 기본값이고 배열은 비어 있다.
    const usize count = width == 0           ? (IsRigArrayPinType(type) ? 0 : 1)
                        : HasName(valueType) ? value.names.Size()
                                             : value.numbers.Size() / width;
    pendingNumbers_.Clear();
    for (usize index = 0; index < count; ++index) {
        if (auto added = pendingNumbers_.TryAppend(
                Span<const double>(value.numbers.Data() + index * plain, plain));
            !added) {
            return Added::Failure(added.Error());
        }

        if (plain == width) {
            continue;
        }

        auto name = AddConstantName(value.names[index]);
        if (!name) {
            return Added::Failure(name.Error());
        }

        if (auto added = pendingNumbers_.TryPushBack(name.Value()); !added) {
            return Added::Failure(added.Error());
        }
    }

    uint64 key = HashCombine(type, count);
    for (const double number : pendingNumbers_) {
        uint64 bits = 0;
        platform::MemoryCopy(&bits, &number, sizeof(bits));
        key = HashCombine(key, bits);
    }

    const uint32 next = static_cast<uint32>(constants_.Size());
    auto first = constantIndices_.FindOrAdd(key, uint32(next));
    if (!first) {
        return Added::Failure(first.Error());
    }

    uint32 previous = None;
    if (first.Value().outcome == InsertOutcome::AlreadyPresent) {
        for (uint32 index = *first.Value().value; index != None; index = nextConstants_[index]) {
            if (IsSameConstant(constants_[index], type, pendingNumbers_.View())) {
                return Added::Success(RigOperand::Make(RigOperandTable::Constant, index));
            }

            previous = index;
        }
    }

    RigProgramConstant constant;
    constant.type = valueType;
    constant.isArray = IsRigArrayPinType(type);
    constant.count = static_cast<uint32>(count);
    constant.firstNumber = static_cast<uint32>(numbers_.Size());
    if (auto added = numbers_.TryAppend(pendingNumbers_.View()); !added) {
        return Added::Failure(added.Error());
    }

    if (auto added = constants_.TryPushBack(constant); !added) {
        return Added::Failure(added.Error());
    }

    if (auto added = nextConstants_.TryPushBack(uint32(None)); !added) {
        return Added::Failure(added.Error());
    }

    if (previous != None) {
        nextConstants_[previous] = next;
    }

    return Added::Success(RigOperand::Make(RigOperandTable::Constant, next));
}

Result<void> ControlRigCompilation::WarnUnknownElements(uint32 node, Name pin,
                                                        nodegraph::PinTypeId type,
                                                        const ControlRigValue& value) noexcept {
    if (RigPinValueType(type) != RigValueType::Element) {
        return Result<void>::Success();
    }

    // 함수만 있는 rig에는 계층이 없다.
    if (IsChecking() && (input_.hierarchy == nullptr || input_.hierarchy->ElementCount() == 0)) {
        return Result<void>::Success();
    }

    const auto isKnown = [&](const RigElementKey& key) noexcept {
        if (key.name.IsNone()) {
            return true;
        }

        if (key.kind != RigElementKind::Connector) {
            return input_.hierarchy == nullptr ||
                   input_.hierarchy->Find(key) != RigHierarchy::NoElement;
        }

        for (const ControlRigConnector& connector : input_.connectors) {
            if (connector.name == key.name) {
                return true;
            }
        }

        return false;
    };
    for (usize index = 0; index < value.names.Size(); ++index) {
        const RigElementKey key{static_cast<RigElementKind>(value.numbers[index]),
                                value.names[index]};
        if (isKnown(key)) {
            continue;
        }

        auto text = names_.Acquire(key.name);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        // 만들기 이벤트가 더할 수 있어 오류가 아니다.
        StringBuilder<> message(allocator_);
        if (auto built = message.TryAppendFormat("The rig has no {} '{}'",
                                                 key.kind == RigElementKind::Connector ? "connector"
                                                                                       : "element",
                                                 text.Value().View());
            !built) {
            return built;
        }

        if (auto reported = Report(Code::UnknownElement, node, pin, message.View(),
                                   nodegraph::GraphDiagnosticSeverity::Warning);
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
