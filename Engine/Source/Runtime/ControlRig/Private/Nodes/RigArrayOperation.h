#pragma once

#include <Base/Types.h>
#include <ControlRig/RigNodeContext.h>
#include <ControlRig/RigValueSlot.h>
#include <ControlRig/RigValueType.h>

// 배열을 읽는 노드와 고치는 노드가 함께 쓰는 것이다(Docs/Design/ControlRig 10.6절).
namespace rocks::rig_nodes {

// 배열에 담을 수 있는 타입이다. 값 타입 모두다.
inline constexpr RigValueType ArrayTypes[] = {
    RigValueType::Bool,      RigValueType::Int,   RigValueType::Float,   RigValueType::Name,
    RigValueType::Vec2,      RigValueType::Vec3,  RigValueType::Rotator, RigValueType::Quaternion,
    RigValueType::Transform, RigValueType::Color, RigValueType::Enum,    RigValueType::Element,
    RigValueType::PoseItem,
};

// type의 원소 count개를 옮기는 만큼을 명령의 수에 더한다. 거짓이면 노드는 바로 돌아간다.
bool SpendItems(RigNodeContext& context, RigValueType type, uint64 count) noexcept;

// 원소의 번호다. 음수는 뒤에서 센다(−1은 마지막). 밖이면 IndexOutOfRange를 알리고 거짓이다.
bool ResolveIndex(RigNodeContext& context, int32 index, uint32 count, uint32& out) noexcept;

// source에서 target으로 type의 원소 count개를 옮긴다. 자리가 겹쳐도 된다.
void MoveItems(RigValueType type, void* target, const void* source, uint32 count) noexcept;

// source의 first부터 count개를 target의 targetFirst부터 옮긴다. 두 배열의 타입이 같아야 한다.
void MoveItems(const RigValueSlot& target, uint32 targetFirst, const RigArray& source, uint32 first,
               uint32 count) noexcept;

// source의 원소를 거꾸로 target에 쓴다. 길이가 같아야 하고, 같은 배열이어도 된다.
void ReverseItems(const RigValueSlot& target, const RigArray& source) noexcept;

} // namespace rocks::rig_nodes
