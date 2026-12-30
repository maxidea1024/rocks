#pragma once

#include <Base/Types.h>

namespace rocks {

// 렌더러 layout 열 찾기(PlumeLayoutPlace — Docs/Design/Plume/10-Renderers/
// 10.14-Pu7RibbonMeshLight.ko.md 10.14.5절)의 결과 종류다.
enum class PlumeLayoutPlaceStatus : uint8 {
    // 묶이지 않았다(기본값을 읽는다).
    Unbound = 0,
    // 입자가 아닌 값에 묶였다(name이 풀린 이름).
    Parameter = 1,
    // 입자 binding인데 layout에 열이 없다.
    NotFound = 2,
    // 열은 있지만 허용 타입이 아니다(name이 풀린 이름 — 부르는 쪽이 경고한다).
    WrongType = 3,
    // 열을 찾았다.
    Placed = 4,
};

} // namespace rocks
