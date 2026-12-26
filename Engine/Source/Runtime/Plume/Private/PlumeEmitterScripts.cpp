#include "PlumeAllocator.h"
#include "PlumePortChecks.h"
#include "PlumeProgramChecks.h"

#include <Core/Error.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEmitterScripts.h>
#include <Plume/PlumeTypeId.h>
#include <PlumeVm/PlumeVmProgram.h>

namespace rocks {
namespace {

constexpr usize SpawnPlanIndex = 0;
constexpr usize UpdatePlanIndex = 1;
constexpr usize FirstHandlerPlanIndex = 2;
constexpr uint32 ScriptParticleDataSet = 0;
// 입자 스크립트의 입자 데이터셋 수다(매개변수 열은 시스템 단계뿐, 8.15절 — 그 뒤 데이터셋은
// 이벤트다, 08.21.3절).
constexpr uint32 ScriptDataSetCount = 1;
// 처리기 프로그램의 이벤트 데이터셋 번호다(ReadEvent가 있을 때만).
constexpr uint32 HandlerEventDataSet = 1;
// 영속 ID 속성 이름이다(컴파일러가 영속 ID 이미터에 넣는다 — 06.12.11 PU4e2).
constexpr StringView PersistentIdName = "Particles.ID";

// 입자 프로그램 종류다.
enum class ParticleProgramKind : uint8 {
    Spawn,
    Update,
    Handler
};

bool HasNoOutputs(const PlumeVmDataSetLayout& counts) noexcept {
    return counts.outputs[detail::PlumeKindIndex(PlumeVmComponentKind::Float)] == 0 &&
           counts.outputs[detail::PlumeKindIndex(PlumeVmComponentKind::Int32)] == 0 &&
           counts.outputs[detail::PlumeKindIndex(PlumeVmComponentKind::Half)] == 0;
}

bool HasNoInputs(const PlumeVmDataSetLayout& counts) noexcept {
    return counts.inputs[detail::PlumeKindIndex(PlumeVmComponentKind::Float)] == 0 &&
           counts.inputs[detail::PlumeKindIndex(PlumeVmComponentKind::Int32)] == 0 &&
           counts.inputs[detail::PlumeKindIndex(PlumeVmComponentKind::Half)] == 0;
}

// 생성·갱신 프로그램의 이벤트 데이터셋 계약이다(08.21.4절 로드 때 검사): 데이터셋 수 = 1 + 그
// 스크립트를 쓰는 생성기 수, 생성기 데이터셋마다 입력 없음·생성기 layout 열을 모두 씀·
// acquire_index로 남길 행을 정함(조건 — 번역기 CommitEvents). 데이터셋 번호는 1 이상이고 겹치지
// 않는다(리더 CompiledReadDenseDataSets와 같은 계약 — 손으로 만든 결과도 여기서 다시 본다. 0이면
// BindWriterEvents가 입자 바인딩을 덮어쓴다).
bool WriterEventsMatch(const PlumeVmProgram& program, const PlumeCompiledEmitterData& emitter,
                       bool spawn) noexcept {
    uint32 used = 0;
    uint32 seen = 0;
    for (const PlumeCompiledEventGeneratorData& generator : emitter.eventGenerators) {
        const int32 dataSet = spawn ? generator.spawnDataSet : generator.updateDataSet;
        if (dataSet < 0) {
            continue;
        }

        ++used;
        const uint32 index = static_cast<uint32>(dataSet);
        if (index < ScriptDataSetCount || index >= PlumeVmMaxDataSets ||
            (seen & (1u << index)) != 0) {
            return false;
        }

        seen |= 1u << index;
        if (index >= program.DataSetCount() || !HasNoInputs(program.DataSet(index)) ||
            !detail::PlumeWritesEveryColumn(program, index, generator.layout) ||
            !program.UsesAcquireIndex(index)) {
            return false;
        }
    }

    return program.DataSetCount() == ScriptDataSetCount + used;
}

// 처리기 프로그램의 이벤트 데이터셋 계약이다(08.21.4절 로드 때 검사): 데이터셋 1개(ReadEvent 없음)
// 또는 2개. 2개면 원천 생성기가 있고, 데이터셋 1은 출력이 없고 입력 수가 원천 생성기 layout과 같고
// noadvance로만 읽는다.
bool HandlerEventsMatch(const PlumeVmProgram& program, const PlumeCompiledSystemData& data,
                        const PlumeCompiledEventHandlerData& handler) noexcept {
    if (program.DataSetCount() == ScriptDataSetCount) {
        return true;
    }

    if (program.DataSetCount() != ScriptDataSetCount + 1 || handler.sourceEmitter < 0 ||
        handler.sourceGenerator < 0) {
        return false;
    }

    const PlumeCompiledEmitterData& source =
        data.emitters[static_cast<usize>(handler.sourceEmitter)];
    const PlumeCompiledEventGeneratorData& generator =
        source.eventGenerators[static_cast<usize>(handler.sourceGenerator)];
    const PlumeVmDataSetLayout& counts = program.DataSet(HandlerEventDataSet);
    return HasNoOutputs(counts) && detail::PlumeInputsMatch(counts, generator.layout) &&
           !program.ReadsInputRows(HandlerEventDataSet) &&
           !program.UsesAcquireIndex(HandlerEventDataSet);
}

// 입자 스크립트 프로그램을 읽고 계약(데이터셋·uniform·열)을 본다. 출력은 layout 열을 모두 쓴다.
// 갱신·처리기는 입력 열이 layout 전체다. 생성은 입력 열이 layout 전체(번역기 — 6.12.4절)이거나
// 없고(손 조립), 입력 행을 읽지 않는다(새 입자에는 앞 값이 없다 — 쓰기 버퍼의 남은 값을 읽으면
// 결정성이 깨진다). 영속 ID layout이면 생성은 acquire_id, 갱신·처리기는 update_id를 쓰고, 아니면 둘
// 다 쓰지 않는다(UE 번역기 — 빠지면 죽은 ID가 free 목록으로 돌아가지 않는다). 이벤트 데이터셋은
// 위 두 계약 함수가 본다.
Result<void> LoadParticleProgram(const PlumeCompiledSystemData& data,
                                 const PlumeCompiledEmitterData& emitter,
                                 const PlumeCompiledScriptData& script, ParticleProgramKind kind,
                                 const PlumeCompiledEventHandlerData* handler,
                                 PlumeVmProgram& out) noexcept {
    const PlumeDataSetLayout& layout = emitter.particleLayout;
    const bool spawn = kind == ParticleProgramKind::Spawn;
    PlumeVmLoadRejection rejection;
    if (auto loaded = PlumeVmProgram::Load(script.bytecode.View(), out, rejection); !loaded) {
        return Result<void>::Failure(loaded.Error() == ErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::CorruptData);
    }

    // 외부 함수 선언은 컴파일 externals와 같아야 한다(09.10.5절 대조 — 결합이 번호로 묶는다).
    if (!detail::PlumeExternalsMatch(out, script, data)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const bool eventsMatch = kind == ParticleProgramKind::Handler
                                 ? HandlerEventsMatch(out, data, *handler)
                                 : WriterEventsMatch(out, emitter, spawn);
    if (!eventsMatch || script.parameterLayout.VariableCount() != 0 ||
        out.UniformCount() != script.stats.uniformCount ||
        !detail::PlumeWritesEveryColumn(out, ScriptParticleDataSet, layout)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const PlumeVmDataSetLayout& counts = out.DataSet(ScriptParticleDataSet);
    const bool inputsMatch = detail::PlumeInputsMatch(counts, layout);
    if (!inputsMatch && !(spawn && HasNoInputs(counts))) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (spawn && (out.ReadsInputRows(ScriptParticleDataSet) ||
                  out.ReadsInputFirstRow(ScriptParticleDataSet))) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const bool ids = layout.RequiresPersistentIds();
    const bool acquires = out.UsesAcquireId(ScriptParticleDataSet);
    const bool updates = out.UsesUpdateId(ScriptParticleDataSet);
    if (spawn ? (acquires != ids || updates != ids) : (acquires || updates != ids)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return Result<void>::Success();
}

} // namespace

PlumeEmitterScripts::PlumeEmitterScripts() noexcept
    : handlerPrograms_(detail::PlumeAllocator()), plans_(detail::PlumeAllocator()) {
}

Result<void> PlumeEmitterScripts::Load(const PlumeCompiledSystemData& data, int32 emitterIndex,
                                       const PlumeEmitterSimSettings& settings) noexcept {
    const PlumeCompiledEmitterData& emitter = data.emitters[static_cast<usize>(emitterIndex)];
    if (auto loaded = LoadParticleProgram(data, emitter, emitter.particleSpawn,
                                          ParticleProgramKind::Spawn, nullptr, spawnProgram_);
        !loaded) {
        return loaded;
    }

    if (auto loaded = LoadParticleProgram(data, emitter, emitter.particleUpdate,
                                          ParticleProgramKind::Update, nullptr, updateProgram_);
        !loaded) {
        return loaded;
    }

    // 처리기와 처리기 스크립트는 읽기가 같은 수로 맞췄다(08.21.4절).
    for (usize index = 0; index < emitter.eventHandlerScripts.Size(); ++index) {
        PlumeVmProgram program;
        if (auto loaded = LoadParticleProgram(data, emitter, emitter.eventHandlerScripts[index],
                                              ParticleProgramKind::Handler,
                                              &emitter.eventHandlers[index], program);
            !loaded) {
            return loaded;
        }

        if (auto pushed = handlerPrograms_.TryPushBack(Move(program)); !pushed) {
            return pushed;
        }
    }

    const auto addPlan = [&](const PlumeCompiledScriptData& script) noexcept {
        auto plan = PlumeScriptInputPlan::Build(script, data, emitterIndex);
        if (!plan) {
            return Result<void>::Failure(plan.Error());
        }

        return plans_.TryPushBack(Move(plan.Value()));
    };

    if (auto added = addPlan(emitter.particleSpawn); !added) {
        return added;
    }

    if (auto added = addPlan(emitter.particleUpdate); !added) {
        return added;
    }

    for (const PlumeCompiledScriptData& script : emitter.eventHandlerScripts) {
        if (auto added = addPlan(script); !added) {
            return added;
        }

        // 이전 값 사본은 보간 생성 link 생성 스크립트에만 생긴다(08.21.5절 처리기 uniform).
        if (plans_.Last().HasPreviousCopies()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    if (auto bound = boundsCalculators_.Bind(settings.boundsCalculators, emitter.particleLayout);
        !bound) {
        return bound;
    }

    // 영속 ID 열(처리기 버퍼가 처리하지 않는 행의 ID를 옮긴다 — 08.21.5절)이다.
    idColumn_ = -1;
    if (emitter.particleLayout.RequiresPersistentIds()) {
        auto found = emitter.particleLayout.FindVariable(PersistentIdName);
        if (!found || emitter.particleLayout.Variable(found.Value()).type != PlumeTypes::Id) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        idColumn_ = static_cast<int32>(emitter.particleLayout.Variable(found.Value()).int32Start);
    }

    spawnInput_ = HasNoInputs(spawnProgram_.DataSet(ScriptParticleDataSet))
                      ? ParticleBindingInput::None
                      : ParticleBindingInput::Destination;
    compiled_ = &emitter;
    emitterIndex_ = emitterIndex;
    settings_ = settings;
    // 서술은 Load 동안만 유효하다(열 번호로 풀어 boundsCalculators_에 두었다).
    settings_.boundsCalculators = {};
    return Result<void>::Success();
}

const PlumeCompiledEmitterData& PlumeEmitterScripts::Compiled() const noexcept {
    return *compiled_;
}

int32 PlumeEmitterScripts::EmitterIndex() const noexcept {
    return emitterIndex_;
}

const PlumeEmitterSimSettings& PlumeEmitterScripts::Settings() const noexcept {
    return settings_;
}

ParticleBindingInput PlumeEmitterScripts::SpawnInput() const noexcept {
    return spawnInput_;
}

const PlumeVmProgram& PlumeEmitterScripts::SpawnProgram() const noexcept {
    return spawnProgram_;
}

const PlumeVmProgram& PlumeEmitterScripts::UpdateProgram() const noexcept {
    return updateProgram_;
}

const PlumeScriptInputPlan& PlumeEmitterScripts::SpawnPlan() const noexcept {
    return plans_[SpawnPlanIndex];
}

const PlumeScriptInputPlan& PlumeEmitterScripts::UpdatePlan() const noexcept {
    return plans_[UpdatePlanIndex];
}

usize PlumeEmitterScripts::HandlerCount() const noexcept {
    return handlerPrograms_.Size();
}

const PlumeVmProgram& PlumeEmitterScripts::HandlerProgram(usize index) const noexcept {
    return handlerPrograms_[index];
}

const PlumeScriptInputPlan& PlumeEmitterScripts::HandlerPlan(usize index) const noexcept {
    return plans_[FirstHandlerPlanIndex + index];
}

bool PlumeEmitterScripts::HandlerReadsEvent(usize index) const noexcept {
    return handlerPrograms_[index].DataSetCount() > ScriptDataSetCount;
}

usize PlumeEmitterScripts::ScriptCount() const noexcept {
    return PlumeEmitterFirstHandlerScript + handlerPrograms_.Size();
}

const PlumeCompiledScriptData& PlumeEmitterScripts::Script(usize script) const noexcept {
    if (script == PlumeEmitterSpawnScript) {
        return compiled_->particleSpawn;
    }

    if (script == PlumeEmitterUpdateScript) {
        return compiled_->particleUpdate;
    }

    return compiled_->eventHandlerScripts[script - PlumeEmitterFirstHandlerScript];
}

const PlumeVmProgram& PlumeEmitterScripts::Program(usize script) const noexcept {
    if (script == PlumeEmitterSpawnScript) {
        return spawnProgram_;
    }

    if (script == PlumeEmitterUpdateScript) {
        return updateProgram_;
    }

    return handlerPrograms_[script - PlumeEmitterFirstHandlerScript];
}

int32 PlumeEmitterScripts::IdColumn() const noexcept {
    return idColumn_;
}

const PlumeEmitterBoundsCalculators& PlumeEmitterScripts::BoundsCalculators() const noexcept {
    return boundsCalculators_;
}

} // namespace rocks
