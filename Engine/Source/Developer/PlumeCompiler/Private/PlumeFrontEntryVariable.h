#pragma once

#include "PlumeFrontNone.h"

#include <Base/Guid.h>
#include <Core/Text/Name.h>
#include <Plume/PlumeTypeId.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 맵 히스토리 변수
// 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.17-InitializeParticle.ko.md PU4f2d1b — UE
// FNiagaraParameterMapHistory의 변수·첫 쓰기 기록·읽기 기록). 표 자리 차례가 히스토리 등록 차례다.
struct FrontEntryVariable {
    // 별칭을 푼 이름과 별칭 전 이름(UE VariablesWithOriginalAliasesIntact — Module. 별칭이 있는
    // 등록을 만나면 그것으로 바뀐다)이다.
    Name name;
    Name original;
    // 처음 등록의 타입이다. 무효면 타입을 모른다.
    PlumeTypeId type;
    bool isStatic = false;
    // 앞 쓰기 없는 읽기가 하나라도 있다(UE IsVariableWriteBeforeRead의 반대).
    bool readFirst = false;
    // Plume.Assignment 읽기 이름이다(입구 평가 대상이 아니다).
    bool assignment = false;
    // 쓰기 기록 수다(MapSet 쓰기와 처음 등록의 기본값 핀 — UE PerVariableWriteHistory). 걷기만
    // 쓴다.
    uint32 writes = 0;
    // 첫 접촉 핀이 있다(처음 등록이 MapGet 읽기 — UE GetDefaultValuePin). 그 MapGet의 틀 경로
    // (표의 경로 자리)·노드·출력 핀이다.
    bool hasPin = false;
    uint32 pathOffset = 0;
    uint32 pathCount = 0;
    Guid node;
    Name output;
    // 첫 접촉 기본값 핀에 연결이 있다. 숨김은 그 MapGet 그래프 표로 본 숨은 핀이다(UE
    // SynchronizeDefaultInputPin).
    bool pinLinked = false;
    bool hidden = true;
    // 첫 접촉 기본값 핀 저장 값 byte(표의 byte 자리)다. 없으면 hasStored가 거짓이다.
    bool hasStored = false;
    uint32 storedOffset = 0;
    uint32 storedSize = 0;
};

} // namespace rocks::plume_compiler_detail
