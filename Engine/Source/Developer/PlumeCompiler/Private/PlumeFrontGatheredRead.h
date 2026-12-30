#pragma once

#include <Core/Text/Name.h>
#include <Plume/PlumeTypeId.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 그래프가 다룬 맵 이름 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.9-OptimizeAndCode.ko.md PU4d4c1 — 모은 표). MapGet 읽기, MapSet 쓰기, Plume.Input 이름을
// 모은다. 모으기 번역이 모은 표를 다음 번역이 받아 코드 노드 맵 읽기의 타입·기본값 근원으로 쓴다.
struct FrontGatheredRead {
    // 별칭을 푼 맵 이름이다.
    Name name;
    PlumeTypeId type;
    bool isStatic = false;
    // 저장 기본값 byte가 있는가(FrontGatheredTable의 byte 범위 — 핀 연결 기본값은 담지 않는다).
    bool hasDefault = false;
    uint32 defaultOffset = 0;
    uint32 defaultSize = 0;
    // static 이름의 기본값이다(연결 기본값도 static 상수라 담는다).
    int32 staticFallback = 0;
};

} // namespace rocks::plume_compiler_detail
