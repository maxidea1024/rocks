#pragma once

#include "PlumeFrontCodeType.h"

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 행렬 성분 수다(float4x4).
inline constexpr uint32 FrontCodeMaxComponents = 16;

// Plume 코드 대입 대상이다(6.12.9절 PU4d4): codeVariables_ 자리와 그 변수 성분 가운데 쓰는 성분
// 번호들(type.Count()개 — swizzle·index 순서)이다.
struct FrontCodeTarget {
    uint32 variable = 0;
    FrontCodeType type;
    uint8 components[FrontCodeMaxComponents] = {};
};

} // namespace rocks::plume_compiler_detail
