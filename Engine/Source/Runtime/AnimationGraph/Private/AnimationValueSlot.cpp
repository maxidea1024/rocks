#include <AnimationGraph/AnimationGraphValue.h>
#include <AnimationGraph/AnimationValueSlot.h>
#include <Core/Text/NamePool.h>
#include <Platform/PlatformMath.h>

namespace rocks {

Result<Name> AnimationValueSlot::FindName(const NamePool& names) const noexcept {
    return names.TryFindIdentity(words_[0] | static_cast<uint64>(words_[1]) << 32, words_[2]);
}

AnimationValueSlot MakeAnimationValueSlot(AnimationValueType type,
                                          const AnimationGraphValue& value) noexcept {
    switch (type) {
    case AnimationValueType::Bool:
        return AnimationValueSlot::FromBool(value.boolValue);
    case AnimationValueType::Int:
        return AnimationValueSlot::FromInt(value.intValue);
    case AnimationValueType::Float:
        return AnimationValueSlot::FromFloat(value.x);
    case AnimationValueType::Vec2:
        return AnimationValueSlot::FromFloat(value.x, value.y);
    case AnimationValueType::Vec3:
        return AnimationValueSlot::FromFloat(value.x, value.y, value.z);
    case AnimationValueType::Name:
        return AnimationValueSlot::FromName(value.name);
    }

    return AnimationValueSlot();
}

bool SanitizeAnimationValue(AnimationValueType type, AnimationValueSlot& value) noexcept {
    const uint32 count = AnimationValueComponentCount(type);
    float components[AnimationValueSlot::ComponentCount] = {};
    bool changed = false;
    for (uint32 index = 0; index < count; ++index) {
        const float component = value.Component(index);
        if (platform::PlatformMath::IsFinite(component)) {
            components[index] = component;
        } else {
            changed = true;
        }
    }

    if (changed) {
        value = AnimationValueSlot::FromFloat(components[0], components[1], components[2]);
    }

    return changed;
}

} // namespace rocks
