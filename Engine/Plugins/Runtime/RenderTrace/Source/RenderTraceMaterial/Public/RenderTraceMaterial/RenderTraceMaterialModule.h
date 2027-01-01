#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// RenderTraceMaterial 모듈의 리플렉션 형식(노드의 속성 struct)을 등록한다(생성 함수
// rocks::generated::RenderTraceMaterial::RegisterModuleTypes를 부른다). 모듈로 올리면 로더가
// 등록하므로 시험처럼 모듈을 올리지 않는 곳에서만 부른다. 실패: 등록 오류를 그대로 돌려준다.
ROCKS_RENDERTRACEMATERIAL_API Result<void>
RegisterRenderTraceMaterialTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
