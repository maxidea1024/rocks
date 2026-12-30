#pragma once

#include <Core/Result.h>

// 글꼴 에셋 타입의 등록이다. 엔진은 모듈 타입 등록기로 자동 등록하므로 시험과 도구만 부른다.
namespace rocks {

class ModuleRegistration;

// generated::Font::RegisterModuleTypes를 부른다. 오류는 그 함수와 같다.
ROCKS_FONT_API Result<void> RegisterFontTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
