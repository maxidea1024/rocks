#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

class NamePool;
class Skeleton;
class SkeletalMesh;

// SkeletalMeshPortIssues가 읽는 메시 쪽 값이다(Docs/Design/Plume/09-DataPorts/
// 09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.9절). 부르는 쪽이 빌린 것이다(시스템 편집기 미리보기
// 인스턴스가 찾은 메시 — 9.21.4절 찾기 결과). 셋 모두 그 메시 Registry의 것이고 판정 동안 살아
// 있어야 한다.
//
// 사용 예:
//   SkeletalMeshPortIssueMesh found;
//   found.mesh = &mesh;          // 메시 Registry에서 빌린 값
//   found.skeleton = skeleton;   // 없으면 null(가상 뼈 이름은 메시에 없음으로 본다)
//   found.names = meshRegistry.Names();
struct SkeletalMeshPortIssueMesh {
    // null이면 메시 내용 항목(천·영역·LOD에서 빠지는 뼈)을 건너뛴다.
    const SkeletalMesh* mesh = nullptr;
    // 메시 스켈레톤이다(가상 뼈 — PUD384).
    const Skeleton* skeleton = nullptr;
    // mesh·skeleton 이름의 pool이다(mesh가 있으면 null이 아니어야 한다).
    NamePool* names = nullptr;
};

} // namespace rocks

#endif
