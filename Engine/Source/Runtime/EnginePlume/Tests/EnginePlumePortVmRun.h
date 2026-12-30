#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/EnginePlumePorts.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortFunctionFlags.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortRuntime.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>
#include <PlumeVm/PlumeVmDataSetBinding.h>
#include <PlumeVm/PlumeVmExecution.h>
#include <PlumeVm/PlumeVmExternal.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <PlumeVm/PlumeVmProgramBuilder.h>

#include <string.h>

// 엔진 포트 VM 함수 시험의 호출 틀이다(Docs/Design/Plume/09-DataPorts/
// 09.20.10-Pu8g3EditorTestsDecisions.ko.md "함수 golden", 09.21.9-Pu8g4EditorTestsDecisions.ko.md
// 9.21.12절): 포트 서술의 입력·출력 타입대로 성분을 놓은 프로그램 하나로 결합한 함수를 부른다.
// StaticMesh·SkeletalMesh 포트 시험이 같이 쓴다.
namespace rocks::engine_plume_port_vm_test {

// 한 호출의 성분 수 상한이다(SkeletalMesh GetSkinnedTriangleVertexData 입력 2 + 출력 45가
// 가장 크다).
inline constexpr uint32 PortVmMaxComponents = 48;
inline constexpr int32 PortVmTrue = -1;

inline Allocator& PortVmAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

inline uint32 FloatBits(float value) noexcept {
    uint32 bits = 0;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

inline float BitsFloat(uint32 bits) noexcept {
    float value = 0.0f;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

// 포트 portType 서술의 함수 name이다(없으면 null).
inline const PlumePortFunction* PortFunction(StringView portType, StringView name) noexcept {
    plume_hand_test::Need(RegisterEnginePlumePorts().IsOk(),
                          "Plume engine ports were not registered");
    auto type = PlumeTypeRegistry::Find(portType);
    const PlumePortClassDesc* desc = type ? PlumePortRegistry::Find(type.Value()) : nullptr;
    if (desc == nullptr) {
        return nullptr;
    }

    for (const PlumePortFunction& function : desc->functions) {
        if (function.name == name) {
            return &function;
        }
    }

    return nullptr;
}

// 인자 목록의 성분 종류(float이면 참)를 차례로 kinds에 더한다(타입마다 float 칸 → int 칸).
inline bool AppendKinds(Span<const PlumePortArgument> arguments, bool* kinds,
                        uint32& count) noexcept {
    for (const PlumePortArgument& argument : arguments) {
        auto type = PlumeTypeRegistry::Find(argument.type);
        const PlumeTypeLayout* layout = type ? PlumeTypeRegistry::Layout(type.Value()) : nullptr;
        if (layout == nullptr) {
            return false;
        }

        const usize floats = layout->floatOffsets.Size();
        const usize total = floats + layout->int32Offsets.Size();
        for (usize index = 0; index < total; ++index) {
            if (count >= PortVmMaxComponents) {
                return false;
            }

            kinds[count++] = index < floats;
        }
    }

    return true;
}

// 함수 한 번의 결과다: 행마다 출력 성분 bit(행 우선).
struct PortVmResult {
    PortVmResult() noexcept : bits(PortVmAllocator()) {
    }

    float Float(int32 row, uint32 component) const noexcept {
        return BitsFloat(bits[static_cast<usize>(row) * outputs + component]);
    }

    int32 Int(int32 row, uint32 component) const noexcept {
        return static_cast<int32>(bits[static_cast<usize>(row) * outputs + component]);
    }

    Vec3 Vec(int32 row, uint32 first) const noexcept {
        return Vec3(Float(row, first), Float(row, first + 1), Float(row, first + 2));
    }

    Array<uint32> bits;
    uint32 outputs = 0;
    // 외부 함수 호출 명령의 시작 code word 번호다(비결정 난수 Random01의 site).
    uint32 site = 0;
    bool ran = false;
    // VM 실행 오류다(실행이 오류로 끝났을 때만 None이 아니다 — 함수가 돌려준 오류).
    ErrorCode error = ErrorCode::None;
};

// 포트 portType(함수 판 functionVersion)의 runtime으로 인스턴스 데이터 state를 결합한 name 함수를
// rows 행으로 부른다. inputBits는 행 우선 입력 성분 bit다(행마다 서술 입력 성분 수). 서술 flag에
// UsesRandomCounter가 있으면 외부 함수 선언에 카운터 flag를 둔다. 결합·실행이 실패하면 ran이
// 거짓이다.
inline PortVmResult RunPortVm(StringView portType, uint32 functionVersion,
                              const PlumePortRuntime& runtime, void* state, StringView name,
                              Span<const uint32> inputBits, int32 rows = 1) noexcept {
    PortVmResult result;
    const PlumePortFunction* function = PortFunction(portType, name);
    if (function == nullptr) {
        return result;
    }

    bool inputFloat[PortVmMaxComponents] = {};
    bool outputFloat[PortVmMaxComponents] = {};
    uint32 inputs = 0;
    uint32 outputs = 0;
    if (!AppendKinds(function->inputs, inputFloat, inputs) ||
        !AppendKinds(function->outputs, outputFloat, outputs) ||
        inputs + outputs > PortVmMaxComponents ||
        inputBits.Size() != static_cast<usize>(inputs) * static_cast<usize>(rows)) {
        return result;
    }

    PlumePortBindInfo info;
    info.function = name;
    info.functionVersion = functionVersion;
    info.inputCount = inputs;
    info.outputCount = outputs;
    auto bound = runtime.Bind(info, state);
    if (!bound) {
        return result;
    }

    uint16 floatIns = 0;
    uint16 floatOuts = 0;
    for (uint32 index = 0; index < inputs; ++index) {
        floatIns = static_cast<uint16>(floatIns + (inputFloat[index] ? 1 : 0));
    }

    for (uint32 index = 0; index < outputs; ++index) {
        floatOuts = static_cast<uint16>(floatOuts + (outputFloat[index] ? 1 : 0));
    }

    const auto intIns = static_cast<uint16>(inputs - floatIns);
    const auto intOuts = static_cast<uint16>(outputs - floatOuts);
    const bool counter =
        (function->flags & PlumePortFunctionFlags::UsesRandomCounter) != PlumePortFunctionFlags{};
    PlumeVmProgramBuilder builder;
    const uint16 dataSet = builder.AddDataSet({{floatIns, intIns, 0}, {floatOuts, intOuts, 0}});
    const uint16 external =
        builder.AddExternal(0, name, static_cast<uint8>(inputs), static_cast<uint8>(outputs),
                            counter ? PlumeVmExternalUsesRandomCounter : 0);
    const uint16 first = builder.AddRegisters(static_cast<uint16>(inputs + outputs));
    uint16 words[1 + PortVmMaxComponents] = {external};
    uint16 floatIndex = 0;
    uint16 intIndex = 0;
    for (uint32 input = 0; input < inputs; ++input) {
        const auto target = static_cast<uint16>(first + input);
        if (inputFloat[input]) {
            builder.Emit(PlumeVmOp::InputDataFloat, {dataSet, floatIndex, target});
            ++floatIndex;
        } else {
            builder.Emit(PlumeVmOp::InputDataInt32, {dataSet, intIndex, target});
            ++intIndex;
        }

        words[1 + input] = target;
    }

    for (uint32 output = 0; output < outputs; ++output) {
        words[1 + inputs + output] = static_cast<uint16>(first + inputs + output);
    }

    result.site =
        builder.Emit(PlumeVmOp::ExternalFuncCall, Span<const uint16>(words, 1 + inputs + outputs));
    if (outputs > 0) {
        builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(PortVmTrue)});
        floatIndex = 0;
        intIndex = 0;
        for (uint32 output = 0; output < outputs; ++output) {
            const auto source = static_cast<uint16>(first + inputs + output);
            if (outputFloat[output]) {
                builder.Emit(PlumeVmOp::OutputDataFloat, {dataSet, floatIndex, source});
                ++floatIndex;
            } else {
                builder.Emit(PlumeVmOp::OutputDataInt32, {dataSet, intIndex, source});
                ++intIndex;
            }
        }
    }

    builder.Emit(PlumeVmOp::Done, {});
    Array<uint8> bytes(PortVmAllocator());
    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    if (!builder.Finish(bytes) || !PlumeVmProgram::Load(bytes.View(), program, rejection)) {
        return result;
    }

    // 열(성분마다 rows 값)이다. 저장 간격은 한 행 이상이다(0행이면 빈 열의 Data()가 null이라 VM이
    // binding을 거부한다).
    const usize rowCount = static_cast<usize>(rows);
    const usize stride = rowCount > 0 ? rowCount : 1;
    Array<float> floatColumns(PortVmAllocator());
    Array<int32> intColumns(PortVmAllocator());
    Array<float> floatOutColumns(PortVmAllocator());
    Array<int32> intOutColumns(PortVmAllocator());
    if (!floatColumns.TryResize(floatIns * stride) || !intColumns.TryResize(intIns * stride) ||
        !floatOutColumns.TryResize(floatOuts * stride) ||
        !intOutColumns.TryResize(intOuts * stride)) {
        return result;
    }

    for (usize row = 0; row < rowCount; ++row) {
        floatIndex = 0;
        intIndex = 0;
        for (uint32 input = 0; input < inputs; ++input) {
            const uint32 bits = inputBits[row * inputs + input];
            if (inputFloat[input]) {
                floatColumns[floatIndex * stride + row] = BitsFloat(bits);
                ++floatIndex;
            } else {
                intColumns[intIndex * stride + row] = static_cast<int32>(bits);
                ++intIndex;
            }
        }
    }

    const float* floatIn[PortVmMaxComponents] = {};
    const int32* intIn[PortVmMaxComponents] = {};
    float* floatOut[PortVmMaxComponents] = {};
    int32* intOut[PortVmMaxComponents] = {};
    for (usize index = 0; index < floatIns; ++index) {
        floatIn[index] = floatColumns.Data() + index * stride;
    }

    for (usize index = 0; index < intIns; ++index) {
        intIn[index] = intColumns.Data() + index * stride;
    }

    for (usize index = 0; index < floatOuts; ++index) {
        floatOut[index] = floatOutColumns.Data() + index * stride;
    }

    for (usize index = 0; index < intOuts; ++index) {
        intOut[index] = intOutColumns.Data() + index * stride;
    }

    PlumeVmDataSetBinding binding;
    binding.inputFloat = Span<const float* const>(floatIn, floatIns);
    binding.inputInt32 = Span<const int32* const>(intIn, intIns);
    binding.inputRowCount = rows;
    binding.outputFloat = Span<float* const>(floatOut, floatOuts);
    binding.outputInt32 = Span<int32* const>(intOut, intOuts);
    binding.outputCapacity = rows;
    PlumeVmExecuteArgs args;
    args.rowCount = rows;
    args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
    args.externals = Span<const PlumeVmBoundExternal>(&bound.Value(), 1);
    auto ran = ExecutePlumeVm(program, args);
    if (!ran) {
        result.error = ran.Error();
        return result;
    }

    if (outputs > 0 && ran.Value().outputCount[0] != rows) {
        return result;
    }

    if (!result.bits.TryResize(rowCount * outputs)) {
        return result;
    }

    for (usize row = 0; row < rowCount; ++row) {
        floatIndex = 0;
        intIndex = 0;
        for (uint32 output = 0; output < outputs; ++output) {
            if (outputFloat[output]) {
                result.bits[row * outputs + output] =
                    FloatBits(floatOutColumns[floatIndex * stride + row]);
                ++floatIndex;
            } else {
                result.bits[row * outputs + output] =
                    static_cast<uint32>(intOutColumns[intIndex * stride + row]);
                ++intIndex;
            }
        }
    }

    result.outputs = outputs;
    result.ran = true;
    return result;
}

} // namespace rocks::engine_plume_port_vm_test
