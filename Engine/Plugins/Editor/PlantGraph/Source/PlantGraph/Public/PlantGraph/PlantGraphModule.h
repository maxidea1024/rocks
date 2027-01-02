#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// PlantGraph 모듈의 리플렉션 형식(식물 그래프 에셋, 노드 설정)을 등록한다. 제품에서는 모듈이 시작할
// 때 저절로 되므로 모듈 객체 없이 형식만 쓰는 시험과 도구가 부른다. 실패: 등록 오류를 그대로
// 돌려준다.
ROCKS_PLANTGRAPH_API Result<void>
RegisterPlantGraphTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
