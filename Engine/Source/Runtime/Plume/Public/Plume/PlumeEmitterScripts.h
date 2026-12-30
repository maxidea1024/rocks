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
struct PlumeCompiledScriptData;
struct PlumeCompiledSystemData;

// 이미터 입자 스크립트 번호다(PlumeEmitterScripts::Script·Program — 생성, 갱신, 그 뒤 처리기 차례).
// 포트 결합 테이블도 같은 번호를 쓴다(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md
// 9.10.5절).
inline constexpr usize PlumeEmitterSpawnScript = 0;
inline constexpr usize PlumeEmitterUpdateScript = 1;
inline constexpr usize PlumeEmitterFirstHandlerScript = 2;

// 이미터 하나의 입자 스크립트 묶음이다(Docs/Design/Plume/08-Simulation/
// 08.16-Pu5bSimulationCore.ko.md 8.16.8절 PU5b3 구현 세부): 입자 생성·갱신 프로그램, 이벤트 처리기
// 프로그램(처리기 차례 — 08.21.5절), 입력 계획(생성·갱신·처리기), 이미터 설정. 시스템 묶음이
// 이미터마다 하나 만들고, 그 묶음 인스턴스들의 이미터가 읽기 전용으로 함께 쓴다(UE
// FNiagaraScriptExecutionContext가 가리키는 스크립트 실행 데이터).
//
// 사용 예(묶음 안):
//   PlumeEmitterScripts scripts;
//   if (auto loaded = scripts.Load(data, 0, settings.emitters[0]); !loaded) { return loaded; }
//   ExecutePlumeVm(scripts.UpdateProgram(), args);
//
// 오류(Load): 프로그램 적재 실패·uniform 수 ≠ stats.uniformCount·데이터셋 0 출력 수 ≠
// particleLayout·입력 수 ≠ particleLayout(생성은 입력 없음도 받는다)·매개변수 열이 있음·생성
// 프로그램이 입력 행을 읽음·영속 ID layout인데 id 타입 Particles.ID가 없음 CorruptData. 이벤트
// 계약(08.21.4절 로드 때 검사)도 CorruptData다: 생성·갱신 프로그램 데이터셋 수 ≠ 1 + 그 스크립트를
// 쓰는 생성기 수, 생성기 데이터셋이 입력을 갖거나 생성기 layout 열을 모두 쓰지 않거나
// acquire_index를 쓰지 않음, 처리기 프로그램 데이터셋 수가 1·2가 아님, 2인데 원천이 없거나 데이터셋
// 1이 출력을 갖거나 입력 수 ≠ 원천 생성기 layout이거나 행을 넘겨 읽음(noadvance만 — 모든 행이 같은
// 이벤트 행), 처리기 계획이 이전 값 사본을 가짐. 외부 함수 선언이 컴파일 externals와 어긋남(수·
// portSlot·이름·원소·근원 범위 — 09-DataPorts/09.10-Pu8dPortRuntime.ko.md 9.10.5절), 입력 계획
// 오류(PlumeScriptInputPlan::Build), OutOfMemory. 수명: data(컴파일 결과)는 이 객체보다 오래 살아야
// 한다. settings는 복사한다(estimate 포인터는 그대로 — 가리키는 추정이 묶음보다 오래 산다). 스레드:
// 읽기는 어느 스레드에서든 된다.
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

    // 처리기 스크립트 수·프로그램·계획이다(Compiled().eventHandlers 차례). 처리기 프로그램
    // 데이터셋 0은 갱신처럼 입자 layout 전체를 읽고 쓴다. 전제: index < HandlerCount().
    usize HandlerCount() const noexcept;
    const PlumeVmProgram& HandlerProgram(usize index) const noexcept;
    const PlumeScriptInputPlan& HandlerPlan(usize index) const noexcept;
    // 처리기 프로그램이 이벤트 데이터셋 1을 읽는가(ReadEvent가 있음 — 없으면 이벤트 바인딩이 없다).
    bool HandlerReadsEvent(usize index) const noexcept;

    // 입자 스크립트 수(생성·갱신·처리기 — 2 + HandlerCount())와 번호별 컴파일 스크립트·프로그램이다
    // (번호는 PlumeEmitterSpawnScript 등 — 포트 결합이 쓴다). 전제: script < ScriptCount().
    usize ScriptCount() const noexcept;
    const PlumeCompiledScriptData& Script(usize script) const noexcept;
    const PlumeVmProgram& Program(usize script) const noexcept;

    // 영속 ID 열이다(Particles.ID index 성분의 입자 layout int32 열 — 영속 ID가 아니면 -1).
    int32 IdColumn() const noexcept;

    // 설정 boundsCalculators를 입자 layout 열로 푼 경계 계산기다(8.19.4절).
    const PlumeEmitterBoundsCalculators& BoundsCalculators() const noexcept;

private:
    const PlumeCompiledEmitterData* compiled_ = nullptr;
    int32 emitterIndex_ = -1;
    PlumeEmitterSimSettings settings_;
    PlumeVmProgram spawnProgram_;
    PlumeVmProgram updateProgram_;
    Array<PlumeVmProgram> handlerPrograms_;
    Array<PlumeScriptInputPlan> plans_; // 0 생성, 1 갱신, 2부터 처리기 차례
    ParticleBindingInput spawnInput_ = ParticleBindingInput::None;
    int32 idColumn_ = -1;
    PlumeEmitterBoundsCalculators boundsCalculators_;
};

} // namespace rocks
