#pragma once

#include "PlumeFrontCodeType.h"
#include "PlumeFrontCodeValue.h"

#include <Core/Text/Name.h>
#include <Plume/PlumeTypeId.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 행렬 성분 수다(float4x4).
inline constexpr uint32 FrontCodeMaxComponents = 16;

// Plume 코드 대입 대상이다(6.12.9절 PU4d4): codeVariables_ 자리와 그 변수 성분 가운데 쓰는 성분
// 번호들(type.Count()개 — swizzle·index 순서)이다. map이면 맵 이름 쓰기(PU4d4c2)이고 성분 번호는
// mapCurrent의 성분이다.
struct FrontCodeTarget {
    uint32 variable = 0;
    FrontCodeType type;
    uint8 components[FrontCodeMaxComponents] = {};
    bool map = false;
    // 별칭을 푼 맵 이름, 쓸 값의 핀 타입, 바꾸기 전 값(일부 성분·복합 대입이 읽는다)이다.
    Name mapName;
    // 별칭 전 이름이다(if 합치기의 읽기 규칙 — 즉시 상수 후보, PU4d4d).
    Name mapOriginal;
    PlumeTypeId mapType;
    FrontCodeValue mapCurrent;
    // 쓰기 규칙 메시지를 붙일 자리(경로 첫 낱말)다.
    uint32 line = 0;
    uint32 column = 0;
};

} // namespace rocks::plume_compiler_detail
