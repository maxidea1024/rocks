#pragma once

#include <AssetRuntime/BulkData.h>
#include <Collision/CookedShapeFormat.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks {

// 정적 메시의 쿠킹 물리 형상이다(Docs/Design/PhysicsModule 7.1.30절 PH6e3b — UE BodySetup
// CookedFormatData). 쿠킹 처리기가 convex·충돌 LOD 삼각형을 물리 쿠킹 API로 구워 패키지 안 bulk로
// 싣고, 로드 경로가 형식·byte를 원소의 쿠킹 형상(CookedShape)으로 붙인다. 에디터 패키지는 비어
// 있다(format.libraryVersion 0).
//
// 사용 예(로드):
//   if (mesh.cookedCollision.IsPresent()) {
//       const BulkDataRef& ref = mesh.cookedCollision.convexes[index];
//       if (!ref.IsEmpty()) { auto bytes = package.BulkBytes(ref); ... }
//   }
ROCKS_STRUCT()
struct StaticMeshCookedCollision {
    ROCKS_GENERATED_BODY()

    explicit StaticMeshCookedCollision(Allocator& allocator) noexcept
        : convexes(allocator), triangleSlots(allocator) {
    }

    // 쿠킹 형상이 있는지다(쿠킹 패키지).
    bool IsPresent() const noexcept {
        return format.libraryVersion != 0;
    }

    // 비운다(할당기는 그대로).
    void Reset() noexcept {
        format = CookedShapeFormat{};
        convexes.Clear();
        triangles = BulkDataRef{};
        triangleSlots.Clear();
        triangleUvs = BulkDataRef{};
        triangleUvChannels = 0;
        trianglesFromOtherMesh = false;
    }

    // 쿠킹 형식이다(모든 형상이 같다 — PC05).
    ROCKS_PROPERTY() CookedShapeFormat format;
    // simpleCollision.convexes와 같은 순서·같은 수의 쿠킹 hull이다(쿠킹하지 못한 convex는 빈 ref).
    ROCKS_PROPERTY() Array<BulkDataRef> convexes;
    // 충돌 LOD의 complex 삼각형 쿠킹 메시다(충돌 삼각형이 없으면 빈 ref).
    ROCKS_PROPERTY() BulkDataRef triangles;
    // 쿠킹 삼각형의 압축 재질 번호 → 머티리얼 슬롯 표다(PhysicsModule 7.1.32절 PH7b2b — 32개 이하,
    // 비면 삼각형별 재질 없음).
    ROCKS_PROPERTY() Array<uint16> triangleSlots;
    // 삼각형마다 모서리 UV다(PhysicsModule 14.6절 — EncodeTriangleUvs의 byte). 물리 재질 마스크를
    // 쓰는 메시(StaticMesh::supportPhysicalMaterialMasks)와 물리 설정 supportUvFromHitResults를 켠
    // 쿠킹만 있다. triangles가 비면 함께 빈다.
    ROCKS_PROPERTY() BulkDataRef triangleUvs;
    // triangleUvs의 UV 채널 수다. triangleUvs가 비면 0이다.
    ROCKS_PROPERTY() uint32 triangleUvChannels = 0;
    // triangles를 다른 메시(StaticMesh::complexCollisionMesh)에서 만들었는지다. 그 필드는
    // 에디터에만 있으므로 로드 경로는 이 값으로 렌더 LOD가 triangles의 소스가 아님을 안다.
    ROCKS_PROPERTY() bool trianglesFromOtherMesh = false;
};

} // namespace rocks
