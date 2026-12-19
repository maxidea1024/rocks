#pragma once

#include "BakeMaterialStatus.h"

#include <Base/Types.h>

// 문맥 값의 굽기 규칙이다(Docs/Design/Ignis 14.9.3절 — BakeMaterialContextValues). 번호는
// MaterialSchema MaterialContextValues() 번호와 같다(IR Extern 즉시값 [0]). IG4a1은 상태와
// 인스턴스 열을 두고, IG4a3이 굽기 값을 더한다.
namespace rocks::bake_material {

struct BakeContextRule {
    BakeMaterialStatus status = BakeMaterialStatus::Exact;
    // 읽으면 그 조합은 인스턴스 공간이다(14.9.1절 "공간 판정"). TexCoord는 채널 피연산자로 정한다
    // (여기서는 거짓 — 훑기가 본다).
    bool instance = false;
};

// 문맥 값 index의 규칙이다. 테이블 밖 번호는 Contract다.
BakeContextRule ContextRule(uint32 index) noexcept;

// TexCoord 문맥 값의 번호다(채널 피연산자 규칙 — 14.9.1절).
uint32 TexCoordContextIndex() noexcept;

// PixelNormal 문맥 값의 번호다(Normal 진입점은 이 값이 닿을 때만 훑는다 — 14.9.1절 개정 31).
uint32 PixelNormalContextIndex() noexcept;

// TwoSidedSign 문맥 값의 번호다(대표 노멀 부호 — 평가기가 공급을 부른다, 14.9.2절 IG4a2b).
uint32 TwoSidedSignContextIndex() noexcept;

} // namespace rocks::bake_material
