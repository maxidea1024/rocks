#pragma once

#include <Base/Types.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

// 렌더러 layout 자리 하나가 받는 열 타입 목록과 자주 쓰는 목록이다(Docs/Design/Plume/10-Renderers/
// 10.14-Pu7RibbonMeshLight.ko.md 10.14.5절).
// 허용 타입 목록의 최대 길이다.
inline constexpr usize PlumeLayoutMaxTypes = 3;

// 자리 하나가 받는 열 타입이다.
struct PlumeLayoutTypes {
    PlumeTypeId types[PlumeLayoutMaxTypes];
    usize count = 0;
};

inline constexpr PlumeLayoutTypes PlumeLayoutPositionTypes{{PlumeTypes::Position, PlumeTypes::Vec3},
                                                           2};
inline constexpr PlumeLayoutTypes PlumeLayoutColorTypes{
    {PlumeTypes::Color, PlumeTypes::Vec4, PlumeTypes::HalfVec4}, 3};
inline constexpr PlumeLayoutTypes PlumeLayoutVec2Types{{PlumeTypes::Vec2, PlumeTypes::HalfVec2}, 2};
inline constexpr PlumeLayoutTypes PlumeLayoutVec3Types{{PlumeTypes::Vec3, PlumeTypes::HalfVec3}, 2};
inline constexpr PlumeLayoutTypes PlumeLayoutVec4Types{{PlumeTypes::Vec4, PlumeTypes::HalfVec4}, 2};
inline constexpr PlumeLayoutTypes PlumeLayoutQuatTypes{
    {PlumeTypes::Quat, PlumeTypes::Vec4, PlumeTypes::HalfVec4}, 3};
inline constexpr PlumeLayoutTypes PlumeLayoutFloatTypes{{PlumeTypes::Float, PlumeTypes::Half}, 2};
inline constexpr PlumeLayoutTypes PlumeLayoutIntTypes{{PlumeTypes::Int}, 1};
inline constexpr PlumeLayoutTypes PlumeLayoutBoolTypes{{PlumeTypes::Bool}, 1};
inline constexpr PlumeLayoutTypes PlumeLayoutIdTypes{{PlumeTypes::Id, PlumeTypes::Int}, 2};

} // namespace rocks
