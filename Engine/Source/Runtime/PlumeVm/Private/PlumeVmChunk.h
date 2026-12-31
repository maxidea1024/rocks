#pragma once

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <PlumeVm/PlumeVmExecution.h>

// chunk 하나의 실행 상태와 폭별 kernel 진입점이다(Docs/Design/Plume/07-PlumeVm.ko.md 7.14절). 공개
// API가 아니다. 계산 명령은 폭별 kernel(PlumeVmKernelBody.h)이, 데이터·ID·외부 함수·통계 명령은
// 폭과 무관한 스칼라 코드(PlumeVmChunkOps.cpp)가 맡는다.
namespace rocks::detail {

// 상수 표의 slot 하나는 가장 넓은 lane 폭(8)만큼 같은 값을 펼친 것이다(증분 0으로 읽는다).
inline constexpr uint32 PlumeVmMaxLaneWidth = 8;

struct PlumeVmChunkDataSet {
    const PlumeVmDataSetBinding* binding = nullptr;
    int32 writeBase = 0;       // 이 chunk의 남긴 행 0이 쓰일 출력 열 위치
    int32 keptCount = 0;       // acquireindex가 남긴 행 수
    int32* keptRows = nullptr; // chunkRows 크기, 남긴 행의 chunk 안 행 번호(행 순서)
    // update_id 기록이다(실행 전체 행 수 크기, 실행 안 행 r 자리). 후처리가 행 순서로 훑는다.
    int32* updateIds = nullptr;
    uint8* updateKept = nullptr;
    // acquire_id가 읽는 실행 시작 상태다.
    int32 freeCountAtStart = 0;
    int32 spawnedCountAtStart = 0;
};

struct PlumeVmChunkContext {
    const uint16* code = nullptr;
    Span<const uint32> instructions;
    uint32* registers = nullptr;       // registerCount × stride
    uint32 stride = 0;                 // register 하나의 행 수(chunkRows)
    uint32* discard = nullptr;         // stride 크기, 외부 함수 버림 출력
    const uint32* constants = nullptr; // 상수 slot × PlumeVmMaxLaneWidth
    int32 chunkStart = 0;              // 이 chunk 첫 행의 실행 안 행 번호
    int32 rowCount = 0;                // 유효 행 수
    uint32 laneRows = 0;               // 계산 명령이 도는 행 수(rowCount를 8의 배수로 올림)
    uint32 seed = 0;
    uint32 seedHash = 0; // PlumeVmHash(seed)
    PlumeVmChunkDataSet dataSets[PlumeVmMaxDataSets];
    Span<const PlumeVmBoundExternal> externals;
    int32* randomCounters = nullptr; // 실행 행마다 난수 카운터(UsesRandomCounter일 때만)
    const PlumeVmProgram* program = nullptr;
    bool checkNaN = false;
    bool collectStats = false;
    uint64* statNanoseconds = nullptr;
    PlumeVmNaNReport nan;
    uint32 statDepth = 0;
    uint16 statScopes[PlumeVmMaxStatDepth] = {};
    uint64 statStart[PlumeVmMaxStatDepth] = {};
};

// 피연산자 word가 가리키는 행 0의 주소다. 상수면 펼친 slot(증분 0), register면 열(증분 1)이다.
inline const uint32* PlumeVmOperand(const PlumeVmChunkContext& context, uint16 word) noexcept {
    if ((word & PlumeVmConstantBit) != 0) {
        return context.constants +
               static_cast<usize>(word & ~PlumeVmConstantBit) * PlumeVmMaxLaneWidth;
    }

    return context.registers + static_cast<usize>(word) * context.stride;
}

inline bool PlumeVmIsConstant(uint16 word) noexcept {
    return (word & PlumeVmConstantBit) != 0;
}

inline uint32* PlumeVmRegister(const PlumeVmChunkContext& context, uint16 word) noexcept {
    return context.registers + static_cast<usize>(word) * context.stride;
}

// 계산이 아닌 명령 하나(offset의 opcode)를 실행한다.
ErrorCode RunPlumeVmSharedOp(PlumeVmChunkContext& context, uint32 offset) noexcept;

// 폭별 kernel이다. 명령열 전체를 chunk 하나에 실행한다.
ErrorCode RunPlumeVmChunkScalar(PlumeVmChunkContext& context) noexcept;
#if ROCKS_ARCH_X64
ErrorCode RunPlumeVmChunkSse2(PlumeVmChunkContext& context) noexcept;
ErrorCode RunPlumeVmChunkAvx2(PlumeVmChunkContext& context) noexcept;
#endif
#if ROCKS_ARCH_ARM64
ErrorCode RunPlumeVmChunkNeon(PlumeVmChunkContext& context) noexcept;
#endif

// 정수 나눗셈(UE VVM_SafeIntDivide)과 half 변환이다. lane마다 부르는 스칼라 도움 함수다.
int32 PlumeVmDivideInt(int32 a, int32 b) noexcept;
float PlumeVmHalfToFloat(uint32 slot) noexcept;

// float 계산(+ − × ÷ √)이 NaN을 만들거나 옮길 수 있는 연산이다. 고르기·비교·bit 연산은 입력 bit를
// 그대로 옮겨 아니다.
constexpr bool PlumeVmComputesFloat(PlumeVmOp op) noexcept {
    switch (op) {
    case PlumeVmOp::Rcp:
    case PlumeVmOp::Rsq:
    case PlumeVmOp::Sqrt:
    case PlumeVmOp::Exp:
    case PlumeVmOp::Exp2:
    case PlumeVmOp::Log:
    case PlumeVmOp::Log2:
    case PlumeVmOp::Sin:
    case PlumeVmOp::Cos:
    case PlumeVmOp::Tan:
    case PlumeVmOp::Asin:
    case PlumeVmOp::Acos:
    case PlumeVmOp::Atan:
    case PlumeVmOp::Frac:
    case PlumeVmOp::Noise:
    case PlumeVmOp::Add:
    case PlumeVmOp::Sub:
    case PlumeVmOp::Mul:
    case PlumeVmOp::Div:
    case PlumeVmOp::Atan2:
    case PlumeVmOp::Fmod:
    case PlumeVmOp::Pow:
    case PlumeVmOp::Noise2D:
    case PlumeVmOp::Mad:
    case PlumeVmOp::Lerp:
    case PlumeVmOp::Noise3D:
        return true;
    default:
        return false;
    }
}

// PlumeVmComputesFloat 연산 하나를 lane 하나에 스칼라 식으로 한다. 쓰지 않는 입력은 무시한다.
// NEON 해석기가 결과가 NaN인 lane을 x64와 같은 bit로 다시 구할 때 부른다(7.13절 NaN bit).
uint32 PlumeVmComputeScalar(PlumeVmOp op, uint32 a, uint32 b, uint32 c) noexcept;

} // namespace rocks::detail
