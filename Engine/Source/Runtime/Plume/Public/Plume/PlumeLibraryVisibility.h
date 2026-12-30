#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 스크립트·이미터·시스템이 고르기 화면에 보이는 범위다(UE ENiagaraScriptLibraryVisibility).
ROCKS_ENUM()
enum class PlumeLibraryVisibility : uint8 {
    // 라이브러리에 내놓지 않는다(새 자산 기본).
    Unexposed = 0,
    // 라이브러리에 보인다.
    Library = 1,
    // 명시적으로 숨긴다(폐기 예정 등).
    Hidden = 2,
};

} // namespace rocks
