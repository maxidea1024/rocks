#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// Terrain 모듈의 리플렉션 형식(칠 layer 섞기 방식·spline 변조 채널 enum, 칠 layer 정의 에셋
// TerrainLayerInfo, 설정 TerrainSettings, edit layer 클래스)을 등록한다(생성 함수
// rocks::generated::Terrain::RegisterModuleTypes를 부른다). 실패: 등록 오류를 그대로 돌려준다.
ROCKS_TERRAIN_API Result<void> RegisterTerrainTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
