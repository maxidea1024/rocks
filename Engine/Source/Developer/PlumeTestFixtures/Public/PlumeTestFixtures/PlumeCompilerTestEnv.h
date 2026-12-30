#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <PlumeCompiler/PlumeCompiledVmScript.h>
#include <PlumeCompiler/PlumeIrBuilder.h>
#include <PlumeCompiler/PlumeVmBackend.h>
#include <PlumeVm/PlumeVmExecution.h>
#include <PlumeVm/PlumeVmProgram.h>

// PlumeCompiler 시험 공용 도움 함수다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.3절).
// 준비 실패(할당·조립·로드)는 platform::Fatal로 알린다(Need). 시험 대상의 결과를 보는 fixture 안
// 판정은 Expect로 보고한다(06.12.13절 공용 fixture — 그 시험만 실패하고 남은 시험은 계속 돈다).
namespace rocks::plume_compiler_test {

// 시험 공용 시스템 allocator다. 모듈 원본 하나에 둔다(헤더 inline 함수의 static은 공유
// 라이브러리마다 따로 생긴다).
ROCKS_PLUMETESTFIXTURES_API Allocator& TestAllocator() noexcept;

// fixture 안 판정 실패를 받는 함수다(test::RecordFailure와 같은 꼴 — 메시지, 파일, 줄).
using FixtureFailureReporter = void (*)(const char* message, const char* file, int line) noexcept;

// fixture 안 판정 실패 보고 함수를 꽂고 앞 값을 돌려준다(null이면 뺀다). 시험 실행 파일이 시작할
// 때(정적 초기화) TestSupport 실패 기록을 꽂는다. 시험 스레드에서만 바꾼다.
//
// 사용 예(시험 실행 파일 원본 하나):
//   const FixtureFailureReporter previous = SetFixtureFailureReporter(&test::RecordFailure);
ROCKS_PLUMETESTFIXTURES_API FixtureFailureReporter
SetFixtureFailureReporter(FixtureFailureReporter reporter) noexcept;

// 시험 대상의 결과를 보는 fixture 안 판정이다(최적화 전후 비교·환경 해제·읽은 형식 근원 검사).
// condition이 거짓이면 꽂힌 보고 함수에 message·file·line을 넘기고 거짓을 돌려준다(호출자는 그
// 뒤 읽기를 건너뛴다). 꽂힌 함수가 없으면 message로 Fatal이다(조용히 넘어가지 않는다).
//
// 사용 예:
//   if (!Expect(size >= needed, "live constant value is short", __FILE__, __LINE__)) { return; }
ROCKS_PLUMETESTFIXTURES_API bool Expect(bool condition, const char* message, const char* file,
                                        int line) noexcept;

inline void Need(bool condition, const char* message) noexcept {
    if (!condition) {
        platform::Fatal(message);
    }
}

inline uint32 FloatBits(float value) noexcept {
    return platform::BitCast<uint32>(value);
}

// 조립기를 끝내고 백엔드로 옮겨 검증기까지 통과한 결과다.
struct Compiled {
    PlumeCompiledVmScript script;
    PlumeVmProgram program;
};

inline Compiled CompileAndLoad(PlumeIrBuilder& builder) noexcept {
    auto script = builder.Finish();
    Need(static_cast<bool>(script), "Plume IR test script was rejected");
    auto compiled = CompilePlumeIrToVm(script.Value());
    Need(static_cast<bool>(compiled), "Plume VM backend failed");
    Compiled result;
    result.script = Move(compiled.Value());
    PlumeVmLoadRejection rejection;
    Need(static_cast<bool>(
             PlumeVmProgram::Load(result.script.bytecode.View(), result.program, rejection)),
         "Plume VM backend output was rejected by the verifier");
    return result;
}

// 열 하나다(32 bit slot — float·int32 bit 그대로).
using Column = Array<uint32>;

inline Column MakeColumn(usize rows) noexcept {
    Column column(TestAllocator());
    Need(static_cast<bool>(column.TryResize(rows)), "column allocation failed");
    for (usize row = 0; row < rows; ++row) {
        column[row] = 0;
    }

    return column;
}

// half 열 하나다(binary16 bit).
using HalfColumn = Array<uint16>;

inline HalfColumn MakeHalfColumn(usize rows) noexcept {
    HalfColumn column(TestAllocator());
    Need(static_cast<bool>(column.TryResize(rows)), "column allocation failed");
    for (usize row = 0; row < rows; ++row) {
        column[row] = 0;
    }

    return column;
}

// 이벤트 데이터셋 하나의 열이다(08.21.3절 — 쓰기 스크립트는 출력 열, 처리기 읽기는 입력 열).
// inputOffset은 noadvance 입력이 읽는 행(이벤트 행)이다.
struct RunEventSet {
    RunEventSet() noexcept
        : floatIn(TestAllocator()), intIn(TestAllocator()), halfIn(TestAllocator()),
          floatOut(TestAllocator()), intOut(TestAllocator()), halfOut(TestAllocator()) {
    }

    Array<Column> floatIn;
    Array<Column> intIn;
    Array<HalfColumn> halfIn;
    Array<Column> floatOut;
    Array<Column> intOut;
    Array<HalfColumn> halfOut;
    int32 inputOffset = 0;
};

// 데이터셋 0(float·int32·half 열)으로 program을 rows행 실행한다. ids가 있으면 바인딩에 건다.
// program 데이터셋이 둘 이상이면 eventSets가 있으면 데이터셋 1부터 그 열을 묶고(이벤트 —
// eventSets[k − 1]이 데이터셋 k, 열마다 rows행), 없으면 데이터셋 1은 parameterFloatIn·
// parameterIntIn 입력 열만 묶는다(시스템 단계 인스턴스 매개변수 — 08.15.5절).
struct RunData {
    explicit RunData(usize rows) noexcept
        : floatIn(TestAllocator()), intIn(TestAllocator()), halfIn(TestAllocator()),
          floatOut(TestAllocator()), intOut(TestAllocator()), halfOut(TestAllocator()),
          parameterFloatIn(TestAllocator()), parameterIntIn(TestAllocator()),
          eventSets(TestAllocator()), rowCount(rows) {
    }

    Column& AddParameterFloatIn() noexcept {
        Need(static_cast<bool>(parameterFloatIn.TryPushBack(MakeColumn(rowCount))),
             "column failed");
        return parameterFloatIn.Last();
    }

    Column& AddParameterIntIn() noexcept {
        Need(static_cast<bool>(parameterIntIn.TryPushBack(MakeColumn(rowCount))), "column failed");
        return parameterIntIn.Last();
    }

    HalfColumn& AddHalfIn() noexcept {
        Need(static_cast<bool>(halfIn.TryPushBack(MakeHalfColumn(rowCount))), "column failed");
        return halfIn.Last();
    }

    HalfColumn& AddHalfOut() noexcept {
        Need(static_cast<bool>(halfOut.TryPushBack(MakeHalfColumn(rowCount))), "column failed");
        return halfOut.Last();
    }

    Column& AddFloatIn() noexcept {
        Need(static_cast<bool>(floatIn.TryPushBack(MakeColumn(rowCount))), "column failed");
        return floatIn.Last();
    }

    Column& AddIntIn() noexcept {
        Need(static_cast<bool>(intIn.TryPushBack(MakeColumn(rowCount))), "column failed");
        return intIn.Last();
    }

    Column& AddFloatOut() noexcept {
        Need(static_cast<bool>(floatOut.TryPushBack(MakeColumn(rowCount))), "column failed");
        return floatOut.Last();
    }

    Column& AddIntOut() noexcept {
        Need(static_cast<bool>(intOut.TryPushBack(MakeColumn(rowCount))), "column failed");
        return intOut.Last();
    }

    Array<Column> floatIn;
    Array<Column> intIn;
    Array<HalfColumn> halfIn;
    Array<Column> floatOut;
    Array<Column> intOut;
    Array<HalfColumn> halfOut;
    Array<Column> parameterFloatIn;
    Array<Column> parameterIntIn;
    Array<RunEventSet> eventSets;
    usize rowCount;
    Span<const uint32> uniforms;
    Span<const PlumeVmBoundExternal> externals;
    PlumeVmIdTable* ids = nullptr;
    // VM 난수(random·randomi)의 실행 seed다(기본 0 — 실행마다 다른 난수를 보려면 바꾼다).
    uint32 randomSeed = 0;
    // 실행 폭이다(기본 Auto).
    PlumeVmWidth width = PlumeVmWidth::Auto;
};

inline Result<PlumeVmExecutionReport> Run(const PlumeVmProgram& program, RunData& data) noexcept {
    Array<const float*> floatIn(TestAllocator());
    Array<const int32*> intIn(TestAllocator());
    Array<float*> floatOut(TestAllocator());
    Array<int32*> intOut(TestAllocator());
    for (Column& column : data.floatIn) {
        Need(static_cast<bool>(floatIn.TryPushBack(reinterpret_cast<const float*>(column.Data()))),
             "column list failed");
    }

    for (Column& column : data.intIn) {
        Need(static_cast<bool>(intIn.TryPushBack(reinterpret_cast<const int32*>(column.Data()))),
             "column list failed");
    }

    for (Column& column : data.floatOut) {
        Need(static_cast<bool>(floatOut.TryPushBack(reinterpret_cast<float*>(column.Data()))),
             "column list failed");
    }

    for (Column& column : data.intOut) {
        Need(static_cast<bool>(intOut.TryPushBack(reinterpret_cast<int32*>(column.Data()))),
             "column list failed");
    }

    Array<const uint16*> halfIn(TestAllocator());
    Array<uint16*> halfOut(TestAllocator());
    for (HalfColumn& column : data.halfIn) {
        Need(static_cast<bool>(halfIn.TryPushBack(column.Data())), "column list failed");
    }

    for (HalfColumn& column : data.halfOut) {
        Need(static_cast<bool>(halfOut.TryPushBack(column.Data())), "column list failed");
    }

    PlumeVmDataSetBinding binding;
    binding.inputFloat = Span<const float* const>(floatIn.Data(), floatIn.Size());
    binding.inputInt32 = Span<const int32* const>(intIn.Data(), intIn.Size());
    binding.inputHalf = Span<const uint16* const>(halfIn.Data(), halfIn.Size());
    binding.inputRowCount = static_cast<int32>(data.rowCount);
    binding.outputFloat = Span<float* const>(floatOut.Data(), floatOut.Size());
    binding.outputInt32 = Span<int32* const>(intOut.Data(), intOut.Size());
    binding.outputHalf = Span<uint16* const>(halfOut.Data(), halfOut.Size());
    binding.outputCapacity = static_cast<int32>(data.rowCount);
    binding.ids = data.ids;
    Array<const float*> parameterFloatIn(TestAllocator());
    Array<const int32*> parameterIntIn(TestAllocator());
    for (Column& column : data.parameterFloatIn) {
        Need(static_cast<bool>(
                 parameterFloatIn.TryPushBack(reinterpret_cast<const float*>(column.Data()))),
             "column list failed");
    }

    for (Column& column : data.parameterIntIn) {
        Need(static_cast<bool>(
                 parameterIntIn.TryPushBack(reinterpret_cast<const int32*>(column.Data()))),
             "column list failed");
    }

    PlumeVmDataSetBinding bindings[PlumeVmMaxDataSets];
    bindings[0] = binding;
    bindings[1].inputFloat =
        Span<const float* const>(parameterFloatIn.Data(), parameterFloatIn.Size());
    bindings[1].inputInt32 = Span<const int32* const>(parameterIntIn.Data(), parameterIntIn.Size());
    bindings[1].inputRowCount = static_cast<int32>(data.rowCount);
    usize setCount = program.DataSetCount() > 1 ? 2 : 1;
    // 이벤트 데이터셋 열 목록(데이터셋마다 종류 여섯 — 실행이 끝날 때까지 산다)이다.
    Array<Array<const float*>> eventFloatIn(TestAllocator());
    Array<Array<const int32*>> eventIntIn(TestAllocator());
    Array<Array<const uint16*>> eventHalfIn(TestAllocator());
    Array<Array<float*>> eventFloatOut(TestAllocator());
    Array<Array<int32*>> eventIntOut(TestAllocator());
    Array<Array<uint16*>> eventHalfOut(TestAllocator());
    if (!data.eventSets.IsEmpty()) {
        Need(data.eventSets.Size() + 1 <= PlumeVmMaxDataSets, "too many event sets");
        setCount = data.eventSets.Size() + 1;
        for (RunEventSet& set : data.eventSets) {
            Need(eventFloatIn.TryPushBack(Array<const float*>(TestAllocator())).IsOk() &&
                     eventIntIn.TryPushBack(Array<const int32*>(TestAllocator())).IsOk() &&
                     eventHalfIn.TryPushBack(Array<const uint16*>(TestAllocator())).IsOk() &&
                     eventFloatOut.TryPushBack(Array<float*>(TestAllocator())).IsOk() &&
                     eventIntOut.TryPushBack(Array<int32*>(TestAllocator())).IsOk() &&
                     eventHalfOut.TryPushBack(Array<uint16*>(TestAllocator())).IsOk(),
                 "event column list failed");
            for (Column& column : set.floatIn) {
                Need(eventFloatIn.Last()
                         .TryPushBack(reinterpret_cast<const float*>(column.Data()))
                         .IsOk(),
                     "event column list failed");
            }

            for (Column& column : set.intIn) {
                Need(eventIntIn.Last()
                         .TryPushBack(reinterpret_cast<const int32*>(column.Data()))
                         .IsOk(),
                     "event column list failed");
            }

            for (HalfColumn& column : set.halfIn) {
                Need(eventHalfIn.Last().TryPushBack(column.Data()).IsOk(),
                     "event column list failed");
            }

            for (Column& column : set.floatOut) {
                Need(eventFloatOut.Last()
                         .TryPushBack(reinterpret_cast<float*>(column.Data()))
                         .IsOk(),
                     "event column list failed");
            }

            for (Column& column : set.intOut) {
                Need(eventIntOut.Last().TryPushBack(reinterpret_cast<int32*>(column.Data())).IsOk(),
                     "event column list failed");
            }

            for (HalfColumn& column : set.halfOut) {
                Need(eventHalfOut.Last().TryPushBack(column.Data()).IsOk(),
                     "event column list failed");
            }
        }

        for (usize index = 0; index < data.eventSets.Size(); ++index) {
            PlumeVmDataSetBinding& event = bindings[index + 1];
            event = PlumeVmDataSetBinding();
            event.inputFloat =
                Span<const float* const>(eventFloatIn[index].Data(), eventFloatIn[index].Size());
            event.inputInt32 =
                Span<const int32* const>(eventIntIn[index].Data(), eventIntIn[index].Size());
            event.inputHalf =
                Span<const uint16* const>(eventHalfIn[index].Data(), eventHalfIn[index].Size());
            event.inputOffset = data.eventSets[index].inputOffset;
            event.inputRowCount = static_cast<int32>(data.rowCount);
            event.outputFloat =
                Span<float* const>(eventFloatOut[index].Data(), eventFloatOut[index].Size());
            event.outputInt32 =
                Span<int32* const>(eventIntOut[index].Data(), eventIntOut[index].Size());
            event.outputHalf =
                Span<uint16* const>(eventHalfOut[index].Data(), eventHalfOut[index].Size());
            event.outputCapacity = static_cast<int32>(data.rowCount);
        }
    }

    PlumeVmExecuteArgs args;
    args.rowCount = static_cast<int32>(data.rowCount);
    args.uniforms = data.uniforms;
    args.dataSets = Span<const PlumeVmDataSetBinding>(bindings, setCount);
    args.externals = data.externals;
    args.options.width = data.width;
    args.randomSeed = data.randomSeed;
    return ExecutePlumeVm(program, args);
}

// opcode op 명령이 몇 번 있는지 센다.
inline uint32 CountOp(const Compiled& compiled, PlumeVmOp op) noexcept {
    const Span<const uint16> code = compiled.program.Code();
    uint32 count = 0;
    for (uint32 offset : compiled.program.InstructionOffsets()) {
        count += static_cast<PlumeVmOp>(code[offset]) == op ? 1u : 0u;
    }

    return count;
}

// 처음 나오는 opcode op 명령의 시작 code word 번호다(없으면 Fatal).
inline uint32 FindOp(const Compiled& compiled, PlumeVmOp op) noexcept {
    const Span<const uint16> code = compiled.program.Code();
    for (uint32 offset : compiled.program.InstructionOffsets()) {
        if (static_cast<PlumeVmOp>(code[offset]) == op) {
            return offset;
        }
    }

    platform::Fatal("Plume VM test op was not emitted");
    return 0;
}

} // namespace rocks::plume_compiler_test
