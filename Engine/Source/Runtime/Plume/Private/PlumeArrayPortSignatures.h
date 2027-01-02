#pragma once

#include "PlumeArrayPortNames.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortFunctionFlags.h>
#include <Plume/PlumePortRoles.h>
#include <Plume/PlumePortTargets.h>
#include <Plume/PlumeScriptRole.h>

// 배열 포트 함수 서명 테이블이다(Docs/Design/Plume/09-DataPorts/09.13-Pu8f2ArrayPorts.ko.md
// 9.13.2절 — UE NiagaraDataInterfaceArrayImpl.cpp GetFunctions). 설명 문구는 UE 원문이다. 값 타입
// 글(Plume 타입 이름)마다 테이블 하나를 만든다(정적 저장소 — 서술 재등록 판정이 주소를 본다).
namespace rocks::detail::plume_array_signatures {

namespace names = plume_array_port;

inline constexpr StringView FloatValue = "float";
inline constexpr StringView Vector2Value = "vec2";
inline constexpr StringView VectorValue = "vec3";
inline constexpr StringView PositionValue = "position";
inline constexpr StringView Vector4Value = "vec4";
inline constexpr StringView ColorValue = "color";
inline constexpr StringView QuatValue = "quat";
inline constexpr StringView MatrixValue = "matrix";
inline constexpr StringView IntValue = "int";
inline constexpr StringView BoolValue = "bool";
inline constexpr StringView IdValue = "id";

// UE ModuleUsageBitmask System | Emitter의 단계 bit다(9.12.3절과 같은 변환).
inline constexpr uint32 EmitterAndSystemRoles = PlumePortRoleBit(PlumeScriptRole::EmitterSpawn) |
                                                PlumePortRoleBit(PlumeScriptRole::EmitterUpdate) |
                                                PlumePortRoleBit(PlumeScriptRole::SystemSpawn) |
                                                PlumePortRoleBit(PlumeScriptRole::SystemUpdate);

inline constexpr PlumePortFunctionFlags MutableFlags = PlumePortFunctionFlags::Member |
                                                       PlumePortFunctionFlags::RequiresExecPin |
                                                       PlumePortFunctionFlags::RequiresSerial;

inline constexpr PlumePortArgument LengthOutputs[] = {{"Num", IntValue, {}, {}, {}}};
inline constexpr PlumePortArgument IndexInputs[] = {{"Index", IntValue, {}, {}, {}}};
inline constexpr PlumePortArgument ValidOutputs[] = {{"Valid", BoolValue, {}, {}, {}}};
inline constexpr PlumePortArgument LastIndexOutputs[] = {{"Index", IntValue, {}, {}, {}}};
inline constexpr PlumePortArgument ResizeInputs[] = {{"Num", IntValue, {}, {}, {}}};
inline constexpr PlumePortArgument RemoveLastInputs[] = {
    {"SkipRemove",
     BoolValue,
     {"Plume.ArrayPort.RemoveLastElem.SkipRemove",
      "When enabled will not remove a value from the array, the return value will therefore be "
      "invalid."},
     {},
     {}},
};

constexpr PlumePortArgument AtomicSkip(StringView name, StringView key, StringView text) noexcept {
    return PlumePortArgument{name, BoolValue, {key, text}, {}, {}};
}

inline constexpr PlumePortArgument AtomicAddInputs[] = {
    AtomicSkip("SkipAdd", "Plume.ArrayPort.AtomicAdd.SkipAdd",
               "When enabled will not perform the add operation, the return values will therefore "
               "be invalid."),
    {"Index", IntValue, {}, {}, {}},
    {"Value", IntValue, {}, {}, {}},
};

inline constexpr PlumePortArgument AtomicMinInputs[] = {
    AtomicSkip("SkipMin", "Plume.ArrayPort.AtomicMin.SkipMin",
               "When enabled will not perform the min operation, the return values will therefore "
               "be invalid."),
    {"Index", IntValue, {}, {}, {}},
    {"Value", IntValue, {}, {}, {}},
};

inline constexpr PlumePortArgument AtomicMaxInputs[] = {
    AtomicSkip("SkipMax", "Plume.ArrayPort.AtomicMax.SkipMax",
               "When enabled will not perform the max operation, the return values will therefore "
               "be invalid."),
    {"Index", IntValue, {}, {}, {}},
    {"Value", IntValue, {}, {}, {}},
};

// UE는 출력 설명을 입력 핀에 단다(SetOutputDescription(Sig.Inputs[0], …) — UE 쪽 잘못). Plume은
// 출력에 단다(9.13.2절).
inline constexpr PlumePortArgument AtomicOutputs[] = {
    {"PreviousValue",
     IntValue,
     {"Plume.ArrayPort.Atomic.PreviousValue", "The value before the operation was performed."},
     {},
     {}},
    {"CurrentValue",
     IntValue,
     {"Plume.ArrayPort.Atomic.CurrentValue", "The value after the operation was performed."},
     {},
     {}},
};

// 쓰기 함수는 CPU만이다(GPU 쓰기는 PU9g3b — 08.30절). 읽기 넷은 ReadFunction으로 CPU·GPU다.
constexpr PlumePortFunction Function(StringView name, Span<const PlumePortArgument> inputs,
                                     Span<const PlumePortArgument> outputs,
                                     PlumePortText description, uint32 roles,
                                     PlumePortFunctionFlags flags,
                                     PlumePortTargets targets = PlumePortTargets::Cpu) noexcept {
    return PlumePortFunction{.name = name,
                             .inputs = inputs,
                             .outputs = outputs,
                             .specifiers = {},
                             .description = description,
                             .experimentalMessage = {},
                             .version = names::FunctionVersion,
                             .targets = targets,
                             .roles = roles,
                             .flags = flags,
                             .variadicTypes = {}};
}

// 읽기 함수(Length·IsValidIndex·LastIndex·Get — 08.30.1절)다: 멤버, 역할 0, CPU·GPU.
constexpr PlumePortFunction ReadFunction(StringView name, Span<const PlumePortArgument> inputs,
                                         Span<const PlumePortArgument> outputs,
                                         PlumePortText description) noexcept {
    return Function(name, inputs, outputs, description, 0, PlumePortFunctionFlags::Member,
                    PlumePortTargets::Cpu | PlumePortTargets::Gpu);
}

// Value 타입 글 하나의 서명 테이블이다(원자 함수 없는 열 — Int32는 아래 Int32Functions).
template <const StringView& Value>
struct ArraySignatures {
    static constexpr PlumePortArgument GetOutputs[] = {{"Value", Value, {}, {}, {}}};
    static constexpr PlumePortArgument ResizeAndFillInputs[] = {
        {"Num", IntValue, {}, {}, {}},
        {"FillNewOnly", BoolValue, {}, {}, {}},
        {"Value", Value, {}, {}, {}},
    };
    static constexpr PlumePortArgument SetArrayElemInputs[] = {
        {"SkipSet",
         BoolValue,
         {"Plume.ArrayPort.SetArrayElem.SkipSet", "When enabled will not set the array value."},
         {},
         {}},
        {"Index", IntValue, {}, {}, {}},
        {"Value", Value, {}, {}, {}},
    };
    static constexpr PlumePortArgument AddInputs[] = {
        {"SkipAdd",
         BoolValue,
         {"Plume.ArrayPort.Add.SkipAdd", "When enabled we will not add an element to the array."},
         {},
         {}},
        {"Value", Value, {}, {}, {}},
    };
    static constexpr PlumePortArgument RemoveLastOutputs[] = {
        {"Value", Value, {}, {}, {}},
        {"IsValid",
         BoolValue,
         {"Plume.ArrayPort.RemoveLastElem.IsValid",
          "True if we removed a value from the array, False if no entries or we skipped the "
          "remove."},
         {},
         {}},
    };

    static constexpr PlumePortFunction Base[] = {
        ReadFunction(names::Length, {}, LengthOutputs,
                     {"Plume.ArrayPort.Length", "Gets the number of elements in the array."}),
        ReadFunction(names::IsValidIndex, IndexInputs, ValidOutputs,
                     {"Plume.ArrayPort.IsValidIndex",
                      "Tests to see if the index is valid and exists in the array."}),
        ReadFunction(names::LastIndex, {}, LastIndexOutputs,
                     {"Plume.ArrayPort.LastIndex",
                      "Returns the last valid index in the array, will be -1 if no elements."}),
        ReadFunction(names::Get, IndexInputs, GetOutputs,
                     {"Plume.ArrayPort.Get",
                      "Gets the value from the array at the given zero based index."}),
        Function(names::Clear, {}, {},
                 {"Plume.ArrayPort.Clear", "Clears the array, removing all elements"},
                 EmitterAndSystemRoles, MutableFlags),
        Function(names::Resize, ResizeInputs, {},
                 {"Plume.ArrayPort.Resize",
                  "Resizes the array to the specified size, initializing new elements with the "
                  "default value."},
                 EmitterAndSystemRoles, MutableFlags),
        Function(names::ResizeAndFill, ResizeAndFillInputs, {},
                 {"Plume.ArrayPort.ResizeAndFill",
                  "Resizes the array to the specified size.  Will initialize all elements or only "
                  "the new elements depending on Fill New Only."},
                 EmitterAndSystemRoles, MutableFlags),
        Function(names::SetArrayElem, SetArrayElemInputs, {},
                 {"Plume.ArrayPort.SetArrayElem",
                  "Sets the value at the given zero based index (i.e the first element is 0)."},
                 0, MutableFlags),
        Function(names::Add, AddInputs, {},
                 {"Plume.ArrayPort.Add", "Optionally add a value onto the end of the array."}, 0,
                 MutableFlags),
        Function(names::RemoveLastElem, RemoveLastInputs, RemoveLastOutputs,
                 {"Plume.ArrayPort.RemoveLastElem",
                  "Optionally remove the last element from the array.  Returns the default value "
                  "if no elements are in the array or you skip the remove."},
                 0, MutableFlags),
    };

    static constexpr Span<const PlumePortFunction> Functions() noexcept {
        return Base;
    }
};

// Int32 배열 포트의 열셋이다(UE bSupportsAtomicOps — 기본 열 뒤에 원자 셋).
using IntSignatures = ArraySignatures<IntValue>;

inline constexpr PlumePortFunction Int32Functions[] = {
    IntSignatures::Base[0],
    IntSignatures::Base[1],
    IntSignatures::Base[2],
    IntSignatures::Base[3],
    IntSignatures::Base[4],
    IntSignatures::Base[5],
    IntSignatures::Base[6],
    IntSignatures::Base[7],
    IntSignatures::Base[8],
    IntSignatures::Base[9],
    Function(
        names::AtomicAdd, AtomicAddInputs, AtomicOutputs,
        {"Plume.ArrayPort.AtomicAdd", "Optionally perform an atomic add on the array element."}, 0,
        MutableFlags),
    Function(
        names::AtomicMin, AtomicMinInputs, AtomicOutputs,
        {"Plume.ArrayPort.AtomicMin", "Optionally perform an atomic min on the array element."}, 0,
        MutableFlags),
    Function(
        names::AtomicMax, AtomicMaxInputs, AtomicOutputs,
        {"Plume.ArrayPort.AtomicMax", "Optionally perform an atomic max on the array element."}, 0,
        MutableFlags),
};

static_assert(sizeof(IntSignatures::Base) / sizeof(IntSignatures::Base[0]) == 10,
              "Int32Functions lists every base function");

} // namespace rocks::detail::plume_array_signatures
