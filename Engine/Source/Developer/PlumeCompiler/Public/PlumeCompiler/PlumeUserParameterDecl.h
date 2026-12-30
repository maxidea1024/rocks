#pragma once

#include <Core/Text/Name.h>
#include <Plume/PlumeTypeId.h>

// 시스템이 노출한 User 매개변수 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e2 요청, 5.3절 User 저장소 layout). uniform 근원 결합(PU4e2c)이
// 쓴다. name은 요청 등록표 NamePool의 이름("User.Scale" 꼴)이다.
//
// 사용 예:
//   const PlumeUserParameterDecl users[] = {{names.TryIntern("User.Scale").Value(),
//                                            PlumeTypes::Float}};
//   request.userParameters = users;
namespace rocks {

struct PlumeUserParameterDecl {
    Name name;
    PlumeTypeId type;
};

} // namespace rocks
