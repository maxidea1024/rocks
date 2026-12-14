#pragma once

#include <Core/Text/Name.h>
#include <Plume/PlumeTypeId.h>

// 이미터 입자 속성 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절 요청
// attributes). name은 요청 등록표 NamePool의 이름("Particles.Position" 꼴)이다.
//
// 사용 예:
//   const PlumeScriptAttribute attributes[] = {{position, PlumeTypes::Position}};
namespace rocks {

struct PlumeScriptAttribute {
    Name name;
    PlumeTypeId type;
};

} // namespace rocks
