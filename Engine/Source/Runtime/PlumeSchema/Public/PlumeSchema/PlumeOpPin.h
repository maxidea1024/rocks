#pragma once

#include <Core/Text/StringView.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

// 내장 연산의 입력·출력 핀 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.11.4절, UE
// FNiagaraOpInOutInfo). 이름이 핀 키·표시 이름이다. defaultValue는 UE 기본값 문자열 그대로이고
// (예: "0.0", "true") 값 편집기(PU16)가 풀이한다. 문자열은 정적 data다.
struct PlumeOpPin {
    StringView name;
    PlumeTypeId type;
    bool isStatic = false;
    StringView defaultValue;
};

} // namespace rocks
