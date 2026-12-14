#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 속성에 담긴 핀 하나다(6.11.3절 — Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md). 동적 핀
// 함수가 키 = name으로 핀을 만든다(이름 빈 값·겹침·모르는 타입은 InvalidArgument). type은 Plume
// 타입 등록표 이름("float"·"vec3"…)이고 isStatic이면 정적 핀이다 (bool·int·enum만).
ROCKS_STRUCT()
struct PlumeGraphPin {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Name name;
    ROCKS_PROPERTY() Name type;
    ROCKS_PROPERTY() bool isStatic = false;
};

} // namespace rocks
