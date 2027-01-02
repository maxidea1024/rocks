#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Physics/PhysicsSettings.h>
#include <World/Physics/BodyShapeElement.h>

namespace rocks {

// 두 형상이 겹치는지 장면 없이 본다(Docs/Design/PhysicsModule 15.8절). Physics Asset을 만들 때 기준
// 자세에서 겹치는 body의 쌍을 찾는 데 쓴다.
//
// 형상은 저마다의 공간(cm)에 있고 place로 놓는다. 배율은 body를 만들 때와 같은 규칙으로 형상에
// 곱한다(상자는 축마다, 구는 가장 작은 축, 캡슐은 길이와 반지름을 따로). 닿기만 한 것도 겹침이다
// (PhysicsScene의 겹침 질의와 같다). 원소의 충돌 켬은 보지 않는다. 삼각형 메시끼리는 견줄 수 없어
// 늘 거짓이다.
//
// 사용 예:
//   const BodyShapeElement ball = BodyShapeElement::Sphere(10.0);
//   Transform right;
//   right.translation = Vec3d(15.0, 0.0, 0.0);
//   auto overlaps = OverlapsBodyShapes(Span<const BodyShapeElement>(&ball, 1), Transform(),
//                                      Span<const BodyShapeElement>(&ball, 1), right, settings);
//   // overlaps.Value()는 참이다.
//
// 오류: 원소가 없음, 모르는 원소 종류, 유한하지 않은 값, 정규화할 수 없는 회전은 InvalidArgument,
// 점이나 삼각형으로 형상을 만들 수 없으면 그 오류(body를 만들 때와 같다), 할당 실패.
//
// 부를 때마다 형상을 만든다. 많은 쌍을 볼 때는 상자로 먼저 거른다. 스레드: 어느 스레드에서나 부를
// 수 있다.
ROCKS_PHYSICS_API Result<bool> OverlapsBodyShapes(Span<const BodyShapeElement> first,
                                                  const Transform& firstPlace,
                                                  Span<const BodyShapeElement> second,
                                                  const Transform& secondPlace,
                                                  const PhysicsSettings& settings) noexcept;

} // namespace rocks
