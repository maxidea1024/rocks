#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Cloth/ClothCollisionData.h>
#include <Cloth/ClothCollisionSourceShapes.h>

// 충돌 원천 꺼내기다(UE FClothCollisionSource::ExtractCollisions — Docs/Design/ClothSimulation
// 11.7.6절). 원천은 (다른 skeletal mesh 컴포넌트, physics asset)이고, 그 구·캡슐·테이퍼드 캡슐을
// 천 컴포넌트의 외부 충돌 공간으로 옮겨 frame 외부 목록(ClothSolverFrame::externalCollisions)에
// 붙인다.
//
// 사용 예(원천 등록 때 한 번, 프레임마다 덧붙이기):
//   ClothCollisionSourceShapes cache(allocator);
//   (void)ExtractClothCollisionSource(asset, sourceMeshBoneNames, cache);
//   ...
//   external.spheres.Clear(); ...                       // 프레임 처음에 외부 목록을 비운다
//   const Transform toCloth = ClothCollisionSourceToCloth(sourceToWorld, clothToWorld);
//   if (auto added = AppendClothCollisionSource(cache, sourceBones, toCloth, external); !added) {
//       ...
//   }
namespace rocks {

class PhysicsAsset;

// physics asset의 body 차례로 원천 캐시를 만든다(UE 첫 복사). body 뼈 이름과 같은 원천 메시 뼈가
// 없으면 그 body를 건너뛴다. 있으면 그 body의 구 → 캡슐 → 테이퍼드 캡슐을 넣는다(캡슐은 구0 =
// 중심 − 반 길이 축, 테이퍼드 캡슐은 구0 = 중심 + 반 길이 축 — UE 그대로, 길이 0도 연결). 상자·
// convex는 꺼내지 않는다.
//
// 인자:
// - asset: 검증된 physics asset이다(ValidatePhysicsAsset).
// - sourceMeshBoneNames: 원천 메시 참조 뼈 이름(번호 차례)이다. 같은 이름의 첫 번호가 그 body의
//   뼈다.
// - out: 먼저 비운 뒤 채운다.
//
// 오류: 할당 실패(OutOfMemory)뿐이다. 실패하면 out은 일부만 찬 상태다.
ROCKS_CLOTH_API Result<void> ExtractClothCollisionSource(const PhysicsAsset& asset,
                                                         Span<const Name> sourceMeshBoneNames,
                                                         ClothCollisionSourceShapes& out) noexcept;

// 원천 컴포넌트 공간 → 천 외부 충돌 공간 변환 K다(UE SourceComponentTransform ×
// (DestClothComponentTransform.RemoveScaling()).Inverse()). 천 쪽은 scale을 빼고 회전을 다시
// 정규화한다. 원천이 천 컴포넌트 자신이면 이 함수 대신 항등을 쓴다(UE 같은 컴포넌트 갈래).
//
// 두 transform은 IsValid여야 한다(계약 — 어기면 assert).
ROCKS_CLOTH_API Transform ClothCollisionSourceToCloth(
    const Transform& sourceComponentToWorld, const Transform& clothComponentToWorld) noexcept;

// 원천 캐시를 외부 목록 out 끝에 붙인다(UE 프레임마다 복사). 구마다 M = 뼈 transform × K로 위치를
// 옮기고 반경에 M scale X를 곱하며(UE "균일 scale만") 뼈 번호는 −1이다. 연결 번호에는 붙이기 전
// out의 구 수를 더한다(UE는 연결 수를 더하는 버그가 있다 — 11.7.6절).
//
// 인자:
// - source: ExtractClothCollisionSource가 만든 캐시다.
// - sourceBoneTransforms: 원천 컴포넌트 공간 뼈 transform(원천 메시 뼈 번호 차례)이다. 범위 밖
//   번호의 구는 항등 뼈를 쓴다(UE GetBoneTransform 범위 밖 갈래). 읽는 칸은 IsValid여야 한다.
//   double로 넓힌 뒤 회전을 정규화한다(UE double pose).
// - sourceToCloth: ClothCollisionSourceToCloth의 값(같은 컴포넌트면 항등)이다.
// - out: 외부 목록이다. 구·연결만 늘리고 다른 칸은 건드리지 않는다.
//
// 오류: sourceToCloth나 읽는 뼈 transform이 IsValid가 아니거나 캐시 연결 번호가 범위 밖·같은
// 구면 InvalidArgument, 할당 실패 OutOfMemory다. 실패하면 out은 그대로다.
ROCKS_CLOTH_API Result<void>
AppendClothCollisionSource(const ClothCollisionSourceShapes& source,
                           Span<const Transform3f> sourceBoneTransforms,
                           const Transform& sourceToCloth, ClothCollisionData& out) noexcept;

} // namespace rocks
