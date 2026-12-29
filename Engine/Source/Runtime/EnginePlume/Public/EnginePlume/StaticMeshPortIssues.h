#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <EnginePlume/StaticMeshPortIssue.h>
#include <Object/ObjectHandle.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// port(StaticMeshPort)의 편집기 문제를 UE 차례로 out에 더한다(Docs/Design/Plume/09-DataPorts/
// 09.20.10-Pu8g3EditorTestsDecisions.ko.md 9.20.10절 — UE GetFeedback). 차례는
// StaticMeshPortIssueKind 값 차례이고 앞 것이 있어도 뒤 것을 본다(UE는 else if가 아니다). 참조는
// 로드하지 않고 비었는지만 본다(PUD361 — 깨진 defaultMesh는 시스템 쿠킹 의존이 알린다). 문제가
// 없으면 out을 바꾸지 않는다. 편집 데이터 빌드에만 있다(UE GetFeedback은 WITH_EDITOR).
//
// 사용 예(스택 편집기 문제 목록):
//   Array<StaticMeshPortIssue> issues(allocator);
//   if (auto checked = StaticMeshPortIssues(registry, access, port, issues); !checked) {
//       return checked;
//   }
//
// 오류: port null InvalidArgument, port class가 StaticMeshPort가 아님 TypeMismatch, 빌리기 오류,
// 할당 실패(그때 out에는 앞 문제까지만 있다).
// 스레드: registry 소유 스레드다.
ROCKS_ENGINEPLUME_API Result<void> StaticMeshPortIssues(ObjectRegistry& registry,
                                                        const ObjectAccessContext& access,
                                                        ObjectHandle port,
                                                        Array<StaticMeshPortIssue>& out) noexcept;

} // namespace rocks

#endif
