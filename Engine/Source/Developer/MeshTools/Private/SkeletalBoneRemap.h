#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {

class MeshSource;

namespace skeletal_mesh_import {

// mesh의 영향(기본 가중치와 가중치 프로필) 본 번호를 map[옛 번호]로 바꾼다(map의 없는 본은
// NoParentBone). 정점이 쓰는 본이 map에 없으면 거짓이다(그때 mesh는 일부가 바뀐 채라 버린다).
// 재임포트가 남길 LOD와 LOD 임포트가 함께 쓴다(Docs/Design/MeshEditor 10장 MXD18·MXD19).
Result<bool> RemapInfluences(MeshSource& mesh, Span<const int32> map) noexcept;

} // namespace skeletal_mesh_import
} // namespace rocks
