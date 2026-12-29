#include <PlumeVm/PlumeVmExecution.h>

#include "PlumeVmAllocator.h"
#include "PlumeVmChunk.h"
#include "PlumeVmLog.h"

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Platform/Atomics.h>
#include <Platform/Cpu.h>
#include <Platform/FloatingPointEnvironment.h>
#include <Platform/Memory.h>
#include <Task/ParallelFor.h>

// 실행 진입: 바인딩 검사, 폭 선택, chunk 순서·병렬 실행, 출력 압축, 영속 ID 후처리, NaN 보고다
// (Docs/Design/Plume/07-PlumeVm.ko.md 7.6·7.14·7.15절).

namespace rocks {

namespace {

using ChunkKernel = ErrorCode (*)(detail::PlumeVmChunkContext& context) noexcept;

constexpr uint32 MinChunkRows = 8;
constexpr uint32 MaxChunkRows = 8192;
constexpr uint32 ChunkRowAlignment = 8;

ChunkKernel KernelFor(PlumeVmWidth width) noexcept {
    switch (width) {
    case PlumeVmWidth::Auto:
#if ROCKS_ARCH_X64
        return platform::QueryCpuFeatures().avx2 ? &detail::RunPlumeVmChunkAvx2
                                                 : &detail::RunPlumeVmChunkSse2;
#elif ROCKS_ARCH_ARM64
        return &detail::RunPlumeVmChunkNeon;
#else
        return &detail::RunPlumeVmChunkScalar;
#endif
    case PlumeVmWidth::Scalar:
        return &detail::RunPlumeVmChunkScalar;
    case PlumeVmWidth::Four:
#if ROCKS_ARCH_X64
        return &detail::RunPlumeVmChunkSse2;
#elif ROCKS_ARCH_ARM64
        return &detail::RunPlumeVmChunkNeon;
#else
        return nullptr;
#endif
    case PlumeVmWidth::Eight:
#if ROCKS_ARCH_X64
        return platform::QueryCpuFeatures().avx2 ? &detail::RunPlumeVmChunkAvx2 : nullptr;
#else
        return nullptr;
#endif
    }

    return nullptr;
}

template <class Column>
bool ColumnsMatch(Span<Column* const> columns, uint16 expected) noexcept {
    if (columns.Size() != expected) {
        return false;
    }

    for (Column* column : columns) {
        if (column == nullptr) {
            return false;
        }
    }

    return true;
}

bool DataSetBindingValid(const PlumeVmProgram& program, uint32 index,
                         const PlumeVmDataSetBinding& binding, int64 rowCount) noexcept {
    const PlumeVmDataSetLayout& layout = program.DataSet(index);
    constexpr uint32 FloatKind = static_cast<uint32>(PlumeVmComponentKind::Float);
    constexpr uint32 IntKind = static_cast<uint32>(PlumeVmComponentKind::Int32);
    constexpr uint32 HalfKind = static_cast<uint32>(PlumeVmComponentKind::Half);
    if (!ColumnsMatch(binding.inputFloat, layout.inputs[FloatKind]) ||
        !ColumnsMatch(binding.inputInt32, layout.inputs[IntKind]) ||
        !ColumnsMatch(binding.inputHalf, layout.inputs[HalfKind]) ||
        !ColumnsMatch(binding.outputFloat, layout.outputs[FloatKind]) ||
        !ColumnsMatch(binding.outputInt32, layout.outputs[IntKind]) ||
        !ColumnsMatch(binding.outputHalf, layout.outputs[HalfKind])) {
        return false;
    }

    if (binding.inputOffset < 0 || binding.inputRowCount < 0 || binding.outputOffset < 0) {
        return false;
    }

    if (program.ReadsInputRows(index) && binding.inputOffset + rowCount > binding.inputRowCount) {
        return false;
    }

    if (program.ReadsInputFirstRow(index) && rowCount > 0 &&
        static_cast<int64>(binding.inputOffset) + 1 > binding.inputRowCount) {
        return false;
    }

    if (program.UsesAcquireIndex(index) &&
        binding.outputOffset + rowCount > binding.outputCapacity) {
        return false;
    }

    const bool acquire = program.UsesAcquireId(index);
    const bool update = program.UsesUpdateId(index);
    if (!acquire && !update) {
        return true;
    }

    const PlumeVmIdTable* ids = binding.ids;
    if (ids == nullptr || ids->freeCount < 0 ||
        static_cast<usize>(ids->freeCount) > ids->freeIds.Size()) {
        return false;
    }

    if (acquire && (ids->freeCount < rowCount || ids->spawnedCount < 0 ||
                    ids->spawnedCount + rowCount > static_cast<int64>(ids->spawnedIds.Size()))) {
        return false;
    }

    return true;
}

bool ArgumentsValid(const PlumeVmProgram& program, const PlumeVmExecuteArgs& args) noexcept {
    const PlumeVmExecuteOptions& options = args.options;
    if (program.IsEmpty() || args.rowCount < 0 || options.chunkRows < MinChunkRows ||
        options.chunkRows > MaxChunkRows || options.chunkRows % ChunkRowAlignment != 0) {
        return false;
    }

    if (args.uniforms.Size() != program.UniformCount() ||
        args.dataSets.Size() != program.DataSetCount() ||
        args.externals.Size() != program.ExternalCount()) {
        return false;
    }

    for (const PlumeVmBoundExternal& external : args.externals) {
        if (external.function == nullptr) {
            return false;
        }
    }

    if (options.collectStats && args.statNanoseconds.Size() < program.StatScopeCount()) {
        return false;
    }

    for (uint32 index = 0; index < program.DataSetCount(); ++index) {
        if (!DataSetBindingValid(program, index, args.dataSets[index], args.rowCount)) {
            return false;
        }
    }

    // ID 표 하나를 두 dataSet의 ID 명령이 나눠 쓰면 후처리 순서가 정해지지 않는다(7.6절 —
    // dataSet마다 표).
    for (uint32 first = 0; first < program.DataSetCount(); ++first) {
        const bool firstUsesIds = program.UsesAcquireId(first) || program.UsesUpdateId(first);
        for (uint32 second = first + 1; firstUsesIds && second < program.DataSetCount(); ++second) {
            const bool secondUsesIds =
                program.UsesAcquireId(second) || program.UsesUpdateId(second);
            if (secondUsesIds && args.dataSets[first].ids == args.dataSets[second].ids) {
                return false;
            }
        }
    }

    return true;
}

// 실행 하나의 공유 상태다. chunk 묶음은 이 상태를 읽고 자기 chunk 칸에만 쓴다.
struct ExecutionPlan {
    const PlumeVmProgram* program = nullptr;
    const PlumeVmExecuteArgs* args = nullptr;
    ChunkKernel kernel = nullptr;
    uint32 chunkRows = 0;
    usize chunkCount = 0;
    uint32 dataSetCount = 0;
    uint32 seedHash = 0;
    Array<uint32> constants{detail::PlumeVmAllocator()};
    Array<int32> keptCounts{detail::PlumeVmAllocator()};      // chunk × dataSet
    Array<PlumeVmNaNReport> nans{detail::PlumeVmAllocator()}; // chunk마다(checkNaN)
    // 실행 행마다 난수 카운터다(UsesRandomCounter — 9.20.6절). 병렬 분할 앞에 0으로 만들고 행마다
    // 한 worker만 쓴다.
    Array<int32> randomCounters{detail::PlumeVmAllocator()};
    Array<int32> updateIds[PlumeVmMaxDataSets] = {
        Array<int32>(detail::PlumeVmAllocator()), Array<int32>(detail::PlumeVmAllocator()),
        Array<int32>(detail::PlumeVmAllocator()), Array<int32>(detail::PlumeVmAllocator()),
        Array<int32>(detail::PlumeVmAllocator()), Array<int32>(detail::PlumeVmAllocator()),
        Array<int32>(detail::PlumeVmAllocator()), Array<int32>(detail::PlumeVmAllocator())};
    Array<uint8> updateKept[PlumeVmMaxDataSets] = {
        Array<uint8>(detail::PlumeVmAllocator()), Array<uint8>(detail::PlumeVmAllocator()),
        Array<uint8>(detail::PlumeVmAllocator()), Array<uint8>(detail::PlumeVmAllocator()),
        Array<uint8>(detail::PlumeVmAllocator()), Array<uint8>(detail::PlumeVmAllocator()),
        Array<uint8>(detail::PlumeVmAllocator()), Array<uint8>(detail::PlumeVmAllocator())};
};

ErrorCode PreparePlan(ExecutionPlan& plan) noexcept {
    const PlumeVmProgram& program = *plan.program;
    const PlumeVmExecuteArgs& args = *plan.args;
    const Span<const uint32> literals = program.Literals();
    if (!plan.constants.TryResize(static_cast<usize>(program.ConstantCount()) *
                                  detail::PlumeVmMaxLaneWidth)) {
        return ErrorCode::OutOfMemory;
    }

    for (uint32 slot = 0; slot < program.ConstantCount(); ++slot) {
        const uint32 bits =
            slot < literals.Size() ? literals[slot] : args.uniforms[slot - literals.Size()];
        for (uint32 lane = 0; lane < detail::PlumeVmMaxLaneWidth; ++lane) {
            plan.constants[static_cast<usize>(slot) * detail::PlumeVmMaxLaneWidth + lane] = bits;
        }
    }

    if (!plan.keptCounts.TryResize(plan.chunkCount * plan.dataSetCount)) {
        return ErrorCode::OutOfMemory;
    }

    if (args.options.checkNaN && !plan.nans.TryResize(plan.chunkCount)) {
        return ErrorCode::OutOfMemory;
    }

    if (program.UsesRandomCounter()) {
        if (!plan.randomCounters.TryResize(static_cast<usize>(args.rowCount))) {
            return ErrorCode::OutOfMemory;
        }

        platform::MemorySet(plan.randomCounters.Data(), 0,
                            plan.randomCounters.Size() * sizeof(int32));
    }

    for (uint32 index = 0; index < plan.dataSetCount; ++index) {
        if (program.UsesUpdateId(index) &&
            (!plan.updateIds[index].TryResize(static_cast<usize>(args.rowCount)) ||
             !plan.updateKept[index].TryResize(static_cast<usize>(args.rowCount)))) {
            return ErrorCode::OutOfMemory;
        }
    }

    return ErrorCode::None;
}

// 개발 빌드는 부동소수점 환경이 기본(nearest, 비정규 보존)이 아니면 한 번 알린다(7.13절). 환경은
// 스레드마다라 chunk를 도는 스레드(호출 스레드·worker)마다 batch 진입에서 검사한다.
void CheckFloatingPointEnvironment() noexcept {
#if ROCKS_BUILD_DEBUG || ROCKS_BUILD_DEVELOPMENT
    static uint32 reported = 0;
    if (!platform::IsDeterministicFloatingPointEnvironment() &&
        platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&reported, 1u) == 0) {
        Log::Error(
            LogPlumeVm,
            "Floating point environment is not the default (round to nearest, denormals kept); "
            "Plume VM results will differ across machines");
    }
#endif
}

// chunk [begin, end)를 차례로 돈다. compactLater면 각 chunk가 자기 시작 행 자리에 쓰고(병렬),
// 아니면 남긴 행을 누적 위치에 바로 쓴다(순서 실행 — 이때 begin은 0이고 end는 전체다). register
// 파일은 이 호출(ParallelFor batch 하나)마다 한 번 받는다.
ErrorCode RunChunkRange(ExecutionPlan& plan, usize begin, usize end, bool compactLater) noexcept {
    CheckFloatingPointEnvironment();
    const PlumeVmProgram& program = *plan.program;
    const PlumeVmExecuteArgs& args = *plan.args;
    const usize stride = plan.chunkRows;
    // register 파일 + 버림 열 + dataSet마다 남긴 행 목록이다.
    const usize registerWords = (static_cast<usize>(program.RegisterCount()) + 1) * stride;
    Array<uint32> scratch(detail::PlumeVmAllocator());
    if (!scratch.TryResize(registerWords + plan.dataSetCount * stride)) {
        return ErrorCode::OutOfMemory;
    }

    platform::MemorySet(scratch.Data(), 0, scratch.Size() * sizeof(uint32));

    detail::PlumeVmChunkContext context;
    context.code = program.Code().Data();
    context.instructions = program.InstructionOffsets();
    context.registers = scratch.Data();
    context.stride = plan.chunkRows;
    context.discard = scratch.Data() + static_cast<usize>(program.RegisterCount()) * stride;
    context.constants = plan.constants.Data();
    context.seed = args.randomSeed;
    context.seedHash = plan.seedHash;
    context.externals = args.externals;
    context.randomCounters = plan.randomCounters.Data();
    context.program = &program;
    context.checkNaN = args.options.checkNaN;
    context.collectStats = args.options.collectStats;
    context.statNanoseconds = args.statNanoseconds.Data();
    int32 running[PlumeVmMaxDataSets] = {};
    for (uint32 index = 0; index < plan.dataSetCount; ++index) {
        detail::PlumeVmChunkDataSet& state = context.dataSets[index];
        const PlumeVmDataSetBinding& binding = args.dataSets[index];
        state.binding = &binding;
        state.keptRows = reinterpret_cast<int32*>(scratch.Data() + registerWords + index * stride);
        state.updateIds = plan.updateIds[index].Data();
        state.updateKept = plan.updateKept[index].Data();
        if (binding.ids != nullptr) {
            state.freeCountAtStart = binding.ids->freeCount;
            state.spawnedCountAtStart = binding.ids->spawnedCount;
        }
    }

    for (usize chunk = begin; chunk < end; ++chunk) {
        const int32 chunkStart = static_cast<int32>(chunk * stride);
        const int32 rows =
            static_cast<int32>(static_cast<usize>(args.rowCount) - chunk * stride < stride
                                   ? static_cast<usize>(args.rowCount) - chunk * stride
                                   : stride);
        context.chunkStart = chunkStart;
        context.rowCount = rows;
        context.laneRows =
            (static_cast<uint32>(rows) + ChunkRowAlignment - 1) & ~(ChunkRowAlignment - 1);
        context.nan = {};
        context.statDepth = 0;
        for (uint32 index = 0; index < plan.dataSetCount; ++index) {
            detail::PlumeVmChunkDataSet& state = context.dataSets[index];
            state.keptCount = 0;
            state.writeBase =
                state.binding->outputOffset + (compactLater ? chunkStart : running[index]);
        }

        if (const ErrorCode error = plan.kernel(context); error != ErrorCode::None) {
            return error;
        }

        for (uint32 index = 0; index < plan.dataSetCount; ++index) {
            const int32 kept = context.dataSets[index].keptCount;
            plan.keptCounts[chunk * plan.dataSetCount + index] = kept;
            running[index] += kept;
        }

        if (context.checkNaN) {
            plan.nans[chunk] = context.nan;
        }
    }

    return ErrorCode::None;
}

// 프로그램이 쓰는 열만 옮긴다. 쓰지 않는 열은 순서 실행처럼 그대로 둔다.
template <class Value>
void MoveRows(const PlumeVmProgram& program, uint32 dataSet, PlumeVmComponentKind kind,
              Span<Value* const> columns, usize destination, usize source, usize count) noexcept {
    for (uint32 component = 0; component < columns.Size(); ++component) {
        if (program.WritesOutput(dataSet, kind, component)) {
            Value* column = columns[component];
            platform::MemoryMove(column + destination, column + source, count * sizeof(Value));
        }
    }
}

// 병렬 실행 뒤 chunk 순서로 남긴 행 블록을 앞으로 당긴다(PUD46).
void CompactOutputs(const ExecutionPlan& plan) noexcept {
    const PlumeVmExecuteArgs& args = *plan.args;
    for (uint32 index = 0; index < plan.dataSetCount; ++index) {
        if (!plan.program->UsesAcquireIndex(index)) {
            continue;
        }

        const PlumeVmDataSetBinding& binding = args.dataSets[index];
        const usize offset = static_cast<usize>(binding.outputOffset);
        usize destination = 0;
        for (usize chunk = 0; chunk < plan.chunkCount; ++chunk) {
            const usize source = chunk * plan.chunkRows;
            const usize count =
                static_cast<usize>(plan.keptCounts[chunk * plan.dataSetCount + index]);
            if (count != 0 && source != destination) {
                const usize to = offset + destination;
                const usize from = offset + source;
                MoveRows(*plan.program, index, PlumeVmComponentKind::Float, binding.outputFloat, to,
                         from, count);
                MoveRows(*plan.program, index, PlumeVmComponentKind::Int32, binding.outputInt32, to,
                         from, count);
                MoveRows(*plan.program, index, PlumeVmComponentKind::Half, binding.outputHalf, to,
                         from, count);
            }

            destination += count;
        }
    }
}

// ID 표 갱신을 먼저 모두 검사하고(범위 밖 ID는 CorruptData, free 용량 부족은 InvalidArgument) 그
// 뒤에 행 순서로 적용한다(7.6절).
ErrorCode FinishIds(const ExecutionPlan& plan) noexcept {
    const PlumeVmProgram& program = *plan.program;
    const PlumeVmExecuteArgs& args = *plan.args;
    const usize rowCount = static_cast<usize>(args.rowCount);
    for (uint32 index = 0; index < plan.dataSetCount; ++index) {
        if (!program.UsesUpdateId(index)) {
            continue;
        }

        const PlumeVmIdTable& ids = *args.dataSets[index].ids;
        usize freed = 0;
        for (usize row = 0; row < rowCount; ++row) {
            const int32 id = plan.updateIds[index][row];
            if (id < 0) {
                continue;
            }

            if (static_cast<usize>(id) >= ids.idToIndex.Size()) {
                return ErrorCode::CorruptData;
            }

            freed += plan.updateKept[index][row] == 0 ? 1u : 0u;
        }

        const usize freeAfterAcquire =
            static_cast<usize>(ids.freeCount) - (program.UsesAcquireId(index) ? rowCount : 0u);
        if (freeAfterAcquire + freed > ids.freeIds.Size()) {
            return ErrorCode::InvalidArgument;
        }
    }

    for (uint32 index = 0; index < plan.dataSetCount; ++index) {
        PlumeVmIdTable* ids = args.dataSets[index].ids;
        if (program.UsesAcquireId(index)) {
            ids->freeCount -= args.rowCount;
            ids->spawnedCount += args.rowCount;
        }

        if (!program.UsesUpdateId(index)) {
            continue;
        }

        int32 outputIndex = args.dataSets[index].outputOffset;
        for (usize row = 0; row < rowCount; ++row) {
            const int32 id = plan.updateIds[index][row];
            const bool alive = plan.updateKept[index][row] != 0;
            if (id >= 0) {
                if (alive) {
                    ids->idToIndex[static_cast<usize>(id)] = outputIndex;
                    ids->maxUsedId = id > ids->maxUsedId ? id : ids->maxUsedId;
                } else {
                    ids->idToIndex[static_cast<usize>(id)] = -1;
                    ids->freeIds[static_cast<usize>(ids->freeCount)] = id;
                    ++ids->freeCount;
                }
            }

            outputIndex += alive ? 1 : 0;
        }
    }

    return ErrorCode::None;
}

PlumeVmNaNReport FirstNaN(const ExecutionPlan& plan) noexcept {
    PlumeVmNaNReport first;
    for (const PlumeVmNaNReport& report : plan.nans) {
        if (report.found && (!first.found || report.row < first.row ||
                             (report.row == first.row && report.site < first.site))) {
            first = report;
        }
    }

    return first;
}

} // namespace

bool IsPlumeVmWidthSupported(PlumeVmWidth width) noexcept {
    return KernelFor(width) != nullptr;
}

Result<PlumeVmExecutionReport> ExecutePlumeVm(const PlumeVmProgram& program,
                                              const PlumeVmExecuteArgs& args) noexcept {
    if (!ArgumentsValid(program, args)) {
        return Result<PlumeVmExecutionReport>::Failure(ErrorCode::InvalidArgument);
    }

    const ChunkKernel kernel = KernelFor(args.options.width);
    if (kernel == nullptr) {
        return Result<PlumeVmExecutionReport>::Failure(ErrorCode::UnsupportedCapability);
    }

    ExecutionPlan plan;
    plan.program = &program;
    plan.args = &args;
    plan.kernel = kernel;
    plan.chunkRows = args.options.chunkRows;
    plan.chunkCount = (static_cast<usize>(args.rowCount) + plan.chunkRows - 1) / plan.chunkRows;
    plan.dataSetCount = program.DataSetCount();
    plan.seedHash = PlumeVmHash(args.randomSeed);
    if (const ErrorCode error = PreparePlan(plan); error != ErrorCode::None) {
        return Result<PlumeVmExecutionReport>::Failure(error);
    }

    const bool parallel = args.scheduler != nullptr && plan.chunkCount > 1 &&
                          static_cast<uint32>(args.rowCount) >= args.options.parallelThreshold &&
                          !program.RequiresSerial();
    if (parallel) {
        auto ran = ParallelFor(*args.scheduler, detail::PlumeVmAllocator(), plan.chunkCount,
                               [&plan](usize begin, usize end) noexcept -> ErrorCode {
                                   return RunChunkRange(plan, begin, end, true);
                               });
        if (!ran) {
            return Result<PlumeVmExecutionReport>::Failure(ran.Error());
        }

        CompactOutputs(plan);
    } else if (const ErrorCode error = RunChunkRange(plan, 0, plan.chunkCount, false);
               error != ErrorCode::None) {
        return Result<PlumeVmExecutionReport>::Failure(error);
    }

    if (const ErrorCode error = FinishIds(plan); error != ErrorCode::None) {
        return Result<PlumeVmExecutionReport>::Failure(error);
    }

    PlumeVmExecutionReport report;
    for (uint32 index = 0; index < plan.dataSetCount; ++index) {
        int32 total = 0;
        for (usize chunk = 0; chunk < plan.chunkCount; ++chunk) {
            total += plan.keptCounts[chunk * plan.dataSetCount + index];
        }

        report.outputCount[index] = total;
    }

    if (args.options.checkNaN) {
        report.nan = FirstNaN(plan);
        if (report.nan.found) {
            Log::Warning(LogPlumeVm,
                         "NaN or infinity written by the instruction at code word {Site} (data set "
                         "{DataSet}, component {Component}, row {Row})",
                         report.nan.site, report.nan.dataSet, report.nan.component, report.nan.row);
        }
    }

    return Result<PlumeVmExecutionReport>::Success(report);
}

} // namespace rocks
