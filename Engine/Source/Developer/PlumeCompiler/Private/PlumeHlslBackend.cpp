#include <PlumeCompiler/PlumeHlslBackend.h>

#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Plume/PlumePortGpuDesc.h>
#include <PlumeVm/PlumeVmOpcode.h>

#include "PlumeCompilerAllocator.h"
#include "PlumeCompilerLog.h"

namespace rocks {

PlumeGpuKernel::PlumeGpuKernel() noexcept
    : source(detail::PlumeCompilerAllocator()),
      stageUniformSlots(detail::PlumeCompilerAllocator()) {
}

namespace {

// 입자 데이터셋 번호다(이벤트 데이터셋은 1부터).
constexpr uint16 HlslParticleDataSet = 0;
// Bool 상수 참의 bit다(7.12절 mask).
constexpr uint32 HlslTrueBits = NumericLimits<uint32>::Max();
// thread uniform이 아닌 slot의 표지다.
constexpr uint8 HlslNoThreadValue = NumericLimits<uint8>::Max();
constexpr uint32 HlslHexDigits = 8;
constexpr uint32 HlslNibbleBits = 4;
constexpr uint32 HlslNibbleMask = 0xFu;
// "stage <번호>" 글 칸이다(단계 번호는 100 이하).
constexpr usize HlslStageNameBytes = 16;
constexpr uint32 HlslDecimalBase = 10;

// 원문의 어느 함수를 내는가다(단계는 고른 단계 하나 — 08.32-Pu10aSimulationStages.ko.md 8.32.7절).
enum class HlslSide : uint8 {
    Spawn,
    Update,
    Stage
};

// 값 이름 접두다(생성 s, 갱신 u, 단계 t — 함수마다 번호가 겹치지 않게).
char HlslValuePrefix(HlslSide side) noexcept {
    switch (side) {
    case HlslSide::Spawn:
        return 's';
    case HlslSide::Update:
        return 'u';
    case HlslSide::Stage:
        return 't';
    }

    return 'u';
}

bool HlslIsEffect(PlumeIrKind kind) noexcept {
    switch (kind) {
    case PlumeIrKind::ExternalCall:
    case PlumeIrKind::AcquireId:
    case PlumeIrKind::AcquireIndex:
    case PlumeIrKind::Output:
    case PlumeIrKind::UpdateId:
    case PlumeIrKind::EnterStat:
    case PlumeIrKind::ExitStat:
        return true;
    case PlumeIrKind::Constant:
    case PlumeIrKind::Uniform:
    case PlumeIrKind::Compute:
    case PlumeIrKind::Input:
    case PlumeIrKind::ExecIndex:
    case PlumeIrKind::Project:
        return false;
    }

    return false;
}

// 데이터셋 번호를 가진 명령인가.
bool HlslUsesDataSet(PlumeIrKind kind) noexcept {
    switch (kind) {
    case PlumeIrKind::Input:
    case PlumeIrKind::Output:
    case PlumeIrKind::AcquireIndex:
    case PlumeIrKind::UpdateId:
    case PlumeIrKind::AcquireId:
        return true;
    case PlumeIrKind::Constant:
    case PlumeIrKind::Uniform:
    case PlumeIrKind::Compute:
    case PlumeIrKind::ExecIndex:
    case PlumeIrKind::ExternalCall:
    case PlumeIrKind::Project:
    case PlumeIrKind::EnterStat:
    case PlumeIrKind::ExitStat:
        return false;
    }

    return false;
}

bool HlslIsRandom(PlumeVmOp op) noexcept {
    return op == PlumeVmOp::Random || op == PlumeVmOp::RandomI;
}

bool HlslIsNoise(PlumeVmOp op) noexcept {
    return op == PlumeVmOp::Noise || op == PlumeVmOp::Noise2D || op == PlumeVmOp::Noise3D;
}

bool HlslIsStageThreadValue(PlumeGpuThreadValue value) noexcept {
    return static_cast<uint8>(value) >= static_cast<uint8>(PlumeGpuThreadValue::StageIteration);
}

PlumeIrType HlslThreadValueType(PlumeGpuThreadValue value) noexcept {
    switch (value) {
    case PlumeGpuThreadValue::ExecutionCount:
    case PlumeGpuThreadValue::SpawnGroup:
    case PlumeGpuThreadValue::TotalSpawnedParticles:
    case PlumeGpuThreadValue::StageIteration:
    case PlumeGpuThreadValue::StageNumIterations:
    case PlumeGpuThreadValue::StageLoop:
    case PlumeGpuThreadValue::StageNumLoops:
        return PlumeIrType::Int;
    case PlumeGpuThreadValue::SpawnInterval:
    case PlumeGpuThreadValue::InterpStartDt:
        return PlumeIrType::Float;
    }

    return PlumeIrType::Int;
}

// 함수 안에서 thread 값을 읽는 식이다. 생성은 PlumeSimulation.rsh PlumeSpawnInfo, 갱신·단계는
// executionCount 인자, 단계 반복 정보는 rsh 함수 넷이다(검사가 쪽마다 고를 수 있는 값만 남김).
StringView HlslThreadExpression(HlslSide side, PlumeGpuThreadValue value) noexcept {
    switch (value) {
    case PlumeGpuThreadValue::ExecutionCount:
        return side == HlslSide::Spawn ? StringView("info.executionCount")
                                       : StringView("executionCount");
    case PlumeGpuThreadValue::SpawnInterval:
        return "info.spawnInterval";
    case PlumeGpuThreadValue::InterpStartDt:
        return "info.interpStartDt";
    case PlumeGpuThreadValue::SpawnGroup:
        return "info.spawnGroup";
    case PlumeGpuThreadValue::TotalSpawnedParticles:
        return "info.totalSpawnedParticles";
    case PlumeGpuThreadValue::StageIteration:
        return "PlumeStageIterationIndex()";
    case PlumeGpuThreadValue::StageNumIterations:
        return "PlumeStageNumIterations()";
    case PlumeGpuThreadValue::StageLoop:
        return "PlumeStageLoopIndex()";
    case PlumeGpuThreadValue::StageNumLoops:
        return "PlumeStageNumLoops()";
    }

    return "executionCount";
}

StringView HlslInputFunction(PlumeVmComponentKind kind) noexcept {
    switch (kind) {
    case PlumeVmComponentKind::Float:
        return "PlumeInputFloat";
    case PlumeVmComponentKind::Int32:
        return "PlumeInputInt";
    case PlumeVmComponentKind::Half:
        return "PlumeInputHalf";
    }

    return "PlumeInputFloat";
}

// 원문 앞 #define 한 줄이다.
struct HlslDefine {
    StringView name;
    uint32 value;
};

bool HlslSameLayout(const uint16 (&left)[3], const uint16 (&right)[3]) noexcept {
    return left[0] == right[0] && left[1] == right[1] && left[2] == right[2];
}

bool HlslHasKind(const PlumeIrScript& script, PlumeIrKind kind) noexcept {
    for (const PlumeIrInstruction& instruction : script.Instructions()) {
        if (instruction.kind == kind) {
            return true;
        }
    }

    return false;
}

class HlslBackend {
public:
    explicit HlslBackend(const PlumeGpuKernelRequest& request) noexcept
        : request_(request), out_(detail::PlumeCompilerAllocator()),
          live_(detail::PlumeCompilerAllocator()), threadValues_(detail::PlumeCompilerAllocator()),
          slotUses_(detail::PlumeCompilerAllocator()) {
    }

    Result<PlumeGpuKernel> Run() noexcept {
        if (auto checked = Check(); !checked) {
            return Result<PlumeGpuKernel>::Failure(checked.Error());
        }

        PlumeGpuKernel kernel;
        kernel.info = Describe();
        if (!kernel.stageUniformSlots.TryReserve(request_.stages.Size())) {
            return Result<PlumeGpuKernel>::Failure(ErrorCode::OutOfMemory);
        }

        for (const PlumeGpuKernelStage& stage : request_.stages) {
            if (!kernel.stageUniformSlots.TryPushBack(
                    static_cast<uint32>(stage.ir->Uniforms().Size()))) {
                return Result<PlumeGpuKernel>::Failure(ErrorCode::OutOfMemory);
            }
        }

        if (auto written = Write(kernel.info); !written) {
            return Result<PlumeGpuKernel>::Failure(written.Error());
        }

        auto text = out_.TryToString(detail::PlumeCompilerAllocator());
        if (!text) {
            return Result<PlumeGpuKernel>::Failure(text.Error());
        }

        kernel.source = Move(text.Value());
        return Result<PlumeGpuKernel>::Success(Move(kernel));
    }

private:
    // ---- 쪽 고르기 ----

    // 단계 쪽이 볼 단계를 고른다(index는 0부터, 이름은 "stage <index + 1>").
    void SelectStage(usize index) noexcept {
        stage_ = index;
        char digits[HlslStageNameBytes];
        usize digitCount = 0;
        usize number = index + 1;
        do {
            digits[digitCount++] = static_cast<char>('0' + number % HlslDecimalBase);
            number /= HlslDecimalBase;
        } while (number != 0 && digitCount < HlslStageNameBytes);

        const char head[] = "stage ";
        usize length = 0;
        for (usize position = 0; head[position] != '\0'; ++position) {
            stageName_[length++] = head[position];
        }

        while (digitCount > 0 && length < HlslStageNameBytes) {
            stageName_[length++] = digits[--digitCount];
        }

        stageNameLength_ = length;
    }

    const PlumeGpuKernelStage& Stage() const noexcept {
        return request_.stages[stage_];
    }

    StringView SideName(HlslSide side) const noexcept {
        switch (side) {
        case HlslSide::Spawn:
            return "spawn";
        case HlslSide::Update:
            return "update";
        case HlslSide::Stage:
            return StringView(stageName_, stageNameLength_);
        }

        return "update";
    }

    const PlumeIrScript& Script(HlslSide side) const noexcept {
        switch (side) {
        case HlslSide::Spawn:
            return *request_.spawn;
        case HlslSide::Update:
            return *request_.update;
        case HlslSide::Stage:
            return *Stage().ir;
        }

        return *request_.update;
    }

    Span<const PlumeGpuKernelExternal> Externals(HlslSide side) const noexcept {
        switch (side) {
        case HlslSide::Spawn:
            return request_.spawnExternals;
        case HlslSide::Update:
            return request_.updateExternals;
        case HlslSide::Stage:
            return Stage().externals;
        }

        return request_.updateExternals;
    }

    Span<const PlumeGpuThreadUniform> ThreadTable(HlslSide side) const noexcept {
        switch (side) {
        case HlslSide::Spawn:
            return request_.spawnThreadUniforms;
        case HlslSide::Update:
            return request_.updateThreadUniforms;
        case HlslSide::Stage:
            return Stage().threadUniforms;
        }

        return request_.updateThreadUniforms;
    }

    // ---- 검사(8.26.2절, 단계는 8.32.7절) ----

    Result<void> Invalid() const noexcept {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> Check() noexcept {
        if (request_.update == nullptr || request_.spawn == nullptr) {
            Log::Error(LogPlumeCompiler, "Plume HLSL backend needs both update and spawn IR");
            return Invalid();
        }

        const PlumeIrScript& update = *request_.update;
        const PlumeIrScript& spawn = *request_.spawn;
        if (update.DataSets().Size() <= HlslParticleDataSet ||
            spawn.DataSets().Size() <= HlslParticleDataSet) {
            Log::Error(LogPlumeCompiler, "Plume HLSL backend needs the particle data set 0");
            return Invalid();
        }

        const PlumeVmDataSetLayout& updateLayout = update.DataSets()[HlslParticleDataSet];
        const PlumeVmDataSetLayout& spawnLayout = spawn.DataSets()[HlslParticleDataSet];
        if (!HlslSameLayout(updateLayout.inputs, updateLayout.outputs) ||
            !HlslSameLayout(spawnLayout.outputs, updateLayout.outputs)) {
            Log::Error(LogPlumeCompiler,
                       "Plume HLSL backend needs update input = update output = spawn output "
                       "layouts for data set 0");
            return Invalid();
        }

        if (auto checked = CheckStageShapes(); !checked) {
            return checked;
        }

        if (auto checked = CheckPorts(); !checked) {
            return checked;
        }

        if (auto checked = CheckScript(HlslSide::Spawn); !checked) {
            return checked;
        }

        if (auto checked = CheckScript(HlslSide::Update); !checked) {
            return checked;
        }

        for (usize index = 0; index < request_.stages.Size(); ++index) {
            SelectStage(index);
            if (auto checked = CheckScript(HlslSide::Stage); !checked) {
                return checked;
            }
        }

        if (auto checked = CheckThreadUniforms(HlslSide::Spawn); !checked) {
            return checked;
        }

        if (auto checked = CheckThreadUniforms(HlslSide::Update); !checked) {
            return checked;
        }

        for (usize index = 0; index < request_.stages.Size(); ++index) {
            SelectStage(index);
            if (auto checked = CheckThreadUniforms(HlslSide::Stage); !checked) {
                return checked;
            }

            if (auto checked = CheckStageWrites(); !checked) {
                return checked;
            }
        }

        return Result<void>::Success();
    }

    uint32 ComponentCount() const noexcept {
        const PlumeVmDataSetLayout& layout = request_.update->DataSets()[HlslParticleDataSet];
        return static_cast<uint32>(layout.outputs[0]) + layout.outputs[1] + layout.outputs[2];
    }

    // 단계 수·IR·정보·플래그·행 자리·상태 성분 검사다(IR 명령을 보기 전 — 8.32.7절 백엔드 검사).
    Result<void> CheckStageShapes() noexcept {
        if (request_.stages.Size() > PlumeGpuKernelMaxStages) {
            Log::Error(LogPlumeCompiler,
                       "Plume HLSL backend: {Count} simulation stages exceed the limit {Limit}",
                       request_.stages.Size(), PlumeGpuKernelMaxStages);
            return Invalid();
        }

        const PlumeVmDataSetLayout& updateLayout = request_.update->DataSets()[HlslParticleDataSet];
        const uint32 components = ComponentCount();
        for (usize index = 0; index < request_.stages.Size(); ++index) {
            SelectStage(index);
            const PlumeGpuKernelStage& stage = Stage();
            const StringView name = SideName(HlslSide::Stage);
            if (stage.ir == nullptr || stage.info == nullptr) {
                Log::Error(LogPlumeCompiler, "Plume HLSL backend: {Stage} has no IR or stage info",
                           name);
                return Invalid();
            }

            const PlumeCompiledSimStageInfo& info = *stage.info;
            if (info.source == PlumeIterationSource::DataPort) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend cannot iterate {Stage} over a data port yet", name);
                return Result<void>::Failure(ErrorCode::Unsupported);
            }

            const bool direct = info.source == PlumeIterationSource::DirectSet;
            if (info.source != PlumeIterationSource::Particles && !direct) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend: {Stage} has an unknown iteration source", name);
                return Invalid();
            }

            const bool contradictory =
                (info.partialParticleUpdate && (!info.writesParticles || info.writesAlive)) ||
                (info.writesAlive && !info.writesParticles) ||
                (direct && (info.writesParticles || info.stateIteration)) ||
                (info.stateIteration && info.writesParticles && !info.partialParticleUpdate);
            if (contradictory) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend: {Stage} has contradictory write flags", name);
                return Invalid();
            }

            if (!direct) {
                const Span<const PlumeVmDataSetLayout> dataSets = stage.ir->DataSets();
                if (dataSets.Size() <= HlslParticleDataSet ||
                    !HlslSameLayout(dataSets[HlslParticleDataSet].inputs, updateLayout.outputs) ||
                    !HlslSameLayout(dataSets[HlslParticleDataSet].outputs, updateLayout.outputs)) {
                    Log::Error(LogPlumeCompiler,
                               "Plume HLSL backend: {Stage} needs the update output layout for "
                               "data set 0",
                               name);
                    return Invalid();
                }
            }

            if (!info.partialParticleUpdate && !stage.partialSlots.IsEmpty()) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend: {Stage} lists partial write slots but doesn't "
                           "update its particles partially",
                           name);
                return Invalid();
            }

            for (usize position = 0; position < stage.partialSlots.Size(); ++position) {
                const uint16 slot = stage.partialSlots[position];
                if (slot >= components ||
                    (position > 0 && stage.partialSlots[position - 1] >= slot)) {
                    Log::Error(LogPlumeCompiler,
                               "Plume HLSL backend: {Stage} partial write slot {Slot} is outside "
                               "{Count} components or out of order",
                               name, slot, components);
                    return Invalid();
                }
            }

            if (info.stateIteration &&
                (info.stateComponent < 0 ||
                 static_cast<uint32>(info.stateComponent) >= updateLayout.outputs[1])) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend: {Stage} state iteration component {Component} is "
                           "outside {Count} int components",
                           name, info.stateComponent, updateLayout.outputs[1]);
                return Invalid();
            }
        }

        return Result<void>::Success();
    }

    // 포트 칸 검사다(08.28-Pu9g1PortGpuFunctions.ko.md 8.28.2절 4항 — 단계도 같은 구역).
    Result<void> CheckPorts() noexcept {
        if (request_.portWords > PlumeGpuKernelMaxPortWords) {
            Log::Error(LogPlumeCompiler,
                       "Plume HLSL backend: {Words} port words exceed the limit {Limit}",
                       request_.portWords, PlumeGpuKernelMaxPortWords);
            return Invalid();
        }

        if (auto checked = CheckExternals(HlslSide::Spawn); !checked) {
            return checked;
        }

        if (auto checked = CheckExternals(HlslSide::Update); !checked) {
            return checked;
        }

        for (usize index = 0; index < request_.stages.Size(); ++index) {
            SelectStage(index);
            if (auto checked = CheckExternals(HlslSide::Stage); !checked) {
                return checked;
            }
        }

        for (usize index = 0; index < request_.includes.Size(); ++index) {
            const StringView include = request_.includes[index];
            if (include.IsEmpty() || include.Data()[0] != '/' ||
                (index > 0 &&
                 StringView::CompareBytes(request_.includes[index - 1], include) >= 0)) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend: port include '{Include}' is empty, not absolute "
                           "or out of order",
                           include);
                return Invalid();
            }
        }

        return Result<void>::Success();
    }

    Result<void> CheckExternals(HlslSide side) const noexcept {
        const PlumeIrScript& script = Script(side);
        const Span<const PlumeGpuKernelExternal> externals = Externals(side);
        if (externals.Size() != script.ExternalCount()) {
            Log::Error(LogPlumeCompiler,
                       "Plume HLSL backend: {Side} IR has {Expected} external functions but the "
                       "request lists {Count}",
                       SideName(side), script.ExternalCount(), externals.Size());
            return Invalid();
        }

        for (usize index = 0; index < externals.Size(); ++index) {
            if (!externals[index].hlsl.IsEmpty() &&
                static_cast<uint32>(externals[index].base) + 1 > request_.portWords) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend: {Side} external function {Index} port word base "
                           "{Base} is outside {Words} port words",
                           SideName(side), index, externals[index].base, request_.portWords);
                return Invalid();
            }
        }

        return Result<void>::Success();
    }

    Result<void> CheckScript(HlslSide side) const noexcept {
        const PlumeIrScript& script = Script(side);
        const Span<const PlumeIrInstruction> instructions = script.Instructions();
        const Span<const PlumeGpuKernelExternal> externals = Externals(side);
        for (uint32 index = 0; index < instructions.Size(); ++index) {
            const PlumeIrInstruction& instruction = instructions[index];
            if (instruction.kind == PlumeIrKind::ExternalCall &&
                externals[instruction.immediate].hlsl.IsEmpty()) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend has no GPU function for external function "
                           "'{Name}' ({Side} IR instruction {Index})",
                           script.External(instruction.immediate).name, SideName(side), index);
                return Result<void>::Failure(ErrorCode::Unsupported);
            }

            if (HlslUsesDataSet(instruction.kind) && instruction.dataSet != HlslParticleDataSet) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend cannot use event data set {DataSet} ({Side} IR "
                           "instruction {Index}) on the GPU",
                           instruction.dataSet, SideName(side), index);
                return Result<void>::Failure(ErrorCode::Unsupported);
            }

            if (instruction.kind == PlumeIrKind::Input && side == HlslSide::Spawn) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend: spawn IR reads the particle data set "
                           "(instruction {Index})",
                           index);
                return Invalid();
            }

            if (instruction.kind == PlumeIrKind::Input && instruction.noAdvance) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend: {Side} IR reads the particle data set without "
                           "advancing (instruction {Index})",
                           SideName(side), index);
                return Invalid();
            }

            // 영속 ID는 생성 thread만 받는다(free ID 목록이 생성 행 차례).
            if (instruction.kind == PlumeIrKind::AcquireId && side != HlslSide::Spawn) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend: {Side} IR acquires a persistent ID "
                           "(instruction {Index})",
                           SideName(side), index);
                return Invalid();
            }
        }

        return Result<void>::Success();
    }

    Result<void> CheckThreadUniforms(HlslSide side) const noexcept {
        const Span<const PlumeIrType> uniforms = Script(side).Uniforms();
        const Span<const PlumeGpuThreadUniform> table = ThreadTable(side);
        for (usize position = 0; position < table.Size(); ++position) {
            const PlumeGpuThreadUniform& entry = table[position];
            if (entry.slot >= uniforms.Size()) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend: {Side} thread uniform slot {Slot} is outside "
                           "{Count} slots",
                           SideName(side), entry.slot, uniforms.Size());
                return Invalid();
            }

            for (usize earlier = 0; earlier < position; ++earlier) {
                if (table[earlier].slot == entry.slot) {
                    Log::Error(LogPlumeCompiler,
                               "Plume HLSL backend: {Side} thread uniform slot {Slot} is listed "
                               "twice",
                               SideName(side), entry.slot);
                    return Invalid();
                }
            }

            const uint8 value = static_cast<uint8>(entry.value);
            if (value >= PlumeGpuThreadValueCount) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend: {Side} thread uniform slot {Slot} has the unknown "
                           "value {Value}",
                           SideName(side), entry.slot, static_cast<uint32>(value));
                return Invalid();
            }

            // 생성 thread는 단계 반복 정보를 모른다(값 5–8 — 말없이 다른 값이 되지 않게).
            if (side == HlslSide::Spawn && HlslIsStageThreadValue(entry.value)) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend: spawn thread uniform slot {Slot} is a simulation "
                           "stage value",
                           entry.slot);
                return Invalid();
            }

            if (side == HlslSide::Update && entry.value != PlumeGpuThreadValue::ExecutionCount) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend: update thread uniform slot {Slot} must be the "
                           "execution count",
                           entry.slot);
                return Invalid();
            }

            if (side == HlslSide::Stage && entry.value != PlumeGpuThreadValue::ExecutionCount &&
                !HlslIsStageThreadValue(entry.value)) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend: {Side} thread uniform slot {Slot} must be the "
                           "execution count or a stage iteration value",
                           SideName(side), entry.slot);
                return Invalid();
            }

            if (uniforms[entry.slot] != HlslThreadValueType(entry.value)) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend: {Side} thread uniform slot {Slot} has type "
                           "{Type}",
                           SideName(side), entry.slot, PlumeIrTypeName(uniforms[entry.slot]));
                return Invalid();
            }
        }

        return Result<void>::Success();
    }

    bool InPartialSlots(uint32 slot) const noexcept {
        for (const uint16 partial : Stage().partialSlots) {
            if (partial == slot) {
                return true;
            }
        }

        return false;
    }

    static bool UsesIds(const PlumeIrScript& script) noexcept {
        return HlslHasKind(script, PlumeIrKind::AcquireId) ||
               HlslHasKind(script, PlumeIrKind::UpdateId);
    }

    // 단계 IR의 쓰기가 저장 방식과 맞는가(8.32.7절 — 쓰기가 말없이 사라지거나 0이 저장되지 않게).
    Result<void> CheckStageWrites() noexcept {
        const PlumeGpuKernelStage& stage = Stage();
        const PlumeCompiledSimStageInfo& info = *stage.info;
        const PlumeIrScript& script = *stage.ir;
        const StringView name = SideName(HlslSide::Stage);
        const Span<const PlumeIrInstruction> instructions = script.Instructions();
        if (info.source == PlumeIterationSource::DirectSet) {
            for (uint32 index = 0; index < instructions.Size(); ++index) {
                if (HlslUsesDataSet(instructions[index].kind)) {
                    Log::Error(LogPlumeCompiler,
                               "Plume HLSL backend: {Stage} iterates a direct set but touches the "
                               "particle data set (instruction {Index})",
                               name, index);
                    return Invalid();
                }
            }

            return Result<void>::Success();
        }

        // 부분 쓰기: 저장할 행 자리마다 Output이 있어야 한다(없으면 빈 행의 0이 저장됨). 행 자리
        // 밖 Output은 쓰지 않은 속성의 커밋(입력 그대로 또는 매 프레임 지우는 타입의 기본값 — UE도
        // 생성 밖 단계에서 그 값을 기본값으로 읽고 부분 쓰기는 쓴 속성만 저장한다,
        // NiagaraHlslTranslator.cpp:3908–3912)이라 저장하지 않는다. 행 자리는 번역의 쓰기 기록
        // (setAttributes)에서 온다.
        if (info.partialParticleUpdate) {
            for (const uint16 slot : stage.partialSlots) {
                bool written = false;
                for (const PlumeIrInstruction& instruction : instructions) {
                    written = written || (instruction.kind == PlumeIrKind::Output &&
                                          RowSlot(instruction) == slot);
                }

                if (!written) {
                    Log::Error(
                        LogPlumeCompiler,
                        "Plume HLSL backend: {Stage} partial write slot {Slot} has no output", name,
                        slot);
                    return Invalid();
                }
            }

            return Result<void>::Success();
        }

        if (!info.writesParticles) {
            return Result<void>::Success();
        }

        // 행 전체·압축 단계는 모든 성분을 정확히 한 번 쓴다.
        const uint32 components = ComponentCount();
        if (!slotUses_.TryResize(components)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (uint32 slot = 0; slot < components; ++slot) {
            slotUses_[slot] = 0;
        }

        for (const PlumeIrInstruction& instruction : instructions) {
            if (instruction.kind == PlumeIrKind::Output) {
                ++slotUses_[RowSlot(instruction)];
            }
        }

        for (uint32 slot = 0; slot < components; ++slot) {
            if (slotUses_[slot] != 1) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend: {Stage} writes row slot {Slot} {Count} times "
                           "(each slot needs one output)",
                           name, slot, slotUses_[slot]);
                return Invalid();
            }
        }

        if (!info.writesAlive) {
            return Result<void>::Success();
        }

        // 압축이 행을 옮기므로 영속 ID를 쓰는 이미터는 ID 표를 고쳐야 한다(8.32.6절).
        if ((UsesIds(*request_.spawn) || UsesIds(*request_.update)) &&
            !HlslHasKind(script, PlumeIrKind::UpdateId)) {
            Log::Error(LogPlumeCompiler,
                       "Plume HLSL backend: {Stage} kills particles without updating their "
                       "persistent IDs",
                       name);
            return Invalid();
        }

        return Result<void>::Success();
    }

    // ---- 서술 ----

    // IR의 데이터셋 0 남김 mask가 상수 참인가(압축 없는 경로 — 8.26.3절).
    static bool KeepsAllRows(const PlumeIrScript& script) noexcept {
        const Span<const PlumeIrInstruction> instructions = script.Instructions();
        for (const PlumeIrInstruction& instruction : instructions) {
            if (instruction.kind != PlumeIrKind::AcquireIndex) {
                continue;
            }

            const PlumeIrInstruction& mask = instructions[script.Operands(instruction)[0].index];
            return mask.kind == PlumeIrKind::Constant && mask.immediate == HlslTrueBits;
        }

        // 남김 명령이 없으면 행을 하나도 남기지 않는다(VM과 같음) — 압축 경로가 그렇게 한다.
        return false;
    }

    static void Scan(const PlumeIrScript& script, PlumeGpuKernelInfo& info) noexcept {
        for (const PlumeIrInstruction& instruction : script.Instructions()) {
            info.usesIds = info.usesIds || instruction.kind == PlumeIrKind::AcquireId ||
                           instruction.kind == PlumeIrKind::UpdateId;
            if (instruction.kind == PlumeIrKind::Compute) {
                info.usesNoise = info.usesNoise || HlslIsNoise(instruction.op);
                info.usesRandom = info.usesRandom || HlslIsRandom(instruction.op);
            }
        }
    }

    PlumeGpuKernelInfo Describe() const noexcept {
        const PlumeVmDataSetLayout& layout = request_.update->DataSets()[HlslParticleDataSet];
        PlumeGpuKernelInfo info;
        info.floatComponents = layout.outputs[0];
        info.intComponents = layout.outputs[1];
        info.halfComponents = layout.outputs[2];
        info.spawnUniformSlots = static_cast<uint32>(request_.spawn->Uniforms().Size());
        info.updateUniformSlots = static_cast<uint32>(request_.update->Uniforms().Size());
        // 단계 압축은 writesAlive가 정한다(퍼뮤테이션 정의) — 여기는 단계 0만 본다.
        info.usesCompaction = !KeepsAllRows(*request_.spawn) || !KeepsAllRows(*request_.update);
        Scan(*request_.spawn, info);
        Scan(*request_.update, info);
        for (const PlumeGpuKernelStage& stage : request_.stages) {
            Scan(*stage.ir, info);
        }

        info.portWords = request_.portWords;
        return info;
    }

    // ---- 원문(8.26.3절, 단계는 8.32.7절) ----

    Result<void> Text(StringView text) noexcept {
        return out_.TryAppend(text);
    }

    Result<void> Value(HlslSide side, uint32 index) noexcept {
        if (auto prefix = out_.TryAppendAscii(HlslValuePrefix(side)); !prefix) {
            return prefix;
        }

        return out_.TryAppendFormat("{}", index);
    }

    Result<void> Hex(uint32 bits) noexcept {
        if (auto head = Text("0x"); !head) {
            return head;
        }

        for (uint32 digit = HlslHexDigits; digit-- > 0;) {
            const uint32 nibble = (bits >> (digit * HlslNibbleBits)) & HlslNibbleMask;
            if (auto written = out_.TryAppendAscii("0123456789ABCDEF"[nibble]); !written) {
                return written;
            }
        }

        return out_.TryAppendAscii('u');
    }

    // int32 상수다(최솟값은 HLSL 리터럴로 쓸 수 없어 식으로).
    Result<void> SignedInt(int32 value) noexcept {
        if (value == NumericLimits<int32>::Min()) {
            return Text("(-2147483647 - 1)");
        }

        return out_.TryAppendFormat("{}", value);
    }

    Result<void> Write(const PlumeGpuKernelInfo& info) noexcept {
        if (auto head = Text("// Plume GPU simulation kernel (generated by the Plume HLSL "
                             "backend).\n");
            !head) {
            return head;
        }

        const bool staged = !request_.stages.IsEmpty();
        const uint32 noCompaction = info.usesCompaction ? 0u : 1u;
        // 정의는 include보다 먼저다(include 안 #if가 본다 — 8.26.3절 1항). 단계가 있으면 압축
        // 여부는 퍼뮤테이션마다 정한다.
        const HlslDefine defines[] = {
            {"PLUME_FLOAT_COMPONENTS", info.floatComponents},
            {"PLUME_INT_COMPONENTS", info.intComponents},
            {"PLUME_HALF_COMPONENTS", info.halfComponents},
            {"PLUME_SPAWN_UNIFORM_SLOTS", info.spawnUniformSlots},
            {"PLUME_UPDATE_UNIFORM_SLOTS", info.updateUniformSlots},
            {"PLUME_NO_COMPACTION", noCompaction},
            {"PLUME_USES_IDS", info.usesIds ? 1u : 0u},
            {"PLUME_USES_PORTS", info.portWords != 0 ? 1u : 0u},
            {"PLUME_PORT_WORDS", info.portWords},
        };
        for (const HlslDefine& define : defines) {
            if (staged && define.name == StringView("PLUME_NO_COMPACTION")) {
                continue;
            }

            if (auto written = out_.TryAppendFormat("#define {} {}\n", define.name, define.value);
                !written) {
                return written;
            }
        }

        if (staged) {
            if (auto block = Permutations(noCompaction); !block) {
                return block;
            }
        }

        if (auto included = Text("#include \"/Engine/Private/Plume/PlumeVmOps.rsh\"\n"
                                 "#include \"/Engine/Private/Plume/PlumeSimulation.rsh\"\n");
            !included) {
            return included;
        }

        // 포트 include는 경로 차례다(8.28.2절 5항).
        for (const StringView include : request_.includes) {
            if (auto written = out_.TryAppendFormat("#include \"{}\"\n", include); !written) {
                return written;
            }
        }

        if (staged) {
            if (auto open = Text("\n#if PLUME_SIMULATION_STAGE == 0"); !open) {
                return open;
            }
        }

        if (auto spawnHead = Text("\nvoid PlumeSpawn(uint e, PlumeSpawnInfo info, inout PlumeRow "
                                  "row) {\n");
            !spawnHead) {
            return spawnHead;
        }

        if (auto body = Function(HlslSide::Spawn); !body) {
            return body;
        }

        if (auto between = Text("}\n\nvoid PlumeUpdate(uint i, uint executionCount, inout "
                                "PlumeRow row) {\n");
            !between) {
            return between;
        }

        if (auto body = Function(HlslSide::Update); !body) {
            return body;
        }

        if (auto entry = Text("}\n\n"
                              "[numthreads(PLUME_THREAD_GROUP_SIZE, 1, 1)]\n"
                              "void PlumeSimulateMain(uint i : SV_DispatchThreadID, uint g : "
                              "SV_GroupIndex) {\n"
                              "    const uint spawnStart = PlumeReadInstanceCount();\n"
                              "    const uint spawnEnd = PlumeSpawnEnd(spawnStart);\n"
                              "    PlumeRow row = PlumeEmptyRow();\n"
                              "    if (i < spawnStart) {\n"
                              "        PlumeUpdate(i, spawnStart, row);\n"
                              "    } else if (i < spawnEnd) {\n"
                              "        PlumeSpawn(i - spawnStart, PlumeFindSpawnInfo(i - "
                              "spawnStart), row);\n"
                              "    }\n\n"
                              "    PlumeCompactAndStore(i, g, spawnEnd, row);\n"
                              "}\n");
            !entry) {
            return entry;
        }

        if (!staged) {
            return Result<void>::Success();
        }

        if (auto close = Text("#endif\n"); !close) {
            return close;
        }

        for (usize index = 0; index < request_.stages.Size(); ++index) {
            SelectStage(index);
            if (auto written = StagePermutation(); !written) {
                return written;
            }
        }

        return Result<void>::Success();
    }

    // 퍼뮤테이션 블록이다(include 앞 — rsh의 정의 검사가 본다, 8.32.7절).
    Result<void> Permutations(uint32 noCompaction) noexcept {
        if (auto head = out_.TryAppendFormat("#define PLUME_STAGE_COUNT {}\n"
                                             "#ifndef PLUME_SIMULATION_STAGE\n"
                                             "#define PLUME_SIMULATION_STAGE 0\n"
                                             "#endif\n"
                                             "#if PLUME_SIMULATION_STAGE == 0\n",
                                             request_.stages.Size());
            !head) {
            return head;
        }

        if (auto zero = PermutationDefines(noCompaction, 0, 0); !zero) {
            return zero;
        }

        for (usize index = 0; index < request_.stages.Size(); ++index) {
            const PlumeGpuKernelStage& stage = request_.stages[index];
            if (auto branch =
                    out_.TryAppendFormat("#elif PLUME_SIMULATION_STAGE == {}\n", index + 1);
                !branch) {
                return branch;
            }

            if (auto defined = PermutationDefines(stage.info->writesAlive ? 0u : 1u,
                                                  stage.info->partialParticleUpdate ? 1u : 0u,
                                                  static_cast<uint32>(stage.ir->Uniforms().Size()));
                !defined) {
                return defined;
            }
        }

        return Text("#else\n"
                    "#error \"Unknown Plume simulation stage permutation\"\n"
                    "#endif\n");
    }

    Result<void> PermutationDefines(uint32 noCompaction, uint32 partial,
                                    uint32 uniformSlots) noexcept {
        return out_.TryAppendFormat("#define PLUME_NO_COMPACTION {}\n"
                                    "#define PLUME_PARTICLE_PARTIAL {}\n"
                                    "#define PLUME_STAGE_UNIFORM_SLOTS {}\n",
                                    noCompaction, partial, uniformSlots);
    }

    // 고른 단계의 함수와 엔트리다(#if PLUME_SIMULATION_STAGE == n 안).
    Result<void> StagePermutation() noexcept {
        const usize number = stage_ + 1;
        if (auto head = out_.TryAppendFormat("\n#if PLUME_SIMULATION_STAGE == {}\n"
                                             "void PlumeStage{}(uint i, uint executionCount, "
                                             "inout PlumeRow row) {{\n",
                                             number, number);
            !head) {
            return head;
        }

        if (auto body = Function(HlslSide::Stage); !body) {
            return body;
        }

        if (auto entry = Text("}\n\n"
                              "[numthreads(PLUME_THREAD_GROUP_X, PLUME_THREAD_GROUP_Y, "
                              "PLUME_THREAD_GROUP_Z)]\n"
                              "void PlumeSimulateMain(uint3 t : SV_DispatchThreadID, uint g : "
                              "SV_GroupIndex) {\n");
            !entry) {
            return entry;
        }

        const PlumeCompiledSimStageInfo& info = *Stage().info;
        if (auto body = info.source == PlumeIterationSource::DirectSet ? DirectSetEntry(number)
                                                                       : ParticlesEntry(number);
            !body) {
            return body;
        }

        return Text("}\n#endif\n");
    }

    // Particles 원천 엔트리 본문이다(8.32.7절 — UE :4155–4302).
    Result<void> ParticlesEntry(usize number) noexcept {
        const PlumeGpuKernelStage& stage = Stage();
        const PlumeCompiledSimStageInfo& info = *stage.info;
        if (auto head =
                out_.TryAppendFormat("    const uint i = t.x + t.y * PlumeStageLinear.x;\n"
                                     "    const uint count = PlumeReadInstanceCount();\n"
                                     "    PlumeRow row = PlumeEmptyRow();\n"
                                     "    {}bool run = i < count;\n",
                                     info.stateIteration ? StringView("") : StringView("const "));
            !head) {
            return head;
        }

        if (info.stateIteration) {
            // 범위 밖 행은 읽지 않는다(부분 쓰기 퍼뮤테이션은 RW 버퍼 — 8.32.7절).
            if (auto state = out_.TryAppendFormat("    if (run) {{\n"
                                                  "        const int state = "
                                                  "asint(PlumeInputInt({}u, i));\n"
                                                  "        run = state >= ",
                                                  info.stateComponent);
                !state) {
                return state;
            }

            if (auto low = SignedInt(info.stateMin); !low) {
                return low;
            }

            if (auto middle = Text(" && state <= "); !middle) {
                return middle;
            }

            if (auto high = SignedInt(info.stateMax); !high) {
                return high;
            }

            if (auto tail = Text(";\n    }\n\n"); !tail) {
                return tail;
            }
        } else if (auto gap = Text("\n"); !gap) {
            return gap;
        }

        if (auto call = out_.TryAppendFormat("    if (run) {{\n"
                                             "        PlumeStage{}(i, count, row);\n"
                                             "    }}\n",
                                             number);
            !call) {
            return call;
        }

        if (!info.writesParticles) {
            return Result<void>::Success();
        }

        if (info.writesAlive) {
            return Text("\n    PlumeCompactAndStore(i, g, count, row);\n"
                        "    PlumeClearDroppedId(i, count, row);\n");
        }

        if (!info.partialParticleUpdate) {
            // 압축 없는 경로: i < count 행을 저장하고 수를 그대로 옮긴다(UE :4105–4115).
            return Text("\n    PlumeCompactAndStore(i, g, count, row);\n");
        }

        // 부분 쓰기: 돈 행의 쓴 자리만 같은 버퍼 제자리에 저장한다(수는 쓰지 않음).
        if (auto open = Text("\n    if (run) {\n"); !open) {
            return open;
        }

        const PlumeVmDataSetLayout& layout = request_.update->DataSets()[HlslParticleDataSet];
        const uint32 floats = layout.outputs[0];
        const uint32 ints = layout.outputs[1];
        for (const uint16 slot : stage.partialSlots) {
            StringView function = "PlumeStoreFloat";
            uint32 component = slot;
            if (slot >= floats + ints) {
                function = "PlumeStoreHalf";
                component = slot - floats - ints;
            } else if (slot >= floats) {
                function = "PlumeStoreInt";
                component = slot - floats;
            }

            if (auto store = out_.TryAppendFormat("        {}({}u, i, row.values[{}]);\n", function,
                                                  component, slot);
                !store) {
                return store;
            }
        }

        return Text("    }\n");
    }

    // DirectSet 원천 엔트리 본문이다(8.32.7절 — 입자에 닿지 않음, UE :4190–4302).
    Result<void> DirectSetEntry(usize number) noexcept {
        const PlumeCompiledSimStageInfo& info = *Stage().info;
        const StringView inside = info.dispatchType == PlumeGpuDispatchType::OneD
                                      ? StringView("i < PlumeStageBounds.x")
                                      : StringView("all(t < PlumeStageBounds.xyz)");
        if (auto head = out_.TryAppendFormat(
                "    const uint i = t.x + t.y * PlumeStageLinear.x + t.z * PlumeStageLinear.y;\n"
                "    const uint count = PlumeStageBounds.x * PlumeStageBounds.y * "
                "PlumeStageBounds.z;\n"
                "    const bool inside = {};\n"
                "    PlumeRow row = PlumeEmptyRow();\n",
                inside);
            !head) {
            return head;
        }

        if (info.elementType == PlumeDirectDispatchElementType::NumThreads) {
            return out_.TryAppendFormat("    if (inside) {{\n"
                                        "        PlumeStage{}(i, count, row);\n"
                                        "    }}\n",
                                        number);
        }

        // 자르지 않는 원소 뜻은 모든 thread가 돌고 밖 thread의 번호는 count다(UE MaxInstances).
        return out_.TryAppendFormat("    PlumeStage{}(inside ? i : count, count, row);\n", number);
    }

    // 단계가 저장하지 않는 효과 명령인가(8.32.7절 — 저장 방식에 따라 거름).
    bool StageDropsEffect(const PlumeIrInstruction& instruction) const noexcept {
        const PlumeCompiledSimStageInfo& info = *Stage().info;
        switch (instruction.kind) {
        case PlumeIrKind::Output:
            return !info.writesParticles ||
                   (info.partialParticleUpdate && !InPartialSlots(RowSlot(instruction)));
        case PlumeIrKind::AcquireIndex:
        case PlumeIrKind::UpdateId:
            return !info.writesAlive;
        case PlumeIrKind::ExternalCall:
        case PlumeIrKind::AcquireId:
        case PlumeIrKind::EnterStat:
        case PlumeIrKind::ExitStat:
        case PlumeIrKind::Constant:
        case PlumeIrKind::Uniform:
        case PlumeIrKind::Compute:
        case PlumeIrKind::Input:
        case PlumeIrKind::ExecIndex:
        case PlumeIrKind::Project:
            return false;
        }

        return false;
    }

    // 효과 명령에서 거꾸로 산 값을 표시한다(VM 백엔드와 같은 규칙).
    Result<void> MarkLive(HlslSide side) noexcept {
        const PlumeIrScript& script = Script(side);
        const Span<const PlumeIrInstruction> instructions = script.Instructions();
        const usize count = instructions.Size();
        if (!live_.TryResize(count)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize index = 0; index < count; ++index) {
            live_[index] = false;
        }

        for (usize index = count; index-- > 0;) {
            const PlumeIrInstruction& instruction = instructions[index];
            if (HlslIsEffect(instruction.kind) &&
                (side != HlslSide::Stage || !StageDropsEffect(instruction))) {
                live_[index] = true;
            }

            if (!live_[index]) {
                continue;
            }

            for (PlumeIrValue operand : script.Operands(instruction)) {
                live_[operand.index] = true;
            }
        }

        return Result<void>::Success();
    }

    Result<void> FillThreadValues(HlslSide side) noexcept {
        const usize slots = Script(side).Uniforms().Size();
        if (!threadValues_.TryResize(slots)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize slot = 0; slot < slots; ++slot) {
            threadValues_[slot] = HlslNoThreadValue;
        }

        for (const PlumeGpuThreadUniform& entry : ThreadTable(side)) {
            threadValues_[entry.slot] = static_cast<uint8>(entry.value);
        }

        return Result<void>::Success();
    }

    Result<void> Function(HlslSide side) noexcept {
        if (auto marked = MarkLive(side); !marked) {
            return marked;
        }

        if (auto filled = FillThreadValues(side); !filled) {
            return filled;
        }

        const PlumeIrScript& script = Script(side);
        const Span<const PlumeIrInstruction> instructions = script.Instructions();
        for (uint32 index = 0; index < instructions.Size(); ++index) {
            if (!live_[index]) {
                continue;
            }

            if (auto emitted = Instruction(script, side, index, instructions[index]); !emitted) {
                return emitted;
            }
        }

        return Result<void>::Success();
    }

    // "    const uint s12 = " 앞부분이다.
    Result<void> Assign(HlslSide side, uint32 index) noexcept {
        if (auto head = Text("    const uint "); !head) {
            return head;
        }

        if (auto name = Value(side, index); !name) {
            return name;
        }

        return Text(" = ");
    }

    Result<void> Operands(const PlumeIrScript& script, HlslSide side,
                          const PlumeIrInstruction& instruction) noexcept {
        const Span<const PlumeIrValue> operands = script.Operands(instruction);
        for (usize position = 0; position < operands.Size(); ++position) {
            if (position != 0) {
                if (auto comma = Text(", "); !comma) {
                    return comma;
                }
            }

            if (auto name = Value(side, operands[position].index); !name) {
                return name;
            }
        }

        return Result<void>::Success();
    }

    // row.values 안 자리다(float 성분, int 성분, half 성분 순서 — PlumeSimulation.rsh PlumeRow).
    uint32 RowSlot(const PlumeIrInstruction& instruction) const noexcept {
        const PlumeVmDataSetLayout& layout = request_.update->DataSets()[HlslParticleDataSet];
        switch (instruction.componentKind) {
        case PlumeVmComponentKind::Float:
            return instruction.immediate;
        case PlumeVmComponentKind::Int32:
            return layout.outputs[0] + instruction.immediate;
        case PlumeVmComponentKind::Half:
            return layout.outputs[0] + layout.outputs[1] + instruction.immediate;
        }

        return instruction.immediate;
    }

    // 스크립트 uniform(thread 값이 아닌 slot)을 읽는 함수다.
    static StringView UniformFunction(HlslSide side) noexcept {
        switch (side) {
        case HlslSide::Spawn:
            return "PlumeSpawnUniform";
        case HlslSide::Update:
            return "PlumeUpdateUniform";
        case HlslSide::Stage:
            return "PlumeStageUniform";
        }

        return "PlumeUpdateUniform";
    }

    Result<void> Instruction(const PlumeIrScript& script, HlslSide side, uint32 index,
                             const PlumeIrInstruction& instruction) noexcept {
        const bool spawn = side == HlslSide::Spawn;
        switch (instruction.kind) {
        case PlumeIrKind::Constant: {
            if (auto head = Assign(side, index); !head) {
                return head;
            }

            if (auto bits = Hex(instruction.immediate); !bits) {
                return bits;
            }

            return Text(";\n");
        }
        case PlumeIrKind::Uniform: {
            if (auto head = Assign(side, index); !head) {
                return head;
            }

            const uint8 thread = threadValues_[instruction.immediate];
            if (thread != HlslNoThreadValue) {
                return out_.TryAppendFormat(
                    "{};\n", HlslThreadExpression(side, static_cast<PlumeGpuThreadValue>(thread)));
            }

            return out_.TryAppendFormat("{}({}u);\n", UniformFunction(side), instruction.immediate);
        }
        case PlumeIrKind::Compute: {
            if (auto head = Assign(side, index); !head) {
                return head;
            }

            if (auto call = out_.TryAppendFormat("PlumeOp_{}(",
                                                 StringView(PlumeVmOpInfoOf(instruction.op).name));
                !call) {
                return call;
            }

            if (auto operands = Operands(script, side, instruction); !operands) {
                return operands;
            }

            if (HlslIsRandom(instruction.op)) {
                // 7.13절 Rand01(seed, r, site) — r은 실행 행, site는 IR 명령 번호(PUD475). 단계는
                // PU10b가 단계 dispatch마다 PlumeUpdateSeedHash를 단계 seed로 채운다(PUD510).
                if (auto extra = out_.TryAppendFormat(
                        ", {}, {}, {}u",
                        spawn ? StringView("info.seedHash") : StringView("PlumeUpdateSeedHash"),
                        spawn ? StringView("info.execIndex") : StringView("i"), index);
                    !extra) {
                    return extra;
                }
            }

            return Text(");\n");
        }
        case PlumeIrKind::Input: {
            if (auto head = Assign(side, index); !head) {
                return head;
            }

            return out_.TryAppendFormat("{}({}u, i);\n",
                                        HlslInputFunction(instruction.componentKind),
                                        instruction.immediate);
        }
        case PlumeIrKind::ExecIndex: {
            if (auto head = Assign(side, index); !head) {
                return head;
            }

            return Text(spawn ? StringView("info.execIndex;\n") : StringView("i;\n"));
        }
        case PlumeIrKind::AcquireId: {
            // 출력 둘(ID index·tag)은 Project 값이 이름 "s<번호>_<출력>"으로 읽는다.
            return out_.TryAppendFormat("    uint s{}_0;\n    uint s{}_1;\n"
                                        "    PlumeAcquireId(e, s{}_0, s{}_1);\n",
                                        index, index, index, index);
        }
        case PlumeIrKind::Project: {
            if (auto head = Assign(side, index); !head) {
                return head;
            }

            if (auto source = Value(side, script.Operands(instruction)[0].index); !source) {
                return source;
            }

            return out_.TryAppendFormat("_{};\n", instruction.immediate);
        }
        case PlumeIrKind::AcquireIndex: {
            if (auto head = Text("    row.keep = "); !head) {
                return head;
            }

            if (auto mask = Operands(script, side, instruction); !mask) {
                return mask;
            }

            return Text(";\n");
        }
        case PlumeIrKind::Output: {
            if (auto head = out_.TryAppendFormat("    row.values[{}] = ", RowSlot(instruction));
                !head) {
                return head;
            }

            if (auto value = Operands(script, side, instruction); !value) {
                return value;
            }

            return Text(";\n");
        }
        case PlumeIrKind::UpdateId: {
            if (auto head = Text("    row.id = "); !head) {
                return head;
            }

            if (auto value = Operands(script, side, instruction); !value) {
                return value;
            }

            return Text(";\n");
        }
        case PlumeIrKind::EnterStat:
        case PlumeIrKind::ExitStat:
            // GPU 시간은 pass 단위다(8.13절) — 원문에 내지 않는다.
            return Result<void>::Success();
        case PlumeIrKind::ExternalCall:
            return ExternalCall(script, side, index, instruction);
        }

        return Result<void>::Success();
    }

    // 포트 GPU 함수 호출이다(8.28.2절 5항): 출력은 "s<번호>_<k>" uint 변수이고 Project가 읽는다.
    Result<void> ExternalCall(const PlumeIrScript& script, HlslSide side, uint32 index,
                              const PlumeIrInstruction& instruction) noexcept {
        const PlumeGpuKernelExternal& external = Externals(side)[instruction.immediate];
        const usize outputs = script.External(instruction.immediate).outputs.Size();
        for (usize output = 0; output < outputs; ++output) {
            if (auto head = Text("    uint "); !head) {
                return head;
            }

            if (auto name = Value(side, index); !name) {
                return name;
            }

            if (auto tail = out_.TryAppendFormat("_{};\n", output); !tail) {
                return tail;
            }
        }

        if (auto call = out_.TryAppendFormat("    {}({}u", external.hlsl, external.base); !call) {
            return call;
        }

        for (const PlumeIrValue operand : script.Operands(instruction)) {
            if (auto comma = Text(", "); !comma) {
                return comma;
            }

            if (auto name = Value(side, operand.index); !name) {
                return name;
            }
        }

        for (usize output = 0; output < outputs; ++output) {
            if (auto comma = Text(", "); !comma) {
                return comma;
            }

            if (auto name = Value(side, index); !name) {
                return name;
            }

            if (auto tail = out_.TryAppendFormat("_{}", output); !tail) {
                return tail;
            }
        }

        return Text(");\n");
    }

    const PlumeGpuKernelRequest& request_;
    StringBuilder<> out_;
    Array<bool> live_;
    Array<uint8> threadValues_;
    Array<uint32> slotUses_;
    // 단계 쪽이 보는 단계(request_.stages 번호)와 그 이름("stage <번호>")이다.
    usize stage_ = 0;
    char stageName_[HlslStageNameBytes] = {};
    usize stageNameLength_ = 0;
};

} // namespace

Result<PlumeGpuKernel> CompilePlumeIrToHlsl(const PlumeGpuKernelRequest& request) noexcept {
    HlslBackend backend(request);
    return backend.Run();
}

} // namespace rocks
