#pragma once

#include <AnimationRuntime/Attributes/AnimationAttributeSet.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/MathTestSupport.h>

#include <Base/InitializerList.h>

// 애니메이션 속성 시험의 도우미다(Docs/Design/AnimationRuntime 10.10절).
namespace rocks::test {

struct AnimationAttributeFixture {
    static constexpr usize NameCount = 5;

    AnimationAttributeFixture() noexcept : names(allocator) {
        ready = names.Initialize(NamePoolConfig{}).IsOk();
        usize count = 0;
        for (const char* text : {"zeta", "alpha", "grip", "step", "note"}) {
            auto name = names.TryIntern(text);
            ready = ready && name.IsOk();
            if (name) {
                ids[count++] = name.Value();
            }
        }
    }

    // 글 값이다. 할당에 실패하면 빈 글이다.
    AnimationAttributeValue Text(StringView text) noexcept {
        String copied(allocator);
        if (!copied.TryAppend(text)) {
            return AnimationAttributeText();
        }

        auto shared = SharedPtr<String>::TryMake(allocator, Move(copied));
        return shared ? AnimationAttributeText(Move(shared).Value()) : AnimationAttributeText();
    }

    SystemAllocator allocator;
    NamePool names;
    Name ids[NameCount];
    bool ready = false;
};

inline Quat AttributeRotation(const Vec3& axis, float degrees) noexcept {
    const float half = degrees * 0.5f * math::Pi<float> / 180.0f;
    const float sine = math::Sin(half);
    return Quat(axis.x * sine, axis.y * sine, axis.z * sine, math::Cos(half));
}

// 같은 회전인지다. 부호를 맞춘 뒤 성분마다 견준다.
inline bool IsNearRotation(const Quat& left, const Quat& right, float tolerance) noexcept {
    const float dot = left.x * right.x + left.y * right.y + left.z * right.z + left.w * right.w;
    const float sign = dot >= 0.0f ? 1.0f : -1.0f;
    return Near(left.x, right.x * sign, tolerance) && Near(left.y, right.y * sign, tolerance) &&
           Near(left.z, right.z * sign, tolerance) && Near(left.w, right.w * sign, tolerance);
}

inline bool IsNearVector(const Vec3& left, const Vec3& right, float tolerance) noexcept {
    return Near(left.x, right.x, tolerance) && Near(left.y, right.y, tolerance) &&
           Near(left.z, right.z, tolerance);
}

// 타입이 같고 값이 가까운지다. 정수와 글은 똑같아야 한다. tolerance가 0이면 모두 똑같아야 한다.
inline bool IsNearAttribute(const AnimationAttributeValue& left,
                            const AnimationAttributeValue& right, float tolerance) noexcept {
    if (left.Index() != right.Index()) {
        return false;
    }

    if (!(tolerance > 0.0f)) {
        return IsSameAnimationAttributeValue(left, right);
    }

    switch (AnimationAttributeTypeOf(left)) {
    case AnimationAttributeType::Float:
        return Near(left.Get<float>(), right.Get<float>(), tolerance);
    case AnimationAttributeType::Vector:
        return IsNearVector(left.Get<Vec3>(), right.Get<Vec3>(), tolerance);
    case AnimationAttributeType::Quaternion:
        return IsNearRotation(left.Get<Quat>(), right.Get<Quat>(), tolerance);
    case AnimationAttributeType::Transform: {
        const Transform3f& first = left.Get<Transform3f>();
        const Transform3f& second = right.Get<Transform3f>();
        return IsNearRotation(first.rotation, second.rotation, tolerance) &&
               IsNearVector(first.translation, second.translation, tolerance) &&
               IsNearVector(first.scale, second.scale, tolerance);
    }
    case AnimationAttributeType::Int:
    case AnimationAttributeType::Text:
        break;
    }

    return IsSameAnimationAttributeValue(left, right);
}

// 두 묶음의 열쇠와 방식이 같고 값이 가까운지다.
inline bool IsNearAttributeSet(const AnimationAttributeSet& left,
                               const AnimationAttributeSet& right, float tolerance) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        const AnimationAttribute& first = left.Values()[index];
        const AnimationAttribute& second = right.Values()[index];
        if (!(first.key == second.key) || first.mode != second.mode ||
            !IsNearAttribute(first.value, second.value, tolerance)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::test
