#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Plume/PlumePortIssue.h>

namespace rocks {

struct PlumePortIssueContext;

// 포트 class의 문제 수집 함수다(Docs/Design/Plume/09-DataPorts/
// 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.2절 — UE GetFeedback). context.port의 문제를 out
// 끝에 더한다(kind·detail — portType은 PlumeCollectPortIssues가 채운다). 낸 kind는 모두 서술의
// issueKinds에 있어야 한다. 문제가 없으면 out을 바꾸지 않는다. 오류 때 out에는 앞 문제까지 있다.
// 편집 데이터 빌드에서만 몸을 둔다(편집 데이터 없는 빌드의 서술은 null).
using PlumePortIssueFunction = Result<void> (*)(const PlumePortIssueContext& context,
                                                Array<PlumePortIssue>& out) noexcept;

} // namespace rocks
