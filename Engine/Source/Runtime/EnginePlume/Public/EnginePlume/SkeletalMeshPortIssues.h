#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <EnginePlume/SkeletalMeshPortIssue.h>
#include <EnginePlume/SkeletalMeshPortIssueMesh.h>
#include <Object/ObjectHandle.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// port(SkeletalMeshPort)의 편집기 문제를 UE 차례로 out에 더한다(Docs/Design/Plume/09-DataPorts/
// 09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.9절 — UE GetFeedback 2843). 차례는
// SkeletalMeshPortIssueKind 값 차례이고 앞 것이 있어도 뒤 것을 본다. 참조는 로드하지 않고
// 비었는지만 본다(PUD361). 메시 내용 항목은 mesh.mesh가 있을 때만 보고, 편집 데이터(원본 LOD)를
// 먼저, 없으면 쿠킹 렌더 데이터를 읽는다. 포트 칸 이름(영역·필터 뼈)은 포트 pool 글을 메시 pool에서
// 찾아 비교한다. 문제가 없으면 out을 바꾸지 않는다. 편집 데이터 빌드에만 있다.
//
// 사용 예(스택 편집기 문제 목록):
//   Array<SkeletalMeshPortIssue> issues(allocator);
//   if (auto checked = SkeletalMeshPortIssues(registry, access, port, found, issues); !checked) {
//       return checked;
//   }
//
// 오류: port null·mesh.mesh가 있는데 mesh.names null InvalidArgument, port class가
// SkeletalMeshPort가 아님 TypeMismatch, 빌리기·이름표 lease 오류, 메시 pool 찾기의 NotFound 밖
// 오류(ShuttingDown 등), 필터 뼈를 원본 LOD로 볼 때 메시 뼈 계층이 불변식을 어김
// (ValidateBoneHierarchy의 오류), 할당 실패(오류 때 out에는 앞 문제까지만 있다).
// 스레드: registry와 메시 Registry 소유 스레드다.
ROCKS_ENGINEPLUME_API Result<void>
SkeletalMeshPortIssues(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle port, const SkeletalMeshPortIssueMesh& mesh,
                       Array<SkeletalMeshPortIssue>& out) noexcept;

} // namespace rocks

#endif
