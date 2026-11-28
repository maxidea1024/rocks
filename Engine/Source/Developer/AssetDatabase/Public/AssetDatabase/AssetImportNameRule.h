#pragma once

#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>

namespace rocks {

// 한 파일 형식이 공유하는 출력 타입별 이름 규칙이다. prefix는 밑줄로 끝나는 ASCII 영문·숫자
// 접두사다. auxiliaryKey는 이 타입을 보조 출력으로 만들 때 사용할 키이며 비면 주 출력 전용이다.
struct AssetImportNameRule {
    TypeId type{};
    StringView prefix{};
    StringView auxiliaryKey{};
};

} // namespace rocks
