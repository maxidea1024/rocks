#pragma once

#include <Core/Text/StringView.h>

// 애니메이션 블렌드 임포트 명세의 본별 속도 하나다(Docs/Design/UnrealExchange 23.5절 —
// AnimationBlendBoneSpeed, 본 이름은 문자열).
namespace rocks {

struct BlendImportBoneSpeed {
    StringView bone{};
    float speed = 6.0f;
};

} // namespace rocks
