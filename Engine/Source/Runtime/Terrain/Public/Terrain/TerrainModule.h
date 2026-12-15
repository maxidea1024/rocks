#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// Terrain 모듈의 리플렉션 형식(칠 layer 섞기 방식 enum)을 등록한다(생성 함수
// rocks::generated::Terrain::RegisterModuleTypes를 부른다). 실패: 등록 오류를 그대로 돌려준다.
ROCKS_TERRAIN_API Result<void> RegisterTerrainTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
