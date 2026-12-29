#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

// StaticMesh 포트의 편집기 문제 종류다(Docs/Design/Plume/09-DataPorts/
// 09.20.10-Pu8g3EditorTestsDecisions.ko.md 9.20.10절 — UE GetFeedback). 판정 차례가 이 값
// 차례다. 둘은 함께 나지 않는다(NoMesh는 defaultMesh가 비어야, DefaultMeshUnused는 비지 않아야
// 한다).
enum class StaticMeshPortIssueKind : uint8 {
    // sourceActor·defaultMesh·previewMesh가 모두 비었다(UE "No mesh assigned warning").
    NoMesh = 0,
    // sourceMode가 Default인데 defaultMesh가 비지 않았다(UE "Potentially unused Default Mesh set!"
    // — 고침은 defaultMesh 비우기).
    DefaultMeshUnused = 1,
};

} // namespace rocks

#endif
