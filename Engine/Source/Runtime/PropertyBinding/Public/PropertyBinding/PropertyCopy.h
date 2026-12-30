#pragma once

#include <Meta/TypeSchema.h>
#include <PropertyBinding/PropertyCopyEnd.h>
#include <PropertyBinding/PropertyCopyKind.h>

namespace rocks {

// 값 하나를 옮기는 길이다(UE FPropertyBindingCopyInfo에서 자리를 뺀 것 —
// Docs/Design/StateTree 7.7절): 두 끝과 복사 종류. PropertyCopyRules가 정하고 PropertyCopyValues가
// 쓴다.
//
// 사용 예:
//   PropertyCopy copy;
//   copy.kind = decision.kind;
//   PropertyCopyRules::DescribeEnd(from, copy.source);
//   PropertyCopyRules::DescribeEnd(to, copy.target);
struct PropertyCopy {
    PropertyCopyEnd source;
    PropertyCopyEnd target;
    PropertyCopyKind kind = PropertyCopyKind::Plain;
    // Promote·PromoteArray의 복사 방향 수 종류다(enum은 underlying 종류, 그 밖은 Opaque).
    ValueKind promoteFrom = ValueKind::Opaque;
    ValueKind promoteTo = ValueKind::Opaque;
};

} // namespace rocks
