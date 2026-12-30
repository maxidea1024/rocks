#pragma once

#include <Base/Types.h>

namespace rocks {

// 배열 포트 class 열둘이다(Docs/Design/Plume/09-DataPorts/09.13-Pu8f2ArrayPorts.ko.md 9.13.1절
// 테이블 차례). 원소 타입을 지운 공개 함수(PlumeReadArrayPortValues·EnginePlume 게임 API)가 포트
// class를 이 값으로 받는다(템플릿을 모듈 경계 밖으로 내보내지 않는다). 리플렉션 enum이 아니다.
enum class PlumeArrayPortKind : uint8 {
    Float,
    Vector2,
    Vector,
    Position,
    Vector4,
    Color,
    Quat,
    Matrix,
    Int32,
    UInt8,
    Bool,
    Id,
};

inline constexpr usize PlumeArrayPortKindCount = 12;

} // namespace rocks
