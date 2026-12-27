#pragma once

#include <Core/Result.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshCheckIssue.h>
#include <DynamicMesh/MeshCheckOptions.h>

namespace rocks {

// 메시의 이웃 관계가 맞는지 모두 본다(UE FDynamicMesh3::CheckValidity). 편집 시험과 진단에 쓴다.
// 걸리는 시간은 모서리 수 n에 대해 n log n이다.
//
// 결과가 참이면 맞고, 거짓이면 issue에 처음 어긋난 자리를 채운다. 참이면 issue는 기본값이다.
// 오류: 작업 배열을 잡지 못하면 allocator 오류다.
//
// 사용 예(이어 붙인 메시의 방향이 하나인지):
//   MeshCheckOptions options;
//   options.allowOppositeOrientation = false;
//   MeshCheckIssue issue;
//   auto checked = CheckMesh(mesh, options, issue);
//   if (checked && !checked.Value()) { ... issue.element ... }
ROCKS_DYNAMICMESH_API Result<bool>
CheckMesh(const DynamicMesh& mesh, const MeshCheckOptions& options, MeshCheckIssue& issue) noexcept;

} // namespace rocks
