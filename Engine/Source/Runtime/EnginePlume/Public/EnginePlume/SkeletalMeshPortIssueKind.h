#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

// SkeletalMesh 포트의 편집기 문제 종류다(Docs/Design/Plume/09-DataPorts/
// 09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.9절 — UE GetFeedback 2843). 판정 차례가 이 값
// 차례다. 화면 글·요약·고침은 스택 편집기(PU16)가 종류로 정한다(UE 글은 9.21.9절).
enum class SkeletalMeshPortIssueKind : uint8 {
    // Info: 메시에 천이 붙은 섹션이 있다(천 영역 표본이 틀린다 — UE "Active clothing assets
    // found").
    ClothingSampling = 0,
    // Warning: 메시에 없는 표본 영역 이름이 있다(detail = 이름을 ", "로 이은 글).
    MissingSamplingRegions = 1,
    // Warning: 찾은 영역이 서로 다른 LOD를 쓰거나 삼각형이 없다(detail = 찾은 영역 이름을 ", "로
    // 이은 글 — Rocks 추가, 초기화 실패를 미리 알림).
    SamplingRegionsUnusable = 2,
    // Warning: sourceActor·defaultMesh·previewMesh가 모두 비었다.
    NoMesh = 3,
    // Warning: sourceMode가 Default인데 defaultMesh가 비지 않았다(고침은 defaultMesh 비우기).
    DefaultMeshUnused = 4,
    // Warning: 필터 뼈가 메시에 없거나 어느 LOD에서 빠진다(detail = 이름마다 "\n" + 이름).
    FilteredBonesLodOut = 5,
};

} // namespace rocks

#endif
