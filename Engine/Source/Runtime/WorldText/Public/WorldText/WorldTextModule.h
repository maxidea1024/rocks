#pragma once

#include <Core/Result.h>

// 월드 글자 타입의 등록이다. 엔진은 모듈 타입 등록기로 자동 등록하므로 시험과 도구만 부른다.
namespace rocks {

class ModuleRegistration;

// generated::WorldText::RegisterModuleTypes를 부른다(World, Font 같은 의존 타입도 등록한다). 오류는
// 그 함수와 같다.
ROCKS_WORLDTEXT_API Result<void> RegisterWorldTextTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
