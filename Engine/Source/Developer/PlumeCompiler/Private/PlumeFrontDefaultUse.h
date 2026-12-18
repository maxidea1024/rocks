#pragma once

#include <Base/Types.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// MapGet 출력 하나의 기본값 핀 쓰임이다(06.12.17 PU4f2d1a — LowerMapGet이 출력마다 한 번 정한다).
enum class FrontDefaultUse : uint8 {
    // 기본값 핀에 연결이 없다(저장 값·0 — 지금 읽기 규칙).
    Unlinked,
    // 연결된 Custom 기본값을 읽기가 쓴다: 연결 그래프를 컴파일한다.
    Needed,
    // 연결은 Custom이지만 사슬 쓰기·떨어진 값 기록 등이 값을 정해 컴파일하지 않는다.
    Unused,
    // 연결은 Custom이지만 이름공간 규칙(외부 상수)이 늘 값을 정한다(DefaultPinLinkIgnored를 냈다).
    Ignored,
    // dataPort 출력의 Custom 연결이다: 그래프 결함 검사만 하고 연결은 컴파일하지 않는다(출력은
    // 막힌 포트 마커 — 06.12.19절 PUD112).
    Blocked,
    // 연결을 쓸 수 없다(DefaultPinLinkNotCustom·InvalidDefaultPinMapSource·근원 오류를 냈다 —
    // 출력은 오류 값).
    Failed
};

} // namespace rocks::plume_compiler_detail
