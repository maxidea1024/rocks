#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// Switches 범주 노드 속성의 열거다(Docs/Design/MaterialSystem 19.13.2절). 값 번호와 뜻은
// UE 5.8 열거와 같고 이름은 UE 접두를 뗀 나머지다. UE의 숨은 값과 _MAX 표지는 두지 않는다. 저장
// 형식이라 바꾸지 않는다.
namespace rocks::material {

// FormatFactCondition 값이다(UE EDataDrivenShaderPlatformInfoCondition —
// RE/Public/Materials/MaterialExpressionDataDrivenShaderPlatformInfoSwitch.h).
ROCKS_ENUM()
enum class FormatFactCondition : uint8 {
    True ROCKS_ENUMERATOR(DisplayName = "Property must be true") = 0,
    False ROCKS_ENUMERATOR(DisplayName = "Property must be false") = 1
};

} // namespace rocks::material
