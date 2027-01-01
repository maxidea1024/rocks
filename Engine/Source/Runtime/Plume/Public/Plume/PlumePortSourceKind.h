#pragma once

#include <Base/Types.h>

// 포트 원소 근원의 종류다(Docs/Design/Plume/09-DataPorts/09.9-Pu8cPortCook.ko.md 9.9.2·9.9.4절 —
// 형식 구역 PortSources). 값은 형식에 그대로 쓰이므로 바꾸지 않는다(바꾸면 형식 판을 올린다).
// - User: 포트 타입 User 매개변수 선언 하나다(실행 객체는 시스템 userParameterObjects 원소와
//   컴포넌트 override — PU8d).
// - Object: Node 원소(origin 원소)의 그래프 기본값 객체다(쿠킹 사본 — 9.9.6절).
// - Collection: 매개변수 컬렉션의 포트 타입 매개변수 하나다(실행 객체는 컬렉션 인스턴스 — PU11a2,
//   Docs/Design/Plume/12-GameplayIntegration/12.11-Pu11a1CollectionCompile.ko.md, 형식 판 15).
namespace rocks {

enum class PlumePortSourceKind : uint8 {
    User = 1,
    Object = 2,
    Collection = 3,
};

} // namespace rocks
