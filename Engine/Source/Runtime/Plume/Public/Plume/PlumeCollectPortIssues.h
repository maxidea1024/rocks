#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Plume/PlumePortIssue.h>
#include <Plume/PlumePortIssueContext.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

// context.port의 편집기 문제를 out 끝에 더한다(Docs/Design/Plume/09-DataPorts/
// 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.2절 — UE GetFeedback, PUD413). 포트 객체의 class로
// 등록 서술을 찾아 collectIssues를 부르고, 더한 문제의 portType을 채운다. collectIssues가 없으면
// 아무것도 더하지 않는다. 문제가 없으면 out을 바꾸지 않는다.
//
// 사용 예(스택 편집기 문제 목록):
//   Array<PlumePortIssue> issues(allocator);
//   if (auto collected = PlumeCollectPortIssues(context, issues); !collected) { return collected; }
//   for (const PlumePortIssue& issue : issues) {
//       const PlumePortIssueKindDesc* kind =
//           PlumePortRegistry::FindIssueKind(issue.portType, issue.kind);
//       // kind->severity·summary·message({0} = issue.detail)·fix
//   }
//
// 오류: port null·compiled 없이 근원 있음·근원 번호 범위 밖·근원 타입이 포트 타입과 다름
// InvalidArgument, 포트 class가 등록 포트가 아님 NotFound, 수집 함수가 서술에 없는 kind를 냄
// NotFound(Error 로그 한 줄 — 그 호출이 더한 문제는 out에서 뺀다), 타입 조회·빌리기 오류, 수집
// 함수의 오류(그때 out에는 앞 문제까지 있다), 할당 실패.
// 스레드: registry 소유 스레드다. 편집 데이터 빌드에만 있다.
ROCKS_PLUME_API Result<void> PlumeCollectPortIssues(const PlumePortIssueContext& context,
                                                    Array<PlumePortIssue>& out) noexcept;

} // namespace rocks

#endif
