#pragma once

#include <Core/Text/Name.h>
#include <Plume/PlumeTypeId.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 맵 히스토리 걷기가 노드에서 등록하는 이름 하나다(06.12.17 PU4f2d1b). 모으기 번역이 노드를 낮출 때
// 차례대로 남긴다. 코드 노드는 푼 맵 이름 가운데 알려진 엔진 상수·흔한 입자 속성만 읽기 기록 없이
// 등록한다(UE HandleExternalVariableRead). Assignment는 대상마다 읽기 이름(읽기)과 대상
// 이름(쓰기)이다.
struct FrontWalkTouch {
    // 노드(전역 노드 번호)다.
    uint32 node = 0;
    // 별칭을 푼 이름과 별칭 전 이름이다.
    Name name;
    Name original;
    PlumeTypeId type;
    bool isStatic = false;
    // 읽기 기록을 남긴다(Assignment 읽기 이름 — 입구 평가 대상이 아니다).
    bool read = false;
    // 쓰기 기록을 남긴다(Assignment 대상 쓰기).
    bool write = false;
};

} // namespace rocks::plume_compiler_detail
