#pragma once

#include <Core/Text/StringView.h>

namespace rocks {

// 포트 함수 specifier 하나다(Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md 9.7.2절,
// UE FunctionSpecifiers). 호출 노드가 값을 주지 않으면 defaultValue다. key는 서명 안 고유다.
struct PlumePortSpecifier {
    StringView key;
    StringView defaultValue;
};

} // namespace rocks
