#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks::editor {

// MeshModelingTools 모듈의 리플렉션 형식(도구 설정)을 등록한다. 제품에서는 모듈이 시작할 때 저절로
// 되므로 모듈 객체 없이 형식만 쓰는 시험이 부른다. 실패: 등록 오류를 그대로 돌려준다.
ROCKS_MESHMODELINGTOOLS_API Result<void>
RegisterMeshModelingToolsTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks::editor
