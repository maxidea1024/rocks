#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>

// 스택이 정한 static 입력 값 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절 요청
// staticValues, 6.5절). bool은 0·1, enum은 값이다.
//
// 사용 예:
//   const PlumeStaticValue statics[] = {{useColor, 1}};
namespace rocks {

struct PlumeStaticValue {
    Name name;
    int32 value = 0;
};

} // namespace rocks
