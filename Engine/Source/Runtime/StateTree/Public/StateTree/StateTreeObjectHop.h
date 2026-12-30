#pragma once

#include <Base/Types.h>
#include <Core/Guid.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectFieldShape.h>

namespace rocks {

struct ValueSlotAccess;

// binding 소스 경로가 객체 하나로 들어가는 단계다(UE EPropertyBindingPropertyAccessType의 Object·
// WeakObject·SoftObject — Docs/Design/StateTree 12.10절). 앞 값에서 객체를 찾고 그 필드 하나를
// 연다. 다음 단계나 복사의 소스 끝(StateTreePropertyCopy::source)은 그 필드의 값에서 시작한다.
//
// 사용 예(실행):
//   const Span<const StateTreeObjectHop> hops =
//       templ.ObjectHops().Slice(copy.objectHopsBegin, copy.objectHopsCount);
struct StateTreeObjectHop {
    // 앞 값에서 객체 참조까지의 자리다(StateTreeTemplate::CopySteps의 구간). 앞 값은 첫 단계면
    // 소스 root, 그 밖은 앞 단계가 연 필드의 값이다.
    uint16 stepsBegin = 0;
    uint8 stepsCount = 0;
    // 그 참조의 종류다(ObjectReference·WeakObjectReference·SoftObjectReference). Opaque면 소스가 곧
    // 객체다(첫 단계만).
    ValueKind reference = ValueKind::Opaque;
    // 참조가 매개변수 묶음의 칸이면 그 접근 표다(그 밖은 null).
    const ValueSlotAccess* slotAccess = nullptr;
    // 객체가 이 클래스나 그 파생이어야 한다.
    TypeId classType{};
    // 여는 필드의 id와, 풀 때의 형식이다. 스크립트 클래스가 다시 등록되며 그 필드의 형식이 바뀌면
    // 이 복사는 Warning을 남기고 건너뛴다(13.2절).
    Guid field{};
    ObjectFieldShape shape{};
};

} // namespace rocks
