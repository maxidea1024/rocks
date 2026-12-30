#pragma once

#include <AnimationRuntime/Attributes/AnimationAttributeAccumulator.h>
#include <AnimationRuntime/Attributes/AnimationAttributeSet.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks {

// 여러 pose의 속성을 하나씩 받아 한 번에 섞는다(Docs/Design/AnimationRuntime 10.3절). pose를 모두
// 들고 있지 않아도 되므로 표본 버퍼 하나를 되풀이해 쓰는 블렌드 스페이스에도 맞다.
//
// 사용 예:
//   blender.Begin();
//   for (const Sample& sample : samples) {
//       Evaluate(sample, attributes);
//       if (auto added = blender.TryAdd(attributes, sample.weight); !added) { return added; }
//   }
//   return blender.TryFinish(out);
//
// 속성이 없는 pose도 더해야 한다. 그만큼 기본값이 섞인다. 본마다 가중이 다르면 본 번호를 받아
// 가중을 돌려주는 함수를 넘기고, TryFinish에는 그 본의 모든 pose의 CountedWeight를 더해 돌려주는
// 함수를 넘긴다. 한 번 섞을 때 두 방법을 함께 쓰지 않는다.
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 노드나 컴포넌트가 들고 다시 쓰면 할당하지 않는다.
// 스레드: 동기화하지 않는다.
class ROCKS_ANIMATIONRUNTIME_API AnimationAttributeBlender {
public:
    explicit AnimationAttributeBlender(Allocator& allocator) noexcept;
    AnimationAttributeBlender(AnimationAttributeBlender&&) noexcept = default;
    AnimationAttributeBlender& operator=(AnimationAttributeBlender&&) noexcept = default;

    // 앞에서 더한 것을 버린다.
    void Begin() noexcept {
        entries_.Clear();
        total_ = 0.0;
    }

    // 섞을 때 세는 가중이다. 1e-5 이하면 그 pose를 없는 것으로 보므로 0이다.
    static double CountedWeight(float weight) noexcept;

    // pose 하나의 속성을 더한다. 할당에 실패하면 더하기 전 그대로다.
    Result<void> TryAdd(const AnimationAttributeSet& source, float weight) noexcept {
        auto added = TryAdd(source, [weight](uint16) noexcept { return weight; });
        if (added) {
            total_ += CountedWeight(weight);
        }

        return added;
    }

    template <typename WeightOf>
        requires requires(const WeightOf& weightOf, uint16 bone) { weightOf(bone); }
    Result<void> TryAdd(const AnimationAttributeSet& source, const WeightOf& weightOf) noexcept {
        if (auto merged = TryMergeKeys(source); !merged) {
            return merged;
        }

        usize place = 0;
        for (const AnimationAttribute& attribute : source.Values()) {
            // 모든 열쇠가 같은 순서로 들어 있다.
            while (!(entries_[place].key == attribute.key)) {
                ++place;
            }

            entries_[place].blended.Add(attribute.value, attribute.mode,
                                        CountedWeight(weightOf(attribute.key.bone)));
        }

        return Result<void>::Success();
    }

    // 더한 것을 섞어 out에 적는다. out은 더한 묶음이어도 된다. 할당에 실패하면 out은 그대로다.
    Result<void> TryFinish(AnimationAttributeSet& out) const noexcept {
        return TryFinish([this](uint16) noexcept { return total_; }, out);
    }

    template <typename TotalOf>
    Result<void> TryFinish(const TotalOf& totalOf, AnimationAttributeSet& out) const noexcept {
        if (auto started = TryStart(out); !started) {
            return started;
        }

        for (const Entry& entry : entries_) {
            if (!entry.blended.IsEmpty()) {
                Append(entry, static_cast<double>(totalOf(entry.key.bone)), out);
            }
        }

        return Result<void>::Success();
    }

private:
    struct Entry {
        AnimationAttributeKey key;
        AnimationAttributeAccumulator blended;
    };

    // source의 열쇠를 모두 갖게 한다.
    Result<void> TryMergeKeys(const AnimationAttributeSet& source) noexcept;
    // out을 비우고 모두 담을 자리를 잡는다.
    Result<void> TryStart(AnimationAttributeSet& out) const noexcept;
    static void Append(const Entry& entry, double total, AnimationAttributeSet& out) noexcept;

    // 열쇠 순이다.
    Array<Entry> entries_;
    // 가중을 수로 받아 더한 pose의 가중의 합이다.
    double total_ = 0.0;
};

} // namespace rocks
