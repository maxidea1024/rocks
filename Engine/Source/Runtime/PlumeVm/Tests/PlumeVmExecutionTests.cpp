#include "PlumeVmTestSupport.h"

#include <Base/InitializerList.h>

#include <Core/Math/Float16.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Clock.h>
#include <Platform/Process.h>
#include <PlumeVm/PlumeVmAllocatorOverride.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/ProcessProbe.h>

#include <stdio.h>
#include <string.h>

namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

// PU1 실행 시험이다(Docs/Design/Plume/07-PlumeVm.ko.md 7.5·7.6·7.14·7.15절, 22-Testing VM 줄):
// - chunk 크기·폭·병렬 여부와 무관하게 출력 값·행 순서·출력 수·영속 ID 표가 같고, 7.6절 배정 규칙과
// 같다.
// - 외부 함수(입력·상수 입력·버림 출력·난수·인스턴스 데이터·오류·직렬 flag, 행 나누기
// PlumeVmCallRows),
//   half·noadvance 입출력,
//   uniform, NaN 보고(가장 작은 행·앞 명령), 통계, 바인딩 검사 음성,
//   update_id 범위 밖·free 용량 부족, 행 난수 카운터(09.20.6절 — 값, 배열 할당·실패, 선언 없는 사용
//   Fatal).
namespace plume_vm_execution_tests_file {

using namespace rocks;
using namespace rocks::plume_vm_test;

namespace {

// 8의 배수가 아니라 마지막 chunk의 꼬리 lane(ID·압축·acquire_id 0 채우기)도 지난다.
constexpr int32 ParticleRows = 5003;
constexpr float KeepProbability = 0.65f;
constexpr uint32 Seed = 4242;
constexpr int32 FreeIds = 8000;
constexpr int32 TableSize = 16000;

// 입자 갱신(dataSet 0: x·id·h → 남긴 행의 x + r, id, h × 2, 실행 행)과 생성(dataSet 1:
// acquire_id)이다.
struct ParticleProgram {
    PlumeVmProgram program;
    uint32 randomSite = 0;
};

ParticleProgram BuildParticleProgram() noexcept {
    PlumeVmProgramBuilder builder;
    const uint16 particles = builder.AddDataSet({{1, 1, 1}, {1, 2, 1}});
    const uint16 spawn = builder.AddDataSet({{0, 0, 0}, {0, 2, 0}});
    const uint16 x = builder.AddRegister();
    const uint16 id = builder.AddRegister();
    const uint16 h = builder.AddRegister();
    const uint16 r = builder.AddRegister();
    const uint16 keep = builder.AddRegister();
    const uint16 row = builder.AddRegister();
    const uint16 newId = builder.AddRegister();
    const uint16 tag = builder.AddRegister();
    builder.Emit(PlumeVmOp::InputDataFloat, {particles, 0, x});
    builder.Emit(PlumeVmOp::InputDataInt32, {particles, 0, id});
    builder.Emit(PlumeVmOp::InputDataHalf, {particles, 0, h});
    const uint32 site = builder.Emit(PlumeVmOp::Random, {builder.LiteralFloat(1.0f), r});
    builder.Emit(PlumeVmOp::CmpLt, {r, builder.LiteralFloat(KeepProbability), keep});
    builder.Emit(PlumeVmOp::AcquireIndex, {particles, keep});
    builder.Emit(PlumeVmOp::Add, {x, r, x});
    builder.Emit(PlumeVmOp::OutputDataFloat, {particles, 0, x});
    builder.Emit(PlumeVmOp::OutputDataInt32, {particles, 0, id});
    builder.Emit(PlumeVmOp::Mul, {h, builder.LiteralFloat(2.0f), h});
    builder.Emit(PlumeVmOp::OutputDataHalf, {particles, 0, h});
    builder.Emit(PlumeVmOp::ExecIndex, {row});
    builder.Emit(PlumeVmOp::OutputDataInt32, {particles, 1, row});
    builder.Emit(PlumeVmOp::UpdateId, {particles, id});
    builder.Emit(PlumeVmOp::AcquireId, {spawn, newId, tag});
    builder.Emit(PlumeVmOp::AcquireIndex, {spawn, builder.LiteralInt(-1)});
    builder.Emit(PlumeVmOp::OutputDataInt32, {spawn, 0, newId});
    builder.Emit(PlumeVmOp::OutputDataInt32, {spawn, 1, tag});
    builder.Emit(PlumeVmOp::Done, {});
    ParticleProgram result;
    result.program = LoadBuilt(builder);
    result.randomSite = site;
    return result;
}

// 한 번 실행의 입력·출력·ID 표 전체다.
struct ParticleRun {
    float inputX[ParticleRows];
    int32 inputId[ParticleRows];
    uint16 inputHalf[ParticleRows];
    float outX[ParticleRows];
    int32 outId[ParticleRows];
    uint16 outHalf[ParticleRows];
    int32 outRow[ParticleRows];
    int32 spawnId[ParticleRows];
    int32 spawnTag[ParticleRows];
    int32 particleIndex[TableSize];
    int32 particleFree[TableSize];
    int32 particleSpawned[1];
    int32 spawnIndex[1];
    int32 spawnFree[FreeIds];
    int32 spawnSpawned[ParticleRows];
    PlumeVmIdTable particleIds;
    PlumeVmIdTable spawnIds;
    PlumeVmExecutionReport report;
};

void PrepareRun(ParticleRun& run) noexcept {
    for (int32 row = 0; row < ParticleRows; ++row) {
        run.inputX[row] = static_cast<float>(row) * 0.25f;
        // 일부 행은 무효 ID(−1)다(UE HLSL bValid ? ID : −1).
        run.inputId[row] = row % 97 == 0 ? -1 : 3 * row + 1;
        run.inputHalf[row] = Float16::FromFloat(static_cast<float>(row % 300) * 0.5f).bits;
        run.outX[row] = -1.0f;
        run.outId[row] = -7;
        run.outHalf[row] = 0xFFFF;
        run.outRow[row] = -7;
        run.spawnId[row] = -7;
        run.spawnTag[row] = -7;
        run.spawnSpawned[row] = -7;
    }

    for (int32 index = 0; index < TableSize; ++index) {
        run.particleIndex[index] = -5;
        run.particleFree[index] = -5;
    }

    for (int32 index = 0; index < FreeIds; ++index) {
        run.spawnFree[index] = 100000 + index;
    }

    // 앞 실행이 바꾼 count·maxUsedId가 남지 않게 표 전체를 새로 만든다.
    run.particleIds = PlumeVmIdTable{};
    run.spawnIds = PlumeVmIdTable{};
    run.particleIds.idToIndex = Span<int32>(run.particleIndex, TableSize);
    run.particleIds.freeIds = Span<int32>(run.particleFree, TableSize);
    run.particleIds.freeCount = 10;
    run.particleIds.maxUsedId = 5;
    run.spawnIds.idToIndex = Span<int32>(run.spawnIndex, 1);
    run.spawnIds.freeIds = Span<int32>(run.spawnFree, FreeIds);
    run.spawnIds.freeCount = FreeIds;
    run.spawnIds.spawnedIds = Span<int32>(run.spawnSpawned, ParticleRows);
    run.spawnIds.acquireTag = 31;
    run.particleIds.spawnedIds = Span<int32>(run.particleSpawned, 1);
}

struct RunVariant {
    PlumeVmWidth width;
    uint32 chunkRows;
    bool scheduler;
    uint32 parallelThreshold;
};

Result<PlumeVmExecutionReport> ExecuteParticles(const PlumeVmProgram& program, ParticleRun& run,
                                                const RunVariant& variant,
                                                WorkerScheduler* scheduler) noexcept {
    const float* inputFloat[] = {run.inputX};
    const int32* inputInt[] = {run.inputId};
    const uint16* inputHalf[] = {run.inputHalf};
    float* outputFloat[] = {run.outX};
    int32* outputInt[] = {run.outId, run.outRow};
    uint16* outputHalf[] = {run.outHalf};
    int32* spawnOutputs[] = {run.spawnId, run.spawnTag};
    PlumeVmDataSetBinding bindings[2];
    bindings[0].inputFloat = inputFloat;
    bindings[0].inputInt32 = inputInt;
    bindings[0].inputHalf = inputHalf;
    bindings[0].inputRowCount = ParticleRows;
    bindings[0].outputFloat = outputFloat;
    bindings[0].outputInt32 = outputInt;
    bindings[0].outputHalf = outputHalf;
    bindings[0].outputCapacity = ParticleRows;
    bindings[0].ids = &run.particleIds;
    bindings[1].outputInt32 = spawnOutputs;
    bindings[1].outputCapacity = ParticleRows;
    bindings[1].ids = &run.spawnIds;
    PlumeVmExecuteArgs args;
    args.rowCount = ParticleRows;
    args.dataSets = bindings;
    args.randomSeed = Seed;
    args.options.width = variant.width;
    args.options.chunkRows = variant.chunkRows;
    args.options.parallelThreshold = variant.parallelThreshold;
    args.scheduler = variant.scheduler ? scheduler : nullptr;
    return ExecutePlumeVm(program, args);
}

bool SameRun(const ParticleRun& left, const ParticleRun& right) noexcept {
    const int32 kept = left.report.outputCount[0];
    if (kept != right.report.outputCount[0] ||
        left.report.outputCount[1] != right.report.outputCount[1]) {
        return false;
    }

    for (int32 row = 0; row < kept; ++row) {
        if (FloatBits(left.outX[row]) != FloatBits(right.outX[row]) ||
            left.outId[row] != right.outId[row] || left.outHalf[row] != right.outHalf[row] ||
            left.outRow[row] != right.outRow[row]) {
            return false;
        }
    }

    for (int32 row = 0; row < ParticleRows; ++row) {
        if (left.spawnId[row] != right.spawnId[row] || left.spawnTag[row] != right.spawnTag[row] ||
            left.spawnSpawned[row] != right.spawnSpawned[row]) {
            return false;
        }
    }

    for (int32 index = 0; index < TableSize; ++index) {
        if (left.particleIndex[index] != right.particleIndex[index] ||
            left.particleFree[index] != right.particleFree[index]) {
            return false;
        }
    }

    return left.particleIds.freeCount == right.particleIds.freeCount &&
           left.particleIds.maxUsedId == right.particleIds.maxUsedId &&
           left.spawnIds.freeCount == right.spawnIds.freeCount &&
           left.spawnIds.spawnedCount == right.spawnIds.spawnedCount;
}

// 시험용 scheduler다(worker 넷).
struct TestScheduler {
    WorkerScheduler scheduler{TestAllocator()};

    TestScheduler() noexcept {
        WorkerSchedulerConfig config;
        config.workerCount = 4;
        Need(static_cast<bool>(scheduler.Start(config)), "worker scheduler did not start");
    }
};

} // namespace

TEST(PlumeVm_ParticleRunInvariantAcrossChunksWidthsAndParallel) {
    const ParticleProgram particles = BuildParticleProgram();
    TestScheduler workers;
    // 기준: 폭 1, chunk 8, 순서 실행.
    static ParticleRun baseline;
    PrepareRun(baseline);
    const RunVariant reference{PlumeVmWidth::Scalar, 8, false, 0};
    auto ran = ExecuteParticles(particles.program, baseline, reference, &workers.scheduler);
    REQUIRE(static_cast<bool>(ran));
    baseline.report = ran.Value();

    // 7.6·7.12·7.14절 규칙과 직접 대조한다.
    int32 kept = 0;
    int32 freed = 0;
    for (int32 row = 0; row < ParticleRows; ++row) {
        const float r = PlumeVmRandom01(Seed, static_cast<uint32>(row), particles.randomSite);
        const int32 id = baseline.inputId[row];
        if (r < KeepProbability) {
            CHECK(FloatBits(baseline.outX[kept]) == FloatBits(baseline.inputX[row] + r));
            CHECK(baseline.outId[kept] == id);
            CHECK(baseline.outRow[kept] == row);
            CHECK(baseline.outHalf[kept] ==
                  Float16::FromFloat(Float16::FromBits(baseline.inputHalf[row]).ToFloat() * 2.0f)
                      .bits);
            if (id >= 0) {
                CHECK(baseline.particleIndex[id] == kept);
            }

            ++kept;
        } else if (id >= 0) {
            CHECK(baseline.particleIndex[id] == -1);
            CHECK(baseline.particleFree[10 + freed] == id);
            ++freed;
        }

        // 생성: 행 r은 free 목록 끝에서 r번째.
        CHECK(baseline.spawnId[row] == 100000 + FreeIds - 1 - row);
        CHECK(baseline.spawnTag[row] == 31);
        CHECK(baseline.spawnSpawned[row] == baseline.spawnId[row]);
    }

    CHECK(baseline.report.outputCount[0] == kept);
    CHECK(kept > ParticleRows / 2 && kept < ParticleRows * 3 / 4);
    CHECK(baseline.report.outputCount[1] == ParticleRows);
    CHECK(baseline.particleIds.freeCount == 10 + freed);
    CHECK(baseline.spawnIds.freeCount == FreeIds - ParticleRows);
    CHECK(baseline.spawnIds.spawnedCount == ParticleRows);
    CHECK(baseline.particleIds.maxUsedId > 5);
    // 남지 않은 행 자리(출력 수 뒤)는 순서 실행에서 건드리지 않는다.
    CHECK(baseline.outId[kept] == -7);

    const RunVariant variants[] = {
        {PlumeVmWidth::Four, 16, true, 0},   {PlumeVmWidth::Eight, 128, true, 0},
        {PlumeVmWidth::Auto, 8192, true, 0}, {PlumeVmWidth::Auto, 64, true, 2048},
        {PlumeVmWidth::Scalar, 40, true, 0}, {PlumeVmWidth::Auto, 128, false, 0},
        {PlumeVmWidth::Auto, 1024, true, 0},
    };
    for (const RunVariant& variant : variants) {
        if (!IsPlumeVmWidthSupported(variant.width)) {
            continue;
        }

        static ParticleRun run;
        PrepareRun(run);
        auto variantRan = ExecuteParticles(particles.program, run, variant, &workers.scheduler);
        if (!variantRan) {
            printf("PlumeVm particle run failed: width %u chunk %u scheduler %d error %u\n",
                   static_cast<unsigned>(variant.width), variant.chunkRows,
                   variant.scheduler ? 1 : 0, static_cast<unsigned>(variantRan.Error()));
        }

        REQUIRE(static_cast<bool>(variantRan));
        run.report = variantRan.Value();
        const bool same = SameRun(baseline, run);
        if (!same) {
            printf("PlumeVm particle run differs: width %u chunk %u scheduler %d\n",
                   static_cast<unsigned>(variant.width), variant.chunkRows,
                   variant.scheduler ? 1 : 0);
        }

        CHECK(same);
    }
}

namespace {

struct ExternalLog {
    int32 calls = 0;
    int32 startRows[64] = {};
    int32 rowCounts[64] = {};
};

// out0 = in0 + in1, out1 = Random01(row, 1). 호출마다 시작 행·행 수를 적는다(userData가 null이면
// 적지 않는다 — 병렬 호출).
ErrorCode AddAndRandom(const PlumeVmExternalContext& context) noexcept {
    ExternalLog* log = static_cast<ExternalLog*>(context.UserData());
    if (log != nullptr) {
        if (log->calls < 64) {
            log->startRows[log->calls] = context.StartRow();
            log->rowCounts[log->calls] = context.RowCount();
        }

        ++log->calls;
    }

    if (context.InputCount() != 2 || context.OutputCount() != 2) {
        return ErrorCode::NotReady;
    }

    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputFloat(0, row, context.InputFloat(0, row) + context.InputFloat(1, row));
        context.SetOutputFloat(1, row, context.Random01(row, 1));
    }

    return ErrorCode::None;
}

ErrorCode FailFromRow64(const PlumeVmExternalContext& context) noexcept {
    return context.StartRow() >= 64 ? ErrorCode::NotReady : ErrorCode::None;
}

// 단조 시계 값이 바뀔 때까지 돈다(통계 scope가 0보다 큰 시간을 담게 하는 명시 gate).
ErrorCode WaitForClockTick(const PlumeVmExternalContext&) noexcept {
    const uint64 start = platform::MonotonicNanoseconds();
    while (platform::MonotonicNanoseconds() == start) {
    }

    return ErrorCode::None;
}

// 입력이 양수인 행만 out0 = 2 × in0을 쓴다(나머지 행은 쓰지 않는다).
ErrorCode DoublePositiveOnly(const PlumeVmExternalContext& context) noexcept {
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const float value = context.InputFloat(0, row);
        if (value > 0.0f) {
            context.SetOutputFloat(0, row, value * 2.0f);
        }
    }

    return ErrorCode::None;
}

struct ExternalProgram {
    PlumeVmProgram program;
    uint32 site = 0;
};

ExternalProgram BuildExternalProgram(uint8 flags, bool discardSecond) noexcept {
    PlumeVmProgramBuilder builder;
    const uint16 dataSet = builder.AddDataSet({{1, 0, 0}, {2, 0, 0}});
    const uint16 function = builder.AddExternal(3, "AddAndRandom", 2, 2, flags);
    const uint16 x = builder.AddRegister();
    const uint16 sum = builder.AddRegister();
    const uint16 random = builder.AddRegister();
    builder.Emit(PlumeVmOp::InputDataFloat, {dataSet, 0, x});
    const uint32 site =
        builder.Emit(PlumeVmOp::ExternalFuncCall, {function, x, builder.LiteralFloat(10.0f), sum,
                                                   discardSecond ? PlumeVmDiscardOperand : random});
    builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(-1)});
    builder.Emit(PlumeVmOp::OutputDataFloat, {dataSet, 0, sum});
    builder.Emit(PlumeVmOp::OutputDataFloat, {dataSet, 1, discardSecond ? sum : random});
    builder.Emit(PlumeVmOp::Done, {});
    ExternalProgram result;
    result.program = LoadBuilt(builder);
    result.site = site;
    return result;
}

} // namespace

TEST(PlumeVm_ExternalFunctionsSeeChunkRowsAndConstants) {
    constexpr int32 Rows = 300;
    float input[Rows];
    for (int32 row = 0; row < Rows; ++row) {
        input[row] = static_cast<float>(row);
    }

    TestScheduler workers;
    for (const bool discard : {false, true}) {
        // 직렬 flag가 있으면 scheduler가 있어도 chunk 순서로 한 스레드에서 부른다.
        const ExternalProgram external =
            BuildExternalProgram(PlumeVmExternalRequiresSerial, discard);
        CHECK(external.program.RequiresSerial());
        ExternalLog log;
        float sums[Rows];
        float randoms[Rows];
        const float* inputs[] = {input};
        float* outputs[] = {sums, randoms};
        PlumeVmDataSetBinding binding;
        binding.inputFloat = inputs;
        binding.inputRowCount = Rows;
        binding.outputFloat = outputs;
        binding.outputCapacity = Rows;
        const PlumeVmBoundExternal bound[] = {{&AddAndRandom, &log}};
        PlumeVmExecuteArgs args;
        args.rowCount = Rows;
        args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
        args.externals = bound;
        args.randomSeed = 9;
        args.options.chunkRows = 64;
        args.options.parallelThreshold = 0;
        args.scheduler = &workers.scheduler;
        auto ran = ExecutePlumeVm(external.program, args);
        REQUIRE(static_cast<bool>(ran));
        CHECK(ran.Value().outputCount[0] == Rows);
        REQUIRE(log.calls == 5);
        for (int32 call = 0; call < 5; ++call) {
            CHECK(log.startRows[call] == call * 64);
            CHECK(log.rowCounts[call] == (call < 4 ? 64 : Rows - 256));
        }

        for (int32 row = 0; row < Rows; ++row) {
            CHECK(sums[row] == input[row] + 10.0f);
            if (!discard) {
                CHECK(FloatBits(randoms[row]) ==
                      FloatBits(PlumeVmRandom01(9, static_cast<uint32>(row),
                                                external.site + (1u << 20))));
            }
        }
    }

    // 함수 오류는 실행 오류다(병렬이면 먼저 실패한 chunk의 오류).
    const ExternalProgram failing = BuildExternalProgram(0, false);
    for (const bool parallel : {false, true}) {
        float sums[Rows];
        float randoms[Rows];
        const float* inputs[] = {input};
        float* outputs[] = {sums, randoms};
        PlumeVmDataSetBinding binding;
        binding.inputFloat = inputs;
        binding.inputRowCount = Rows;
        binding.outputFloat = outputs;
        binding.outputCapacity = Rows;
        const PlumeVmBoundExternal bound[] = {{&FailFromRow64, nullptr}};
        PlumeVmExecuteArgs args;
        args.rowCount = Rows;
        args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
        args.externals = bound;
        args.options.chunkRows = 64;
        args.options.parallelThreshold = 0;
        args.scheduler = parallel ? &workers.scheduler : nullptr;
        auto ran = ExecutePlumeVm(failing.program, args);
        REQUIRE(!ran);
        CHECK(ran.Error() == ErrorCode::NotReady);
    }
}

namespace {

// 행 나누기 감싸기 함수의 상태다. 짝수 행은 logs[0], 홀수 행은 logs[1]로 부르고(행마다 다른 결합),
// 범위 밖·null 함수 호출의 결과를 적는다.
struct SplitRows {
    ExternalLog* logs[2] = {};
    int32 splitAt = 0;
    ErrorCode pastEnd = ErrorCode::None;
    ErrorCode negative = ErrorCode::None;
    ErrorCode empty = ErrorCode::None;
    ErrorCode nullFunction = ErrorCode::None;
};

// 행마다 한 번씩 PlumeVmCallRows로 AddAndRandom을 부른다(시스템 스크립트 인스턴스별 결합과 같은
// 꼴).
ErrorCode CallEachRow(const PlumeVmExternalContext& context) noexcept {
    SplitRows& split = *static_cast<SplitRows*>(context.UserData());
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const PlumeVmBoundExternal bound = {&AddAndRandom, split.logs[row % 2]};
        if (ErrorCode error = PlumeVmCallRows(context, row, 1, bound); error != ErrorCode::None) {
            return error;
        }
    }

    // 결과 칸은 직렬 실행에서만 적는다(병렬이면 log가 null — 쓰기가 겹친다).
    if (split.logs[0] == nullptr) {
        return ErrorCode::None;
    }

    const PlumeVmBoundExternal bound = {&AddAndRandom, split.logs[0]};
    split.pastEnd = PlumeVmCallRows(context, context.RowCount(), 1, bound);
    split.negative = PlumeVmCallRows(context, -1, 1, bound);
    split.empty = PlumeVmCallRows(context, 0, 0, bound);
    split.nullFunction = PlumeVmCallRows(context, 0, 1, PlumeVmBoundExternal{nullptr, nullptr});
    return ErrorCode::None;
}

// chunk를 [0, splitAt)·[splitAt, 끝) 두 조각으로 부른다(조각이 chunk보다 크면 한 조각).
ErrorCode CallTwoPieces(const PlumeVmExternalContext& context) noexcept {
    SplitRows& split = *static_cast<SplitRows*>(context.UserData());
    const int32 at = split.splitAt < context.RowCount() ? split.splitAt : context.RowCount();
    const PlumeVmBoundExternal bound = {&AddAndRandom, split.logs[0]};
    if (at > 0) {
        if (ErrorCode error = PlumeVmCallRows(context, 0, at, bound); error != ErrorCode::None) {
            return error;
        }
    }

    if (at < context.RowCount()) {
        return PlumeVmCallRows(context, at, context.RowCount() - at, bound);
    }

    return ErrorCode::None;
}

} // namespace

namespace {

// 행마다 행 난수 카운터를 하나 받아 int 출력에 쓴다(UE Context.GetRandCounters()[row]++).
ErrorCode TakeCounter(const PlumeVmExternalContext& context) noexcept {
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(0, row, context.NextRandomCounter(row));
    }

    return ErrorCode::None;
}

// 행마다 PlumeVmCallRows로 TakeCounter를 부른다(나눈 호출도 같은 실행 행 카운터를 쓴다).
ErrorCode TakeCounterEachRow(const PlumeVmExternalContext& context) noexcept {
    for (int32 row = 0; row < context.RowCount(); ++row) {
        if (ErrorCode error = PlumeVmCallRows(context, row, 1, {&TakeCounter, nullptr});
            error != ErrorCode::None) {
            return error;
        }
    }

    return ErrorCode::None;
}

// 행마다 0을 쓴다(카운터를 쓰지 않는 같은 꼴의 함수).
ErrorCode WriteZero(const PlumeVmExternalContext& context) noexcept {
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(0, row, 0);
    }

    return ErrorCode::None;
}

// 카운터 함수 호출 셋(같은 함수 두 자리 + 행 나누기 함수 한 자리)의 결과를 int 출력 셋에 쓴다.
// flags는 두 함수 선언의 flag다(기본은 카운터 사용).
PlumeVmProgram BuildCounterProgram(uint8 flags = PlumeVmExternalUsesRandomCounter) noexcept {
    PlumeVmProgramBuilder builder;
    const uint16 dataSet = builder.AddDataSet({{0, 0, 0}, {0, 3, 0}});
    const uint16 take = builder.AddExternal(0, "TakeCounter", 0, 1, flags);
    const uint16 takeRows = builder.AddExternal(1, "TakeCounterEachRow", 0, 1, flags);
    const uint16 first = builder.AddRegister();
    const uint16 second = builder.AddRegister();
    const uint16 third = builder.AddRegister();
    builder.Emit(PlumeVmOp::ExternalFuncCall, {take, first});
    builder.Emit(PlumeVmOp::ExternalFuncCall, {take, second});
    builder.Emit(PlumeVmOp::ExternalFuncCall, {takeRows, third});
    builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(-1)});
    builder.Emit(PlumeVmOp::OutputDataInt32, {dataSet, 0, first});
    builder.Emit(PlumeVmOp::OutputDataInt32, {dataSet, 1, second});
    builder.Emit(PlumeVmOp::OutputDataInt32, {dataSet, 2, third});
    builder.Emit(PlumeVmOp::Done, {});
    return LoadBuilt(builder);
}

constexpr int32 CounterRows = 300;

// 카운터 프로그램을 호출 스레드 혼자(scheduler 없음) 실행한다.
Result<PlumeVmExecutionReport> RunCounterProgram(const PlumeVmProgram& program,
                                                 bool takeCounter) noexcept {
    static int32 first[CounterRows];
    static int32 second[CounterRows];
    static int32 third[CounterRows];
    int32* outputs[] = {first, second, third};
    PlumeVmDataSetBinding binding;
    binding.outputInt32 = outputs;
    binding.outputCapacity = CounterRows;
    const PlumeVmBoundExternal taking[] = {{&TakeCounter, nullptr}, {&TakeCounterEachRow, nullptr}};
    const PlumeVmBoundExternal zero[] = {{&WriteZero, nullptr}, {&WriteZero, nullptr}};
    PlumeVmExecuteArgs args;
    args.rowCount = CounterRows;
    args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
    args.externals = takeCounter ? Span<const PlumeVmBoundExternal>(taking)
                                 : Span<const PlumeVmBoundExternal>(zero);
    args.options.chunkRows = 64;
    return ExecutePlumeVm(program, args);
}

// 카운터를 선언하지 않은 프로그램에서 카운터를 쓰는 함수를 부른다(Fatal이어야 한다).
int CounterUndeclaredProbe(int, const char* const*) noexcept {
    const PlumeVmProgram program = BuildCounterProgram(0);
    (void)RunCounterProgram(program, true);
    return 0;
}

const bool CounterProbeRegistered =
    rocks::test::RegisterProcessProbe("plume-vm-counter", &CounterUndeclaredProbe);

// probe를 자식 프로세스로 돌려 정상 종료가 아니고 stderr에 message가 있는지 본다.
bool CounterProbeFails(const char* message) noexcept {
    char executable[4096];
    usize executableBytes = 0;
    if (!platform::GetExecutablePath(executable, sizeof(executable), executableBytes)) {
        return false;
    }

    const platform::ProcessArgument arguments[] = {{"--process-probe", 15},
                                                   {"plume-vm-counter", 16}};
    platform::ProcessStartInfo info;
    info.executable = executable;
    info.executableBytes = executableBytes;
    info.arguments = arguments;
    info.argumentCount = 2;
    info.output = platform::ProcessStreamMode::Null;
    info.error = platform::ProcessStreamMode::Pipe;
    static char error[4096];
    platform::ProcessRunOptions options;
    options.error = error;
    options.errorCapacity = sizeof(error) - 1;
    const platform::ProcessRunResult run = platform::RunProcess(info, options);
    if (!run.status || run.timedOut) {
        return false;
    }

    error[run.errorBytes < sizeof(error) ? run.errorBytes : sizeof(error) - 1] = '\0';
    const bool abnormal = run.exit.kind != platform::ProcessExitKind::Exited || run.exit.code != 0;
    return abnormal && strstr(error, message) != nullptr;
}

} // namespace

// 행 난수 카운터 배열(9.20.6절): 카운터를 선언한 프로그램만 행 수만큼 배열을 하나 더 할당하고(선언
// 없는 같은 꼴 프로그램보다 할당이 정확히 하나 많다), 실행 계획의 어느 할당이 실패해도
// OutOfMemory다.
TEST(PlumeVm_RowRandomCounterAllocation) {
    const PlumeVmProgram counted = BuildCounterProgram();
    const PlumeVmProgram plain = BuildCounterProgram(0);
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    ScopedPlumeVmAllocatorOverride scope(allocator);
    REQUIRE(static_cast<bool>(RunCounterProgram(plain, false)));
    const uint64 plainAttempts = allocator.Attempts();
    allocator.DisableFailure();
    REQUIRE(static_cast<bool>(RunCounterProgram(counted, true)));
    const uint64 countedAttempts = allocator.Attempts();
    CHECK(countedAttempts == plainAttempts + 1);
    for (uint64 attempt = 1; attempt <= countedAttempts; ++attempt) {
        allocator.FailOnAttempt(attempt);
        auto ran = RunCounterProgram(counted, true);
        CHECK(!ran && ran.Error() == ErrorCode::OutOfMemory);
    }

    allocator.DisableFailure();
    CHECK(static_cast<bool>(RunCounterProgram(counted, true)));
}

// 카운터를 선언하지 않은 함수가 카운터를 쓰면 배열이 없으므로 Fatal이다(조용히 0을 주지 않는다).
TEST(PlumeVm_RowRandomCounterUndeclaredIsFatal) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(CounterProbeRegistered);
    CHECK(CounterProbeFails("used the row random counter without declaring"));
}

// 행 난수 카운터(Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.6절): 실행마다
// 행마다 0에서 시작하고, 같은 행에서 부를 때마다(같은 함수 다른 자리·다른 함수·PlumeVmCallRows로
// 나눈 호출) 하나씩 는다. chunk 크기·병렬과 무관하다(실행 행 번호로 센다 — PUD344). flag가 없는
// 프로그램은 카운터를 쓰지 않는다.
TEST(PlumeVm_RowRandomCounter) {
    constexpr int32 Rows = CounterRows;
    const PlumeVmProgram program = BuildCounterProgram();
    CHECK(program.UsesRandomCounter());
    CHECK(!program.RequiresSerial());
    CHECK(!BuildExternalProgram(0, false).program.UsesRandomCounter());
    TestScheduler workers;
    for (const uint32 chunkRows : {64u, 1024u}) {
        for (const bool parallel : {false, true}) {
            // 두 번 돌려 카운터가 실행마다 다시 0에서 시작하는지 본다.
            for (int32 run = 0; run < 2; ++run) {
                int32 first[Rows];
                int32 second[Rows];
                int32 third[Rows];
                int32* outputs[] = {first, second, third};
                PlumeVmDataSetBinding binding;
                binding.outputInt32 = outputs;
                binding.outputCapacity = Rows;
                const PlumeVmBoundExternal bound[] = {{&TakeCounter, nullptr},
                                                      {&TakeCounterEachRow, nullptr}};
                PlumeVmExecuteArgs args;
                args.rowCount = Rows;
                args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
                args.externals = bound;
                args.options.chunkRows = chunkRows;
                args.options.parallelThreshold = 0;
                args.scheduler = parallel ? &workers.scheduler : nullptr;
                auto ran = ExecutePlumeVm(program, args);
                REQUIRE(static_cast<bool>(ran));
                REQUIRE(ran.Value().outputCount[0] == Rows);
                for (int32 row = 0; row < Rows; ++row) {
                    CHECK(first[row] == 0);
                    CHECK(second[row] == 1);
                    CHECK(third[row] == 2);
                }
            }
        }
    }
}

// PlumeVmCallRows(09.10.5절): 행마다·두 조각으로 나눠 불러도 나누지 않은 호출과 같은 출력(register
// 입력·상수 입력·버림 출력·Random01)이고, userData는 결합 값, 시작 행은 실행 행 번호다. 범위 밖·빈
// 범위·null 함수는 InvalidArgument다. 직렬·병렬 실행 모두 같다.
TEST(PlumeVm_CallRows) {
    constexpr int32 Rows = 150;
    constexpr int32 ChunkRows = 64;
    constexpr int32 SplitAt = 20;
    float input[Rows];
    for (int32 row = 0; row < Rows; ++row) {
        input[row] = static_cast<float>(row) * 0.5f;
    }

    TestScheduler workers;
    for (const bool discard : {false, true}) {
        for (const bool parallel : {false, true}) {
            for (const bool eachRow : {true, false}) {
                const ExternalProgram external = BuildExternalProgram(0, discard);
                ExternalLog even;
                ExternalLog odd;
                SplitRows split;
                // 병렬이면 log 쓰기가 겹치므로 결합 userData를 비우고 호출 기록은 직렬에서만 본다.
                split.logs[0] = parallel ? nullptr : &even;
                split.logs[1] = parallel ? nullptr : &odd;
                split.splitAt = SplitAt;
                float sums[Rows];
                float randoms[Rows];
                const float* inputs[] = {input};
                float* outputs[] = {sums, randoms};
                PlumeVmDataSetBinding binding;
                binding.inputFloat = inputs;
                binding.inputRowCount = Rows;
                binding.outputFloat = outputs;
                binding.outputCapacity = Rows;
                const PlumeVmBoundExternal bound[] = {
                    {eachRow ? &CallEachRow : &CallTwoPieces, &split}};
                PlumeVmExecuteArgs args;
                args.rowCount = Rows;
                args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
                args.externals = bound;
                args.randomSeed = 5;
                args.options.chunkRows = ChunkRows;
                args.options.parallelThreshold = 0;
                args.scheduler = parallel ? &workers.scheduler : nullptr;
                auto ran = ExecutePlumeVm(external.program, args);
                REQUIRE(static_cast<bool>(ran));
                CHECK(ran.Value().outputCount[0] == Rows);
                for (int32 row = 0; row < Rows; ++row) {
                    CHECK(sums[row] == input[row] + 10.0f);
                    if (!discard) {
                        CHECK(FloatBits(randoms[row]) ==
                              FloatBits(PlumeVmRandom01(5, static_cast<uint32>(row),
                                                        external.site + (1u << 20))));
                    }
                }

                if (parallel) {
                    continue;
                }

                if (eachRow) {
                    // 행마다 한 호출이고 짝·홀 결합이 번갈아 받는다(시작 행 = 실행 행 번호).
                    CHECK(even.calls + odd.calls == Rows);
                    CHECK(even.calls == Rows / 2);
                    CHECK(even.startRows[0] == 0);
                    CHECK(even.startRows[1] == 2);
                    CHECK(odd.startRows[0] == 1);
                    CHECK(even.rowCounts[0] == 1);
                    CHECK(split.pastEnd == ErrorCode::InvalidArgument);
                    CHECK(split.negative == ErrorCode::InvalidArgument);
                    CHECK(split.empty == ErrorCode::InvalidArgument);
                    CHECK(split.nullFunction == ErrorCode::InvalidArgument);
                } else {
                    // chunk 64·64·22가 각각 20 + 나머지(마지막 chunk는 20 + 2)로 나뉜다.
                    REQUIRE(even.calls == 6);
                    CHECK(even.startRows[0] == 0);
                    CHECK(even.rowCounts[0] == SplitAt);
                    CHECK(even.startRows[1] == SplitAt);
                    CHECK(even.rowCounts[1] == ChunkRows - SplitAt);
                    CHECK(even.startRows[4] == 2 * ChunkRows);
                    CHECK(even.startRows[5] == 2 * ChunkRows + SplitAt);
                    CHECK(even.rowCounts[5] == Rows - 2 * ChunkRows - SplitAt);
                }
            }
        }
    }
}

// 외부 함수가 일부 행만 쓰면 나머지는 0이고(앞 chunk 값이 남지 않음), 프로그램이 쓰지 않는 출력
// 열은 순서·병렬 어느 쪽에서도 건드리지 않는다. 결과는 폭·chunk·병렬과 무관하다.
TEST(PlumeVm_ExternalPartialWritesAndUnwrittenColumnsStayDeterministic) {
    PlumeVmProgramBuilder builder;
    const uint16 dataSet = builder.AddDataSet({{1, 0, 0}, {2, 0, 0}});
    const uint16 function = builder.AddExternal(0, "DoublePositiveOnly", 1, 1);
    const uint16 x = builder.AddRegister();
    const uint16 y = builder.AddRegister();
    const uint16 r = builder.AddRegister();
    const uint16 keep = builder.AddRegister();
    builder.Emit(PlumeVmOp::InputDataFloat, {dataSet, 0, x});
    builder.Emit(PlumeVmOp::ExternalFuncCall, {function, x, y});
    const uint32 site = builder.Emit(PlumeVmOp::Random, {builder.LiteralFloat(1.0f), r});
    builder.Emit(PlumeVmOp::CmpLt, {r, builder.LiteralFloat(0.6f), keep});
    builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, keep});
    builder.Emit(PlumeVmOp::OutputDataFloat, {dataSet, 0, y});
    builder.Emit(PlumeVmOp::Done, {});
    const PlumeVmProgram program = LoadBuilt(builder);
    CHECK(program.WritesOutput(0, PlumeVmComponentKind::Float, 0));
    CHECK(!program.WritesOutput(0, PlumeVmComponentKind::Float, 1));

    // 8의 배수가 아닌 행 수로 꼬리 lane도 지난다.
    constexpr int32 Rows = 1003;
    constexpr uint32 Seed = 77;
    constexpr float Untouched = 777.0f;
    static float xs[Rows];
    for (int32 row = 0; row < Rows; ++row) {
        xs[row] = row % 5 == 0 ? -1.0f : static_cast<float>(row);
    }

    int32 expectedCount = 0;
    static float expected[Rows];
    for (int32 row = 0; row < Rows; ++row) {
        if (PlumeVmRandom01(Seed, static_cast<uint32>(row), site) < 0.6f) {
            expected[expectedCount++] = xs[row] > 0.0f ? xs[row] * 2.0f : 0.0f;
        }
    }

    REQUIRE(expectedCount > Rows / 2 && expectedCount < Rows);
    TestScheduler workers;
    struct Variant {
        PlumeVmWidth width;
        uint32 chunkRows;
        bool parallel;
    };
    const Variant variants[] = {{PlumeVmWidth::Scalar, 64, false},
                                {PlumeVmWidth::Four, 64, true},
                                {PlumeVmWidth::Eight, 8, true},
                                {PlumeVmWidth::Auto, 1024, true},
                                {PlumeVmWidth::Auto, 40, false}};
    for (const Variant& variant : variants) {
        if (!IsPlumeVmWidthSupported(variant.width)) {
            continue;
        }

        static float doubled[Rows];
        static float second[Rows];
        for (int32 row = 0; row < Rows; ++row) {
            doubled[row] = -3.0f;
            second[row] = Untouched;
        }

        const float* inputs[] = {xs};
        float* outputs[] = {doubled, second};
        PlumeVmDataSetBinding binding;
        binding.inputFloat = inputs;
        binding.inputRowCount = Rows;
        binding.outputFloat = outputs;
        binding.outputCapacity = Rows;
        const PlumeVmBoundExternal bound[] = {{&DoublePositiveOnly, nullptr}};
        PlumeVmExecuteArgs args;
        args.rowCount = Rows;
        args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
        args.externals = bound;
        args.randomSeed = Seed;
        args.options.width = variant.width;
        args.options.chunkRows = variant.chunkRows;
        args.options.parallelThreshold = 0;
        args.scheduler = variant.parallel ? &workers.scheduler : nullptr;
        const auto ran = ExecutePlumeVm(program, args);
        REQUIRE(static_cast<bool>(ran));
        CHECK(ran.Value().outputCount[0] == expectedCount);
        usize mismatches = 0;
        for (int32 row = 0; row < expectedCount; ++row) {
            mismatches += FloatBits(doubled[row]) != FloatBits(expected[row]) ? 1u : 0u;
        }

        for (int32 row = 0; row < Rows; ++row) {
            mismatches += FloatBits(second[row]) != FloatBits(Untouched) ? 1u : 0u;
        }

        if (mismatches != 0) {
            printf(
                "PlumeVm partial write run differs: width %u chunk %u parallel %d (%zu values)\n",
                static_cast<unsigned>(variant.width), variant.chunkRows, variant.parallel ? 1 : 0,
                static_cast<size_t>(mismatches));
        }

        CHECK(mismatches == 0);
    }
}

TEST(PlumeVm_HalfNoAdvanceOffsetsAndUniforms) {
    PlumeVmProgramBuilder builder;
    const uint16 dataSet = builder.AddDataSet({{2, 0, 1}, {2, 0, 2}});
    const uint16 x = builder.AddRegister();
    const uint16 first = builder.AddRegister();
    const uint16 h = builder.AddRegister();
    const uint16 scaled = builder.AddRegister();
    builder.Emit(PlumeVmOp::InputDataFloat, {dataSet, 0, x});
    builder.Emit(PlumeVmOp::InputDataNoAdvanceFloat, {dataSet, 1, first});
    builder.Emit(PlumeVmOp::InputDataHalf, {dataSet, 0, h});
    builder.Emit(PlumeVmOp::Mad, {x, builder.Uniform(0), builder.Uniform(1), scaled});
    builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(-1)});
    builder.Emit(PlumeVmOp::OutputDataFloat, {dataSet, 0, scaled});
    builder.Emit(PlumeVmOp::OutputDataFloat, {dataSet, 1, first});
    builder.Emit(PlumeVmOp::OutputDataHalf, {dataSet, 0, h});
    builder.Emit(PlumeVmOp::OutputDataHalf, {dataSet, 1, x});
    builder.Emit(PlumeVmOp::Done, {});
    const PlumeVmProgram program = LoadBuilt(builder);
    REQUIRE(program.UniformCount() == 2);

    constexpr int32 Rows = 40;
    constexpr int32 InputOffset = 3;
    constexpr int32 OutputOffset = 5;
    float xs[InputOffset + Rows];
    float firsts[InputOffset + Rows];
    uint16 halves[InputOffset + Rows];
    // half 입력: 정규·비정규·±∞·−0을 섞는다.
    const uint16 halfSamples[] = {0x3C00, 0x0001, 0x03FF, 0x7C00, 0xFC00, 0x8000, 0x7BFF, 0x3555};
    for (int32 row = 0; row < InputOffset + Rows; ++row) {
        xs[row] = row % 5 == 0 ? 65520.0f * static_cast<float>(row)
                               : 0.3f * static_cast<float>(row) - 4.0f;
        firsts[row] = 100.0f + static_cast<float>(row);
        halves[row] = halfSamples[row % 8];
    }

    float outScaled[OutputOffset + Rows] = {};
    float outFirst[OutputOffset + Rows] = {};
    uint16 outHalf[OutputOffset + Rows] = {};
    uint16 outHalfFromFloat[OutputOffset + Rows] = {};
    const float* inputFloat[] = {xs, firsts};
    const uint16* inputHalf[] = {halves};
    float* outputFloat[] = {outScaled, outFirst};
    uint16* outputHalf[] = {outHalf, outHalfFromFloat};
    PlumeVmDataSetBinding binding;
    binding.inputFloat = inputFloat;
    binding.inputHalf = inputHalf;
    binding.inputOffset = InputOffset;
    binding.inputRowCount = InputOffset + Rows;
    binding.outputFloat = outputFloat;
    binding.outputHalf = outputHalf;
    binding.outputOffset = OutputOffset;
    binding.outputCapacity = OutputOffset + Rows;
    const uint32 uniforms[] = {FloatBits(2.0f), FloatBits(0.5f)};
    PlumeVmExecuteArgs args;
    args.rowCount = Rows;
    args.uniforms = uniforms;
    args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
    for (const PlumeVmWidth width : TestWidths()) {
        args.options.width = width;
        REQUIRE(static_cast<bool>(ExecutePlumeVm(program, args)));
        for (int32 row = 0; row < Rows; ++row) {
            const int32 in = InputOffset + row;
            const int32 out = OutputOffset + row;
            CHECK(FloatBits(outScaled[out]) == FloatBits(xs[in] * 2.0f + 0.5f));
            CHECK(outFirst[out] == firsts[InputOffset]);
            CHECK(outHalf[out] == halves[in]);
            CHECK(outHalfFromFloat[out] == Float16::FromFloat(xs[in]).bits);
        }

        // 출력 offset 앞은 건드리지 않는다.
        for (int32 row = 0; row < OutputOffset; ++row) {
            CHECK(FloatBits(outScaled[row]) == 0u);
        }
    }

    // uniform 수가 다르면 바인딩 오류다.
    args.uniforms = Span<const uint32>(uniforms, 1);
    const auto mismatch = ExecutePlumeVm(program, args);
    REQUIRE(!mismatch);
    CHECK(mismatch.Error() == ErrorCode::InvalidArgument);

    // noadvance만 읽는 dataSet은 inputOffset 행 하나만 있으면 되고, 그 행이 없으면 바인딩 오류다.
    PlumeVmProgramBuilder firstOnly;
    const uint16 firstSet = firstOnly.AddDataSet({{1, 0, 0}, {1, 0, 0}});
    const uint16 value = firstOnly.AddRegister();
    firstOnly.Emit(PlumeVmOp::InputDataNoAdvanceFloat, {firstSet, 0, value});
    firstOnly.Emit(PlumeVmOp::AcquireIndex, {firstSet, firstOnly.LiteralInt(-1)});
    firstOnly.Emit(PlumeVmOp::OutputDataFloat, {firstSet, 0, value});
    firstOnly.Emit(PlumeVmOp::Done, {});
    const PlumeVmProgram firstOnlyProgram = LoadBuilt(firstOnly);
    const float* firstInput[] = {firsts};
    float* firstOutput[] = {outFirst};
    PlumeVmDataSetBinding firstBinding;
    firstBinding.inputFloat = firstInput;
    firstBinding.inputOffset = InputOffset;
    firstBinding.inputRowCount = InputOffset + 1;
    firstBinding.outputFloat = firstOutput;
    firstBinding.outputCapacity = Rows;
    PlumeVmExecuteArgs firstArgs;
    firstArgs.rowCount = Rows;
    firstArgs.dataSets = Span<const PlumeVmDataSetBinding>(&firstBinding, 1);
    REQUIRE(static_cast<bool>(ExecutePlumeVm(firstOnlyProgram, firstArgs)));
    CHECK(outFirst[Rows - 1] == firsts[InputOffset]);
    firstBinding.inputRowCount = InputOffset;
    const auto noFirstRow = ExecutePlumeVm(firstOnlyProgram, firstArgs);
    REQUIRE(!noFirstRow);
    CHECK(noFirstRow.Error() == ErrorCode::InvalidArgument);
}

TEST(PlumeVm_NaNReportFindsSmallestRowThenFirstInstruction) {
    PlumeVmProgramBuilder builder;
    const uint16 dataSet = builder.AddDataSet({{2, 0, 0}, {2, 0, 1}});
    const uint16 a = builder.AddRegister();
    const uint16 b = builder.AddRegister();
    builder.Emit(PlumeVmOp::InputDataFloat, {dataSet, 0, a});
    builder.Emit(PlumeVmOp::InputDataFloat, {dataSet, 1, b});
    builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(-1)});
    const uint32 firstSite = builder.Emit(PlumeVmOp::OutputDataFloat, {dataSet, 0, a});
    const uint32 secondSite = builder.Emit(PlumeVmOp::OutputDataFloat, {dataSet, 1, b});
    const uint32 halfSite = builder.Emit(PlumeVmOp::OutputDataHalf, {dataSet, 0, a});
    builder.Emit(PlumeVmOp::Done, {});
    const PlumeVmProgram program = LoadBuilt(builder);

    constexpr int32 Rows = 200;
    float as[Rows];
    float bs[Rows];
    for (int32 row = 0; row < Rows; ++row) {
        as[row] = 1.0f;
        bs[row] = 2.0f;
    }

    float outA[Rows];
    float outB[Rows];
    uint16 outHalf[Rows];
    const float* inputs[] = {as, bs};
    float* outputs[] = {outA, outB};
    uint16* halfOutputs[] = {outHalf};
    PlumeVmDataSetBinding binding;
    binding.inputFloat = inputs;
    binding.inputRowCount = Rows;
    binding.outputFloat = outputs;
    binding.outputHalf = halfOutputs;
    binding.outputCapacity = Rows;
    TestScheduler workers;
    PlumeVmExecuteArgs args;
    args.rowCount = Rows;
    args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
    args.options.chunkRows = 8;
    args.options.parallelThreshold = 0;
    args.options.checkNaN = true;

    auto expectFirst = [&](uint32 site, uint16 component, PlumeVmComponentKind kind,
                           int32 row) noexcept {
        for (const bool parallel : {false, true}) {
            args.scheduler = parallel ? &workers.scheduler : nullptr;
            const auto ran = ExecutePlumeVm(program, args);
            Need(static_cast<bool>(ran), "NaN report run failed");
            const PlumeVmNaNReport& nan = ran.Value().nan;
            CHECK(nan.found);
            CHECK(nan.site == site);
            CHECK(nan.dataSet == 0);
            CHECK(nan.component == component);
            CHECK(nan.kind == kind);
            CHECK(nan.row == row);
        }
    };

    // 행 150의 b가 NaN, 행 37의 a가 +∞ → 가장 작은 행 37의 첫 명령(float 출력 0).
    bs[150] = BitsFloat(0x7FC00000u);
    as[37] = BitsFloat(0x7F800000u);
    expectFirst(firstSite, 0, PlumeVmComponentKind::Float, 37);
    // 같은 행 37에서 b도 NaN이면 여전히 앞 명령.
    bs[37] = BitsFloat(0x7FC00000u);
    expectFirst(firstSite, 0, PlumeVmComponentKind::Float, 37);
    // a를 되돌리면 행 37의 둘째 명령.
    as[37] = 1.0f;
    expectFirst(secondSite, 1, PlumeVmComponentKind::Float, 37);
    // half로 넘치는 유한 값(70000)은 half 출력에서만 ∞다.
    bs[37] = 2.0f;
    bs[150] = 2.0f;
    as[12] = 70000.0f;
    expectFirst(halfSite, 0, PlumeVmComponentKind::Half, 12);

    // 끄면 보고하지 않는다.
    args.options.checkNaN = false;
    args.scheduler = nullptr;
    const auto quiet = ExecutePlumeVm(program, args);
    REQUIRE(static_cast<bool>(quiet));
    CHECK(!quiet.Value().nan.found);
}

TEST(PlumeVm_StatScopesAccumulateOnlyWhenEnabled) {
    PlumeVmProgramBuilder builder;
    const uint16 dataSet = builder.AddDataSet({{0, 0, 0}, {0, 1, 0}});
    const uint16 outer = builder.AddStatScope("Outer");
    const uint16 unused = builder.AddStatScope("Unused");
    static_cast<void>(unused);
    const uint16 clockGate = builder.AddExternal(0, "WaitForClockTick", 0, 0);
    const uint16 row = builder.AddRegister();
    builder.Emit(PlumeVmOp::EnterStatScope, {outer});
    builder.Emit(PlumeVmOp::ExecIndex, {row});
    builder.Emit(PlumeVmOp::EnterStatScope, {outer});
    // scope 안에서 시계가 한 번은 넘어가게 한다(누적이 0보다 큼을 시계 해상도와 무관하게 단언).
    builder.Emit(PlumeVmOp::ExternalFuncCall, {clockGate});
    builder.Emit(PlumeVmOp::Sin, {row, row});
    builder.Emit(PlumeVmOp::ExitStatScope, {});
    builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(-1)});
    builder.Emit(PlumeVmOp::OutputDataInt32, {dataSet, 0, row});
    builder.Emit(PlumeVmOp::ExitStatScope, {});
    builder.Emit(PlumeVmOp::Done, {});
    const PlumeVmProgram program = LoadBuilt(builder);

    constexpr int32 Rows = 1000;
    static int32 out[Rows];
    int32* outputs[] = {out};
    PlumeVmDataSetBinding binding;
    binding.outputInt32 = outputs;
    binding.outputCapacity = Rows;
    uint64 nanoseconds[2] = {0, 0};
    TestScheduler workers;
    const PlumeVmBoundExternal bound[] = {{&WaitForClockTick, nullptr}};
    PlumeVmExecuteArgs args;
    args.rowCount = Rows;
    args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
    args.externals = bound;
    args.statNanoseconds = nanoseconds;
    args.options.collectStats = true;
    args.options.chunkRows = 64;
    args.options.parallelThreshold = 0;
    args.scheduler = &workers.scheduler;
    REQUIRE(static_cast<bool>(ExecutePlumeVm(program, args)));
    // 시계가 넘어간 구간을 담았으므로 더해졌다. 쓰지 않은 scope는 그대로다.
    CHECK(nanoseconds[0] > 0);
    CHECK(nanoseconds[1] == 0);

    // 꺼져 있으면 배열을 건드리지 않는다(작아도 된다).
    uint64 sentinel = 0xABCDu;
    args.options.collectStats = false;
    args.statNanoseconds = Span<uint64>(&sentinel, 1);
    REQUIRE(static_cast<bool>(ExecutePlumeVm(program, args)));
    CHECK(sentinel == 0xABCDu);

    // 켜졌는데 배열이 scope 수보다 작으면 바인딩 오류다.
    args.options.collectStats = true;
    const auto small = ExecutePlumeVm(program, args);
    REQUIRE(!small);
    CHECK(small.Error() == ErrorCode::InvalidArgument);
}

TEST(PlumeVm_BindingChecksRejectBeforeWriting) {
    const ParticleProgram particles = BuildParticleProgram();
    static ParticleRun run;

    // 한 가지만 바꾼 실행이 expected로 실패하고 ID 표(바꾼 뒤 상태)를 건드리지 않는지 본다. 바인딩
    // 검사 실패는 출력도 건드리지 않는다. afterChunks는 chunk 실행 뒤 후처리에서 실패하는
    // 경우다(출력은 정해지지 않는다). expected가 None이면 바꾸지 않은 기준 실행이 성공하는지만
    // 본다(뒤 거부가 이 설정의 한 가지 차이 때문임을 보장한다).
    auto rejects = [&](auto&& mutate, ErrorCode expected = ErrorCode::InvalidArgument,
                       bool afterChunks = false) noexcept {
        PrepareRun(run);
        const float* inputFloat[] = {run.inputX};
        const int32* inputInt[] = {run.inputId};
        const uint16* inputHalf[] = {run.inputHalf};
        float* outputFloat[] = {run.outX};
        int32* outputInt[] = {run.outId, run.outRow};
        uint16* outputHalf[] = {run.outHalf};
        int32* spawnOutputs[] = {run.spawnId, run.spawnTag};
        PlumeVmDataSetBinding bindings[2];
        bindings[0].inputFloat = inputFloat;
        bindings[0].inputInt32 = inputInt;
        bindings[0].inputHalf = inputHalf;
        bindings[0].inputRowCount = ParticleRows;
        bindings[0].outputFloat = outputFloat;
        bindings[0].outputInt32 = outputInt;
        bindings[0].outputHalf = outputHalf;
        bindings[0].outputCapacity = ParticleRows;
        bindings[0].ids = &run.particleIds;
        bindings[1].outputInt32 = spawnOutputs;
        bindings[1].outputCapacity = ParticleRows;
        bindings[1].ids = &run.spawnIds;
        PlumeVmExecuteArgs args;
        args.rowCount = ParticleRows;
        args.dataSets = bindings;
        const PlumeVmProgram* program = &particles.program;
        mutate(args, bindings, program);
        const int32 particleFree = run.particleIds.freeCount;
        const int32 spawnFree = run.spawnIds.freeCount;
        const int32 spawned = run.spawnIds.spawnedCount;
        const auto ran = ExecutePlumeVm(*program, args);
        if (expected == ErrorCode::None) {
            return static_cast<bool>(ran);
        }

        const bool rejected = !ran && ran.Error() == expected;
        const bool tableUntouched = run.particleIds.freeCount == particleFree &&
                                    run.spawnIds.freeCount == spawnFree &&
                                    run.spawnIds.spawnedCount == spawned &&
                                    run.particleIndex[4] == -5 && run.particleFree[10] == -5;
        const bool outputsUntouched = afterChunks || (run.outId[0] == -7 && run.spawnId[0] == -7);
        if (!(rejected && tableUntouched && outputsUntouched)) {
            printf("PlumeVm binding check: error %u (expected %u) table %d outputs %d\n",
                   static_cast<unsigned>(ran ? ErrorCode::None : ran.Error()),
                   static_cast<unsigned>(expected), tableUntouched ? 1 : 0,
                   outputsUntouched ? 1 : 0);
        }

        return rejected && tableUntouched && outputsUntouched;
    };
    using Bindings = PlumeVmDataSetBinding*;

    // 기준 실행은 된다.
    CHECK(rejects([](PlumeVmExecuteArgs&, Bindings, const PlumeVmProgram*&) noexcept {},
                  ErrorCode::None));

    const PlumeVmProgram empty;
    CHECK(rejects([&](PlumeVmExecuteArgs&, Bindings, const PlumeVmProgram*& program) noexcept {
        program = &empty;
    }));
    CHECK(rejects([](PlumeVmExecuteArgs& args, Bindings, const PlumeVmProgram*&) noexcept {
        args.rowCount = -1;
    }));
    CHECK(rejects([](PlumeVmExecuteArgs& args, Bindings, const PlumeVmProgram*&) noexcept {
        args.options.chunkRows = 12;
    }));
    CHECK(rejects([](PlumeVmExecuteArgs& args, Bindings, const PlumeVmProgram*&) noexcept {
        args.options.chunkRows = 0;
    }));
    CHECK(rejects([](PlumeVmExecuteArgs& args, Bindings, const PlumeVmProgram*&) noexcept {
        args.options.chunkRows = 16384;
    }));
    CHECK(rejects([](PlumeVmExecuteArgs& args, Bindings, const PlumeVmProgram*&) noexcept {
        static const uint32 extra[] = {1};
        args.uniforms = extra;
    }));
    CHECK(rejects([](PlumeVmExecuteArgs& args, Bindings bindings, const PlumeVmProgram*&) noexcept {
        args.dataSets = Span<const PlumeVmDataSetBinding>(bindings, 1);
    }));
    CHECK(rejects([](PlumeVmExecuteArgs& args, Bindings, const PlumeVmProgram*&) noexcept {
        static const PlumeVmBoundExternal extra[] = {{&FailFromRow64, nullptr}};
        args.externals = extra;
    }));
    CHECK(rejects([](PlumeVmExecuteArgs&, Bindings bindings, const PlumeVmProgram*&) noexcept {
        bindings[0].inputFloat = Span<const float* const>();
    }));
    CHECK(rejects([](PlumeVmExecuteArgs&, Bindings bindings, const PlumeVmProgram*&) noexcept {
        static const float* const nullColumn[] = {nullptr};
        bindings[0].inputFloat = nullColumn;
    }));
    CHECK(rejects([](PlumeVmExecuteArgs&, Bindings bindings, const PlumeVmProgram*&) noexcept {
        bindings[0].inputRowCount = ParticleRows - 1;
    }));
    CHECK(rejects([](PlumeVmExecuteArgs&, Bindings bindings, const PlumeVmProgram*&) noexcept {
        bindings[0].inputOffset = -1;
    }));
    CHECK(rejects([](PlumeVmExecuteArgs&, Bindings bindings, const PlumeVmProgram*&) noexcept {
        bindings[0].outputCapacity = ParticleRows - 1;
    }));
    CHECK(rejects([](PlumeVmExecuteArgs&, Bindings bindings, const PlumeVmProgram*&) noexcept {
        bindings[0].outputOffset = 1;
    }));
    CHECK(rejects([](PlumeVmExecuteArgs&, Bindings bindings, const PlumeVmProgram*&) noexcept {
        bindings[0].ids = nullptr;
    }));
    CHECK(rejects([](PlumeVmExecuteArgs&, Bindings bindings, const PlumeVmProgram*&) noexcept {
        bindings[1].ids->freeCount = ParticleRows - 1;
    }));
    CHECK(rejects([](PlumeVmExecuteArgs&, Bindings bindings, const PlumeVmProgram*&) noexcept {
        bindings[1].ids->spawnedCount = 1;
    }));
    CHECK(rejects([](PlumeVmExecuteArgs&, Bindings bindings, const PlumeVmProgram*&) noexcept {
        bindings[0].ids->freeCount = TableSize + 1;
    }));
    CHECK(rejects([](PlumeVmExecuteArgs&, Bindings bindings, const PlumeVmProgram*&) noexcept {
        bindings[0].ids->freeCount = -1;
    }));
    CHECK(rejects([](PlumeVmExecuteArgs&, Bindings bindings, const PlumeVmProgram*&) noexcept {
        bindings[1].ids->spawnedCount = -1;
    }));
    // 두 dataSet이 ID 표 하나를 나눠 쓰면 후처리 순서가 정해지지 않는다.
    CHECK(rejects([](PlumeVmExecuteArgs&, Bindings bindings, const PlumeVmProgram*&) noexcept {
        bindings[1].ids = bindings[0].ids;
    }));
    // update_id의 범위 밖 ID는 CorruptData이고 ID 표를 바꾸지 않는다.
    CHECK(rejects(
        [](PlumeVmExecuteArgs&, Bindings bindings, const PlumeVmProgram*&) noexcept {
            bindings[0].ids->idToIndex = Span<int32>(bindings[0].ids->idToIndex.Data(), 100);
        },
        ErrorCode::CorruptData, true));
    // free 목록 용량이 지운 ID를 받지 못하면 InvalidArgument이고 ID 표를 바꾸지 않는다.
    CHECK(rejects(
        [](PlumeVmExecuteArgs&, Bindings bindings, const PlumeVmProgram*&) noexcept {
            bindings[0].ids->freeIds = Span<int32>(bindings[0].ids->freeIds.Data(), 20);
        },
        ErrorCode::InvalidArgument, true));

    if (!IsPlumeVmWidthSupported(PlumeVmWidth::Eight)) {
        CHECK(rejects(
            [](PlumeVmExecuteArgs& args, Bindings, const PlumeVmProgram*&) noexcept {
                args.options.width = PlumeVmWidth::Eight;
            },
            ErrorCode::UnsupportedCapability));
    }
}

TEST(PlumeVm_ZeroRowsSucceedWithoutWrites) {
    const ParticleProgram particles = BuildParticleProgram();
    static ParticleRun run;
    PrepareRun(run);
    run.spawnIds.freeCount = 0;
    float* outputFloat[] = {run.outX};
    int32* outputInt[] = {run.outId, run.outRow};
    uint16* outputHalf[] = {run.outHalf};
    int32* spawnOutputs[] = {run.spawnId, run.spawnTag};
    const float* inputFloat[] = {run.inputX};
    const int32* inputInt[] = {run.inputId};
    const uint16* inputHalf[] = {run.inputHalf};
    PlumeVmDataSetBinding bindings[2];
    bindings[0].inputFloat = inputFloat;
    bindings[0].inputInt32 = inputInt;
    bindings[0].inputHalf = inputHalf;
    bindings[0].outputFloat = outputFloat;
    bindings[0].outputInt32 = outputInt;
    bindings[0].outputHalf = outputHalf;
    bindings[0].ids = &run.particleIds;
    bindings[1].outputInt32 = spawnOutputs;
    bindings[1].ids = &run.spawnIds;
    PlumeVmExecuteArgs args;
    args.dataSets = bindings;
    const auto ran = ExecutePlumeVm(particles.program, args);
    REQUIRE(static_cast<bool>(ran));
    CHECK(ran.Value().outputCount[0] == 0 && ran.Value().outputCount[1] == 0);
    CHECK(run.outId[0] == -7);
    CHECK(run.particleIds.freeCount == 10);
}

} // namespace plume_vm_execution_tests_file
