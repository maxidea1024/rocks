#pragma once

#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <PlumeVm/PlumeVmDataSetBinding.h>
#include <PlumeVm/PlumeVmExternal.h>
#include <PlumeVm/PlumeVmProgram.h>

// Plume VM 실행이다(Docs/Design/Plume/07-PlumeVm.ko.md 7.12–7.15절). 프로그램 하나를 rowCount행에
// chunk 단위로 실행한다. 결과(출력 값과 행 순서, 영속 ID, 난수)는 chunk 크기·병렬 여부·SIMD 폭·CPU
// 아키텍처와 무관하게 bit까지 같다(PUD42·PUD46·PUD47·PUD48).
//
// 사용 예:
//   const float* inputs[] = {positionX};
//   float* outputs[] = {newPositionX};
//   PlumeVmDataSetBinding particles;
//   particles.inputFloat = inputs;
//   particles.inputRowCount = count;
//   particles.outputFloat = outputs;
//   particles.outputCapacity = count;
//   PlumeVmExecuteArgs args;
//   args.rowCount = count;
//   args.dataSets = Span<const PlumeVmDataSetBinding>(&particles, 1);
//   args.scheduler = &scheduler; // 없으면 호출 스레드 혼자
//   auto report = ExecutePlumeVm(program, args);
//   if (report) { int32 alive = report.Value().outputCount[0]; }

namespace rocks {

class WorkerScheduler;

// SIMD 폭 선택이다. Auto는 x64에서 AVX2가 있으면 Eight, 없으면 Four(SSE2), Arm64는 Four(NEON), 그
// 밖은 Scalar다. 시험은 폭을 강제해 결과가 같은지 본다.
enum class PlumeVmWidth : uint8 {
    Auto,
    Scalar,
    Four,
    Eight
};

struct PlumeVmExecuteOptions {
    uint32 chunkRows = 128;          // 8의 배수, 8–8192
    uint32 parallelThreshold = 2048; // 행 수가 이 값 이상이고 scheduler가 있으면 병렬
    PlumeVmWidth width = PlumeVmWidth::Auto;
    bool checkNaN = false;     // float·half 출력의 NaN·±∞ 검사(7.15절)
    bool collectStats = false; // stat scope 시간 누적(7.15절)
};

struct PlumeVmExecuteArgs {
    int32 rowCount = 0;
    Span<const uint32> uniforms;                // 호출자 상수 bit, 수 = 프로그램 UniformCount()
    Span<const PlumeVmDataSetBinding> dataSets; // 수 = 프로그램 DataSetCount()
    Span<const PlumeVmBoundExternal> externals; // 수 = 프로그램 ExternalCount(), 함수는 null이 아님
    uint32 randomSeed = 0;
    PlumeVmExecuteOptions options;
    WorkerScheduler* scheduler = nullptr;
    // collectStats면 크기 ≥ StatScopeCount()이고 scope마다 나노초를 더한다.
    Span<uint64> statNanoseconds;
};

// NaN 검사 결과다. 가장 작은 행, 같은 행이면 앞 명령이다.
struct PlumeVmNaNReport {
    bool found = false;
    uint32 site = 0; // 출력 명령의 code word 번호
    uint16 dataSet = 0;
    uint16 component = 0;
    PlumeVmComponentKind kind = PlumeVmComponentKind::Float;
    int32 row = 0; // 실행 안 행 번호
};

struct PlumeVmExecutionReport {
    int32 outputCount[PlumeVmMaxDataSets] = {}; // dataSet마다 남긴 행 수(acquireindex 없으면 0)
    PlumeVmNaNReport nan;
};

// program을 args대로 실행한다. 반환하면 모든 chunk와 후처리(출력 압축·ID 표 갱신)가 끝났다.
// 실패: 바인딩 검사(빈 프로그램·uniform 수·dataSet 수·열 수·입력 행 수·출력 용량·ID 표·외부 함수
// 수와 null·chunkRows·통계 배열)는 InvalidArgument이고 아무것도 쓰지 않는다. 지원하지 않는 폭은
// UnsupportedCapability, update_id의 범위 밖 ID는 CorruptData, free 목록 용량 부족은
// InvalidArgument (둘 다 ID 표를 바꾸기 전에 검사), 외부 함수가 돌려준 오류는 그대로(병렬이면 먼저
// 실패한 chunk), 할당 실패는 OutOfMemory다. 실행 단계 실패 뒤 출력 열 내용은 정해지지 않는다.
// 스레드: 같은 프로그램을 여러 스레드가 동시에 실행해도 된다(바인딩이 겹치지 않으면).
ROCKS_PLUMEVM_API Result<PlumeVmExecutionReport>
ExecutePlumeVm(const PlumeVmProgram& program, const PlumeVmExecuteArgs& args) noexcept;

// 이 장치에서 쓸 수 있는 폭인지다(Auto·Scalar는 항상 참).
ROCKS_PLUMEVM_API bool IsPlumeVmWidthSupported(PlumeVmWidth width) noexcept;

// 7.13절 해시·난수 기준 식이다(GPU 백엔드·외부 함수·시험이 같은 값을 쓴다).
ROCKS_PLUMEVM_API uint32 PlumeVmHash(uint32 value) noexcept;
ROCKS_PLUMEVM_API float PlumeVmRandom01(uint32 seed, uint32 row, uint32 site) noexcept;

} // namespace rocks
