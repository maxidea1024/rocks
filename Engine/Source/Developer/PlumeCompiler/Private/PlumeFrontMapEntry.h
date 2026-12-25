#pragma once

#include "PlumeFrontNone.h"

#include <Core/Text/Name.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 맵 쓰기 하나다(UE FNiagaraParameterMapHistory 쓰기).
struct FrontMapEntry {
    uint32 parent = FrontNone;
    Name name;
    // values_ 자리.
    uint32 value = 0;
    // 떨어진 값 기록(PUD62)만 쓴다: 숨은 기본값 핀 읽기(노드 틀 표의 원래 모드가 Binding·
    // FailIfPreviouslyNotSet이거나 `Engine.` 이름인 읽기와 그 안의 bound 읽기)가 남긴 기록이다.
    // 뒤의 보이는 핀 읽기가 다시 읽으면 내린다. FailIfPreviouslyNotSet의 "앞서 씀"으로 세지 않는다
    // (UE RecordParamMapDefinedAttributeToNamespaceVar의 bDefaultExplicit — 06.12.16 PU4f2c1).
    bool hidden = false;
    // static 타입 핀의 쓰기인가다(쓰는 변수의 선언 — 값의 isStatic은 static이 아닌 변수에 쓴 static
    // 값에도 남는다). static 변수 기록과 static·static 아님 섞임 검사가 쓴다(10.17.2절).
    bool staticWrite = false;
};

} // namespace rocks::plume_compiler_detail
