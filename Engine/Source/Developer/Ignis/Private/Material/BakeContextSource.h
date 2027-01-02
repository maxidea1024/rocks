#pragma once

#include <Base/Types.h>

// 문맥 값의 굽기 값 출처다(Docs/Design/Ignis 14.9.3절 "값 출처 테이블").
namespace rocks::bake_material {

enum class BakeContextSource : uint8 {
    // 형별 기본값이다(테이블 기본값·기본 인자, Bool 거짓, UInt 0, 행렬은 단위 행렬).
    TypeDefault = 0,
    // 규칙에 적은 상수다(BakeContextRule::constant).
    Constant = 1,
    // 함수형 값이 인자 0을 돌려준다.
    PassThrough = 2,
    // 표본점 기하 값이다.
    Geometry = 3,
    // 인스턴스 상수와 인스턴스 행렬 변환이다.
    Primitive = 4,
    // 격자 값과 번역 대상 값이다.
    View = 5,
    // 평가기가 채운다(공급에 오면 계약 위반).
    Evaluator = 6,
    // 굽기가 값을 내지 못한다(훑기가 막는다 — 공급에 오면 계약 위반).
    Unsupported = 7,
    // 구름 표본점·관측 위치 값이다(BakeCloudSupply — 14.13.4절).
    Cloud = 8,
    // sky light를 카메라로 본 값과 대기 값이다(BakeSkySupply — 14.14.4절).
    Sky = 9,
    // 소스 메시의 정면에서 본 값과 소스 인스턴스 값이다(BakeHlodSupply — 14.9.12절).
    Hlod = 10
};

} // namespace rocks::bake_material
