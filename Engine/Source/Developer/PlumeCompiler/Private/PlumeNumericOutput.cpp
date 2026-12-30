#include "PlumeNumericOutput.h"

#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>

// 수치 출력 타입 규칙이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.5절 공통 순서 4, UE
// FNiagaraTypeDefinition::GetNumericOutputType·IsFloatPrimitive).
namespace rocks::plume_compiler_detail {

namespace {

// UE OrderedNumericTypes다(Largest·Smallest 정렬 순서).
constexpr PlumeTypeId NumericOrderedTypes[] = {
    PlumeTypes::Int,  PlumeTypes::Float, PlumeTypes::Vec2,     PlumeTypes::Vec3,
    PlumeTypes::Vec4, PlumeTypes::Color, PlumeTypes::Position, PlumeTypes::Quat};

int32 NumericOrder(PlumeTypeId type) noexcept {
    for (usize index = 0; index < sizeof(NumericOrderedTypes) / sizeof(NumericOrderedTypes[0]);
         ++index) {
        if (NumericOrderedTypes[index] == type) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

// UE FloatStructs다(Scalar 규칙의 float 쪽 — half는 없다).
constexpr PlumeTypeId NumericFloatStructs[] = {
    PlumeTypes::Float, PlumeTypes::Vec2,     PlumeTypes::Vec3, PlumeTypes::Vec4,
    PlumeTypes::Color, PlumeTypes::Position, PlumeTypes::Quat};

bool NumericIsFloatStruct(PlumeTypeId type) noexcept {
    for (const PlumeTypeId entry : NumericFloatStructs) {
        if (entry == type) {
            return true;
        }
    }

    return false;
}

// UE IntStructs다(Scalar 규칙의 int 쪽 — enum의 GetStruct는 IntStruct라 enum도 여기다, PUD119).
bool NumericIsIntStruct(PlumeTypeId type) noexcept {
    if (type == PlumeTypes::Int) {
        return true;
    }

    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    return layout != nullptr && layout->typeClass == PlumeTypeClass::Enum;
}

// UE IsFloatPrimitive다(FloatStructs와 matrix).
constexpr PlumeTypeId NumericFloatPrimitives[] = {
    PlumeTypes::Float,  PlumeTypes::Vec2,  PlumeTypes::Vec3,     PlumeTypes::Vec4,
    PlumeTypes::Matrix, PlumeTypes::Color, PlumeTypes::Position, PlumeTypes::Quat};

} // namespace

PlumeTypeId PlumeNumericOutputType(Span<const PlumeTypeId> types,
                                   PlumeNumericOutputTypeSelection mode) noexcept {
    if (types.IsEmpty() || mode == PlumeNumericOutputTypeSelection::None ||
        mode == PlumeNumericOutputTypeSelection::Custom) {
        return PlumeTypes::GenericNumeric;
    }

    if (mode == PlumeNumericOutputTypeSelection::Scalar) {
        bool floats = false;
        bool ints = false;
        bool bools = false;
        for (const PlumeTypeId type : types) {
            floats = floats || NumericIsFloatStruct(type);
            ints = ints || NumericIsIntStruct(type);
            bools = bools || type == PlumeTypes::Bool;
        }

        if (floats) {
            return PlumeTypes::Float;
        }

        if (ints) {
            return PlumeTypes::Int;
        }

        if (bools) {
            return PlumeTypes::Bool;
        }
    }

    PlumeTypeId chosen = types[0];
    for (const PlumeTypeId type : types) {
        if (type == PlumeTypes::GenericNumeric) {
            return PlumeTypes::GenericNumeric;
        }

        const int32 order = NumericOrder(type);
        const int32 chosenOrder = NumericOrder(chosen);
        // Largest는 정렬의 끝, 나머지(Smallest·Scalar가 못 정한 경우)는 앞이다(UE).
        const bool later = mode == PlumeNumericOutputTypeSelection::Largest ? order >= chosenOrder
                                                                            : order < chosenOrder;
        if (later) {
            chosen = type;
        }
    }

    return chosen;
}

bool PlumeIsFloatPrimitive(PlumeTypeId type) noexcept {
    for (const PlumeTypeId entry : NumericFloatPrimitives) {
        if (entry == type) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::plume_compiler_detail
