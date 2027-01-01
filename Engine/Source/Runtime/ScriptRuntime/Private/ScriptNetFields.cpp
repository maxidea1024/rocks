#include "ScriptClasses.h"

#include <Base/NumericLimits.h>
#include <Platform/Memory.h>

// Sparks 복제 필드(ScriptRuntime 56장 EI7b1)의 엔진 지정자 변환·reload 비교·조회다.
namespace rocks {

namespace detail {

namespace {

// 정수 값 종류면 참이고 부호가 있는지 signedValue에 준다.
bool ScriptNetInteger(ValueKind kind, bool& signedValue) noexcept {
    switch (kind) {
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
        signedValue = true;
        return true;
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
        signedValue = false;
        return true;
    default:
        return false;
    }
}

// float32 필드의 범위 끝을 float가 담는 크기로 옮긴다. verifier가 반올림 한계 미만으로 지키므로
// 넘는 값은 반올림하면 ±FLT_MAX다.
double ScriptNetBound(ValueKind kind, uint64 raw) noexcept {
    const double value = platform::BitCast<double>(raw);
    if (kind != ValueKind::Float32) {
        return value;
    }

    const double limit = static_cast<double>(NumericLimits<float>::Max());
    return value > limit ? limit : (value < -limit ? -limit : value);
}

bool ScriptNetRange(const sparks::BytecodeNetField& net, ValueKind kind,
                    FieldNetMeta& out) noexcept {
    bool signedValue = false;
    out.hasRange = true;
    if (ScriptNetInteger(kind, signedValue)) {
        if (net.rangeKind != (signedValue ? sparks::BytecodeEditNumberKind::Int
                                          : sparks::BytecodeEditNumberKind::UInt)) {
            return false;
        }

        // 부호가 있어도 2의 보수 뺄셈이 폭이다.
        out.integerMinimum = net.min;
        out.integerSpan = net.max - net.min;
        return true;
    }

    if ((kind != ValueKind::Float32 && kind != ValueKind::Float64) ||
        net.rangeKind != sparks::BytecodeEditNumberKind::Float) {
        return false;
    }

    out.realMinimum = ScriptNetBound(kind, net.min);
    out.realMaximum = ScriptNetBound(kind, net.max);
    return out.realMinimum < out.realMaximum;
}

} // namespace

bool MakeScriptNetMeta(const sparks::BytecodeModule& module, const sparks::BytecodeNetField& net,
                       const ValueType& value, const ValueType& element,
                       FieldNetMeta& out) noexcept {
    static_assert(static_cast<uint8>(sparks::BytecodeNetCondition::None) ==
                      static_cast<uint8>(NetFieldCondition::None) &&
                  static_cast<uint8>(sparks::BytecodeNetCondition::OwnerOnly) ==
                      static_cast<uint8>(NetFieldCondition::OwnerOnly) &&
                  static_cast<uint8>(sparks::BytecodeNetCondition::SkipOwner) ==
                      static_cast<uint8>(NetFieldCondition::SkipOwner) &&
                  static_cast<uint8>(sparks::BytecodeNetCondition::InitialOnly) ==
                      static_cast<uint8>(NetFieldCondition::InitialOnly));
    out = FieldNetMeta{};
    out.condition = static_cast<NetFieldCondition>(net.condition);
    out.predicted = (net.flags & sparks::BytecodeNetPredicted) != 0;
    if (net.group != sparks::NoBytecodeIndex) {
        const StringView group = module.String(net.group);
        out.group = Span<const char>(group.Data(), group.ByteCount());
    }

    const bool optional = value.kind == ValueKind::Optional;
    if ((net.flags & sparks::BytecodeNetRange) != 0 &&
        !ScriptNetRange(net, optional ? element.kind : value.kind, out)) {
        return false;
    }

    out.precision = net.precision;
    // 엔진은 Optional 안의 문자열 상한을 원소 상한 칸에서 읽는다.
    out.maxCount = optional ? 0 : net.maxCount;
    out.maxElementBytes = optional ? net.maxCount : net.maxElementBytes;
    return true;
}

bool SameScriptNetField(const sparks::BytecodeModule& leftModule,
                        const sparks::BytecodeNetField* left,
                        const sparks::BytecodeModule& rightModule,
                        const sparks::BytecodeNetField* right) noexcept {
    if (left == nullptr || right == nullptr) {
        return left == right;
    }

    const auto group = [](const sparks::BytecodeModule& module, uint32 text) noexcept {
        return text != sparks::NoBytecodeIndex ? module.String(text) : StringView();
    };
    return left->condition == right->condition && left->flags == right->flags &&
           left->rangeKind == right->rangeKind && left->min == right->min &&
           left->max == right->max &&
           platform::MemoryEquals(&left->precision, &right->precision, sizeof(left->precision)) &&
           left->maxCount == right->maxCount && left->maxElementBytes == right->maxElementBytes &&
           group(leftModule, left->group) == group(rightModule, right->group);
}

} // namespace detail

Span<const ScriptNetField> ScriptRuntime::NetFields(TypeId type) const noexcept {
    for (const UniquePtr<detail::ScriptClassRecord>& record : classes_) {
        if (record->id == type && record->registered) {
            return record->netFields.View();
        }
    }

    return {};
}

} // namespace rocks
