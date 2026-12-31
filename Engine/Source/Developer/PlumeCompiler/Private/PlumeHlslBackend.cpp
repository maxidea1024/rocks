#include <PlumeCompiler/PlumeHlslBackend.h>

#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Plume/PlumePortGpuDesc.h>
#include <PlumeVm/PlumeVmOpcode.h>

#include "PlumeCompilerAllocator.h"
#include "PlumeCompilerLog.h"

namespace rocks {

PlumeGpuKernel::PlumeGpuKernel() noexcept : source(detail::PlumeCompilerAllocator()) {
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

// 원문의 어느 함수를 내는가다.
enum class HlslSide : uint8 {
    Spawn,
    Update
};

StringView HlslSideName(HlslSide side) noexcept {
    return side == HlslSide::Spawn ? StringView("spawn") : StringView("update");
}

// 값 이름 접두다(생성 s, 갱신 u — 두 IR의 번호가 겹치지 않게).
char HlslValuePrefix(HlslSide side) noexcept {
    return side == HlslSide::Spawn ? 's' : 'u';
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

PlumeIrType HlslThreadValueType(PlumeGpuThreadValue value) noexcept {
    switch (value) {
    case PlumeGpuThreadValue::ExecutionCount:
    case PlumeGpuThreadValue::SpawnGroup:
    case PlumeGpuThreadValue::TotalSpawnedParticles:
        return PlumeIrType::Int;
    case PlumeGpuThreadValue::SpawnInterval:
    case PlumeGpuThreadValue::InterpStartDt:
        return PlumeIrType::Float;
    }

    return PlumeIrType::Int;
}

// 생성 함수 안에서 thread 값을 읽는 식이다(PlumeSimulation.rsh PlumeSpawnInfo).
StringView HlslSpawnThreadExpression(PlumeGpuThreadValue value) noexcept {
    switch (value) {
    case PlumeGpuThreadValue::ExecutionCount:
        return "info.executionCount";
    case PlumeGpuThreadValue::SpawnInterval:
        return "info.spawnInterval";
    case PlumeGpuThreadValue::InterpStartDt:
        return "info.interpStartDt";
    case PlumeGpuThreadValue::SpawnGroup:
        return "info.spawnGroup";
    case PlumeGpuThreadValue::TotalSpawnedParticles:
        return "info.totalSpawnedParticles";
    }

    return "info.executionCount";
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

class HlslBackend {
public:
    explicit HlslBackend(const PlumeGpuKernelRequest& request) noexcept
        : request_(request), out_(detail::PlumeCompilerAllocator()),
          live_(detail::PlumeCompilerAllocator()), threadValues_(detail::PlumeCompilerAllocator()) {
    }

    Result<PlumeGpuKernel> Run() noexcept {
        if (auto checked = Check(); !checked) {
            return Result<PlumeGpuKernel>::Failure(checked.Error());
        }

        PlumeGpuKernel kernel;
        kernel.info = Describe();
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
    // ---- 검사(8.26.2절) ----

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

        if (auto checked = CheckPorts(); !checked) {
            return checked;
        }

        if (auto checked = CheckScript(spawn, HlslSide::Spawn); !checked) {
            return checked;
        }

        if (auto checked = CheckScript(update, HlslSide::Update); !checked) {
            return checked;
        }

        if (auto checked =
                CheckThreadUniforms(spawn, request_.spawnThreadUniforms, HlslSide::Spawn);
            !checked) {
            return checked;
        }

        return CheckThreadUniforms(update, request_.updateThreadUniforms, HlslSide::Update);
    }

    Span<const PlumeGpuKernelExternal> Externals(HlslSide side) const noexcept {
        return side == HlslSide::Spawn ? request_.spawnExternals : request_.updateExternals;
    }

    // 포트 칸 검사다(08.28-Pu9g1PortGpuFunctions.ko.md 8.28.2절 4항).
    Result<void> CheckPorts() const noexcept {
        if (request_.portWords > PlumeGpuKernelMaxPortWords) {
            Log::Error(LogPlumeCompiler,
                       "Plume HLSL backend: {Words} port words exceed the limit {Limit}",
                       request_.portWords, PlumeGpuKernelMaxPortWords);
            return Invalid();
        }

        const HlslSide sides[] = {HlslSide::Spawn, HlslSide::Update};
        for (const HlslSide side : sides) {
            const PlumeIrScript& script =
                side == HlslSide::Spawn ? *request_.spawn : *request_.update;
            const Span<const PlumeGpuKernelExternal> externals = Externals(side);
            if (externals.Size() != script.ExternalCount()) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend: {Side} IR has {Expected} external functions but "
                           "the request lists {Count}",
                           HlslSideName(side), script.ExternalCount(), externals.Size());
                return Invalid();
            }

            for (usize index = 0; index < externals.Size(); ++index) {
                if (!externals[index].hlsl.IsEmpty() &&
                    static_cast<uint32>(externals[index].base) + 1 > request_.portWords) {
                    Log::Error(LogPlumeCompiler,
                               "Plume HLSL backend: {Side} external function {Index} port word "
                               "base {Base} is outside {Words} port words",
                               HlslSideName(side), index, externals[index].base,
                               request_.portWords);
                    return Invalid();
                }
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

    Result<void> CheckScript(const PlumeIrScript& script, HlslSide side) const noexcept {
        const Span<const PlumeIrInstruction> instructions = script.Instructions();
        const Span<const PlumeGpuKernelExternal> externals = Externals(side);
        for (uint32 index = 0; index < instructions.Size(); ++index) {
            const PlumeIrInstruction& instruction = instructions[index];
            if (instruction.kind == PlumeIrKind::ExternalCall &&
                externals[instruction.immediate].hlsl.IsEmpty()) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend has no GPU function for external function "
                           "'{Name}' ({Side} IR instruction {Index})",
                           script.External(instruction.immediate).name, HlslSideName(side), index);
                return Result<void>::Failure(ErrorCode::Unsupported);
            }

            if (HlslUsesDataSet(instruction.kind) && instruction.dataSet != HlslParticleDataSet) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend cannot use event data set {DataSet} ({Side} IR "
                           "instruction {Index}) on the GPU",
                           instruction.dataSet, HlslSideName(side), index);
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
                           HlslSideName(side), index);
                return Invalid();
            }

            if (instruction.kind == PlumeIrKind::AcquireId && side == HlslSide::Update) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend: update IR acquires a persistent ID "
                           "(instruction {Index})",
                           index);
                return Invalid();
            }
        }

        return Result<void>::Success();
    }

    Result<void> CheckThreadUniforms(const PlumeIrScript& script,
                                     Span<const PlumeGpuThreadUniform> table,
                                     HlslSide side) const noexcept {
        const Span<const PlumeIrType> uniforms = script.Uniforms();
        for (usize position = 0; position < table.Size(); ++position) {
            const PlumeGpuThreadUniform& entry = table[position];
            if (entry.slot >= uniforms.Size()) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend: {Side} thread uniform slot {Slot} is outside "
                           "{Count} slots",
                           HlslSideName(side), entry.slot, uniforms.Size());
                return Invalid();
            }

            for (usize earlier = 0; earlier < position; ++earlier) {
                if (table[earlier].slot == entry.slot) {
                    Log::Error(LogPlumeCompiler,
                               "Plume HLSL backend: {Side} thread uniform slot {Slot} is listed "
                               "twice",
                               HlslSideName(side), entry.slot);
                    return Invalid();
                }
            }

            if (side == HlslSide::Update && entry.value != PlumeGpuThreadValue::ExecutionCount) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend: update thread uniform slot {Slot} must be the "
                           "execution count",
                           entry.slot);
                return Invalid();
            }

            if (uniforms[entry.slot] != HlslThreadValueType(entry.value)) {
                Log::Error(LogPlumeCompiler,
                           "Plume HLSL backend: {Side} thread uniform slot {Slot} has type "
                           "{Type}",
                           HlslSideName(side), entry.slot, PlumeIrTypeName(uniforms[entry.slot]));
                return Invalid();
            }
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
        info.usesCompaction = !KeepsAllRows(*request_.spawn) || !KeepsAllRows(*request_.update);
        Scan(*request_.spawn, info);
        Scan(*request_.update, info);
        info.portWords = request_.portWords;
        return info;
    }

    // ---- 원문(8.26.3절) ----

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

    Result<void> Write(const PlumeGpuKernelInfo& info) noexcept {
        if (auto head = Text("// Plume GPU simulation kernel (generated by the Plume HLSL "
                             "backend).\n");
            !head) {
            return head;
        }

        // 정의는 include보다 먼저다(include 안 #if가 본다 — 8.26.3절 1항).
        const HlslDefine defines[] = {
            {"PLUME_FLOAT_COMPONENTS", info.floatComponents},
            {"PLUME_INT_COMPONENTS", info.intComponents},
            {"PLUME_HALF_COMPONENTS", info.halfComponents},
            {"PLUME_SPAWN_UNIFORM_SLOTS", info.spawnUniformSlots},
            {"PLUME_UPDATE_UNIFORM_SLOTS", info.updateUniformSlots},
            {"PLUME_NO_COMPACTION", info.usesCompaction ? 0u : 1u},
            {"PLUME_USES_IDS", info.usesIds ? 1u : 0u},
            {"PLUME_USES_PORTS", info.portWords != 0 ? 1u : 0u},
            {"PLUME_PORT_WORDS", info.portWords},
        };
        for (const HlslDefine& define : defines) {
            if (auto written = out_.TryAppendFormat("#define {} {}\n", define.name, define.value);
                !written) {
                return written;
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

        if (auto spawnHead = Text("\nvoid PlumeSpawn(uint e, PlumeSpawnInfo info, inout PlumeRow "
                                  "row) {\n");
            !spawnHead) {
            return spawnHead;
        }

        if (auto body = Function(*request_.spawn, request_.spawnThreadUniforms, HlslSide::Spawn);
            !body) {
            return body;
        }

        if (auto between = Text("}\n\nvoid PlumeUpdate(uint i, uint executionCount, inout "
                                "PlumeRow row) {\n");
            !between) {
            return between;
        }

        if (auto body = Function(*request_.update, request_.updateThreadUniforms, HlslSide::Update);
            !body) {
            return body;
        }

        return Text("}\n\n"
                    "[numthreads(PLUME_THREAD_GROUP_SIZE, 1, 1)]\n"
                    "void PlumeSimulateMain(uint i : SV_DispatchThreadID, uint g : "
                    "SV_GroupIndex) {\n"
                    "    const uint spawnStart = PlumeReadInstanceCount();\n"
                    "    const uint spawnEnd = PlumeSpawnEnd(spawnStart);\n"
                    "    PlumeRow row = PlumeEmptyRow();\n"
                    "    if (i < spawnStart) {\n"
                    "        PlumeUpdate(i, spawnStart, row);\n"
                    "    } else if (i < spawnEnd) {\n"
                    "        PlumeSpawn(i - spawnStart, PlumeFindSpawnInfo(i - spawnStart), "
                    "row);\n"
                    "    }\n\n"
                    "    PlumeCompactAndStore(i, g, spawnEnd, row);\n"
                    "}\n");
    }

    // 효과 명령에서 거꾸로 산 값을 표시한다(VM 백엔드와 같은 규칙).
    Result<void> MarkLive(const PlumeIrScript& script) noexcept {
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
            if (HlslIsEffect(instruction.kind)) {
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

    Result<void> FillThreadValues(const PlumeIrScript& script,
                                  Span<const PlumeGpuThreadUniform> table) noexcept {
        const usize slots = script.Uniforms().Size();
        if (!threadValues_.TryResize(slots)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize slot = 0; slot < slots; ++slot) {
            threadValues_[slot] = HlslNoThreadValue;
        }

        for (const PlumeGpuThreadUniform& entry : table) {
            threadValues_[entry.slot] = static_cast<uint8>(entry.value);
        }

        return Result<void>::Success();
    }

    Result<void> Function(const PlumeIrScript& script, Span<const PlumeGpuThreadUniform> table,
                          HlslSide side) noexcept {
        if (auto marked = MarkLive(script); !marked) {
            return marked;
        }

        if (auto filled = FillThreadValues(script, table); !filled) {
            return filled;
        }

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
                const StringView expression =
                    spawn ? HlslSpawnThreadExpression(static_cast<PlumeGpuThreadValue>(thread))
                          : StringView("executionCount");
                return out_.TryAppendFormat("{};\n", expression);
            }

            return out_.TryAppendFormat("{}({}u);\n",
                                        spawn ? StringView("PlumeSpawnUniform")
                                              : StringView("PlumeUpdateUniform"),
                                        instruction.immediate);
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
                // 7.13절 Rand01(seed, r, site) — r은 실행 행, site는 IR 명령 번호(PUD475).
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
};

} // namespace

Result<PlumeGpuKernel> CompilePlumeIrToHlsl(const PlumeGpuKernelRequest& request) noexcept {
    HlslBackend backend(request);
    return backend.Run();
}

} // namespace rocks
