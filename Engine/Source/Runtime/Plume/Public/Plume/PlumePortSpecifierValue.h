#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 포트 함수 호출 노드의 specifier 값 하나다(Docs/Design/Plume/09-DataPorts/
// 09.7-Pu8aPortFoundation.ko.md 9.7.4절, UE FunctionSpecifiers 값). key가 서명에 없으면 컴파일
// 오류(PU8b), 노드에 없는 key는 서명 기본값이다.
ROCKS_STRUCT()
struct PlumePortSpecifierValue {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Name key;
    ROCKS_PROPERTY() Name value;
};

} // namespace rocks
