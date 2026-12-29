#pragma once

#include <Base/Types.h>

namespace rocks {

// 포트 편집기 문제의 정도다(Docs/Design/Plume/09-DataPorts/09.23-Pu8hExternalPortAndIssues.ko.md
// 9.23.2절 — UE GetFeedback의 세 목록 OutErrors·OutWarnings·OutInfo).
enum class PlumePortIssueSeverity : uint8 {
    Error = 0,
    Warning = 1,
    Info = 2,
};

} // namespace rocks
