#pragma once

#include <Core/Text/StringView.h>

namespace rocks {

// 스켈레톤 임포트 명세의 본별 블렌드 프로필에서 본 하나의 값이다(BoneBlendScale 필드 — 본 이름은
// 문자열).
struct SkeletonImportBlendScale {
    StringView boneName{};
    float scale = 1.0f;
};

} // namespace rocks
