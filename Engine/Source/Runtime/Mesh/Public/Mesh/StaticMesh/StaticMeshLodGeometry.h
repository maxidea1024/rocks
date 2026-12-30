#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMeshRenderLod.h>

namespace rocks {

// 검증한 LOD byte(ValidateStaticMeshIndices 통과)에서 위치와 index를 그대로 꺼낸다. 섹션의
// firstIndex는 indices의 번호다. 기하만 보는 빌드(거리장 — Docs/Design/Renderer 37.5a절)가 쓴다.
// 충돌 삼각형은 섹션을 거르고 감는 방향을 바꾸는 ExtractStaticMeshCollisionTriangles를 쓴다.
// positions·indices를 비우고 채운다. 오류: 할당 실패(내용은 채우던 중일 수 있다 — 버린다).
//
// 사용 예:
//   Array<Vec3> positions(allocator);
//   Array<uint32> indices(allocator);
//   if (auto read = ReadStaticMeshLodGeometry(lod, bytes, positions, indices); !read) {
//       return read;
//   }
ROCKS_MESH_API Result<void> ReadStaticMeshLodGeometry(const StaticMeshRenderLod& lod,
                                                      Span<const uint8> data,
                                                      Array<Vec3>& positions,
                                                      Array<uint32>& indices) noexcept;

} // namespace rocks
