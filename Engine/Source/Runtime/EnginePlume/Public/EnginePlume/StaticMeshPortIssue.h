#pragma once

#include <Base/Compiler.h>
#include <EnginePlume/StaticMeshPortIssueKind.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

// StaticMesh 포트의 편집기 문제 하나다(Docs/Design/Plume/09-DataPorts/
// 09.20.10-Pu8g3EditorTestsDecisions.ko.md 9.20.10절 — StaticMeshPortIssues가 채운다). 화면 글과
// 고침 동작은 스택 편집기(PU16)가 종류로 정한다.
struct StaticMeshPortIssue {
    StaticMeshPortIssueKind kind = StaticMeshPortIssueKind::NoMesh;
};

} // namespace rocks

#endif
