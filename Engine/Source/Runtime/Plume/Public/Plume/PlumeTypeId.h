#pragma once

#include <Base/Types.h>

namespace rocks {

// Plume 타입 등록표의 항목 번호다(Docs/Design/Plume/05-ParametersAndData.ko.md 5.8.1절). 0은
// 무효다. 내장 타입은 PlumeTypes의 고정 번호이고 프로세스마다 같다. 사용자 enum·struct 번호는
// 등록 순서로 정해지므로 저장 형식에 쓰지 않는다(저장은 타입 이름 — PlumeTypeRegistry::Name).
struct PlumeTypeId {
    uint32 value = 0;

    constexpr bool IsValid() const noexcept {
        return value != 0;
    }

    friend constexpr bool operator==(PlumeTypeId, PlumeTypeId) noexcept = default;
};

// 5.1절 내장 타입이다. 이름은 PlumeTypeRegistry::Name으로 읽는다("float"·"vec3"…).
namespace PlumeTypes {

inline constexpr PlumeTypeId Float{1};
inline constexpr PlumeTypeId Half{2};
inline constexpr PlumeTypeId Vec2{3};
inline constexpr PlumeTypeId Vec3{4};
inline constexpr PlumeTypeId Vec4{5};
inline constexpr PlumeTypeId HalfVec2{6};
inline constexpr PlumeTypeId HalfVec3{7};
inline constexpr PlumeTypeId HalfVec4{8};
inline constexpr PlumeTypeId Color{9};
inline constexpr PlumeTypeId Quat{10};
inline constexpr PlumeTypeId Matrix{11};
inline constexpr PlumeTypeId Position{12};
inline constexpr PlumeTypeId Int{13};
inline constexpr PlumeTypeId Bool{14};
inline constexpr PlumeTypeId Id{15};
inline constexpr PlumeTypeId RandInfo{16};
inline constexpr PlumeTypeId Double{17};
inline constexpr PlumeTypeId Object{18};
inline constexpr PlumeTypeId Material{19};
inline constexpr PlumeTypeId StaticMesh{20};
inline constexpr PlumeTypeId Texture{21};
inline constexpr PlumeTypeId RenderTarget{22};
inline constexpr PlumeTypeId DataPort{23};
inline constexpr PlumeTypeId ParameterMap{24};
inline constexpr PlumeTypeId GenericNumeric{25};
inline constexpr PlumeTypeId Wildcard{26};

// 내장 타입 수(번호 1..BuiltinCount)다.
inline constexpr uint32 BuiltinCount = 26;

// 사용자 타입 첫 번호다. 내장 타입을 더해도 사용자 번호가 밀리지 않게 띄운다.
inline constexpr uint32 FirstUserId = 256;

// 사용자 타입 상한이다(넘으면 등록이 CapacityExceeded).
inline constexpr uint32 MaxUserTypes = 4096;

} // namespace PlumeTypes

} // namespace rocks
