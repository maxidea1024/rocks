#pragma once

#include <AnimationGraph/AnimationReference.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks {

// 노드가 속성에서 찾은 에셋을 모은다(AnimationNodeType::collectReferences가 쓴다). 고르지 않은
// 칸(0)은 부르는 쪽이 거르지 않아도 된다: Add가 표시만 하고 더하지 않는다.
class AnimationReferenceSink {
public:
    explicit AnimationReferenceSink(Array<AnimationReference>& references) noexcept
        : references_(references) {
    }

    // 오류: 할당 실패.
    Result<void> Add(AnimationReferenceKind kind, Guid asset) noexcept {
        if (asset == Guid{}) {
            hasEmpty_ = true;
            return Result<void>::Success();
        }

        return references_.TryPushBack(AnimationReference{kind, asset});
    }

    // 고르지 않은 칸이 있었는지다. 컴파일러가 UnresolvedAsset으로 알린다.
    bool HasEmpty() const noexcept {
        return hasEmpty_;
    }

private:
    Array<AnimationReference>& references_;
    bool hasEmpty_ = false;
};

} // namespace rocks
