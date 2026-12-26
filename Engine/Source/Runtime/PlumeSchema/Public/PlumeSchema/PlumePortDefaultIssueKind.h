#pragma once

#include <Base/Types.h>

namespace rocks {

// 그래프 주인 portDefaults 원소 하나의 문제다(PlumeCheckPortDefaults —
// Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md 9.7.4절).
// - NodeMissing: 문서(하위 그래프 포함)에 그 id 노드가 없다.
// - NotInput: 노드가 Plume.Input이 아니다.
// - NotPortType: Input 타입이 등록된 포트 타입이 아니다(내장 dataPort 포함).
// - Duplicate: 같은 노드에 앞 원소가 이미 있다.
// - Null: port가 null이거나 살아 있지 않다.
// - ClassMismatch: port class가 노드 포트 타입의 class와 다르다(하위 클래스도 다르다).
// - OutsideHolder: port의 Outer가 그 주인의 기본값 holder(PlumePortDefaultObjects — 09.9.5절)가
//   아니다(쿠킹 결과에 남거나 다른 주인의 객체를 가리킨다).
enum class PlumePortDefaultIssueKind : uint8 {
    NodeMissing,
    NotInput,
    NotPortType,
    Duplicate,
    Null,
    ClassMismatch,
    OutsideHolder,
};

} // namespace rocks
