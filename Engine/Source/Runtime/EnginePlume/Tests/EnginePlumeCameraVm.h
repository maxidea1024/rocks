#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringView.h>
#include <PlumeVm/PlumeVmDataSetBinding.h>
#include <PlumeVm/PlumeVmExecution.h>
#include <PlumeVm/PlumeVmExternal.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <PlumeVm/PlumeVmProgramBuilder.h>

// CameraPort VM 함수를 결합된 그대로 VM 프로그램 하나로 부르는 시험 도우미다(Docs/Design/Plume/
// 09-DataPorts/09.18-Pu8g1CameraPort.ko.md 9.18.10절 "함수 golden"). 입력은 데이터셋 열에서 읽어
// 외부 함수에 넘기고, 출력은 행마다 데이터셋 출력 열로 남긴다.
namespace rocks::engine_plume_camera_test {

// 한 호출의 성분 수 상한이다(GetCameraPropertiesCPU/GPU 출력 15 + 여유).
inline constexpr uint32 CameraVmMaxComponents = 16;
// VM bool 표현이다.
inline constexpr int32 CameraVmTrue = -1;
inline constexpr int32 CameraVmFalse = 0;

// 외부 함수 한 번의 모양과 열이다. inputFloat·outputFloat는 성분마다 float인가(아니면 int)이고,
// float·int 열은 각 종류 안의 차례다. 열의 길이는 rows 이상이다.
struct CameraVmCall {
    StringView function;
    Span<const bool> inputFloat;
    Span<const bool> outputFloat;
    Span<const float* const> floatInputs;
    Span<const int32* const> intInputs;
    Span<float* const> floatOutputs;
    Span<int32* const> intOutputs;
    int32 rows = 1;
    uint8 flags = 0;
};

inline Allocator& CameraVmAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// call을 bound로 부르는 프로그램을 만들어 돌린다. 출력이 있으면 행마다 하나씩 남았는지도 본다.
inline bool RunCameraVm(const PlumeVmBoundExternal& bound, const CameraVmCall& call) noexcept {
    const uint32 inputs = static_cast<uint32>(call.inputFloat.Size());
    const uint32 outputs = static_cast<uint32>(call.outputFloat.Size());
    if (inputs + outputs > CameraVmMaxComponents) {
        return false;
    }

    uint16 floatIns = 0;
    for (const bool isFloat : call.inputFloat) {
        floatIns = static_cast<uint16>(floatIns + (isFloat ? 1 : 0));
    }

    uint16 floatOuts = 0;
    for (const bool isFloat : call.outputFloat) {
        floatOuts = static_cast<uint16>(floatOuts + (isFloat ? 1 : 0));
    }

    const uint16 intIns = static_cast<uint16>(inputs - floatIns);
    const uint16 intOuts = static_cast<uint16>(outputs - floatOuts);
    PlumeVmProgramBuilder builder;
    const uint16 dataSet = builder.AddDataSet({{floatIns, intIns, 0}, {floatOuts, intOuts, 0}});
    const uint16 external = builder.AddExternal(0, call.function, static_cast<uint8>(inputs),
                                                static_cast<uint8>(outputs), call.flags);
    const uint16 first = builder.AddRegisters(static_cast<uint16>(inputs + outputs));
    uint16 words[1 + CameraVmMaxComponents] = {external};
    uint16 floatIndex = 0;
    uint16 intIndex = 0;
    for (uint32 input = 0; input < inputs; ++input) {
        const uint16 target = static_cast<uint16>(first + input);
        if (call.inputFloat[input]) {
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

    builder.Emit(PlumeVmOp::ExternalFuncCall, Span<const uint16>(words, 1 + inputs + outputs));
    if (outputs > 0) {
        builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(CameraVmTrue)});
        floatIndex = 0;
        intIndex = 0;
        for (uint32 output = 0; output < outputs; ++output) {
            const uint16 source = static_cast<uint16>(first + inputs + output);
            if (call.outputFloat[output]) {
                builder.Emit(PlumeVmOp::OutputDataFloat, {dataSet, floatIndex, source});
                ++floatIndex;
            } else {
                builder.Emit(PlumeVmOp::OutputDataInt32, {dataSet, intIndex, source});
                ++intIndex;
            }
        }
    }

    builder.Emit(PlumeVmOp::Done, {});
    Array<uint8> bytes(CameraVmAllocator());
    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    if (!builder.Finish(bytes) || !PlumeVmProgram::Load(bytes.View(), program, rejection)) {
        return false;
    }

    PlumeVmDataSetBinding binding;
    binding.inputFloat = call.floatInputs;
    binding.inputInt32 = call.intInputs;
    binding.inputRowCount = call.rows;
    binding.outputFloat = call.floatOutputs;
    binding.outputInt32 = call.intOutputs;
    binding.outputCapacity = call.rows;
    PlumeVmExecuteArgs args;
    args.rowCount = call.rows;
    args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
    args.externals = Span<const PlumeVmBoundExternal>(&bound, 1);
    auto ran = ExecutePlumeVm(program, args);
    return ran && (outputs == 0 || ran.Value().outputCount[0] == call.rows);
}

} // namespace rocks::engine_plume_camera_test
