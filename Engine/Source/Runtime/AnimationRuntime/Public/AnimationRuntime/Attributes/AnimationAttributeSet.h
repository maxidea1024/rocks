#pragma once

#include <AnimationRuntime/Attributes/AnimationAttribute.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {

class RequiredBones;

namespace animation_runtime_detail {
struct AnimationAttributeSetAccess;
} // namespace animation_runtime_detail

// pose 하나의 애니메이션 속성 묶음이다(Docs/Design/AnimationRuntime 10.1절). (본, 이름, 타입)
// 순으로 정렬되고 겹치지 않는다. 이름의 순서는 실행 중의 순서라 저장하지 않는다. 섞기는
// AnimationAttributeBlend.h와 AnimationAttributeBlender가 한다.
//
// 사용 예:
//   AnimationAttributeSet attributes(allocator);
//   if (auto set = attributes.TrySet(handBone, comboStep, 3); !set) { return set; }
//   const AnimationAttributeValue* step =
//       attributes.Find({handBone, comboStep, AnimationAttributeType::Int});
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 동기화하지 않는다. 읽기만 하면 동시에 읽어도
// 된다.
class ROCKS_ANIMATIONRUNTIME_API AnimationAttributeSet {
public:
    explicit AnimationAttributeSet(Allocator& allocator) noexcept;
    AnimationAttributeSet(AnimationAttributeSet&&) noexcept = default;
    AnimationAttributeSet& operator=(AnimationAttributeSet&&) noexcept = default;

    // (본, 이름, 타입) 순의 목록이다.
    Span<const AnimationAttribute> Values() const noexcept {
        return values_.View();
    }

    uint32 Size() const noexcept {
        return static_cast<uint32>(values_.Size());
    }

    bool IsEmpty() const noexcept {
        return values_.IsEmpty();
    }

    // key의 값이다. 없으면 nullptr이다. O(log n). 묶음을 바꾸면 돌려받은 주소는 못 쓴다.
    const AnimationAttributeValue* Find(const AnimationAttributeKey& key) const noexcept;

    // 본과 이름의 값을 넣거나 바꾼다. 타입은 value의 것이다. 할당에 실패하면 묶음은 그대로다.
    Result<void>
    TrySet(uint16 bone, Name name, const AnimationAttributeValue& value,
           AnimationAttributeBlendMode mode = AnimationAttributeBlendMode::Blend) noexcept;

    // key를 지운다. 없으면 아무것도 하지 않는다.
    void Remove(const AnimationAttributeKey& key) noexcept;

    // other와 같게 한다. 할당에 실패하면 묶음은 그대로다.
    Result<void> TryAssign(const AnimationAttributeSet& other) noexcept;

    // other에서 bones의 평가 목록에 있는 본의 속성만 갖는다. 다른 본 목록으로 만든 묶음을 받을 때
    // 쓴다. 할당에 실패하면 묶음은 그대로다. 계약: other는 다른 객체다(ROCKS_ASSERT).
    Result<void> TryAssign(const AnimationAttributeSet& other, const RequiredBones& bones) noexcept;

    void Clear() noexcept {
        values_.Clear();
    }

    // count개를 담을 자리를 잡는다. 매 프레임 할당하지 않으려고 미리 부른다.
    Result<void> TryReserve(uint32 count) noexcept {
        return values_.TryEnsureCapacity(count);
    }

private:
    friend struct animation_runtime_detail::AnimationAttributeSetAccess;

    Array<AnimationAttribute> values_;
};

} // namespace rocks
