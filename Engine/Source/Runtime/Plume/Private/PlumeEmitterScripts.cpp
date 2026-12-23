#include "PlumeAllocator.h"
#include "PlumeProgramChecks.h"

#include <Core/Error.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEmitterScripts.h>

namespace rocks {
namespace {

constexpr usize SpawnPlanIndex = 0;
constexpr usize UpdatePlanIndex = 1;
constexpr uint32 ScriptParticleDataSet = 0;
// 입자 스크립트의 데이터셋 수다(입자만 — 매개변수 열은 시스템 단계뿐, 8.15절).
constexpr uint32 ScriptDataSetCount = 1;

bool HasNoInputs(const PlumeVmDataSetLayout& counts) noexcept {
    return counts.inputs[detail::PlumeKindIndex(PlumeVmComponentKind::Float)] == 0 &&
           counts.inputs[detail::PlumeKindIndex(PlumeVmComponentKind::Int32)] == 0 &&
           counts.inputs[detail::PlumeKindIndex(PlumeVmComponentKind::Half)] == 0;
}

// 입자 스크립트 프로그램을 읽고 계약(데이터셋·uniform·열)을 본다. 출력은 layout 열을 모두 쓴다.
// 갱신은 입력 열이 layout 전체다. 생성은 입력 열이 layout 전체(번역기 — 6.12.4절)이거나 없고(손
// 조립), 입력 행을 읽지 않는다(새 입자에는 앞 값이 없다 — 쓰기 버퍼의 남은 값을 읽으면 결정성이
// 깨진다). 영속 ID layout이면 생성은 acquire_id, 갱신은 update_id를 쓰고, 아니면 둘 다 쓰지 않는다
// (UE 번역기 — 빠지면 죽은 ID가 free 목록으로 돌아가지 않는다).
Result<void> LoadParticleProgram(const PlumeCompiledScriptData& script,
                                 const PlumeDataSetLayout& layout, bool spawn,
                                 PlumeVmProgram& out) noexcept {
    PlumeVmLoadRejection rejection;
    if (auto loaded = PlumeVmProgram::Load(script.bytecode.View(), out, rejection); !loaded) {
        return Result<void>::Failure(loaded.Error() == ErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::CorruptData);
    }

    if (out.ExternalCount() != 0) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (out.DataSetCount() != ScriptDataSetCount || script.parameterLayout.VariableCount() != 0 ||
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

PlumeEmitterScripts::PlumeEmitterScripts() noexcept : plans_(detail::PlumeAllocator()) {
}

Result<void> PlumeEmitterScripts::Load(const PlumeCompiledSystemData& data, int32 emitterIndex,
                                       const PlumeEmitterSimSettings& settings) noexcept {
    const PlumeCompiledEmitterData& emitter = data.emitters[static_cast<usize>(emitterIndex)];
    if (auto loaded =
            LoadParticleProgram(emitter.particleSpawn, emitter.particleLayout, true, spawnProgram_);
        !loaded) {
        return loaded;
    }

    if (auto loaded = LoadParticleProgram(emitter.particleUpdate, emitter.particleLayout, false,
                                          updateProgram_);
        !loaded) {
        return loaded;
    }

    const PlumeCompiledScriptData* const scripts[] = {&emitter.particleSpawn,
                                                      &emitter.particleUpdate};
    for (const PlumeCompiledScriptData* script : scripts) {
        auto plan = PlumeScriptInputPlan::Build(*script, data, emitterIndex);
        if (!plan) {
            return Result<void>::Failure(plan.Error());
        }

        if (auto pushed = plans_.TryPushBack(Move(plan.Value())); !pushed) {
            return pushed;
        }
    }

    if (auto bound = boundsCalculators_.Bind(settings.boundsCalculators, emitter.particleLayout);
        !bound) {
        return bound;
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

const PlumeEmitterBoundsCalculators& PlumeEmitterScripts::BoundsCalculators() const noexcept {
    return boundsCalculators_;
}

} // namespace rocks
