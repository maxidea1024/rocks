#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <ProceduralMesh/ProceduralMeshGeometry.h>

namespace rocks {

// 원점이 가운데인 상자다(UE GenerateBoxMesh). 면마다 정점 넷으로 모두 24개이고 법선·접선·UV도
// 채운다. halfExtent는 축마다 가운데에서 면까지의 거리(cm)다.
//
// 오류: 유한하지 않거나 음수인 halfExtent는 InvalidArgument, 할당 실패 OutOfMemory. 실패하면 out은
// 빈다.
//
// 사용 예:
//   ProceduralMeshGeometry box(allocator);
//   auto made = GenerateBoxMesh(Vec3(50.0f, 50.0f, 50.0f), box);
ROCKS_PROCEDURALMESH_API Result<void> GenerateBoxMesh(const Vec3& halfExtent,
                                                      ProceduralMeshGeometry& out) noexcept;

// 네 정점의 사각형을 삼각형 (a, b, d), (b, c, d)로 indices 뒤에 더한다(UE
// ConvertQuadToTriangles). 앞에서 볼 때 반시계 방향으로 a, b, c, d를 준다. 실패(OutOfMemory)하면
// indices는 그대로다.
ROCKS_PROCEDURALMESH_API Result<void> AppendQuad(Array<uint32>& indices, uint32 a, uint32 b,
                                                 uint32 c, uint32 d) noexcept;

// numX × numY 정점 격자의 삼각형 번호다(UE CreateGridMeshTriangles). 정점 (x, y)의 번호는
// x * numY + y로 본다(CreateGridWelded의 차례와 다르다). winding을 바꾸면 앞면이 뒤집힌다.
//
// numX·numY가 2보다 작으면 빈 결과다. 오류: 음수이거나 정점 수가 uint32를 넘으면 InvalidArgument,
// 할당 실패 OutOfMemory. 실패하면 out은 빈다.
ROCKS_PROCEDURALMESH_API Result<void> CreateGridTriangles(int32 numX, int32 numY, bool winding,
                                                          Array<uint32>& out) noexcept;

// 정점을 나눠 쓰는 평평한 격자다(UE CreateGridMeshWelded). 원점이 가운데이고 z = 0, 정점 (x, y)의
// 번호는 y * numX + x다. positions·indices·uvs를 채운다. spacing은 정점 사이 거리(cm)다.
//
// 빈 결과와 오류는 CreateGridTriangles와 같고, 유한하지 않은 spacing도 InvalidArgument다.
//
// 사용 예(10 m 바닥, 1 m 칸):
//   auto made = CreateGridWelded(11, 11, 100.0f, floor);
ROCKS_PROCEDURALMESH_API Result<void> CreateGridWelded(int32 numX, int32 numY, float spacing,
                                                       ProceduralMeshGeometry& out) noexcept;

// 칸마다 정점 넷을 따로 쓰는 격자다(UE CreateGridMeshSplit). UV0은 칸 안의 0–1, UV1은 칸
// 가운데다. positions·indices·uvs·uv1s를 채운다.
//
// UE의 계산을 그대로 옮긴다: 가운데를 정점 수로 잡아 반 칸 치우치고, 칸의 높이가
// (칸 번호 % 5) * spacing으로 계단이 진다. 평평한 격자는 CreateGridWelded를 쓴다.
//
// 빈 결과와 오류는 CreateGridWelded와 같다.
ROCKS_PROCEDURALMESH_API Result<void> CreateGridSplit(int32 numX, int32 numY, float spacing,
                                                      ProceduralMeshGeometry& out) noexcept;

} // namespace rocks
