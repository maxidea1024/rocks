#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Mesh/SkeletalMesh/SkeletalMeshMorphFile.h>

// 원본 LOD의 morph 파일 기록(SkeletalMeshSourceLod::morphFiles)을 고치는 도움이다
// (Docs/Design/MeshEditor 17.10절 MX9f3). MeshTools 안에서만 쓴다.
namespace rocks {

// morph가 kept에 없는 기록을 지운다.
void KeepMorphFiles(Array<SkeletalMeshMorphFile>& files, Span<const Name> kept) noexcept;

// morph가 kept에 있는 files의 기록을 out 끝에 복사한다. 오류: 할당 실패.
Result<void> CopyMorphFiles(Span<const SkeletalMeshMorphFile> files, Span<const Name> kept,
                            Array<SkeletalMeshMorphFile>& out) noexcept;

} // namespace rocks
