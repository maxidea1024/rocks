#pragma once

#include <Plume/PlumeRendererInfoIssueKind.h>

namespace rocks {

// 렌더러 정보 포트의 편집기 문제 하나다(Docs/Design/Plume/09-DataPorts/
// 09.14-Pu8f3RendererInfoPorts.ko.md 9.14.7절 — PlumeRendererInfoIssues가 채운다). 화면 글과 고침
// 동작은 스택 편집기(PU16)가 종류로 정한다.
struct PlumeRendererInfoIssue {
    PlumeRendererInfoIssueKind kind = PlumeRendererInfoIssueKind::NoRenderer;
};

} // namespace rocks
