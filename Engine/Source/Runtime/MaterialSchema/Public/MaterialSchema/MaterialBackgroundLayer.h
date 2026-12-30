#pragma once

#include <Base/Guid.h>
#include <Core/Text/StringView.h>

namespace rocks::material {

// 레이어 스택의 맨 아래에 있는 배경 레이어다(UE FMaterialLayersFunctions::BackgroundGuid). 모든
// 머티리얼이 같은 id와 이름을 쓴다. 이름은 문서에 저장되므로 번역하지 않는다.
inline constexpr Guid MaterialBackgroundLayerId{0x0000000200000000ull, 0};
inline constexpr StringView MaterialBackgroundLayerName = "Background";

} // namespace rocks::material
