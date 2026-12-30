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

#include <string.h>

// DebugDrawPort VM 함수를 결합된 그대로 VM 프로그램 하나로 부르는 시험 도우미다(Docs/Design/Plume/
// 09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md 9.19.11절 "함수 golden"). 입력은 데이터셋 열에서
// 읽어 외부 함수(출력 없음, RequiresSerial)에 넘긴다. 성분은 4 byte 비트로 받고 floatMask bit가 선
// 성분은 float 열, 나머지는 int 열이다.
namespace rocks::engine_plume_debug_draw_test {

// 한 호출의 성분 수 상한이다(DrawRectangle 19 + 여유)와 행 수 상한이다.
inline constexpr uint32 DebugDrawVmMaxComponents = 24;
inline constexpr int32 DebugDrawVmMaxRows = 4;
// VM bool 표현이다.
inline constexpr int32 DebugDrawVmTrue = -1;
inline constexpr int32 DebugDrawVmFalse = 0;

inline Allocator& DebugDrawVmAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// 한 호출의 모양이다. rowBits는 행마다 inputCount개 성분 비트(행 차례)다.
struct DebugDrawVmCall {
    StringView function;
    uint32 inputCount = 0;
    uint32 floatMask = 0;
    Span<const uint32> rowBits;
    int32 rows = 1;
};

// call을 bound로 부르는 프로그램을 만들어 돌린다.
inline bool RunDebugDrawVm(const PlumeVmBoundExternal& bound,
                           const DebugDrawVmCall& call) noexcept {
    if (call.inputCount > DebugDrawVmMaxComponents || call.rows < 1 ||
        call.rows > DebugDrawVmMaxRows ||
        call.rowBits.Size() !=
            static_cast<usize>(call.inputCount) * static_cast<usize>(call.rows)) {
        return false;
    }

    float floats[DebugDrawVmMaxComponents][DebugDrawVmMaxRows] = {};
    int32 ints[DebugDrawVmMaxComponents][DebugDrawVmMaxRows] = {};
    const float* floatColumns[DebugDrawVmMaxComponents] = {};
    const int32* intColumns[DebugDrawVmMaxComponents] = {};
    uint16 floatCount = 0;
    uint16 intCount = 0;
    PlumeVmProgramBuilder builder;
    for (uint32 input = 0; input < call.inputCount; ++input) {
        const bool isFloat = (call.floatMask & (1u << input)) != 0;
        for (int32 row = 0; row < call.rows; ++row) {
            const uint32 bits = call.rowBits[static_cast<usize>(row) * call.inputCount + input];
            if (isFloat) {
                memcpy(&floats[floatCount][row], &bits, sizeof(bits));
            } else {
                memcpy(&ints[intCount][row], &bits, sizeof(bits));
            }
        }

        if (isFloat) {
            floatColumns[floatCount] = floats[floatCount];
            ++floatCount;
        } else {
            intColumns[intCount] = ints[intCount];
            ++intCount;
        }
    }

    const uint16 dataSet = builder.AddDataSet({{floatCount, intCount, 0}, {0, 0, 0}});
    const uint16 external = builder.AddExternal(
        0, call.function, static_cast<uint8>(call.inputCount), 0, PlumeVmExternalRequiresSerial);
    const uint16 first = builder.AddRegisters(static_cast<uint16>(call.inputCount));
    uint16 words[1 + DebugDrawVmMaxComponents] = {external};
    uint16 floatIndex = 0;
    uint16 intIndex = 0;
    for (uint32 input = 0; input < call.inputCount; ++input) {
        const uint16 target = static_cast<uint16>(first + input);
        if ((call.floatMask & (1u << input)) != 0) {
            builder.Emit(PlumeVmOp::InputDataFloat, {dataSet, floatIndex, target});
            ++floatIndex;
        } else {
            builder.Emit(PlumeVmOp::InputDataInt32, {dataSet, intIndex, target});
            ++intIndex;
        }

        words[1 + input] = target;
    }

    builder.Emit(PlumeVmOp::ExternalFuncCall, Span<const uint16>(words, 1 + call.inputCount));
    builder.Emit(PlumeVmOp::Done, {});
    Array<uint8> bytes(DebugDrawVmAllocator());
    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    if (!builder.Finish(bytes) || !PlumeVmProgram::Load(bytes.View(), program, rejection)) {
        return false;
    }

    PlumeVmDataSetBinding binding;
    binding.inputFloat = Span<const float* const>(floatColumns, floatCount);
    binding.inputInt32 = Span<const int32* const>(intColumns, intCount);
    binding.inputRowCount = call.rows;
    PlumeVmExecuteArgs args;
    args.rowCount = call.rows;
    args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
    args.externals = Span<const PlumeVmBoundExternal>(&bound, 1);
    return static_cast<bool>(ExecutePlumeVm(program, args));
}

} // namespace rocks::engine_plume_debug_draw_test
