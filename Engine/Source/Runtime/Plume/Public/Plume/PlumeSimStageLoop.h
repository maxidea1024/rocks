#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 시뮬레이션 단계 묶음 반복 하나다(UE FNiagaraSimStageExecutionLoopEditorData — Docs/Design/Plume/
// 08-Simulation/08.32-Pu10aSimulationStages.ko.md 8.32.5절, PUD509). 켜진 단계에서
// stageNameStart부터 stageNameEnd까지를 한 프레임에 numLoops번 되풀이한다(유체 압력 반복 등).
// 컴파일이 이 편집기 자료에서 단계 번호 구간을 만든다.
//
// 사용 예:
//   PlumeSimStageLoop loop;
//   loop.stageNameStart = names.TryIntern("Divergence").Value();
//   loop.stageNameEnd = names.TryIntern("Pressure").Value();
//   loop.numLoops = 8;
//
// 오류: 못 찾는·겹친·모호한 이름, 끝 < 시작, 음수 numLoops는 컴파일 오류 InvalidSimStageLoop다.
//
// 수명: 이미터 버전 EditorOnly 필드로 산다. 이름은 자산 Registry 이름 pool의 이름이다.
ROCKS_STRUCT()
struct PlumeSimStageLoop {
    ROCKS_GENERATED_BODY()

    // 거짓이면 이 묶음을 건너뛴다.
    ROCKS_PROPERTY() bool enabled = true;
    // 되풀이 횟수 int 매개변수 이름이다(빈 이름 = numLoops 값).
    ROCKS_PROPERTY() Name numLoopsBinding;
    // 되풀이 횟수다(0 = 이 구간을 돌지 않음).
    ROCKS_PROPERTY() int32 numLoops = 1;
    // 묶음의 첫·끝 단계 이름이다(둘 중 하나가 비면 건너뛴다).
    ROCKS_PROPERTY() Name stageNameStart;
    ROCKS_PROPERTY() Name stageNameEnd;
};

} // namespace rocks
