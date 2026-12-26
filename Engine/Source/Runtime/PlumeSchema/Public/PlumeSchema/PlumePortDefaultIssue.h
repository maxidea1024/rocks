#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <PlumeSchema/PlumePortDefaultIssueKind.h>

namespace rocks {

// portDefaults 원소 하나의 진단이다(9.7.4절). index는 표 안 위치, node는 그 원소의 노드 id다.
struct PlumePortDefaultIssue {
    usize index = 0;
    Guid node;
    PlumePortDefaultIssueKind kind = PlumePortDefaultIssueKind::NodeMissing;
};

} // namespace rocks
