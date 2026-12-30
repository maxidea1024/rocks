#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <ProceduralMesh/ProceduralMeshTangent.h>

namespace rocks {

// 삼각형에서 정점의 법선과 접선을 계산한다(UE CalculateTangentsForMesh —
// Docs/Design/DynamicMesh 3.3절). 같은 자리(축마다 0.0001 cm 이하)의 정점은 번호가 달라도 법선을
// 함께 부드럽게 한다. 접선은 그 정점을 직접 쓰는 삼각형의 UV 방향이다.
//
// uvs: 비었거나 positions와 같은 길이. 비면 삼각형의 변 방향을 접선으로 쓴다.
// normals·tangents: 정점마다 하나씩 채운다. 방향을 정할 수 없는 정점의 법선은 +Z, 접선은 법선에
// 수직인 축 하나다.
//
// 오류: 길이가 다른 배열·3의 배수가 아닌 번호 수·범위 밖 번호·유한하지 않은 값은
// InvalidArgument, 할당 실패 OutOfMemory. 실패하면 출력은 그대로다.
//
// 사용 예:
//   auto made = CalculateMeshTangents(mesh.positions.View(), mesh.indices.View(), mesh.uvs.View(),
//                                     mesh.normals, mesh.tangents);
ROCKS_PROCEDURALMESH_API Result<void>
CalculateMeshTangents(Span<const Vec3> positions, Span<const uint32> indices, Span<const Vec2> uvs,
                      Array<Vec3>& normals, Array<ProceduralMeshTangent>& tangents) noexcept;

} // namespace rocks
