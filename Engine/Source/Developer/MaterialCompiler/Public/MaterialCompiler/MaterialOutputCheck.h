#pragma once

#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialLoweringEntry.h>

namespace rocks::material {

// 사용자 출력 노드 하나의 속성 검사다(Docs/Design/Terrain 14.6.1절). 출력 노드는 lowering 함수가
// 없으므로 속성이 잘못된 것(예: "Physical material not set.")은 여기서 진단한다.
struct MaterialOutputCheck {
    // MaterialCustomOutputKind::type과 같은 이름이다(ASCII 대소문자를 구분하지 않는다).
    StringView type;
    // 출력마다 한 번, 입력에 이어진 위쪽 노드를 번역한 뒤 출력 값을 만들기 전에 부른다. 진단만
    // 남기고 출력을 내지 않는다.
    MaterialLoweringFn fn = nullptr;
};

} // namespace rocks::material
