#pragma once

#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>
#include <Plume/PlumeTypeId.h>
#include <PlumeSchema/PlumePinTypeRef.h>

// 스크립트 그래프 핀 타입 id 규칙이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.11.1절,
// PUD50). 핀 타입 id = PlumeTypeId 값이고, 정적 핀은 같은 값에 PlumeStaticPinTypeOffset을 더한다.
// 표 크기는 PlumePinTypeCount이고 0은 쓰지 않는 자리다.
//
// 사용 예:
//   const nodegraph::PinTypeId pin = PlumePinType(PlumeTypes::Bool, true);  // static bool
//   const PlumePinTypeRef ref = PlumePinTypeOf(pin);  // {Bool, true}
namespace rocks {

// 정적 핀 id가 시작하는 자리다(내장·사용자 타입 번호 전체 다음).
inline constexpr uint32 PlumeStaticPinTypeOffset =
    PlumeTypes::FirstUserId + PlumeTypes::MaxUserTypes;

// 정적 핀 타입 표·저장 이름의 접두다("static int").
inline constexpr StringView PlumeStaticPinTypePrefix = "static ";

// 핀 타입 표 크기다(비정적 + 정적).
inline constexpr uint32 PlumePinTypeCount = 2 * PlumeStaticPinTypeOffset;

// Plume 타입과 정적 표지의 핀 타입 id다. type이 무효거나 범위 밖이면 0(쓰지 않는 자리)이다.
ROCKS_PLUMESCHEMA_API nodegraph::PinTypeId PlumePinType(PlumeTypeId type, bool isStatic) noexcept;

// 핀 타입 id를 푼다. 0·범위 밖·wildcard(UnresolvedPinType)면 type이 무효다.
ROCKS_PLUMESCHEMA_API PlumePinTypeRef PlumePinTypeOf(nodegraph::PinTypeId pin) noexcept;

// 정적 핀이 될 수 있는 타입인지다(bool·int·사용자 enum — UE와 같다, static float는 없다).
// 등록되지 않은 번호면 거짓이다.
ROCKS_PLUMESCHEMA_API bool PlumeCanBeStatic(PlumeTypeId type) noexcept;

// 연결 판정이 아는 핀 타입인지다: 등록된 타입이고, 정적이면 PlumeCanBeStatic이다.
ROCKS_PLUMESCHEMA_API bool PlumeIsKnownPinType(PlumePinTypeRef ref) noexcept;

} // namespace rocks
