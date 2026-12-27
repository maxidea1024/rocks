#pragma once

#include <Core/Result.h>

// VirtualTextureTypes 리플렉션 타입 등록이다(시험과 도구가 엔진 없이 타입을 등록할 때 — 엔진은 모듈
// 타입 등록기로 자동 등록한다).
namespace rocks {

class ModuleRegistration;

// generated::VirtualTextureTypes::RegisterModuleTypes를 부른다. RegisterRenderDataTypes 뒤에
// 부른다. 오류는 등록 함수와 같다.
ROCKS_VIRTUALTEXTURETYPES_API Result<void>
RegisterVirtualTextureTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
