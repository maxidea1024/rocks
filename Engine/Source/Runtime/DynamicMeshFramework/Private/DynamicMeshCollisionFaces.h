#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <DynamicMesh/DynamicMesh.h>
#include <ProceduralMesh/RuntimeCollisionShape.h>
#include <World/Physics/TriangleMeshData.h>
#include <World/Physics/TriangleUvData.h>

namespace rocks::detail {

// 편집 메시의 충돌 삼각형이다(Docs/Design/DynamicMesh 6.5절). 정점은 메시의 정점 번호 차례이고 빈
// 번호를 건너뛴다. 면은 삼각형 번호의 차례이고, 넓이가 없는 삼각형을 뺀다(UE
// GetPhysicsTriMeshData).

// 정점을 vertices 뒤에 더한다. 오류: 할당 실패, Overflow.
Result<void> AppendCollisionPoints(const DynamicMesh& mesh, Array<Vec3d>& vertices) noexcept;

// 빈 out과 faceIds를 채운다. faceIds는 면마다 삼각형 번호다. 면의 재질 슬롯은 머티리얼 번호다.
// 충돌할 면이 없으면 둘 다 빈 채로 둔다. 오류: 할당 실패, Overflow. 실패하면 채우던 중일 수 있다.
ROCKS_DYNAMICMESHFRAMEWORK_API Result<void> BuildCollisionFaces(const DynamicMesh& mesh,
                                                                TriangleMeshData& out,
                                                                Array<uint32>& faceIds) noexcept;

// BuildCollisionFaces를 지금 부르면 면의 번호와 재질 슬롯이 앞의 결과와 같은지다. 그사이에 메시의
// 이웃 관계는 그대로였어야 한다. 정점의 위치는 보지 않는다.
ROCKS_DYNAMICMESHFRAMEWORK_API bool HasSameCollisionFaces(const DynamicMesh& mesh,
                                                          const TriangleMeshData& faces,
                                                          Span<const uint32> faceIds) noexcept;

// 빈 out에 면마다 세 모서리의 UV를 채운다. faceIds는 BuildCollisionFaces가 준 것이고 모서리의
// 차례도 그것과 같다. 채널은 메시의 UV 층이고, 값이 없는 삼각형은 (0, 0)이다. 오류: 할당 실패.
ROCKS_DYNAMICMESHFRAMEWORK_API Result<void> BuildCollisionUvs(const DynamicMesh& mesh,
                                                              Span<const uint32> faceIds,
                                                              TriangleUvData& out) noexcept;

// BuildCollisionUvs를 지금 부르면 uvs와 같은 값이 나오는지다. faceIds의 삼각형이 모두 메시에 있어야
// 한다(HasSameCollisionFaces가 참이다).
ROCKS_DYNAMICMESHFRAMEWORK_API bool HasSameCollisionUvs(const DynamicMesh& mesh,
                                                        Span<const uint32> faceIds,
                                                        const TriangleUvData& uvs) noexcept;

// shape의 면 face가 메시의 삼각형 shape.faceIds[face]와 같은 자리에 있는지다. 그 번호가 메시에
// 있어야 한다.
bool IsFaceInPlace(const DynamicMesh& mesh, const RuntimeCollisionShape& shape,
                   usize face) noexcept;

} // namespace rocks::detail
