#pragma once

#include <Core/Text/Name.h>
#include <Plume/PlumeTypeId.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 코드 노드 맵 경로 이름을 푼 결과다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.9-OptimizeAndCode.ko.md PU4d4c1·PU4d4c2). type이 무효면 타입 근원이 없는 이름이다.
struct FrontCodeMapName {
    // 별칭을 푼 이름과 별칭 전 이름이다(즉시 상수 후보는 별칭 전 Module.로 가른다).
    Name name;
    Name original;
    PlumeTypeId type;
    bool isStatic = false;
};

} // namespace rocks::plume_compiler_detail
