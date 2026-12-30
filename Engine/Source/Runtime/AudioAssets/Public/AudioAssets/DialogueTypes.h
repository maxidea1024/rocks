#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// 대사 목소리의 문법 값이다(Docs/Design/AudioSystem 3.59.2절). 번역자와 녹음 대본에 준다.
namespace rocks {

// 문법 성이다(UE EGrammaticalGender).
ROCKS_ENUM()
enum class GrammaticalGender : uint8 {
    Neuter = 0,
    Masculine = 1,
    Feminine = 2,
    Mixed = 3
};

// 문법 수다(UE EGrammaticalNumber).
ROCKS_ENUM()
enum class GrammaticalNumber : uint8 {
    Singular = 0,
    Plural = 1
};

} // namespace rocks
