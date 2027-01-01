#pragma once

#include <Base/Guid.h>
#include <Plume/PlumeSimulationStage.h>

// 시스템 합성 요청의 시뮬레이션 단계 하나다(Docs/Design/Plume/08-Simulation/
// 08.32-Pu10aSimulationStages.ko.md 8.32.3절, UE FNiagaraSimulationStageCompilationData). 이미터
// 버전 simStages의 단계를 가리키고 그래프의 단계 출력 노드 id를 더한다. 꺼진 단계도 요청에
// 들어간다(검사·컴파일이 건너뛴다).
//
// 사용 예:
//   PlumeSystemCompileSimStage stage;
//   stage.output = stageOutputNodeId;        // ParticleSimulationStage 역할 Plume.Output
//   stage.stage = &version.simStages[0];     // 출력 노드 stageId가 stage->id와 같다
//
// 오류: 요청 검사가 빈·겹친 id, 없는·역할이 다른 출력 노드, 정의 밖 enum, 잘못된 binding·수,
// 반복 포트 없음, CPU 이미터의 켜진 단계를 막는다(8.32.4절).
//
// 수명: stage는 CompilePlumeSystem 호출 동안 살아 있고 바뀌지 않는다(이름은 요청 등록표의 이름
// pool 이름이다).
namespace rocks {

struct PlumeSystemCompileSimStage {
    // 이미터 그래프의 ParticleSimulationStage 역할 출력 노드 id다(없으면 빈 값 — 검사가
    // OutputNodeMissing을 낸다).
    Guid output;
    // 단계 값이다(null이면 계약 위반 — 검사가 InvalidNodeProperties로 막는다).
    const PlumeSimulationStage* stage = nullptr;
};

} // namespace rocks
