#include "RigValueSet.h"

#include "RigNumbers.h"
#include "RigValueEquality.h"

#include <ControlRig/RigElementRef.h>
#include <ControlRig/RigPoseItem.h>
#include <Core/Assert.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/Name.h>
#include <Platform/Memory.h>

namespace rocks::rig_nodes {

namespace {

// 수를 섞는다. -0은 0과 같다. NaN이면 거짓이다.
bool MixNumbers(const double* numbers, uint32 count, uint64& hash) noexcept {
    for (uint32 index = 0; index < count; ++index) {
        if (math::IsNaN(numbers[index])) {
            return false;
        }

        hash = HashCombine(hash,
                           platform::BitCast<uint64>(numbers[index] == 0.0 ? 0.0 : numbers[index]));
    }

    return true;
}

bool MixTransform(const Transform3d& transform, uint64& hash) noexcept {
    const double numbers[] = {
        transform.rotation.x,    transform.rotation.y,    transform.rotation.z,
        transform.rotation.w,    transform.translation.x, transform.translation.y,
        transform.translation.z, transform.scale.x,       transform.scale.y,
        transform.scale.z,
    };
    return MixNumbers(numbers, 10, hash);
}

uint64 HashElement(const RigNodeContext& context, const RigElementRef& element) noexcept {
    return Hash<RigElementKey>{}(context.Resolve(element).key);
}

bool MixPoseItem(const RigNodeContext& context, const RigPoseItem& item, uint64& hash) noexcept {
    hash = HashCombine(HashElement(context, item.element), item.hasCurveValue ? 1 : 0);
    const double numbers[] = {item.angles.pitch, item.angles.yaw, item.angles.roll,
                              item.curveValue};
    return MixTransform(item.local, hash) && MixTransform(item.global, hash) &&
           MixNumbers(numbers, 4, hash);
}

// 같은 값은 해시도 같다. 무엇과도 같지 않은 값이면 거짓이다.
bool HashRigValue(const RigNodeContext& context, RigValueType type, const void* value,
                  uint64& hash) noexcept {
    hash = 0;
    switch (type) {
    case RigValueType::Bool:
        hash = *static_cast<const bool*>(value) ? 1 : 0;
        return true;
    case RigValueType::Int:
    case RigValueType::Enum:
        hash = Hash<int32>{}(*static_cast<const int32*>(value));
        return true;
    case RigValueType::Name:
        hash = Hash<Name>{}(*static_cast<const Name*>(value));
        return true;
    case RigValueType::Element:
        hash = HashElement(context, *static_cast<const RigElementRef*>(value));
        return true;
    case RigValueType::Transform:
        return MixTransform(*static_cast<const Transform3d*>(value), hash);
    case RigValueType::PoseItem:
        return MixPoseItem(context, *static_cast<const RigPoseItem*>(value), hash);
    default: {
        const RigNumbers numbers = ReadNumbers(type, value);
        return MixNumbers(numbers.values, numbers.count, hash);
    }
    }
}

} // namespace

uint32 RigValueSet::SlotCount(uint32 count) noexcept {
    // 자리가 원소의 두 배는 되어야 빈자리를 금방 만난다.
    uint32 slots = 4;
    while (slots < count * 2) {
        slots *= 2;
    }

    return slots;
}

RigValueSet::RigValueSet(const RigNodeContext& context, const RigArray& values,
                         Span<uint32> slots) noexcept
    : context_(context), values_(values), slots_(slots) {
    ROCKS_ASSERT(slots.Size() == SlotCount(values.Count()));
    for (uint32& slot : slots_) {
        slot = None;
    }
}

uint32 RigValueSet::FindSlot(const void* value, uint64 hash) const noexcept {
    const uint32 mask = static_cast<uint32>(slots_.Size()) - 1;
    uint32 slot = static_cast<uint32>(hash ^ (hash >> 32)) & mask;
    while (slots_[slot] != None &&
           !AreRigValuesEqual(context_, values_.Type(), values_.At(slots_[slot]), value)) {
        slot = (slot + 1) & mask;
    }

    return slot;
}

uint32 RigValueSet::Find(const void* value) const noexcept {
    uint64 hash = 0;
    return HashRigValue(context_, values_.Type(), value, hash) ? slots_[FindSlot(value, hash)]
                                                               : None;
}

uint32 RigValueSet::FindOrAdd(uint32 index) noexcept {
    const void* const value = values_.At(index);
    uint64 hash = 0;
    if (!HashRigValue(context_, values_.Type(), value, hash)) {
        return None;
    }

    uint32& slot = slots_[FindSlot(value, hash)];
    const uint32 found = slot;
    slot = found == None ? index : found;
    return found;
}

void RigValueSet::AddAll() noexcept {
    for (uint32 index = 0; index < values_.Count(); ++index) {
        (void)FindOrAdd(index);
    }
}

} // namespace rocks::rig_nodes
