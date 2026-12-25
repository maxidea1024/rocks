#pragma once

#include <Core/Text/StringView.h>

// 컴포지션 임포트 명세의 섹션 하나다(Docs/Design/UnrealExchange 21.5절 —
// AnimationCompositionSection, 이름은 문자열).
namespace rocks {

struct CompositionImportSection {
    StringView name{};
    // 타임라인 기준 시작 시간(초)이다.
    float startTime = 0.0f;
    // 비어 있으면 이 섹션에서 끝난다.
    StringView nextSection{};
};

} // namespace rocks
