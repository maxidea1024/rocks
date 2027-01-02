#pragma once

#include "BakeMaterialContextValues.h"

#include <Base/Types.h>
#include <ShaderCore/ShaderFormatTypes.h>

// HLOD 용도의 문맥 값 규칙이다(Docs/Design/Ignis 14.9.12절의 테이블). 표면 규칙에서 카메라, 앞뒤,
// 인스턴스 값, 번역 대상 값만 바꾼다. 쓰는 쪽은 BakeContextTable로 읽는다.
namespace rocks::bake_material {

// 번역 대상에서 정해지는 조건 값이다. 평가하기 전에 정해지므로 훑기와 평가기가 고르지 않은 쪽을
// 건너뛴다(FindBakeFixedChoices).
struct BakeHlodTargetFacts {
    bool isDeferred = false;
    shader::ShaderCapabilityTier capabilityTier = shader::ShaderCapabilityTier::Sm6;
};

// 문맥 값 index의 HLOD 규칙이다. 테이블 밖 번호는 Contract다.
BakeContextRule HlodContextRule(uint32 index, const BakeHlodTargetFacts& facts) noexcept;

} // namespace rocks::bake_material
