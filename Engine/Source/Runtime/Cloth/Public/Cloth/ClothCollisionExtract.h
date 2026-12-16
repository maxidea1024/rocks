#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Cloth/ClothCollisionData.h>

namespace rocks {

class Package;
class PhysicsAsset;

// physics asset의 body 형상을 천 충돌 원천으로 꺼낸다(UE FClothingSimulationCollider::
// ExtractPhysicsAssetCollision — Docs/Design/ClothSimulation 11.2.2절·11.5.8절). body 차례로 캡슐 →
// 구 → 테이퍼드 캡슐 → 상자 → convex를 넣는다. 실린더는 UE에 원소가 없어 건너뛴다. convex는 점
// bulk를 package에서 읽어 원소 transform으로 굽고 UE 쿠킹과 같은 Chaos convex 면을 만든다.
// 원소의 충돌 켜짐·질량 표지와 body 충돌 응답은 보지 않는다(UE도 형상만 본다).
//
// 사용 예:
//   ClothCollisionData collision(allocator);
//   if (auto extracted = ExtractClothCollision(asset, &package, boneNames, 1.0, collision);
//       !extracted) {
//       return extracted;
//   }
//
// 인자:
// - asset: 검증된 physics asset이다(ValidatePhysicsAsset — 비유한 값은 거기서 걸린다).
// - package: asset의 package다(convex 점 bulk를 읽는다). convex가 없는 asset이면 null이어도 되고,
//   convex가 있는데 null이면 계약 위반이다. package의 Registry 소유 스레드에서 부른다.
// - meshBoneNames: 메시 참조 뼈 이름(번호 차례)이다. body 뼈 이름과 같은 첫 번호가 그 body의 뼈다.
//   없으면 −1이고 그 body 형상은 뼈 없이 컴포넌트 공간에 놓인다(UE도 건너뛰지 않는다).
// - rootBoneScale: 메시 기준 pose 0번 뼈 scale의 X다(뼈가 없으면 1).
// - out: 먼저 비운 뒤 채운다.
//
// 오류: convex bulk 읽기 실패는 LoadConvexGeometry의 오류(CorruptPackage·CorruptData 등)이고, 그
// 밖은 할당 실패(OutOfMemory)뿐이다. 실패하면 out은 일부만 찬 상태다.
ROCKS_CLOTH_API Result<void> ExtractClothCollision(const PhysicsAsset& asset,
                                                   const Package* package,
                                                   Span<const Name> meshBoneNames,
                                                   double rootBoneScale,
                                                   ClothCollisionData& out) noexcept;

} // namespace rocks
