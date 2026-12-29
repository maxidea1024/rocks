#pragma once

#include <Base/Compiler.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <EnginePlume/SkeletalMeshPortIssueKind.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

// SkeletalMesh 포트의 편집기 문제 하나다(Docs/Design/Plume/09-DataPorts/
// 09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.9절 — SkeletalMeshPortIssues가 채운다). detail은
// UE 글의 {0} 값이다(MissingSamplingRegions·SamplingRegionsUnusable·FilteredBonesLodOut — 이름은
// 포트 칸 글, 나머지는 빈 글이고 ClothingSampling의 메시 이름은 화면이 채운다).
struct SkeletalMeshPortIssue {
    explicit SkeletalMeshPortIssue(Allocator& allocator) noexcept : detail(allocator) {
    }

    SkeletalMeshPortIssueKind kind = SkeletalMeshPortIssueKind::ClothingSampling;
    String detail;
};

} // namespace rocks

#endif
