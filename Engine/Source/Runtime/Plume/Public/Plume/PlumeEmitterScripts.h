#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Plume/ParticleBindingInput.h>
#include <Plume/PlumeEmitterBoundsCalculators.h>
#include <Plume/PlumeEmitterSimSettings.h>
#include <Plume/PlumeScriptInputPlan.h>
#include <PlumeVm/PlumeVmProgram.h>

namespace rocks {

struct PlumeCompiledEmitterData;
struct PlumeCompiledSystemData;

// 이미터 하나의 입자 스크립트 묶음이다(Docs/Design/Plume/08-Simulation/
// 08.16-Pu5bSimulationCore.ko.md 8.16.8절 PU5b3 구현 세부): 입자 생성·갱신 프로그램, 입력 계획 둘,
// 이미터 설정. 시스템 묶음이 이미터마다 하나 만들고, 그 묶음 인스턴스들의 이미터가 읽기 전용으로
// 함께 쓴다(UE FNiagaraScriptExecutionContext가 가리키는 스크립트 실행 데이터).
//
// 사용 예(묶음 안):
//   PlumeEmitterScripts scripts;
//   if (auto loaded = scripts.Load(data, 0, settings.emitters[0]); !loaded) { return loaded; }
//   ExecutePlumeVm(scripts.UpdateProgram(), args);
//
// 오류(Load): 프로그램 적재 실패·데이터셋이 하나가 아님·uniform 수 ≠ stats.uniformCount·데이터셋 0
// 출력 수 ≠ particleLayout·입력 수 ≠ particleLayout(생성은 입력 없음도 받는다)·매개변수 열이 있음·
// 생성 프로그램이 입력 행을 읽음 CorruptData, 외부
// 함수 Unsupported(PU7), 입력 계획 오류(PlumeScriptInputPlan::Build), OutOfMemory.
// 수명: data(컴파일 결과)는 이 객체보다 오래 살아야 한다. settings는 복사한다(estimate 포인터는
// 그대로 — 가리키는 추정이 묶음보다 오래 산다). 스레드: 읽기는 어느 스레드에서든 된다.
class ROCKS_PLUME_API PlumeEmitterScripts {
public:
    PlumeEmitterScripts() noexcept;

    PlumeEmitterScripts(const PlumeEmitterScripts&) = delete;
    PlumeEmitterScripts& operator=(const PlumeEmitterScripts&) = delete;

    // data의 emitterIndex번째 이미터 입자 스크립트를 읽고 계획을 만든다(한 번만 부른다).
    Result<void> Load(const PlumeCompiledSystemData& data, int32 emitterIndex,
                      const PlumeEmitterSimSettings& settings) noexcept;

    // 컴파일 이미터·이미터 번호·설정이다. 전제: Load가 성공했다.
    const PlumeCompiledEmitterData& Compiled() const noexcept;
    int32 EmitterIndex() const noexcept;
    const PlumeEmitterSimSettings& Settings() const noexcept;

    // 생성 실행의 입력 바인딩이다: 입력 열을 선언했으면 Destination(쓰기 버퍼 — 읽지는 않는다),
    // 없으면 None.
    ParticleBindingInput SpawnInput() const noexcept;

    const PlumeVmProgram& SpawnProgram() const noexcept;
    const PlumeVmProgram& UpdateProgram() const noexcept;
    const PlumeScriptInputPlan& SpawnPlan() const noexcept;
    const PlumeScriptInputPlan& UpdatePlan() const noexcept;

    // 설정 boundsCalculators를 입자 layout 열로 푼 경계 계산기다(8.19.4절).
    const PlumeEmitterBoundsCalculators& BoundsCalculators() const noexcept;

private:
    const PlumeCompiledEmitterData* compiled_ = nullptr;
    int32 emitterIndex_ = -1;
    PlumeEmitterSimSettings settings_;
    PlumeVmProgram spawnProgram_;
    PlumeVmProgram updateProgram_;
    Array<PlumeScriptInputPlan> plans_; // 0 생성, 1 갱신
    ParticleBindingInput spawnInput_ = ParticleBindingInput::None;
    PlumeEmitterBoundsCalculators boundsCalculators_;
};

} // namespace rocks
