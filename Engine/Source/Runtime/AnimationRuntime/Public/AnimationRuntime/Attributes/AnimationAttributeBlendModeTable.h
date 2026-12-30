#pragma once

#include <Animation/AnimationAttributeBlendMode.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

class AnimationAttributeSet;

// 속성의 이름마다 섞는 방식이다(Docs/Design/AnimationRuntime 10.3절). 프로젝트 설정에서 만든다.
//
// 사용 예:
//   AnimationAttributeBlendModeTable modes(allocator);
//   if (auto set = modes.TrySet(comboStep, AnimationAttributeBlendMode::Override); !set) {
//       return set;
//   }
//   modes.ApplyTo(attributes);   // 속성이 묶음에 들어온 직후에 부른다
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 동기화하지 않는다. 읽기만 하면 동시에 읽어도
// 된다.
class ROCKS_ANIMATIONRUNTIME_API AnimationAttributeBlendModeTable {
public:
    explicit AnimationAttributeBlendModeTable(Allocator& allocator) noexcept;
    AnimationAttributeBlendModeTable(AnimationAttributeBlendModeTable&&) noexcept = default;
    AnimationAttributeBlendModeTable&
    operator=(AnimationAttributeBlendModeTable&&) noexcept = default;

    // 이름을 적지 않은 속성의 방식이다. 처음에는 Blend다.
    void SetDefault(AnimationAttributeBlendMode mode) noexcept {
        default_ = mode;
    }

    // 이름의 방식을 정한다. 이미 있으면 바꾼다. 할당에 실패하면 표는 그대로다.
    Result<void> TrySet(Name name, AnimationAttributeBlendMode mode) noexcept;

    AnimationAttributeBlendMode ModeOf(Name name) const noexcept;

    // 묶음의 모든 속성에 방식을 적는다.
    void ApplyTo(AnimationAttributeSet& attributes) const noexcept;

private:
    struct Entry {
        Name name;
        AnimationAttributeBlendMode mode = AnimationAttributeBlendMode::Blend;
    };

    // name 이상인 첫 칸이다.
    usize LowerBound(Name name) const noexcept;

    // 이름 순이다.
    Array<Entry> entries_;
    AnimationAttributeBlendMode default_ = AnimationAttributeBlendMode::Blend;
};

} // namespace rocks
