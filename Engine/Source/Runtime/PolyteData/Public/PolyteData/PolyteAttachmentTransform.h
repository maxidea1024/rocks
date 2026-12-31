#pragma once

#include <Core/Math/Vector3.h>

// 조립 메시의 부품을 놓는 변환이다(Docs/Design/Polyte 11.3.1절).
namespace rocks {

// 부품 공간의 점 p를 메시 공간의 axisX·p.x + axisY·p.y + axisZ·p.z + origin으로 옮긴다. 음수 배율,
// 축마다 다른 배율, 기울임을 모두 나타낸다. 길이는 cm다.
struct PolyteAttachmentTransform {
    Vec3 axisX{1.0f, 0.0f, 0.0f};
    Vec3 axisY{0.0f, 1.0f, 0.0f};
    Vec3 axisZ{0.0f, 0.0f, 1.0f};
    Vec3 origin{};
};

// 선형 부분의 행렬식이다. 음수면 거울처럼 뒤집는 변환이다.
ROCKS_POLYTEDATA_API double
PolyteAttachmentDeterminant(const PolyteAttachmentTransform& transform) noexcept;

// 변환이 길이를 늘리는 배수의 상한이다. 세 축이 서로 직각이면 가장 긴 축의 길이이고(float로 적은
// 회전은 반올림만큼 클 수 있다), 아니면 참값(최대 특잇값)보다 작지 않다. 그래서 구를 "가운데는
// 변환, 반지름은 이 배수"로 옮기면 안에 있던 것이 늘 안에 있다. 쿠킹이 표에 적고 셰이더가 읽는
// 값이므로 같은 변환이면 bit까지 같다.
ROCKS_POLYTEDATA_API float
PolyteAttachmentStretch(const PolyteAttachmentTransform& transform) noexcept;

// 값이 모두 유한하고 부피를 0으로 만들지 않는지다.
ROCKS_POLYTEDATA_API bool
IsPolyteAttachmentValid(const PolyteAttachmentTransform& transform) noexcept;

} // namespace rocks
