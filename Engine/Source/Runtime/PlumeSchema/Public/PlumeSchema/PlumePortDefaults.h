#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/StructRefArray.h>
#include <Plume/PlumeGraphPortDefault.h>
#include <PlumeSchema/PlumePortDefaultIssue.h>

namespace rocks {

class ObjectRegistry;

// 그래프 주인(PlumeScriptVersion·PlumeEmitterVersion·PlumeSystem)의 portDefaults를 그 그래프와
// 맞춰 본다(Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md 9.7.4절). 문제마다 원소
// 차례로 out에 한 줄을 더한다(원소 하나에 문제 하나 — 표의 첫 문제). 노드 찾기는 문서 전체(하위
// 그래프 포함)다. PU8b 컴파일은 같은 함수를 부르고 진단을 컴파일 메시지로 옮긴다.
// 사용 예:
//   Array<PlumePortDefaultIssue> issues(allocator);
//   if (auto checked = PlumeCheckPortDefaults(version.graph, version.portDefaults, objects,
//   issues);
//       !checked) { ... }
// 인자: registry — port 객체 class를 읽고(소유 스레드) document Name을 그 NamePool로 푼다.
// 오류: registry에 NamePool이 없으면 Unsupported, Input 노드 속성 읽기 오류(InvalidArgument 등),
// OutOfMemory(진단 목록 — out은 그때까지의 줄).
ROCKS_PLUMESCHEMA_API Result<void>
PlumeCheckPortDefaults(const nodegraph::GraphDocument& document,
                       const StructRefArray<PlumeGraphPortDefault>& defaults,
                       ObjectRegistry& registry, Array<PlumePortDefaultIssue>& out) noexcept;

} // namespace rocks
