#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionInertialRequest.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks::animation_composition_detail {

// 재생들이 낸 관성 블렌드 요청이다. 슬롯 그룹마다 마지막 것만 남긴다(UE
// UAnimInstance::RequestMontageInertialization). AnimationCompositionPlayer의 구현이다.
class AnimationCompositionInertialRequests {
public:
    explicit AnimationCompositionInertialRequests(Allocator& allocator) noexcept
        : requests_(allocator) {
    }

    // 그룹 count개의 새 요청이 실패하지 않게 자리를 잡는다. 오류: 할당 실패.
    Result<void> Reserve(usize count) noexcept;

    // 같은 그룹의 앞 요청을 바꾼다. 재생을 시작할 때 재생마다 한 자리를 잡아 두므로 실패하지
    // 않는다.
    void Set(const AnimationCompositionInertialRequest& request) noexcept;

    Span<const AnimationCompositionInertialRequest> View() const noexcept {
        return requests_.View();
    }

    void Clear() noexcept {
        requests_.Clear();
    }

private:
    Array<AnimationCompositionInertialRequest> requests_;
};

} // namespace rocks::animation_composition_detail
