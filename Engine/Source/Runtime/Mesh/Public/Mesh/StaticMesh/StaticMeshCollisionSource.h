#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <PhysicsAssets/SimpleCollision.h>
#include <Mesh/StaticMesh/StaticMeshRenderLod.h>

// 정적 메시 충돌 원천 함수다(Docs/Design/PhysicsModule 7.1.30절 PH6e3b). 실행 중 로드(물리 원소)와
// 쿠킹(물리 쿠킹 형상)이 같은 함수로 convex 점과 충돌 삼각형을 만든다 — 두 경로의 원천이 bit로
// 같아야 쿠킹 형상과 실행 중 형상이 같다.
//
// 사용 예(쿠킹):
//   bool identity = false;
//   if (auto baked = BakeConvexPoints(convex, geometry, points, identity); !baked) { ... }
//   const uint32 lod = StaticMeshCollisionLod(mesh.lodForCollision, lods.Size());
//   if (StaticMeshCollisionTriangleCount(lods[lod]) != 0) {
//       ExtractStaticMeshCollisionTriangles(lods[lod], bytes, vertices, indices);
//   }
namespace rocks {

// 프로젝트 기본 complexity다(UE UPhysicsSettings DefaultShapeComplexity의 기본값 — PhysicsModule
// 7.1.29절).
inline constexpr CollisionComplexity DefaultShapeComplexity = CollisionComplexity::SimpleAndComplex;

// Default를 프로젝트 기본 complexity로 푼다.
inline CollisionComplexity ResolveCollisionComplexity(CollisionComplexity complexity) noexcept {
    return complexity == CollisionComplexity::Default ? DefaultShapeComplexity : complexity;
}

// 메시가 complex 삼각형을 쓰는지다: SimpleAsComplex에 단순 형상이 있으면 쓰지 않는다(UE
// bMakeComplexGeometry — ChaosInterfaceUtils.cpp:95, 쿠킹 GetCookInfo의 CTF_UseSimpleAsComplex —
// BodySetup.cpp:326). 실행 중 로드와 쿠킹이 같은 판정을 쓴다(PhysicsModule 7.1.30절 PH6e3b).
ROCKS_MESH_API bool StaticMeshUsesComplexTriangles(CollisionComplexity complexity,
                                                   const SimpleCollision& collision) noexcept;

// convex 원소 transform을 굽기에 쓰지 못해 단위 transform으로 굽는지다(유효하지 않은 transform —
// UE GetCookInfoConvex). BakeConvexPoints와 쿠킹 너겟 적중 경고(점을 굽지 않는 경로)가 같은 판정을
// 쓴다(PhysicsModule 9.9.3절 PH9e4b).
//
// 사용 예:
//   if (ConvexBakeUsesIdentity(convex.transform)) { /* InvalidSetting 경고 */ }
ROCKS_MESH_API bool ConvexBakeUsesIdentity(const Transform& transform) noexcept;

// convex 원소 점(원소 공간)에 원소 transform을 적용해 메시 공간 점으로 굽는다(UE GetCookInfoConvex
// — BodySetup.cpp:285-296). ConvexBakeUsesIdentity면 UE처럼 단위 transform이고 identityUsed가
// 참이다(호출자가 Warning을 남긴다). out을 비우고 채운다. 오류: 할당 실패.
ROCKS_MESH_API Result<void> BakeConvexPoints(const CollisionConvex& convex,
                                             const ConvexGeometry& geometry, Array<Vec3d>& out,
                                             bool& identityUsed) noexcept;

// 충돌에 쓸 LOD 번호다(lodForCollision을 [0, lodCount − 1]로 자른다 — UE GetPhysicsTriMeshData의
// LODForCollision 자르기). lodCount는 1 이상이어야 한다.
ROCKS_MESH_API uint32 StaticMeshCollisionLod(int32 lodForCollision, usize lodCount) noexcept;

// lod에서 충돌을 켠 섹션의 삼각형 수다.
ROCKS_MESH_API usize StaticMeshCollisionTriangleCount(const StaticMeshRenderLod& lod) noexcept;

// 검증한 LOD byte(ValidateStaticMeshIndices 통과 — 구간·형식·index 범위)에서 위치 전부와 충돌 켠
// 섹션의 삼각형을 꺼낸다(UE GetPhysicsTriMeshData). 삼각형은 v0·v1을 바꾼 기하 앞면 순서다(UE
// bFlipNormals — StaticMesh.cpp:9343, 어댑터 경계 4절의 한 교환 자리). vertices·indices를 비우고
// 채운다. slots가 있으면 삼각형마다 섹션 머티리얼 슬롯 번호를 채운다(PhysicsModule 7.1.32절 PH7b2 —
// UE FTriMeshCollisionData::MaterialIndices). cornerUvs가 있으면 모서리마다의 UV를 채널 순으로
// 채운다(14.6절 — 채널 c, 삼각형 t, 모서리 k는 [(c × 삼각형 수 + t) × 3 + k], 채널 수는
// StaticMeshRenderLodTexCoordCount). 모서리의 차례는 indices와 같다. 오류: 슬롯 번호가 uint16
// 밖(CorruptData), 할당 실패(out은 채우던 중일 수 있다 — 버린다).
ROCKS_MESH_API Result<void>
ExtractStaticMeshCollisionTriangles(const StaticMeshRenderLod& lod, Span<const uint8> data,
                                    Array<Vec3d>& vertices, Array<uint32>& indices,
                                    Array<uint16>* slots = nullptr,
                                    Array<Vec2>* cornerUvs = nullptr) noexcept;

// 모서리 UV를 쿠킹 bulk의 byte로 바꾼다(little-endian float, 모서리마다 u와 v). out을 비우고
// 채운다. 오류: 할당 실패.
ROCKS_MESH_API Result<void> EncodeTriangleUvs(Span<const Vec2> uvs, Array<uint8>& out) noexcept;

// EncodeTriangleUvs의 byte를 읽는다. out을 비우고 채운다. 오류: 채널 수가 1–MeshMaxTexCoords가
// 아니거나 길이가 비었거나 채널마다 같은 수의 삼각형으로 나뉘지 않으면 CorruptData, 할당 실패.
ROCKS_MESH_API Result<void> DecodeTriangleUvs(Span<const uint8> bytes, uint32 channelCount,
                                              Array<Vec2>& out) noexcept;

} // namespace rocks
