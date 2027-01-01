#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Plume/PlumeRibbonTessellationSmoothing.h>
#include <Plume/PlumeRibbonVertexData.h>

namespace rocks {

// 장면 표현이 Ribbon 렌더러마다 가진 종류별 상태다(Docs/Design/Plume/10-Renderers/
// 10.21-Pu7eRenderConnection.ko.md 10.21.4절 — UE FNiagaraRendererRibbons의 평활 상태와 dynamic
// data — PlumeRendererState::ribbon). 렌더러 상태를 다시 만들면 새로 생겨 평활이 0이 된다(UE
// render state 다시 만들기와 같은 자리).
// - smoothing: 나눔 평활 상태(PlumeUpdateRibbonTessellationSmoothing — 자료를 만든 tick마다).
// - vertexData: 마지막에 만든 정점 자료. hasData가 거짓이면(입력 조건이 맞지 않음 — 입자 2개
//   미만·위치 열·잇기 순서 없음) 비어 있다.
// - generatedTickSerial: vertexData를 만든(또는 지운) 인스턴스 tick 표지(0은 없음 — 장면 표현의
//   readTickSerial과 다르면 다시 만든다).
// - generationErrorReported: 만들기 오류(OutOfMemory 말고 — 실행 설정과 입자 버퍼가 맞지 않음)를
//   알렸는가(상태 수명 동안 Error 한 번).
//
// 수명: PlumeRendererState가 가진다. 이동만 된다. 스레드: 게임 lane 전용이다.
struct PlumeRibbonRendererState {
    explicit PlumeRibbonRendererState(Allocator& allocator) noexcept : vertexData(allocator) {
    }

    PlumeRibbonTessellationSmoothing smoothing;
    PlumeRibbonVertexData vertexData;
    bool hasData = false;
    uint64 generatedTickSerial = 0;
    bool generationErrorReported = false;
};

} // namespace rocks
