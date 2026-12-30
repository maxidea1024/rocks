#pragma once

#include <Base/Types.h>

namespace rocks {

// 레벨 navigation 데이터의 종류다(Docs/Design/Navigation 8.3절 — 파일에 쓰는 값이라 번호를 바꾸지
// 않는다).
enum class NavLevelDataKind : uint32 {
    // 레벨 하나의 tile을 모두 담는다(편집 레벨과 스트리밍하지 않는 쿠킹 레벨).
    Whole = 0,
    // 나눈 레벨의 주 데이터다. 경계 상자와, 셀에 있는 tile의 좌표 목록만 담는다.
    Main = 1,
    // 스트리밍 셀 하나의 tile이다. 상자와 좌표 목록이 없다.
    Cell = 2
};

} // namespace rocks
