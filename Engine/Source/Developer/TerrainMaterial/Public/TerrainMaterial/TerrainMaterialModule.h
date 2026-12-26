#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// TerrainMaterial 모듈의 리플렉션 형식(지형 머티리얼 노드의 속성 struct와 enum)을 등록한다(생성
// 함수 rocks::generated::TerrainMaterial::RegisterModuleTypes를 부른다). 모듈로 올리면 로더가
// 등록하므로 시험처럼 모듈을 올리지 않는 곳에서만 부른다. 실패: 등록 오류를 그대로 돌려준다.
ROCKS_TERRAINMATERIAL_API Result<void>
RegisterTerrainMaterialTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
