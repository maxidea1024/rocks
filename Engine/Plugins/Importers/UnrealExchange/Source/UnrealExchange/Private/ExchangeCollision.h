#pragma once

#include <Base/NumericLimits.h>
#include <Collision/BodyCollisionDefaults.h>
#include <PhysicsAssets/SimpleCollision.h>

#include "ExchangeMeshCommon.h"

// UE 충돌 덤프(FKAggregateGeom·FBodyInstance의 충돌 칸) 읽기다(Docs/Design/UnrealExchange 5.5절
// 9번·22.2절 — 정적 메시와 물리 에셋이 같이 쓴다). UnrealExchange 모듈 안에서만 쓴다.
//
// 사용 예(물리 에셋 body — 오류의 detail은 body 번호):
//   auto read = ReadCollisionShapes(*this, Member(setup, "AggGeom"), bodyIndex, body.geometry,
//                                   body.convexes);
namespace rocks::exchange_detail {

// owner 인자의 이 값은 "주인 번호가 없다"는 뜻이다(오류의 detail = 그 배열의 형상 번호).
inline constexpr uint64 CollisionShapeDetail = NumericLimits<uint64>::Max();

// 없는 키는 그대로 두고 참, 있으면 UE ECollisionEnabled 값 이름이어야 참이다.
bool OptCollisionEnabled(JsonValue value, CollisionEnabled& out) noexcept;

// 없는 키는 그대로 두고 참, 있으면 UE ECollisionChannel 값 이름(ECC_WorldStatic …)이어야 참이다.
// Rocks에 없는 값(ECC_OverlapAll_Deprecated·ECC_MAX)은 거짓이다.
bool OptCollisionChannel(JsonValue value, CollisionChannel& out) noexcept;

// UE FCollisionResponse 덤프 set의 ResponseArray(기본 묶음과 다른 칸)를 out 뒤에 더한다. 형식
// 위반은 CorruptBundle(detail = owner, CollisionShapeDetail이면 그 칸 번호)이다.
Result<void> ReadChannelResponses(ExchangeMeshContext& context, JsonValue set, uint64 owner,
                                  Array<ChannelResponse>& out) noexcept;

// UE FKAggregateGeom 덤프 geometry의 형상을 out 뒤에 더한다(볼록 형상의 점·index는 convexes에 같은
// 순서로 — bulk는 임포트가 만든다). 두께 0 상자는 UE 실행 때와 같은 하한으로 올린다. 받지 않는
// 형상·값(level set 계열, 테이퍼드 캡슐 Width·bOneSidedCollision)은 UnsupportedCollisionShape
// 경고(detail = UnsupportedCollisionFeature) 뒤 버린다. 형식 위반은 CorruptBundle(detail = owner,
// CollisionShapeDetail이면 그 종류 배열의 형상 번호)이다. 값 범위는 보지 않는다(에셋 검증 몫).
Result<void> ReadCollisionShapes(ExchangeMeshContext& context, JsonValue geometry, uint64 owner,
                                 SimpleCollision& out, Array<ConvexGeometry>& convexes) noexcept;

} // namespace rocks::exchange_detail
