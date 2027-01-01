#include <Plume/PlumeSimulationStage.h>

#include <Platform/Fatal.h>
#include <Plume/PlumeParameterBindings.h>

namespace rocks {

namespace {

// UE NiagaraSimulationStageLocal 기본 binding 타입·이름이다(NiagaraSimulationStageBase.cpp:17–24).
constexpr StringView SimStageTypeBool = "bool";
constexpr StringView SimStageTypeInt = "int";
constexpr StringView SimStageStateRoot = "StateIndex";

// 값 binding을 int 기본값으로 만든다. 값 자리는 생성자가 잡았으므로 실패는 코드 결함이다.
void SimStageSetDefaultInt(PlumeParameterBindingWithValue& binding, int32 value) noexcept {
    if (!PlumeSetBindingInt(binding, value)) {
        platform::Fatal("PlumeSimulationStage default binding value could not be written");
    }
}

} // namespace

PlumeSimulationStage::PlumeSimulationStage(Allocator& allocator) noexcept
    : enabledBinding(allocator, StringView(), SimStageTypeBool),
      numIterations(allocator, SimStageTypeInt), dataPort(allocator),
      particleIterationStateBinding(allocator, SimStageStateRoot, SimStageTypeInt),
      overrideGpuDispatchNumThreadsX(allocator, SimStageTypeInt),
      overrideGpuDispatchNumThreadsY(allocator, SimStageTypeInt),
      overrideGpuDispatchNumThreadsZ(allocator, SimStageTypeInt),
      elementCountX(allocator, SimStageTypeInt), elementCountY(allocator, SimStageTypeInt),
      elementCountZ(allocator, SimStageTypeInt) {
    // UE PostInitProperties(NiagaraSimulationStageBase.cpp:172–215): 상태 binding은 Particles
    // 원천, 반복 1, thread 64·1·1, 원소 수 0(값 binding 생성자가 0으로 채움).
    particleIterationStateBinding.source = PlumeBindingSource::ExplicitParticles;
    SimStageSetDefaultInt(numIterations, 1);
    SimStageSetDefaultInt(overrideGpuDispatchNumThreadsX, 64);
    SimStageSetDefaultInt(overrideGpuDispatchNumThreadsY, 1);
    SimStageSetDefaultInt(overrideGpuDispatchNumThreadsZ, 1);
}

} // namespace rocks
