#pragma once

#include <Base/Types.h>

namespace rocks {

// EmitterProperties 포트의 편집기 문제 종류다(Docs/Design/Plume/09-DataPorts/
// 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.3절 — UE GetFeedback).
enum class PlumeEmitterPropertiesIssueKind : uint8 {
    // Warning: Other 결합의 이미터를 찾지 못한다(detail = 결합 이름).
    SourceEmitterNotFound = 0,
};

} // namespace rocks
